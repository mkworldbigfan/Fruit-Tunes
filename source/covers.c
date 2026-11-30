#include "app_state.h"

typedef struct {
    uint32_t magic;
    uint32_t isLinear;
    size_t size;
    uint32_t pad;
} StbiAllocHdr;

static void* stbi_dual_malloc(size_t sz) {
    size_t total = sz + sizeof(StbiAllocHdr);
    StbiAllocHdr* h = (StbiAllocHdr*)malloc(total);
    uint32_t isLin = 0;
    if (!h) {
        h = (StbiAllocHdr*)linearAlloc(total);
        isLin = 1;
    }
    if (!h) return NULL;
    h->magic = 0x53544249u;
    h->isLinear = isLin;
    h->size = sz;
    h->pad = 0;
    return (void*)(h + 1);
}

static void stbi_dual_free(void* p) {
    if (!p) return;
    StbiAllocHdr* h = ((StbiAllocHdr*)p) - 1;
    if (h->magic != 0x53544249u) {
        free(p);
        return;
    }
    h->magic = 0;
    if (h->isLinear) linearFree(h);
    else free(h);
}

static void* stbi_dual_realloc(void* p, size_t newSz) {
    if (!p) return stbi_dual_malloc(newSz);
    if (newSz == 0) {
        stbi_dual_free(p);
        return NULL;
    }
    StbiAllocHdr* h = ((StbiAllocHdr*)p) - 1;
    if (h->magic != 0x53544249u) return realloc(p, newSz);
    if (!h->isLinear) {
        StbiAllocHdr* nh = (StbiAllocHdr*)realloc(h, newSz + sizeof(StbiAllocHdr));
        if (nh) {
            nh->size = newSz;
            return (void*)(nh + 1);
        }
    }
    void* np = stbi_dual_malloc(newSz);
    if (!np) return NULL;
    size_t copyLen = (h->size < newSz) ? h->size : newSz;
    memcpy(np, p, copyLen);
    stbi_dual_free(p);
    return np;
}

#define STBI_MALLOC(sz)        stbi_dual_malloc(sz)
#define STBI_REALLOC(p, newsz) stbi_dual_realloc(p, newsz)
#define STBI_FREE(p)           stbi_dual_free(p)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include "stb_image.h"

static inline uint32_t morton_interleave(uint32_t x, uint32_t y) {
    uint32_t i = 0;
    for (int bit = 0; bit < 3; bit++) {
        i |= ((x >> bit) & 1) << (bit * 2);
        i |= ((y >> bit) & 1) << (bit * 2 + 1);
    }
    return i;
}

void reupload_rgba8_to_tex(C3D_Tex* tex, const uint8_t* linear_rgba, int w, int h, int tex_w, int tex_h) {
    uint32_t* tiled = (uint32_t*)tex->data;
    if (!tiled) return;
    memset(tiled, 0, tex_w * tex_h * 4);

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int tile_x = x / 8;
            int tile_y = y / 8;
            int tiles_per_row = tex_w / 8;
            int tile_index = tile_y * tiles_per_row + tile_x;
            int in_tile_offset = morton_interleave(x % 8, y % 8);
            int dest_idx = tile_index * 64 + in_tile_offset;

            int src_idx = (y * w + x) * 4;
            uint8_t r = linear_rgba[src_idx + 0];
            uint8_t g = linear_rgba[src_idx + 1];
            uint8_t b = linear_rgba[src_idx + 2];
            uint8_t a = linear_rgba[src_idx + 3];

            tiled[dest_idx] = ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
        }
    }
    C3D_TexFlush(tex);
}

void upload_rgba8_to_tex(C3D_Tex* tex, const uint8_t* linear_rgba, int w, int h, int tex_w, int tex_h) {
    if (!C3D_TexInit(tex, tex_w, tex_h, GPU_RGBA8)) return;
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    reupload_rgba8_to_tex(tex, linear_rgba, w, h, tex_w, tex_h);
}


static void make_slop_cover(uint8_t* dst, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            float dx = x - 64.0f;
            float dy = y - 64.0f;
            float dist = sqrtf(dx*dx + dy*dy);
            int idx = (y * 128 + x) * 4;

            if (dist > 60.0f) {
                dst[idx+0] = 26; dst[idx+1] = 28; dst[idx+2] = 34; dst[idx+3] = 255;
            } else if (dist > 56.0f) {
                dst[idx+0] = 70; dst[idx+1] = 75; dst[idx+2] = 85; dst[idx+3] = 255;
            } else if (dist < 14.0f) {
                dst[idx+0] = accentR; dst[idx+1] = accentG; dst[idx+2] = accentB; dst[idx+3] = 255;
            } else {
                int ring = (int)(dist / 6.0f);
                uint8_t c = (ring % 2 == 0) ? 18 : 32;
                dst[idx+0] = c; dst[idx+1] = c; dst[idx+2] = c + 4; dst[idx+3] = 255;
            }
        }
    }
}

static void resize_to_128_comp(const uint8_t* src, int sw, int sh, int comp, uint8_t* dst) {
    for (int y = 0; y < 128; y++) {
        int sy0 = (y * sh) / 128;
        int sy1 = ((y + 1) * sh) / 128;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < 128; x++) {
            int sx0 = (x * sw) / 128;
            int sx1 = ((x + 1) * sw) / 128;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;

            int sr = 0, sg = 0, sb = 0, cnt = 0;
            int stepY = (sy1 - sy0 > 4) ? ((sy1 - sy0) / 4) : 1;
            int stepX = (sx1 - sx0 > 4) ? ((sx1 - sx0) / 4) : 1;
            for (int py = sy0; py < sy1; py += stepY) {
                for (int px = sx0; px < sx1; px += stepX) {
                    int sidx = (py * sw + px) * comp;
                    sr += src[sidx + 0];
                    sg += (comp >= 3) ? src[sidx + 1] : src[sidx + 0];
                    sb += (comp >= 3) ? src[sidx + 2] : src[sidx + 0];
                    cnt++;
                }
            }
            int didx = (y * 128 + x) * 4;
            dst[didx + 0] = (uint8_t)(sr / cnt);
            dst[didx + 1] = (uint8_t)(sg / cnt);
            dst[didx + 2] = (uint8_t)(sb / cnt);
            dst[didx + 3] = 255;
        }
    }
}

typedef struct {
    FILE* f;
    long startOff;
    size_t len;
    size_t pos;
} FileSliceCtx;

static int file_slice_read(void* user, char* data, int size) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    if (!c || !c->f || size <= 0 || c->pos >= c->len) return 0;
    size_t avail = c->len - c->pos;
    size_t toRead = ((size_t)size < avail) ? (size_t)size : avail;
    size_t got = fread(data, 1, toRead, c->f);
    c->pos += got;
    return (int)got;
}

static void file_slice_skip(void* user, int n) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    if (!c || !c->f || n == 0) return;
    long nextPos = (long)c->pos + (long)n;
    if (nextPos < 0) nextPos = 0;
    if ((size_t)nextPos > c->len) nextPos = (long)c->len;
    c->pos = (size_t)nextPos;
    fseek(c->f, c->startOff + nextPos, SEEK_SET);
}

static int file_slice_eof(void* user) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    return (!c || c->pos >= c->len || feof(c->f)) ? 1 : 0;
}

static const stbi_io_callbacks fileSliceCbs = {
    file_slice_read,
    file_slice_skip,
    file_slice_eof
};

typedef struct {
    int32_t minCode[17];
    int32_t maxCode[17];
    int32_t valPtr[17];
    uint8_t vals[256];
    bool valid;
} JdcHuff;

typedef struct {
    const uint8_t* mem;
    FILE* f;
    long fileStart;
    size_t len;
    size_t pos;
    uint8_t ioBuf[4096];
    size_t ioPos;
    size_t ioLen;
    uint32_t bitBuf;
    int bitCnt;
    bool hitMarker;
    uint8_t nextMarker;
} JdcReader;

