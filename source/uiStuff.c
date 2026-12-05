#include "app_state.h"
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include "stb_image.h"

#define MAX_TOUCH_STARS 48

typedef struct {
    bool active;
    float x, y, vx, vy, angle, angVel, scale, age, life;
    int frameOff;
} TouchStar;

static TouchStar touchStars[MAX_TOUCH_STARS];
static int touchStarNext = 0;

static C3D_Tex haloGlowTex;
static Tex3DS_SubTexture haloGlowSubtex;
static bool hasHaloGlowTex = false;

static C3D_Tex irisMaskTex;
static Tex3DS_SubTexture irisMaskSubtex;
static bool hasIrisMaskTex = false;
static uint8_t mortonLUT[64];
static uint8_t irisTileDirty[15][25];
static int irisPrevBaseAlpha = -1;

static void draw_sheet_spr(C2D_SpriteSheet sheet, int idx, float cx, float cy, float sx, float sy, float depth, const C2D_ImageTint* tint) {
    if (!sheet) return;
    C2D_Image img = C2D_SpriteSheetGetImage(sheet, idx);
    float w = (float)img.subtex->width * sx;
    float h = (float)img.subtex->height * sy;
    C2D_DrawImageAt(img, cx - w * 0.5f, cy - h * 0.5f, depth, tint, sx, sy);
}

static inline int pick_10fps(int idxA, int idxB) {
    return (global10FpsFrame == 0) ? idxA : idxB;
}

void nuke_ui_textures(void) {
    if (hasHaloGlowTex) { C3D_TexDelete(&haloGlowTex); hasHaloGlowTex = false; }
    if (hasIrisMaskTex) { C3D_TexDelete(&irisMaskTex); hasIrisMaskTex = false; }
    if (hasFilesPreviewTex) { C3D_TexDelete(&filesPreviewTex); hasFilesPreviewTex = false; }
    if (hasPhotoPreviewTex) { C3D_TexDelete(&photoPreviewTex); hasPhotoPreviewTex = false; }
    if (hasPlAddCoverTex) { C3D_TexDelete(&plAddCoverTex); hasPlAddCoverTex = false; }
    for (int i = 0; i < 10; i++) {
        if (hasCustomAgustina[i]) { C3D_TexDelete(&customAgustinaTex[i]); hasCustomAgustina[i] = false; }
    }
}

static void draw_ui_icon_px(int idx1, int idx2, float cx, float cy, float targetPx, float depth, const C2D_ImageTint* tint) {
    if (!uiSheet) return;
    C2D_Image img = C2D_SpriteSheetGetImage(uiSheet, pick_10fps(idx1, idx2));
    float w0 = (float)img.subtex->width;
    float h0 = (float)img.subtex->height;
    float m = (w0 > h0) ? w0 : h0;
    if (m < 1.0f) m = 1.0f;
    float sc = targetPx / m;
    C2D_DrawImageAt(img, cx - w0 * sc * 0.5f, cy - h0 * sc * 0.5f, depth, tint, sc, sc);
}

static void draw_ui2_icon_px(int idx1, int idx2, float cx, float cy, float targetPx, float depth, const C2D_ImageTint* tint) {
    if (!uiSheet2) return;
    C2D_Image img = C2D_SpriteSheetGetImage(uiSheet2, pick_10fps(idx1, idx2));
    float w0 = (float)img.subtex->width;
    float h0 = (float)img.subtex->height;
    float m = (w0 > h0) ? w0 : h0;
    if (m < 1.0f) m = 1.0f;
    float sc = targetPx / m;
    C2D_DrawImageAt(img, cx - w0 * sc * 0.5f, cy - h0 * sc * 0.5f, depth, tint, sc, sc);
}

void draw_back_icon_3ds(float cx, float cy, float targetPx, float depth, u32 col) {
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, col, 1.0f);
    draw_ui2_icon_px(ui2_sprites_back1_idx, ui2_sprites_back2_idx, cx, cy, targetPx, depth, &tint);
}

static void draw_ui2_rect(int idx1, int idx2, float x, float y, float w, float h, float depth, const C2D_ImageTint* tint) {
    if (!uiSheet2) return;
    C2D_Image img = C2D_SpriteSheetGetImage(uiSheet2, pick_10fps(idx1, idx2));
    float w0 = (float)img.subtex->width;
    float h0 = (float)img.subtex->height;
    if (w0 < 1.0f || h0 < 1.0f) return;
    C2D_DrawImageAt(img, x, y, depth, tint, w / w0, h / h0);
}

void load_pl_add_cover(const char* m3uPath) {
    if (hasPlAddCoverTex) { C3D_TexDelete(&plAddCoverTex); hasPlAddCoverTex = false; }
    if (!m3uPath || m3uPath[0] == '\0') return;
    FILE* pf = fopen(m3uPath, "r");
    if (!pf) return;
    char ln[512];
    while (fgets(ln, sizeof(ln), pf)) {
        char* nl = strpbrk(ln, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(ln, "#EXTIMG:", 8) == 0 && ln[8] != '\0') {
            grab_img_cover(ln + 8, &plAddCoverTex, &hasPlAddCoverTex);
            break;
        }
    }
    fclose(pf);
}

void open_pl_picker(const char* trackPath, const char* trackTitle) {
    if (!trackPath || trackPath[0] == '\0') return;
    snprintf(plPickerTrackPath, sizeof(plPickerTrackPath), "%.*s", (int)(sizeof(plPickerTrackPath) - 1), trackPath);
    snprintf(plPickerTrackTitle, sizeof(plPickerTrackTitle), "%.*s", (int)(sizeof(plPickerTrackTitle) - 1),
             (trackTitle && trackTitle[0]) ? trackTitle : path_basename(trackPath));
    plPickerCount = list_all_playlists(plPickerList, MAX_MANAGED_PLAYLISTS);
    plPickerSel = plPickerScroll = 0;
    plPickerOpen = true;
    photoPickerOpen = false;
}

void update_pic_preview(void) {
    if (!photoPickerOpen || photoPickerCount <= 0 || photoPickerSel < 0 || photoPickerSel >= photoPickerCount) return;
    if (photoPreviewLoadedIdx == photoPickerSel && hasPhotoPreviewTex) return;
    photoPreviewLoadedIdx = photoPickerSel;
    grab_img_cover(photoPickerPaths[photoPickerSel], &photoPreviewTex, &hasPhotoPreviewTex);
}

void open_pic_picker(const char* m3uPath) {
    if (!m3uPath || m3uPath[0] == '\0') return;
    snprintf(photoPickerTargetPl, sizeof(photoPickerTargetPl), "%.*s", (int)(sizeof(photoPickerTargetPl) - 1), m3uPath);
    photoPickerCount = scan_3ds_pics(photoPickerPaths, MAX_3DS_PHOTOS);
    photoPickerSel = photoPickerScroll = 0;
    photoPreviewLoadedIdx = -1;
    photoPickerOpen = true;
    plPickerOpen = false;
    update_pic_preview();
}

bool ask_playlist_name(const char* hint, const char* initial, char* outBuf, size_t outSz, u64* lastTickPtr) {
    char inputBuf[48];
    snprintf(inputBuf, sizeof(inputBuf), "%.*s", (int)(sizeof(inputBuf) - 1), initial ? initial : "");
    if (prompt_swkbd_thingy(hint ? hint : "playlist name,,", "cancel", "save", 32, inputBuf, sizeof(inputBuf), lastTickPtr) == SWKBD_BUTTON_RIGHT && inputBuf[0]) {
        if (outBuf && outSz > 0) snprintf(outBuf, outSz, "%s", inputBuf);
        return true;
    }
    return false;
}

static float rand_unit_f(void) { return (float)(rand() & 0x7FFF) / 32767.0f; }

void pop_touch_stars(float x, float y) {
    if (!touchStarsEnabled) return;
    int count = 3 + (rand() % 3);
    for (int i = 0; i < count; i++) {
        TouchStar* s = &touchStars[touchStarNext];
        touchStarNext = (touchStarNext + 1) % MAX_TOUCH_STARS;
        float spread = (((float)i + 0.5f) / (float)count - 0.5f) * 2.0f + (rand_unit_f() - 0.5f) * 0.45f;
        float speedX = spread * (78.0f + rand_unit_f() * 48.0f);
        if (fabsf(speedX) < 18.0f) speedX = (speedX >= 0.0f) ? 24.0f : -24.0f;

        s->active = true;
        s->x = x + (rand_unit_f() - 0.5f) * 8.0f;
        s->y = y + (rand_unit_f() - 0.5f) * 8.0f;
        s->vx = speedX;
        s->vy = -(68.0f + rand_unit_f() * 72.0f);
        s->angle = (rand_unit_f() - 0.5f) * 1.4f;
        s->angVel = (rand_unit_f() - 0.5f) * 10.5f;
        s->scale = 0.17f + rand_unit_f() * 0.09f;
        s->age = 0.0f;
        s->life = 0.55f + rand_unit_f() * 0.30f;
        s->frameOff = rand() & 1;
    }
}

void tick_touch_stars(float dt) {
    float drag = 1.0f - 1.1f * dt;
    if (drag < 0.80f) drag = 0.80f;
    for (int i = 0; i < MAX_TOUCH_STARS; i++) {
        TouchStar* s = &touchStars[i];
        if (!s->active) continue;
        s->age += dt;
        if (s->age >= s->life || s->y > 265.0f) { s->active = false; continue; }
        s->vx *= drag;
        s->vy += 350.0f * dt;
        s->x += s->vx * dt;
        s->y += s->vy * dt;
        s->angle += s->angVel * dt;
    }
}

static void draw_touch_stars(void) {
    if (!uiSheet) return;
    for (int i = 0; i < MAX_TOUCH_STARS; i++) {
        TouchStar* s = &touchStars[i];
        if (!s->active) continue;
        float u = (s->age < s->life) ? (s->age / s->life) : 1.0f;
        float alpha = (u < 0.55f) ? 1.0f : (1.0f - (u - 0.55f) / 0.45f);
        if (alpha <= 0.01f) continue;
        float sc = s->scale * ((u < 0.12f) ? (0.45f + (u / 0.12f) * 0.55f) : (1.0f - u * 0.25f));
        int sprIdx = ((global10FpsFrame ^ s->frameOff) == 0) ? ui_sprites_star1_idx : ui_sprites_star2_idx;
        C2D_Image img = C2D_SpriteSheetGetImage(uiSheet, sprIdx);
        C2D_ImageTint tint;
        C2D_AlphaImageTint(&tint, alpha);

        C3D_Mtx saved;
        C2D_ViewSave(&saved);
        C2D_ViewTranslate(s->x, s->y);
        C2D_ViewRotate(s->angle);
        C2D_ViewScale(sc, sc);
        C2D_DrawImageAt(img, -(float)img.subtex->width * 0.5f, -(float)img.subtex->height * 0.5f, 0.89f, &tint, 1.0f, 1.0f);
        C2D_ViewRestore(&saved);
    }
}

void bonk_agustina(void) {
    agustinaSquashTime = 0.001f;
    beep_squash_sfx();
}

static bool row_is_playing_track(int idx) {
    if (!isPlaying || idx < 0 || idx >= fileCount || fileList[idx].is_dir || fileList[idx].is_playlist) return false;
    char rowPath[1280];
    join_path(rowPath, sizeof(rowPath), currentDir, fileList[idx].name);
    return strcmp(currentTrackPath, rowPath) == 0;
}

static void clip_bottom_y(int y0, int y1) {
    C2D_Flush();
    if (y0 < 0) y0 = 0;
    if (y1 > 240) y1 = 240;
    if (y0 <= 0 && y1 >= 240) { C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0); return; }
    if (y1 <= y0) y1 = y0 + 1;
    C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)(240 - y1), 0, (u32)(240 - y0), 320);
}

static void unclip_bottom(void) {
    C2D_Flush();
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}

void nuke_files_preview_cache(void) {
    filesPreviewIdx = -1;
    filesPreviewDir[0] = '\0';
    filesPreviewDebounce = 0.0f;
}

void peek_selected_song(float dt) {
    if (bottomScreenMode != 1) return;
    if (fileCount <= 0 || selectedFile < 0 || selectedFile >= fileCount) {
        filesPreviewIdx = -1;
        filesPreviewIsDir = true;
        filesPreviewIsFav = false;
        snprintf(filesPreviewTitle, sizeof(filesPreviewTitle), "-");
        snprintf(filesPreviewArtist, sizeof(filesPreviewArtist), "-");
        snprintf(filesPreviewAlbum, sizeof(filesPreviewAlbum), "-");
        return;
    }

    if (selectedFile != filesPreviewIdx || strcmp(currentDir, filesPreviewDir) != 0) {
        filesPreviewIdx = selectedFile;
        snprintf(filesPreviewDir, sizeof(filesPreviewDir), "%.*s", (int)(sizeof(filesPreviewDir) - 1), currentDir);
        const char* base = path_basename(fileList[selectedFile].name);
        if (fileList[selectedFile].is_dir) {
            filesPreviewIsDir = true; filesPreviewIsFav = false; filesPreviewHasPlCover = false;
            snprintf(filesPreviewTitle, sizeof(filesPreviewTitle), "%s", base);
            snprintf(filesPreviewArtist, sizeof(filesPreviewArtist), "foldr");
            snprintf(filesPreviewAlbum, sizeof(filesPreviewAlbum), "open: A");
            filesPreviewDebounce = 0.0f;
        } else if (fileList[selectedFile].is_playlist) {
            filesPreviewIsDir = true; filesPreviewIsFav = false; filesPreviewHasPlCover = false;
            chop_ext_copy(base, filesPreviewTitle, sizeof(filesPreviewTitle));
            static char plFullPath[1280];
            join_path(plFullPath, sizeof(plFullPath), currentDir, fileList[selectedFile].name);
            char imgPath[256] = "";
            int tCnt = 0;
            FILE* pf = fopen(plFullPath, "r");
            if (pf) {
                char ln[512];
                while (fgets(ln, sizeof(ln), pf)) {
                    char* nl = strpbrk(ln, "\r\n");
                    if (nl) *nl = '\0';
                    if (strncmp(ln, "#EXTIMG:", 8) == 0 && ln[8] != '\0') {
                        snprintf(imgPath, sizeof(imgPath), "%.*s", (int)(sizeof(imgPath) - 1), ln + 8);
                    } else if (ln[0] != '\0' && ln[0] != '#') {
                        tCnt++;
                    }
                }
                fclose(pf);
            }
            snprintf(filesPreviewArtist, sizeof(filesPreviewArtist), "%d tracks", tCnt);
            snprintf(filesPreviewAlbum, sizeof(filesPreviewAlbum), "playlist");
            if (imgPath[0] != '\0' && grab_img_cover(imgPath, &filesPreviewTex, &hasFilesPreviewTex)) {
                filesPreviewHasPlCover = true;
            }
            filesPreviewDebounce = 0.0f;
        } else {
            filesPreviewIsDir = false; filesPreviewHasPlCover = false;
            static char fullPathCheck[1280];
            join_path(fullPathCheck, sizeof(fullPathCheck), currentDir, fileList[selectedFile].name);
            filesPreviewIsFav = is_song_fav(fullPathCheck);
            chop_ext_copy(base, filesPreviewTitle, sizeof(filesPreviewTitle));
            snprintf(filesPreviewArtist, sizeof(filesPreviewArtist), "loading,,,");
            snprintf(filesPreviewAlbum, sizeof(filesPreviewAlbum), ",,,");
            filesPreviewDebounce = 0.12f;
        }
        return;
    }

    if (filesPreviewDebounce > 0.0f) {
        filesPreviewDebounce -= dt;
        if (filesPreviewDebounce <= 0.0f) {
            filesPreviewDebounce = 0.0f;
            if (!fileList[selectedFile].is_dir && !fileList[selectedFile].is_playlist) {
                static char fullPath[1280];
                join_path(fullPath, sizeof(fullPath), currentDir, fileList[selectedFile].name);
                const char* base = path_basename(fileList[selectedFile].name);
                filesPreviewIsFav = is_song_fav(fullPath);
                float tmpBpm = 0.0f; bool tmpHasBpm = false;
                grab_song_tags(fullPath, base,
                               filesPreviewTitle, sizeof(filesPreviewTitle),
                               filesPreviewArtist, sizeof(filesPreviewArtist),
                               filesPreviewAlbum, sizeof(filesPreviewAlbum),
                               &tmpBpm, &tmpHasBpm);
                if (filesPreviewTitle[0] == '\0') chop_ext_copy(base, filesPreviewTitle, sizeof(filesPreviewTitle));
                if (filesPreviewArtist[0] == '\0') snprintf(filesPreviewArtist, sizeof(filesPreviewArtist), "Unknown Artist");
                if (filesPreviewAlbum[0] == '\0') snprintf(filesPreviewAlbum, sizeof(filesPreviewAlbum), "Unknown Album");

                coverSubtex.width = 128; coverSubtex.height = 128;
                coverSubtex.left = 0.0f; coverSubtex.top = 1.0f;
                coverSubtex.right = 1.0f; coverSubtex.bottom = 0.0f;
                grab_song_cover(fullPath, &filesPreviewTex, &hasFilesPreviewTex, 210, 125, 165);
            }
        }
    }
}

