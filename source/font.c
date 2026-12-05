#include "app_state.h"

static C2D_SpriteSheet fontSheet1 = NULL;
static C2D_SpriteSheet fontSheet2 = NULL;
static C3D_Tex* fontTex1 = NULL;
static C3D_Tex* fontTex2 = NULL;
static Tex3DS_SubTexture fontGlyphs[96];
static C2D_TextBuf sysMeasureBuf = NULL;

bool has_extension(const char* fn, const char* ext) {
    if (!fn || !ext) return false;
    size_t l1 = strlen(fn), l2 = strlen(ext);
    if (l1 < l2) return false;
    return (strcasecmp(fn + l1 - l2, ext) == 0);
}

bool str_has_nocase(const char* haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    if (!haystack) return false;
    size_t nlen = strlen(needle);
    for (size_t i = 0; haystack[i] != '\0'; i++) {
        if (strncasecmp(haystack + i, needle, nlen) == 0) return true;
    }
    return false;
}

uint64_t hash_path_fnv64(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    if (!s) return h;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h ? h : 1ULL;
}

static void migrate_path_if_needed(const char* oldPath, const char* newPath) {
    struct stat stOld, stNew;
    if (stat(oldPath, &stOld) == 0 && stat(newPath, &stNew) != 0) {
        rename(oldPath, newPath);
    }
}

void make_app_dirs(void) {
    static bool didMigrate = false;
    mkdir("sdmc:/3ds", 0777);
    mkdir(APP_DATA_DIR, 0777);
    mkdir(APP_INNER_DATA_DIR, 0777);
    mkdir(COVER_CACHE_DIR, 0777);
    if (!didMigrate) {
        didMigrate = true;
        migrate_path_if_needed(APP_DATA_DIR "/state.cfg", STATE_CFG_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/lastfm.cfg", LASTFM_CFG_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/lfm_queue.txt", LASTFM_QUEUE_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/favs.m3u8", FAVS_M3U_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/recent.txt", RECENT_TXT_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/tags.cache", TAG_CACHE_PATH);
        migrate_path_if_needed(APP_DATA_DIR "/device.cfg", APP_INNER_DATA_DIR "/device.cfg");
        migrate_path_if_needed(APP_DATA_DIR "/devices.cfg", APP_INNER_DATA_DIR "/devices.cfg");
        {
            struct stat stOld;
            if (stat(APP_DATA_DIR "/remote_lrc", &stOld) == 0) {
                rmdir(REMOTE_LRC_DIR);
                migrate_path_if_needed(APP_DATA_DIR "/remote_lrc", REMOTE_LRC_DIR);
            }
        }
    }
    mkdir(REMOTE_LRC_DIR, 0777);
}

SwkbdButton prompt_swkbd_thingy(const char* hint, const char* leftBtn, const char* rightBtn,
                                int maxChars, char* ioBuf, size_t bufSz, u64* lastTickPtr) {
    SwkbdState swkbd;
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, maxChars);
    swkbdSetInitialText(&swkbd, ioBuf);
    swkbdSetHintText(&swkbd, hint ? hint : "");
    swkbdSetButton(&swkbd, SWKBD_BUTTON_LEFT, leftBtn ? leftBtn : "cancel", false);
    swkbdSetButton(&swkbd, SWKBD_BUTTON_RIGHT, rightBtn ? rightBtn : "ok", true);
    swkbdSetFeatures(&swkbd, SWKBD_DARKEN_TOP_SCREEN | SWKBD_ALLOW_HOME);
    SwkbdButton btn = swkbdInputText(&swkbd, ioBuf, bufSz);
    if (lastTickPtr) *lastTickPtr = osGetTime();
    return btn;
}

