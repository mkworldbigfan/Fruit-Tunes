//hello boy what are u doing here

#include "app_state.h"
#include <ctype.h>

char activeLyricsPath[1024] = "";

static void copy_str_safe(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    snprintf(dst, dstSize, "%s", src ? src : "");
}

static bool is_placeholder_artist_3ds(const char* s) {
    return (!s || s[0] == '\0' ||
            strcasecmp(s, "3DS Music Library") == 0 ||
            strcasecmp(s, "Unknown Artist") == 0 ||
            strcasecmp(s, "who is this") == 0);
}

static bool is_placeholder_album_3ds(const char* s) {
    return (!s || s[0] == '\0' ||
            strcasecmp(s, "Audio Collection") == 0 ||
            strcasecmp(s, "Unknown Album") == 0 ||
            strcasecmp(s, "who is that album") == 0);
}

static uint64_t fnv64_ci_3ds(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; s && s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)tolower((unsigned char)s[i]);
        h ^= (uint64_t)c;
        h *= 1099511628211ULL;
    }
    return h;
}

void grab_remote_lyrics(const char* title, const char* artist, const char* album, int durSec) {
    lrcLineCount = 0;
    currentLrcIndex = -1;
    lyricScrollPos = -1.0f;

    if (!title || title[0] == '\0') {
        LightLock_Lock(&lyricsLock);
        currentTrackGeneration++;
        downloadedLrcReady = false;
        hasPendingLyricsJob = false;
        activeLyricsPath[0] = '\0';
        LightLock_Unlock(&lyricsLock);
        return;
    }

    make_app_dirs();
    char key[800];
    snprintf(key, sizeof(key), "lrc-v2|%s|%s|%s|%d", title,
             is_placeholder_artist_3ds(artist) ? "" : artist,
             is_placeholder_album_3ds(album) ? "" : album, durSec > 0 ? durSec : 0);
    uint64_t h = fnv64_ci_3ds(key);
    char cachePath[256];
    snprintf(cachePath, sizeof(cachePath), REMOTE_LRC_DIR "/%016llx.lrc", (unsigned long long)h);

    load_lrc_shit(cachePath);
    bool hasLocal = (lrcLineCount > 0) || has_local_lrc(cachePath);

    LightLock_Lock(&lyricsLock);
    currentTrackGeneration++;
    downloadedLrcReady = false;
    lyricsDebugStatus[0] = '\0';
    snprintf(activeLyricsPath, sizeof(activeLyricsPath), "%s", cachePath);
    if (!hasLocal) {
        memset(&pendingLyricsJob, 0, sizeof(pendingLyricsJob));
        snprintf(pendingLyricsJob.songPath, sizeof(pendingLyricsJob.songPath), "%s", cachePath);
        snprintf(pendingLyricsJob.title, sizeof(pendingLyricsJob.title), "%.*s", (int)(sizeof(pendingLyricsJob.title) - 1), title);
        snprintf(pendingLyricsJob.artist, sizeof(pendingLyricsJob.artist), "%.*s", (int)(sizeof(pendingLyricsJob.artist) - 1), artist ? artist : "");
        snprintf(pendingLyricsJob.album, sizeof(pendingLyricsJob.album), "%.*s", (int)(sizeof(pendingLyricsJob.album) - 1), album ? album : "");
        pendingLyricsJob.durationSec = durSec;
        pendingLyricsJob.generation = currentTrackGeneration;
        pendingLyricsJob.enqueueTimeMs = osGetTime();
        hasPendingLyricsJob = true;
    } else {
        hasPendingLyricsJob = false;
    }
    LightLock_Unlock(&lyricsLock);
}