static void fit_text_w(const char* src, char* dst, size_t dstSize, float scale, float maxW) {
    snprintf(dst, dstSize, "%s", src);
    if (measure_font_w(scale, dst) <= maxW) return;
    int total = 0;
    for (const char* p = src; *p; p++) if (((unsigned char)*p & 0xC0) != 0x80) total++;
    int lo = 1, hi = total, best = 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        chop_utf8_chars(src, dst, dstSize, mid);
        if (measure_font_w(scale, dst) <= maxW) { best = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    chop_utf8_chars(src, dst, dstSize, best);
}

static void draw_peek_cover(C3D_Tex* tex, const Tex3DS_SubTexture* subtex, float cx, float cy, float scale, float depth, u32 tintColor) {
    if (!tex || !subtex) return;
    C2D_Image cImg = { tex, subtex };
    C2D_ImageTint tint;
    if (tintColor != 0xFFFFFFFF) {
        C2D_PlainImageTint(&tint, C2D_Color32(0, 0, 0, (u8)((tintColor >> 24) & 0xFF)), 0.42f);
    }
    float sizeMul = 128.0f / (float)subtex->width;
    C3D_Mtx savedView;
    C2D_ViewSave(&savedView);
    C2D_ViewTranslate(cx, cy);
    C2D_ViewScale(scale * sizeMul, scale * sizeMul);
    C2D_DrawImageAt(cImg, -(float)subtex->width * 0.5f, -(float)subtex->height * 0.5f, depth, (tintColor == 0xFFFFFFFF) ? NULL : &tint, 1.0f, 1.0f);
    C2D_ViewRestore(&savedView);
}

static void draw_quad_cover( //i mean... looks ok... yk...
    C3D_Tex* tex, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
    float depth, u32 tintColor) {
    if (!tex) return;
    float hLeft = y3 - y0, hRight = y2 - y1;
    if (hLeft <= 0.0f || hRight <= 0.0f) return;

    if (depth >= CFG_DEPTH_COVER_MAIN - 0.05f) {
        u32 backCol = C2D_Color32(10, 11, 14, 255);
        C2D_DrawTriangle(x0, y0, backCol, x1, y1, backCol, x2, y2, backCol, depth - 0.001f);
        C2D_DrawTriangle(x0, y0, backCol, x2, y2, backCol, x3, y3, backCol, depth - 0.001f);
    }

    float q = hLeft / hRight;
    C2D_ImageTint tint;
    bool hasTint = (tintColor != 0xFFFFFFFF);
    if (hasTint) {
        if (fabsf(depth - CFG_DEPTH_COVER_SHADOW) <= 0.01f) C2D_PlainImageTint(&tint, tintColor, 1.0f);
        else C2D_AlphaImageTint(&tint, (float)((tintColor >> 24) & 0xFF) / 255.0f);
    }

    Tex3DS_SubTexture sliceSub = { 128, 128, 0.0f, 1.0f, 1.0f, 0.0f };
    for (int i = 0; i < CFG_PERSPECTIVE_SLICES; i++) {
        float s0 = (float)i / (float)CFG_PERSPECTIVE_SLICES;
        float s1 = (float)(i + 1) / (float)CFG_PERSPECTIVE_SLICES;
        sliceSub.left = s0 / (s0 + (1.0f - s0) * q);
        sliceSub.right = s1 / (s1 + (1.0f - s1) * q);

        float sx0 = ((x0 + s0 * (x1 - x0)) + (x3 + s0 * (x2 - x3))) * 0.5f;
        float sx1 = ((x0 + s1 * (x1 - x0)) + (x3 + s1 * (x2 - x3))) * 0.5f;
        float yt0 = y0 + s0 * (y1 - y0), yt1 = y0 + s1 * (y1 - y0);
        float yb0 = y3 + s0 * (y2 - y3), yb1 = y3 + s1 * (y2 - y3);
        float syTop = (yt0 < yt1) ? yt0 : yt1;
        float syBot = (yb0 > yb1) ? yb0 : yb1;

        C2D_Image sliceImg = { tex, &sliceSub };
        C2D_DrawParams params = {
            .pos = { sx0, syTop, (sx1 - sx0) + CFG_SUBPIXEL_OVERLAP, (syBot - syTop) + 0.6f },
            .center = { 0.0f, 0.0f }, .depth = depth, .angle = 0.0f
        };
        C2D_DrawImage(sliceImg, &params, hasTint ? &tint : NULL);
    }
}

static void draw_quad_with_shadow(C3D_Tex* tex, float x0, float y0, float x1, float y1,
                                  float x2, float y2, float x3, float y3, float shadowMul) {
    draw_quad_cover(tex,
        x0 + CFG_COVER_SHADOW_OFF_X, y0 + CFG_COVER_SHADOW_OFF_Y,
        x1 + CFG_COVER_SHADOW_OFF_X, y1 + CFG_COVER_SHADOW_OFF_Y,
        x2 + CFG_COVER_SHADOW_OFF_X, y2 + CFG_COVER_SHADOW_OFF_Y,
        x3 + CFG_COVER_SHADOW_OFF_X, y3 + CFG_COVER_SHADOW_OFF_Y,
        CFG_DEPTH_COVER_SHADOW, C2D_Color32(0, 0, 0, (u32)(CFG_COVER_SHADOW_ALPHA * shadowMul)));
    draw_quad_cover(tex, x0, y0, x1, y1, x2, y2, x3, y3, CFG_DEPTH_COVER_MAIN, 0xFFFFFFFF);
}

static void draw_quad_cover_progress(C3D_Tex* colorTex, C3D_Tex* grayTex,
                                     float x0, float y0, float x1, float y1,
                                     float x2, float y2, float x3, float y3, float colorFrac) {
    if (!colorTex) return;
    float hLeft = y3 - y0, hRight = y2 - y1;
    if (hLeft <= 0.0f || hRight <= 0.0f) return;

    draw_quad_cover(colorTex,
        x0 + CFG_COVER_SHADOW_OFF_X, y0 + CFG_COVER_SHADOW_OFF_Y,
        x1 + CFG_COVER_SHADOW_OFF_X, y1 + CFG_COVER_SHADOW_OFF_Y,
        x2 + CFG_COVER_SHADOW_OFF_X, y2 + CFG_COVER_SHADOW_OFF_Y,
        x3 + CFG_COVER_SHADOW_OFF_X, y3 + CFG_COVER_SHADOW_OFF_Y,
        CFG_DEPTH_COVER_SHADOW, C2D_Color32(0, 0, 0, CFG_COVER_SHADOW_ALPHA));

    u32 backCol = C2D_Color32(10, 11, 14, 255);
    C2D_DrawTriangle(x0, y0, backCol, x1, y1, backCol, x2, y2, backCol, CFG_DEPTH_COVER_MAIN - 0.001f);
    C2D_DrawTriangle(x0, y0, backCol, x2, y2, backCol, x3, y3, backCol, CFG_DEPTH_COVER_MAIN - 0.001f);

    float prog = (colorFrac < 0.0f) ? 0.0f : ((colorFrac > 1.0f) ? 1.0f : colorFrac);
    float vSplit = 1.0f - prog;
    float texSplit = prog;
    float q = hLeft / hRight;
    C3D_Tex* topTex = (grayTex && grayTex->data) ? grayTex : colorTex;
    u16 topW = (u16)((topTex->width > 0) ? topTex->width : 128);
    u16 topH = (u16)((topTex->height > 0) ? topTex->height : 128);
    u16 botW = (u16)((colorTex->width > 0) ? colorTex->width : 128);
    u16 botH = (u16)((colorTex->height > 0) ? colorTex->height : 128);

    for (int i = 0; i < CFG_PERSPECTIVE_SLICES; i++) {
        float s0 = (float)i / (float)CFG_PERSPECTIVE_SLICES;
        float s1 = (float)(i + 1) / (float)CFG_PERSPECTIVE_SLICES;
        float u0 = s0 / (s0 + (1.0f - s0) * q);
        float u1 = s1 / (s1 + (1.0f - s1) * q);

        float sx0 = ((x0 + s0 * (x1 - x0)) + (x3 + s0 * (x2 - x3))) * 0.5f;
        float sx1 = ((x0 + s1 * (x1 - x0)) + (x3 + s1 * (x2 - x3))) * 0.5f;
        float yt0 = y0 + s0 * (y1 - y0), yt1 = y0 + s1 * (y1 - y0);
        float yb0 = y3 + s0 * (y2 - y3), yb1 = y3 + s1 * (y2 - y3);
        float syTop = (yt0 < yt1) ? yt0 : yt1;
        float syBot = (yb0 > yb1) ? yb0 : yb1;
        float syMid = syTop + vSplit * (syBot - syTop);
        float w = (sx1 - sx0) + CFG_SUBPIXEL_OVERLAP;

        if (vSplit > 0.004f) {
            u16 sh = (u16)fmaxf(1.0f, (float)topH * vSplit);
            Tex3DS_SubTexture topSub = { topW, sh, u0, 1.0f, u1, texSplit };
            C2D_Image topImg = { topTex, &topSub };
            C2D_DrawParams tp = {
                .pos = { sx0, syTop, w, (syMid - syTop) + 0.5f },
                .center = { 0.0f, 0.0f }, .depth = CFG_DEPTH_COVER_MAIN, .angle = 0.0f
            };
            C2D_DrawImage(topImg, &tp, NULL);
        }
        if (vSplit < 0.996f) {
            u16 bh = (u16)fmaxf(1.0f, (float)botH * (1.0f - vSplit));
            Tex3DS_SubTexture botSub = { botW, bh, u0, texSplit, u1, 0.0f };
            C2D_Image botImg = { colorTex, &botSub };
            C2D_DrawParams bp = {
                .pos = { sx0, syMid, w, (syBot - syMid) + 0.6f },
                .center = { 0.0f, 0.0f }, .depth = CFG_DEPTH_COVER_MAIN, .angle = 0.0f
            };
            C2D_DrawImage(botImg, &bp, NULL);
        }
    }

    float lx = x0 + vSplit * (x3 - x0);
    float ly = y0 + vSplit * (y3 - y0);
    float rx = x1 + vSplit * (x2 - x1);
    float ry = y1 + vSplit * (y2 - y1);

    if (vSplit > 0.004f && vSplit < 0.996f) {
        u32 rimCol = C2D_Color32(0, 0, 0, 175);
        u32 lineCol = C2D_Color32(255, 255, 255, 235);
        C2D_DrawTriangle(lx, ly - 1.6f, rimCol, rx, ry - 1.6f, rimCol, rx, ry + 1.6f, rimCol, CFG_DEPTH_COVER_MAIN + 0.01f);
        C2D_DrawTriangle(lx, ly - 1.6f, rimCol, rx, ry + 1.6f, rimCol, lx, ly + 1.6f, rimCol, CFG_DEPTH_COVER_MAIN + 0.01f);
        C2D_DrawTriangle(lx, ly - 0.9f, lineCol, rx, ry - 0.9f, lineCol, rx, ry + 0.9f, lineCol, CFG_DEPTH_COVER_MAIN + 0.015f);
        C2D_DrawTriangle(lx, ly - 0.9f, lineCol, rx, ry + 0.9f, lineCol, lx, ly + 0.9f, lineCol, CFG_DEPTH_COVER_MAIN + 0.015f);
    }

    int pct = (int)(prog * 100.0f);
    if (pct < 0) pct = 0; else if (pct > 100) pct = 100;
    char pctStr[16];
    snprintf(pctStr, sizeof(pctStr), "%d%%", pct);
    float pctScale = 0.30f;
    float pctW = measure_font_w(pctScale, pctStr);
    float pctX = fmaxf(3.0f, lx - pctW - 3.0f);
    float pctY = ly - 5.5f;
    if (pctY < y0) pctY = y0;
    if (pctY > y3 - 11.0f) pctY = y3 - 11.0f;
    C2D_DrawRectSolid(pctX - 2.0f, pctY - 1.0f, CFG_DEPTH_TEXTS - 0.01f, pctW + 4.0f, 11.0f, C2D_Color32(0, 0, 0, 190));
    draw_font_z(pctX, pctY, CFG_DEPTH_TEXTS, pctScale, C2D_Color32(255, 255, 255, 255), pctStr);
}

static void init_fx_textures(void) {
    if (!hasHaloGlowTex) {
        uint8_t glow[64 * 64 * 4];
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                float dx = ((float)x - 31.5f) / 32.0f, dy = ((float)y - 31.5f) / 32.0f;
                float r2 = dx * dx + dy * dy;
                float a = (r2 < 1.0f) ? expf(-r2 * 1.9f) * (1.0f - r2) : 0.0f;
                int idx = (y * 64 + x) * 4;
                glow[idx] = glow[idx + 1] = glow[idx + 2] = 255;
                glow[idx + 3] = (uint8_t)(a * 255.0f);
            }
        }
        put_rgba8_in_tex(&haloGlowTex, &hasHaloGlowTex, glow, 64, 64, 64, 64);
        haloGlowSubtex = (Tex3DS_SubTexture){ 64, 64, 0.0f, 1.0f, 1.0f, 0.0f };
    }
    if (!hasIrisMaskTex) {
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                uint32_t m = 0;
                for (int bit = 0; bit < 3; bit++) {
                    m |= ((x >> bit) & 1) << (bit * 2);
                    m |= ((y >> bit) & 1) << (bit * 2 + 1);
                }
                mortonLUT[y * 8 + x] = (uint8_t)m;
            }
        }
        if (C3D_TexInit(&irisMaskTex, 256, 128, GPU_RGBA8)) {
            C3D_TexSetFilter(&irisMaskTex, GPU_LINEAR, GPU_LINEAR);
            C3D_TexSetWrap(&irisMaskTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
            memset(irisMaskTex.data, 0, 256 * 128 * 4);
            C3D_TexFlush(&irisMaskTex);
        }
        memset(irisTileDirty, 0, sizeof(irisTileDirty));
        irisPrevBaseAlpha = 0;
        irisMaskSubtex = (Tex3DS_SubTexture){ 200, 120, 0.0f, 1.0f, 200.0f / 256.0f, 1.0f - (120.0f / 128.0f) };
        hasIrisMaskTex = true;
    }
}