static void jdc_init_mem(JdcReader* r, const uint8_t* data, size_t len) {
    memset(r, 0, sizeof(*r));
    r->mem = data;
    r->len = len;
}

static void jdc_init_file(JdcReader* r, FILE* f, long startOff, size_t len) {
    memset(r, 0, sizeof(*r));
    r->f = f;
    r->fileStart = startOff;
    r->len = len;
    fseek(f, startOff, SEEK_SET);
}

static int jdc_getc(JdcReader* r) {
    if (r->mem) {
        if (r->pos >= r->len) return -1;
        return r->mem[r->pos++];
    }
    if (r->ioPos >= r->ioLen) {
        if (r->pos >= r->len) return -1;
        size_t avail = r->len - r->pos;
        size_t want = (avail < sizeof(r->ioBuf)) ? avail : sizeof(r->ioBuf);
        r->ioLen = fread(r->ioBuf, 1, want, r->f);
        r->ioPos = 0;
        if (r->ioLen == 0) return -1;
    }
    r->pos++;
    return r->ioBuf[r->ioPos++];
}

static void jdc_skip(JdcReader* r, size_t n) {
    if (r->mem) {
        r->pos += n;
        if (r->pos > r->len) r->pos = r->len;
        return;
    }
    size_t remInBuf = r->ioLen - r->ioPos;
    if (n <= remInBuf) {
        r->ioPos += n;
        r->pos += n;
        return;
    }
    r->pos += n;
    if (r->pos > r->len) r->pos = r->len;
    r->ioPos = 0;
    r->ioLen = 0;
    fseek(r->f, r->fileStart + (long)r->pos, SEEK_SET);
}

static int jdc_get16(JdcReader* r) {
    int hi = jdc_getc(r);
    int lo = jdc_getc(r);
    if (hi < 0 || lo < 0) return -1;
    return (hi << 8) | lo;
}

static void jdc_reset_bits(JdcReader* r) {
    r->bitBuf = 0;
    r->bitCnt = 0;
    r->hitMarker = false;
    r->nextMarker = 0;
}

static void jdc_fill_bits(JdcReader* r, int need) {
    while (r->bitCnt < need) {
        if (r->hitMarker) {
            r->bitBuf <<= 8;
            r->bitCnt += 8;
            continue;
        }
        int c = jdc_getc(r);
        if (c < 0) {
            r->hitMarker = true;
            r->bitBuf <<= 8;
            r->bitCnt += 8;
            continue;
        }
        if (c == 0xFF) {
            int c2 = jdc_getc(r);
            while (c2 == 0xFF) c2 = jdc_getc(r);
            if (c2 == 0x00) {
                r->bitBuf = (r->bitBuf << 8) | 0xFFu;
                r->bitCnt += 8;
            } else if (c2 < 0) {
                r->hitMarker = true;
                r->bitBuf <<= 8;
                r->bitCnt += 8;
            } else {
                r->hitMarker = true;
                r->nextMarker = (uint8_t)c2;
                r->bitBuf <<= 8;
                r->bitCnt += 8;
            }
        } else {
            r->bitBuf = (r->bitBuf << 8) | (uint32_t)c;
            r->bitCnt += 8;
        }
    }
}

static int jdc_get_bits(JdcReader* r, int n) {
    if (n <= 0) return 0;
    jdc_fill_bits(r, n);
    r->bitCnt -= n;
    return (int)((r->bitBuf >> r->bitCnt) & ((1u << n) - 1u));
}

static int jdc_decode_huff(JdcReader* r, const JdcHuff* h) {
    if (!h || !h->valid) return -1;
    int32_t code = 0;
    for (int len = 1; len <= 16; len++) {
        jdc_fill_bits(r, 1);
        r->bitCnt--;
        code = (code << 1) | (int32_t)((r->bitBuf >> r->bitCnt) & 1u);
        if (code <= h->maxCode[len]) {
            int idx = h->valPtr[len] + (code - h->minCode[len]);
            if (idx >= 0 && idx < 256) return h->vals[idx];
            return -1;
        }
    }
    return -1;
}

static int jdc_extend(int v, int s) {
    if (s <= 0) return 0;
    int vt = 1 << (s - 1);
    if (v < vt) v += (-1 << s) + 1;
    return v;
}

static void jdc_consume_restart(JdcReader* r) {
    if (r->hitMarker && r->nextMarker >= 0xD0 && r->nextMarker <= 0xD7) {
        jdc_reset_bits(r);
        return;
    }
    jdc_reset_bits(r);
    int c;
    while ((c = jdc_getc(r)) >= 0) {
        if (c == 0xFF) {
            int c2 = jdc_getc(r);
            while (c2 == 0xFF) c2 = jdc_getc(r);
            if (c2 >= 0xD0 && c2 <= 0xD7) return;
            if (c2 != 0x00) {
                r->hitMarker = true;
                r->nextMarker = (uint8_t)c2;
                return;
            }
        }
    }
}