static void make_lrc_path(const char* songPath, char* lrcPath, size_t lrcPathSize) {
    if (!lrcPath || lrcPathSize == 0) return;
    lrcPath[0] = '\0';
    if (!songPath || songPath[0] == '\0') return;
    size_t maxCopy = (lrcPathSize > 5) ? (lrcPathSize - 5) : 0;
    snprintf(lrcPath, maxCopy + 1, "%s", songPath);
    char* slash = strrchr(lrcPath, '/');
    char* dot = strrchr(lrcPath, '.');
    if (dot && (!slash || dot > slash)) strcpy(dot, ".lrc");
    else strcat(lrcPath, ".lrc");
}

bool has_local_lrc(const char* songPath) {
    char lrcPath[1024];
    make_lrc_path(songPath, lrcPath, sizeof(lrcPath));
    if (lrcPath[0] == '\0') return false;
    struct stat st;
    return (stat(lrcPath, &st) == 0 && !S_ISDIR(st.st_mode));
}

static int cmp_lrc_lines_3ds(const void* a, const void* b) {
    const LrcLine* la = (const LrcLine*)a;
    const LrcLine* lb = (const LrcLine*)b;
    return (la->timestamp < lb->timestamp) ? -1 : ((la->timestamp > lb->timestamp) ? 1 : 0);
}

static bool parse_lrc_timestamp(const char** cursor, float* outTime) {
    const char* p = *cursor;
    if (*p != '[') return false;
    p++;

    int minutes = 0, seconds = 0;
    int minuteDigits = 0, secondDigits = 0;
    while (isdigit((unsigned char)*p)) {
        int digit = *p++ - '0';
        if (minutes > (10000 - digit) / 10) return false;
        minutes = minutes * 10 + digit;
        minuteDigits++;
    }
    if (minuteDigits == 0 || *p++ != ':') return false;
    while (isdigit((unsigned char)*p)) {
        seconds = seconds * 10 + (*p++ - '0');
        secondDigits++;
        if (seconds >= 60) return false;
    }
    if (secondDigits == 0) return false;

    float fraction = 0.0f;
    if (*p == '.' || *p == ',') {
        p++;
        float place = 0.1f;
        int fractionDigits = 0;
        while (isdigit((unsigned char)*p)) {
            if (fractionDigits < 3) {
                fraction += (float)(*p - '0') * place;
                place *= 0.1f;
            }
            p++;
            fractionDigits++;
        }
        if (fractionDigits == 0) return false;
    }
    if (*p != ']') return false;

    *cursor = p + 1;
    *outTime = (float)(minutes * 60 + seconds) + fraction;
    return true;
}

static int parse_lrc_line_3ds(const char* line, LrcLine* outLines, int outCapacity,
                             bool* outHasText, float* outMaxTimestamp) {
    const char* p = line;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;

    float stamps[8];
    int stampCount = 0;
    while (*p == '[' && stampCount < 8) {
        const char* next = p;
        if (!parse_lrc_timestamp(&next, &stamps[stampCount])) break;
        p = next;
        stampCount++;
    }
    if (stampCount == 0) return 0;

    while (*p == ' ' || *p == '\t') p++;
    char cleanText[256];
    nuke_weird_utf8_chars(p, cleanText, sizeof(cleanText));
    bool hasText = cleanText[0] != '\0';
    if (outHasText) *outHasText = hasText;

    int stored = 0;
    for (int i = 0; i < stampCount; i++) {
        if (outMaxTimestamp && stamps[i] > *outMaxTimestamp) *outMaxTimestamp = stamps[i];
        if (outLines && stored < outCapacity) {
            outLines[stored].timestamp = stamps[i];
            copy_str_safe(outLines[stored].text, sizeof(outLines[stored].text), cleanText);
            stored++;
        }
    }
    return outLines ? stored : stampCount;
}