static void update_iris_mask(float lx1, float ly1, float lx2, float ly2, float r, uint8_t baseAlpha) {
    uint32_t* tiled = (uint32_t*)irisMaskTex.data;
    if (!tiled) return;

    float rIn2 = (r - 1.2f) * (r - 1.2f), rOut2 = (r + 1.2f) * (r + 1.2f);
    float invSpan = 1.0f / (rOut2 - rIn2);
    bool alphaChanged = ((int)baseAlpha != irisPrevBaseAlpha);
    uint32_t baseCol = (uint32_t)baseAlpha;

    for (int ty = 0; ty < 15; ty++) {
        float wy0 = (float)(ty * 16) + 1.0f, wy1 = wy0 + 14.0f;
        float minDy1 = ly1 - fminf(fmaxf(ly1, wy0), wy1);
        float minDy2 = ly2 - fminf(fmaxf(ly2, wy0), wy1);
        float fy1 = fmaxf(fabsf(wy0 - ly1), fabsf(wy1 - ly1));
        float fy2 = fmaxf(fabsf(wy0 - ly2), fabsf(wy1 - ly2));

        for (int tx = 0; tx < 25; tx++) {
            float wx0 = (float)(tx * 16) + 1.0f, wx1 = wx0 + 14.0f;
            float minDx1 = lx1 - fminf(fmaxf(lx1, wx0), wx1);
            float minDx2 = lx2 - fminf(fmaxf(lx2, wx0), wx1);
            uint32_t* tp = tiled + (ty * 32 + tx) * 64;

            if (minDx1 * minDx1 + minDy1 * minDy1 >= rOut2 && minDx2 * minDx2 + minDy2 * minDy2 >= rOut2) {
                if (!alphaChanged && !irisTileDirty[ty][tx]) continue;
                for (int i = 0; i < 64; i++) tp[i] = baseCol;
                irisTileDirty[ty][tx] = 0;
                continue;
            }

            float fx1 = fmaxf(fabsf(wx0 - lx1), fabsf(wx1 - lx1));
            float fx2 = fmaxf(fabsf(wx0 - lx2), fabsf(wx1 - lx2));
            if (fx1 * fx1 + fy1 * fy1 <= rIn2 || fx2 * fx2 + fy2 * fy2 <= rIn2) {
                memset(tp, 0, 64 * sizeof(uint32_t));
                irisTileDirty[ty][tx] = 1;
                continue;
            }

            for (int ly = 0; ly < 8; ly++) {
                float wy = wy0 + (float)ly * 2.0f;
                float dy1_2 = (wy - ly1) * (wy - ly1), dy2_2 = (wy - ly2) * (wy - ly2);
                for (int lx = 0; lx < 8; lx++) {
                    float wx = wx0 + (float)lx * 2.0f;
                    float d2 = fminf((wx - lx1) * (wx - lx1) + dy1_2, (wx - lx2) * (wx - lx2) + dy2_2);
                    uint32_t a = baseCol;
                    if (d2 <= rIn2) a = 0;
                    else if (d2 < rOut2) a = (uint32_t)((float)baseAlpha * (d2 - rIn2) * invSpan);
                    tp[mortonLUT[ly * 8 + lx]] = a;
                }
            }
            irisTileDirty[ty][tx] = 1;
        }
    }
    irisPrevBaseAlpha = (int)baseAlpha;
    C3D_TexFlush(&irisMaskTex);
}

static void draw_blurred_bg(C3D_Tex* tex, const Tex3DS_SubTexture* sub, float opacity) {
    if (!tex || !tex->data || opacity <= 0.001f) return;
    if (opacity > 1.0f) opacity = 1.0f;
    C2D_Image cImg = { tex, sub };
    C2D_ImageTint bgTint;
    C2D_PlainImageTint(&bgTint, C2D_Color32(0, 0, 0, (u8)(255.0f * opacity)), 0.30f);
    C2D_DrawParams bgParams = {
        .pos = { -20.0f + coverBgPanX, -20.0f + coverBgPanY, 440.0f, 280.0f },
        .center = { 0.0f, 0.0f }, .depth = CFG_DEPTH_BG_BLUR, .angle = 0.0f
    };
    C2D_DrawImage(cImg, &bgParams, &bgTint);
}

static void draw_current_blurred_bg(bool drawDimmer) {
    if (lanControlRemote && hasLanCoverTex && lanCoverTex.data) {
        draw_blurred_bg((hasLanCoverBlurTex && lanCoverBlurTex.data) ? &lanCoverBlurTex : &lanCoverTex, &lanCoverSubtex, 1.0f);
    } else if (hasCoverCurrent) {
        draw_blurred_bg(coverBlurTexCurrent.data ? &coverBlurTexCurrent : &coverTexCurrent,
                        coverBlurTexCurrent.data ? &coverBlurSubtex : &coverSubtex, 1.0f);
    }
    if (lanTxShowCover && lanTxActive && !lanTxIsUpload && hasLanTxBlurTex && lanTxBlurTex.data) {
        float progress = lanTxProgress;
        if (progress < 0.0f) progress = 0.0f;
        if (progress > 1.0f) progress = 1.0f;
        progress = progress * progress * (3.0f - 2.0f * progress);
        draw_blurred_bg(&lanTxBlurTex, &coverBlurSubtex, progress);
    }
    if (drawDimmer) {
        C2D_DrawRectSolid(0.0f, 0.0f, CFG_DEPTH_BG_DIMMER, 400.0f, 240.0f, C2D_Color32(8, 9, 12, 165));
    }
}