static bool decode_jpeg_dc_reader(JdcReader* r, uint8_t* outRgba128) {
    if (jdc_getc(r) != 0xFF || jdc_getc(r) != 0xD8) return false;

    uint16_t q0[4] = { 16, 16, 16, 16 };
    JdcHuff hDc[4];
    JdcHuff hAc[4];
    memset(hDc, 0, sizeof(hDc));
    memset(hAc, 0, sizeof(hAc));

    int imgW = 0, imgH = 0, nComp = 0;
    bool isProg = false;
    uint8_t compId[3] = {0};
    int hs[3] = {1, 1, 1};
    int vs[3] = {1, 1, 1};
    int tq[3] = {0, 0, 0};
    int maxH = 1, maxV = 1;
    int rstInterval = 0;

    int16_t* dcPlane[3] = { NULL, NULL, NULL };
    int planeW[3] = {0, 0, 0};
    int planeH[3] = {0, 0, 0};
    bool compGotDc[3] = { false, false, false };
    bool ok = false;

    while (true) {
        uint8_t m = 0;
        if (r->hitMarker && r->nextMarker != 0) {
            m = r->nextMarker;
            r->hitMarker = false;
            r->nextMarker = 0;
        } else {
            int c = jdc_getc(r);
            while (c >= 0 && c != 0xFF) c = jdc_getc(r);
            if (c < 0) break;
            do { c = jdc_getc(r); } while (c == 0xFF);
            if (c < 0) break;
            m = (uint8_t)c;
        }

        if (m == 0xD9) break;
        if (m == 0x00 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) continue;

        int segLen = jdc_get16(r);
        if (segLen < 2) break;
        size_t payload = (size_t)(segLen - 2);

        if (m == 0xDB) {
            size_t rem = payload;
            while (rem > 0) {
                int pqTq = jdc_getc(r);
                if (pqTq < 0) { rem = 0; break; }
                rem--;
                int pq = (pqTq >> 4) & 0xF;
                int id = pqTq & 0xF;
                size_t tblBytes = (pq == 0) ? 64 : 128;
                if (rem < tblBytes) { jdc_skip(r, rem); break; }
                int val0 = (pq == 0) ? jdc_getc(r) : jdc_get16(r);
                if (id < 4 && val0 > 0) q0[id] = (uint16_t)val0;
                jdc_skip(r, tblBytes - ((pq == 0) ? 1 : 2));
                rem -= tblBytes;
            }
        } else if (m == 0xC4) {
            size_t rem = payload;
            while (rem >= 17) {
                int tcTh = jdc_getc(r);
                if (tcTh < 0) break;
                rem--;
                int tc = (tcTh >> 4) & 0xF;
                int th = tcTh & 0xF;
                uint8_t counts[16];
                int sum = 0;
                for (int i = 0; i < 16; i++) {
                    int b = jdc_getc(r);
                    counts[i] = (b >= 0) ? (uint8_t)b : 0;
                    sum += counts[i];
                }
                rem -= 16;
                if (sum > 256 || (size_t)sum > rem) { jdc_skip(r, rem); break; }
                JdcHuff* h = (th < 4) ? ((tc == 0) ? &hDc[th] : &hAc[th]) : NULL;
                if (h) {
                    memset(h, 0, sizeof(*h));
                    int code = 0;
                    int idx = 0;
                    for (int len = 1; len <= 16; len++) {
                        if (counts[len - 1] == 0) {
                            h->maxCode[len] = -1;
                        } else {
                            h->valPtr[len] = idx;
                            h->minCode[len] = code;
                            for (int k = 0; k < counts[len - 1]; k++) {
                                int v = jdc_getc(r);
                                h->vals[idx++] = (v >= 0) ? (uint8_t)v : 0;
                            }
                            code += counts[len - 1];
                            h->maxCode[len] = code - 1;
                        }
                        code <<= 1;
                    }
                    h->valid = true;
                } else {
                    jdc_skip(r, (size_t)sum);
                }
                rem -= (size_t)sum;
            }
            if (rem > 0) jdc_skip(r, rem);
        } else if (m == 0xDD) {
            if (payload >= 2) {
                rstInterval = jdc_get16(r);
                if (payload > 2) jdc_skip(r, payload - 2);
            } else {
                jdc_skip(r, payload);
            }
        } else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
            if (payload < 6) break;
            isProg = (m == 0xC2);
            int prec = jdc_getc(r);
            imgH = jdc_get16(r);
            imgW = jdc_get16(r);
            nComp = jdc_getc(r);
            if (prec != 8 || imgW < 16 || imgH < 16 || imgW > 16384 || imgH > 16384 ||
                (nComp != 1 && nComp != 3) || payload < (size_t)(6 + nComp * 3)) {
                break;
            }
            maxH = 1;
            maxV = 1;
            for (int c = 0; c < nComp; c++) {
                compId[c] = (uint8_t)jdc_getc(r);
                int hv = jdc_getc(r);
                tq[c] = jdc_getc(r) & 3;
                hs[c] = (hv >> 4) & 0xF;
                vs[c] = hv & 0xF;
                if (hs[c] < 1 || hs[c] > 4 || vs[c] < 1 || vs[c] > 4) { nComp = 0; break; }
                if (hs[c] > maxH) maxH = hs[c];
                if (vs[c] > maxV) maxV = vs[c];
            }
            if (nComp == 0) break;
            if (payload > (size_t)(6 + nComp * 3)) jdc_skip(r, payload - (size_t)(6 + nComp * 3));

            int mcuW = (imgW + maxH * 8 - 1) / (maxH * 8);
            int mcuH = (imgH + maxV * 8 - 1) / (maxV * 8);
            bool allocOk = true;
            for (int c = 0; c < nComp; c++) {
                planeW[c] = mcuW * hs[c];
                planeH[c] = mcuH * vs[c];
                dcPlane[c] = (int16_t*)stbi_dual_malloc((size_t)planeW[c] * (size_t)planeH[c] * sizeof(int16_t));
                if (!dcPlane[c]) { allocOk = false; break; }
                memset(dcPlane[c], 0, (size_t)planeW[c] * (size_t)planeH[c] * sizeof(int16_t));
            }
            if (!allocOk) break;
        } else if (m == 0xDA) {
            if (nComp == 0 || payload < 4) break;
            int ns = jdc_getc(r);
            if (ns < 1 || ns > nComp || payload < (size_t)(1 + ns * 2 + 3)) break;
            int scanComp[3] = {0};
            int scanTd[3] = {0};
            int scanTa[3] = {0};
            bool mapOk = true;
            for (int s = 0; s < ns; s++) {
                int cid = jdc_getc(r);
                int tdta = jdc_getc(r);
                int idx = -1;
                for (int c = 0; c < nComp; c++) {
                    if (compId[c] == cid) { idx = c; break; }
                }
                if (idx < 0) { mapOk = false; break; }
                scanComp[s] = idx;
                scanTd[s] = (tdta >> 4) & 3;
                scanTa[s] = tdta & 3;
            }
            if (!mapOk) break;
            int ss = jdc_getc(r);
            int se = jdc_getc(r);
            int ahal = jdc_getc(r);
            int ah = (ahal >> 4) & 0xF;
            int al = ahal & 0xF;
            if (payload > (size_t)(1 + ns * 2 + 3)) jdc_skip(r, payload - (size_t)(1 + ns * 2 + 3));

            if (ss != 0 || ah != 0) {
                break;
            }

            jdc_reset_bits(r);
            int pred[3] = {0, 0, 0};
            int mcuW = (imgW + maxH * 8 - 1) / (maxH * 8);
            int mcuH = (imgH + maxV * 8 - 1) / (maxV * 8);
            int rstTodo = rstInterval;
            bool scanOk = true;

            if (ns == 1) {
                int c = scanComp[0];
                int bw = (imgW * hs[c] + maxH * 8 - 1) / (maxH * 8);
                int bh = (imgH * vs[c] + maxV * 8 - 1) / (maxV * 8);
                if (bw > planeW[c]) bw = planeW[c];
                if (bh > planeH[c]) bh = planeH[c];
                const JdcHuff* hd = &hDc[scanTd[0]];
                const JdcHuff* ha = &hAc[scanTa[0]];
                for (int by = 0; by < bh && scanOk; by++) {
                    for (int bx = 0; bx < bw; bx++) {
                        int sym = jdc_decode_huff(r, hd);
                        if (sym < 0 || sym > 15) { scanOk = false; break; }
                        int diff = jdc_extend(jdc_get_bits(r, sym), sym);
                        pred[c] += diff;
                        dcPlane[c][by * planeW[c] + bx] = (int16_t)(pred[c] << al);
                        if (!isProg && se > 0) {
                            int k = 1;
                            while (k <= se) {
                                int rs = jdc_decode_huff(r, ha);
                                if (rs < 0) { scanOk = false; break; }
                                if (rs == 0x00) break;
                                int run = (rs >> 4) & 0xF;
                                int sz = rs & 0xF;
                                if (sz == 0) {
                                    if (run == 15) k += 16;
                                    else break;
                                } else {
                                    k += run + 1;
                                    jdc_get_bits(r, sz);
                                }
                            }
                            if (!scanOk) break;
                        }
                        if (rstInterval > 0) {
                            rstTodo--;
                            if (rstTodo == 0 && (by + 1 < bh || bx + 1 < bw)) {
                                jdc_consume_restart(r);
                                pred[c] = 0;
                                rstTodo = rstInterval;
                            }
                        }
                    }
                }
                if (scanOk) compGotDc[c] = true;
            } else {
                for (int my = 0; my < mcuH && scanOk; my++) {
                    for (int mx = 0; mx < mcuW && scanOk; mx++) {
                        for (int s = 0; s < ns && scanOk; s++) {
                            int c = scanComp[s];
                            const JdcHuff* hd = &hDc[scanTd[s]];
                            const JdcHuff* ha = &hAc[scanTa[s]];
                            for (int vy = 0; vy < vs[c] && scanOk; vy++) {
                                for (int hx = 0; hx < hs[c]; hx++) {
                                    int sym = jdc_decode_huff(r, hd);
                                    if (sym < 0 || sym > 15) { scanOk = false; break; }
                                    int diff = jdc_extend(jdc_get_bits(r, sym), sym);
                                    pred[c] += diff;
                                    int bx = mx * hs[c] + hx;
                                    int by = my * vs[c] + vy;
                                    dcPlane[c][by * planeW[c] + bx] = (int16_t)(pred[c] << al);
                                    if (!isProg && se > 0) {
                                        int k = 1;
                                        while (k <= se) {
                                            int rs = jdc_decode_huff(r, ha);
                                            if (rs < 0) { scanOk = false; break; }
                                            if (rs == 0x00) break;
                                            int run = (rs >> 4) & 0xF;
                                            int sz = rs & 0xF;
                                            if (sz == 0) {
                                                if (run == 15) k += 16;
                                                else break;
                                            } else {
                                                k += run + 1;
                                                jdc_get_bits(r, sz);
                                            }
                                        }
                                        if (!scanOk) break;
                                    }
                                }
                            }
                        }
                        if (rstInterval > 0) {
                            rstTodo--;
                            if (rstTodo == 0 && (my + 1 < mcuH || mx + 1 < mcuW)) {
                                jdc_consume_restart(r);
                                pred[0] = pred[1] = pred[2] = 0;
                                rstTodo = rstInterval;
                            }
                        }
                    }
                }
                if (scanOk) {
                    for (int s = 0; s < ns; s++) compGotDc[scanComp[s]] = true;
                }
            }

            bool allDone = true;
            for (int c = 0; c < nComp; c++) {
                if (!compGotDc[c]) { allDone = false; break; }
            }
            if (allDone) {
                ok = true;
                break;
            }
        } else {
            jdc_skip(r, payload);
        }
    }

    if (ok && nComp > 0 && imgW > 0 && imgH > 0) {
        float scaleX[3], scaleY[3];
        int maxBx[3], maxBy[3];
        for (int c = 0; c < nComp; c++) {
            float fw = (float)imgW * (float)hs[c] / (float)(maxH * 8);
            float fh = (float)imgH * (float)vs[c] / (float)(maxV * 8);
            scaleX[c] = fw / 128.0f;
            scaleY[c] = fh / 128.0f;
            maxBx[c] = planeW[c] - 1;
            maxBy[c] = planeH[c] - 1;
        }
        for (int y = 0; y < 128; y++) {
            for (int x = 0; x < 128; x++) {
                float val[3] = { 128.0f, 128.0f, 128.0f };
                for (int c = 0; c < nComp; c++) {
                    float fx = ((float)x + 0.5f) * scaleX[c] - 0.5f;
                    float fy = ((float)y + 0.5f) * scaleY[c] - 0.5f;
                    if (fx < 0.0f) fx = 0.0f;
                    if (fy < 0.0f) fy = 0.0f;
                    int x0 = (int)fx;
                    int y0 = (int)fy;
                    int x1 = x0 + 1;
                    int y1 = y0 + 1;
                    if (x0 > maxBx[c]) x0 = maxBx[c];
                    if (y0 > maxBy[c]) y0 = maxBy[c];
                    if (x1 > maxBx[c]) x1 = maxBx[c];
                    if (y1 > maxBy[c]) y1 = maxBy[c];
                    float tx = fx - (float)x0;
                    float ty = fy - (float)y0;
                    if (tx < 0.0f) tx = 0.0f; else if (tx > 1.0f) tx = 1.0f;
                    if (ty < 0.0f) ty = 0.0f; else if (ty > 1.0f) ty = 1.0f;

                    int pw = planeW[c];
                    float s00 = (float)dcPlane[c][y0 * pw + x0];
                    float s10 = (float)dcPlane[c][y0 * pw + x1];
                    float s01 = (float)dcPlane[c][y1 * pw + x0];
                    float s11 = (float)dcPlane[c][y1 * pw + x1];
                    float top = s00 + (s10 - s00) * tx;
                    float bot = s01 + (s11 - s01) * tx;
                    float dc = top + (bot - top) * ty;
                    val[c] = 128.0f + dc * (float)q0[tq[c]] * 0.125f;
                }
                int rC, gC, bC;
                if (nComp == 1) {
                    rC = gC = bC = (int)(val[0] + 0.5f);
                } else if (compId[0] == 'R' && compId[1] == 'G' && compId[2] == 'B') {
                    rC = (int)(val[0] + 0.5f);
                    gC = (int)(val[1] + 0.5f);
                    bC = (int)(val[2] + 0.5f);
                } else {
                    float Y  = val[0];
                    float Cb = val[1] - 128.0f;
                    float Cr = val[2] - 128.0f;
                    rC = (int)(Y + 1.402f * Cr + 0.5f);
                    gC = (int)(Y - 0.344136f * Cb - 0.714136f * Cr + 0.5f);
                    bC = (int)(Y + 1.772f * Cb + 0.5f);
                }
                if (rC < 0) rC = 0; else if (rC > 255) rC = 255;
                if (gC < 0) gC = 0; else if (gC > 255) gC = 255;
                if (bC < 0) bC = 0; else if (bC > 255) bC = 255;
                int didx = (y * 128 + x) * 4;
                outRgba128[didx + 0] = (uint8_t)rC;
                outRgba128[didx + 1] = (uint8_t)gC;
                outRgba128[didx + 2] = (uint8_t)bC;
                outRgba128[didx + 3] = 255;
            }
        }
    }

    for (int c = 0; c < 3; c++) {
        if (dcPlane[c]) stbi_dual_free(dcPlane[c]);
    }
    return ok;
}

