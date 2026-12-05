#include "app_state.h"

#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#define DR_FLAC_BUFFER_SIZE 16384
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"

void ihateflac_meta_shit(void* pUserData, drflac_metadata* pMetadata);

// playbac
static ndspWaveBuf waveBuf[NUM_WAVE_BUFS];
static int16_t* audioBuffer[NUM_WAVE_BUFS] = {NULL};
static u32 waveBufSamples[NUM_WAVE_BUFS] = {0};
static bool waveBufLoopWrap[NUM_WAVE_BUFS] = {false};
static u32 waveBufWrapSamples[NUM_WAVE_BUFS] = {0};

static ndspWaveBuf pauseBgmWaveBuf[PAUSE_NUM_BUFS];
static int16_t* pauseBgmStreamBuf[PAUSE_NUM_BUFS] = {NULL};
static int16_t* pauseBgmBuffer = NULL;
static u32 pauseBgmTotalFrames = 0;
static u16 pauseBgmChannels = 2;
static u32 pauseBgmCursor = 0;
static bool hasPauseBgm = false;
static volatile bool pauseBgmPlaying = false;
static float pauseBgmVol = 0.0f;
static float pauseBgmLastSentVol = -1.0f;

static FILE* currentAudioFile = NULL;
static AudioFormat currentFormat = FORMAT_NONE;
static volatile bool audioStreamEOF = false;

static mp3dec_t mp3d;
static int16_t mp3PcmResid[MINIMP3_MAX_SAMPLES_PER_FRAME];
static uint8_t* mp3ReadBuffer = NULL;
static size_t mp3BufferLen = 0;
static size_t mp3BufferPos = 0;
static int mp3PcmPos = 0;
static int mp3PcmCount = 0;
static int mp3PcmChannels = 2;
static long mp3DataStartOffset = 0;
static long mp3DataSize = 0;

static drwav wavState;
static bool isWavOpen = false;
static drflac* flacState = NULL; //fuck this shit
static FILE* flacFile = NULL;
static OggVorbis_File oggFile;
static bool isOggOpen = false;
static OggOpusFile* opusFile = NULL;
static M4ADemuxer m4aDemuxer;
static bool isM4aOpen = false;
static NeAACDecHandle aacDec = NULL;
static uint8_t aacPacketBuf[16384];
static int16_t aacPcmResid[4096 * 2];
static int aacPcmPos = 0;
static int aacPcmCount = 0;
static int aacPcmChannels = 2;
static int16_t waveScanChunk[512 * 2];

// this m4a thingg
static uint16_t rd_be16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static uint32_t rd_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint64_t rd_be64(const uint8_t* p) {
    return ((uint64_t)rd_be32(p) << 32) | (uint64_t)rd_be32(p + 4);
}

static bool read_box_header(FILE* f, uint64_t limitEnd, uint64_t* outBoxStart,
                            uint64_t* outBoxEnd, uint64_t* outPayloadStart, char outType[4]) {
    long pos = ftell(f);
    if (pos < 0 || (uint64_t)pos + 8 > limitEnd) return false;
    uint8_t hdr[8];
    if (fread(hdr, 1, 8, f) != 8) return false;

    uint64_t size = rd_be32(hdr);
    memcpy(outType, hdr + 4, 4);
    uint64_t headerLen = 8;

    if (size == 1) {
        if ((uint64_t)pos + 16 > limitEnd) return false;
        uint8_t ext[8];
        if (fread(ext, 1, 8, f) != 8) return false;
        size = rd_be64(ext);
        headerLen = 16;
    } else if (size == 0) {
        size = limitEnd - (uint64_t)pos;
    }
    if (size < headerLen) return false;
    uint64_t boxEnd = (uint64_t)pos + size;
    if (boxEnd > limitEnd) boxEnd = limitEnd;

    *outBoxStart = (uint64_t)pos;
    *outBoxEnd = boxEnd;
    *outPayloadStart = (uint64_t)pos + headerLen;
    return true;
}

static uint32_t read_mp4_descr_len(const uint8_t* p, size_t avail, size_t* consumed) {
    uint32_t len = 0;
    size_t i = 0;
    while (i < avail && i < 4) {
        uint8_t b = p[i++];
        len = (len << 7) | (b & 0x7F);
        if ((b & 0x80) == 0) break;
    }
    *consumed = i;
    return len;
}

static void parse_esds_asc(const uint8_t* buf, size_t len, uint8_t* outAsc, size_t ascCap, size_t* outAscLen) {
    if (len < 6) return;
    size_t pos = 4;
    while (pos + 2 < len) {
        uint8_t tag = buf[pos++];
        size_t c = 0;
        uint32_t dlen = read_mp4_descr_len(buf + pos, len - pos, &c);
        pos += c;
        if (pos + dlen > len) dlen = (uint32_t)(len - pos);

        if (tag == 0x03) {
            if (dlen < 3) break;
            pos += 2;
            uint8_t flags = buf[pos++];
            if (flags & 0x80) pos += 2;
            if ((flags & 0x40) && pos < len) pos += 1 + buf[pos];
            if (flags & 0x20) pos += 2;
        } else if (tag == 0x04) {
            if (dlen < 13) break;
            pos += 13;
        } else if (tag == 0x05) {
            if (dlen > 0 && dlen <= ascCap) {
                memcpy(outAsc, buf + pos, dlen);
                *outAscLen = dlen;
            }
            return;
        } else {
            pos += dlen;
        }
    }
}

static void parse_ilst_box(FILE* f, uint64_t ilstStart, uint64_t ilstEnd, M4ADemuxer* d) {
    fseek(f, (long)ilstStart, SEEK_SET);
    uint64_t bs, be, ps;
    char tag[4];
    while (read_box_header(f, ilstEnd, &bs, &be, &ps, tag)) {
        uint64_t ibs, ibe, ips;
        char itag[4];
        fseek(f, (long)ps, SEEK_SET);
        while (read_box_header(f, be, &ibs, &ibe, &ips, itag)) {
            if (memcmp(itag, "data", 4) == 0 && ibe > ips + 8) {
                uint8_t dhdr[8];
                fseek(f, (long)ips, SEEK_SET);
                if (fread(dhdr, 1, 8, f) == 8) {
                    uint32_t dataType = rd_be32(dhdr);
                    size_t payloadLen = (size_t)(ibe - (ips + 8));

                    if (memcmp(tag, "\xA9" "nam", 4) == 0 ||
                        memcmp(tag, "\xA9" "ART", 4) == 0 ||
                        memcmp(tag, "\xA9" "alb", 4) == 0) {
                        char* dst = (tag[1] == 'n') ? d->title : ((tag[1] == 'A') ? d->artist : d->album);
                        size_t toRead = (payloadLen < 255) ? payloadLen : 255;
                        if (toRead > 0 && fread(dst, 1, toRead, f) == toRead) dst[toRead] = '\0';
                    } else if (memcmp(tag, "tmpo", 4) == 0 && payloadLen >= 2) {
                        uint8_t b[2];
                        if (fread(b, 1, 2, f) == 2) {
                            uint16_t bpm = rd_be16(b);
                            if (bpm >= 40 && bpm <= 240) { d->bpm = (float)bpm; d->hasBpm = true; }
                        }
                    } else if (memcmp(tag, "covr", 4) == 0 && !d->coverData &&
                               payloadLen > 16 && payloadLen <= 8 * 1024 * 1024 &&
                               (dataType == 13 || dataType == 14 || dataType == 0)) {
                        uint8_t* img = (uint8_t*)malloc(payloadLen);
                        if (img) {
                            if (fread(img, 1, payloadLen, f) == payloadLen) {
                                d->coverData = img;
                                d->coverSize = payloadLen;
                            } else {
                                free(img);
                            }
                        }
                    }
                }
            }
            fseek(f, (long)ibe, SEEK_SET);
        }
        fseek(f, (long)be, SEEK_SET);
    }
}

static void parse_udta_box(FILE* f, uint64_t udtaStart, uint64_t udtaEnd, M4ADemuxer* d) {
    fseek(f, (long)udtaStart, SEEK_SET);
    uint64_t bs, be, ps;
    char tag[4];
    while (read_box_header(f, udtaEnd, &bs, &be, &ps, tag)) {
        if (memcmp(tag, "meta", 4) == 0 && be > ps + 4) {
            uint64_t mbs, mbe, mps;
            char mtag[4];
            fseek(f, (long)(ps + 4), SEEK_SET); // metadata... thing......
            while (read_box_header(f, be, &mbs, &mbe, &mps, mtag)) {
                if (memcmp(mtag, "ilst", 4) == 0) parse_ilst_box(f, mps, mbe, d);
                fseek(f, (long)mbe, SEEK_SET);
            }
        }
        fseek(f, (long)be, SEEK_SET);
    }
}

typedef struct { uint32_t firstChunk; uint32_t samplesPerChunk; } M4AStscEntry;

typedef struct {
    bool isAudio;
    uint32_t timescale;
    uint64_t durationUnits;
    uint32_t channels;
    uint32_t sampleRate;
    uint8_t asc[64];
    size_t ascLen;
    M4ASttsEntry* stts;
    uint32_t sttsCount;
    uint32_t uniformSampleSize;
    uint32_t sampleCount;
    uint32_t* sampleSizes;
    M4AStscEntry* stsc;
    uint32_t stscCount;
    uint64_t* chunkOffsets;
    uint32_t chunkCount;
} M4ATrackTemp;

static void parse_stsd(FILE* f, uint64_t ps, uint64_t be, M4ATrackTemp* t) {
    if (be < ps + 8) return;
    fseek(f, (long)(ps + 4), SEEK_SET);
    uint8_t cntBuf[4];
    if (fread(cntBuf, 1, 4, f) != 4) return;
    uint32_t entryCount = rd_be32(cntBuf);

    for (uint32_t e = 0; e < entryCount; e++) {
        uint64_t ebs, ebe, eps;
        char etag[4];
        if (!read_box_header(f, be, &ebs, &ebe, &eps, etag)) break;
        if (memcmp(etag, "mp4a", 4) == 0 && ebe >= eps + 28) {
            uint8_t sd[28];
            fseek(f, (long)eps, SEEK_SET);
            if (fread(sd, 1, 28, f) == 28) {
                t->channels = rd_be16(sd + 16);
                t->sampleRate = rd_be32(sd + 24) >> 16;
                t->isAudio = true;

                uint64_t cbs, cbe, cps;
                char ctag[4];
                while (read_box_header(f, ebe, &cbs, &cbe, &cps, ctag)) {
                    if (memcmp(ctag, "esds", 4) == 0) {
                        size_t esdsLen = (size_t)(cbe - cps);
                        if (esdsLen > 0 && esdsLen <= 4096) {
                            uint8_t* buf = (uint8_t*)malloc(esdsLen);
                            if (buf) {
                                fseek(f, (long)cps, SEEK_SET);
                                if (fread(buf, 1, esdsLen, f) == esdsLen) {
                                    parse_esds_asc(buf, esdsLen, t->asc, sizeof(t->asc), &t->ascLen);
                                }
                                free(buf);
                            }
                        }
                    }
                    fseek(f, (long)cbe, SEEK_SET);
                }
            }
        }
        fseek(f, (long)ebe, SEEK_SET);
    }
}

