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
    if (h->magic != 0x53544249u) { free(p); return; }
    h->magic = 0;
    if (h->isLinear) linearFree(h);
    else free(h);
}

static void* stbi_dual_realloc(void* p, size_t newSz) {
    if (!p) return stbi_dual_malloc(newSz);
    if (newSz == 0) { stbi_dual_free(p); return NULL; }
    StbiAllocHdr* h = ((StbiAllocHdr*)p) - 1;
    if (h->magic != 0x53544249u) return realloc(p, newSz);
    if (!h->isLinear) {
        StbiAllocHdr* nh = (StbiAllocHdr*)realloc(h, newSz + sizeof(StbiAllocHdr));
        if (nh) { nh->size = newSz; return (void*)(nh + 1); }
    }
    void* np = stbi_dual_malloc(newSz);
    if (!np) return NULL;
    memcpy(np, p, (h->size < newSz) ? h->size : newSz);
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

static uint8_t coverResizeBuf[128 * 128 * 4];
static bool coverCacheDirReady = false;
static uint16_t coverSlot565[4][64 * 64];
static uint32_t coverSlotRev[4] = { 0, 0, 0, 0 };
static uint32_t coverSlotGen = 1;

static inline uint32_t swizzle_morton8(uint32_t x, uint32_t y) {
    uint32_t i = 0;
    for (int bit = 0; bit < 3; bit++) {
        i |= ((x >> bit) & 1) << (bit * 2);
        i |= ((y >> bit) & 1) << (bit * 2 + 1);
    }
    return i;
}

void put_rgba8_in_tex(C3D_Tex* tex, bool* hasTex, const uint8_t* linear_rgba, int w, int h, int tex_w, int tex_h) {
    if (!tex || !linear_rgba) return;
    bool reuse = (tex->data != NULL && tex->width == tex_w && tex->height == tex_h && (!hasTex || *hasTex));
    if (!reuse) {
        if (tex->data && (!hasTex || *hasTex)) {
            C3D_TexDelete(tex);
        }
        if (hasTex) *hasTex = false;
        if (!C3D_TexInit(tex, tex_w, tex_h, GPU_RGBA8)) return;
        C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    }

    uint32_t* tiled = (uint32_t*)tex->data;
    if (!tiled) return;
    memset(tiled, 0, (size_t)tex_w * (size_t)tex_h * 4);

    int tilesPerRow = tex_w / 8;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int tileIdx = (y / 8) * tilesPerRow + (x / 8);
            int dstIdx = tileIdx * 64 + (int)swizzle_morton8((uint32_t)(x & 7), (uint32_t)(y & 7));
            int srcIdx = (y * w + x) * 4;
            tiled[dstIdx] = ((uint32_t)linear_rgba[srcIdx + 0] << 24) |
                            ((uint32_t)linear_rgba[srcIdx + 1] << 16) |
                            ((uint32_t)linear_rgba[srcIdx + 2] << 8)  |
                            (uint32_t)linear_rgba[srcIdx + 3];
        }
    }
    C3D_TexFlush(tex);
    if (hasTex) *hasTex = true;
}

static uint8_t placeholderRgba[128 * 128 * 4];
static bool placeholderLoaded = false;

static void paint_vinyl_fallback(uint8_t* dst, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    (void)accentR; (void)accentG; (void)accentB;
    if (!placeholderLoaded) {
        int w = 0, h = 0, comp = 0;
        uint8_t* raw = stbi_load("romfs:/placeholderAlbum.png", &w, &h, &comp, 4);
        if (raw && w > 0 && h > 0) {
            if (w == 128 && h == 128) {
                memcpy(placeholderRgba, raw, sizeof(placeholderRgba));
            } else {
                for (int y = 0; y < 128; y++) {
                    int sy = (y * h) / 128;
                    if (sy >= h) sy = h - 1;
                    for (int x = 0; x < 128; x++) {
                        int sx = (x * w) / 128;
                        if (sx >= w) sx = w - 1;
                        int si = (sy * w + sx) * 4;
                        int di = (y * 128 + x) * 4;
                        placeholderRgba[di + 0] = raw[si + 0];
                        placeholderRgba[di + 1] = raw[si + 1];
                        placeholderRgba[di + 2] = raw[si + 2];
                        placeholderRgba[di + 3] = 255;
                    }
                }
            }
            stbi_image_free(raw);
            placeholderLoaded = true;
        } else {
            if (raw) stbi_image_free(raw);
            for (int i = 0; i < 128 * 128; i++) {
                placeholderRgba[i * 4 + 0] = 32;
                placeholderRgba[i * 4 + 1] = 34;
                placeholderRgba[i * 4 + 2] = 40;
                placeholderRgba[i * 4 + 3] = 255;
            }
            placeholderLoaded = true;
        }
    }
    memcpy(dst, placeholderRgba, sizeof(placeholderRgba));
}

