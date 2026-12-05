#include "app_state.h"

static uint8_t lfm_qrcode[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
static char lfm_auth_token[128] = "";

static LightLock lastfmAsyncLock;
static bool lastfmAsyncLockInit = false;
static char pendingNowPlayingUrl[1536] = "";
static char pendingScrobbleUrl[1536] = "";

static void ensure_lastfm_lock(void) {
    if (!lastfmAsyncLockInit) {
        LightLock_Init(&lastfmAsyncLock);
        lastfmAsyncLockInit = true;
    }
}

static void draw_qr_box(float cx, float topY) {
    if (!lfm_qr_ready) return;
    int qrSize = qrcodegen_getSize(lfm_qrcode);
    int cell = 132 / qrSize;
    if (cell < 2) cell = 2;
    float sz = (float)cell;
    float qrW = (float)qrSize * sz;
    float px = cx - qrW * 0.5f;

    C2D_DrawRectSolid(px - 6.0f, topY - 6.0f, CFG_DEPTH_TEXTS - 0.01f,
                      qrW + 12.0f, qrW + 12.0f, C2D_Color32(255, 255, 255, 255));

    for (int row = 0; row < qrSize; row++) {
        for (int col = 0; col < qrSize; col++) {
            if (qrcodegen_getModule(lfm_qrcode, col, row)) {
                C2D_DrawRectSolid(px + col * sz, topY + row * sz, CFG_DEPTH_TEXTS,
                                  sz, sz, C2D_Color32(0, 0, 0, 255));
            }
        }
    }
}

void load_lastfm_cfg(void) {
    LightLock_Lock(&lastfmLock);
    FILE* f = fopen(LASTFM_CFG_PATH, "r");
    if (f) {
        if (fscanf(f, "key=%127s\nuser=%63s", lastfm_session_key, lastfm_username) >= 1) {
            lastfm_has_session = (lastfm_session_key[0] != '\0');
        }
        fclose(f);
    }
    LightLock_Unlock(&lastfmLock);
}

static void save_lastfm_cfg(const char* key, const char* user) {
    make_app_dirs();
    LightLock_Lock(&lastfmLock);
    FILE* f = fopen(LASTFM_CFG_PATH, "w");
    if (f) {
        fprintf(f, "key=%s\nuser=%s\n", key, user);
        fclose(f);
    }
    snprintf(lastfm_session_key, sizeof(lastfm_session_key), "%s", key);
    snprintf(lastfm_username, sizeof(lastfm_username), "%s", user);
    lastfm_has_session = true;
    LightLock_Unlock(&lastfmLock);
}

static void queue_offline_scrobble(const char* url) {
    make_app_dirs();
    LightLock_Lock(&lastfmLock);
    FILE* f = fopen(LASTFM_QUEUE_PATH, "a");
    if (f) {
        fprintf(f, "%s\n", url);
        fclose(f);
    }
    LightLock_Unlock(&lastfmLock);
}

static bool parse_http_date_utc(const char* s, int64_t* outEpoch) {
    if (!s || !outEpoch) return false;
    const char* comma = strchr(s, ',');
    if (comma) s = comma + 1;
    while (*s == ' ') s++;

    int day = 0, year = 0, hour = 0, min = 0, sec = 0;
    char monStr[8] = {0};
    if (sscanf(s, "%d %3s %d %d:%d:%d", &day, monStr, &year, &hour, &min, &sec) != 6) {
        return false;
    }

    static const char* months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    int mon = 0;
    for (int i = 0; i < 12; i++) {
        if (strncasecmp(monStr, months[i], 3) == 0) { mon = i + 1; break; }
    }
    if (mon < 1 || mon > 12 || year < 2010 || year > 2100 || day < 1 || day > 31) return false;

    int y = year - (mon <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (unsigned)(mon + (mon > 2 ? -3 : 9)) + 2) / 5 + (unsigned)day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    *outEpoch = days * 86400LL + (int64_t)hour * 3600LL + (int64_t)min * 60LL + (int64_t)sec;
    return true;
}

void sync_utc_from_http(httpcContext* ctx) {
    if (!ctx) return;
    char dateHdr[64] = {0};
    if (R_FAILED(httpcGetResponseHeader(ctx, "Date", dateHdr, sizeof(dateHdr)))) return;
    int64_t serverUtc = 0;
    if (!parse_http_date_utc(dateHdr, &serverUtc)) return;

    int64_t rawOff = serverUtc - (int64_t)time(NULL);
    int64_t rounded = ((rawOff >= 0 ? (rawOff + 450LL) : (rawOff - 450LL)) / 900LL) * 900LL;
    if (rounded < -54000LL || rounded > 54000LL) return;

    s32 newOff = (s32)rounded;
    if (!lastfm_has_utc_offset || lastfm_utc_offset != newOff) {
        lastfm_utc_offset = newOff;
        lastfm_has_utc_offset = true;
        flag_state_dirty();
    }
}

static u32 poke_lastfm_api(const char* url, char* outBuf, size_t outSize) {
    if (!hasHttpcService) return 0;
    httpcContext ctx;
    if (R_FAILED(httpcOpenContext(&ctx, HTTPC_METHOD_GET, url, 1))) return 0;
    httpcSetSSLOpt(&ctx, SSLCOPT_DisableVerify);
    httpcSetKeepAlive(&ctx, HTTPC_KEEPALIVE_DISABLED);
    httpcAddRequestHeaderField(&ctx, "User-Agent", "3DSMusicPlayer/1.0");
    if (R_FAILED(httpcBeginRequest(&ctx))) { httpcCloseContext(&ctx); return 0; }
    u32 status = 0;
    httpcGetResponseStatusCodeTimeout(&ctx, &status, 10000000000ULL);
    sync_utc_from_http(&ctx);
    if (outBuf && outSize > 1) {
        u32 got = 0;
        httpcDownloadData(&ctx, (u8*)outBuf, (u32)(outSize - 1), &got);
        outBuf[got] = '\0';
    }
    httpcCloseContext(&ctx);
    return status;
}

static bool grab_json_val(const char* json, const char* key, char* out, size_t outSz) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), '"');
    if (!p) return false;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < outSz) out[i++] = *p++;
    out[i] = '\0';
    return (i > 0);
}