void load_lrc_shit(const char* songPath) { //fuck you
    lrcLineCount = 0;
    currentLrcIndex = -1;
    lyricScrollPos = -1.0f;

    char lrcPath[1024];
    make_lrc_path(songPath, lrcPath, sizeof(lrcPath));
    FILE* f = fopen(lrcPath, "r");
    if (!f) return;

    char line[512];
    while (fgets(line, sizeof(line), f) && lrcLineCount < MAX_LRC_LINES) {
        char* b1 = strchr(line, '[');
        if (b1 && strncasecmp(b1 + 1, "bpm:", 4) == 0) {
            float b = 0.0f;
            if (sscanf(b1 + 5, "%f", &b) == 1 && b >= 40.0f && b <= 240.0f) {
                detectedBPM = b;
                hasTrackBpmTag = true;
            }
            continue;
        }

        char* nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        lrcLineCount += parse_lrc_line_3ds(line, &lrcLines[lrcLineCount],
                                            MAX_LRC_LINES - lrcLineCount, NULL, NULL);
    }
    fclose(f);
    if (lrcLineCount > 1) qsort(lrcLines, (size_t)lrcLineCount, sizeof(LrcLine), cmp_lrc_lines_3ds);
}

void encode_url_str(const char* src, char* dst, size_t dstSize) {
    static const char hex[] = "0123456789ABCDEF";
    size_t d = 0;
    for (size_t i = 0; src && src[i] != '\0' && d + 4 < dstSize; i++) {
        unsigned char c = (unsigned char)src[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            dst[d++] = (char)c;
        } else {
            dst[d++] = '%';
            dst[d++] = hex[(c >> 4) & 0xF];
            dst[d++] = hex[c & 0xF];
        }
    }
    dst[d] = '\0';
}

static void clean_search_title(const char* src, char* dst, size_t dstSize) {
    if (!src || !dst || dstSize == 0) return;
    const char* p = src;
    const char* q = p;
    while (isdigit((unsigned char)*q)) q++;
    if (q > p && ((*q == '.' && q[1] == ' ') || (*q == '-' && q[1] == ' '))) {
        while (*q == '.' || *q == '-' || *q == ' ') q++;
        if (*q != '\0') p = q;
    }
    size_t d = 0;
    while (p[0] != '\0' && d + 1 < dstSize) {
        dst[d++] = p[0];
        p++;
    }
    while (d > 0 && (dst[d - 1] == ' ' || dst[d - 1] == '\t')) d--;
    dst[d] = '\0';
    if (dst[0] == '\0') {
        copy_str_safe(dst, dstSize, src);
    }
}

static bool is_nothingburger_title(const char* title) {
    if (!title || strlen(title) < 2) return true;
    return (strcasecmp(title, "Audio Track") == 0 ||
            strcasecmp(title, "Inst") == 0 ||
            strcasecmp(title, "Instrumental") == 0 ||
            strcasecmp(title, "Voices") == 0 ||
            strcasecmp(title, "Vocals") == 0);
}