static int next_utf8_cp(const char* s, uint32_t* outCp) {
    unsigned char c0 = (unsigned char)s[0];
    if (c0 == 0) {
        if (outCp) *outCp = 0;
        return 0;
    }
    if (c0 < 0x80) {
        if (outCp) *outCp = c0;
        return 1;
    }
    if ((c0 & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        if (outCp) *outCp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        return 2;
    }
    if ((c0 & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        if (outCp) *outCp = ((uint32_t)(c0 & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
        return 3;
    }
    if ((c0 & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        if (outCp) *outCp = ((uint32_t)(c0 & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) | ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
        return 4;
    }
    if (outCp) *outCp = 0xFFFD;
    return 1;
}

static inline bool is_ascii_glyph(uint32_t cp) {
    return (cp >= 32 && cp <= 126);
}

static uint32_t fold_latin_accent(uint32_t cp) {
    switch (cp) {
        case 0x00E1: case 0x00E0: case 0x00E2: case 0x00E4: case 0x00E3: case 0x00E5: return 'a';
        case 0x00C1: case 0x00C0: case 0x00C2: case 0x00C4: case 0x00C3: case 0x00C5: return 'A';
        case 0x00E9: case 0x00E8: case 0x00EA: case 0x00EB: return 'e';
        case 0x00C9: case 0x00C8: case 0x00CA: case 0x00CB: return 'E';
        case 0x00ED: case 0x00EC: case 0x00EE: case 0x00EF: return 'i';
        case 0x00CD: case 0x00CC: case 0x00CE: case 0x00CF: return 'I';
        case 0x00F3: case 0x00F2: case 0x00F4: case 0x00F6: case 0x00F5: return 'o';
        case 0x00D3: case 0x00D2: case 0x00D4: case 0x00D6: case 0x00D5: return 'O';
        case 0x00FA: case 0x00F9: case 0x00FB: case 0x00FC: return 'u';
        case 0x00DA: case 0x00D9: case 0x00DB: case 0x00DC: return 'U';
        case 0x00F1: return 'n';
        case 0x00D1: return 'N';
        case 0x00E7: return 'c';
        case 0x00C7: return 'C';
        case 0x00FD: case 0x00FF: return 'y';
        case 0x00DD: return 'Y';
        case 0x00A1: return '!';
        case 0x00BF: return '?';
        case 0x2018: case 0x2019: return '\'';
        case 0x201C: case 0x201D: return '"';
        case 0x2013: case 0x2014: return '-';
        default: return cp;
    }
}

void nuke_weird_utf8_chars(const char* src, char* dst, size_t dstSize) {
    if (!src || !dst || dstSize == 0) return;
    size_t s = 0, d = 0;

    if ((unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) {
        s = 3;
    }

    while (src[s] != '\0' && d + 1 < dstSize) {
        uint32_t cp = 0;
        int len = next_utf8_cp(src + s, &cp);
        if (len <= 0) break;

        if (cp == '\t') {
            dst[d++] = ' ';
        } else if (cp >= 32 && cp != 0xFFFD) {
            if (d + (size_t)len >= dstSize) break;
            for (int k = 0; k < len; k++) dst[d++] = src[s + k];
        }
        s += (size_t)len;
    }
    dst[d] = '\0';
    while (d > 0 && (dst[d - 1] == ' ' || dst[d - 1] == '\t' || dst[d - 1] == '\r' || dst[d - 1] == '\n')) {
        dst[--d] = '\0';
    }
}

void chop_ext_copy(const char* src, char* dst, size_t dstSize) {
    if (!dst || dstSize == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, dstSize, "%s", src);
    if (strcmp(dst, "..") == 0) return;
    char* dot = strrchr(dst, '.');
    if (dot && dot > dst) *dot = '\0';
}

void chop_utf8_chars(const char* src, char* dst, size_t dstSize, int maxChars) {
    if (!src || !dst || dstSize == 0) return;
    size_t s = 0, d = 0;
    int chars = 0;
    while (src[s] != '\0' && chars < maxChars) {
        uint32_t cp = 0;
        int len = next_utf8_cp(src + s, &cp);
        if (len <= 0 || d + (size_t)len >= dstSize) break;
        for (int k = 0; k < len; k++) dst[d++] = src[s + k];
        s += (size_t)len;
        chars++;
    }
    dst[d] = '\0';
}

void init_font_stuff(void) { //reminds me to maro...
    fontSheet1 = C2D_SpriteSheetLoad("romfs:/gfx/font1.t3x");
    fontSheet2 = C2D_SpriteSheetLoad("romfs:/gfx/font2.t3x");

    if (fontSheet1) fontTex1 = C2D_SpriteSheetGetImage(fontSheet1, 0).tex;
    if (fontSheet2) fontTex2 = C2D_SpriteSheetGetImage(fontSheet2, 0).tex;
    if (!fontTex1 && fontTex2) fontTex1 = fontTex2;
    if (!fontTex2 && fontTex1) fontTex2 = fontTex1;

    sysTextBuf = C2D_TextBufNew(1024);
    sysMeasureBuf = C2D_TextBufNew(256);

    for (int i = 0; i < 96; i++) {
        int col = i % 16;
        int row = i / 16;
        fontGlyphs[i].width = 32;
        fontGlyphs[i].height = 64;
        fontGlyphs[i].left = (float)(col * 32) / 512.0f;
        fontGlyphs[i].right = (float)((col + 1) * 32) / 512.0f;
        fontGlyphs[i].top = 1.0f - (float)(row * 64) / 512.0f;
        fontGlyphs[i].bottom = 1.0f - (float)((row + 1) * 64) / 512.0f;
    }
}

void nuke_font_stuff(void) {
    if (fontSheet1) { C2D_SpriteSheetFree(fontSheet1); fontSheet1 = NULL; }
    if (fontSheet2) { C2D_SpriteSheetFree(fontSheet2); fontSheet2 = NULL; }
    fontTex1 = NULL;
    fontTex2 = NULL;
    if (sysTextBuf) { C2D_TextBufDelete(sysTextBuf); sysTextBuf = NULL; }
    if (sysMeasureBuf) { C2D_TextBufDelete(sysMeasureBuf); sysMeasureBuf = NULL; }
}

static float handle_sys_run(const char* seg, bool draw, float x, float y, float z, float scale, u32 color) {
    C2D_TextBuf buf = draw ? sysTextBuf : sysMeasureBuf;
    if (!buf || !seg || seg[0] == '\0') return 0.0f;
    if (!draw) C2D_TextBufClear(buf);
    C2D_Text t;
    if (!C2D_TextParse(&t, buf, seg)) return 0.0f;
    float sysScale = scale * 1.45f;
    if (draw) {
        C2D_TextOptimize(&t);
        C2D_DrawText(&t, C2D_WithColor, x, y + (10.0f * scale), z, sysScale, sysScale, color);
    }
    return t.width * sysScale;
}

static float walk_font_runs(bool draw, float x, float y, float z, float scale, u32 color, const char* str) {
    if (!str) return 0.0f;
    if (draw && (!fontTex1 || !fontTex2)) return 0.0f;

    C3D_Tex* curTex = (global10FpsFrame == 0) ? fontTex1 : fontTex2;
    float curX = x;
    float step = 20.0f * scale;
    C2D_ImageTint tint;
    if (draw) C2D_PlainImageTint(&tint, color, 1.0f);

    char runBuf[256];
    size_t runLen = 0;

    for (size_t i = 0; str[i] != '\0'; ) {
        uint32_t cp = 0;
        int len = next_utf8_cp(str + i, &cp);
        if (len <= 0) break;
        cp = fold_latin_accent(cp);

        if (is_ascii_glyph(cp)) {
            if (runLen > 0) {
                runBuf[runLen] = '\0';
                curX += handle_sys_run(runBuf, draw, curX, y, z, scale, color);
                runLen = 0;
            }
            if (cp == ' ') {
                curX += 14.0f * scale;
            } else {
                if (draw) {
                    C2D_Image charImg = { curTex, &fontGlyphs[(int)cp - 32] };
                    C2D_DrawImageAt(charImg, curX, y, z, &tint, scale, scale);
                }
                curX += step;
            }
        } else {
            if (runLen + (size_t)len >= sizeof(runBuf)) {
                runBuf[runLen] = '\0';
                curX += handle_sys_run(runBuf, draw, curX, y, z, scale, color);
                runLen = 0;
            }
            for (int k = 0; k < len; k++) runBuf[runLen++] = str[i + k];
        }
        i += (size_t)len;
    }
    if (runLen > 0) {
        runBuf[runLen] = '\0';
        curX += handle_sys_run(runBuf, draw, curX, y, z, scale, color);
    }
    return curX - x;
}

float measure_font_w(float scale, const char* str) {
    return walk_font_runs(false, 0.0f, 0.0f, 0.0f, scale, 0, str);
}

void draw_font_z(float x, float y, float z, float scale, u32 color, const char* str) {
    walk_font_runs(true, x, y, z, scale, color, str);
}

void draw_font(float x, float y, float scale, u32 color, const char* str) { //NO PLEASE, NO MORE DRAWING PLEASEEEE RNFRNFSDH
    draw_font_z(x, y, CFG_DEPTH_TEXTS, scale, color, str);
}

void draw_font_mid(float cx, float y, float scale, u32 color, const char* str) {
    float w = measure_font_w(scale, str);
    draw_font(cx - (w * 0.5f), y, scale, color, str);
}

void draw_scrolling_text_z(float x, float y, float z, float maxW, float scale, u32 color, const char* str, float elapsed) {
    if (!fontTex1 || !fontTex2 || !str) return;

    float textW = measure_font_w(scale, str);
    if (textW <= maxW) {
        draw_font_z(x, y, z, scale, color, str);
        return;
    }

    C3D_Tex* curTex = (global10FpsFrame == 0) ? fontTex1 : fontTex2;
    float step = 20.0f * scale;
    float excess = textW - maxW;
    float travelTime = excess / 28.0f;
    if (travelTime < 0.6f) travelTime = 0.6f;
    float pauseTime = 1.4f;
    float period = 2.0f * (pauseTime + travelTime);
    float t = fmodf(elapsed, period);
    if (t < 0.0f) t += period;

    float offset = 0.0f;
    if (t < pauseTime) {
        offset = 0.0f;
    } else if (t < pauseTime + travelTime) {
        offset = smooth_curve((t - pauseTime) / travelTime) * excess;
    } else if (t < 2.0f * pauseTime + travelTime) {
        offset = excess;
    } else {
        offset = (1.0f - smooth_curve((t - (2.0f * pauseTime + travelTime)) / travelTime)) * excess;
    }

    float startX = x - offset;
    float fadeEdge = 16.0f;
    float remRight = excess - offset;
    float leftStrength  = (offset < fadeEdge)   ? (offset / fadeEdge)   : 1.0f;
    float rightStrength = (remRight < fadeEdge) ? (remRight / fadeEdge) : 1.0f;

    for (size_t i = 0; str[i] != '\0'; ) {
        uint32_t cp = 0;
        int len = next_utf8_cp(str + i, &cp);
        if (len <= 0) break;
        cp = fold_latin_accent(cp);

        float charX = startX;
        if (cp == ' ') {
            startX += 14.0f * scale;
            i += (size_t)len;
            continue;
        }

        char gBuf[8];
        float gW = step;
        bool isCustom = is_ascii_glyph(cp);
        if (!isCustom) {
            int kMax = (len < 7) ? len : 7;
            memcpy(gBuf, str + i, (size_t)kMax);
            gBuf[kMax] = '\0';
            gW = handle_sys_run(gBuf, false, 0, 0, 0, scale, 0);
            if (gW <= 0.5f) gW = 14.0f * scale;
        }

        startX += gW;
        i += (size_t)len;

        float charCenter = charX + gW * 0.5f;
        if (charX + 2.0f < x || charX + gW > x + maxW + 2.0f) continue;

        float rawL = (charCenter - x) / fadeEdge;
        if (rawL < 0.0f) rawL = 0.0f; else if (rawL > 1.0f) rawL = 1.0f;
        float rawR = (x + maxW - charCenter) / fadeEdge;
        if (rawR < 0.0f) rawR = 0.0f; else if (rawR > 1.0f) rawR = 1.0f;

        float alpha = (1.0f - leftStrength * (1.0f - rawL)) * (1.0f - rightStrength * (1.0f - rawR));
        if (alpha <= 0.02f) continue;

        u32 a = (u32)(((color >> 24) & 0xFF) * alpha);
        u32 charColor = (color & 0x00FFFFFF) | (a << 24);

        if (isCustom) {
            C2D_ImageTint tint;
            C2D_PlainImageTint(&tint, charColor, 1.0f);
            C2D_Image charImg = { curTex, &fontGlyphs[(int)cp - 32] };
            C2D_DrawImageAt(charImg, charX, y, z, &tint, scale, scale);
        } else {
            handle_sys_run(gBuf, true, charX, y, z, scale, charColor);
        }
    }
}

void draw_scrolling_text(float x, float y, float maxW, float scale, u32 color, const char* str, float elapsed) {
    draw_scrolling_text_z(x, y, CFG_DEPTH_TEXTS, maxW, scale, color, str, elapsed);
}

static int split_lyric_into_rows(float maxW, float scale, const char* text, char outLines[4][256], float* outScale) {
    float effScale = scale;
    int lineCount = 0;
    for (int attempt = 0; attempt < 3; attempt++) {
        lineCount = 0;
        char cur[256] = "";
        const char* p = text;
        bool overflow = false;

        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            const char* sp = strchr(p, ' ');
            char word[128];
            if (sp) {
                size_t wl = (size_t)(sp - p);
                if (wl >= sizeof(word)) wl = sizeof(word) - 1;
                memcpy(word, p, wl);
                word[wl] = '\0';
                p = sp + 1;
            } else {
                snprintf(word, sizeof(word), "%.*s", (int)(sizeof(word) - 1), p);
                p += strlen(p);
            }

            char cand[256];
            if (cur[0] == '\0') {
                snprintf(cand, sizeof(cand), "%.*s", (int)(sizeof(cand) - 1), word);
            } else {
                size_t cl = strlen(cur);
                if (cl >= sizeof(cand) - 1) cl = sizeof(cand) - 1;
                memcpy(cand, cur, cl);
                cand[cl] = '\0';
                if (cl + 2 < sizeof(cand)) {
                    cand[cl] = ' ';
                    snprintf(cand + cl + 1, sizeof(cand) - cl - 1, "%s", word);
                }
            }

            if (cur[0] != '\0' && measure_font_w(effScale, cand) > maxW) {
                if (lineCount < 2 || (attempt == 2 && lineCount < 3)) {
                    snprintf(outLines[lineCount++], 256, "%s", cur);
                    snprintf(cur, sizeof(cur), "%s", word);
                } else if (attempt < 2) {
                    overflow = true;
                    break;
                } else {
                    snprintf(cur, sizeof(cur), "%s", cand);
                }
            } else {
                snprintf(cur, sizeof(cur), "%s", cand);
            }
        }
        if (!overflow && cur[0] != '\0') {
            int lim = (attempt == 2) ? 4 : 3;
            if (lineCount < lim) snprintf(outLines[lineCount++], 256, "%s", cur);
            else overflow = true;
        }
        if (!overflow || attempt == 2) break;
        effScale *= 0.84f;
    }
    if (outScale) *outScale = effScale;
    return lineCount;
}

float how_tall_is_lyric(float maxW, float scale, const char* text) {
    if (!text || text[0] == '\0') return 0.0f;
    char lines[4][256];
    float effScale = scale;
    int lineCount = split_lyric_into_rows(maxW, scale, text, lines, &effScale);
    return (lineCount > 0) ? ((float)lineCount * (31.0f * effScale)) : 0.0f;
}

void draw_lrc_line(float cx, float cy, float maxW, float scale, u32 color, const char* text) {
    if (!text || text[0] == '\0') return;
    char lines[4][256];
    float effScale = scale;
    int lineCount = split_lyric_into_rows(maxW, scale, text, lines, &effScale);
    if (lineCount <= 0) return;

    float lineH = 31.0f * effScale;
    float startY = cy - ((float)lineCount * lineH) * 0.5f;
    for (int i = 0; i < lineCount; i++) {
        float rowScale = effScale;
        float w = measure_font_w(rowScale, lines[i]);
        if (w > maxW && w > 1.0f) rowScale *= (maxW / w);
        draw_font_mid(cx, startY + (float)i * lineH, rowScale, color, lines[i]);
    }
}

void draw_boing_loading(float x, float y, float scale, float animTime, u8 alpha) {
    if (!fontTex1 || !fontTex2 || alpha == 0) return;

    const char* msg = "Loading...";
    C3D_Tex* curTex = (global10FpsFrame == 0) ? fontTex1 : fontTex2;
    float step = 20.0f * scale;
    float curX = x;

    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, C2D_Color32(255, 255, 255, alpha), 1.0f);

    for (int i = 0; msg[i] != '\0'; i++) {
        float s = sinf(animTime * 7.5f - (float)i * 0.55f);
        float bounceY = (s > 0.0f) ? (-s * 6.5f) : 0.0f;
        int idx = (int)(unsigned char)msg[i] - 32;
        if (idx >= 0 && idx < 96) {
            C2D_Image charImg = { curTex, &fontGlyphs[idx] };
            C2D_DrawImageAt(charImg, curX, y + bounceY, 0.99f, &tint, scale, scale);
        }
        curX += step;
    }
}