static void crunch_rgb_to_128(const uint8_t* src, int sw, int sh, int comp, uint8_t* dst) {
    for (int y = 0; y < 128; y++) {
        int sy0 = (y * sh) / 128;
        int sy1 = ((y + 1) * sh) / 128;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        int stepY = (sy1 - sy0 > 4) ? ((sy1 - sy0) / 4) : 1;
        for (int x = 0; x < 128; x++) {
            int sx0 = (x * sw) / 128;
            int sx1 = ((x + 1) * sw) / 128;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            int stepX = (sx1 - sx0 > 4) ? ((sx1 - sx0) / 4) : 1;

            int sr = 0, sg = 0, sb = 0, cnt = 0;
            for (int py = sy0; py < sy1; py += stepY) {
                for (int px = sx0; px < sx1; px += stepX) {
                    int sidx = (py * sw + px) * comp;
                    sr += src[sidx];
                    sg += (comp >= 3) ? src[sidx + 1] : src[sidx];
                    sb += (comp >= 3) ? src[sidx + 2] : src[sidx];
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

static int slice_read_cb(void* user, char* data, int size) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    if (!c || !c->f || size <= 0 || c->pos >= c->len) return 0;
    size_t avail = c->len - c->pos;
    size_t got = fread(data, 1, ((size_t)size < avail) ? (size_t)size : avail, c->f);
    c->pos += got;
    return (int)got;
}

static void slice_skip_cb(void* user, int n) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    if (!c || !c->f || n == 0) return;
    long nextPos = (long)c->pos + (long)n;
    if (nextPos < 0) nextPos = 0;
    if ((size_t)nextPos > c->len) nextPos = (long)c->len;
    c->pos = (size_t)nextPos;
    fseek(c->f, c->startOff + nextPos, SEEK_SET);
}

static int slice_eof_cb(void* user) {
    FileSliceCtx* c = (FileSliceCtx*)user;
    return (!c || c->pos >= c->len || feof(c->f)) ? 1 : 0;
}

static const stbi_io_callbacks fileSliceCbs = { slice_read_cb, slice_skip_cb, slice_eof_cb };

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

static int jdc_getc(JdcReader* r) {
    if (r->mem) return (r->pos < r->len) ? r->mem[r->pos++] : -1;
    if (r->ioPos >= r->ioLen) {
        if (r->pos >= r->len) return -1;
        size_t avail = r->len - r->pos;
        r->ioLen = fread(r->ioBuf, 1, (avail < sizeof(r->ioBuf)) ? avail : sizeof(r->ioBuf), r->f);
        r->ioPos = 0;
        if (r->ioLen == 0) return -1;
    }
    r->pos++;
    return r->ioBuf[r->ioPos++];
}

static void jdc_skip(JdcReader* r, size_t n) {
    if (r->mem) {
        r->pos = (r->pos + n > r->len) ? r->len : (r->pos + n);
        return;
    }
    size_t remInBuf = r->ioLen - r->ioPos;
    if (n <= remInBuf) { r->ioPos += n; r->pos += n; return; }
    r->pos = (r->pos + n > r->len) ? r->len : (r->pos + n);
    r->ioPos = 0;
    r->ioLen = 0;
    fseek(r->f, r->fileStart + (long)r->pos, SEEK_SET);
}

static int jdc_get16(JdcReader* r) {
    int hi = jdc_getc(r), lo = jdc_getc(r);
    return (hi < 0 || lo < 0) ? -1 : ((hi << 8) | lo);
}

static void jdc_reset_bits(JdcReader* r) {
    r->bitBuf = 0;
    r->bitCnt = 0;
    r->hitMarker = false;
    r->nextMarker = 0;
}

static void jdc_fill_bits(JdcReader* r, int need) {
    while (r->bitCnt < need) {
        if (r->hitMarker) { r->bitBuf <<= 8; r->bitCnt += 8; continue; }
        int c = jdc_getc(r);
        if (c < 0) { r->hitMarker = true; r->bitBuf <<= 8; r->bitCnt += 8; continue; }
        if (c == 0xFF) {
            int c2 = jdc_getc(r);
            while (c2 == 0xFF) c2 = jdc_getc(r);
            if (c2 == 0x00) {
                r->bitBuf = (r->bitBuf << 8) | 0xFFu;
            } else {
                r->hitMarker = true;
                if (c2 > 0) r->nextMarker = (uint8_t)c2;
                r->bitBuf <<= 8;
            }
            r->bitCnt += 8;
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
            return (idx >= 0 && idx < 256) ? h->vals[idx] : -1;
        }
    }
    return -1;
}

static int jdc_extend(int v, int s) {
    if (s <= 0) return 0;
    return (v < (1 << (s - 1))) ? (v - ((1 << s) - 1)) : v;
}

static bool jdc_skip_ac_block(JdcReader* r, const JdcHuff* ha, int se) {
    int k = 1;
    while (k <= se) {
        int rs = jdc_decode_huff(r, ha);
        if (rs < 0) return false;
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
    return true;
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
            if (c2 != 0x00) { r->hitMarker = true; r->nextMarker = (uint8_t)c2; return; }
        }
    }
}

static bool decode_jpeg_dc_fast(JdcReader* r, uint8_t* outRgba128) {
    if (jdc_getc(r) != 0xFF || jdc_getc(r) != 0xD8) return false;

    uint16_t q0[4] = { 16, 16, 16, 16 };
    JdcHuff hDc[4], hAc[4];
    memset(hDc, 0, sizeof(hDc));
    memset(hAc, 0, sizeof(hAc));

    int imgW = 0, imgH = 0, nComp = 0;
    bool isProg = false;
    uint8_t compId[3] = {0};
    int hs[3] = {1, 1, 1}, vs[3] = {1, 1, 1}, tq[3] = {0, 0, 0};
    int maxH = 1, maxV = 1, rstInterval = 0;

    int16_t* dcPlane[3] = { NULL, NULL, NULL };
    int planeW[3] = {0}, planeH[3] = {0};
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
                if (pqTq < 0) break;
                rem--;
                int pq = (pqTq >> 4) & 0xF, id = pqTq & 0xF;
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
                int tc = (tcTh >> 4) & 0xF, th = tcTh & 0xF;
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
                    int code = 0, idx = 0;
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
                (nComp != 1 && nComp != 3) || payload < (size_t)(6 + nComp * 3)) break;
            maxH = 1; maxV = 1;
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
                size_t bytes = (size_t)planeW[c] * (size_t)planeH[c] * sizeof(int16_t);
                dcPlane[c] = (int16_t*)stbi_dual_malloc(bytes);
                if (!dcPlane[c]) { allocOk = false; break; }
                memset(dcPlane[c], 0, bytes);
            }
            if (!allocOk) break;
        } else if (m == 0xDA) {
            if (nComp == 0 || payload < 4) break;
            int ns = jdc_getc(r);
            if (ns < 1 || ns > nComp || payload < (size_t)(1 + ns * 2 + 3)) break;
            int scanComp[3] = {0}, scanTd[3] = {0}, scanTa[3] = {0};
            bool mapOk = true;
            for (int s = 0; s < ns; s++) {
                int cid = jdc_getc(r), tdta = jdc_getc(r), idx = -1;
                for (int c = 0; c < nComp; c++) if (compId[c] == cid) { idx = c; break; }
                if (idx < 0) { mapOk = false; break; }
                scanComp[s] = idx;
                scanTd[s] = (tdta >> 4) & 3;
                scanTa[s] = tdta & 3;
            }
            if (!mapOk) break;
            int ss = jdc_getc(r), se = jdc_getc(r), ahal = jdc_getc(r);
            int ah = (ahal >> 4) & 0xF, al = ahal & 0xF;
            if (payload > (size_t)(1 + ns * 2 + 3)) jdc_skip(r, payload - (size_t)(1 + ns * 2 + 3));
            if (ss != 0 || ah != 0) break;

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
                        pred[c] += jdc_extend(jdc_get_bits(r, sym), sym);
                        dcPlane[c][by * planeW[c] + bx] = (int16_t)(pred[c] << al);
                        if (!isProg && se > 0 && !jdc_skip_ac_block(r, ha, se)) { scanOk = false; break; }
                        if (rstInterval > 0 && --rstTodo == 0 && (by + 1 < bh || bx + 1 < bw)) {
                            jdc_consume_restart(r);
                            pred[c] = 0;
                            rstTodo = rstInterval;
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
                                    pred[c] += jdc_extend(jdc_get_bits(r, sym), sym);
                                    int bx = mx * hs[c] + hx, by = my * vs[c] + vy;
                                    dcPlane[c][by * planeW[c] + bx] = (int16_t)(pred[c] << al);
                                    if (!isProg && se > 0 && !jdc_skip_ac_block(r, ha, se)) { scanOk = false; break; }
                                }
                            }
                        }
                        if (rstInterval > 0 && --rstTodo == 0 && (my + 1 < mcuH || mx + 1 < mcuW)) {
                            jdc_consume_restart(r);
                            pred[0] = pred[1] = pred[2] = 0;
                            rstTodo = rstInterval;
                        }
                    }
                }
                if (scanOk) for (int s = 0; s < ns; s++) compGotDc[scanComp[s]] = true;
            }

            bool allDone = true;
            for (int c = 0; c < nComp; c++) if (!compGotDc[c]) { allDone = false; break; }
            if (allDone) { ok = true; break; }
        } else {
            jdc_skip(r, payload);
        }
    }

    if (ok && nComp > 0 && imgW > 0 && imgH > 0) {
        float scaleX[3], scaleY[3];
        int maxBx[3], maxBy[3];
        for (int c = 0; c < nComp; c++) {
            scaleX[c] = ((float)imgW * (float)hs[c] / (float)(maxH * 8)) / 128.0f;
            scaleY[c] = ((float)imgH * (float)vs[c] / (float)(maxV * 8)) / 128.0f;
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
                    int x0 = (int)fx, y0 = (int)fy;
                    int x1 = x0 + 1, y1 = y0 + 1;
                    if (x0 > maxBx[c]) x0 = maxBx[c];
                    if (y0 > maxBy[c]) y0 = maxBy[c];
                    if (x1 > maxBx[c]) x1 = maxBx[c];
                    if (y1 > maxBy[c]) y1 = maxBy[c];
                    float tx = fx - (float)x0, ty = fy - (float)y0;
                    if (tx < 0.0f) tx = 0.0f; else if (tx > 1.0f) tx = 1.0f;
                    if (ty < 0.0f) ty = 0.0f; else if (ty > 1.0f) ty = 1.0f;

                    int pw = planeW[c];
                    float top = (float)dcPlane[c][y0 * pw + x0] + ((float)dcPlane[c][y0 * pw + x1] - (float)dcPlane[c][y0 * pw + x0]) * tx;
                    float bot = (float)dcPlane[c][y1 * pw + x0] + ((float)dcPlane[c][y1 * pw + x1] - (float)dcPlane[c][y1 * pw + x0]) * tx;
                    val[c] = 128.0f + (top + (bot - top) * ty) * (float)q0[tq[c]] * 0.125f;
                }
                int rC, gC, bC;
                if (nComp == 1) {
                    rC = gC = bC = (int)(val[0] + 0.5f);
                } else if (compId[0] == 'R' && compId[1] == 'G' && compId[2] == 'B') {
                    rC = (int)(val[0] + 0.5f); gC = (int)(val[1] + 0.5f); bC = (int)(val[2] + 0.5f);
                } else {
                    float Y = val[0], Cb = val[1] - 128.0f, Cr = val[2] - 128.0f;
                    rC = (int)(Y + 1.402f * Cr + 0.5f);
                    gC = (int)(Y - 0.344136f * Cb - 0.714136f * Cr + 0.5f);
                    bC = (int)(Y + 1.772f * Cb + 0.5f);
                }
                if (rC < 0) rC = 0; else if (rC > 255) rC = 255;
                if (gC < 0) gC = 0; else if (gC > 255) gC = 255;
                if (bC < 0) bC = 0; else if (bC > 255) bC = 255;
                int didx = (y * 128 + x) * 4;
                outRgba128[didx] = (uint8_t)rC;
                outRgba128[didx + 1] = (uint8_t)gC;
                outRgba128[didx + 2] = (uint8_t)bC;
                outRgba128[didx + 3] = 255;
            }
        }
    }

    for (int c = 0; c < 3; c++) if (dcPlane[c]) stbi_dual_free(dcPlane[c]);
    return ok;
}