static void parse_stbl(FILE* f, uint64_t ps, uint64_t be, M4ATrackTemp* t) {
    fseek(f, (long)ps, SEEK_SET);
    uint64_t sbs, sbe, sps;
    char stag[4];
    while (read_box_header(f, be, &sbs, &sbe, &sps, stag)) {
        if (memcmp(stag, "stsd", 4) == 0) {
            parse_stsd(f, sps, sbe, t);
        } else if (memcmp(stag, "stts", 4) == 0 && sbe >= sps + 8) {
            uint8_t hdr[8];
            fseek(f, (long)sps, SEEK_SET);
            if (fread(hdr, 1, 8, f) == 8) {
                uint32_t cnt = rd_be32(hdr + 4);
                size_t tblBytes = (size_t)cnt * 8;
                if (cnt > 0 && sps + 8 + (uint64_t)tblBytes <= sbe) {
                    uint8_t* raw = (uint8_t*)malloc(tblBytes);
                    t->stts = (M4ASttsEntry*)malloc(cnt * sizeof(M4ASttsEntry));
                    if (raw && t->stts && fread(raw, 1, tblBytes, f) == tblBytes) {
                        t->sttsCount = cnt;
                        for (uint32_t i = 0; i < cnt; i++) {
                            t->stts[i].count = rd_be32(raw + i * 8);
                            t->stts[i].delta = rd_be32(raw + i * 8 + 4);
                        }
                    } else { free(t->stts); t->stts = NULL; }
                    free(raw);
                }
            }
        } else if (memcmp(stag, "stsz", 4) == 0 && sbe >= sps + 12) {
            uint8_t hdr[12];
            fseek(f, (long)sps, SEEK_SET);
            if (fread(hdr, 1, 12, f) == 12) {
                t->uniformSampleSize = rd_be32(hdr + 4);
                t->sampleCount = rd_be32(hdr + 8);
                if (t->uniformSampleSize == 0 && t->sampleCount > 0 && sps + 12 + (uint64_t)t->sampleCount * 4 <= sbe) {
                    size_t tblBytes = (size_t)t->sampleCount * 4;
                    t->sampleSizes = (uint32_t*)malloc(tblBytes);
                    if (t->sampleSizes) {
                        if (fread(t->sampleSizes, 1, tblBytes, f) == tblBytes) {
                            for (uint32_t i = 0; i < t->sampleCount; i++) t->sampleSizes[i] = __builtin_bswap32(t->sampleSizes[i]);
                        } else { free(t->sampleSizes); t->sampleSizes = NULL; t->sampleCount = 0; }
                    }
                }
            }
        } else if (memcmp(stag, "stsc", 4) == 0 && sbe >= sps + 8) {
            uint8_t hdr[8];
            fseek(f, (long)sps, SEEK_SET);
            if (fread(hdr, 1, 8, f) == 8) {
                uint32_t cnt = rd_be32(hdr + 4);
                size_t tblBytes = (size_t)cnt * 12;
                if (cnt > 0 && sps + 8 + (uint64_t)tblBytes <= sbe) {
                    uint8_t* raw = (uint8_t*)malloc(tblBytes);
                    t->stsc = (M4AStscEntry*)malloc(cnt * sizeof(M4AStscEntry));
                    if (raw && t->stsc && fread(raw, 1, tblBytes, f) == tblBytes) {
                        t->stscCount = cnt;
                        for (uint32_t i = 0; i < cnt; i++) {
                            t->stsc[i].firstChunk = rd_be32(raw + i * 12);
                            t->stsc[i].samplesPerChunk = rd_be32(raw + i * 12 + 4);
                        }
                    } else { free(t->stsc); t->stsc = NULL; }
                    free(raw);
                }
            }
        } else if ((memcmp(stag, "stco", 4) == 0 || memcmp(stag, "co64", 4) == 0) && sbe >= sps + 8) {
            bool is64 = (memcmp(stag, "co64", 4) == 0);
            uint8_t hdr[8];
            fseek(f, (long)sps, SEEK_SET);
            if (fread(hdr, 1, 8, f) == 8) {
                uint32_t cnt = rd_be32(hdr + 4);
                size_t tblBytes = (size_t)cnt * (is64 ? 8 : 4);
                if (cnt > 0 && sps + 8 + (uint64_t)tblBytes <= sbe) {
                    uint8_t* raw = (uint8_t*)malloc(tblBytes);
                    t->chunkOffsets = (uint64_t*)malloc(cnt * sizeof(uint64_t));
                    if (raw && t->chunkOffsets && fread(raw, 1, tblBytes, f) == tblBytes) {
                        t->chunkCount = cnt;
                        for (uint32_t i = 0; i < cnt; i++) {
                            t->chunkOffsets[i] = is64 ? rd_be64(raw + i * 8) : (uint64_t)rd_be32(raw + i * 4);
                        }
                    } else { free(t->chunkOffsets); t->chunkOffsets = NULL; }
                    free(raw);
                }
            }
        }
        fseek(f, (long)sbe, SEEK_SET);
    }
}

static void parse_trak_box(FILE* f, uint64_t trakStart, uint64_t trakEnd, M4ATrackTemp* t) {
    fseek(f, (long)trakStart, SEEK_SET);
    uint64_t bs, be, ps;
    char tag[4];
    while (read_box_header(f, trakEnd, &bs, &be, &ps, tag)) {
        if (memcmp(tag, "mdia", 4) == 0) {
            fseek(f, (long)ps, SEEK_SET);
            uint64_t mbs, mbe, mps;
            char mtag[4];
            while (read_box_header(f, be, &mbs, &mbe, &mps, mtag)) {
                if (memcmp(mtag, "mdhd", 4) == 0 && mbe >= mps + 24) {
                    uint8_t ver[4];
                    fseek(f, (long)mps, SEEK_SET);
                    if (fread(ver, 1, 4, f) == 4) {
                        if (ver[0] == 1 && mbe >= mps + 32) {
                            uint8_t buf[28];
                            if (fread(buf, 1, 28, f) == 28) {
                                t->timescale = rd_be32(buf + 16);
                                t->durationUnits = rd_be64(buf + 20);
                            }
                        } else {
                            uint8_t buf[20];
                            if (fread(buf, 1, 20, f) == 20) {
                                t->timescale = rd_be32(buf + 8);
                                t->durationUnits = rd_be32(buf + 12);
                            }
                        }
                    }
                } else if (memcmp(mtag, "hdlr", 4) == 0 && mbe >= mps + 12) {
                    uint8_t buf[12];
                    fseek(f, (long)mps, SEEK_SET);
                    if (fread(buf, 1, 12, f) == 12 && memcmp(buf + 8, "soun", 4) == 0) t->isAudio = true;
                } else if (memcmp(mtag, "minf", 4) == 0) {
                    fseek(f, (long)mps, SEEK_SET);
                    uint64_t ibs, ibe, ips;
                    char itag[4];
                    while (read_box_header(f, mbe, &ibs, &ibe, &ips, itag)) {
                        if (memcmp(itag, "stbl", 4) == 0) parse_stbl(f, ips, ibe, t);
                        fseek(f, (long)ibe, SEEK_SET);
                    }
                }
                fseek(f, (long)mbe, SEEK_SET);
            }
        }
        fseek(f, (long)be, SEEK_SET);
    }
}

static bool build_sample_table(M4ADemuxer* d, M4ATrackTemp* t) {
    if (!t->isAudio || t->ascLen == 0 || t->sampleCount == 0 || t->chunkCount == 0 || t->stscCount == 0) {
        return false;
    }
    d->sampleOffsets = (uint32_t*)malloc(t->sampleCount * sizeof(uint32_t));
    d->sampleSizes = (uint32_t*)malloc(t->sampleCount * sizeof(uint32_t));
    if (!d->sampleOffsets || !d->sampleSizes) {
        free(d->sampleOffsets); free(d->sampleSizes);
        d->sampleOffsets = NULL; d->sampleSizes = NULL;
        return false;
    }

    uint32_t sIdx = 0, stscIdx = 0;
    for (uint32_t chunk = 0; chunk < t->chunkCount && sIdx < t->sampleCount; chunk++) {
        uint32_t chunkNum = chunk + 1; // i hate this
        while (stscIdx + 1 < t->stscCount && t->stsc[stscIdx + 1].firstChunk <= chunkNum) stscIdx++;
        uint32_t spc = t->stsc[stscIdx].samplesPerChunk;
        uint64_t off = t->chunkOffsets[chunk];
        for (uint32_t k = 0; k < spc && sIdx < t->sampleCount; k++) {
            uint32_t sz = (t->uniformSampleSize > 0) ? t->uniformSampleSize : t->sampleSizes[sIdx];
            d->sampleOffsets[sIdx] = (uint32_t)off;
            d->sampleSizes[sIdx] = sz;
            off += sz;
            sIdx++;
        }
    }

    d->sampleCount = sIdx;
    d->currentSample = 0;
    d->timescale = (t->timescale > 0) ? t->timescale : 44100;
    d->durationUnits = t->durationUnits;
    d->durationSec = (float)((double)t->durationUnits / (double)d->timescale);
    d->channels = (t->channels > 0) ? t->channels : 2;
    d->sampleRate = (t->sampleRate > 0) ? t->sampleRate : d->timescale;
    memcpy(d->asc, t->asc, t->ascLen);
    d->ascLen = t->ascLen;
    d->stts = t->stts;
    d->sttsCount = t->sttsCount;
    t->stts = NULL; // TRANSfer... hehe... yk... like... transfems... oh my god shut the fuck up
    return (d->sampleCount > 0);
}

static bool scan_m4a_moov(FILE* f, M4ADemuxer* d, bool wantTrack, bool* outFoundTrack) {
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    if (fsz <= 16) return false;
    uint64_t fileEnd = (uint64_t)fsz;
    fseek(f, 0, SEEK_SET);

    bool foundMoov = false, foundTrack = false;
    uint64_t bs, be, ps;
    char tag[4];
    while (read_box_header(f, fileEnd, &bs, &be, &ps, tag)) {
        if (memcmp(tag, "moov", 4) == 0) {
            foundMoov = true;
            uint64_t mbs, mbe, mps;
            char mtag[4];
            fseek(f, (long)ps, SEEK_SET);
            while (read_box_header(f, be, &mbs, &mbe, &mps, mtag)) {
                if (memcmp(mtag, "udta", 4) == 0) {
                    parse_udta_box(f, mps, mbe, d);
                } else if (wantTrack && !foundTrack && memcmp(mtag, "trak", 4) == 0) {
                    M4ATrackTemp tt;
                    memset(&tt, 0, sizeof(tt));
                    parse_trak_box(f, mps, mbe, &tt);
                    if (build_sample_table(d, &tt)) foundTrack = true;
                    free(tt.stts); free(tt.sampleSizes); free(tt.stsc); free(tt.chunkOffsets);
                }
                fseek(f, (long)mbe, SEEK_SET);
            }
            if (!wantTrack) break;
        }
        fseek(f, (long)be, SEEK_SET);
    }
    if (outFoundTrack) *outFoundTrack = foundTrack;
    return foundMoov;
}

bool m4a_open(M4ADemuxer* d, const char* path) {
    if (!d || !path) return false;
    memset(d, 0, sizeof(*d));
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 64 * 1024);
    bool foundTrack = false;
    scan_m4a_moov(f, d, true, &foundTrack);
    if (!foundTrack) { fclose(f); m4a_close(d); return false; }
    d->file = f;
    return true;
}

void m4a_close(M4ADemuxer* d) {
    if (!d) return;
    if (d->file) { fclose(d->file); d->file = NULL; }
    free(d->sampleOffsets);
    free(d->sampleSizes);
    free(d->stts);
    free(d->coverData);
    memset(d, 0, sizeof(*d));
}

uint32_t m4a_read_sample(M4ADemuxer* d, uint8_t* dst, size_t maxBytes) {
    if (!d || !d->file || !dst || d->currentSample >= d->sampleCount) return 0;
    uint32_t sz = d->sampleSizes[d->currentSample];
    uint32_t off = d->sampleOffsets[d->currentSample++];
    if (sz == 0 || sz > maxBytes) return 0;
    fseek(d->file, (long)off, SEEK_SET);
    return (fread(dst, 1, sz, d->file) == sz) ? sz : 0;
}

float m4a_seek(M4ADemuxer* d, float seconds) {
    if (!d || d->sampleCount == 0 || d->timescale == 0) return 0.0f;
    if (seconds <= 0.0f) { d->currentSample = 0; return 0.0f; }

    uint64_t targetUnits = (uint64_t)((double)seconds * (double)d->timescale);
    uint64_t accumUnits = 0;
    uint32_t sampleIdx = 0;

    if (d->sttsCount > 0) {
        for (uint32_t i = 0; i < d->sttsCount; i++) {
            uint32_t cnt = d->stts[i].count, delta = d->stts[i].delta;
            if (delta == 0) { sampleIdx += cnt; continue; }
            uint64_t span = (uint64_t)cnt * (uint64_t)delta;
            if (accumUnits + span > targetUnits) {
                uint32_t step = (uint32_t)((targetUnits - accumUnits) / delta);
                sampleIdx += step;
                accumUnits += (uint64_t)step * (uint64_t)delta;
                break;
            }
            accumUnits += span;
            sampleIdx += cnt;
        }
    } else {
        uint64_t approx = (uint64_t)((double)seconds * (double)d->sampleRate / 1024.0);
        sampleIdx = (approx < d->sampleCount) ? (uint32_t)approx : (d->sampleCount - 1);
        accumUnits = targetUnits;
    }

    if (sampleIdx >= d->sampleCount) sampleIdx = d->sampleCount - 1;
    d->currentSample = sampleIdx;
    return (float)((double)accumUnits / (double)d->timescale);
}