static void draw_cover_slide(bool isNext, float Q_X0, float Q_Y0, float Q_X1, float Q_Y1,
                             float Q_X2, float Q_Y2, float Q_X3, float Q_Y3, float peekFade) {
    float t = coverTransProgress;
    bool isListFly = (coverScrollCount > 0 && coverScrollPos + 1 < coverScrollCount);
    bool fromFlat  = (coverScrollCount > 0 && coverScrollPos > 0);
    float ease = isListFly ? t : smooth_curve(t);

    float inX  = isNext ? CFG_PEEK_BOT_X : CFG_PEEK_TOP_X;
    float inY  = isNext ? CFG_PEEK_BOT_Y : CFG_PEEK_TOP_Y;
    float outX = isNext ? CFG_PEEK_TOP_X : CFG_PEEK_BOT_X;
    float outY = isNext ? CFG_PEEK_TOP_Y : CFG_PEEK_BOT_Y;

    if (peekFade > 0.02f) {
        u32 pCol = C2D_Color32(130, 135, 145, (u32)(CFG_PEEK_COVER_ALPHA * ease * peekFade));
        bool has2 = isNext ? (hasPeekNext2Tex && peekNext2SongIdx == deferredNextCoverIdx)
                           : (hasPeekPrev2Tex && peekPrev2SongIdx == deferredPrevCoverIdx);
        bool has1 = isNext ? (hasCoverNext && deferredNextCoverIdx < 0)
                           : (hasCoverPrev && deferredPrevCoverIdx < 0);
        if (has2) draw_peek_cover(isNext ? &coverPeekNext2Tex : &coverPeekPrev2Tex, &cover64Subtex, inX, inY, CFG_PEEK_COVER_SCALE * ease, CFG_DEPTH_PEEK_COVERS, pCol);
        else if (has1) draw_peek_cover(isNext ? &coverTexNext : &coverTexPrev, &coverSubtex, inX, inY, CFG_PEEK_COVER_SCALE * ease, CFG_DEPTH_PEEK_COVERS, pCol);
    }

    if (hasCoverOld) {
        if (fromFlat) {
            float cy = 116.0f + (outY - 116.0f) * ease;
            draw_peek_cover(&coverTexOld, &coverSubtex, outX, cy, CFG_PEEK_COVER_SCALE, CFG_DEPTH_TRANS_OLD,
                            C2D_Color32(130, 135, 145, (u32)(CFG_PEEK_COVER_ALPHA * peekFade)));
        } else {
            float ox0 = Q_X0 * (1.0f - ease) + (outX - CFG_COVER_HALF_SIZE) * ease;
            float oy0 = Q_Y0 * (1.0f - ease) + (outY - CFG_COVER_HALF_SIZE) * ease;
            float ox1 = Q_X1 * (1.0f - ease) + (outX + CFG_COVER_HALF_SIZE) * ease;
            float oy1 = Q_Y1 * (1.0f - ease) + (outY - CFG_COVER_HALF_SIZE) * ease;
            float ox2 = Q_X2 * (1.0f - ease) + (outX + CFG_COVER_HALF_SIZE) * ease;
            float oy2 = Q_Y2 * (1.0f - ease) + (outY + CFG_COVER_HALF_SIZE) * ease;
            float ox3 = Q_X3 * (1.0f - ease) + (outX - CFG_COVER_HALF_SIZE) * ease;
            float oy3 = Q_Y3 * (1.0f - ease) + (outY + CFG_COVER_HALF_SIZE) * ease;
            draw_quad_cover(&coverTexOld, ox0, oy0, ox1, oy1, ox2, oy2, ox3, oy3,
                            CFG_DEPTH_TRANS_OLD, C2D_Color32(255, 255, 255, (u32)(255.0f * (1.0f - ease * 0.35f))));
        }
    }

    if (hasCoverCurrent) {
        if (isListFly) {
            float cy = inY + (116.0f - inY) * ease;
            draw_peek_cover(&coverTexCurrent, &coverSubtex, inX, cy, CFG_PEEK_COVER_SCALE, CFG_DEPTH_COVER_MAIN,
                            C2D_Color32(130, 135, 145, (u32)(CFG_PEEK_COVER_ALPHA * peekFade)));
        } else {
            float nx0 = (inX - CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_X0 * ease;
            float ny0 = (inY - CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_Y0 * ease;
            float nx1 = (inX + CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_X1 * ease;
            float ny1 = (inY - CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_Y1 * ease;
            float nx2 = (inX + CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_X2 * ease;
            float ny2 = (inY + CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_Y2 * ease;
            float nx3 = (inX - CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_X3 * ease;
            float ny3 = (inY + CFG_COVER_HALF_SIZE) * (1.0f - ease) + Q_Y3 * ease;
            draw_quad_with_shadow(&coverTexCurrent, nx0, ny0, nx1, ny1, nx2, ny2, nx3, ny3, ease);
        }
    }
}

static void reveal_tx_meta_text(const char* src, char* out, size_t outSz, float prog, float minP, float maxP) {
    if (!out || outSz == 0) return;
    out[0] = '\0';
    if (!src || src[0] == '\0') return;
    float span = (maxP > minP) ? (maxP - minP) : 1.0f;
    float t = (prog - minP) / span;
    if (t <= 0.0f) return;
    if (t >= 1.0f) { snprintf(out, outSz, "%s", src); return; }
    int totalCp = 0;
    const unsigned char* p = (const unsigned char*)src;
    while (*p) {
        if ((*p & 0xC0) != 0x80) totalCp++;
        p++;
    }
    int keep = (int)ceilf((float)totalCp * t);
    if (keep <= 0) return;
    if (keep >= totalCp) { snprintf(out, outSz, "%s", src); return; }
    int seen = 0;
    size_t bytes = 0;
    p = (const unsigned char*)src;
    while (*p && bytes + 1 < outSz) {
        if ((*p & 0xC0) != 0x80) {
            if (seen >= keep) break;
            seen++;
        }
        out[bytes++] = (char)(*p++);
    }
    out[bytes] = '\0';
}

void draw_top_screen(void) {
    C2D_TargetClear(topTarget, C2D_Color32(10, 11, 14, 255));
    C2D_SceneBegin(topTarget);

    if (g_lastfm_login_active) {
        draw_current_blurred_bg(false);
        draw_lastfm_login();
        return;
    }

    draw_current_blurred_bg(true);

    float nlEase   = (lanTxShowCover && lanTxActive) ? 0.0f : smooth_curve(noLyricsFocus);
    float lbEase   = smooth_curve(longBreakFocus);
    float idleEase = smooth_curve(idleDimFocus);

    if (idleEase > 0.01f && lbEase < 0.99f) {
        C2D_DrawRectSolid(0.0f, 0.0f, 0.37f, 400.0f, 240.0f, C2D_Color32(0, 0, 0, (u32)(170.0f * idleEase * (1.0f - lbEase))));
    }

    float centerY = 86.0f + sinf(uiElapsedTime * 1.6f) * 3.5f * nlEase;
    float halfSz = 61.0f + (beatPulseVal * 3.0f + fabsf(beatLpBass) * 6.0f) * lbEase;

    bool hasAnyCov = (lanControlRemote && hasLanCoverTex && lanCoverTex.data) || hasCoverCurrent;
    if (lbEase > 0.01f && hasAnyCov) {
        init_fx_textures();
        bool useLanAvg = (lanControlRemote && hasLanCoverTex && lanCoverTex.data);
        uint8_t hr = useLanAvg ? lanCoverAvgR : coverAvgR[slotCurrent];
        uint8_t hg = useLanAvg ? lanCoverAvgG : coverAvgG[slotCurrent];
        uint8_t hb = useLanAvg ? lanCoverAvgB : coverAvgB[slotCurrent];
        uint8_t hmax = hr > hg ? (hr > hb ? hr : hb) : (hg > hb ? hg : hb);
        if (hmax > 0 && hmax < 210) {
            float boost = 210.0f / (float)hmax;
            hr = (uint8_t)fminf((float)hr * boost, 255.0f);
            hg = (uint8_t)fminf((float)hg * boost, 255.0f);
            hb = (uint8_t)fminf((float)hb * boost, 255.0f);
        }
        C2D_Image haloImg = { &haloGlowTex, &haloGlowSubtex };
        C2D_ImageTint haloTint;
        C2D_PlainImageTint(&haloTint, C2D_Color32(hr, hg, hb, (u8)((185.0f + beatPulseVal * 70.0f) * lbEase)), 1.0f);
        float haloSz = halfSz * (3.55f + beatPulseVal * 0.35f) * (0.75f + 0.25f * lbEase);
        C2D_DrawParams hp = { .pos = { 200.0f - haloSz * 0.5f, centerY - haloSz * 0.5f, haloSz, haloSz }, .center = { 0, 0 }, .depth = 0.38f, .angle = 0 };
        C2D_DrawImage(haloImg, &hp, &haloTint);
    }

    const float Q_X0 = CFG_QUAD_X0 * (1.0f - nlEase) + (200.0f - halfSz) * nlEase;
    const float Q_Y0 = CFG_QUAD_Y0 * (1.0f - nlEase) + (centerY - halfSz) * nlEase;
    const float Q_X1 = CFG_QUAD_X1 * (1.0f - nlEase) + (200.0f + halfSz) * nlEase;
    const float Q_Y1 = CFG_QUAD_Y1 * (1.0f - nlEase) + (centerY - halfSz) * nlEase;
    const float Q_X2 = CFG_QUAD_X2 * (1.0f - nlEase) + (200.0f + halfSz) * nlEase;
    const float Q_Y2 = CFG_QUAD_Y2 * (1.0f - nlEase) + (centerY + halfSz) * nlEase;
    const float Q_X3 = CFG_QUAD_X3 * (1.0f - nlEase) + (200.0f - halfSz) * nlEase;
    const float Q_Y3 = CFG_QUAD_Y3 * (1.0f - nlEase) + (centerY + halfSz) * nlEase;
    float peekFade = (1.0f - nlEase) * (1.0f - smooth_curve(repeatFade));

    if (lanTxShowCover && lanTxActive) {
        C3D_Tex* txColorCov = NULL;
        if (!lanTxIsUpload) {
            if (hasLanTxCoverTex && lanTxCoverTex.data) txColorCov = &lanTxCoverTex;
        } else {
            if (hasLanTxCoverTex && lanTxCoverTex.data) txColorCov = &lanTxCoverTex;
            else if (hasCoverCurrent && coverTexCurrent.data) txColorCov = &coverTexCurrent;
            else if (hasLanCoverTex && lanCoverTex.data) txColorCov = &lanCoverTex;
        }
        if (txColorCov != NULL) {
            draw_quad_cover_progress(txColorCov, hasLanTxGrayTex ? &lanTxGrayTex : NULL,
                                     Q_X0, Q_Y0, Q_X1, Q_Y1, Q_X2, Q_Y2, Q_X3, Q_Y3, lanTxProgress);
        }
    } else if (coverTransDir != TRANS_NONE && nlEase > 0.5f) {
        float ease = smooth_curve(coverTransProgress);
        float w = Q_X1 - Q_X0, h = Q_Y3 - Q_Y0;
        if (hasCoverOld) {
            C2D_Image oImg = { &coverTexOld, &coverSubtex };
            C2D_ImageTint oTint;
            C2D_AlphaImageTint(&oTint, 1.0f - ease);
            C2D_DrawParams op = { .pos = { Q_X0, Q_Y0, w, h }, .center = { 0, 0 }, .depth = CFG_DEPTH_TRANS_OLD, .angle = 0 };
            C2D_DrawImage(oImg, &op, &oTint);
        }
        if (hasCoverCurrent) {
            C2D_Image cImg = { &coverTexCurrent, &coverSubtex };
            C2D_ImageTint shTint, cTint;
            C2D_PlainImageTint(&shTint, C2D_Color32(0, 0, 0, CFG_COVER_SHADOW_ALPHA), 1.0f);
            C2D_AlphaImageTint(&cTint, ease);
            C2D_DrawParams sp = { .pos = { Q_X0 + CFG_COVER_SHADOW_OFF_X, Q_Y0 + CFG_COVER_SHADOW_OFF_Y, w, h }, .center = { 0, 0 }, .depth = CFG_DEPTH_COVER_SHADOW, .angle = 0 };
            C2D_DrawParams cp = { .pos = { Q_X0, Q_Y0, w, h }, .center = { 0, 0 }, .depth = CFG_DEPTH_COVER_MAIN, .angle = 0 };
            C2D_DrawImage(cImg, &sp, &shTint);
            C2D_DrawImage(cImg, &cp, &cTint);
        }
    } else if (coverTransDir == TRANS_NEXT || coverTransDir == TRANS_PREV) {
        draw_cover_slide(coverTransDir == TRANS_NEXT, Q_X0, Q_Y0, Q_X1, Q_Y1, Q_X2, Q_Y2, Q_X3, Q_Y3, peekFade);
    } else {
        if (!lanControlRemote && peekFade > 0.02f) {
            u32 pCol = C2D_Color32(130, 135, 145, (u32)(CFG_PEEK_COVER_ALPHA * peekFade));
            if (deferredPrevCoverIdx >= 0 && hasPeekPrev2Tex && peekPrev2SongIdx == deferredPrevCoverIdx) {
                draw_peek_cover(&coverPeekPrev2Tex, &cover64Subtex, CFG_PEEK_TOP_X, CFG_PEEK_TOP_Y, CFG_PEEK_COVER_SCALE, CFG_DEPTH_PEEK_COVERS, pCol);
            } else if (hasCoverPrev) {
                draw_peek_cover(&coverTexPrev, &coverSubtex, CFG_PEEK_TOP_X, CFG_PEEK_TOP_Y, CFG_PEEK_COVER_SCALE, CFG_DEPTH_PEEK_COVERS, pCol);
            }
            if (deferredNextCoverIdx >= 0 && hasPeekNext2Tex && peekNext2SongIdx == deferredNextCoverIdx) {
                draw_peek_cover(&coverPeekNext2Tex, &cover64Subtex, CFG_PEEK_BOT_X, CFG_PEEK_BOT_Y, CFG_PEEK_COVER_SCALE, CFG_DEPTH_PEEK_COVERS, pCol);
            } else if (hasCoverNext) {
                draw_peek_cover(&coverTexNext, &coverSubtex, CFG_PEEK_BOT_X, CFG_PEEK_BOT_Y, CFG_PEEK_COVER_SCALE, CFG_DEPTH_PEEK_COVERS, pCol);
            }
        }

        if (lanControlRemote && hasLanCoverTex && lanCoverTex.data) {
            draw_quad_with_shadow(&lanCoverTex, Q_X0, Q_Y0, Q_X1, Q_Y1, Q_X2, Q_Y2, Q_X3, Q_Y3, 1.0f);
        } else if (hasCoverCurrent) {
            if (nlEase >= 0.999f) {
                C2D_Image cImg = { &coverTexCurrent, &coverSubtex };
                C2D_ImageTint shTint;
                C2D_PlainImageTint(&shTint, C2D_Color32(0, 0, 0, CFG_COVER_SHADOW_ALPHA), 1.0f);
                C2D_DrawParams sp = { .pos = { Q_X0 + CFG_COVER_SHADOW_OFF_X, Q_Y0 + CFG_COVER_SHADOW_OFF_Y, Q_X1 - Q_X0, Q_Y3 - Q_Y0 }, .center = { 0, 0 }, .depth = CFG_DEPTH_COVER_SHADOW, .angle = 0 };
                C2D_DrawParams cp = { .pos = { Q_X0, Q_Y0, Q_X1 - Q_X0, Q_Y3 - Q_Y0 }, .center = { 0, 0 }, .depth = CFG_DEPTH_COVER_MAIN, .angle = 0 };
                C2D_DrawImage(cImg, &sp, &shTint);
                C2D_DrawImage(cImg, &cp, NULL);
            } else {
                draw_quad_with_shadow(&coverTexCurrent, Q_X0, Q_Y0, Q_X1, Q_Y1, Q_X2, Q_Y2, Q_X3, Q_Y3, 1.0f);
            }
        }
    }

    if (lbEase > 0.01f) {
        init_fx_textures();
        float ang = uiElapsedTime * 1.15f;
        float orbitX = 42.0f + 14.0f * lbEase, orbitY = 34.0f + 12.0f * lbEase;
        float r = (56.0f + beatPulseVal * 22.0f + fabsf(beatLpBass) * 14.0f) * lbEase;
        if (r < 2.0f) r = 2.0f;
        update_iris_mask(200.0f + cosf(ang) * orbitX, centerY + sinf(ang) * orbitY,
                         200.0f - cosf(ang) * orbitX, centerY - sinf(ang) * orbitY,
                         r, (uint8_t)(170.0f * fmaxf(idleEase, lbEase)));
        C2D_Image irisImg = { &irisMaskTex, &irisMaskSubtex };
        C2D_DrawParams ip = { .pos = { 0, 0, 400.0f, 240.0f }, .center = { 0, 0 }, .depth = 0.47f, .angle = 0 };
        C2D_DrawImage(irisImg, &ip, NULL);
    }

    // ui stuff
    time_t rawtime;
    time(&rawtime);
    struct tm* ti = localtime(&rawtime);
    char timeStr[32];
    int hour12 = ti->tm_hour % 12;
    if (hour12 == 0) hour12 = 12;
    snprintf(timeStr, sizeof(timeStr), "%d:%02d %s", hour12, ti->tm_min, (ti->tm_hour >= 12) ? "PM" : "AM");
    draw_font(CFG_CLOCK_X, CFG_CLOCK_Y, CFG_CLOCK_SCALE, C2D_Color32(255, 255, 255, 255), timeStr);

    int wifiIcon = isWifiConnected ? pick_10fps(sprites_wifi1_idx, sprites_wifi2_idx) : pick_10fps(sprites_nowifi1_idx, sprites_nowifi2_idx);
    draw_sheet_spr(spriteSheet, wifiIcon, CFG_WIFI_ICON_X, CFG_WIFI_ICON_Y, CFG_WIFI_ICON_SCALE, CFG_WIFI_ICON_SCALE, CFG_DEPTH_TEXTS, NULL);

    int battIcon = (batteryLevel >= 5) ? pick_10fps(sprites_batteryfull1_idx, sprites_batteryfull2_idx)
                 : (batteryLevel == 4) ? pick_10fps(sprites_battery3_1_idx, sprites_battery3_2_idx)
                 : (batteryLevel == 3) ? pick_10fps(sprites_battery2_1_idx, sprites_battery2_2_idx)
                 : pick_10fps(sprites_battery1_1_idx, sprites_battery1_2_idx);
    draw_sheet_spr(spriteSheet, battIcon, CFG_BATTERY_ICON_X, CFG_BATTERY_ICON_Y, CFG_BATTERY_ICON_SCALE, CFG_BATTERY_ICON_SCALE, CFG_DEPTH_TEXTS, NULL);
    if (batteryCharging) {
        draw_sheet_spr(spriteSheet, pick_10fps(sprites_charging1_idx, sprites_charging2_idx),
                       CFG_CHARGING_ICON_X, CFG_CHARGING_ICON_Y, CFG_CHARGING_ICON_SCALE, CFG_CHARGING_ICON_SCALE, CFG_DEPTH_TEXTS, NULL);
    }

    // metadata
    const char* dispTitle  = lanControlRemote ? lanRemoteTitle  : currentTrackTitle;
    const char* dispArtist = lanControlRemote ? lanRemoteArtist : currentTrackArtist;
    const char* dispAlbum  = lanControlRemote ? lanRemoteAlbum  : currentTrackAlbum;
    char txTitleBuf[128], txArtistBuf[128], txAlbumBuf[128];
    if (lanTxShowCover && lanTxActive) {
        float tp = (lanTxProgress < 0.0f) ? 0.0f : ((lanTxProgress > 1.0f) ? 1.0f : lanTxProgress);
        reveal_tx_meta_text(lanTxTitle, txTitleBuf, sizeof(txTitleBuf), tp, 0.0f, 0.65f);
        reveal_tx_meta_text(lanTxArtist, txArtistBuf, sizeof(txArtistBuf), tp, 0.15f, 0.82f);
        reveal_tx_meta_text(lanTxAlbum, txAlbumBuf, sizeof(txAlbumBuf), tp, 0.30f, 1.0f);
        dispTitle = txTitleBuf;
        dispArtist = txArtistBuf;
        dispAlbum = txAlbumBuf;
    }
    float dispTime = lanControlRemote ? lanRemoteTime     : songTime;
    float dispDur  = lanControlRemote ? lanRemoteDuration : songDuration;

    float metaAlpha = smooth_curve((lyricsViewMix < 0.5f) ? (1.0f - lyricsViewMix * 2.0f) : 0.0f);
    float lrcAlpha  = smooth_curve((lyricsViewMix > 0.5f) ? ((lyricsViewMix - 0.5f) * 2.0f) : 0.0f);
    bool hasRenderableLyric = (lrcLineCount > 0 && currentLrcIndex >= 0 && lrcLines[currentLrcIndex].text[0] != '\0');

    if (nlEase > 0.02f) {
        float cLrcA = nlEase * lrcAlpha, cMetaA = nlEase * metaAlpha;
        if (cLrcA > 0.01f && hasRenderableLyric) {
            float scrollPos = (lyricScrollPos >= 0.0f) ? lyricScrollPos : (float)currentLrcIndex;
            float rel = fminf(fmaxf((float)currentLrcIndex - scrollPos, -1.0f), 1.0f);
            if (currentLrcIndex > 0 && rel > 0.04f && lrcLines[currentLrcIndex - 1].text[0] != '\0') {
                draw_lrc_line(200.0f, 168.0f - (1.0f - rel) * 10.0f, 320.0f, 0.50f - (1.0f - rel) * 0.06f,
                              C2D_Color32(255, 255, 255, (u32)(255.0f * rel * cLrcA)), lrcLines[currentLrcIndex - 1].text);
            }
            draw_lrc_line(200.0f, 168.0f + rel * 10.0f, 320.0f, 0.50f - fabsf(rel) * 0.05f + beatPulseVal * 0.015f,
                          C2D_Color32(255, 255, 255, (u32)((1.0f - fabsf(rel) * 0.75f) * 255.0f * cLrcA)), lrcLines[currentLrcIndex].text);
        }
        if (cMetaA > 0.01f) {
            float shownW = fminf(measure_font_w(0.56f, dispTitle), 240.0f);
            float startX = 200.0f - (20.0f + shownW) * 0.5f;
            C2D_ImageTint icTint;
            C2D_AlphaImageTint(&icTint, cMetaA);
            draw_sheet_spr(spriteSheet, pick_10fps(sprites_song1_idx, sprites_song2_idx), startX + 8.0f, 169.0f, 0.65f, 0.65f, 0.70f, &icTint);
            draw_scrolling_text(startX + 20.0f, 158.0f, 240.0f, 0.56f, C2D_Color32(255, 255, 255, (u32)(255.0f * cMetaA)), dispTitle, uiElapsedTime);
        }
    }

    float sideVis = 1.0f - nlEase;
    float sideLrcA = (lanTxShowCover && lanTxActive) ? 0.0f : (sideVis * lrcAlpha);
    float sideMetaA = (lanTxShowCover && lanTxActive) ? 1.0f : (sideVis * metaAlpha);
    if (sideLrcA > 0.02f && hasRenderableLyric) {
        float scrollPos = (lyricScrollPos >= 0.0f) ? lyricScrollPos : (float)currentLrcIndex;
        int i0 = (int)floorf(scrollPos);
        if (i0 < 0) i0 = 0;
        if (i0 >= lrcLineCount) i0 = lrcLineCount - 1;
        float frac = scrollPos - (float)i0;
        if (frac < 0.0f) frac = 0.0f; else if (frac > 1.0f) frac = 1.0f;

        float centerX = CFG_LYRICS_CENTER_X;
        float baseY = 108.0f;
        float maxLrcW = 222.0f;
        float gap = 9.0f;
        int winStart = i0 - 2;
        float scArr[6], hArr[6], yArr[6];
        for (int k = 0; k < 6; k++) {
            int idx = winStart + k;
            float dist = fabsf((float)idx - scrollPos);
            scArr[k] = (dist < 1.0f) ? (0.54f - dist * 0.16f) : 0.38f;
            hArr[k] = (idx >= 0 && idx < lrcLineCount && lrcLines[idx].text[0] != '\0')
                ? how_tall_is_lyric(maxLrcW, scArr[k], lrcLines[idx].text) : 16.0f;
        }
        float step01 = 0.5f * (hArr[2] + hArr[3]) + gap;
        yArr[2] = baseY - frac * step01;
        yArr[3] = yArr[2] + step01;
        yArr[1] = yArr[2] - (0.5f * (hArr[2] + hArr[1]) + gap);
        yArr[0] = yArr[1] - (0.5f * (hArr[1] + hArr[0]) + gap);
        yArr[4] = yArr[3] + (0.5f * (hArr[3] + hArr[4]) + gap);
        yArr[5] = yArr[4] + (0.5f * (hArr[4] + hArr[5]) + gap);

        for (int k = 0; k < 6; k++) {
            int idx = winStart + k;
            if (idx < 0 || idx >= lrcLineCount || lrcLines[idx].text[0] == '\0') continue;
            float rel = (float)idx - scrollPos;
            if (rel <= -1.9f || rel >= 2.0f) continue;
            if (yArr[k] - hArr[k] * 0.5f < 34.0f || yArr[k] + hArr[k] * 0.5f > 186.0f) continue;
            float dist = fabsf(rel);
            float a = ((dist < 1.0f) ? (255.0f - dist * 130.0f) : (125.0f * (1.0f - (dist - 1.0f)))) * sideLrcA;
            if (a >= 10.0f) {
                draw_lrc_line(centerX, yArr[k], maxLrcW, scArr[k], C2D_Color32(255, 255, 255, (u32)a), lrcLines[idx].text);
            }
        }
    }

    if (sideMetaA > 0.01f) {
        C2D_ImageTint metaTint;
        C2D_AlphaImageTint(&metaTint, sideMetaA);
        u32 metaCol = C2D_Color32(255, 255, 255, (u32)(255.0f * sideMetaA));
        draw_sheet_spr(spriteSheet, pick_10fps(sprites_song1_idx, sprites_song2_idx), CFG_META_ICONS_X, CFG_META_ICON_SONG_Y, CFG_META_ICONS_SCALE, CFG_META_ICONS_SCALE, 0.70f, &metaTint);
        draw_scrolling_text(CFG_META_TEXT_X, CFG_META_TITLE_Y, CFG_META_TEXT_WIDTH, CFG_META_TITLE_SCALE, metaCol, dispTitle, uiElapsedTime);
        draw_sheet_spr(spriteSheet, pick_10fps(sprites_artist1_idx, sprites_artist2_idx), CFG_META_ICONS_X, CFG_META_ICON_ARTIST_Y, CFG_META_ICONS_SCALE, CFG_META_ICONS_SCALE, 0.70f, &metaTint);
        draw_scrolling_text(CFG_META_TEXT_X, CFG_META_ARTIST_Y, CFG_META_TEXT_WIDTH, CFG_META_ARTIST_SCALE, metaCol, dispArtist, uiElapsedTime);
        draw_sheet_spr(spriteSheet, pick_10fps(sprites_album1_idx, sprites_album2_idx), CFG_META_ICONS_X, CFG_META_ICON_ALBUM_Y, CFG_META_ICONS_SCALE, CFG_META_ICONS_SCALE, 0.70f, &metaTint);
        draw_scrolling_text(CFG_META_TEXT_X, CFG_META_ALBUM_Y, CFG_META_TEXT_WIDTH, CFG_META_ALBUM_SCALE, metaCol, dispAlbum, uiElapsedTime);
    }

    if (lanControlRemote) {
        char badge[48] = "on remote";
        if (activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
            snprintf(badge, sizeof(badge), "on %.32s", pairedDevices[activeRemoteIdx].name);
        }
        if (uiSheet2) {
            float bx = 6.0f, by = 3.0f, bw = 134.0f, bh = 42.0f;
            C2D_DrawRectSolid(bx + bw * 0.18f, by + bh * 0.22f, 0.848f, bw * 0.77f, bh * 0.56f, C2D_Color32(32, 42, 36, 232));
            draw_ui2_rect(ui2_sprites_device1_idx, ui2_sprites_device2_idx, bx, by, bw, bh, 0.85f, NULL);
            float fSc = 0.50f;
            draw_scrolling_text_z(bx + bw * 0.22f, by + bh * 0.50f - 14.0f * fSc, 0.86f, bw * 0.70f, fSc, C2D_Color32(245, 245, 245, 255), badge, uiElapsedTime);
        } else {
            float bw = fminf(fmaxf(measure_font_w(0.34f, badge) + 12.0f, 52.0f), 116.0f);
            C2D_DrawRectSolid(8.0f, 6.0f, 0.85f, bw, 16.0f, C2D_Color32(42, 18, 36, 200));
            draw_font_z(13.0f, 7.0f, 0.86f, 0.34f, C2D_Color32(245, 245, 245, 255), badge);
        }
    }

    float progress = (dispDur > 0.0f) ? fminf(dispTime / dispDur, 1.0f) : 0.0f;
    int activeCols = (int)(progress * (float)NUM_WAVE_SAMPLES);
    for (int i = 0; i < NUM_WAVE_SAMPLES; i += CFG_WAVE_BAR_STEP) {
        float h = fmaxf(fullSongWaveform[i] * CFG_WAVE_MAX_HEIGHT, 1.5f);
        u32 col = (i <= activeCols) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(110, 115, 130, 140);
        C2D_DrawRectSolid(CFG_WAVE_START_X + (float)i, CFG_WAVE_CENTER_Y - h, CFG_DEPTH_WAVEFORM, CFG_WAVE_BAR_WIDTH, h * 2.0f, col);
    }
    if (activeCols >= 0 && activeCols < NUM_WAVE_SAMPLES) {
        float phH = fullSongWaveform[activeCols] * CFG_WAVE_MAX_HEIGHT + 3.0f;
        if (uiSheet2) {
            draw_ui2_icon_px(ui2_sprites_wavebar1_idx, ui2_sprites_wavebar2_idx,
                             CFG_WAVE_START_X + (float)activeCols + 0.5f, CFG_WAVE_CENTER_Y, phH * 2.0f, CFG_DEPTH_PLAYHEAD, NULL);
        } else {
            C2D_DrawRectSolid(CFG_WAVE_START_X + (float)activeCols - 0.5f, CFG_WAVE_CENTER_Y - phH, CFG_DEPTH_PLAYHEAD, CFG_PLAYHEAD_WIDTH, phH * 2.0f, C2D_Color32(255, 255, 255, 255));
        }
    }

    char timeStrFull[32];
    snprintf(timeStrFull, sizeof(timeStrFull), "%d:%02d/%d:%02d",
             (int)dispTime / 60, (int)dispTime % 60, (int)dispDur / 60, (int)dispDur % 60);
    draw_font(CFG_TIME_COUNTER_X, CFG_TIME_COUNTER_Y, CFG_TIME_COUNTER_SCALE, C2D_Color32(255, 255, 255, 255), timeStrFull);
}

static int dev_type_icon_idx(FrDeviceType t) {
    if (t == DEV_TYPE_3DS) return pick_10fps(ui_sprites_3ds1_idx, ui_sprites_3ds2_idx);
    if (t == DEV_TYPE_WII) return pick_10fps(ui_sprites_wii1_idx, ui_sprites_wii2_idx);
    if (t == DEV_TYPE_PHONE) return pick_10fps(ui_sprites_phone1_idx, ui_sprites_phone2_idx);
    return pick_10fps(ui_sprites_pc1_idx, ui_sprites_pc2_idx);
}

static const char* dev_type_short_label(FrDeviceType t) {
    if (t == DEV_TYPE_3DS) return "3DS";
    if (t == DEV_TYPE_WII) return "WII";
    if (t == DEV_TYPE_PHONE) return "PHN";
    return "PC";
}

static void draw_notice_toast(float y, float scale, float minW, float maxW, bool rightAlign) {
    (void)minW; (void)maxW;
    if (pairNoticeTimer <= 0.0f) return;
    float a = (pairNoticeTimer < 0.35f) ? (pairNoticeTimer / 0.35f) : 1.0f;
    C2D_ImageTint aTint;
    C2D_AlphaImageTint(&aTint, a);
    if (pairNoticeIsFav && uiSheet2) {
        float nw = 164.0f, nh = 51.0f;
        float nx = rightAlign ? (314.0f - nw) : (160.0f - nw * 0.5f);
        C2D_DrawRectSolid(nx + nw * 0.21f, y + nh * 0.18f, 0.893f, nw * 0.72f, nh * 0.62f, C2D_Color32(24, 14, 24, (u8)(235.0f * a)));
        draw_ui2_rect(ui2_sprites_favNotif1_idx, ui2_sprites_favNotif2_idx, nx, y, nw, nh, 0.895f, &aTint);
        return;
    }
    if (uiSheet2) {
        float nw = 176.0f, nh = 68.0f;
        float nx = rightAlign ? (314.0f - nw) : (160.0f - nw * 0.5f);
        C2D_DrawRectSolid(nx + nw * 0.26f, y + nh * 0.36f, 0.893f, nw * 0.67f, nh * 0.36f, C2D_Color32(24, 16, 28, (u8)(235.0f * a)));
        draw_ui2_rect(ui2_sprites_notif1_idx, ui2_sprites_notif2_idx, nx, y, nw, nh, 0.895f, &aTint);
        float fSc = 0.48f;
        draw_scrolling_text_z(nx + nw * 0.305f, y + nh * 0.54f - 28.0f * fSc, 0.905f, nw * 0.605f, fSc,
                              C2D_Color32(255, 255, 255, (u8)(255.0f * a)), pairNoticeText, pairNoticeElapsed + 0.85f);
        return;
    }
    float pad = rightAlign ? 16.0f : 18.0f;
    float tw = measure_font_w(scale, pairNoticeText) + pad;
    float tx = rightAlign ? (314.0f - tw) : (160.0f - tw * 0.5f);
    C2D_DrawRectSolid(tx, y, 0.895f, tw, 22.0f, C2D_Color32(28, 10, 22, (u8)(238.0f * a)));
    draw_font_z(tx + pad * 0.5f, y + 4.0f, 0.905f, scale, C2D_Color32(255, 255, 255, (u8)(255.0f * a)), pairNoticeText);
}

static void draw_scrollbar(float x, float top, float barH, float w, float minThumbH, int visCount, int totalCount, int scrollOff, float zTrack, float zThumb) {
    if (totalCount <= visCount) return;
    C2D_DrawRectSolid(x, top, zTrack, w, barH, C2D_Color32(255, 255, 255, 55));
    float thumbH = fmaxf(barH * ((float)visCount / (float)totalCount), minThumbH);
    int maxScroll = totalCount - visCount;
    float ratio = (maxScroll > 0) ? ((float)scrollOff / (float)maxScroll) : 0.0f;
    C2D_DrawRectSolid(x, top + ratio * (barH - thumbH), zThumb, w, thumbH, C2D_Color32(255, 255, 255, 235));
}

static void draw_agustina(void) {
    static const int agustinaSprites[10] = {
        ui_sprites_gustinaNothing1_idx, ui_sprites_gustinaNothing2_idx,
        ui_sprites_gustinaIdle1_idx,    ui_sprites_gustinaIdle2_idx,
        ui_sprites_gustinaBopLeft1_idx, ui_sprites_gustinaBopLeft2_idx, ui_sprites_gustinaBopLeft3_idx,
        ui_sprites_gustinaBopRight1_idx, ui_sprites_gustinaBopRight2_idx, ui_sprites_gustinaBopRight3_idx
    };

    bool isPcMode = (lanControlRemote && lanActiveRemoteType == DEV_TYPE_PC);
    int customIdx = -1;
    int sprIdx;

    if (isPcMode) {
        sprIdx = pick_10fps(ui_sprites_agustinaPC1_idx, ui_sprites_agustinaPC2_idx);
    } else if (!isPlaying || isPaused) {
        customIdx = (global10FpsFrame == 0) ? 0 : 1;
        sprIdx = agustinaSprites[customIdx];
    } else if (agustinaState == AGUSTINA_BOP_LEFT) {
        customIdx = 4 + ((agustinaFrame < 2) ? agustinaFrame : 2);
        sprIdx = agustinaSprites[customIdx];
    } else if (agustinaState == AGUSTINA_BOP_RIGHT) {
        customIdx = 7 + ((agustinaFrame < 2) ? agustinaFrame : 2);
        sprIdx = agustinaSprites[customIdx];
    } else {
        customIdx = (global10FpsFrame == 0) ? 2 : 3;
        sprIdx = agustinaSprites[customIdx];
    }

    float sqX = 1.0f, sqY = 1.0f;
    if (agustinaSquashTime > 0.0f) {
        float t = agustinaSquashTime;
        if (t < 0.055f) {
            sqX = 1.15f; sqY = 0.86f;
        } else if (t < 0.135f) {
            float u = (t - 0.055f) / 0.080f;
            sqX = 1.15f - 0.18f * u; sqY = 0.86f + 0.17f * u;
        } else if (t < 0.20f) {
            float u = (t - 0.135f) / 0.065f;
            sqX = 0.97f + 0.03f * u; sqY = 1.03f - 0.03f * u;
        }
    }

    float ax = isPcMode ? (CFG_AGUSTINA_X - 10.0f) : CFG_AGUSTINA_X;
    float pivotY = CFG_AGUSTINA_Y + (198.0f * CFG_AGUSTINA_SCALE_Y * 0.5f);

    if (customIdx >= 0 && hasCustomAgustina[customIdx]) {
        C2D_Image customImg = { &customAgustinaTex[customIdx], &customAgustinaSubtex[customIdx] };
        float sh = (customAgustinaSubtex[customIdx].height > 0) ? (float)customAgustinaSubtex[customIdx].height : 198.0f;
        float sw = (customAgustinaSubtex[customIdx].width  > 0) ? (float)customAgustinaSubtex[customIdx].width  : 160.0f;
        float baseScale = (198.0f * CFG_AGUSTINA_SCALE_Y) / sh;
        float dsX = baseScale * sqX, dsY = baseScale * sqY;
        C2D_DrawImageAt(customImg, ax - (sw * dsX * 0.5f), pivotY - (sh * dsY), 0.70f, NULL, dsX, dsY);
    } else if (uiSheet) {
        C2D_Image gImg = C2D_SpriteSheetGetImage(uiSheet, sprIdx);
        float dsX = CFG_AGUSTINA_SCALE_X * sqX, dsY = CFG_AGUSTINA_SCALE_Y * sqY;
        C2D_DrawImageAt(gImg, ax - ((float)gImg.subtex->width * dsX * 0.5f), pivotY - ((float)gImg.subtex->height * dsY), 0.70f, NULL, dsX, dsY);
    }
}

static void draw_player_thingy(void) {
    draw_agustina();

    if (volMenuOpen) C2D_DrawRectSolid(4.0f, 3.0f, 0.62f, 74.0f, 20.0f, C2D_Color32(95, 42, 76, 175));
    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_volume1_idx, ui_sprites_volume2_idx),
                   CFG_VOL_ICON_X, CFG_VOL_ICON_Y, CFG_VOL_ICON_SCALE, CFG_VOL_ICON_SCALE, 0.75f, NULL);

    bool effRep  = lanControlRemote ? lanRemoteRepeat  : repeatEnabled;
    bool effShuf = lanControlRemote ? lanRemoteShuffle : shuffleEnabled;
    float effVol = lanControlRemote ? lanRemoteVolume  : volumeGain;

    C2D_ImageTint repTint, shufTint;
    if (effRep) C2D_PlainImageTint(&repTint, C2D_Color32(120, 255, 170, 255), 0.35f);
    else C2D_AlphaImageTint(&repTint, 0.58f);
    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_repeat1_idx, ui_sprites_repeat2_idx),
                   CFG_REPEAT_ICON_X, CFG_REPEAT_ICON_Y, CFG_REPEAT_ICON_SCALE, CFG_REPEAT_ICON_SCALE, 0.75f, &repTint);

    if (effShuf) C2D_PlainImageTint(&shufTint, C2D_Color32(120, 255, 170, 255), 0.35f);
    else C2D_AlphaImageTint(&shufTint, 0.58f);
    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_suffle1_idx, ui_sprites_suffle2_idx),
                   CFG_SHUFFLE_ICON_X, CFG_SHUFFLE_ICON_Y, CFG_SHUFFLE_ICON_SCALE, CFG_SHUFFLE_ICON_SCALE, 0.75f, &shufTint);

    float wheelVis = 1.0f - volMenuAnim;
    if (wheelVis > 0.02f) {
        C2D_ImageTint wTint;
        C2D_AlphaImageTint(&wTint, wheelVis);
        draw_sheet_spr(uiSheet, wheelTouchSprite, CFG_WHEEL_CENTER_X, CFG_WHEEL_CENTER_Y, CFG_WHEEL_SCALE, CFG_WHEEL_SCALE, 0.71f, (wheelVis < 0.99f) ? &wTint : NULL);
    }

    if (lrControlsLocked && volMenuAnim < 0.25f) {
        draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_lock1_idx, ui_sprites_lock2_idx), 16.0f, 186.0f, 0.36f, 0.36f, 0.74f, NULL);
    }

    if (volMenuAnim > 0.01f && uiSheet) {
        float m = smooth_curve(volMenuAnim);
        C2D_Image lmImg = C2D_SpriteSheetGetImage(uiSheet, pick_10fps(ui_sprites_lilmenu1_idx, ui_sprites_lilmenu2_idx));
        C2D_ImageTint lmTint;
        C2D_AlphaImageTint(&lmTint, m);
        C2D_DrawImageAt(lmImg, 10.0f, 19.0f, 0.76f, &lmTint, 0.96f * (0.90f + 0.10f * m), 0.94f * (0.86f + 0.14f * m));

        if (m > 0.35f) {
            float effA = ((m - 0.35f) / 0.65f) * ((volSubAnim < 0.5f) ? (1.0f - volSubAnim * 2.0f) : ((volSubAnim - 0.5f) * 2.0f));
            u8 ca = (u8)(255.0f * effA);
            C2D_ImageTint icTint;
            C2D_AlphaImageTint(&icTint, effA);

            if (volSubAnim < 0.5f) {
                const char* selfIpTxt = lanLocalIp[0] ? lanLocalIp : (isWifiConnected ? "wifi..." : "rip wifi");
                u32 selfSubCol = !lanControlRemote ? C2D_Color32(255, 255, 255, ca) : C2D_Color32(200, 200, 200, (u8)(215.0f * effA));
                int ico3ds = pick_10fps(ui_sprites_3ds1_idx, ui_sprites_3ds2_idx);
                int icoPair = pick_10fps(ui_sprites_pair1_idx, ui_sprites_pair2_idx);
                u32 addCol = (nearbyDeviceCount > 0) ? C2D_Color32(255, 255, 255, ca) : C2D_Color32(225, 225, 225, ca);

                if (pairedDeviceCount == 0) {
                    if (!lanControlRemote) C2D_DrawRectSolid(17.0f, 66.0f, 0.77f, 124.0f, 65.0f, C2D_Color32(130, 255, 185, (u8)(38.0f * effA)));
                    draw_sheet_spr(uiSheet, ico3ds, 36.0f, 98.0f, 0.50f, 0.50f, 0.79f, &icTint);
                    draw_scrolling_text(57.0f, 73.0f, 58.0f, 0.46f, C2D_Color32(255, 255, 255, ca), myDeviceName, uiElapsedTime);
                    char ipShort[24];
                    fit_text_w(selfIpTxt, ipShort, sizeof(ipShort), 0.37f, 80.0f);
                    draw_font_z(57.0f, 98.0f, 0.80f, 0.37f, selfSubCol, ipShort);
                    draw_ui_icon_px(ui_sprites_rename1_idx, ui_sprites_rename2_idx, 126.0f, 79.0f, 15.0f, 0.80f, &icTint);
                    C2D_DrawRectSolid(18.0f, 132.0f, 0.78f, 122.0f, 1.8f, C2D_Color32(255, 255, 255, (u8)(220.0f * effA)));
                    draw_sheet_spr(uiSheet, icoPair, 79.0f, 154.0f, 0.52f, 0.52f, 0.79f, &icTint);
                    draw_font_z(79.0f - measure_font_w(0.46f, "add") * 0.5f, 172.0f, 0.80f, 0.46f, addCol, "add");
                } else {
                    if (!lanControlRemote) C2D_DrawRectSolid(17.0f, 66.0f, 0.77f, 124.0f, 35.0f, C2D_Color32(130, 255, 185, (u8)(38.0f * effA)));
                    draw_sheet_spr(uiSheet, ico3ds, 30.0f, 83.0f, 0.40f, 0.40f, 0.79f, &icTint);
                    draw_scrolling_text(45.0f, 66.0f, 70.0f, 0.43f, C2D_Color32(255, 255, 255, ca), myDeviceName, uiElapsedTime);
                    char ipShort[24];
                    fit_text_w(selfIpTxt, ipShort, sizeof(ipShort), 0.35f, 74.0f);
                    draw_font_z(45.0f, 83.0f, 0.80f, 0.35f, selfSubCol, ipShort);
                    draw_ui_icon_px(ui_sprites_rename1_idx, ui_sprites_rename2_idx, 126.0f, 78.0f, 14.0f, 0.80f, &icTint);
                    C2D_DrawRectSolid(18.0f, 102.0f, 0.78f, 122.0f, 1.5f, C2D_Color32(255, 255, 255, (u8)(205.0f * effA)));

                    int maxSc = (pairedDeviceCount > 2) ? (pairedDeviceCount - 2) : 0;
                    if (volDeviceScroll > maxSc) volDeviceScroll = maxSc;
                    if (volDeviceScroll < 0) volDeviceScroll = 0;

                    if (pairedDeviceCount == 1) {
                        bool isAct = (lanControlRemote && activeRemoteIdx == 0);
                        if (isAct) C2D_DrawRectSolid(17.0f, 104.0f, 0.77f, 124.0f, 59.0f, C2D_Color32(130, 255, 185, (u8)(42.0f * effA)));
                        draw_sheet_spr(uiSheet, dev_type_icon_idx(pairedDevices[0].type), 32.0f, 133.0f, 0.44f, 0.44f, 0.79f, &icTint);
                        draw_scrolling_text(50.0f, 111.0f, 50.0f, 0.44f, C2D_Color32(255, 255, 255, ca), pairedDevices[0].name, uiElapsedTime);
                        u32 stCol = isAct ? C2D_Color32(255, 255, 255, ca) : (pairedDevices[0].online ? C2D_Color32(225, 225, 225, ca) : C2D_Color32(175, 175, 175, (u8)(195.0f * effA)));
                        draw_font_z(50.0f, 134.0f, 0.80f, 0.38f, stCol, isAct ? "activv!" : (pairedDevices[0].online ? "online" : "sleepin"));
                        draw_ui_icon_px(ui_sprites_rename1_idx, ui_sprites_rename2_idx, 109.0f, 133.0f, 14.0f, 0.80f, &icTint);
                        draw_ui_icon_px(ui_sprites_delete1_idx, ui_sprites_delete2_idx, 130.0f, 133.0f, 15.0f, 0.80f, &icTint);
                    } else {
                        for (int slot = 0; slot < 2 && volDeviceScroll + slot < pairedDeviceCount; slot++) {
                            int idx = volDeviceScroll + slot;
                            float rowY = 104.0f + (float)slot * 30.0f;
                            bool isAct = (lanControlRemote && activeRemoteIdx == idx);
                            if (isAct) C2D_DrawRectSolid(17.0f, rowY, 0.77f, 124.0f, 29.0f, C2D_Color32(130, 255, 185, (u8)(42.0f * effA)));
                            if (slot == 1) C2D_DrawRectSolid(18.0f, rowY - 1.0f, 0.78f, 122.0f, 1.0f, C2D_Color32(255, 255, 255, (u8)(95.0f * effA)));
                            draw_sheet_spr(uiSheet, dev_type_icon_idx(pairedDevices[idx].type), 29.0f, rowY + 14.0f, 0.34f, 0.34f, 0.79f, &icTint);
                            draw_scrolling_text(43.0f, rowY + 0.5f, 57.0f, 0.40f, C2D_Color32(255, 255, 255, ca), pairedDevices[idx].name, uiElapsedTime);
                            u32 stCol = isAct ? C2D_Color32(255, 255, 255, ca) : (pairedDevices[idx].online ? C2D_Color32(225, 225, 225, ca) : C2D_Color32(175, 175, 175, (u8)(195.0f * effA)));
                            draw_font_z(43.0f, rowY + 15.0f, 0.80f, 0.33f, stCol, isAct ? "Active" : (pairedDevices[idx].online ? "Online" : "Offline"));
                            draw_ui_icon_px(ui_sprites_rename1_idx, ui_sprites_rename2_idx, 110.0f, rowY + 14.0f, 13.0f, 0.80f, &icTint);
                            draw_ui_icon_px(ui_sprites_delete1_idx, ui_sprites_delete2_idx, 130.0f, rowY + 14.0f, 14.0f, 0.80f, &icTint);
                        }
                    }

                    C2D_ImageTint whiteTint;
                    C2D_PlainImageTint(&whiteTint, C2D_Color32(245, 245, 245, ca), 1.0f);
                    C2D_DrawRectSolid(18.0f, 165.0f, 0.78f, 122.0f, 1.5f, C2D_Color32(255, 255, 255, (u8)(205.0f * effA)));
                    if (pairedDeviceCount > 2) {
                        draw_ui2_icon_px(ui2_sprites_left1_idx, ui2_sprites_left2_idx, 26.0f, 181.0f, 14.0f, 0.80f, &whiteTint);
                        draw_ui2_icon_px(ui2_sprites_right1_idx, ui2_sprites_right2_idx, 131.0f, 181.0f, 14.0f, 0.80f, &whiteTint);
                        draw_sheet_spr(uiSheet, icoPair, 55.0f, 181.0f, 0.38f, 0.38f, 0.79f, &icTint);
                        draw_font_z(72.0f, 172.0f, 0.80f, 0.38f, addCol, "add");
                    } else {
                        draw_sheet_spr(uiSheet, icoPair, 46.0f, 181.0f, 0.42f, 0.42f, 0.79f, &icTint);
                        draw_font_z(66.0f, 171.0f, 0.80f, 0.42f, addCol, "add");
                    }
                }
            } else {
                C2D_ImageTint whiteTint;
                C2D_PlainImageTint(&whiteTint, C2D_Color32(245, 245, 245, ca), 1.0f);
                draw_ui2_icon_px(ui2_sprites_back1_idx, ui2_sprites_back2_idx, 48.0f, 77.0f, 52.0f, 0.80f, &whiteTint);
                if (nearbyDeviceCount > 3) {
                    draw_ui2_icon_px(ui2_sprites_left1_idx, ui2_sprites_left2_idx, 113.0f, 77.0f, 13.0f, 0.80f, &whiteTint);
                    draw_ui2_icon_px(ui2_sprites_right1_idx, ui2_sprites_right2_idx, 131.0f, 77.0f, 13.0f, 0.80f, &whiteTint);
                }
                C2D_DrawRectSolid(18.0f, 89.0f, 0.78f, 122.0f, 1.5f, C2D_Color32(255, 255, 255, (u8)(210.0f * effA)));

                if (nearbyDeviceCount == 0) {
                    draw_font_z(79.0f - measure_font_w(0.40f, "searching,,,") * 0.5f, 97.0f, 0.80f, 0.40f, C2D_Color32(245, 245, 245, ca), "searching,,,");
                    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_3ds1_idx, ui_sprites_3ds2_idx), 48.0f, 136.0f, 0.50f, 0.50f, 0.79f, &icTint);
                    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_pc1_idx, ui_sprites_pc2_idx), 110.0f, 136.0f, 0.48f, 0.48f, 0.79f, &icTint);
                    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_wii1_idx, ui_sprites_wii2_idx), 48.0f, 175.0f, 0.52f, 0.52f, 0.79f, &icTint);
                    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_phone1_idx, ui_sprites_phone2_idx), 110.0f, 175.0f, 0.52f, 0.52f, 0.79f, &icTint);
                } else {
                    int maxSc = (nearbyDeviceCount > 3) ? (nearbyDeviceCount - 3) : 0;
                    if (volNearbyScroll > maxSc) volNearbyScroll = maxSc;
                    if (volNearbyScroll < 0) volNearbyScroll = 0;
                    for (int slot = 0; slot < 3 && volNearbyScroll + slot < nearbyDeviceCount; slot++) {
                        int idx = volNearbyScroll + slot;
                        float rowY = 92.0f + (float)slot * 34.0f;
                        if (slot > 0) C2D_DrawRectSolid(18.0f, rowY - 1.0f, 0.78f, 122.0f, 1.0f, C2D_Color32(255, 255, 255, (u8)(105.0f * effA)));
                        draw_sheet_spr(uiSheet, dev_type_icon_idx(nearbyDevices[idx].type), 30.0f, rowY + 16.0f, 0.38f, 0.38f, 0.79f, &icTint);
                        draw_scrolling_text(46.0f, rowY + 2.0f, 58.0f, 0.33f, C2D_Color32(255, 255, 255, ca), nearbyDevices[idx].name, uiElapsedTime);
                        draw_font_z(46.0f, rowY + 17.0f, 0.80f, 0.25f, C2D_Color32(215, 215, 215, (u8)(235.0f * effA)), dev_type_short_label(nearbyDevices[idx].type));
                        draw_ui_icon_px(ui_sprites_create1_idx, ui_sprites_create2_idx, 125.0f, rowY + 17.0f, 17.0f, 0.80f, &icTint);
                    }
                }
            }
        }
    }

    char volTxt[24];
    int pct = (int)(effVol * 100.0f + 0.5f);
    snprintf(volTxt, sizeof(volTxt), "%d%%", pct);
    draw_font(CFG_VOL_TEXT_X, CFG_VOL_TEXT_Y, CFG_VOL_TEXT_SCALE,
              (pct > 100) ? C2D_Color32(255, 90, 90, 255) : C2D_Color32(255, 255, 255, 255), volTxt);

    if (uiSheet2) {
        if (bottomWaveThingyMode) {
            draw_ui2_icon_px(ui2_sprites_selectMenu1_idx, ui2_sprites_selectMenu2_idx, 282.0f, 186.0f, 62.0f, 0.84f, NULL);
        } else {
            draw_ui2_icon_px(ui2_sprites_selectWave1_idx, ui2_sprites_selectWave2_idx, 282.0f, 186.0f, 62.0f, 0.84f, NULL);
        }
    } else {
        const char* selHint = bottomWaveThingyMode ? "menu: SEL" : "bar: SEL";
        draw_font(314.0f - measure_font_w(0.36f, selHint), 182.0f, 0.36f, C2D_Color32(255, 255, 255, 235), selHint);
    }
    draw_notice_toast(132.0f, 0.34f, 120.0f, 160.0f, true);
}