static char* grab_http_json(const char* startUrl, uint32_t activeGen, Result* outRet, u32* outHttpStatus) {
    if (outRet) *outRet = 0;
    if (outHttpStatus) *outHttpStatus = 0;
    if (!startUrl || !hasHttpcService) return NULL;
    if (activeGen != 0 && currentTrackGeneration != activeGen) return NULL;

    char urlBuf[3072];
    snprintf(urlBuf, sizeof(urlBuf), "%s", startUrl);

    httpcContext ctx;
    u32 statusCode = 0;
    Result ret = 0;

    for (int redir = 0; redir < 3; redir++) {
        if (isAppSuspended || !lyricsThreadRun) return NULL;
        if (activeGen != 0 && currentTrackGeneration != activeGen) return NULL;
        ret = httpcOpenContext(&ctx, HTTPC_METHOD_GET, urlBuf, 1);
        if (R_FAILED(ret)) { if (outRet) *outRet = ret; return NULL; }

        if (strncmp(urlBuf, "https://", 8) == 0) { //can you please stop
            httpcSetSSLOpt(&ctx, SSLCOPT_DisableVerify);
        }
        httpcSetKeepAlive(&ctx, HTTPC_KEEPALIVE_DISABLED);
        httpcAddRequestHeaderField(&ctx, "User-Agent", "FRTN/1.0 (kirb2109@gmail.com)");

        ret = httpcBeginRequest(&ctx);
        if (R_SUCCEEDED(ret)) {
            ret = httpcGetResponseStatusCodeTimeout(&ctx, &statusCode, 15000000000ULL);
        }
        if (R_FAILED(ret)) {
            if (outRet) *outRet = ret;
            httpcCancelConnection(&ctx);
            httpcCloseContext(&ctx);
            return NULL;
        }
        if (outHttpStatus) *outHttpStatus = statusCode;
        sync_utc_from_http(&ctx);

        if ((statusCode >= 301 && statusCode <= 303) || (statusCode >= 307 && statusCode <= 308)) {
            char nextUrl[3072];
            if (R_SUCCEEDED(httpcGetResponseHeader(&ctx, "Location", nextUrl, sizeof(nextUrl)))) {
                snprintf(urlBuf, sizeof(urlBuf), "%s", nextUrl);
                httpcCancelConnection(&ctx);
                httpcCloseContext(&ctx);
                continue;
            }
        }
        break;
    }

    if (statusCode != 200) {
        httpcCancelConnection(&ctx);
        httpcCloseContext(&ctx);
        return NULL;
    }

    const u32 maxJson = 256 * 1024;
    const u32 chunkSz = 4096; // this fucking timeout shit
    u32 cap = chunkSz * 2;
    u32 total = 0;
    char* buf = (char*)malloc(cap);
    if (!buf) { httpcCancelConnection(&ctx); httpcCloseContext(&ctx); return NULL; }

    do {
        if (isAppSuspended || !lyricsThreadRun || (activeGen != 0 && currentTrackGeneration != activeGen)) {
            free(buf);
            httpcCancelConnection(&ctx);
            httpcCloseContext(&ctx);
            return NULL;
        }
        if (total + chunkSz + 1 > cap) {
            if (cap >= maxJson) break;
            u32 newCap = cap + chunkSz * 4;
            if (newCap > maxJson) newCap = maxJson;
            char* nb = (char*)realloc(buf, newCap);
            if (!nb) {
                free(buf);
                httpcCancelConnection(&ctx);
                httpcCloseContext(&ctx);
                return NULL;
            }
            buf = nb;
            cap = newCap;
        }
        u32 space = (cap - total - 1 < chunkSz) ? (cap - total - 1) : chunkSz;
        if (space == 0) break;
        u32 readSz = 0;
        ret = httpcDownloadData(&ctx, (u8*)(buf + total), space, &readSz);
        total += readSz;
    } while (ret == (s32)HTTPC_RESULTCODE_DOWNLOADPENDING);

    if (ret == (s32)HTTPC_RESULTCODE_DOWNLOADPENDING) httpcCancelConnection(&ctx);
    httpcCloseContext(&ctx);

    if (total == 0 || (ret != 0 && ret != (s32)HTTPC_RESULTCODE_DOWNLOADPENDING)) {
        if (outRet) *outRet = ret;
        free(buf);
        return NULL;
    }
    buf[total] = '\0';
    return buf;
}

static const char* skip_json_string(const char* p, const char* end) {
    if (p >= end || *p != '"') return NULL;
    for (p++; p < end; p++) {
        if (*p == '\\') {
            if (++p >= end) return NULL;
        } else if (*p == '"') {
            return p + 1;
        }
    }
    return NULL;
}

static const char* skip_json_value(const char* p, const char* end) {
    if (p >= end) return NULL;
    if (*p == '"') return skip_json_string(p, end);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        for (; p < end; p++) {
            if (*p == '"') {
                const char* after = skip_json_string(p, end);
                if (!after) return NULL;
                p = after - 1;
            } else if (*p == '{' || *p == '[') {
                depth++;
            } else if (*p == '}' || *p == ']') {
                if (--depth == 0) return p + 1;
            }
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) p++;
    return p;
}