bool m4a_read_metadata(const char* path,
                       char* title, size_t titleSz,
                       char* artist, size_t artistSz,
                       char* album, size_t albumSz,
                       float* outBpm, bool* outHasBpm,
                       uint8_t** outCover, size_t* outCoverSize) {
    if (!path) return false;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 64 * 1024);

    M4ADemuxer tmp;
    memset(&tmp, 0, sizeof(tmp));
    bool foundMoov = scan_m4a_moov(f, &tmp, false, NULL);
    fclose(f);

    if (title && titleSz > 0 && tmp.title[0] != '\0') snprintf(title, titleSz, "%s", tmp.title);
    if (artist && artistSz > 0 && tmp.artist[0] != '\0') snprintf(artist, artistSz, "%s", tmp.artist);
    if (album && albumSz > 0 && tmp.album[0] != '\0') snprintf(album, albumSz, "%s", tmp.album);
    if (outBpm && tmp.hasBpm) *outBpm = tmp.bpm;
    if (outHasBpm && tmp.hasBpm) *outHasBpm = true;
    if (outCover && outCoverSize) {
        *outCover = tmp.coverData;
        *outCoverSize = tmp.coverSize;
        tmp.coverData = NULL;
    }
    free(tmp.coverData);
    return foundMoov;
}

#define LIM_DELAY_LEN 144
#define LIM_DQ_CAP    148

typedef struct {
    uint32_t idx;
    float val;
} LimDqItem;

static float volumeLimHighRms = 0.0f;
static float volumeLimLoGain = 1.0f;
static float volumeLimHiFastGain = 1.0f;
static float volumeLimHiSlowGain = 1.0f;
static float limDcL = 0.0f, limDcR = 0.0f;
static float limLpL = 0.0f, limLpR = 0.0f;
static float limPresL = 0.0f, limPresR = 0.0f;
static float limDelayLoL[LIM_DELAY_LEN];
static float limDelayLoR[LIM_DELAY_LEN];
static float limDelayHiL[LIM_DELAY_LEN];
static float limDelayHiR[LIM_DELAY_LEN];
static int limDelayPos = 0;
static uint32_t limSampleIdx = 0;
static LimDqItem limDqLo[LIM_DQ_CAP];
static int limDqLoHead = 0, limDqLoCount = 0;
static LimDqItem limDqHi[LIM_DQ_CAP];
static int limDqHiHead = 0, limDqHiCount = 0;

static void reset_limiter_state(void) {
    volumeLimHighRms = 0.0f;
    volumeLimLoGain = 1.0f;
    volumeLimHiFastGain = 1.0f;
    volumeLimHiSlowGain = 1.0f;
    limDcL = 0.0f;
    limDcR = 0.0f;
    limLpL = 0.0f;
    limLpR = 0.0f;
    limPresL = 0.0f;
    limPresR = 0.0f;
    memset(limDelayLoL, 0, sizeof(limDelayLoL));
    memset(limDelayLoR, 0, sizeof(limDelayLoR));
    memset(limDelayHiL, 0, sizeof(limDelayHiL));
    memset(limDelayHiR, 0, sizeof(limDelayHiR));
    limDelayPos = 0;
    limSampleIdx = 0;
    limDqLoHead = 0;
    limDqLoCount = 0;
    limDqHiHead = 0;
    limDqHiCount = 0;
}

static void dq_push_window(LimDqItem* dq, int* head, int* count, uint32_t curIdx, float val) {
    while (*count > 0) {
        int back = (*head + *count - 1) % LIM_DQ_CAP;
        if (dq[back].val <= val) (*count)--;
        else break;
    }
    int ins = (*head + *count) % LIM_DQ_CAP;
    dq[ins].idx = curIdx;
    dq[ins].val = val;
    (*count)++;
    while (*count > 0 && (curIdx - dq[*head].idx) > LIM_DELAY_LEN) {
        *head = (*head + 1) % LIM_DQ_CAP;
        (*count)--;
    }
}

static void ear_destroyer_limiter(int16_t* dest, int frames, float gain) {
    if (!dest || frames <= 0) return;
    if (gain <= 1.0f) {
        reset_limiter_state();
        if (gain < 1.0f) {
            int32_t gfp = (int32_t)(gain * 32768.0f);
            int total = frames * 2;
            for (int i = 0; i < total; i++) dest[i] = (int16_t)(((int32_t)dest[i] * gfp) >> 15);
        }
        return;
    }

    if (gain > 2.5f) gain = 2.5f;

    float t = (gain - 1.0f) / 1.5f;
    float loDrive = 1.0f + t * 1.30f;
    float hiMinDrive = 1.0f + t * 2.00f;
    float hiMaxDrive = 1.0f + t * 3.50f;
    float targetHiRms = 0.24f + t * 0.40f;
    float presBoost = 0.18f * t;
    float sr = (currentSampleRate > 8000) ? (float)currentSampleRate : 44100.0f;
    float dcCoeff = 1.0f - expf(-2.0f * 3.14159265f * 50.0f / sr);
    float lpCoeff = 1.0f - expf(-2.0f * 3.14159265f * 190.0f / sr);
    float presCoeff = 1.0f - expf(-2.0f * 3.14159265f * 1600.0f / sr);
    float rmsAtk = 1.0f - expf(-1.0f / (0.018f * sr));
    float rmsRel = 1.0f - expf(-1.0f / (0.110f * sr));
    float loAtk = 1.0f - expf(-1.0f / (0.00055f * sr));
    float loRel = 1.0f - expf(-1.0f / (0.150f * sr));
    float hiFastAtk = 1.0f - expf(-1.0f / (0.00050f * sr));
    float hiFastRel = 1.0f - expf(-1.0f / (0.018f * sr));
    float hiSlowAtk = 1.0f - expf(-1.0f / (0.014f * sr));
    float hiSlowRel = 1.0f - expf(-1.0f / (0.085f * sr));

    float dcL = limDcL, dcR = limDcR;
    float lpL = limLpL, lpR = limLpR;
    float prL = limPresL, prR = limPresR;
    float hiRmsEnv = volumeLimHighRms;
    float loGain = volumeLimLoGain;
    float hiFastGain = volumeLimHiFastGain;
    float hiSlowGain = volumeLimHiSlowGain;
    float loCeil = 0.28f + 0.06f * t;
    const float hiCrestKnee = 0.86f;
    const float hiCrestSpan = 0.45f;

    for (int i = 0; i < frames; i++) {
        float l = (float)dest[i * 2] * (1.0f / 32768.0f);
        float r = (float)dest[i * 2 + 1] * (1.0f / 32768.0f);
        dcL += dcCoeff * (l - dcL);
        dcR += dcCoeff * (r - dcR);
        l -= dcL;
        r -= dcR;

        lpL += lpCoeff * (l - lpL);
        lpR += lpCoeff * (r - lpR);
        float inLoL = lpL * loDrive;
        float inLoR = lpR * loDrive;

        float midL = l - lpL;
        float midR = r - lpR;
        prL += presCoeff * (midL - prL);
        prR += presCoeff * (midR - prR);
        midL += (midL - prL) * presBoost;
        midR += (midR - prR) * presBoost;

        float hiSq = 0.5f * (midL * midL + midR * midR);
        hiRmsEnv += ((hiSq > hiRmsEnv) ? rmsAtk : rmsRel) * (hiSq - hiRmsEnv);
        float hiRms = sqrtf((hiRmsEnv > 1e-6f) ? hiRmsEnv : 1e-6f);
        float hiComp = targetHiRms / hiRms;
        if (hiComp < hiMinDrive) hiComp = hiMinDrive;
        if (hiComp > hiMaxDrive) hiComp = hiMaxDrive;

        float inHiL = midL * hiComp;
        float inHiR = midR * hiComp;
        if (inHiL > hiCrestKnee) inHiL = hiCrestKnee + hiCrestSpan * tanhf((inHiL - hiCrestKnee) / hiCrestSpan);
        else if (inHiL < -hiCrestKnee) inHiL = -hiCrestKnee - hiCrestSpan * tanhf((-inHiL - hiCrestKnee) / hiCrestSpan);
        if (inHiR > hiCrestKnee) inHiR = hiCrestKnee + hiCrestSpan * tanhf((inHiR - hiCrestKnee) / hiCrestSpan);
        else if (inHiR < -hiCrestKnee) inHiR = -hiCrestKnee - hiCrestSpan * tanhf((-inHiR - hiCrestKnee) / hiCrestSpan);

        float pkLo = fabsf(inLoL);
        float arLo = fabsf(inLoR);
        if (arLo > pkLo) pkLo = arLo;

        float pkHi = fabsf(inHiL);
        float arHi = fabsf(inHiR);
        if (arHi > pkHi) pkHi = arHi;

        uint32_t curIdx = limSampleIdx++;
        dq_push_window(limDqLo, &limDqLoHead, &limDqLoCount, curIdx, pkLo);
        dq_push_window(limDqHi, &limDqHiHead, &limDqHiCount, curIdx, pkHi);

        float winLo = (limDqLoCount > 0) ? limDqLo[limDqLoHead].val : pkLo;
        float winHi = (limDqHiCount > 0) ? limDqHi[limDqHiHead].val : pkHi;

        float targetLo = (winLo > loCeil) ? (loCeil / winLo) : 1.0f;
        loGain += ((targetLo < loGain) ? loAtk : loRel) * (targetLo - loGain);

        float loOutPeak = winLo * loGain;
        float hiAvail = 0.985f - loOutPeak;
        if (hiAvail < 0.66f) hiAvail = 0.66f;
        float targetHi = (winHi > hiAvail) ? (hiAvail / winHi) : 1.0f;

        hiFastGain += ((targetHi < hiFastGain) ? hiFastAtk : hiFastRel) * (targetHi - hiFastGain);
        hiSlowGain += ((targetHi < hiSlowGain) ? hiSlowAtk : hiSlowRel) * (targetHi - hiSlowGain);
        float useHiGain = (hiFastGain < hiSlowGain) ? hiFastGain : hiSlowGain;

        float outL = limDelayLoL[limDelayPos] * loGain + limDelayHiL[limDelayPos] * useHiGain;
        float outR = limDelayLoR[limDelayPos] * loGain + limDelayHiR[limDelayPos] * useHiGain;
        limDelayLoL[limDelayPos] = inLoL;
        limDelayLoR[limDelayPos] = inLoR;
        limDelayHiL[limDelayPos] = inHiL;
        limDelayHiR[limDelayPos] = inHiR;
        limDelayPos = (limDelayPos + 1) % LIM_DELAY_LEN;

        int32_t il = (int32_t)(outL * 32767.0f);
        int32_t ir = (int32_t)(outR * 32767.0f);
        if (il > 32767) il = 32767; else if (il < -32768) il = -32768;
        if (ir > 32767) ir = 32767; else if (ir < -32768) ir = -32768;
        dest[i * 2] = (int16_t)il;
        dest[i * 2 + 1] = (int16_t)ir;
    }

    limDcL = dcL;
    limDcR = dcR;
    limLpL = lpL;
    limLpR = lpR;
    limPresL = prL;
    limPresR = prR;
    volumeLimHighRms = hiRmsEnv;
    volumeLimLoGain = loGain;
    volumeLimHiFastGain = hiFastGain;
    volumeLimHiSlowGain = hiSlowGain;
}

static void fake_some_waveform_bars(void) {
    enum { NUM_WAVE_PINS = 16 };
    float pinPeaks[NUM_WAVE_PINS];
    unsigned int seed = (unsigned int)(songDuration * 1000.0f) ^ (unsigned int)hash_path_fnv64(currentTrackPath);
    if (seed == 0) seed = 12345;

    for (int p = 0; p < NUM_WAVE_PINS; p++) {
        float dyn = 0.35f + 0.45f * sinf(((float)p / (float)(NUM_WAVE_PINS - 1)) * 3.14159265f);
        if (p == 0 || p == NUM_WAVE_PINS - 1) dyn *= 0.4f;
        seed = seed * 1103515245u + 12345u;
        float val = dyn + (((float)((seed >> 16) & 0x7F) / 127.0f - 0.5f) * 0.28f);
        if (val < 0.15f) val = 0.15f;
        if (val > 0.95f) val = 0.95f;
        pinPeaks[p] = val;
    }

    if (currentFormat == FORMAT_WAV && isWavOpen && wavState.totalPCMFrameCount > 0) {
        drwav_uint64 total = wavState.totalPCMFrameCount;
        for (int p = 0; p < 8; p++) {
            drwav_seek_to_pcm_frame(&wavState, (drwav_uint64)((float)p / 8.0f * (float)total));
            drwav_uint64 rd = drwav_read_pcm_frames_s16(&wavState, 64, waveScanChunk);
            int32_t peak = 0;
            for (drwav_uint64 s = 0; s < rd * wavState.channels; s++) {
                int32_t a = abs(waveScanChunk[s]);
                if (a > peak) peak = a;
            }
            float norm = (float)peak / 32768.0f;
            if (norm > 0.12f) pinPeaks[p * 2] = norm;
        }
        drwav_seek_to_pcm_frame(&wavState, 0);
    }

    for (int i = 0; i < NUM_WAVE_SAMPLES; i++) {
        float t = (float)i / (float)(NUM_WAVE_SAMPLES - 1) * (float)(NUM_WAVE_PINS - 1);
        int p0 = (int)t, p1 = (p0 + 1 < NUM_WAVE_PINS) ? (p0 + 1) : p0;
        float sf = smooth_curve(t - (float)p0);
        float baseEnv = pinPeaks[p0] * (1.0f - sf) + pinPeaks[p1] * sf;
        float fine = sinf((float)i * 2.37f) * 0.20f + sinf((float)i * 0.73f) * 0.18f + sinf((float)i * 4.91f) * 0.12f;
        float jitter = ((float)((i * 37 + 13) % 23) / 23.0f - 0.5f) * 0.30f;
        float val = baseEnv + (fine + jitter) * baseEnv;
        if (val < 0.10f) val = 0.10f;
        if (val > 1.0f) val = 1.0f;
        fullSongWaveform[i] = val;
    }
}