static bool start_qr_handshake(void) {
    lfm_qr_ready = false;
    lfm_auth_token[0] = '\0';

    char url[256], resp[512] = {0}, authUrl[256] = {0};
    snprintf(url, sizeof(url), "%s/lastfm/start", LASTFM_WORKER_BASE);
    if (poke_lastfm_api(url, resp, sizeof(resp)) != 200 || resp[0] == '\0') return false;
    if (!grab_json_val(resp, "token", lfm_auth_token, sizeof(lfm_auth_token))) return false;
    if (!grab_json_val(resp, "authUrl", authUrl, sizeof(authUrl))) return false;

    uint8_t tempBuf[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    if (!qrcodegen_encodeText(authUrl, tempBuf, lfm_qrcode, qrcodegen_Ecc_LOW,
                              qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO, true)) {
        return false;
    }
    lfm_qr_ready = true;
    return true;
}

int check_lastfm_qr(void) {
    if (!lfm_auth_token[0]) return -1;

    char url[384], resp[512] = {0};
    snprintf(url, sizeof(url), "%s/lastfm/poll?token=%s", LASTFM_WORKER_BASE, lfm_auth_token);
    u32 st = poke_lastfm_api(url, resp, sizeof(resp));
    if (st == 202) return 0;
    if (st != 200 || resp[0] == '\0') return (st == 0) ? 0 : -1;

    char newKey[128] = {0}, newUser[64] = {0};
    if (grab_json_val(resp, "session_key", newKey, sizeof(newKey)) &&
        grab_json_val(resp, "username", newUser, sizeof(newUser))) {
        save_lastfm_cfg(newKey, newUser);
        snprintf(g_lastfm_login_status, sizeof(g_lastfm_login_status), "ok! welcome %s!", newUser);
        g_lastfm_login_done = true;
        lfm_done_timer = 0.0f;
        if (isPlaying && !isPaused && currentTrackTitle[0]) {
            lastfm_track_start_ts = (u32)time(NULL);
            tell_lastfm_im_listening();
        }
        return 1;
    }
    return 0;
}

static void build_lastfm_track_url(char* outUrl, size_t outSz, bool isScrobble) {
    char encSk[256] = {0}, encArtist[384] = {0}, encTrack[384] = {0}, encAlbum[384] = {0};
    encode_url_str(lastfm_session_key, encSk, sizeof(encSk));
    encode_url_str(currentTrackArtist[0] ? currentTrackArtist : "Unknown Artist", encArtist, sizeof(encArtist));
    encode_url_str(currentTrackTitle, encTrack, sizeof(encTrack));
    encode_url_str(currentTrackAlbum[0] ? currentTrackAlbum : "", encAlbum, sizeof(encAlbum));

    if (isScrobble) {
        u32 scrobbleTs = (u32)((int64_t)lastfm_track_start_ts + (int64_t)lastfm_utc_offset);
        snprintf(outUrl, outSz,
                 "%s/lastfm/scrobble?sk=%s&artist=%s&track=%s&album=%s&timestamp=%lu&duration=%d",
                 LASTFM_WORKER_BASE, encSk, encArtist, encTrack, encAlbum,
                 (unsigned long)scrobbleTs, (int)songDuration);
    } else {
        snprintf(outUrl, outSz,
                 "%s/lastfm/nowplaying?sk=%s&artist=%s&track=%s&album=%s&duration=%d",
                 LASTFM_WORKER_BASE, encSk, encArtist, encTrack, encAlbum, (int)songDuration);
    }
}

void tick_lastfm_bg(void) {
    if (!lastfmAsyncLockInit || !hasHttpcService) return;
    char npUrl[1536] = "", scUrl[1536] = "";

    LightLock_Lock(&lastfmAsyncLock);
    if (pendingNowPlayingUrl[0] != '\0') {
        snprintf(npUrl, sizeof(npUrl), "%s", pendingNowPlayingUrl);
        pendingNowPlayingUrl[0] = '\0';
    }
    if (pendingScrobbleUrl[0] != '\0') {
        snprintf(scUrl, sizeof(scUrl), "%s", pendingScrobbleUrl);
        pendingScrobbleUrl[0] = '\0';
    }
    LightLock_Unlock(&lastfmAsyncLock);

    char resp[256] = {0};
    if (npUrl[0] != '\0') poke_lastfm_api(npUrl, resp, sizeof(resp));
    if (scUrl[0] != '\0' && poke_lastfm_api(scUrl, resp, sizeof(resp)) != 200) {
        queue_offline_scrobble(scUrl);
    }
}

void tell_lastfm_im_listening(void) {
    if (!lastfm_has_session || !hasHttpcService || currentTrackTitle[0] == '\0') return;
    char url[1536];
    build_lastfm_track_url(url, sizeof(url), false);
    ensure_lastfm_lock();
    LightLock_Lock(&lastfmAsyncLock);
    snprintf(pendingNowPlayingUrl, sizeof(pendingNowPlayingUrl), "%s", url);
    LightLock_Unlock(&lastfmAsyncLock);
}

void snitch_song_to_lastfm(void) {
    if (!lastfm_has_session || currentTrackTitle[0] == '\0') return;
    char url[1536];
    build_lastfm_track_url(url, sizeof(url), true);
    if (!hasHttpcService) {
        queue_offline_scrobble(url);
        return;
    }
    ensure_lastfm_lock();
    LightLock_Lock(&lastfmAsyncLock);
    snprintf(pendingScrobbleUrl, sizeof(pendingScrobbleUrl), "%s", url);
    LightLock_Unlock(&lastfmAsyncLock);
}

static void append_queue_line(char* buf, size_t cap, size_t* ioLen, const char* line) {
    size_t l = strlen(line);
    if (l > 0 && *ioLen + l + 2 < cap) {
        memcpy(buf + *ioLen, line, l);
        *ioLen += l;
        buf[(*ioLen)++] = '\n';
    }
}

void lastfm_dump_offline_shit(void) {
    if (!hasHttpcService || !lastfm_has_session) return;
    LightLock_Lock(&lastfmLock);
    FILE* f = fopen(LASTFM_QUEUE_PATH, "r");
    if (!f) { LightLock_Unlock(&lastfmLock); return; }

    char line[1536];
    char remaining[8192] = {0};
    size_t remLen = 0;
    bool anyFailed = false;

    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (anyFailed) {
            append_queue_line(remaining, sizeof(remaining), &remLen, line);
            continue;
        }
        if (strncmp(line, "http", 4) != 0) continue;
        LightLock_Unlock(&lastfmLock);
        char resp[256] = {0};
        u32 st = poke_lastfm_api(line, resp, sizeof(resp));
        LightLock_Lock(&lastfmLock);
        if (st != 200) {
            append_queue_line(remaining, sizeof(remaining), &remLen, line);
            anyFailed = true;
        }
    }
    fclose(f);

    FILE* fw = fopen(LASTFM_QUEUE_PATH, "w");
    if (fw) {
        if (remLen > 0) fwrite(remaining, 1, remLen, fw);
        fclose(fw);
    }
    LightLock_Unlock(&lastfmLock);
}