static void draw_files_menu(void) {
    // i hate when the font thing kills backgroundd
    C2D_DrawRectSolid(0.0f, 32.0f, 0.25f, 320.0f, 208.0f, C2D_Color32(10, 6, 14, 125));
    float sx = filesTabSlideX;
    C2D_DrawRectSolid(162.0f + sx, 39.0f, 0.65f, 2.0f, 194.0f, C2D_Color32(255, 255, 255, 235));

    int folderIcon = pick_10fps(ui_sprites_folder1_idx, ui_sprites_folder2_idx);
    int cursorIcon = pick_10fps(ui_sprites_cursor1_idx, ui_sprites_cursor2_idx);
    int favIcon    = pick_10fps(ui_sprites_fav1_idx, ui_sprites_fav2_idx);
    int notFavIcon = pick_10fps(ui_sprites_notFav1_idx, ui_sprites_notFav2_idx);
    int songIcon   = pick_10fps(sprites_song1_idx, sprites_song2_idx);
    int artistIcon = pick_10fps(sprites_artist1_idx, sprites_artist2_idx);
    int albumIcon  = pick_10fps(sprites_album1_idx, sprites_album2_idx);

    for (int i = 0; i < CFG_LIST_VISIBLE_ROWS && scrollOffset + i < fileCount; i++) {
        int idx = scrollOffset + i;
        float barY = CFG_LIST_ROW_START_Y + (float)i * CFG_LIST_ROW_HEIGHT - 4.0f;
        if (idx == selectedFile) {
            C2D_DrawRectSolid(CFG_LIST_BOX_X + sx, barY, CFG_LIST_BAR_DEPTH, CFG_LIST_BOX_WIDTH, CFG_LIST_BOX_HEIGHT, C2D_Color32(75, 28, 56, 185));
            C2D_DrawRectSolid(CFG_LIST_BOX_X + sx, barY, CFG_LIST_BAR_DEPTH + 0.01f, 2.5f, CFG_LIST_BOX_HEIGHT, C2D_Color32(255, 255, 255, 240));
        } else if (row_is_playing_track(idx)) {
            C2D_DrawRectSolid(CFG_LIST_BOX_X + sx, barY, CFG_LIST_BAR_DEPTH - 0.01f, CFG_LIST_BOX_WIDTH, CFG_LIST_BOX_HEIGHT, C2D_Color32(55, 165, 130, 115));
        }
    }

    draw_scrollbar(CFG_LIST_SCROLL_X + sx, CFG_LIST_ROW_START_Y - 4.0f,
                   (float)CFG_LIST_VISIBLE_ROWS * CFG_LIST_ROW_HEIGHT - 4.0f, 3.5f, 16.0f,
                   CFG_LIST_VISIBLE_ROWS, fileCount, scrollOffset, 0.60f, 0.66f);

    float boxX = 174.0f + sx;
    float boxY = plAddSongMode ? 74.0f : 62.0f;
    float boxS = plAddSongMode ? 92.0f : 104.0f;
    C2D_DrawRectSolid(boxX, boxY, 0.70f, boxS, boxS, C2D_Color32(45, 20, 38, 215));

    bool selIsPlRow = (fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount && fileList[selectedFile].is_playlist);
    if ((!filesPreviewIsDir || (selIsPlRow && filesPreviewHasPlCover)) && hasFilesPreviewTex && filesPreviewTex.data) {
        C2D_Image covImg = { &filesPreviewTex, &coverSubtex };
        float covSc = boxS / 128.0f;
        C2D_DrawImageAt(covImg, boxX, boxY, 0.73f, NULL, covSc, covSc);
    } else if (selIsPlRow || (filesTab == 1 && !inPlaylistView)) {
        draw_ui_icon_px(ui_sprites_playlist1_idx, ui_sprites_playlist2_idx, boxX + boxS * 0.5f, boxY + boxS * 0.5f, selIsPlRow ? 48.0f : 44.0f, 0.74f, NULL);
    } else {
        draw_sheet_spr(uiSheet, folderIcon, boxX + boxS * 0.5f, boxY + boxS * 0.5f, 1.05f, 1.05f, 0.74f, NULL);
    }
    if (uiSheet2) {
        draw_ui2_icon_px(ui2_sprites_coverFrame1_idx, ui2_sprites_coverFrame2_idx, boxX + boxS * 0.5f, boxY + boxS * 0.5f, boxS / 0.90f, 0.75f, NULL);
    } else {
        C2D_DrawRectSolid(boxX - 2.0f, boxY - 2.0f, 0.68f, boxS + 4.0f, boxS + 4.0f, C2D_Color32(255, 255, 255, 240));
    }

    if (plAddSongMode) {
        if (uiSheet2) {
            float ax = 168.0f + sx, ay = 34.0f, aw = 68.0f, ah = 37.0f;
            float cx0 = ax + aw * 0.545f, cy0 = ay + ah * 0.165f;
            float cw = aw * 0.370f, ch = ah * 0.697f;
            C2D_DrawRectSolid(cx0, cy0, 0.77f, cw, ch, C2D_Color32(45, 20, 38, 220));
            if (hasPlAddCoverTex && plAddCoverTex.data) {
                C2D_Image pcImg = { &plAddCoverTex, &coverSubtex };
                C2D_DrawImageAt(pcImg, cx0, cy0, 0.78f, NULL, cw / 128.0f, ch / 128.0f);
            } else {
                draw_ui_icon_px(ui_sprites_playlist1_idx, ui_sprites_playlist2_idx, cx0 + cw * 0.5f, cy0 + ch * 0.5f, cw * 0.72f, 0.78f, NULL);
            }
            draw_ui2_rect(ui2_sprites_playlistAdding1_idx, ui2_sprites_playlistAdding2_idx, ax, ay, aw, ah, 0.79f, NULL);
            draw_ui2_rect(ui2_sprites_done1_idx, ui2_sprites_done2_idx, 242.0f + sx, 37.0f, 54.0f, 32.0f, 0.79f, NULL);
        } else {
            draw_font_z(279.0f + sx, 40.0f, 0.80f, 0.30f, C2D_Color32(255, 255, 255, 255), "udindin done");
        }
    } else if (filesTab == 1 && !inPlaylistView) {
        draw_ui_icon_px(ui_sprites_create1_idx, ui_sprites_create2_idx, CFG_LIST_FOLDER_ICON_X + sx, CFG_LIST_FOLDER_ICON_Y, 19.0f, 0.79f, NULL);
    } else if (inPlaylistView) {
        draw_ui_icon_px(ui_sprites_addSong1_idx, ui_sprites_addSong2_idx, CFG_LIST_FOLDER_ICON_X + sx, CFG_LIST_FOLDER_ICON_Y, 21.0f, 0.79f, NULL);
    } else if (filesTab == 2) {
        draw_sheet_spr(uiSheet, favIcon, CFG_LIST_FOLDER_ICON_X + sx, CFG_LIST_FOLDER_ICON_Y, 0.52f, 0.52f, 0.78f, NULL);
    } else {
        draw_sheet_spr(uiSheet, folderIcon, CFG_LIST_FOLDER_ICON_X + sx, CFG_LIST_FOLDER_ICON_Y, 0.42f, 0.42f, 0.78f, NULL);
    }

    if (!filesPreviewIsDir && fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount &&
        !fileList[selectedFile].is_dir && !fileList[selectedFile].is_playlist) {
        draw_sheet_spr(uiSheet, filesPreviewIsFav ? favIcon : notFavIcon, 299.0f + sx, 152.0f, 0.62f, 0.62f, 0.79f, NULL);
        draw_ui_icon_px(ui_sprites_playlist1_idx, ui_sprites_playlist2_idx, 299.0f + sx, 118.0f, 22.0f, 0.79f, NULL);
        if (inPlaylistView) {
            draw_ui_icon_px(ui_sprites_delete1_idx, ui_sprites_delete2_idx, 299.0f + sx, 85.0f, 20.0f, 0.79f, NULL);
        }
    }

    if (!selIsPlRow || inPlaylistView) {
        draw_sheet_spr(spriteSheet, songIcon,   177.0f + sx, 183.0f, 0.40f, 0.40f, 0.78f, NULL);
        draw_sheet_spr(spriteSheet, artistIcon, 177.0f + sx, 203.0f, 0.40f, 0.40f, 0.78f, NULL);
        draw_sheet_spr(spriteSheet, albumIcon,  177.0f + sx, 223.0f, 0.32f, 0.32f, 0.78f, NULL);
    }

    float dirIconW = 14.0f;
    if (uiSheet) {
        C2D_Image fImg = C2D_SpriteSheetGetImage(uiSheet, folderIcon);
        float fScale = CFG_LIST_ROW_ICON_H / (float)fImg.subtex->height;
        dirIconW = (float)fImg.subtex->width * fScale;
        C2D_ImageTint plTint;
        C2D_PlainImageTint(&plTint, C2D_Color32(255, 195, 235, 255), 0.45f);
        for (int i = 0; i < CFG_LIST_VISIBLE_ROWS && scrollOffset + i < fileCount; i++) {
            int idx = scrollOffset + i;
            float rowY = CFG_LIST_ROW_START_Y + (float)i * CFG_LIST_ROW_HEIGHT;
            if (idx == selectedFile) {
                draw_sheet_spr(uiSheet, cursorIcon, CFG_LIST_CURSOR_X + sx, rowY + 7.0f, CFG_LIST_CURSOR_SCALE, CFG_LIST_CURSOR_SCALE, CFG_LIST_ICON_DEPTH, NULL);
            }
            if (fileList[idx].is_dir) {
                draw_sheet_spr(uiSheet, folderIcon, CFG_LIST_TEXT_X + sx + dirIconW * 0.5f, rowY + CFG_LIST_ICON_Y_OFFSET + 2.0f, fScale, fScale, CFG_LIST_ICON_DEPTH, NULL);
            } else if (fileList[idx].is_playlist) {
                draw_sheet_spr(spriteSheet, songIcon, CFG_LIST_TEXT_X + sx + 6.0f, rowY + CFG_LIST_ICON_Y_OFFSET + 2.0f, 0.34f, 0.34f, CFG_LIST_ICON_DEPTH, &plTint);
            }
        }
    }

    if (fileCount == 0 || (fileCount == 1 && fileList[0].is_dir && strcmp(fileList[0].name, "..") == 0)) {
        const char* emptyMsg = "nothingburger :(";
        if (filesTab == 1 && !inPlaylistView) emptyMsg = "can u uhmm,, create a playlist?";
        else if (filesTab == 2) emptyMsg = "can u like add a fav song?";
        else if (filesTab == 3) emptyMsg = "hear somethign,,, please,,,";
        draw_font(12.0f + sx, 96.0f, 0.36f, C2D_Color32(232, 232, 232, 245), emptyMsg);
    }

    for (int i = 0; i < CFG_LIST_VISIBLE_ROWS && scrollOffset + i < fileCount; i++) {
        int idx = scrollOffset + i;
        float rowY = CFG_LIST_ROW_START_Y + (float)i * CFG_LIST_ROW_HEIGHT;
        bool isDirRow = fileList[idx].is_dir, isPlRow = fileList[idx].is_playlist;
        u32 col = row_is_playing_track(idx) ? C2D_Color32(255, 255, 255, 255)
                  : (isPlRow ? C2D_Color32(230, 230, 230, 250) : C2D_Color32(242, 242, 242, 245));

        const char* base = path_basename(fileList[idx].name);
        char dispName[256];
        if (isDirRow) snprintf(dispName, sizeof(dispName), "%s", base);
        else chop_ext_copy(base, dispName, sizeof(dispName));

        float textX = CFG_LIST_TEXT_X + sx + (isDirRow ? (dirIconW + CFG_LIST_ICON_GAP) : (isPlRow ? (14.0f + CFG_LIST_ICON_GAP) : 0.0f));
        float textMaxW = (CFG_LIST_BOX_X + CFG_LIST_BOX_WIDTH + sx - 4.0f) - textX;

        if (idx == selectedFile) {
            draw_scrolling_text(textX, rowY + CFG_LIST_TEXT_Y_OFFSET, textMaxW, CFG_LIST_TEXT_SCALE, col, dispName, uiElapsedTime);
        } else {
            char lineName[256];
            fit_text_w(dispName, lineName, sizeof(lineName), CFG_LIST_TEXT_SCALE, textMaxW);
            draw_font(textX, rowY + CFG_LIST_TEXT_Y_OFFSET, CFG_LIST_TEXT_SCALE, col, lineName);
        }
    }

    if (!plAddSongMode) {
        char headLabel[64] = "";
        if (inPlaylistView) chop_ext_copy(path_basename(activePlaylistPath), headLabel, sizeof(headLabel));
        else if (filesTab == 0) snprintf(headLabel, sizeof(headLabel), "%.*s", (int)(sizeof(headLabel) - 1), path_basename(currentDir));
        else if (filesTab == 1) snprintf(headLabel, sizeof(headLabel), "playlists");
        else if (filesTab == 2) snprintf(headLabel, sizeof(headLabel), "favorites");
        else snprintf(headLabel, sizeof(headLabel), "recent");

        char dirShort[32];
        fit_text_w(headLabel, dirShort, sizeof(dirShort), 0.34f, (filesTab == 1 || inPlaylistView) ? 98.0f : 114.0f);
        draw_font(CFG_LIST_DIR_TEXT_X + sx, CFG_LIST_DIR_TEXT_Y, 0.34f, C2D_Color32(255, 255, 255, 255), dirShort);
    }

    if (selIsPlRow && !inPlaylistView) {
        char plHdr[160];
        snprintf(plHdr, sizeof(plHdr), "%.110s (%.40s)", filesPreviewTitle, filesPreviewArtist);
        draw_scrolling_text(172.0f + sx, 171.0f, 142.0f, 0.34f, C2D_Color32(255, 255, 255, 255), plHdr, uiElapsedTime);
        draw_ui_icon_px(ui_sprites_changePhoto1_idx, ui_sprites_changePhoto2_idx, 189.0f + sx, 212.0f, 24.0f, 0.80f, NULL);
        draw_ui_icon_px(ui_sprites_rename1_idx,      ui_sprites_rename2_idx,      224.0f + sx, 212.0f, 21.0f, 0.80f, NULL);
        draw_ui_icon_px(ui_sprites_addSong1_idx,     ui_sprites_addSong2_idx,     260.0f + sx, 212.0f, 24.0f, 0.80f, NULL);
        draw_ui_icon_px(ui_sprites_delete1_idx,      ui_sprites_delete2_idx,      295.0f + sx, 212.0f, 21.0f, 0.80f, NULL);
    } else {
        draw_scrolling_text(189.0f + sx, 175.0f, 124.0f, 0.36f, C2D_Color32(255, 255, 255, 255), filesPreviewTitle, uiElapsedTime);
        draw_scrolling_text(189.0f + sx, 195.0f, 124.0f, 0.34f, C2D_Color32(232, 232, 232, 240), filesPreviewArtist, uiElapsedTime);
        draw_scrolling_text(189.0f + sx, 215.0f, 124.0f, 0.34f, C2D_Color32(205, 205, 205, 228), filesPreviewAlbum, uiElapsedTime);
    }

    if (plPickerOpen) {
        C2D_DrawRectSolid(0.0f, 32.0f, 0.852f, 320.0f, 208.0f, C2D_Color32(0, 0, 0, 175));
        float wx = 10.0f, wy = 32.0f, ww = 300.0f, wh = 184.0f;
        C2D_DrawRectSolid(wx + 12.0f, wy + 26.0f, 0.856f, ww - 30.0f, wh - 38.0f, C2D_Color32(52, 38, 72, 242));
        if (uiSheet2) {
            draw_ui2_rect(ui2_sprites_window1_idx, ui2_sprites_window2_idx, wx, wy, ww, wh, 0.858f, NULL);
        }
        draw_font_z(wx + 18.0f, wy + 26.0f, 0.872f, 0.46f, C2D_Color32(255, 255, 255, 255), "add to playlist");
        draw_scrolling_text_z(wx + 162.0f, wy + 30.0f, 0.872f, 92.0f, 0.34f, C2D_Color32(225, 215, 238, 240), plPickerTrackTitle, uiElapsedTime);

        if (plPickerCount == 0) {
            draw_font_z(wx + ww * 0.5f - measure_font_w(0.42f, "nothing,,, nothing here,,,") * 0.5f, 120.0f, 0.872f, 0.42f, C2D_Color32(235, 230, 245, 240), "nothing,,, nothing here,,,");
        } else {
            C2D_ImageTint dimTint;
            C2D_AlphaImageTint(&dimTint, 0.44f);
            for (int r = 0; r < 3 && plPickerScroll + r < plPickerCount; r++) {
                int idx = plPickerScroll + r;
                float ry = 90.0f + (float)r * 26.0f;
                bool hasIt = playlist_has_song(plPickerList[idx].path, plPickerTrackPath);
                u32 bgC = (idx == plPickerSel) ? C2D_Color32(128, 66, 114, 220) : (hasIt ? C2D_Color32(88, 44, 82, 185) : C2D_Color32(255, 255, 255, 28));
                C2D_DrawRectSolid(25.0f, ry, 0.862f, 260.0f, 23.0f, bgC);
                if (hasIt && uiSheet2) {
                    draw_ui2_icon_px(ui2_sprites_check1_idx, ui2_sprites_check2_idx, 39.0f, ry + 11.5f, 18.0f, 0.872f, NULL);
                } else {
                    draw_ui_icon_px(ui_sprites_create1_idx, ui_sprites_create2_idx, 39.0f, ry + 11.5f, 13.0f, 0.872f, &dimTint);
                }
                draw_scrolling_text_z(54.0f, ry + 1.0f, 0.872f, 178.0f, 0.44f, C2D_Color32(255, 255, 255, 255), plPickerList[idx].name, uiElapsedTime);
                char cb[16];
                snprintf(cb, sizeof(cb), "(%d)", plPickerList[idx].trackCount);
                draw_font_z(240.0f, ry + 2.0f, 0.872f, 0.36f, C2D_Color32(225, 220, 235, 240), cb);
            }
        }
        draw_ui_icon_px(ui_sprites_create1_idx, ui_sprites_create2_idx, 46.0f, 191.0f, 20.0f, 0.872f, NULL);
        draw_font_z(62.0f, 179.0f, 0.872f, 0.46f, C2D_Color32(255, 255, 255, 255), "new playlist");
    } else if (photoPickerOpen) {
        C2D_DrawRectSolid(0.0f, 0.0f, 0.852f, 320.0f, 240.0f, C2D_Color32(0, 0, 0, 175));
        float px = 6.0f, py = 16.0f, pw = 308.0f, ph = 214.0f;
        if (uiSheet2) {
            draw_ui2_rect(ui2_sprites_3dsphotos1_idx, ui2_sprites_3dsphotos2_idx, px, py, pw, ph, 0.858f, NULL);
        } else {
            C2D_DrawRectSolid(px, py, 0.858f, pw, ph, C2D_Color32(255, 255, 255, 255));
        }

        if (photoPickerCount == 0) {
            u32 darkCol = C2D_Color32(90, 62, 34, 255);
            draw_font_z(164.0f - measure_font_w(0.42f, "no photos in sdmc:/DCIM") * 0.5f, 136.0f, 0.872f, 0.42f, darkCol, "no photos in sdmc:/DCIM");
        } else {
            for (int r = 0; r < 4 && photoPickerScroll + r < photoPickerCount; r++) {
                int idx = photoPickerScroll + r;
                float ry = 98.0f + (float)r * 23.0f;
                bool isSel = (idx == photoPickerSel);
                u32 rowBg = isSel ? C2D_Color32(255, 190, 95, 130) : C2D_Color32(245, 232, 212, 130);
                C2D_DrawRectSolid(34.0f, ry, 0.862f, 154.0f, 20.0f, rowBg);
                draw_scrolling_text_z(40.0f, ry + 1.0f, 0.872f, 142.0f, 0.36f, C2D_Color32(72, 46, 22, 255), path_basename(photoPickerPaths[idx]), uiElapsedTime);
                if (isSel && uiSheet2) {
                    draw_ui2_icon_px(ui2_sprites_3dsphotosBracketUp1_idx, ui2_sprites_3dsphotosBracketUp2_idx, 33.0f, ry + 2.0f, 16.0f, 0.876f, NULL);
                    draw_ui2_icon_px(ui2_sprites_3dsphotosBracketDown1_idx, ui2_sprites_3dsphotosBracketDown2_idx, 189.0f, ry + 18.0f, 16.0f, 0.876f, NULL);
                }
            }
            C2D_DrawRectSolid(200.0f, 99.0f, 0.862f, 92.0f, 92.0f, C2D_Color32(245, 150, 42, 255));
            C2D_DrawRectSolid(202.0f, 101.0f, 0.864f, 88.0f, 88.0f, C2D_Color32(45, 32, 24, 240));
            if (hasPhotoPreviewTex && photoPreviewTex.data) {
                C2D_Image pImg = { &photoPreviewTex, &coverSubtex };
                C2D_DrawImageAt(pImg, 202.0f, 101.0f, 0.868f, NULL, 88.0f / 128.0f, 88.0f / 128.0f);
            }
        }
    }

    draw_notice_toast(170.0f, 0.34f, 110.0f, 0.0f, false);
}