void init_audio_stuff(void) {
    for (int i = 0; i < NUM_WAVE_BUFS; i++) {
        audioBuffer[i] = (int16_t*)linearAlloc(STREAM_BUF_SIZE);
        memset(&waveBuf[i], 0, sizeof(ndspWaveBuf));
        waveBuf[i].data_vaddr = audioBuffer[i];
        waveBuf[i].status = NDSP_WBUF_DONE;
    }
    mp3ReadBuffer = (uint8_t*)malloc(FILE_READ_CHUNK);
}

void nuke_audio_stuff(void) {
    kill_playback();
    for (int i = 0; i < NUM_WAVE_BUFS; i++) {
        if (audioBuffer[i]) { linearFree(audioBuffer[i]); audioBuffer[i] = NULL; }
    }
    if (hasPauseBgm) { ndspChnWaveBufClear(PAUSE_BGM_CHANNEL); hasPauseBgm = false; }
    for (int i = 0; i < PAUSE_NUM_BUFS; i++) {
        if (pauseBgmStreamBuf[i]) { linearFree(pauseBgmStreamBuf[i]); pauseBgmStreamBuf[i] = NULL; }
    }
    free(pauseBgmBuffer); pauseBgmBuffer = NULL;
    free(mp3ReadBuffer); mp3ReadBuffer = NULL;
}

static void reset_wavebuf_flags(void) {
    for (int i = 0; i < NUM_WAVE_BUFS; i++) {
        waveBuf[i].status = NDSP_WBUF_DONE;
        waveBufSamples[i] = 0;
        waveBufLoopWrap[i] = false;
        waveBufWrapSamples[i] = 0;
    }
    audioStreamEOF = false;
    trackFinished = false;
    seamlessRepeatWrapped = false;
}

static void arm_audio_channel(void) {
    ndspChnReset(AUDIO_CHANNEL);
    ndspChnSetInterp(AUDIO_CHANNEL, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(AUDIO_CHANNEL, (float)currentSampleRate);
    ndspChnSetFormat(AUDIO_CHANNEL, NDSP_FORMAT_STEREO_PCM16);
    float mix[12] = { 1.0f, 1.0f };
    ndspChnSetMix(AUDIO_CHANNEL, mix);
    reset_wavebuf_flags();
}

void kill_playback(void) {
    LightLock_Lock(&audioLock);

    ndspChnReset(AUDIO_CHANNEL);
    reset_wavebuf_flags();
    isPlaying = false;
    isPaused = false;
    samplesCompleted = 0;
    samplesFed = 0;
    reset_limiter_state();
    reset_bpm_stuff(true);
    songTime = 0.0f;
    songDuration = 0.0f;
    agustinaState = AGUSTINA_NOTHING;

    if (currentAudioFile) { fclose(currentAudioFile); currentAudioFile = NULL; }
    if (isWavOpen) { drwav_uninit(&wavState); isWavOpen = false; }
    if (flacState) { drflac_close(flacState); flacState = NULL; }
    if (flacFile) { fclose(flacFile); flacFile = NULL; }
    if (isOggOpen) { ov_clear(&oggFile); isOggOpen = false; }
    if (opusFile) { op_free(opusFile); opusFile = NULL; }
    if (isM4aOpen) { m4a_close(&m4aDemuxer); isM4aOpen = false; }
    if (aacDec) { NeAACDecClose(aacDec); aacDec = NULL; }

    currentFormat = FORMAT_NONE;
    mp3BufferLen = mp3BufferPos = 0;
    mp3PcmPos = mp3PcmCount = aacPcmPos = aacPcmCount = 0;

    LightLock_Unlock(&audioLock);
}

static size_t ihateflac_read(void* pUserData, void* pBufferOut, size_t bytesToRead) {
    return fread(pBufferOut, 1, bytesToRead, (FILE*)pUserData);
}

static drflac_bool32 ihateflac_seek(void* pUserData, int offset, drflac_seek_origin origin) {
    int whence = (origin == DRFLAC_SEEK_SET) ? SEEK_SET : ((origin == DRFLAC_SEEK_CUR) ? SEEK_CUR : SEEK_END);
    return (fseek((FILE*)pUserData, (long)offset, whence) == 0) ? DRFLAC_TRUE : DRFLAC_FALSE;
}

static drflac_bool32 ihateflac_tell(void* pUserData, drflac_int64* pCursor) {
    long pos = ftell((FILE*)pUserData);
    if (pos < 0) return DRFLAC_FALSE;
    *pCursor = (drflac_int64)pos;
    return DRFLAC_TRUE;
}

typedef struct {
    FILE* fp;
    long fileSize;
    long cursor;
    long cacheOffset;
    size_t cacheLen;
    uint8_t cacheBuf[32 * 1024];
} OggFastStream;

static OggFastStream oggFastStream;

static size_t ogg_cb_read(void* ptr, size_t size, size_t nmemb, void* datasource) {
    OggFastStream* s = (OggFastStream*)datasource;
    if (!s || !s->fp || !ptr || size == 0 || nmemb == 0 || s->cursor >= s->fileSize) return 0;
    size_t totalWanted = size * nmemb;
    size_t avail = (size_t)(s->fileSize - s->cursor);
    if (totalWanted > avail) totalWanted = avail;

    uint8_t* dst = (uint8_t*)ptr;
    size_t copied = 0;
    while (copied < totalWanted) {
        if (s->cursor >= s->cacheOffset && s->cursor < s->cacheOffset + (long)s->cacheLen) {
            size_t inOff = (size_t)(s->cursor - s->cacheOffset);
            size_t chunk = totalWanted - copied;
            if (chunk > s->cacheLen - inOff) chunk = s->cacheLen - inOff;
            memcpy(dst + copied, s->cacheBuf + inOff, chunk);
            s->cursor += (long)chunk;
            copied += chunk;
        } else {
            if (fseek(s->fp, s->cursor, SEEK_SET) != 0) break;
            s->cacheOffset = s->cursor;
            s->cacheLen = fread(s->cacheBuf, 1, sizeof(s->cacheBuf), s->fp);
            if (s->cacheLen == 0) break;
        }
    }
    return copied / size;
}

static int ogg_cb_seek(void* datasource, ogg_int64_t offset, int whence) {
    OggFastStream* s = (OggFastStream*)datasource;
    if (!s || !s->fp) return -1;
    long newPos = (whence == SEEK_SET) ? (long)offset
                : ((whence == SEEK_CUR) ? (s->cursor + (long)offset)
                : ((whence == SEEK_END) ? (s->fileSize + (long)offset) : -1));
    if (newPos < 0 || newPos > s->fileSize) return -1;
    s->cursor = newPos;
    return 0;
}

static int ogg_cb_close(void* datasource) {
    OggFastStream* s = (OggFastStream*)datasource;
    if (!s) return 0;
    if (s->fp) { fclose(s->fp); s->fp = NULL; }
    s->cacheLen = 0; s->cacheOffset = 0; s->cursor = 0;
    return 0;
}

static long ogg_cb_tell(void* datasource) {
    OggFastStream* s = (OggFastStream*)datasource;
    return s ? s->cursor : -1;
}

static const ov_callbacks oggFastCallbacks = { ogg_cb_read, ogg_cb_seek, ogg_cb_close, ogg_cb_tell };

static bool open_ogg_fast(const char* filePath, OggVorbis_File* outVf) {
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IONBF, 0);
    fseek(f, 0, SEEK_END);
    long fSize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fSize <= 0) { fclose(f); return false; }
    oggFastStream.fp = f;
    oggFastStream.fileSize = fSize;
    oggFastStream.cursor = 0;
    oggFastStream.cacheOffset = 0;
    oggFastStream.cacheLen = 0;
    if (ov_open_callbacks(&oggFastStream, outVf, NULL, 0, oggFastCallbacks) < 0) {
        ogg_cb_close(&oggFastStream);
        return false;
    }
    return true;
}

typedef struct {
    bool ok;
    int hz;
    int channels;
    float duration;
    long audioStartOffset;
    long dataStartOffset;
    long dataSize;
    int firstFrameOffset;
    size_t bufLen;
} Mp3ProbeInfo;

static void probe_mp3_file(FILE* f, bool loadGlobalTags, Mp3ProbeInfo* out) {
    memset(out, 0, sizeof(*out));
    if (!f || !mp3ReadBuffer) return;

    long audioStartOffset = 0;
    float id3TlenSec = 0.0f;
    if (loadGlobalTags) {
        parse_mp3_id3v2_meta_into(f, currentTrackTitle, sizeof(currentTrackTitle),
                                  currentTrackArtist, sizeof(currentTrackArtist),
                                  currentTrackAlbum, sizeof(currentTrackAlbum),
                                  &detectedBPM, &hasTrackBpmTag, &audioStartOffset, &id3TlenSec);
    } else {
        parse_mp3_id3v2_meta_into(f, NULL, 0, NULL, 0, NULL, 0, NULL, NULL, &audioStartOffset, &id3TlenSec);
    }
    fseek(f, audioStartOffset, SEEK_SET);

    uint8_t zeroSkip[512];
    while (true) {
        long posNow = ftell(f);
        size_t r = fread(zeroSkip, 1, sizeof(zeroSkip), f);
        if (r == 0) break;
        size_t nz = 0;
        while (nz < r && zeroSkip[nz] == 0) nz++;
        if (nz < r) {
            audioStartOffset = posNow + (long)nz;
            fseek(f, audioStartOffset, SEEK_SET);
            break;
        }
        audioStartOffset = posNow + (long)r;
    }

    mp3dec_t probeDec;
    mp3dec_init(&probeDec);
    size_t bufLen = fread(mp3ReadBuffer, 1, FILE_READ_CHUNK, f);
    size_t bufPos = 0;
    mp3dec_frame_info_t info;
    memset(&info, 0, sizeof(info));
    int16_t tempPcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int samples = 0, firstFrameOffset = 0;

    for (int tries = 0; tries < 64; tries++) {
        if (bufLen - bufPos < 4096 && !feof(f)) {
            size_t rem = bufLen - bufPos;
            if (rem > 0) memmove(mp3ReadBuffer, mp3ReadBuffer + bufPos, rem);
            size_t r = fread(mp3ReadBuffer + rem, 1, FILE_READ_CHUNK - rem, f);
            bufLen = rem + r;
            bufPos = 0;
            audioStartOffset = ftell(f) - (long)bufLen;
        }
        if (bufPos >= bufLen) break;
        samples = mp3dec_decode_frame(&probeDec, mp3ReadBuffer + bufPos, (int)(bufLen - bufPos), tempPcm, &info);
        if (samples > 0 && info.hz > 0) {
            firstFrameOffset = (int)bufPos + info.frame_offset;
            break;
        }
        if (info.frame_bytes > 0 && bufPos + (size_t)info.frame_bytes <= bufLen) bufPos += (size_t)info.frame_bytes;
        else break;
    }
    if (samples <= 0 || info.hz <= 0) return;

    float vbrDuration = 0.0f;
    int scanStart = firstFrameOffset;
    int scanEnd = (scanStart + 2048 < (int)bufLen) ? (scanStart + 2048) : (int)bufLen;
    int spf = 1152;
    if (scanStart + 4 <= (int)bufLen) {
        uint8_t b1 = mp3ReadBuffer[scanStart + 1];
        int verId = (b1 >> 3) & 3, layer = (b1 >> 1) & 3;
        if (layer == 3) spf = 384;
        else if (layer == 1 && verId != 3) spf = 576;
    }

    for (int k = scanStart; k + 18 <= scanEnd; k++) {
        if (memcmp(mp3ReadBuffer + k, "Xing", 4) == 0 || memcmp(mp3ReadBuffer + k, "Info", 4) == 0) {
            if (rd_be32(mp3ReadBuffer + k + 4) & 0x01) {
                uint32_t totalFrames = rd_be32(mp3ReadBuffer + k + 8);
                if (totalFrames > 0) vbrDuration = (float)((double)totalFrames * (double)spf / (double)info.hz);
            }
            break;
        }
        if (memcmp(mp3ReadBuffer + k, "VBRI", 4) == 0) {
            uint32_t totalFrames = rd_be32(mp3ReadBuffer + k + 14);
            if (totalFrames > 0) vbrDuration = (float)((double)totalFrames * (double)spf / (double)info.hz);
            break;
        }
    }

    fseek(f, 0, SEEK_END);
    long totalFileSz = ftell(f);
    long dataStart = audioStartOffset + firstFrameOffset;
    long dataSize = (totalFileSz >= dataStart) ? (totalFileSz - dataStart) : totalFileSz;

    float dur = 180.0f;
    if (vbrDuration > 0.5f) {
        dur = vbrDuration;
    } else if (id3TlenSec > 0.5f) {
        dur = id3TlenSec;
    } else {
        long brSum = 0; int brCnt = 0;
        size_t probePos = bufPos + (size_t)info.frame_bytes;
        mp3dec_t brDec;
        mp3dec_init(&brDec);
        for (int fIdx = 0; fIdx < 24 && probePos < bufLen; fIdx++) {
            mp3dec_frame_info_t pInfo;
            int ps = mp3dec_decode_frame(&brDec, mp3ReadBuffer + probePos, (int)(bufLen - probePos), NULL, &pInfo);
            if (pInfo.frame_bytes <= 0) break;
            if (ps > 0 && pInfo.bitrate_kbps > 0) { brSum += pInfo.bitrate_kbps; brCnt++; }
            probePos += (size_t)pInfo.frame_bytes;
        }
        int estBr = (brCnt > 0) ? (int)(brSum / brCnt) : info.bitrate_kbps;
        if (estBr > 0) dur = (float)((double)dataSize * 8.0 / ((double)estBr * 1000.0));
    }

    out->ok = true;
    out->hz = info.hz;
    out->channels = info.channels;
    out->duration = dur;
    out->audioStartOffset = audioStartOffset;
    out->dataStartOffset = dataStart;
    out->dataSize = dataSize;
    out->firstFrameOffset = firstFrameOffset;
    out->bufLen = bufLen;
}