static bool decode_image_mem_to_128(const uint8_t* data, size_t len, uint8_t* outRgba128) {
    if (!data || len < 16 || !outRgba128) return false;
    bool isJpeg = (data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF);
    int w = 0, h = 0, comp = 0;
    if (isJpeg && stbi_info_from_memory(data, (int)len, &w, &h, &comp)) {
        if (w >= 1024 && h >= 1024) {
            JdcReader jr;
            jdc_init_mem(&jr, data, len);
            if (decode_jpeg_dc_reader(&jr, outRgba128)) return true;
        }
    }
    uint8_t* rgb = stbi_load_from_memory(data, (int)len, &w, &h, &comp, 3);
    if (rgb && w > 0 && h > 0) {
        resize_to_128_comp(rgb, w, h, 3, outRgba128);
        stbi_image_free(rgb);
        return true;
    }
    if (rgb) stbi_image_free(rgb);
    if (isJpeg) {
        JdcReader jr;
        jdc_init_mem(&jr, data, len);
        if (decode_jpeg_dc_reader(&jr, outRgba128)) return true;
    }
    return false;
}

static bool decode_image_file_slice_to_128(FILE* f, long startOff, size_t len, uint8_t* outRgba128) {
    if (!f || len < 16 || !outRgba128) return false;
    uint8_t magic[4] = {0};
    fseek(f, startOff, SEEK_SET);
    if (fread(magic, 1, 4, f) != 4) return false;
    bool isJpeg = (magic[0] == 0xFF && magic[1] == 0xD8 && magic[2] == 0xFF);

    FileSliceCtx ctx = { f, startOff, len, 0 };
    fseek(f, startOff, SEEK_SET);
    int w = 0, h = 0, comp = 0;
    if (isJpeg && stbi_info_from_callbacks(&fileSliceCbs, &ctx, &w, &h, &comp)) {
        if (w >= 1024 && h >= 1024) {
            JdcReader jr;
            jdc_init_file(&jr, f, startOff, len);
            if (decode_jpeg_dc_reader(&jr, outRgba128)) return true;
        }
    }

    ctx.pos = 0;
    fseek(f, startOff, SEEK_SET);
    uint8_t* rgb = stbi_load_from_callbacks(&fileSliceCbs, &ctx, &w, &h, &comp, 3);
    if (rgb && w > 0 && h > 0) {
        resize_to_128_comp(rgb, w, h, 3, outRgba128);
        stbi_image_free(rgb);
        return true;
    }
    if (rgb) stbi_image_free(rgb);
    if (isJpeg) {
        JdcReader jr;
        jdc_init_file(&jr, f, startOff, len);
        if (decode_jpeg_dc_reader(&jr, outRgba128)) return true;
    }
    return false;
}

static uint8_t* decode_base64_shit(const char* src, size_t srcLen, size_t* outLen) { //base64 shit
    if (!src || srcLen == 0) return NULL;
    static const int8_t b64_table[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1, 0,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    size_t allocSize = (srcLen * 3) / 4 + 4;
    uint8_t* out = (uint8_t*)stbi_dual_malloc(allocSize);
    if (!out) return NULL;
    size_t outPos = 0;
    uint32_t val = 0;
    int valb = -8;
    for (size_t i = 0; i < srcLen; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '=') break;
        int8_t v = b64_table[c];
        if (v < 0) continue;
        val = (val << 6) | (uint32_t)v;
        valb += 6;
        if (valb >= 0) {
            out[outPos++] = (uint8_t)((val >> valb) & 0xFF);
            valb -= 8;
        }
    }
    *outLen = outPos;
    return out;
}