static void draw_settings_thingy(void) {
    C2D_DrawRectSolid(0.0f, 32.0f, 0.25f, 320.0f, 208.0f, C2D_Color32(10, 6, 14, 125));

    static const char* const labels[CFG_SETTINGS_COUNT] = {
        "Last.FM", "L/R lock", "UI sounds", "afk mode", "spotlights event", "pause bgm", "touch stars"
    };
    const bool boolVals[CFG_SETTINGS_COUNT] = {
        lastfm_has_session, lrControlsLocked, uiSfxEnabled, afkModeEnabled, lightEventEnabled, pauseBgmEnabled, touchStarsEnabled
    };

    for (int v = 0; v < CFG_SETTINGS_VISIBLE && settingsScroll + v < CFG_SETTINGS_COUNT; v++) {
        int i = settingsScroll + v;
        float rowY = CFG_SETTINGS_START_Y + (float)v * CFG_SETTINGS_ROW_H;
        if (i == settingsCursor) C2D_DrawRectSolid(30.0f, rowY - 1.0f, 0.68f, 256.0f, 26.0f, C2D_Color32(75, 26, 56, 175));
        else C2D_DrawRectSolid(34.0f, rowY + 25.0f, 0.66f, 248.0f, 1.2f, C2D_Color32(255, 255, 255, 70));

        if (i == 0) {
            C2D_ImageTint gt;
            C2D_PlainImageTint(&gt, C2D_Color32(110, 255, 165, 255), 0.65f);
            draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_lastfm1_idx, ui_sprites_lastfm2_idx), 48.0f, rowY + 12.0f, 0.40f, 0.40f, 0.78f, lastfm_has_session ? &gt : NULL);
        } else if (i == 1) {
            int ic = lrControlsLocked ? pick_10fps(ui_sprites_lock1_idx, ui_sprites_lock2_idx) : pick_10fps(ui_sprites_unlock1_idx, ui_sprites_unlock2_idx);
            draw_sheet_spr(uiSheet, ic, 48.0f, rowY + 12.0f, 0.36f, 0.36f, 0.78f, NULL);
        } else if (i == 2) {
            draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_volume1_idx, ui_sprites_volume2_idx), 48.0f, rowY + 12.0f, 0.42f, 0.42f, 0.78f, NULL);
        } else if (i == 3) {
            draw_ui2_icon_px(ui2_sprites_afkmode1_idx, ui2_sprites_afkmode2_idx, 48.0f, rowY + 12.0f, 18.0f, 0.78f, NULL);
        } else if (i == 4) {
            draw_ui2_icon_px(ui2_sprites_spotlight1_idx, ui2_sprites_spotlight2_idx, 48.0f, rowY + 12.0f, 20.0f, 0.78f, NULL);
        } else if (i == 5) {
            draw_ui2_icon_px(ui2_sprites_bgm1_idx, ui2_sprites_bgm2_idx, 48.0f, rowY + 12.0f, 24.0f, 0.78f, NULL);
        } else if (i == 6) {
            draw_ui_icon_px(ui_sprites_star1_idx, ui_sprites_star2_idx, 48.0f, rowY + 12.0f, 18.0f, 0.78f, NULL);
        }
    }

    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_bracketup1_idx, ui_sprites_bracketup2_idx), 24.0f, settingsBracketY + 2.0f, 0.56f, 0.56f, 0.82f, NULL);
    draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_bracketdown1_idx, ui_sprites_bracketdown2_idx), 290.0f, settingsBracketY + 23.0f, 0.56f, 0.56f, 0.82f, NULL);

    draw_scrollbar(305.0f, CFG_SETTINGS_START_Y - 1.0f, (float)CFG_SETTINGS_VISIBLE * CFG_SETTINGS_ROW_H - 5.0f,
                   5.0f, 24.0f, CFG_SETTINGS_VISIBLE, CFG_SETTINGS_COUNT, settingsScroll, 0.70f, 0.75f);

    for (int v = 0; v < CFG_SETTINGS_VISIBLE && settingsScroll + v < CFG_SETTINGS_COUNT; v++) {
        int i = settingsScroll + v;
        float rowY = CFG_SETTINGS_START_Y + (float)v * CFG_SETTINGS_ROW_H;
        u32 lblCol = (i == settingsCursor) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(228, 228, 228, 232);
        draw_font(70.0f, rowY + 3.0f, 0.44f, lblCol, labels[i]);

        if (i == 0) {
            char valStr[48] = "";
            u32 valCol = C2D_Color32(205, 205, 205, 225);
            if (lastfm_has_session) {
                chop_utf8_chars(lastfm_username, valStr, sizeof(valStr), 10);
                valCol = C2D_Color32(255, 255, 255, 255);
            } else {
                snprintf(valStr, sizeof(valStr), "login");
            }
            draw_font(276.0f - measure_font_w(0.42f, valStr), rowY + 4.0f, 0.42f, valCol, valStr);
        } else if (uiSheet2) {
            if (boolVals[i]) draw_ui2_icon_px(ui2_sprites_on1_idx, ui2_sprites_on2_idx, 260.0f, rowY + 12.0f, 30.0f, 0.80f, NULL);
            else draw_ui2_icon_px(ui2_sprites_off1_idx, ui2_sprites_off2_idx, 260.0f, rowY + 12.0f, 30.0f, 0.80f, NULL);
        } else {
            const char* valStr = boolVals[i] ? "ON" : "OFF";
            u32 valCol = boolVals[i] ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(182, 182, 182, 205);
            draw_font(276.0f - measure_font_w(0.42f, valStr), rowY + 4.0f, 0.42f, valCol, valStr);
        }
    }

    draw_notice_toast(170.0f, 0.34f, 120.0f, 0.0f, false);
}