static bool decode_img_to_128(const uint8_t* memData, FILE* file, long startOff, size_t len, uint8_t* outRgba128) {
    if ((!memData && !file) || len < 16 || !outRgba128) return false;
    bool isJpeg = false;
    if (memData) {
        isJpeg = (memData[0] == 0xFF && memData[1] == 0xD8 && memData[2] == 0xFF);
    } else {
        uint8_t magic[4] = {0};
        fseek(file, startOff, SEEK_SET);
        if (fread(magic, 1, 4, file) != 4) return false;
        isJpeg = (magic[0] == 0xFF && magic[1] == 0xD8 && magic[2] == 0xFF);
    }

    int w = 0, h = 0, comp = 0;
    FileSliceCtx ctx = { file, startOff, len, 0 };
    if (isJpeg) {
        int infoOk = 0;
        if (memData) {
            infoOk = stbi_info_from_memory(memData, (int)len, &w, &h, &comp);
        } else {
            fseek(file, startOff, SEEK_SET);
            infoOk = stbi_info_from_callbacks(&fileSliceCbs, &ctx, &w, &h, &comp);
        }
        if (infoOk && w >= 1024 && h >= 1024) {
            JdcReader jr;
            memset(&jr, 0, sizeof(jr));
            jr.mem = memData; jr.f = file; jr.fileStart = startOff; jr.len = len;
            if (file) fseek(file, startOff, SEEK_SET);
            if (decode_jpeg_dc_fast(&jr, outRgba128)) return true;
        }
    }

    uint8_t* rgb = NULL;
    if (memData) {
        rgb = stbi_load_from_memory(memData, (int)len, &w, &h, &comp, 3);
    } else {
        ctx.pos = 0;
        fseek(file, startOff, SEEK_SET);
        rgb = stbi_load_from_callbacks(&fileSliceCbs, &ctx, &w, &h, &comp, 3);
    }
    if (rgb && w > 0 && h > 0) {
        crunch_rgb_to_128(rgb, w, h, 3, outRgba128);
        stbi_image_free(rgb);
        return true;
    }
    if (rgb) stbi_image_free(rgb);

    if (isJpeg) {
        JdcReader jr;
        memset(&jr, 0, sizeof(jr));
        jr.mem = memData; jr.f = file; jr.fileStart = startOff; jr.len = len;
        if (file) fseek(file, startOff, SEEK_SET);
        return decode_jpeg_dc_fast(&jr, outRgba128);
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
    uint8_t* out = (uint8_t*)stbi_dual_malloc((srcLen * 3) / 4 + 4);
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

static uint32_t read_u32_be(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t read_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t read_syncsafe32(const uint8_t* p) {
    return ((uint32_t)(p[0] & 0x7F) << 21) | ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7)  | (uint32_t)(p[3] & 0x7F);
}

static bool steal_flac_png_somehow(const char* filePath, uint8_t* outRgba128) { //HOW I DO TO MAKE IT DONT LOOK RED?????
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);
    uint8_t hdr[4];
    if (fread(hdr, 1, 4, f) != 4 || memcmp(hdr, "fLaC", 4) != 0) { fclose(f); return false; }

    bool isLast = false, ok = false;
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
            uint8_t metaHdr[8], descHdr[4], picLenHdr[4];
            if (fread(metaHdr, 1, 8, f) == 8) {
                uint32_t mimeLen = read_u32_be(metaHdr + 4);
                if (mimeLen < bLen && fseek(f, (long)mimeLen, SEEK_CUR) == 0 && fread(descHdr, 1, 4, f) == 4) {
                    uint32_t descLen = read_u32_be(descHdr);
                    if (descLen < bLen && fseek(f, (long)descLen + 16, SEEK_CUR) == 0 && fread(picLenHdr, 1, 4, f) == 4) {
                        uint32_t picDataLen = read_u32_be(picLenHdr);
                        long picOff = ftell(f);
                        if (picDataLen > 16 && picOff >= 0 && picOff + (long)picDataLen <= blockEnd &&
                            decode_img_to_128(NULL, f, picOff, (size_t)picDataLen, outRgba128)) {
                            ok = true;
                            break;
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
    if (!unsync) return decode_img_to_128(NULL, f, imgOff, imgLen, outRgba128);
    if (imgLen < 16 || imgLen > 8 * 1024 * 1024) return false;
    uint8_t* raw = (uint8_t*)stbi_dual_malloc(imgLen);
    if (!raw) return false;
    fseek(f, imgOff, SEEK_SET);
    size_t got = fread(raw, 1, imgLen, f);
    if (got < 16) { stbi_dual_free(raw); return false; }
    size_t outPos = 0;
    for (size_t i = 0; i < got; i++) {
        raw[outPos++] = raw[i];
        if (raw[i] == 0xFF && i + 1 < got && raw[i + 1] == 0x00) i++;
    }
    bool ok = decode_img_to_128(raw, NULL, 0, outPos, outRgba128);
    stbi_dual_free(raw);
    return ok;
}

static bool is_img_magic4(const uint8_t* p) {
    return (p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) ||
           (p[0] == 0x89 && p[1] == 0x50 && p[2] == 0x4E && p[3] == 0x47);
}

static bool steal_mp3_cover(const char* filePath, uint8_t* outRgba128) {
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);

    uint8_t id3Hdr[10];
    if (fread(id3Hdr, 1, 10, f) != 10 || memcmp(id3Hdr, "ID3", 3) != 0) { fclose(f); return false; }
    uint8_t id3Ver = id3Hdr[3], id3Flags = id3Hdr[5];
    bool tagUnsync = (id3Flags & 0x80) != 0;
    uint32_t tagSize = read_syncsafe32(id3Hdr + 6);
    if (tagSize < 32 || tagSize > 24 * 1024 * 1024) { fclose(f); return false; }

    long tagStart = 10, tagEnd = tagStart + (long)tagSize, pos = tagStart;
    if ((id3Flags & 0x40) != 0 && (id3Ver == 3 || id3Ver == 4)) {
        uint8_t ext[4];
        if (fread(ext, 1, 4, f) == 4) {
            uint32_t extSize = (id3Ver == 4) ? read_syncsafe32(ext) : read_u32_be(ext);
            long add = (id3Ver == 4) ? (long)extSize : (4 + (long)extSize);
            if (add > 0 && pos + add < tagEnd) pos += add;
        }
    }

    int hdrSize = (id3Ver == 2) ? 6 : 10;
    while (pos + hdrSize < tagEnd) {
        if (fseek(f, pos, SEEK_SET) != 0) break;
        uint8_t fh[10];
        if (fread(fh, 1, (size_t)hdrSize, f) != (size_t)hdrSize || fh[0] == 0) break;

        uint32_t fSize = 0;
        bool isPicFrame = false, frameUnsync = tagUnsync;
        if (id3Ver == 2) {
            fSize = ((uint32_t)fh[3] << 16) | ((uint32_t)fh[4] << 8) | (uint32_t)fh[5];
            isPicFrame = (memcmp(fh, "PIC", 3) == 0);
        } else {
            fSize = (id3Ver == 4 && ((fh[4] | fh[5] | fh[6] | fh[7]) & 0x80) == 0)
                    ? read_syncsafe32(fh + 4) : read_u32_be(fh + 4);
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
            memcpy(scanBuf, scanBuf + total - 3, 3);
            carry = 3;
        } else {
            carry = 0;
        }
    }

    fclose(f);
    return false;
}

static bool decode_vorbis_pic_comment(const char* c, size_t clen, uint8_t* outRgba128) {
    if (!c || clen < 10) return false;
    bool ok = false;
    if (clen > 23 && strncasecmp(c, "METADATA_BLOCK_PICTURE=", 23) == 0) {
        size_t decLen = 0;
        uint8_t* dec = decode_base64_shit(c + 23, clen - 23, &decLen);
        if (dec) {
            if (decLen > 32) {
                uint32_t mimeLen = read_u32_be(dec + 4);
                uint32_t descPos = 8 + mimeLen;
                if (mimeLen < decLen && descPos + 4 <= decLen) {
                    uint32_t descLen = read_u32_be(dec + descPos);
                    uint32_t picDataPos = descPos + 4 + descLen + 16;
                    if (descLen < decLen && picDataPos + 4 <= decLen) {
                        uint32_t picDataLen = read_u32_be(dec + picDataPos);
                        if (picDataLen > 16 && picDataPos + 4 + picDataLen <= decLen) {
                            ok = decode_img_to_128(dec + picDataPos + 4, NULL, 0, (size_t)picDataLen, outRgba128);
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
            if (decLen > 16) ok = decode_img_to_128(dec, NULL, 0, decLen, outRgba128);
            stbi_dual_free(dec);
        }
    }
    return ok;
}

bool ogg_scan(const char* filePath, size_t maxPacketBytes, OggCommentVisitor visitor, void* userData) {
    if (!filePath || !visitor) return false;
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);

    size_t pktCap = 8192, pktLen = 0;
    uint8_t* pkt = (uint8_t*)stbi_dual_malloc(pktCap);
    if (!pkt) { fclose(f); return false; }

    int packetIndex = 0;
    bool packetDone = false, stopScan = false;
    uint8_t skipBuf[255];

    for (int page = 0; page < 2048 && !packetDone && !stopScan; page++) {
        uint8_t hdr[27], segTable[255];
        if (fread(hdr, 1, 27, f) != 27 || memcmp(hdr, "OggS", 4) != 0) break;
        uint8_t nSegs = hdr[26];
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
                if (segLen < 255) { packetDone = true; break; }
            }
        }
    }
    fclose(f);

    bool parsed = false;
    size_t pos = 0;
    if (pktLen >= 7 && memcmp(pkt, "\x03vorbis", 7) == 0) pos = 7;
    else if (pktLen >= 8 && memcmp(pkt, "OpusTags", 8) == 0) pos = 8;

    if (pos > 0 && pos + 4 <= pktLen) {
        uint32_t vendorLen = read_u32_le(pkt + pos);
        pos += 4;
        if (vendorLen <= pktLen - pos) {
            pos += vendorLen;
            if (pos + 4 <= pktLen) {
                uint32_t cnt = read_u32_le(pkt + pos);
                pos += 4;
                parsed = true;
                for (uint32_t i = 0; i < cnt && pos + 4 <= pktLen; i++) {
                    uint32_t clen = read_u32_le(pkt + pos);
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
} OggCoverCtx;

static void on_ogg_cover_comment(const char* comment, int len, void* userData) {
    OggCoverCtx* ctx = (OggCoverCtx*)userData;
    if (!ctx || ctx->ok) return;
    ctx->ok = decode_vorbis_pic_comment(comment, (size_t)len, ctx->outRgba128);
}

static bool steal_ogg_cover(const char* filePath, uint8_t* outRgba128) {
    if (!filePath || !outRgba128) return false;
    OggCoverCtx ctx = { outRgba128, false };
    ogg_scan(filePath, 6 * 1024 * 1024, on_ogg_cover_comment, &ctx);
    return ctx.ok;
}

static bool steal_m4a_cover(const char* filePath, uint8_t* outRgba128) {
    if (!filePath || !outRgba128) return false;
    if (has_extension(filePath, ".aac")) return steal_mp3_cover(filePath, outRgba128);
    uint8_t* coverData = NULL;
    size_t coverSize = 0;
    if (!m4a_read_metadata(filePath, NULL, 0, NULL, 0, NULL, 0, NULL, NULL, &coverData, &coverSize)) return false;
    bool ok = (coverData && coverSize > 0) ? decode_img_to_128(coverData, NULL, 0, coverSize, outRgba128) : false;
    free(coverData);
    return ok;
}

static void make_cover_cache_path(const char* filePath, char* outPath, size_t outSz) {
    snprintf(outPath, outSz, COVER_CACHE_DIR "/%016llx.cov", (unsigned long long)hash_path_fnv64(filePath));
}

static bool try_load_cover_cache(const char* filePath, uint8_t* outRgba128) {
    if (!filePath || filePath[0] == '\0') return false;
    char cachePath[128];
    make_cover_cache_path(filePath, cachePath, sizeof(cachePath));
    FILE* cf = fopen(cachePath, "rb");
    if (!cf) return false;
    size_t need = 128 * 128 * 4;
    bool ok = (fread(outRgba128, 1, need, cf) == need);
    fclose(cf);
    return ok;
}

void grab_cover_565(uint16_t* out565, uint32_t* outRev) {
    if (outRev) *outRev = 0;
    if (!out565 || slotCurrent < 0 || slotCurrent >= 4 || coverSlotRev[slotCurrent] == 0) return;
    memcpy(out565, coverSlot565[slotCurrent], sizeof(coverSlot565[0]));
    if (outRev) *outRev = coverSlotRev[slotCurrent];
}

static bool decode_disk_img(const char* imgPath, uint8_t* outRgba128);

bool extract_song_cover_565(const char* filePath, uint16_t* out565) {
    if (!filePath || filePath[0] == '\0' || !out565) return false;
    uint8_t* rgba = (uint8_t*)malloc(128 * 128 * 4);
    if (!rgba) return false;
    bool decoded = try_load_cover_cache(filePath, rgba);
    if (!decoded) {
        if (has_extension(filePath, ".flac")) decoded = steal_flac_png_somehow(filePath, rgba);
        else if (has_extension(filePath, ".mp3")) decoded = steal_mp3_cover(filePath, rgba);
        else if (has_extension(filePath, ".ogg") || has_extension(filePath, ".opus")) decoded = steal_ogg_cover(filePath, rgba);
        else if (has_extension(filePath, ".m4a") || has_extension(filePath, ".aac") || has_extension(filePath, ".mp4")) decoded = steal_m4a_cover(filePath, rgba);
        if (!decoded) {
            char songImgPath[1280], testSongPath[1296];
            snprintf(songImgPath, sizeof(songImgPath), "%s", filePath);
            char* extDot = strrchr(songImgPath, '.');
            char* lastSlash = strrchr(songImgPath, '/');
            if (extDot && (!lastSlash || extDot > lastSlash)) *extDot = '\0';
            static const char* const exts[6] = { ".jpg", ".png", ".jpeg", ".JPG", ".PNG", ".JPEG" };
            for (int e = 0; e < 6; e++) {
                snprintf(testSongPath, sizeof(testSongPath), "%s%s", songImgPath, exts[e]);
                if (decode_disk_img(testSongPath, rgba)) { decoded = true; break; }
            }
        }
    }
    if (!decoded) { free(rgba); return false; }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int si = ((y * 2) * 128 + (x * 2)) * 4;
            uint8_t r8 = rgba[si], g8 = rgba[si + 1], b8 = rgba[si + 2];
            out565[y * 64 + x] = (uint16_t)(((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
        }
    }
    free(rgba);
    return true;
}

static void update_slot_fx(C3D_Tex* tex, const uint8_t* rgba128) {
    int slot = -1;
    for (int s = 0; s < 4; s++) if (&coverTextures[s] == tex) { slot = s; break; }
    if (slot < 0) return;

    uint64_t sr = 0, sg = 0, sb = 0, cnt = 0;
    for (int i = 0; i < 128 * 128; i += 4) {
        uint8_t r = rgba128[i * 4], g = rgba128[i * 4 + 1], b = rgba128[i * 4 + 2];
        if ((int)r + (int)g + (int)b > 70) {
            int maxc = r > g ? (r > b ? r : b) : (g > b ? g : b);
            int minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
            int w = 1 + (maxc - minc) / 32;
            sr += (uint64_t)r * (uint64_t)w;
            sg += (uint64_t)g * (uint64_t)w;
            sb += (uint64_t)b * (uint64_t)w;
            cnt += (uint64_t)w;
        }
    }
    coverAvgR[slot] = (cnt > 0) ? (uint8_t)(sr / cnt) : 255;
    coverAvgG[slot] = (cnt > 0) ? (uint8_t)(sg / cnt) : 255;
    coverAvgB[slot] = (cnt > 0) ? (uint8_t)(sb / cnt) : 255;

    static uint8_t blurA[64 * 64 * 4];
    static uint8_t blurB[64 * 64 * 4];
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int ar = 0, ag = 0, ab = 0;
            for (int dy = 0; dy < 2; dy++) {
                for (int dx = 0; dx < 2; dx++) {
                    int si = ((y * 2 + dy) * 128 + (x * 2 + dx)) * 4;
                    ar += rgba128[si]; ag += rgba128[si + 1]; ab += rgba128[si + 2];
                }
            }
            uint8_t r8 = (uint8_t)(ar >> 2), g8 = (uint8_t)(ag >> 2), b8 = (uint8_t)(ab >> 2);
            int di = (y * 64 + x) * 4;
            blurA[di] = r8; blurA[di + 1] = g8; blurA[di + 2] = b8; blurA[di + 3] = 255;
            coverSlot565[slot][y * 64 + x] = (uint16_t)(((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
        }
    }
    coverSlotRev[slot] = ++coverSlotGen;

    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int ar = 0, ag = 0, ab = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int ny = (y + dy < 0) ? 0 : ((y + dy > 63) ? 63 : (y + dy));
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = (x + dx < 0) ? 0 : ((x + dx > 63) ? 63 : (x + dx));
                    int si = (ny * 64 + nx) * 4;
                    ar += blurA[si]; ag += blurA[si + 1]; ab += blurA[si + 2];
                }
            }
            int di = (y * 64 + x) * 4;
            blurB[di] = (uint8_t)(ar / 9);
            blurB[di + 1] = (uint8_t)(ag / 9);
            blurB[di + 2] = (uint8_t)(ab / 9);
            blurB[di + 3] = 255;
        }
    }
    put_rgba8_in_tex(&coverBlurTextures[slot], NULL, blurB, 64, 64, 64, 64);
}

static bool decode_disk_img(const char* imgPath, uint8_t* outRgba128) {
    FILE* f = fopen(imgPath, "rb");
    if (!f) return false;
    setvbuf(f, NULL, _IOFBF, 32 * 1024);
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz <= 16 || sz > 24 * 1024 * 1024) { fclose(f); return false; }
    bool ok = decode_img_to_128(NULL, f, 0, (size_t)sz, outRgba128);
    fclose(f);
    return ok;
}

static void init_square_subtex(Tex3DS_SubTexture* sub, u16 dim) {
    sub->width = dim;
    sub->height = dim;
    sub->left = 0.0f;
    sub->top = 1.0f;
    sub->right = 1.0f;
    sub->bottom = 0.0f;
}

bool grab_img_cover(const char* imgPath, C3D_Tex* tex, bool* hasTex) {
    if (!imgPath || imgPath[0] == '\0' || !tex || !hasTex) return false;
    if (!decode_disk_img(imgPath, coverResizeBuf)) return false;
    init_square_subtex(&coverSubtex, 128);
    put_rgba8_in_tex(tex, hasTex, coverResizeBuf, 128, 128, 128, 128);
    return (*hasTex && tex->data != NULL);
}

void grab_song_cover(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    if (try_load_cover_cache(filePath, coverResizeBuf)) {
        update_slot_fx(tex, coverResizeBuf);
        put_rgba8_in_tex(tex, hasTex, coverResizeBuf, 128, 128, 128, 128);
        return;
    }

    bool decoded = false;
    if (filePath) {
        if (has_extension(filePath, ".flac")) decoded = steal_flac_png_somehow(filePath, coverResizeBuf);
        else if (has_extension(filePath, ".mp3")) decoded = steal_mp3_cover(filePath, coverResizeBuf);
        else if (has_extension(filePath, ".ogg") || has_extension(filePath, ".opus")) decoded = steal_ogg_cover(filePath, coverResizeBuf);
        else if (has_extension(filePath, ".m4a") || has_extension(filePath, ".aac") || has_extension(filePath, ".mp4")) decoded = steal_m4a_cover(filePath, coverResizeBuf);

        if (!decoded) {
            static char songImgPath[1280], testSongPath[1296];
            snprintf(songImgPath, sizeof(songImgPath), "%s", filePath);
            char* extDot = strrchr(songImgPath, '.');
            char* lastSlash = strrchr(songImgPath, '/');
            if (extDot && (!lastSlash || extDot > lastSlash)) *extDot = '\0';
            static const char* const exts[6] = { ".jpg", ".png", ".jpeg", ".JPG", ".PNG", ".JPEG" };
            for (int e = 0; e < 6; e++) {
                snprintf(testSongPath, sizeof(testSongPath), "%s%s", songImgPath, exts[e]);
                if (decode_disk_img(testSongPath, coverResizeBuf)) { decoded = true; break; }
            }
        }
    }

    if (!decoded) paint_vinyl_fallback(coverResizeBuf, accentR, accentG, accentB);
    update_slot_fx(tex, coverResizeBuf);
    put_rgba8_in_tex(tex, hasTex, coverResizeBuf, 128, 128, 128, 128);

    if (decoded && filePath && filePath[0] != '\0') {
        if (!coverCacheDirReady) {
            make_app_dirs();
            mkdir(COVER_CACHE_DIR, 0777);
            coverCacheDirReady = true;
        }
        char cachePath[128];
        make_cover_cache_path(filePath, cachePath, sizeof(cachePath));
        FILE* cf = fopen(cachePath, "wb");
        if (cf) {
            fwrite(coverResizeBuf, 1, 128 * 128 * 4, cf);
            fclose(cf);
        }
    }
}

void grab_song_cover_64(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB) {
    static uint8_t buf64[64 * 64 * 4];
    if (!try_load_cover_cache(filePath, coverResizeBuf)) {
        paint_vinyl_fallback(coverResizeBuf, accentR, accentG, accentB);
    }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            int si = ((y * 2) * 128 + (x * 2)) * 4;
            int di = (y * 64 + x) * 4;
            buf64[di] = coverResizeBuf[si];
            buf64[di + 1] = coverResizeBuf[si + 1];
            buf64[di + 2] = coverResizeBuf[si + 2];
            buf64[di + 3] = 255;
        }
    }
    put_rgba8_in_tex(tex, hasTex, buf64, 64, 64, 64, 64);
}

void refresh_the_3_covers(void) {
    init_square_subtex(&coverSubtex, 128);
    init_square_subtex(&coverBlurSubtex, 64);
    cover64Subtex = coverBlurSubtex;

    int baseIdx = playingFileIdx;
    if (playCount == 0 || baseIdx < 0 || baseIdx >= playCount || playList[baseIdx].is_dir) {
        if (currentTrackPath[0] != '\0') {
            grab_song_cover(currentTrackPath, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
            slotSongIdx[slotCurrent] = -1;
        }
        deferredPrevCoverIdx = -1;
        deferredNextCoverIdx = -1;
        deferredPrev2CoverIdx = -1;
        deferredNext2CoverIdx = -1;
        return;
    }

    int prevIdx = find_next_song(baseIdx, -1);
    int nextIdx = find_next_song(baseIdx, 1);
    if (prevIdx < 0) prevIdx = baseIdx;
    if (nextIdx < 0) nextIdx = baseIdx;

    if (slotSongIdx[slotCurrent] != baseIdx || !hasCoverCurrent) {
        static char fpCurrent[1280];
        join_path(fpCurrent, sizeof(fpCurrent), playDir, playList[baseIdx].name);
        grab_song_cover(fpCurrent, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
        slotSongIdx[slotCurrent] = baseIdx;
    }

    deferredPrevCoverIdx = (slotSongIdx[slotPrev] != prevIdx || !hasCoverPrev) ? prevIdx : -1;
    deferredNextCoverIdx = (slotSongIdx[slotNext] != nextIdx || !hasCoverNext) ? nextIdx : -1;

    int prev2Idx = find_next_song(prevIdx, -1);
    int next2Idx = find_next_song(nextIdx, 1);
    deferredPrev2CoverIdx = (prev2Idx >= 0 && (peekPrev2SongIdx != prev2Idx || !hasPeekPrev2Tex)) ? prev2Idx : -1;
    deferredNext2CoverIdx = (next2Idx >= 0 && (peekNext2SongIdx != next2Idx || !hasPeekNext2Tex)) ? next2Idx : -1;
}

void slide_cover_slot(int targetSongIdx, TransitionDir dir, bool fastFlyBy) {
    if (targetSongIdx < 0 || targetSongIdx >= playCount) return;

    if (dir == TRANS_NEXT) {
        int recycled = slotPrev;
        slotOld = slotCurrent;
        slotPrev = slotCurrent;
        slotCurrent = slotNext;
        slotNext = recycled;
    } else if (dir == TRANS_PREV) {
        int recycled = slotNext;
        slotOld = slotCurrent;
        slotNext = slotCurrent;
        slotCurrent = slotPrev;
        slotPrev = recycled;
    }

    if (fastFlyBy) {
        deferredNextCoverIdx = deferredPrevCoverIdx = deferredNext2CoverIdx = deferredPrev2CoverIdx = -1;
        if (slotSongIdx[slotCurrent] != targetSongIdx || !hasCoverCurrent) {
            static char fpCurr[1280];
            join_path(fpCurr, sizeof(fpCurr), playDir, playList[targetSongIdx].name);
            if (!try_load_cover_cache(fpCurr, coverResizeBuf)) {
                paint_vinyl_fallback(coverResizeBuf, 0, 220, 255);
            }
            put_rgba8_in_tex(&coverTexCurrent, &hasCoverCurrent, coverResizeBuf, 128, 128, 128, 128);
            slotSongIdx[slotCurrent] = targetSongIdx;
        }
    } else {
        int prevIdx = find_next_song(targetSongIdx, -1);
        int nextIdx = find_next_song(targetSongIdx, 1);
        if (prevIdx < 0) prevIdx = targetSongIdx;
        if (nextIdx < 0) nextIdx = targetSongIdx;
        deferredNextCoverIdx = nextIdx;
        deferredPrevCoverIdx = prevIdx;

        int prev2Idx = find_next_song(prevIdx, -1);
        int next2Idx = find_next_song(nextIdx, 1);
        deferredPrev2CoverIdx = (prev2Idx >= 0) ? prev2Idx : -1;
        deferredNext2CoverIdx = (next2Idx >= 0) ? next2Idx : -1;

        if (slotSongIdx[slotCurrent] != targetSongIdx || !hasCoverCurrent || coverBlurTextures[slotCurrent].data == NULL) {
            static char fpCurr[1280];
            join_path(fpCurr, sizeof(fpCurr), playDir, playList[targetSongIdx].name);
            grab_song_cover(fpCurr, &coverTexCurrent, &hasCoverCurrent, 0, 220, 255);
            slotSongIdx[slotCurrent] = targetSongIdx;
        }
    }
    coverTransDir = dir;
    coverTransProgress = (dir == TRANS_NONE) ? 1.0f : 0.0f;
}

void nuke_cover_textures(void) {
    for (int s = 0; s < 4; s++) {
        if (hasCoverTex[s]) { C3D_TexDelete(&coverTextures[s]); hasCoverTex[s] = false; }
        if (coverBlurTextures[s].data) { C3D_TexDelete(&coverBlurTextures[s]); }
    }
    if (hasPeekNext2Tex) { C3D_TexDelete(&coverPeekNext2Tex); hasPeekNext2Tex = false; }
    if (hasPeekPrev2Tex) { C3D_TexDelete(&coverPeekPrev2Tex); hasPeekPrev2Tex = false; }
}