void draw_lastfm_login(void) {
    C2D_DrawRectSolid(0.0f, 0.0f, CFG_DEPTH_BG_DIMMER + 0.01f,
                      400.0f, 240.0f, C2D_Color32(8, 9, 12, 165));

    if (lfm_qr_ready) {
        draw_qr_box(200.0f, 14.0f);
    } else {
        draw_font_mid(200.0f, 78.0f, 0.58f, C2D_Color32(255, 255, 255, 255), "loading qr code,,,");
    }

    draw_font_mid(200.0f, 158.0f, 0.56f, C2D_Color32(255, 255, 255, 255), "continue from ur phone!");
    draw_back_icon_3ds(200.0f, 194.0f, 56.0f, 0.88f, C2D_Color32(220, 220, 220, 255));

    if (g_lastfm_login_status[0]) {
        u32 stCol = (strncmp(g_lastfm_login_status, "ok", 2) == 0)
                    ? C2D_Color32(255, 255, 255, 255)
                    : C2D_Color32(210, 210, 210, 255);
        draw_font_mid(200.0f, 212.0f, 0.48f, stCol, g_lastfm_login_status);
    }
}

void open_lastfm_login(void) {
    g_lastfm_login_active = true;
    g_lastfm_login_done = false;
    g_lastfm_login_status[0] = '\0';
    lfm_poll_timer = 0.0f;
    lfm_done_timer = 0.0f;
    if (!isWifiConnected || !hasHttpcService) {
        lfm_qr_ready = false;
        snprintf(g_lastfm_login_status, sizeof(g_lastfm_login_status), "rip wifi");
        return;
    }
    if (!start_qr_handshake()) {
        snprintf(g_lastfm_login_status, sizeof(g_lastfm_login_status), "QR Err");
    }
}