static const char* json_object_member(const char* object, const char* objectEnd, const char* name) {
    const char* p = object + 1;
    size_t nameLen = strlen(name);
    while (p < objectEnd) {
        while (p < objectEnd && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (p >= objectEnd || *p == '}') return NULL;
        const char* keyEnd = skip_json_string(p, objectEnd);
        if (!keyEnd) return NULL;
        bool matches = (size_t)(keyEnd - p) == nameLen + 2 && memcmp(p + 1, name, nameLen) == 0;
        p = keyEnd;
        while (p < objectEnd && isspace((unsigned char)*p)) p++;
        if (p >= objectEnd || *p++ != ':') return NULL;
        while (p < objectEnd && isspace((unsigned char)*p)) p++;
        const char* value = p;
        const char* valueEnd = skip_json_value(value, objectEnd);
        if (!valueEnd) return NULL;
        if (matches) return value;
        p = valueEnd;
    }
    return NULL;
}

static int json_hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool append_utf8(char* out, size_t outCap, size_t* length, unsigned int cp) {
    unsigned char bytes[4];
    size_t count;
    if (cp <= 0x7F) {
        bytes[0] = (unsigned char)cp;
        count = 1;
    } else if (cp <= 0x7FF) {
        bytes[0] = (unsigned char)(0xC0 | (cp >> 6));
        bytes[1] = (unsigned char)(0x80 | (cp & 0x3F));
        count = 2;
    } else if (cp <= 0xFFFF) {
        bytes[0] = (unsigned char)(0xE0 | (cp >> 12));
        bytes[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[2] = (unsigned char)(0x80 | (cp & 0x3F));
        count = 3;
    } else if (cp <= 0x10FFFF) {
        bytes[0] = (unsigned char)(0xF0 | (cp >> 18));
        bytes[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        bytes[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[3] = (unsigned char)(0x80 | (cp & 0x3F));
        count = 4;
    } else {
        return false;
    }
    if (*length + count >= outCap) return false;
    memcpy(out + *length, bytes, count);
    *length += count;
    return true;
}

static bool decode_json_string_value(const char* value, const char* end, char* out, size_t outCap) {
    if (!value || value >= end || *value != '"' || !out || outCap == 0) return false;
    size_t length = 0;
    const char* p = value + 1;
    while (p < end && *p != '"') {
        if (*p != '\\') {
            if ((unsigned char)*p < 0x20 || length + 1 >= outCap) return false;
            out[length++] = *p++;
            continue;
        }
        p++;
        if (p >= end) return false;
        char escaped = *p++;
        if (escaped == '"' || escaped == '\\' || escaped == '/') {
            if (length + 1 >= outCap) return false;
            out[length++] = escaped;
        } else if (escaped == 'n' || escaped == 'r' || escaped == 't' ||
                   escaped == 'b' || escaped == 'f') {
            if (length + 1 >= outCap) return false;
            out[length++] = (escaped == 'n') ? '\n' : ((escaped == 'r') ? '\r' :
                              ((escaped == 't') ? '\t' : ((escaped == 'b') ? '\b' : '\f')));
        } else if (escaped == 'u') {
            if (end - p < 4) return false;
            unsigned int cp = 0;
            for (int i = 0; i < 4; i++) {
                int digit = json_hex_value(p[i]);
                if (digit < 0) return false;
                cp = (cp << 4) | (unsigned int)digit;
            }
            p += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                unsigned int low = 0;
                bool validLow = true;
                for (int i = 0; i < 4; i++) {
                    int digit = json_hex_value(p[i + 2]);
                    if (digit < 0) { validLow = false; break; }
                    low = (low << 4) | (unsigned int)digit;
                }
                if (validLow && low >= 0xDC00 && low <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    p += 6;
                } else {
                    cp = 0xFFFD;
                }
            } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                cp = 0xFFFD;
            }
            if (!append_utf8(out, outCap, &length, cp)) return false;
        } else {
            return false;
        }
    }
    if (p >= end || *p != '"') return false;
    out[length] = '\0';
    return true;
}

static bool json_get_string(const char* object, const char* objectEnd, const char* name,
                            char* out, size_t outCap) {
    const char* value = json_object_member(object, objectEnd, name);
    return decode_json_string_value(value, objectEnd, out, outCap);
}

static bool json_get_number(const char* object, const char* objectEnd, const char* name, float* out) {
    const char* value = json_object_member(object, objectEnd, name);
    if (!value || value >= objectEnd || *value == 'n') return false;
    char* numberEnd = NULL;
    float number = strtof(value, &numberEnd);
    if (numberEnd == value || numberEnd > objectEnd || !isfinite(number)) return false;
    *out = number;
    return true;
}

static void normalize_match_text(const char* src, char* out, size_t outCap) {
    size_t length = 0;
    bool pendingSpace = false;
    if (outCap == 0) return;
    for (const unsigned char* p = (const unsigned char*)src; p && *p && length + 1 < outCap; p++) {
        unsigned char c = *p;
        if (c >= 0x80 || isalnum(c)) {
            if (pendingSpace && length > 0 && length + 1 < outCap) out[length++] = ' ';
            pendingSpace = false;
            out[length++] = (c < 0x80) ? (char)tolower(c) : (char)c;
        } else {
            pendingSpace = true;
        }
    }
    out[length] = '\0';
}

static bool is_valid_synced_lrc(const char* lrc, int targetDuration) {
    if (!lrc || !lrc[0]) return false;
    int timedTags = 0, lyricLines = 0;
    float maxTimestamp = 0.0f;
    const char* p = lrc;
    while (*p) {
        char line[1024];
        size_t length = 0;
        while (p[length] && p[length] != '\n' && p[length] != '\r') length++;
        size_t copyLength = (length < sizeof(line) - 1) ? length : sizeof(line) - 1;
        memcpy(line, p, copyLength);
        line[copyLength] = '\0';
        bool hasText = false;
        int tags = parse_lrc_line_3ds(line, NULL, 0, &hasText, &maxTimestamp);
        timedTags += tags;
        if (tags > 0 && hasText) lyricLines++;
        p += length;
        while (*p == '\n' || *p == '\r') p++;
    }
    return timedTags >= 2 && lyricLines >= 2 &&
           (targetDuration <= 0 || maxTimestamp <= (float)targetDuration + 15.0f);
}

static bool select_matching_synced_lrc(const char* json, const char* title, const char* artist,
                                       const char* album, int targetDuration,
                                       bool hasArtist, bool hasAlbum, char* outLrc, size_t outCap) {
    if (!json || !title || !outLrc || outCap < 16) return false;
    char targetTitle[512], targetArtist[512], targetAlbum[512];
    normalize_match_text(title, targetTitle, sizeof(targetTitle));
    normalize_match_text(artist, targetArtist, sizeof(targetArtist));
    normalize_match_text(album, targetAlbum, sizeof(targetAlbum));
    if (!targetTitle[0]) return false;

    const char* bestLyrics = NULL;
    const char* bestObjectEnd = NULL;
    int bestScore = -1;
    const char* end = json + strlen(json);
    const char* p = json;
    while (p < end) {
        if (*p == '"') {
            const char* after = skip_json_string(p, end);
            if (!after) break;
            p = after;
        } else if (*p == '{') {
            const char* objectEnd = skip_json_value(p, end);
            if (!objectEnd) break;

            char resultTitle[256], resultArtist[256], resultAlbum[256];
            char normTitle[512], normArtist[512], normAlbum[512];
            const char* lyricsValue = json_object_member(p, objectEnd, "syncedLyrics");
            bool metadataOk = json_get_string(p, objectEnd, "trackName", resultTitle, sizeof(resultTitle)) &&
                              json_get_string(p, objectEnd, "artistName", resultArtist, sizeof(resultArtist));
            if (metadataOk && lyricsValue && *lyricsValue == '"') {
                normalize_match_text(resultTitle, normTitle, sizeof(normTitle));
                normalize_match_text(resultArtist, normArtist, sizeof(normArtist));
                bool match = strcmp(targetTitle, normTitle) == 0;
                if (hasArtist) match = match && strcmp(targetArtist, normArtist) == 0;
                else match = match && hasAlbum;

                float resultDuration = 0.0f;
                bool hasResultDuration = json_get_number(p, objectEnd, "duration", &resultDuration);
                if (targetDuration > 0) {
                    match = match && hasResultDuration && resultDuration > 0.0f &&
                            fabsf(resultDuration - (float)targetDuration) <= 6.0f;
                }

                bool albumMatch = false;
                if (json_get_string(p, objectEnd, "albumName", resultAlbum, sizeof(resultAlbum))) {
                    normalize_match_text(resultAlbum, normAlbum, sizeof(normAlbum));
                    albumMatch = targetAlbum[0] && strcmp(targetAlbum, normAlbum) == 0;
                }
                if (!hasArtist) match = match && albumMatch;

                int score = 100;
                if (albumMatch) score += 20;
                if (hasResultDuration && targetDuration > 0) {
                    score += 6 - (int)fabsf(resultDuration - (float)targetDuration);
                }
                if (match && score > bestScore) {
                    bestScore = score;
                    bestLyrics = lyricsValue;
                    bestObjectEnd = objectEnd;
                }
            }
            p = objectEnd;
        } else {
            p++;
        }
    }

    if (!bestLyrics || !decode_json_string_value(bestLyrics, bestObjectEnd, outLrc, outCap)) return false;
    return is_valid_synced_lrc(outLrc, targetDuration);
}

static void set_lrc_status(const char* msg) {
    LightLock_Lock(&lyricsLock);
    snprintf(lyricsDebugStatus, sizeof(lyricsDebugStatus), "%s", msg ? msg : "");
    LightLock_Unlock(&lyricsLock);
}

static char* fetch_json_retry(const char* url, uint32_t gen, Result* outErr, u32* outHttp, int maxTries) {
    for (int t = 0; t < maxTries; t++) {
        if (isAppSuspended || !lyricsThreadRun) return NULL;
        if (gen != 0 && currentTrackGeneration != gen) return NULL;
        if (t > 0) svcSleepThread((s64)(600 + t * 400) * 1000 * 1000LL);
        char* r = grab_http_json(url, gen, outErr, outHttp);
        if (r) return r;
        if (*outErr == 0 && *outHttp != 0 && *outHttp != 200) break;
    }
    return NULL;
}

void fnf_lyrics_slave(void* arg) {
    (void)arg;
    char* lrcOut = (char*)malloc(64 * 1024);
    uint64_t failedCache[64] = {0};
    int failedWritePos = 0;

    while (lyricsThreadRun) {
        if (isAppSuspended) {
            svcSleepThread(200 * 1000 * 1000LL);
            continue;
        }
        tick_lastfm_bg();
        bool haveJob = false, deferJob = false;
        LyricsFetchJob job;

        LightLock_Lock(&lyricsLock);
        if (hasPendingLyricsJob) {
            if ((osGetTime() - pendingLyricsJob.enqueueTimeMs) < 1800ULL) {
                deferJob = true;
            } else {
                job = pendingLyricsJob;
                hasPendingLyricsJob = false;
                haveJob = true;
            }
        }
        LightLock_Unlock(&lyricsLock);

        if (!haveJob) {
            svcSleepThread(deferJob ? (200 * 1000 * 1000LL) : (250 * 1000 * 1000LL));
            continue;
        }

        if (!lrcOut || !hasAcService || !hasHttpcService || !lyricsEnabled) {
            set_lrc_status(!hasHttpcService ? "NO HTTPC" : "");
            continue;
        }
        if (job.generation != currentTrackGeneration) continue;
        if (has_local_lrc(job.songPath)) { set_lrc_status("LOCAL"); continue; }

        uint64_t pathHash = hash_path_fnv64(job.songPath);
        bool alreadyFailed = false;
        for (int fc = 0; fc < 64; fc++) {
            if (failedCache[fc] == pathHash) { alreadyFailed = true; break; }
        }
        if (alreadyFailed) continue;

        char cleanTitle[256];
        clean_search_title(job.title, cleanTitle, sizeof(cleanTitle));
        if (is_nothingburger_title(cleanTitle)) { set_lrc_status("INST"); continue; }

        u32 wifiStatus = 0;
        if (R_SUCCEEDED(ACU_GetStatus(&wifiStatus)) && wifiStatus != 3) {
            set_lrc_status("NO WIFI");
            continue;
        }

        set_lrc_status("...");

        char encTitle[768], encArtist[768], encAlbum[768];
        encode_url_str(cleanTitle, encTitle, sizeof(encTitle));

        bool hasArtist = !is_placeholder_artist_3ds(job.artist);
        bool hasAlbum  = !is_placeholder_album_3ds(job.album);
        if (hasArtist) encode_url_str(job.artist, encArtist, sizeof(encArtist));
        if (hasAlbum)  encode_url_str(job.album, encAlbum, sizeof(encAlbum));

        bool found = false;
        char url[3072];
        Result lastNetErr = 0;
        u32 lastHttpCode = 0;

        if (job.generation == currentTrackGeneration) {
            if (hasArtist && hasAlbum) {
                snprintf(url, sizeof(url), "%s/?artist=%s&track=%s&album=%s",
                         LRCLIB_WORKER_BASE, encArtist, encTitle, encAlbum);
            } else if (hasArtist) {
                snprintf(url, sizeof(url), "%s/?artist=%s&track=%s",
                         LRCLIB_WORKER_BASE, encArtist, encTitle);
            } else {
                snprintf(url, sizeof(url), "%s/?track=%s", LRCLIB_WORKER_BASE, encTitle);
            }

            char* lJson = fetch_json_retry(url, job.generation, &lastNetErr, &lastHttpCode, 3);
            if (lJson) {
                found = select_matching_synced_lrc(lJson, cleanTitle, job.artist, job.album,
                                                   job.durationSec, hasArtist, hasAlbum,
                                                   lrcOut, 64 * 1024);
                free(lJson);
            }
        }

        if (found && job.generation == currentTrackGeneration && !has_local_lrc(job.songPath)) {
            make_app_dirs();
            char lrcPath[1024];
            make_lrc_path(job.songPath, lrcPath, sizeof(lrcPath));
            FILE* f = fopen(lrcPath, "w");
            if (f) {
                fwrite(lrcOut, 1, strlen(lrcOut), f);
                fclose(f);
                set_lrc_status("OK");
            } else {
                set_lrc_status("SD ERR");
            }
            LightLock_Lock(&lyricsLock);
            if (job.generation == currentTrackGeneration) downloadedLrcReady = true;
            LightLock_Unlock(&lyricsLock);
        } else if (!found && job.generation == currentTrackGeneration) {
            if (lastNetErr == 0 && (lastHttpCode == 0 || lastHttpCode == 200 || lastHttpCode == 404) && !has_local_lrc(job.songPath)) {
                make_app_dirs();
                char lrcPath[1024];
                make_lrc_path(job.songPath, lrcPath, sizeof(lrcPath));
                FILE* ef = fopen(lrcPath, "w");
                if (ef) fclose(ef);
                set_lrc_status("NONE");
            } else {
                char msg[24];
                if (lastNetErr != 0) snprintf(msg, sizeof(msg), "ERR %08lX", (unsigned long)lastNetErr);
                else if (lastHttpCode != 0 && lastHttpCode != 200) snprintf(msg, sizeof(msg), "HTTP %lu", (unsigned long)lastHttpCode);
                else snprintf(msg, sizeof(msg), "NO LRC");
                set_lrc_status(msg);
            }
            failedCache[failedWritePos] = pathHash;
            failedWritePos = (failedWritePos + 1) % 64;
        }
    }
    free(lrcOut);
    threadExit(0);
}