static void init_track_defaults(const char* filePath, const char* fileName) {
    snprintf(currentTrackPath, sizeof(currentTrackPath), "%.*s", (int)(sizeof(currentTrackPath) - 1), filePath);
    snprintf(currentTrackName, sizeof(currentTrackName), "%.*s", (int)(sizeof(currentTrackName) - 1), fileName);

    char cleanTitle[256];
    nuke_weird_utf8_chars(fileName, cleanTitle, sizeof(cleanTitle));
    chop_ext_copy(cleanTitle, currentTrackTitle, sizeof(currentTrackTitle));
    if (currentTrackTitle[0] == '\0') strcpy(currentTrackTitle, "Audio Track");
    strcpy(currentTrackArtist, "3DS Music Library");
    strcpy(currentTrackAlbum, "Audio Collection");
    detectedBPM = 120.0f;
}

static int fill_audio_buffer(int16_t* dest, int samplesNeeded);

static void prefill_audio_bufs(void) {
    for (int pre = 0; pre < 2; pre++) {
        if (waveBuf[pre].status == NDSP_WBUF_DONE) {
            int s = fill_audio_buffer(audioBuffer[pre], SAMPLES_PER_BUF);
            if (s > 0) {
                DSP_FlushDataCache(audioBuffer[pre], (size_t)s * 2 * sizeof(int16_t));
                waveBuf[pre].nsamples = (u32)s;
                waveBufSamples[pre] = (u32)s;
                ndspChnWaveBufAdd(AUDIO_CHANNEL, &waveBuf[pre]);
            }
        }
    }
}

void peek_track_info(const char* filePath, const char* fileName) {
    if (!filePath || !fileName || filePath[0] == '\0' || fileName[0] == '\0') return;
    init_track_defaults(filePath, fileName);
    hasTrackBpmTag = false;
    songTime = 0.0f;
    songDuration = 0.0f;

    load_lrc_shit(filePath);
    LightLock_Lock(&lyricsLock);
    currentTrackGeneration++;
    downloadedLrcReady = false;
    hasPendingLyricsJob = false;
    snprintf(activeLyricsPath, sizeof(activeLyricsPath), "%s", filePath);
    LightLock_Unlock(&lyricsLock);
    grab_song_tags(filePath, fileName,
                   currentTrackTitle, sizeof(currentTrackTitle),
                   currentTrackArtist, sizeof(currentTrackArtist),
                   currentTrackAlbum, sizeof(currentTrackAlbum),
                   &detectedBPM, &hasTrackBpmTag);

    if (has_extension(fileName, ".mp3")) {
        FILE* f = fopen(filePath, "rb");
        if (f) {
            setvbuf(f, NULL, _IOFBF, 64 * 1024);
            Mp3ProbeInfo mp;
            probe_mp3_file(f, false, &mp);
            if (mp.ok) songDuration = mp.duration;
            fclose(f);
        }
    } else if (has_extension(fileName, ".wav")) {
        drwav w;
        if (drwav_init_file(&w, filePath, NULL)) {
            if (w.sampleRate > 0) songDuration = (float)((double)w.totalPCMFrameCount / (double)w.sampleRate);
            drwav_uninit(&w);
        }
    } else if (has_extension(fileName, ".flac")) {
        FILE* f = fopen(filePath, "rb");
        if (f) {
            uint8_t hdr[8], si[18];
            if (fread(hdr, 1, 8, f) == 8 && memcmp(hdr, "fLaC", 4) == 0 && (hdr[4] & 0x7F) == 0 &&
                (((uint32_t)hdr[5] << 16) | ((uint32_t)hdr[6] << 8) | hdr[7]) >= 18 && fread(si, 1, 18, f) == 18) {
                uint32_t sr = ((uint32_t)si[10] << 12) | ((uint32_t)si[11] << 4) | ((uint32_t)si[12] >> 4);
                uint64_t tot = ((uint64_t)(si[13] & 0x0F) << 32) | ((uint64_t)rd_be32(si + 14));
                if (sr > 0) songDuration = (float)((double)tot / (double)sr);
            }
            fclose(f);
        }
    } else if (has_extension(fileName, ".ogg")) {
        OggVorbis_File tmpOgg;
        if (open_ogg_fast(filePath, &tmpOgg)) {
            vorbis_info* vi = ov_info(&tmpOgg, -1);
            int sr = (vi && vi->rate > 0) ? (int)vi->rate : 44100;
            ogg_int64_t pcmTot = ov_pcm_total(&tmpOgg, -1);
            if (pcmTot > 0) songDuration = (float)((double)pcmTot / (double)sr);
            else { ogg_int64_t msTot = ov_time_total(&tmpOgg, -1); songDuration = (msTot > 0) ? (float)((double)msTot / 1000.0) : 180.0f; }
            ov_clear(&tmpOgg);
        }
    } else if (has_extension(fileName, ".opus")) {
        int err = 0;
        OggOpusFile* tmpOpus = op_open_file(filePath, &err);
        if (tmpOpus) {
            if (err == 0) {
                ogg_int64_t pcmTot = op_pcm_total(tmpOpus, -1);
                songDuration = (pcmTot > 0) ? ((float)pcmTot / 48000.0f) : 180.0f;
            }
            op_free(tmpOpus);
        }
    } else if (has_extension(fileName, ".m4a") || has_extension(fileName, ".mp4")) {
        M4ADemuxer tmpM4a;
        if (m4a_open(&tmpM4a, filePath)) {
            songDuration = (tmpM4a.durationSec > 0.0f) ? tmpM4a.durationSec : 180.0f;
            m4a_close(&tmpM4a);
        }
    } else if (has_extension(fileName, ".aac")) {
        FILE* f = fopen(filePath, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            long totalSz = ftell(f);
            long startOff = 0;
            float tlen = 0.0f;
            parse_mp3_id3v2_meta_into(f, NULL, 0, NULL, 0, NULL, 0, NULL, NULL, &startOff, &tlen);
            long dataSz = (totalSz > startOff) ? (totalSz - startOff) : 0;
            songDuration = (tlen > 0.5f) ? tlen : ((dataSz > 0) ? ((float)dataSz / 16000.0f) : 180.0f);
            fclose(f);
        }
    }
    fake_some_waveform_bars();
}