static bool steal_flac_png_somehow(const char* filePath, uint8_t* outRgba128) { //HOW I DO TO MAKE IT DONT LOOK RED?????
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);
    uint8_t hdr[4];
    if (fread(hdr, 1, 4, f) != 4 || memcmp(hdr, "fLaC", 4) != 0) {
        fclose(f);
        return false;
    }
    bool isLast = false;
    bool ok = false;
    while (!isLast && !feof(f)) {
        uint8_t bHdr[4];
        if (fread(bHdr, 1, 4, f) != 4) break;
        isLast = (bHdr[0] & 0x80) != 0;
        uint8_t bType = bHdr[0] & 0x7F;
        uint32_t bLen = ((uint32_t)bHdr[1] << 16) | ((uint32_t)bHdr[2] << 8) | (uint32_t)bHdr[3];
        long blockStart = ftell(f);
        if (blockStart < 0) break;
        long blockEnd = blockStart + (long)bLen;

        if (bType == 6 && bLen > 32 && bLen <= 16 * 1024 * 1024) {
            uint8_t metaHdr[8];
            if (fread(metaHdr, 1, 8, f) == 8) {
                uint32_t mimeLen = ((uint32_t)metaHdr[4] << 24) | ((uint32_t)metaHdr[5] << 16) | ((uint32_t)metaHdr[6] << 8) | (uint32_t)metaHdr[7];
                if (mimeLen < bLen && fseek(f, (long)mimeLen, SEEK_CUR) == 0) {
                    uint8_t descHdr[4];
                    if (fread(descHdr, 1, 4, f) == 4) {
                        uint32_t descLen = ((uint32_t)descHdr[0] << 24) | ((uint32_t)descHdr[1] << 16) | ((uint32_t)descHdr[2] << 8) | (uint32_t)descHdr[3];
                        if (descLen < bLen && fseek(f, (long)descLen + 16, SEEK_CUR) == 0) {
                            uint8_t picLenHdr[4];
                            if (fread(picLenHdr, 1, 4, f) == 4) {
                                uint32_t picDataLen = ((uint32_t)picLenHdr[0] << 24) | ((uint32_t)picLenHdr[1] << 16) | ((uint32_t)picLenHdr[2] << 8) | (uint32_t)picLenHdr[3];
                                long picOff = ftell(f);
                                if (picDataLen > 16 && picOff >= 0 && picOff + (long)picDataLen <= blockEnd) {
                                    if (decode_image_file_slice_to_128(f, picOff, (size_t)picDataLen, outRgba128)) {
                                        ok = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (fseek(f, blockEnd, SEEK_SET) != 0) break;
    }
    fclose(f);
    return ok;
}

static bool decode_id3_img_slice(FILE* f, long imgOff, size_t imgLen, bool unsync, uint8_t* outRgba128) {
    if (!unsync) {
        return decode_image_file_slice_to_128(f, imgOff, imgLen, outRgba128);
    }
    if (imgLen < 16 || imgLen > 8 * 1024 * 1024) return false;
    uint8_t* raw = (uint8_t*)stbi_dual_malloc(imgLen);
    if (!raw) return false;
    fseek(f, imgOff, SEEK_SET);
    size_t got = fread(raw, 1, imgLen, f);
    if (got < 16) {
        stbi_dual_free(raw);
        return false;
    }
    size_t outPos = 0;
    for (size_t i = 0; i < got; i++) {
        raw[outPos++] = raw[i];
        if (raw[i] == 0xFF && i + 1 < got && raw[i + 1] == 0x00) {
            i++;
        }
    }
    bool ok = decode_image_mem_to_128(raw, outPos, outRgba128);
    stbi_dual_free(raw);
    return ok;
}

static bool is_img_magic4(const uint8_t* p) {
    return (p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) ||
           (p[0] == 0x89 && p[1] == 0x50 && p[2] == 0x4E && p[3] == 0x47);
}

static bool extract_mp3_cover(const char* filePath, uint8_t* outRgba128) {
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);

    uint8_t id3Hdr[10];
    if (fread(id3Hdr, 1, 10, f) != 10 || memcmp(id3Hdr, "ID3", 3) != 0) {
        fclose(f);
        return false;
    }
    uint8_t id3Ver = id3Hdr[3];
    uint8_t id3Flags = id3Hdr[5];
    bool tagUnsync = (id3Flags & 0x80) != 0;
    uint32_t tagSize = ((uint32_t)(id3Hdr[6] & 0x7F) << 21) |
                       ((uint32_t)(id3Hdr[7] & 0x7F) << 14) |
                       ((uint32_t)(id3Hdr[8] & 0x7F) << 7)  |
                       (uint32_t)(id3Hdr[9] & 0x7F);
    if (tagSize < 32 || tagSize > 24 * 1024 * 1024) {
        fclose(f);
        return false;
    }

    long tagStart = 10;
    long tagEnd = tagStart + (long)tagSize;
    long pos = tagStart;

    if ((id3Flags & 0x40) != 0 && (id3Ver == 3 || id3Ver == 4)) {
        uint8_t ext[4];
        if (fread(ext, 1, 4, f) == 4) {
            uint32_t extSize = 0;
            if (id3Ver == 4) {
                extSize = ((uint32_t)(ext[0] & 0x7F) << 21) |
                          ((uint32_t)(ext[1] & 0x7F) << 14) |
                          ((uint32_t)(ext[2] & 0x7F) << 7)  |
                          (uint32_t)(ext[3] & 0x7F);
                if (extSize >= 6 && pos + (long)extSize < tagEnd) pos += (long)extSize;
            } else {
                extSize = ((uint32_t)ext[0] << 24) | ((uint32_t)ext[1] << 16) |
                          ((uint32_t)ext[2] << 8)  | (uint32_t)ext[3];
                if (pos + 4 + (long)extSize < tagEnd) pos += 4 + (long)extSize;
            }
        }
    }

    int hdrSize = (id3Ver == 2) ? 6 : 10;
    while (pos + hdrSize < tagEnd) {
        if (fseek(f, pos, SEEK_SET) != 0) break;
        uint8_t fh[10];
        if (fread(fh, 1, (size_t)hdrSize, f) != (size_t)hdrSize) break;
        if (fh[0] == 0) break;

        uint32_t fSize = 0;
        bool isPicFrame = false;
        bool frameUnsync = tagUnsync;

        if (id3Ver == 2) {
            fSize = ((uint32_t)fh[3] << 16) | ((uint32_t)fh[4] << 8) | (uint32_t)fh[5];
            isPicFrame = (memcmp(fh, "PIC", 3) == 0);
        } else {
            if (id3Ver == 4 && ((fh[4] | fh[5] | fh[6] | fh[7]) & 0x80) == 0) {
                fSize = ((uint32_t)(fh[4] & 0x7F) << 21) |
                        ((uint32_t)(fh[5] & 0x7F) << 14) |
                        ((uint32_t)(fh[6] & 0x7F) << 7)  |
                        (uint32_t)(fh[7] & 0x7F);
            } else {
                fSize = ((uint32_t)fh[4] << 24) |
                        ((uint32_t)fh[5] << 16) |
                        ((uint32_t)fh[6] << 8)  |
                        (uint32_t)fh[7];
            }
            isPicFrame = (memcmp(fh, "APIC", 4) == 0);
            if (id3Ver == 4 && (fh[9] & 0x02) != 0) frameUnsync = true;
        }

        long frameDataOff = pos + hdrSize;
        if (fSize == 0 || frameDataOff >= tagEnd) break;
        if (frameDataOff + (long)fSize > tagEnd) fSize = (uint32_t)(tagEnd - frameDataOff);

        if (isPicFrame && fSize > 16) {
            uint8_t probe[512];
            size_t probeLen = (fSize < sizeof(probe)) ? (size_t)fSize : sizeof(probe);
            if (fread(probe, 1, probeLen, f) == probeLen) {
                for (size_t k = 0; k + 4 <= probeLen; k++) {
                    if (is_img_magic4(probe + k)) {
                        if (decode_id3_img_slice(f, frameDataOff + (long)k, (size_t)(fSize - k), frameUnsync, outRgba128)) {
                            fclose(f);
                            return true;
                        }
                        break;
                    }
                }
            }
        }
        pos = frameDataOff + (long)fSize;
    }

    uint8_t scanBuf[4096 + 4];
    long scanPos = tagStart;
    size_t carry = 0;
    int tries = 0;
    while (scanPos < tagEnd && tries < 8) {
        size_t toRead = (size_t)(tagEnd - scanPos);
        if (toRead > 4096) toRead = 4096;
        if (fseek(f, scanPos, SEEK_SET) != 0) break;
        size_t got = fread(scanBuf + carry, 1, toRead, f);
        if (got == 0) break;
        size_t total = carry + got;
        long baseOff = scanPos - (long)carry;

        for (size_t k = 0; k + 4 <= total; k++) {
            if (is_img_magic4(scanBuf + k)) {
                long foundOff = baseOff + (long)k;
                if (foundOff + 16 < tagEnd) {
                    tries++;
                    if (decode_id3_img_slice(f, foundOff, (size_t)(tagEnd - foundOff), tagUnsync, outRgba128)) {
                        fclose(f);
                        return true;
                    }
                    if (tries >= 8) break;
                }
            }
        }
        scanPos += (long)got;
        if (total >= 3) {
            scanBuf[0] = scanBuf[total - 3];
            scanBuf[1] = scanBuf[total - 2];
            scanBuf[2] = scanBuf[total - 1];
            carry = 3;
        } else {
            carry = 0;
        }
    }

    fclose(f);
    return false;
}

static bool decode_single_vorbis_picture_comment(const char* c, size_t clen, uint8_t* outRgba128) {
    if (!c || clen < 10) return false;
    bool ok = false;
    if (clen > 23 && strncasecmp(c, "METADATA_BLOCK_PICTURE=", 23) == 0) {
        size_t decLen = 0;
        uint8_t* dec = decode_base64_shit(c + 23, clen - 23, &decLen);
        if (dec) {
            if (decLen > 32) {
                uint32_t mimeLen = ((uint32_t)dec[4] << 24) | ((uint32_t)dec[5] << 16) | ((uint32_t)dec[6] << 8) | (uint32_t)dec[7];
                uint32_t descPos = 8 + mimeLen;
                if (mimeLen < decLen && descPos + 4 <= decLen) {
                    uint32_t descLen = ((uint32_t)dec[descPos] << 24) | ((uint32_t)dec[descPos+1] << 16) | ((uint32_t)dec[descPos+2] << 8) | (uint32_t)dec[descPos+3];
                    uint32_t picDataPos = descPos + 4 + descLen + 16;
                    if (descLen < decLen && picDataPos + 4 <= decLen) {
                        uint32_t picDataLen = ((uint32_t)dec[picDataPos] << 24) | ((uint32_t)dec[picDataPos+1] << 16) | ((uint32_t)dec[picDataPos+2] << 8) | (uint32_t)dec[picDataPos+3];
                        if (picDataLen > 16 && picDataPos + 4 + picDataLen <= decLen) {
                            ok = decode_image_mem_to_128(dec + picDataPos + 4, (size_t)picDataLen, outRgba128);
                        }
                    }
                }
            }
            stbi_dual_free(dec);
        }
    } else if (clen > 9 && strncasecmp(c, "COVERART=", 9) == 0) {
        size_t decLen = 0;
        uint8_t* dec = decode_base64_shit(c + 9, clen - 9, &decLen);
        if (dec) {
            if (decLen > 16) {
                ok = decode_image_mem_to_128(dec, decLen, outRgba128);
            }
            stbi_dual_free(dec);
        }
    }
    return ok;
}

typedef void (*OggCommentVisitor)(const char* comment, int len, void* userData);

bool ogg_scan(const char* filePath, size_t maxPacketBytes, OggCommentVisitor visitor, void* userData) {
    if (!filePath || !visitor) return false;
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);

    size_t pktCap = 8192;
    size_t pktLen = 0;
    uint8_t* pkt = (uint8_t*)stbi_dual_malloc(pktCap);
    if (!pkt) { fclose(f); return false; }

    int packetIndex = 0;
    bool packetDone = false;
    bool stopScan = false;
    uint8_t skipBuf[255];

    for (int page = 0; page < 2048 && !packetDone && !stopScan; page++) {
        uint8_t hdr[27];
        if (fread(hdr, 1, 27, f) != 27) break;
        if (memcmp(hdr, "OggS", 4) != 0) break;

        uint8_t nSegs = hdr[26];
        uint8_t segTable[255];
        if (nSegs > 0 && fread(segTable, 1, nSegs, f) != nSegs) break;

        for (int s = 0; s < (int)nSegs; s++) {
            uint8_t segLen = segTable[s];
            if (packetIndex == 0) {
                if (segLen > 0 && fread(skipBuf, 1, segLen, f) != segLen) { stopScan = true; break; }
                if (segLen < 255) packetIndex = 1;
            } else if (packetIndex == 1) {
                if (segLen > 0) {
                    if (pktLen + segLen > maxPacketBytes) { stopScan = true; break; }
                    if (pktLen + segLen > pktCap) {
                        size_t newCap = pktCap * 2;
                        while (newCap < pktLen + segLen) newCap *= 2;
                        if (newCap > maxPacketBytes) newCap = maxPacketBytes;
                        uint8_t* grown = (uint8_t*)stbi_dual_realloc(pkt, newCap);
                        if (!grown) { stopScan = true; break; }
                        pkt = grown;
                        pktCap = newCap;
                    }
                    if (fread(pkt + pktLen, 1, segLen, f) != segLen) { stopScan = true; break; }
                    pktLen += segLen;
                }
                if (segLen < 255) {
                    packetDone = true;
                    break;
                }
            }
        }
    }
    fclose(f);

    bool parsed = false;
    size_t pos = 0;
    if (pktLen >= 7 && memcmp(pkt, "\x03vorbis", 7) == 0) pos = 7;
    else if (pktLen >= 8 && memcmp(pkt, "OpusTags", 8) == 0) pos = 8;

    if (pos > 0 && pos + 4 <= pktLen) {
        uint32_t vendorLen = (uint32_t)pkt[pos] | ((uint32_t)pkt[pos+1] << 8) | ((uint32_t)pkt[pos+2] << 16) | ((uint32_t)pkt[pos+3] << 24);
        pos += 4;
        if (vendorLen <= pktLen - pos) {
            pos += vendorLen;
            if (pos + 4 <= pktLen) {
                uint32_t cnt = (uint32_t)pkt[pos] | ((uint32_t)pkt[pos+1] << 8) | ((uint32_t)pkt[pos+2] << 16) | ((uint32_t)pkt[pos+3] << 24);
                pos += 4;
                parsed = true;
                for (uint32_t i = 0; i < cnt && pos + 4 <= pktLen; i++) {
                    uint32_t clen = (uint32_t)pkt[pos] | ((uint32_t)pkt[pos+1] << 8) | ((uint32_t)pkt[pos+2] << 16) | ((uint32_t)pkt[pos+3] << 24);
                    pos += 4;
                    if (clen > pktLen - pos) break;
                    visitor((const char*)(pkt + pos), (int)clen, userData);
                    pos += clen;
                }
            }
        }
    }

    stbi_dual_free(pkt);
    return parsed;
}

typedef struct {
    uint8_t* outRgba128;
    bool ok;
} OggCoverVisitorCtx;

static void on_ogg_cover_comment(const char* comment, int len, void* userData) {
    OggCoverVisitorCtx* ctx = (OggCoverVisitorCtx*)userData;
    if (!ctx || ctx->ok) return;
    ctx->ok = decode_single_vorbis_picture_comment(comment, (size_t)len, ctx->outRgba128);
}

static bool extract_ogg_opus_cover(const char* filePath, uint8_t* outRgba128) {
    if (!filePath || !outRgba128) return false;
    OggCoverVisitorCtx ctx = { outRgba128, false };
    ogg_scan(filePath, 6 * 1024 * 1024, on_ogg_cover_comment, &ctx);
    return ctx.ok;
}

static bool extract_m4a_cover(const char* filePath, uint8_t* outRgba128) {
    if (!filePath || !outRgba128) return false;
    if (has_extension(filePath, ".aac")) {
        return extract_mp3_cover(filePath, outRgba128);
    }
    uint8_t* coverData = NULL;
    size_t coverSize = 0;
    if (!m4a_read_metadata(filePath, NULL, 0, NULL, 0, NULL, 0, NULL, NULL, &coverData, &coverSize)) {
        return false;
    }
    if (!coverData || coverSize == 0) {
        free(coverData);
        return false;
    }
    bool ok = decode_image_mem_to_128(coverData, coverSize, outRgba128);
    free(coverData);
    return ok;
}

static void build_cover_cache_path(const char* filePath, char* outPath, size_t outSz) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char* p = (const unsigned char*)filePath; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    snprintf(outPath, outSz, COVER_CACHE_DIR "/%016llx.cov", (unsigned long long)h);
}

static void update_slot_avg_color(C3D_Tex* tex, const uint8_t* rgba128) {
    int slot = -1;
    for (int s = 0; s < 4; s++) {
        if (&coverTextures[s] == tex) { slot = s; break; }
    }
    if (slot < 0) return;

    uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
    for (int i = 0; i < 128 * 128; i += 4) {
        uint8_t r = rgba128[i * 4];
        uint8_t g = rgba128[i * 4 + 1];
        uint8_t b = rgba128[i * 4 + 2];
        if ((int)r + (int)g + (int)b > 70) {
            int maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
            int minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
            int w = 1 + (maxc - minc) / 32;
            sr += (uint64_t)r * w;
            sg += (uint64_t)g * w;
            sb += (uint64_t)b * w;
            cnt += w;
        }
    }
    if (cnt > 0) {
        coverAvgR[slot] = (uint8_t)(sr / cnt);
        coverAvgG[slot] = (uint8_t)(sg / cnt);
        coverAvgB[slot] = (uint8_t)(sb / cnt);
    } else {
        coverAvgR[slot] = 255;
        coverAvgG[slot] = 255;
        coverAvgB[slot] = 255;
    }

    static uint8_t blurA[64 * 64 * 4];
    static uint8_t blurB[64 * 64 * 4];
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int ar = 0, ag = 0, ab = 0;
            for (int dy = 0; dy < 2; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    int si = ((y * 2 + dy) * 128 + (x * 2 + dx)) * 4;
                    ar += rgba128[si];
                    ag += rgba128[si + 1];
                    ab += rgba128[si + 2];
                }
            }
            int di = (y * 64 + x) * 4;
            blurA[di]     = (uint8_t)(ar >> 2);
            blurA[di + 1] = (uint8_t)(ag >> 2);
            blurA[di + 2] = (uint8_t)(ab >> 2);
            blurA[di + 3] = 255;
        }
    }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int ar = 0, ag = 0, ab = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int ny = y + dy;
                if (ny < 0) ny = 0; else if (ny > 63) ny = 63;
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx;
                    if (nx < 0) nx = 0; else if (nx > 63) nx = 63;
                    int si = (ny * 64 + nx) * 4;
                    ar += blurA[si];
                    ag += blurA[si + 1];
                    ab += blurA[si + 2];
                }
            }
            int di = (y * 64 + x) * 4;
            blurB[di]     = (uint8_t)(ar / 9);
            blurB[di + 1] = (uint8_t)(ag / 9);
            blurB[di + 2] = (uint8_t)(ab / 9);
            blurB[di + 3] = 255;
        }
    }
    if (coverBlurTextures[slot].data) {
        reupload_rgba8_to_tex(&coverBlurTextures[slot], blurB, 64, 64, 64, 64);
    } else {
        upload_rgba8_to_tex(&coverBlurTextures[slot], blurB, 64, 64, 64, 64);
    }
}