static void draw_sliding_bar_thingy(float barY) {
    if (!uiSheet) return;
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(uiSheet, ui_sprites_bar1_idx), 0.0f,   barY, 0.86f, NULL, 1.0f, 1.0f);
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(uiSheet, ui_sprites_bar2_idx), 102.0f, barY, 0.86f, NULL, 1.0f, 1.0f);
    C2D_DrawImageAt(C2D_SpriteSheetGetImage(uiSheet, ui_sprites_bar3_idx), 222.0f, barY, 0.86f, NULL, 1.0f, 1.0f);
    C2D_DrawRectSolid(101.0f, barY + 39.0f, 0.86f, 2.0f, 32.0f, C2D_Color32(255, 255, 255, 255));
    C2D_DrawRectSolid(221.0f, barY + 39.0f, 0.86f, 2.0f, 32.0f, C2D_Color32(255, 255, 255, 255));

    if (barY + 38.0f > 0.0f) {
        C2D_ImageTint lrcTint;
        C2D_AlphaImageTint(&lrcTint, lyricsEnabled ? 1.0f : 0.48f);
        draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_folder1_idx, ui_sprites_folder2_idx),     17.0f,  barY + 19.5f, 0.52f, 0.52f, 0.87f, NULL);
        draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_lrc1_idx, ui_sprites_lrc2_idx),           134.0f, barY + 19.5f, 0.48f, 0.48f, 0.87f, &lrcTint);
        draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_settings1_idx, ui_sprites_settings2_idx), 236.0f, barY + 19.5f, 0.52f, 0.52f, 0.87f, NULL);

        float filesScale = 0.66f;
        float filesW = measure_font_w(filesScale, "ur Files");
        if (filesW > 65.0f && filesW > 0.0f) filesScale *= 65.0f / filesW;
        draw_font_z(32.0f, barY + 19.5f - 28.0f * filesScale * 0.5f, 0.88f, filesScale, C2D_Color32(255, 255, 255, 255), "ur Files");

        if (uiSheet2) {
            if (lyricsEnabled) draw_ui2_icon_px(ui2_sprites_on1_idx, ui2_sprites_on2_idx, 184.0f, barY + 19.5f, 38.0f, 0.88f, NULL);
            else draw_ui2_icon_px(ui2_sprites_off1_idx, ui2_sprites_off2_idx, 184.0f, barY + 19.5f, 38.0f, 0.88f, NULL);
        } else {
            draw_font_z(164.0f, barY + 10.0f, 0.88f, 0.52f, lyricsEnabled ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(182, 182, 182, 185), lyricsEnabled ? "ON" : "OFF");
        }

        float setScale = 0.66f;
        float setW = measure_font_w(setScale, "Settings");
        if (setW > 66.0f && setW > 0.0f) setScale *= 66.0f / setW;
        draw_font_z(249.0f, barY + 19.5f - 28.0f * setScale * 0.5f, 0.88f, setScale, C2D_Color32(255, 255, 255, 255), "Settings");
    }

    if (barY + 38.0f < 240.0f) {
        u32 inkDark = C2D_Color32(36, 36, 36, 255), inkMuted = C2D_Color32(112, 112, 112, 255);
        if (activeSubMenu == 1) {
            C2D_ImageTint darkTint;
            C2D_PlainImageTint(&darkTint, inkDark, 1.0f);
            draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_search1_idx, ui_sprites_search2_idx), 298.0f, barY + 55.0f, 0.34f, 0.34f, 0.87f, NULL);

            if (fileSortMode == 0) draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_nameup1_idx, ui_sprites_nameup2_idx), 264.0f, barY + 55.0f, 0.56f, 0.56f, 0.87f, &darkTint);
            else if (fileSortMode == 1) draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_namedown1_idx, ui_sprites_namedown2_idx), 264.0f, barY + 55.0f, 0.56f, 0.56f, 0.87f, &darkTint);
            else if (fileSortMode == 2) draw_sheet_spr(spriteSheet, pick_10fps(sprites_artist1_idx, sprites_artist2_idx), 264.0f, barY + 55.0f, 0.48f, 0.48f, 0.87f, &darkTint);
            else if (fileSortMode == 3) draw_sheet_spr(spriteSheet, pick_10fps(sprites_album1_idx, sprites_album2_idx), 264.0f, barY + 55.0f, 0.36f, 0.36f, 0.87f, &darkTint);
            else draw_sheet_spr(uiSheet, pick_10fps(ui_sprites_suffle1_idx, ui_sprites_suffle2_idx), 264.0f, barY + 55.0f, 0.40f, 0.40f, 0.87f, &darkTint);

            if (searchFilter[0] != '\0') C2D_DrawRectSolid(306.0f, barY + 42.0f, 0.88f, 6.0f, 6.0f, C2D_Color32(64, 64, 64, 255));
            draw_ui2_icon_px(ui2_sprites_left1_idx, ui2_sprites_left2_idx, 16.0f, barY + 55.0f, 18.0f, 0.88f, NULL);

            static const char* const tabNames[4] = { "FILES", "PLAYLISTS", "FAVS", "RECENT" };
            const char* tName = tabNames[filesTab & 3];
            draw_ui2_icon_px(ui2_sprites_L1_idx, ui2_sprites_L2_idx, 52.0f, barY + 55.0f, 24.0f, 0.88f, NULL);
            draw_font_z(138.0f - measure_font_w(0.46f, tName) * 0.5f, barY + 46.0f, 0.88f, 0.46f, inkDark, tName);
            draw_ui2_icon_px(ui2_sprites_R1_idx, ui2_sprites_R2_idx, 224.0f, barY + 55.0f, 24.0f, 0.88f, NULL);
        } else {
            draw_ui2_icon_px(ui2_sprites_left1_idx, ui2_sprites_left2_idx, 16.0f, barY + 55.0f, 18.0f, 0.88f, NULL);
            draw_font_z(28.0f, barY + 46.0f, 0.88f, 0.48f, inkDark, "SETTINGS");
        }
    }
}