void play_song_now(const char* filePath, const char* fileName, int playIdx, TransitionDir transDirection) {
    if (lanTxActive) {
        snprintf(pairNoticeText, sizeof(pairNoticeText), "transferring...");
        pairNoticeTimer = 1.2f;
        return;
    }
    kill_playback();
    LightLock_Lock(&audioLock);

    init_track_defaults(filePath, fileName);
    load_lrc_shit(filePath);
    LightLock_Lock(&lyricsLock);
    currentTrackGeneration++;
    downloadedLrcReady = false;
    hasPendingLyricsJob = false;
    snprintf(activeLyricsPath, sizeof(activeLyricsPath), "%s", filePath);
    LightLock_Unlock(&lyricsLock);

    if (has_extension(fileName, ".mp3")) {
        currentAudioFile = fopen(filePath, "rb");
        if (!currentAudioFile) { LightLock_Unlock(&audioLock); return; }
        setvbuf(currentAudioFile, NULL, _IOFBF, 64 * 1024);

        Mp3ProbeInfo mp;
        probe_mp3_file(currentAudioFile, true, &mp);
        if (!mp.ok) {
            fclose(currentAudioFile); currentAudioFile = NULL;
            LightLock_Unlock(&audioLock);
            return;
        }
        currentSampleRate = mp.hz;
        currentChannels = mp.channels;
        songDuration = mp.duration;
        mp3DataStartOffset = mp.dataStartOffset;
        mp3DataSize = mp.dataSize;

        if (mp.audioStartOffset + (long)mp.bufLen > mp3DataStartOffset && mp.firstFrameOffset < (int)mp.bufLen) {
            size_t keep = mp.bufLen - (size_t)mp.firstFrameOffset;
            memmove(mp3ReadBuffer, mp3ReadBuffer + mp.firstFrameOffset, keep);
            mp3BufferLen = keep;
            fseek(currentAudioFile, mp.audioStartOffset + (long)(mp.firstFrameOffset + keep), SEEK_SET);
        } else {
            fseek(currentAudioFile, mp3DataStartOffset, SEEK_SET);
            mp3BufferLen = fread(mp3ReadBuffer, 1, FILE_READ_CHUNK, currentAudioFile);
        }
        mp3BufferPos = 0; mp3PcmPos = 0; mp3PcmCount = 0;
        mp3dec_init(&mp3d);
        currentFormat = FORMAT_MP3;
    } else if (has_extension(fileName, ".wav")) {
        if (!drwav_init_file(&wavState, filePath, NULL)) { LightLock_Unlock(&audioLock); return; }
        isWavOpen = true;
        currentSampleRate = (int)wavState.sampleRate;
        currentChannels = (int)wavState.channels;
        songDuration = (float)wavState.totalPCMFrameCount / (float)currentSampleRate;
        currentFormat = FORMAT_WAV;
    } else if (has_extension(fileName, ".flac")) { //im killing myself
        flacFile = fopen(filePath, "rb");
        if (!flacFile) { LightLock_Unlock(&audioLock); return; }
        setvbuf(flacFile, NULL, _IOFBF, 64 * 1024);
        flacState = drflac_open_with_metadata(ihateflac_read, ihateflac_seek, ihateflac_tell, ihateflac_meta_shit, flacFile, NULL);
        if (!flacState) { fclose(flacFile); flacFile = NULL; LightLock_Unlock(&audioLock); return; }
        currentSampleRate = (int)flacState->sampleRate;
        currentChannels = (int)flacState->channels;
        songDuration = (float)flacState->totalPCMFrameCount / (float)currentSampleRate;
        currentFormat = FORMAT_FLAC;
    } else if (has_extension(fileName, ".ogg")) {
        if (!open_ogg_fast(filePath, &oggFile)) { LightLock_Unlock(&audioLock); return; }
        isOggOpen = true;
        vorbis_info* vi = ov_info(&oggFile, -1);
        currentSampleRate = (vi && vi->rate > 0) ? (int)vi->rate : 44100;
        currentChannels = (vi && vi->channels > 0) ? (int)vi->channels : 2;
        ogg_int64_t pcmTot = ov_pcm_total(&oggFile, -1);
        if (pcmTot > 0 && currentSampleRate > 0) songDuration = (float)((double)pcmTot / (double)currentSampleRate);
        else { ogg_int64_t msTot = ov_time_total(&oggFile, -1); songDuration = (msTot > 0) ? (float)((double)msTot / 1000.0) : 180.0f; }
        vorbis_comment* vc = ov_comment(&oggFile, -1);
        if (vc) {
            parse_oggshits_array(vc->user_comments, vc->comment_lengths, vc->comments,
                                 currentTrackTitle, sizeof(currentTrackTitle),
                                 currentTrackArtist, sizeof(currentTrackArtist),
                                 currentTrackAlbum, sizeof(currentTrackAlbum),
                                 &detectedBPM, &hasTrackBpmTag);
        }
        currentFormat = FORMAT_OGG;
    } else if (has_extension(fileName, ".opus")) {
        int err = 0;
        opusFile = op_open_file(filePath, &err);
        if (!opusFile || err != 0) { if (opusFile) { op_free(opusFile); opusFile = NULL; } LightLock_Unlock(&audioLock); return; }
        currentSampleRate = 48000;
        currentChannels = 2;
        ogg_int64_t pcmTot = op_pcm_total(opusFile, -1);
        songDuration = (pcmTot > 0) ? ((float)pcmTot / 48000.0f) : 180.0f;
        const OpusTags* tags = op_tags(opusFile, -1);
        if (tags) {
            parse_oggshits_array(tags->user_comments, tags->comment_lengths, tags->comments,
                                 currentTrackTitle, sizeof(currentTrackTitle),
                                 currentTrackArtist, sizeof(currentTrackArtist),
                                 currentTrackAlbum, sizeof(currentTrackAlbum),
                                 &detectedBPM, &hasTrackBpmTag);
        }
        currentFormat = FORMAT_OPUS;
    } else if (has_extension(fileName, ".m4a") || has_extension(fileName, ".mp4")) {
        if (!m4a_open(&m4aDemuxer, filePath)) { LightLock_Unlock(&audioLock); return; }
        isM4aOpen = true;
        aacDec = NeAACDecOpen();
        if (!aacDec) { m4a_close(&m4aDemuxer); isM4aOpen = false; LightLock_Unlock(&audioLock); return; }
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(aacDec);
        cfg->outputFormat = FAAD_FMT_16BIT;
        NeAACDecSetConfiguration(aacDec, cfg);

        unsigned long sr = 0; unsigned char ch = 0;
        if ((signed char)NeAACDecInit2(aacDec, m4aDemuxer.asc, (unsigned long)m4aDemuxer.ascLen, &sr, &ch) < 0 || sr == 0) {
            NeAACDecClose(aacDec); aacDec = NULL;
            m4a_close(&m4aDemuxer); isM4aOpen = false;
            LightLock_Unlock(&audioLock);
            return;
        }
        currentSampleRate = (int)sr;
        currentChannels = (ch > 0) ? (int)ch : 2;
        songDuration = (m4aDemuxer.durationSec > 0.0f) ? m4aDemuxer.durationSec : 180.0f;
        if (m4aDemuxer.title[0]) snprintf(currentTrackTitle, sizeof(currentTrackTitle), "%s", m4aDemuxer.title);
        if (m4aDemuxer.artist[0]) snprintf(currentTrackArtist, sizeof(currentTrackArtist), "%s", m4aDemuxer.artist);
        if (m4aDemuxer.album[0]) snprintf(currentTrackAlbum, sizeof(currentTrackAlbum), "%s", m4aDemuxer.album);
        if (m4aDemuxer.hasBpm) { detectedBPM = m4aDemuxer.bpm; hasTrackBpmTag = true; }
        aacPcmPos = aacPcmCount = 0;
        currentFormat = FORMAT_M4A;
    } else if (has_extension(fileName, ".aac")) {
        currentAudioFile = fopen(filePath, "rb");
        if (!currentAudioFile) { LightLock_Unlock(&audioLock); return; }
        setvbuf(currentAudioFile, NULL, _IOFBF, 64 * 1024);

        fseek(currentAudioFile, 0, SEEK_END);
        long totalSz = ftell(currentAudioFile);
        long startOff = 0;
        float tlen = 0.0f;
        parse_mp3_id3v2_meta_into(currentAudioFile, currentTrackTitle, sizeof(currentTrackTitle),
                                  currentTrackArtist, sizeof(currentTrackArtist),
                                  currentTrackAlbum, sizeof(currentTrackAlbum),
                                  &detectedBPM, &hasTrackBpmTag, &startOff, &tlen);
        mp3DataStartOffset = startOff;
        mp3DataSize = (totalSz > startOff) ? (totalSz - startOff) : 0;

        fseek(currentAudioFile, mp3DataStartOffset, SEEK_SET);
        mp3BufferLen = fread(mp3ReadBuffer, 1, FILE_READ_CHUNK, currentAudioFile);
        mp3BufferPos = 0;

        aacDec = NeAACDecOpen();
        if (!aacDec || mp3BufferLen == 0) {
            if (aacDec) { NeAACDecClose(aacDec); aacDec = NULL; }
            fclose(currentAudioFile); currentAudioFile = NULL;
            LightLock_Unlock(&audioLock);
            return;
        }
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(aacDec);
        cfg->outputFormat = FAAD_FMT_16BIT;
        NeAACDecSetConfiguration(aacDec, cfg);

        unsigned long sr = 0; unsigned char ch = 0;
        long initBytes = NeAACDecInit(aacDec, mp3ReadBuffer, (unsigned long)mp3BufferLen, &sr, &ch);
        if (initBytes < 0 || sr == 0) {
            NeAACDecClose(aacDec); aacDec = NULL;
            fclose(currentAudioFile); currentAudioFile = NULL;
            LightLock_Unlock(&audioLock);
            return;
        }
        mp3BufferPos = (size_t)initBytes;
        currentSampleRate = (int)sr;
        currentChannels = (ch > 0) ? (int)ch : 2;
        songDuration = (tlen > 0.5f) ? tlen : ((mp3DataSize > 0) ? ((float)mp3DataSize / 16000.0f) : 180.0f);
        aacPcmPos = aacPcmCount = 0;
        currentFormat = FORMAT_AAC;
    } else {
        LightLock_Unlock(&audioLock);
        return;
    }

    fake_some_waveform_bars();
    LightLock_Unlock(&audioLock);

    int prevPlaying = playingFileIdx;
    playingFileIdx = playIdx;
    coverScrollCount = coverScrollPos = 0;

    if (prevPlaying == playIdx && hasCoverCurrent && slotSongIdx[slotCurrent] == playIdx) {
        coverTransDir = TRANS_NONE;
        coverTransProgress = 1.0f;
    } else if (transDirection != TRANS_NONE && prevPlaying >= 0 && prevPlaying != playIdx && playCount > 1 &&
               playIdx != find_next_song(prevPlaying, 1) && playIdx != find_next_song(prevPlaying, -1)) {
        int step = (playIdx > prevPlaying) ? 1 : -1;
        TransitionDir dir = (step > 0) ? TRANS_NEXT : TRANS_PREV;
        int tempList[MAX_FILES], tempCount = 0;
        for (int i = prevPlaying + step; (step > 0) ? (i <= playIdx) : (i >= playIdx); i += step) {
            if (!playList[i].is_dir) tempList[tempCount++] = i;
        }
        if (tempCount > 1) {
            int maxSteps = 6;
            if (tempCount <= maxSteps) {
                for (int k = 0; k < tempCount; k++) coverScrollQueue[k] = tempList[k];
                coverScrollCount = tempCount;
            } else {
                for (int k = 0; k < maxSteps - 1; k++) coverScrollQueue[k] = tempList[(k * (tempCount - 1)) / (maxSteps - 1)];
                coverScrollQueue[maxSteps - 1] = playIdx;
                coverScrollCount = maxSteps;
            }
            coverScrollDir = dir;
            slide_cover_slot(coverScrollQueue[0], coverScrollDir, true);
        } else {
            slide_cover_slot(playIdx, dir, false);
        }
    } else if (transDirection == TRANS_NEXT || transDirection == TRANS_PREV) {
        slide_cover_slot(playIdx, transDirection, false);
    } else {
        refresh_the_3_covers();
        coverTransDir = TRANS_NONE;
        coverTransProgress = 1.0f;
    }
    flag_state_dirty();

    LightLock_Lock(&audioLock);
    arm_audio_channel();
    samplesCompleted = 0;
    samplesFed = 0;
    reset_bpm_stuff(false);
    songTime = 0.0f;
    isPlaying = true;
    isPaused = false;
    lanTxShowCover = false;
    agustinaState = AGUSTINA_IDLE;
    prefill_audio_bufs();
    LightLock_Unlock(&audioLock);

    bool hasLocal = (lrcLineCount > 0) || has_local_lrc(currentTrackPath);
    LightLock_Lock(&lyricsLock);
    currentTrackGeneration++;
    downloadedLrcReady = false;
    lyricsDebugStatus[0] = '\0';
    snprintf(activeLyricsPath, sizeof(activeLyricsPath), "%s", currentTrackPath);
    if (!hasLocal) {
        memset(&pendingLyricsJob, 0, sizeof(pendingLyricsJob));
        snprintf(pendingLyricsJob.songPath, sizeof(pendingLyricsJob.songPath), "%s", currentTrackPath);
        snprintf(pendingLyricsJob.title, sizeof(pendingLyricsJob.title), "%s", currentTrackTitle);
        snprintf(pendingLyricsJob.artist, sizeof(pendingLyricsJob.artist), "%s", currentTrackArtist);
        snprintf(pendingLyricsJob.album, sizeof(pendingLyricsJob.album), "%s", currentTrackAlbum);
        pendingLyricsJob.durationSec = (int)(songDuration + 0.5f);
        pendingLyricsJob.generation = currentTrackGeneration;
        pendingLyricsJob.enqueueTimeMs = osGetTime();
        hasPendingLyricsJob = true;
    } else {
        hasPendingLyricsJob = false;
    }
    LightLock_Unlock(&lyricsLock);

    lastfm_scrobbled_track = false;
    lastfm_played_seconds = 0.0f;
    lastfm_track_start_ts = (u32)time(NULL);
    tell_lastfm_im_listening();
}

static inline int push_pcm_stereo(int16_t* dest, int written, int needed, const int16_t* src, int srcFrames, int srcCh, int* outConsumed) {
    int n = srcFrames;
    if (n > needed - written) n = needed - written;
    if (srcCh >= 2) {
        for (int i = 0; i < n; i++) {
            dest[(written + i) * 2]     = src[i * srcCh];
            dest[(written + i) * 2 + 1] = src[i * srcCh + 1];
        }
    } else {
        for (int i = 0; i < n; i++) {
            int16_t m = src[i];
            dest[(written + i) * 2] = m;
            dest[(written + i) * 2 + 1] = m;
        }
    }
    if (outConsumed) *outConsumed = n;
    return written + n;
}

static void refill_stream_chunk(void) {
    if (mp3BufferLen - mp3BufferPos < 4096 && currentAudioFile && !feof(currentAudioFile)) {
        size_t rem = mp3BufferLen - mp3BufferPos;
        if (rem > 0 && mp3BufferPos > 0) memmove(mp3ReadBuffer, mp3ReadBuffer + mp3BufferPos, rem);
        size_t r = fread(mp3ReadBuffer + rem, 1, FILE_READ_CHUNK - rem, currentAudioFile);
        mp3BufferLen = rem + r;
        mp3BufferPos = 0;
    }
}