static void upload_or_reupload_cover_128(C3D_Tex* tex, bool* hasTex, const uint8_t* rgba128) {
    if (*hasTex && tex->data && tex->width == 128 && tex->height == 128) {
        reupload_rgba8_to_tex(tex, rgba128, 128, 128, 128, 128);
    } else {
        if (*hasTex) {
            C3D_TexDelete(tex);
            *hasTex = false;
        }
        upload_rgba8_to_tex(tex, rgba128, 128, 128, 128, 128);
        *hasTex = (tex->data != NULL);
    }
}

static bool decode_external_cover_file(const char* imgPath, uint8_t* outRgba128) {
    FILE* f = fopen(imgPath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long sz = ftell(f);
    if (sz <= 16 || sz > 24 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    bool ok = decode_image_file_slice_to_128(f, 0, (size_t)sz, outRgba128);
    fclose(f);
    return ok;
}

void load_song_cover_tex(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    char cachePath[128] = "";
    if (filePath && filePath[0] != '\0') {
        build_cover_cache_path(filePath, cachePath, sizeof(cachePath));
        FILE* cf = fopen(cachePath, "rb");
        if (cf) {
            size_t need = 128 * 128 * 4;
            if (fread(coverResizeBuf, 1, need, cf) == need) {
                fclose(cf);
                update_slot_avg_color(tex, coverResizeBuf);
                upload_or_reupload_cover_128(tex, hasTex, coverResizeBuf);
                return;
            }
            fclose(cf);
        }
    }

    bool decoded = false;

    if (filePath) {
        if (has_extension(filePath, ".flac")) {
            decoded = steal_flac_png_somehow(filePath, coverResizeBuf);
        } else if (has_extension(filePath, ".mp3")) {
            decoded = extract_mp3_cover(filePath, coverResizeBuf);
        } else if (has_extension(filePath, ".ogg") || has_extension(filePath, ".opus")) {
            decoded = extract_ogg_opus_cover(filePath, coverResizeBuf);
        } else if (has_extension(filePath, ".m4a") || has_extension(filePath, ".aac") || has_extension(filePath, ".mp4")) {
            decoded = extract_m4a_cover(filePath, coverResizeBuf);
        }
    }

    if (!decoded && filePath) {
        static char songImgPath[1280];
        snprintf(songImgPath, sizeof(songImgPath), "%s", filePath);
        char* extDot = strrchr(songImgPath, '.');
        char* lastSlash = strrchr(songImgPath, '/');
        if (extDot && (!lastSlash || extDot > lastSlash)) *extDot = '\0';
        const char* songExts[] = { ".jpg", ".png", ".jpeg", ".JPG", ".PNG", ".JPEG" };
        for (size_t e = 0; e < sizeof(songExts)/sizeof(songExts[0]); e++) {
            static char testSongPath[1296];
            snprintf(testSongPath, sizeof(testSongPath), "%s%s", songImgPath, songExts[e]);
            if (decode_external_cover_file(testSongPath, coverResizeBuf)) {
                decoded = true;
                break;
            }
        }
    }

    if (decoded) {
        update_slot_avg_color(tex, coverResizeBuf);
        upload_or_reupload_cover_128(tex, hasTex, coverResizeBuf);

        if (cachePath[0] != '\0') {
            if (!coverCacheDirReady) {
                mkdir("sdmc:/3ds", 0777);
                mkdir(APP_DATA_DIR, 0777);
                mkdir(COVER_CACHE_DIR, 0777);
                coverCacheDirReady = true;
            }
            FILE* cf = fopen(cachePath, "wb");
            if (cf) {
                fwrite(coverResizeBuf, 1, 128 * 128 * 4, cf);
                fclose(cf);
            }
        }
    } else {
        make_slop_cover(coverResizeBuf, accentR, accentG, accentB);
        update_slot_avg_color(tex, coverResizeBuf);
        upload_or_reupload_cover_128(tex, hasTex, coverResizeBuf);
    }
}

void refresh_the_3_covers(void) {
    if (playCount == 0) return;

    coverSubtex.width = 128;
    coverSubtex.height = 128;
    coverSubtex.left = 0.0f;
    coverSubtex.top = 1.0f;
    coverSubtex.right = 1.0f;
    coverSubtex.bottom = 0.0f;

    coverBlurSubtex.width = 64;
    coverBlurSubtex.height = 64;
    coverBlurSubtex.left = 0.0f;
    coverBlurSubtex.top = 1.0f;
    coverBlurSubtex.right = 1.0f;
    coverBlurSubtex.bottom = 0.0f;

    cover64Subtex = coverBlurSubtex;

    int baseIdx = playingFileIdx;
    if (baseIdx < 0 || baseIdx >= playCount || playList[baseIdx].is_dir) {
        baseIdx = find_next_song_index(0, 1);
        if (baseIdx < 0) return;
    }

    int prevIdx = find_next_song_index(baseIdx, -1);
    int nextIdx = find_next_song_index(baseIdx, 1);
    if (prevIdx < 0) prevIdx = baseIdx;
    if (nextIdx < 0) nextIdx = baseIdx;

    if (slotSongIdx[slotCurrent] != baseIdx || !hasCoverCurrent) {
        static char fpCurrent[1280];
        join_dir_path(fpCurrent, sizeof(fpCurrent), playDir, playList[baseIdx].name);
        load_song_cover_tex(fpCurrent, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
        slotSongIdx[slotCurrent] = baseIdx;
    }

    if (slotSongIdx[slotPrev] != prevIdx || !hasCoverPrev) {
        deferredPrevCoverIdx = prevIdx;
    } else {
        deferredPrevCoverIdx = -1;
    }

    if (slotSongIdx[slotNext] != nextIdx || !hasCoverNext) {
        deferredNextCoverIdx = nextIdx;
    } else {
        deferredNextCoverIdx = -1;
    }

    int prev2Idx = find_next_song_index(prevIdx, -1);
    int next2Idx = find_next_song_index(nextIdx, 1);
    deferredPrev2CoverIdx = (prev2Idx >= 0 && (peekPrev2SongIdx != prev2Idx || !hasPeekPrev2Tex)) ? prev2Idx : -1;
    deferredNext2CoverIdx = (next2Idx >= 0 && (peekNext2SongIdx != next2Idx || !hasPeekNext2Tex)) ? next2Idx : -1;
}

void load_song_cover_lowres(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    static uint8_t buf64[64 * 64 * 4];
    bool loaded128 = false;

    if (filePath && filePath[0] != '\0') {
        char cachePath[128] = "";
        build_cover_cache_path(filePath, cachePath, sizeof(cachePath));
        FILE* cf = fopen(cachePath, "rb");
        if (cf) {
            size_t need = 128 * 128 * 4;
            if (fread(coverResizeBuf, 1, need, cf) == need) {
                loaded128 = true;
            }
            fclose(cf);
        }
    }
    if (!loaded128) {
        make_slop_cover(coverResizeBuf, accentR, accentG, accentB);
    }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int si = ((y * 2) * 128 + (x * 2)) * 4;
            int di = (y * 64 + x) * 4;
            buf64[di]     = coverResizeBuf[si];
            buf64[di + 1] = coverResizeBuf[si + 1];
            buf64[di + 2] = coverResizeBuf[si + 2];
            buf64[di + 3] = 255;
        }
    }
    if (*hasTex && tex->data) {
        reupload_rgba8_to_tex(tex, buf64, 64, 64, 64, 64);
    } else {
        upload_rgba8_to_tex(tex, buf64, 64, 64, 64, 64);
        *hasTex = true;
    }
}

static void load_song_cover_fast(const char* filePath, C3D_Tex* tex, bool* hasTex) {
    char cachePath[128] = "";
    if (filePath && filePath[0] != '\0') {
        build_cover_cache_path(filePath, cachePath, sizeof(cachePath));
        FILE* cf = fopen(cachePath, "rb");
        if (cf) {
            size_t need = 128 * 128 * 4;
            if (fread(coverResizeBuf, 1, need, cf) == need) {
                fclose(cf);
                if (*hasTex && tex->data) {
                    reupload_rgba8_to_tex(tex, coverResizeBuf, 128, 128, 128, 128);
                } else {
                    upload_rgba8_to_tex(tex, coverResizeBuf, 128, 128, 128, 128);
                    *hasTex = true;
                }
                return;
            }
            fclose(cf);
        }
    }
    make_slop_cover(coverResizeBuf, 0, 220, 255);
    if (*hasTex && tex->data) {
        reupload_rgba8_to_tex(tex, coverResizeBuf, 128, 128, 128, 128);
    } else {
        upload_rgba8_to_tex(tex, coverResizeBuf, 128, 128, 128, 128);
        *hasTex = true;
    }
}

void advance_cover_slot_step(int targetSongIdx, TransitionDir dir, bool fastFlyBy) {
    if (targetSongIdx < 0 || targetSongIdx >= playCount) return;

    if (dir == TRANS_NEXT) {
        int recycledSlot = slotPrev;
        slotOld = slotCurrent;
        slotPrev = slotCurrent;
        slotCurrent = slotNext;
        slotNext = recycledSlot;
    } else if (dir == TRANS_PREV) {
        int recycledSlot = slotNext;
        slotOld = slotCurrent;
        slotNext = slotCurrent;
        slotCurrent = slotPrev;
        slotPrev = recycledSlot;
    }

    if (fastFlyBy) {
        deferredNextCoverIdx = -1;
        deferredPrevCoverIdx = -1;
        deferredNext2CoverIdx = -1;
        deferredPrev2CoverIdx = -1;
        if (slotSongIdx[slotCurrent] != targetSongIdx || !hasCoverCurrent) {
            static char fpCurr[1280];
            join_dir_path(fpCurr, sizeof(fpCurr), playDir, playList[targetSongIdx].name);
            load_song_cover_fast(fpCurr, &coverTexCurrent, &hasCoverCurrent);
            slotSongIdx[slotCurrent] = targetSongIdx;
        }
    } else {
        int prevIdx = find_next_song_index(targetSongIdx, -1);
        int nextIdx = find_next_song_index(targetSongIdx, 1);
        if (prevIdx < 0) prevIdx = targetSongIdx;
        if (nextIdx < 0) nextIdx = targetSongIdx;
        deferredNextCoverIdx = nextIdx;
        deferredPrevCoverIdx = prevIdx;

        int prev2Idx = find_next_song_index(prevIdx, -1);
        int next2Idx = find_next_song_index(nextIdx, 1);
        deferredPrev2CoverIdx = (prev2Idx >= 0) ? prev2Idx : -1;
        deferredNext2CoverIdx = (next2Idx >= 0) ? next2Idx : -1;

        if (slotSongIdx[slotCurrent] != targetSongIdx || !hasCoverCurrent) {
            static char fpCurr[1280];
            join_dir_path(fpCurr, sizeof(fpCurr), playDir, playList[targetSongIdx].name);
            load_song_cover_tex(fpCurr, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
            slotSongIdx[slotCurrent] = targetSongIdx;
        } else if (coverBlurTextures[slotCurrent].data == NULL) {
            static char fpCurr[1280];
            join_dir_path(fpCurr, sizeof(fpCurr), playDir, playList[targetSongIdx].name);
            load_song_cover_tex(fpCurr, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
        }
    }
    coverTransDir = dir;
    coverTransProgress = (dir == TRANS_NONE) ? 1.0f : 0.0f;
}