void draw_bottom_screen(void) {
    C2D_TargetClear(botTarget, C2D_Color32(185, 150, 115, 255));
    C2D_SceneBegin(botTarget);

    if (uiSheet) {
        C2D_Image imgBg = C2D_SpriteSheetGetImage(uiSheet, ui_sprites_bg_idx);
        int startX = ((int)bgScrollX % 100) - 100, startY = ((int)bgScrollY % 100) - 100;
        for (int x = startX; x < 320; x += 100) {
            for (int y = startY; y < 240; y += 100) {
                C2D_DrawImageAt(imgBg, (float)x, (float)y, 0.1f, NULL, 1.0f, 1.0f);
            }
        }
    }

    float barY = 202.0f - 240.0f * smooth_curve(menuSlideProgress);
    int playerClipBot = (int)(barY + 38.0f + 0.5f);
    int subClipTop = (int)(barY + 70.0f + 0.5f);

    if (playerClipBot > 0) {
        if (playerClipBot < 240) clip_bottom_y(0, playerClipBot);
        draw_player_thingy();
        if (playerClipBot < 240) unclip_bottom();
    }
    if (subClipTop < 240) {
        if (subClipTop > 0) clip_bottom_y(subClipTop, 240);
        if (activeSubMenu == 1) draw_files_menu(); else draw_settings_thingy();
        if (subClipTop > 0) unclip_bottom();
    }

    if (bottomWaveThingyMode && bottomScreenMode == 0 && menuSlideProgress < 0.01f) {
        C2D_DrawRectSolid(0.0f, 202.0f, 0.86f, 320.0f, 38.0f, C2D_Color32(42, 18, 36, 205));
        C2D_DrawRectSolid(0.0f, 202.0f, 0.87f, 320.0f, 2.0f, C2D_Color32(255, 255, 255, 235));
        float wTime = lanControlRemote ? lanRemoteTime : songTime;
        float wDur  = lanControlRemote ? lanRemoteDuration : songDuration;
        float progress = (wDur > 0.0f) ? fminf(fmaxf(wTime / wDur, 0.0f), 1.0f) : 0.0f;
        int totalCols = 73, activeCol = (int)(progress * (float)totalCols);
        for (int c = 0; c < totalCols; c++) {
            int wIdx = (c * NUM_WAVE_SAMPLES) / totalCols;
            if (wIdx >= NUM_WAVE_SAMPLES) wIdx = NUM_WAVE_SAMPLES - 1;
            float h = fmaxf(fullSongWaveform[wIdx] * 14.0f, 1.5f);
            u32 col = (c <= activeCol) ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(185, 145, 175, 145);
            C2D_DrawRectSolid(14.0f + (float)(c * 4), 221.0f - h, 0.87f, 2.8f, h * 2.0f, col);
        }
        if (uiSheet2) {
            draw_ui2_icon_px(ui2_sprites_wavebar1_idx, ui2_sprites_wavebar2_idx, 14.0f + progress * 292.0f, 221.0f, 32.0f, 0.88f, NULL);
        } else {
            C2D_DrawRectSolid(13.0f + progress * 292.0f, 205.0f, 0.88f, 2.5f, 32.0f, C2D_Color32(120, 235, 255, 255));
        }
    } else {
        draw_sliding_bar_thingy(barY);
    }

    draw_touch_stars();

    float dimFocus = fmaxf(longBreakFocus, idleDimFocus);
    if (dimFocus > 0.01f && menuSlideProgress < 0.05f) {
        C2D_DrawRectSolid(0.0f, 0.0f, 0.92f, 320.0f, 240.0f, C2D_Color32(0, 0, 0, (u32)(155.0f * smooth_curve(dimFocus))));
    }
}

void open_3ds_keyboard_thingy(u64* lastTickPtr) {
    char inputBuf[64];
    snprintf(inputBuf, sizeof(inputBuf), "%s", searchFilter);
    SwkbdButton btn = prompt_swkbd_thingy("search somthing", "clear", "search", 60, inputBuf, sizeof(inputBuf), lastTickPtr);
    if (btn == SWKBD_BUTTON_RIGHT) {
        snprintf(searchFilter, sizeof(searchFilter), "%s", inputBuf);
        filter_da_files();
    } else if (btn == SWKBD_BUTTON_LEFT) {
        searchFilter[0] = '\0';
        filter_da_files();
    }
}

void load_agustina_mod(void) {
    static const char* const suffixes[10] = {
        "Nothing1.png", "Nothing2.png",
        "Idle1.png", "Idle2.png",
        "BopLeft1.png", "BopLeft2.png", "BopLeft3.png",
        "BopRight1.png", "BopRight2.png", "BopRight3.png"
    };

    for (int i = 0; i < 10; i++) {
        char path[256];
        snprintf(path, sizeof(path), MODS_DIR "/agustina%s", suffixes[i]);
        FILE* f = fopen(path, "rb");
        if (!f) {
            snprintf(path, sizeof(path), MODS_DIR "/gustina%s", suffixes[i]);
            f = fopen(path, "rb");
        }
        if (!f) continue;
        fclose(f);

        int imgW = 0, imgH = 0, ch = 0;
        uint8_t* pixels = stbi_load(path, &imgW, &imgH, &ch, 4);
        if (pixels && imgW > 0 && imgH > 0) {
            uint8_t* resized = (uint8_t*)calloc(256 * 256 * 4, 1);
            if (resized) {
                int copyW = (imgW < 256) ? imgW : 256;
                int copyH = (imgH < 256) ? imgH : 256;
                for (int y = 0; y < copyH; y++) {
                    memcpy(resized + (y * 256 * 4), pixels + (y * imgW * 4), (size_t)copyW * 4);
                }
                put_rgba8_in_tex(&customAgustinaTex[i], &hasCustomAgustina[i], resized, 256, 256, 256, 256);
                customAgustinaSubtex[i] = (Tex3DS_SubTexture){
                    (u16)copyW, (u16)copyH, 0.0f, 1.0f, (float)copyW / 256.0f, 1.0f - ((float)copyH / 256.0f)
                };
                free(resized);
            }
            stbi_image_free(pixels);
        } else if (pixels) {
            stbi_image_free(pixels);
        }
    }
}