static int fill_audio_buffer(int16_t* dest, int samplesNeeded) {
    int written = 0;

    if (currentFormat == FORMAT_MP3 && currentAudioFile) {
        if (mp3PcmPos < mp3PcmCount) {
            int took = 0;
            written = push_pcm_stereo(dest, written, samplesNeeded,
                                      mp3PcmResid + mp3PcmPos * mp3PcmChannels,
                                      mp3PcmCount - mp3PcmPos, mp3PcmChannels, &took);
            mp3PcmPos += took;
        }
        while (written < samplesNeeded && currentAudioFile) {
            refill_stream_chunk();
            if (mp3BufferLen <= mp3BufferPos) break;
            mp3dec_frame_info_t info;
            int s = mp3dec_decode_frame(&mp3d, mp3ReadBuffer + mp3BufferPos, (int)(mp3BufferLen - mp3BufferPos), mp3PcmResid, &info);
            mp3BufferPos += (size_t)info.frame_bytes;
            if (s > 0) {
                int took = 0;
                written = push_pcm_stereo(dest, written, samplesNeeded, mp3PcmResid, s, info.channels, &took);
                mp3PcmPos = (took < s) ? took : 0;
                mp3PcmCount = (took < s) ? s : 0;
                mp3PcmChannels = info.channels;
            } else if (info.frame_bytes == 0) {
                break;
            }
        }
    } else if (currentFormat == FORMAT_WAV && isWavOpen) {
        int16_t temp[512 * 2];
        while (written < samplesNeeded) {
            int toRead = (samplesNeeded - written > 512) ? 512 : (samplesNeeded - written);
            drwav_uint64 rd = drwav_read_pcm_frames_s16(&wavState, (drwav_uint64)toRead, temp);
            if (rd == 0) break;
            written = push_pcm_stereo(dest, written, samplesNeeded, temp, (int)rd, (int)wavState.channels, NULL);
        }
    } else if (currentFormat == FORMAT_FLAC && flacState) { //I HGATE FLAC OMFGGGG
        if (flacState->channels == 2) {
            written += (int)drflac_read_pcm_frames_s16(flacState, (drflac_uint64)(samplesNeeded - written), dest + (written * 2));
        } else {
            int16_t temp[512 * 2];
            while (written < samplesNeeded) {
                int toRead = (samplesNeeded - written > 512) ? 512 : (samplesNeeded - written);
                drflac_uint64 rd = drflac_read_pcm_frames_s16(flacState, (drflac_uint64)toRead, temp);
                if (rd == 0) break;
                written = push_pcm_stereo(dest, written, samplesNeeded, temp, (int)rd, 1, NULL);
            }
        }
    } else if (currentFormat == FORMAT_OGG && isOggOpen) {
        char temp[2048];
        int sec = 0;
        while (written < samplesNeeded) {
            int maxBytes = (samplesNeeded - written) * currentChannels * (int)sizeof(int16_t);
            if (maxBytes > (int)sizeof(temp)) maxBytes = (int)sizeof(temp);
            if (maxBytes <= 0) break;
            long bytes = ov_read(&oggFile, temp, maxBytes, &sec);
            if (bytes <= 0) break;
            int frames = (int)(bytes / (currentChannels * (int)sizeof(int16_t)));
            written = push_pcm_stereo(dest, written, samplesNeeded, (const int16_t*)temp, frames, currentChannels, NULL);
        }
    } else if (currentFormat == FORMAT_OPUS && opusFile) {
        int16_t temp[512 * 2];
        while (written < samplesNeeded) {
            int toRead = (samplesNeeded - written > 512) ? 512 : (samplesNeeded - written);
            int rd = op_read_stereo(opusFile, temp, toRead * 2);
            if (rd <= 0) break;
            written = push_pcm_stereo(dest, written, samplesNeeded, temp, rd, 2, NULL);
        }
    } else if ((currentFormat == FORMAT_M4A && isM4aOpen && aacDec) ||
               (currentFormat == FORMAT_AAC && currentAudioFile && aacDec)) {
        if (aacPcmPos < aacPcmCount) {
            int took = 0;
            written = push_pcm_stereo(dest, written, samplesNeeded,
                                      aacPcmResid + aacPcmPos * aacPcmChannels,
                                      aacPcmCount - aacPcmPos, aacPcmChannels, &took);
            aacPcmPos += took;
        }
        while (written < samplesNeeded) {
            NeAACDecFrameInfo fi;
            memset(&fi, 0, sizeof(fi));
            int16_t* decoded = NULL;

            if (currentFormat == FORMAT_M4A) {
                uint32_t pktSz = m4a_read_sample(&m4aDemuxer, aacPacketBuf, sizeof(aacPacketBuf));
                if (pktSz == 0) break;
                decoded = (int16_t*)NeAACDecDecode(aacDec, &fi, aacPacketBuf, (unsigned long)pktSz);
            } else {
                refill_stream_chunk();
                if (mp3BufferLen <= mp3BufferPos) break;
                decoded = (int16_t*)NeAACDecDecode(aacDec, &fi, mp3ReadBuffer + mp3BufferPos, (unsigned long)(mp3BufferLen - mp3BufferPos));
                if (fi.bytesconsumed > 0) {
                    mp3BufferPos += (size_t)fi.bytesconsumed;
                    if (mp3BufferPos > mp3BufferLen) mp3BufferPos = mp3BufferLen;
                } else if (fi.error != 0) {
                    mp3BufferPos++;
                    continue;
                } else {
                    break;
                }
            }
            if (fi.error != 0 || !decoded || fi.samples == 0 || fi.channels == 0) continue;

            int frames = (int)(fi.samples / fi.channels);
            if (frames > 4096) frames = 4096;
            int ch = (fi.channels > 2) ? 2 : (int)fi.channels;
            aacPcmChannels = ch;
            for (int f = 0; f < frames; f++) {
                if (ch == 2) {
                    aacPcmResid[f * 2]     = decoded[f * fi.channels];
                    aacPcmResid[f * 2 + 1] = decoded[f * fi.channels + 1];
                } else {
                    aacPcmResid[f] = decoded[f * fi.channels];
                }
            }
            int took = 0;
            written = push_pcm_stereo(dest, written, samplesNeeded, aacPcmResid, frames, ch, &took);
            aacPcmPos = (took < frames) ? took : 0;
            aacPcmCount = (took < frames) ? frames : 0;
        }
    }

    if (written > 0) {
        do_the_bpm_thingy(dest, written);
        ear_destroyer_limiter(dest, written, volumeGain);
    }
    if (written < samplesNeeded) {
        memset(dest + (written * 2), 0, (size_t)(samplesNeeded - written) * 2 * sizeof(int16_t));
    }
    return written;
}

static bool seek_decoder_pos(float* ioSec, uint64_t* ioFrame) {
    uint64_t targetFrame = *ioFrame;
    if (currentFormat == FORMAT_WAV && isWavOpen) {
        if (wavState.totalPCMFrameCount > 0 && targetFrame >= wavState.totalPCMFrameCount) targetFrame = wavState.totalPCMFrameCount - 1;
        *ioFrame = targetFrame;
        return drwav_seek_to_pcm_frame(&wavState, targetFrame) != 0;
    } else if (currentFormat == FORMAT_FLAC && flacState) {
        if (flacState->totalPCMFrameCount > 0 && targetFrame >= flacState->totalPCMFrameCount) targetFrame = flacState->totalPCMFrameCount - 1;
        *ioFrame = targetFrame;
        return drflac_seek_to_pcm_frame(flacState, targetFrame) != 0;
    } else if (currentFormat == FORMAT_OGG && isOggOpen) {
        return ov_pcm_seek(&oggFile, (ogg_int64_t)targetFrame) == 0;
    } else if (currentFormat == FORMAT_OPUS && opusFile) {
        return op_pcm_seek(opusFile, (ogg_int64_t)targetFrame) == 0;
    } else if (currentFormat == FORMAT_M4A && isM4aOpen && aacDec) {
        *ioSec = m4a_seek(&m4aDemuxer, *ioSec);
        *ioFrame = (uint64_t)((double)(*ioSec) * (double)currentSampleRate);
        NeAACDecPostSeekReset(aacDec, 1);
        aacPcmPos = aacPcmCount = 0;
        return true;
    } else if (currentFormat == FORMAT_AAC && currentAudioFile && aacDec) {
        long byteOff = mp3DataStartOffset;
        if (*ioSec > 0.0f && songDuration > 0.0f && mp3DataSize > 0) {
            byteOff += (long)(((double)(*ioSec) / (double)songDuration) * (double)mp3DataSize);
        }
        fseek(currentAudioFile, byteOff, SEEK_SET);
        mp3BufferLen = fread(mp3ReadBuffer, 1, FILE_READ_CHUNK, currentAudioFile);
        mp3BufferPos = 0;
        while (mp3BufferPos + 2 < mp3BufferLen) {
            if (mp3ReadBuffer[mp3BufferPos] == 0xFF && (mp3ReadBuffer[mp3BufferPos + 1] & 0xF0) == 0xF0) break;
            mp3BufferPos++;
        }
        NeAACDecPostSeekReset(aacDec, 1);
        aacPcmPos = aacPcmCount = 0;
        return true;
    } else if (currentFormat == FORMAT_MP3 && currentAudioFile) {
        long byteOff = mp3DataStartOffset;
        if (*ioSec > 0.0f && songDuration > 0.0f && mp3DataSize > 0) {
            byteOff += (long)(((double)(*ioSec) / (double)songDuration) * (double)mp3DataSize);
        }
        fseek(currentAudioFile, byteOff, SEEK_SET);
        mp3BufferLen = fread(mp3ReadBuffer, 1, FILE_READ_CHUNK, currentAudioFile);
        mp3BufferPos = 0; mp3PcmPos = 0; mp3PcmCount = 0;
        mp3dec_init(&mp3d);
        return true;
    }
    return false;
}

static void step_audio_buffers(void) {
    for (int i = 0; i < NUM_WAVE_BUFS; i++) {
        if (waveBuf[i].status != NDSP_WBUF_DONE) continue;
        if (waveBufSamples[i] > 0) {
            if (waveBufLoopWrap[i]) {
                u32 newLoopPlayed = (waveBufSamples[i] > waveBufWrapSamples[i]) ? (waveBufSamples[i] - waveBufWrapSamples[i]) : 0;
                samplesCompleted = (uint64_t)newLoopPlayed;
                waveBufLoopWrap[i] = false;
                waveBufWrapSamples[i] = 0;
                seamlessRepeatWrapped = true;
            } else {
                samplesCompleted += waveBufSamples[i];
            }
            waveBufSamples[i] = 0;
        }
        if (!audioStreamEOF) {
            int samples = fill_audio_buffer(audioBuffer[i], SAMPLES_PER_BUF);
            if (samples < SAMPLES_PER_BUF && repeatEnabled) {
                int tailSamples = samples;
                float zSec = 0.0f; uint64_t zFrame = 0;
                if (seek_decoder_pos(&zSec, &zFrame)) {
                    samplesFed = 0;
                    int headSamples = fill_audio_buffer(audioBuffer[i] + (tailSamples * 2), SAMPLES_PER_BUF - tailSamples);
                    samples = tailSamples + headSamples;
                    if (headSamples > 0) {
                        waveBufLoopWrap[i] = true;
                        waveBufWrapSamples[i] = (u32)tailSamples;
                    }
                }
            }
            if (samples > 0) {
                DSP_FlushDataCache(audioBuffer[i], (size_t)samples * 2 * sizeof(int16_t));
                waveBuf[i].nsamples = (u32)samples;
                waveBufSamples[i] = (u32)samples;
                ndspChnWaveBufAdd(AUDIO_CHANNEL, &waveBuf[i]);
            } else {
                audioStreamEOF = true;
            }
        }
    }

    if (audioStreamEOF && isPlaying) {
        bool anyBusy = false;
        for (int i = 0; i < NUM_WAVE_BUFS; i++) {
            if (waveBuf[i].status != NDSP_WBUF_DONE) { anyBusy = true; break; }
        }
        if (!anyBusy) { isPlaying = false; trackFinished = true; }
    }
}

static void step_pause_bgm_buffers(void) {
    if (!hasPauseBgm || !pauseBgmBuffer || pauseBgmTotalFrames == 0) return;
    for (int i = 0; i < PAUSE_NUM_BUFS; i++) {
        if (pauseBgmWaveBuf[i].status != NDSP_WBUF_DONE) continue;
        int16_t* dst = pauseBgmStreamBuf[i];
        u32 remaining = PAUSE_BUF_FRAMES, dstOff = 0;
        while (remaining > 0) {
            u32 avail = pauseBgmTotalFrames - pauseBgmCursor;
            u32 chunk = (remaining < avail) ? remaining : avail;
            memcpy(dst + (dstOff * pauseBgmChannels),
                   pauseBgmBuffer + (pauseBgmCursor * pauseBgmChannels),
                   (size_t)chunk * pauseBgmChannels * sizeof(int16_t));
            pauseBgmCursor += chunk;
            if (pauseBgmCursor >= pauseBgmTotalFrames) pauseBgmCursor = 0;
            dstOff += chunk;
            remaining -= chunk;
        }
        DSP_FlushDataCache(dst, PAUSE_BUF_FRAMES * pauseBgmChannels * sizeof(int16_t));
        pauseBgmWaveBuf[i].nsamples = PAUSE_BUF_FRAMES;
        ndspChnWaveBufAdd(PAUSE_BGM_CHANNEL, &pauseBgmWaveBuf[i]);
    }
}

void audio_thread_entry(void* arg) {
    (void)arg;
    while (audioThreadRun) {
        if (isAppSuspended) { svcSleepThread(25 * 1000 * 1000LL); continue; }
        if (isPlaying && !isPaused) {
            LightLock_Lock(&audioLock);
            if (!isAppSuspended && isPlaying && !isPaused) step_audio_buffers();
            LightLock_Unlock(&audioLock);
        } else if (hasPauseBgm && pauseBgmPlaying) {
            step_pause_bgm_buffers();
        }
        svcSleepThread(5 * 1000 * 1000LL);
    }
    threadExit(0);
}

void pump_audio_fallback(void) {
    if (audioThread != NULL || !isPlaying || isPaused) return;
    step_audio_buffers();
}

void jump_song_time(float targetSec) {
    if (!isPlaying || currentFormat == FORMAT_NONE || currentSampleRate <= 0) return;
    if (targetSec < 0.0f) targetSec = 0.0f;
    if (songDuration > 0.5f && targetSec > songDuration - 0.3f) targetSec = songDuration - 0.3f;

    LightLock_Lock(&audioLock);
    arm_audio_channel();

    uint64_t targetFrame = (uint64_t)((double)targetSec * (double)currentSampleRate);
    seek_decoder_pos(&targetSec, &targetFrame);

    samplesCompleted = targetFrame;
    samplesFed = targetFrame;
    reset_limiter_state();
    reset_bpm_stuff(false);
    lastDetectedBeatTime = targetSec;
    nextVisualBeatTime = targetSec;
    songTime = targetSec;
    currentLrcIndex = -1;
    lyricScrollPos = -1.0f;

    prefill_audio_bufs();
    if (isPaused) ndspChnSetPaused(AUDIO_CHANNEL, true);
    LightLock_Unlock(&audioLock);
}

void init_pause_bgm(void) {
    drwav wav;
    if (!drwav_init_file(&wav, "romfs:/pause_bg.wav", NULL)) return;
    if (wav.totalPCMFrameCount == 0 || wav.channels == 0) { drwav_uninit(&wav); return; }

    size_t dataBytes = (size_t)wav.totalPCMFrameCount * (size_t)wav.channels * sizeof(int16_t);
    pauseBgmBuffer = (int16_t*)malloc(dataBytes);
    if (!pauseBgmBuffer) { drwav_uninit(&wav); return; }

    drwav_uint64 framesRead = drwav_read_pcm_frames_s16(&wav, wav.totalPCMFrameCount, pauseBgmBuffer);
    u32 rate = wav.sampleRate;
    u16 ch = wav.channels;
    drwav_uninit(&wav);

    if (framesRead == 0) { free(pauseBgmBuffer); pauseBgmBuffer = NULL; return; }

    size_t bufBytes = PAUSE_BUF_FRAMES * ch * sizeof(int16_t);
    for (int i = 0; i < PAUSE_NUM_BUFS; i++) {
        pauseBgmStreamBuf[i] = (int16_t*)linearAlloc(bufBytes);
        if (!pauseBgmStreamBuf[i]) {
            for (int j = 0; j < i; j++) { linearFree(pauseBgmStreamBuf[j]); pauseBgmStreamBuf[j] = NULL; }
            free(pauseBgmBuffer); pauseBgmBuffer = NULL;
            return;
        }
        memset(&pauseBgmWaveBuf[i], 0, sizeof(ndspWaveBuf));
        pauseBgmWaveBuf[i].data_vaddr = pauseBgmStreamBuf[i];
        pauseBgmWaveBuf[i].status = NDSP_WBUF_DONE;
    }

    pauseBgmTotalFrames = (u32)framesRead;
    pauseBgmChannels = ch;
    pauseBgmCursor = 0;

    ndspChnReset(PAUSE_BGM_CHANNEL);
    ndspChnSetInterp(PAUSE_BGM_CHANNEL, NDSP_INTERP_POLYPHASE);
    ndspChnSetRate(PAUSE_BGM_CHANNEL, (float)rate);
    ndspChnSetFormat(PAUSE_BGM_CHANNEL, (ch == 2) ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {0};
    ndspChnSetMix(PAUSE_BGM_CHANNEL, mix);
    ndspChnSetPaused(PAUSE_BGM_CHANNEL, true);

    hasPauseBgm = true;
    pauseBgmPlaying = false;
    pauseBgmVol = 0.0f;
    pauseBgmLastSentVol = -1.0f;
}

void tick_pause_bgm(float dt) {
    if (!hasPauseBgm) return;
    bool shouldPlay = !lanTxActive && pauseBgmEnabled && !isAppSuspended && (!isPlaying || isPaused) && !is_any_lan_peer_playing();

    if (shouldPlay) {
        if (!pauseBgmPlaying) {
            pauseBgmVol = 0.0f;
            pauseBgmLastSentVol = 0.0f;
            float mix[12] = {0};
            ndspChnSetMix(PAUSE_BGM_CHANNEL, mix);
            ndspChnSetPaused(PAUSE_BGM_CHANNEL, false);
            pauseBgmPlaying = true;
        }
        float targetVol = 0.22f * ((volumeGain < 1.0f) ? volumeGain : 1.0f);
        float fadeRate = (targetVol > 0.001f) ? (targetVol / 30.0f) : 0.025f;
        if (pauseBgmVol < targetVol) {
            pauseBgmVol += fadeRate * dt;
            if (pauseBgmVol > targetVol) pauseBgmVol = targetVol;
        } else {
            pauseBgmVol = targetVol;
        }
        if (fabsf(pauseBgmVol - pauseBgmLastSentVol) >= 0.005f) {
            pauseBgmLastSentVol = pauseBgmVol;
            float mix[12] = { pauseBgmVol, pauseBgmVol };
            ndspChnSetMix(PAUSE_BGM_CHANNEL, mix);
        }
    } else if (pauseBgmPlaying) {
        pauseBgmPlaying = false;
        pauseBgmVol = 0.0f;
        pauseBgmLastSentVol = -1.0f;
        float mix[12] = {0};
        ndspChnSetMix(PAUSE_BGM_CHANNEL, mix);
        ndspChnSetPaused(PAUSE_BGM_CHANNEL, true);
    }
}

typedef struct {
    int16_t* buf;
    u32 frames;
    ndspWaveBuf waveBufs[6];
    int nextVoice;
    int baseChannel;
    int voices;
    float baseGain;
    float minGain;
    bool loaded;
} SfxBank;

static SfxBank squashSfxBank = {0};
static SfxBank clickSfxBank = {0};
static SfxBank volSfxBank = {0};
static SfxBank hiSfxBank = {0};
static SfxBank goodbyeSfxBank = {0};

static void load_sfx_bank(SfxBank* bank, const char* path, int baseChannel, int voices, float baseGain, float minGain) {
    memset(bank, 0, sizeof(*bank));
    bank->baseChannel = baseChannel;
    bank->voices = (voices > 6) ? 6 : voices;
    bank->baseGain = baseGain;
    bank->minGain = minGain;

    drwav wav;
    if (!drwav_init_file(&wav, path, NULL)) return;
    if (wav.totalPCMFrameCount == 0 || wav.channels == 0) { drwav_uninit(&wav); return; }

    size_t dataBytes = (size_t)wav.totalPCMFrameCount * (size_t)wav.channels * sizeof(int16_t);
    bank->buf = (int16_t*)linearAlloc(dataBytes);
    if (!bank->buf) { drwav_uninit(&wav); return; }

    drwav_uint64 framesRead = drwav_read_pcm_frames_s16(&wav, wav.totalPCMFrameCount, bank->buf);
    u32 rate = wav.sampleRate;
    u16 ch = wav.channels;
    drwav_uninit(&wav);

    if (framesRead == 0) { linearFree(bank->buf); bank->buf = NULL; return; }
    bank->frames = (u32)framesRead;
    size_t totalSamples = (size_t)framesRead * (size_t)ch;
    int32_t maxAbs = 0;
    for (size_t i = 0; i < totalSamples; i++) {
        int32_t a = (bank->buf[i] < 0) ? -(int32_t)bank->buf[i] : (int32_t)bank->buf[i];
        if (a > maxAbs) maxAbs = a;
    }
    if (maxAbs > 64 && maxAbs < 26000) {
        float boost = 27000.0f / (float)maxAbs;
        if (boost > 3.0f) boost = 3.0f;
        int32_t bfp = (int32_t)(boost * 1024.0f);
        for (size_t i = 0; i < totalSamples; i++) {
            int32_t s = ((int32_t)bank->buf[i] * bfp) >> 10;
            if (s > 32767) s = 32767;
            else if (s < -32768) s = -32768;
            bank->buf[i] = (int16_t)s;
        }
    }
    DSP_FlushDataCache(bank->buf, totalSamples * sizeof(int16_t));

    float mix[12] = { baseGain, baseGain };
    for (int v = 0; v < bank->voices; v++) {
        bank->waveBufs[v].data_vaddr = bank->buf;
        bank->waveBufs[v].nsamples = bank->frames;
        bank->waveBufs[v].status = NDSP_WBUF_FREE;

        int chn = baseChannel + v;
        ndspChnReset(chn);
        ndspChnSetInterp(chn, NDSP_INTERP_POLYPHASE);
        ndspChnSetRate(chn, (float)rate);
        ndspChnSetFormat(chn, (ch == 2) ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
        ndspChnSetMix(chn, mix);
    }
    bank->loaded = true;
}

static void play_sfx_bank(SfxBank* bank) {
    if (!uiSfxEnabled || !bank->loaded || !bank->buf || bank->frames == 0 || isAppSuspended) return;
    int v = bank->nextVoice;
    bank->nextVoice = (bank->nextVoice + 1) % bank->voices;
    int chn = bank->baseChannel + v;

    ndspChnWaveBufClear(chn);
    float effVol = (volumeGain < 0.0f) ? 0.0f : ((volumeGain > 1.0f) ? 1.0f : volumeGain);
    float vol = bank->baseGain * effVol;
    if (vol < bank->minGain) vol = bank->minGain;
    float mix[12] = { vol, vol };
    ndspChnSetMix(chn, mix);

    bank->waveBufs[v].status = NDSP_WBUF_FREE;
    bank->waveBufs[v].nsamples = bank->frames;
    ndspChnWaveBufAdd(chn, &bank->waveBufs[v]);
}

static void stop_sfx_bank(SfxBank* bank) {
    if (!bank->loaded) return;
    for (int v = 0; v < bank->voices; v++) ndspChnWaveBufClear(bank->baseChannel + v);
}

static void free_sfx_bank(SfxBank* bank) {
    if (bank->loaded) {
        for (int v = 0; v < bank->voices; v++) ndspChnWaveBufClear(bank->baseChannel + v);
        bank->loaded = false;
    }
    if (bank->buf) { linearFree(bank->buf); bank->buf = NULL; }
    bank->frames = 0;
}

void init_sfx_stuff(void) {
    load_sfx_bank(&squashSfxBank,  "romfs:/squash.wav",  SQUASH_SFX_CHANNEL,  SQUASH_SFX_VOICES,  0.62f, 0.0f);
    load_sfx_bank(&clickSfxBank,   "romfs:/click.wav",   CLICK_SFX_CHANNEL,   CLICK_SFX_VOICES,   0.52f, 0.0f);
    load_sfx_bank(&volSfxBank,     "romfs:/vol.wav",     VOL_SFX_CHANNEL,     VOL_SFX_VOICES,     0.52f, 0.0f);
    load_sfx_bank(&hiSfxBank,      "romfs:/hi.wav",      HI_SFX_CHANNEL,      HI_SFX_VOICES,      0.62f, 0.0f);
    load_sfx_bank(&goodbyeSfxBank, "romfs:/goodbye.wav", GOODBYE_SFX_CHANNEL, GOODBYE_SFX_VOICES, 0.62f, 0.0f);
}

void beep_squash_sfx(void)  { play_sfx_bank(&squashSfxBank); }
void beep_click_sfx(void)   { play_sfx_bank(&clickSfxBank); }
void beep_vol_sfx(void)     { play_sfx_bank(&volSfxBank); }
void beep_hi_sfx(void)      { stop_sfx_bank(&goodbyeSfxBank); play_sfx_bank(&hiSfxBank); }
void beep_goodbye_sfx(void) { stop_sfx_bank(&hiSfxBank); play_sfx_bank(&goodbyeSfxBank); }

void nuke_sfx_stuff(void) {
    free_sfx_bank(&squashSfxBank);
    free_sfx_bank(&clickSfxBank);
    free_sfx_bank(&volSfxBank);
    free_sfx_bank(&hiSfxBank);
    free_sfx_bank(&goodbyeSfxBank);
}
