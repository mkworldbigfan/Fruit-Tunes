#include "app_state.h"
#include "dr_flac.h"
#include <ctype.h>

//carpetazz!!
static bool is_audio_file_name(const char* n) {
    return has_extension(n, ".mp3") || has_extension(n, ".wav") ||
           has_extension(n, ".flac") || has_extension(n, ".ogg") ||
           has_extension(n, ".opus") || has_extension(n, ".m4a") ||
           has_extension(n, ".aac");
}

static bool is_playlist_file_name(const char* n) {
    return has_extension(n, ".m3u") || has_extension(n, ".m3u8");
}

static bool is_photo_file_name(const char* n) {
    return has_extension(n, ".jpg") || has_extension(n, ".jpeg") || has_extension(n, ".png");
}

const char* path_basename(const char* name) {
    if (!name) return "";
    const char* s = strrchr(name, '/');
    return (s && s[1] != '\0') ? (s + 1) : name;
}

void join_path(char* out, size_t outSz, const char* dir, const char* name) {
    if (name && strncmp(name, "sdmc:/", 6) == 0) {
        snprintf(out, outSz, "%s", name);
        return;
    }
    size_t n = strlen(dir);
    if (n > 0 && dir[n - 1] == '/') snprintf(out, outSz, "%s%s", dir, name);
    else snprintf(out, outSz, "%s/%s", dir, name);
}

static void extract_parent_dir(const char* fullPath, char* outDir, size_t outSz) {
    if (!outDir || outSz == 0) return;
    if (fullPath != outDir) {
        snprintf(outDir, outSz, "%.*s", (int)(outSz - 1), fullPath ? fullPath : "");
    }
    char* ls = strrchr(outDir, '/');
    if (ls && ls > outDir + 5) *ls = '\0';
    else snprintf(outDir, outSz, "sdmc:/");
}

static void clean_dir_path(char* path) {
    if (!path) return;
    size_t len = strlen(path);
    while (len > 6 && path[len - 1] == '/') path[--len] = '\0';
    if (strcmp(path, "sdmc:") == 0 || path[0] == '\0') strcpy(path, "sdmc:/");
}

static bool is_entry_dir(const char* dirPath, const struct dirent* ent) {
    if (ent->d_type == DT_DIR) return true;
    if (ent->d_type != DT_UNKNOWN) return false;
    char fullPath[1280];
    join_path(fullPath, sizeof(fullPath), dirPath, ent->d_name);
    struct stat st;
    return (stat(fullPath, &st) == 0 && S_ISDIR(st.st_mode));
}

void filter_da_files(void) {
    if (!allFileList || !fileList) return;
    char prevName[256] = "";
    if (selectedFile >= 0 && selectedFile < fileCount) {
        snprintf(prevName, sizeof(prevName), "%s", fileList[selectedFile].name);
    }

    fileCount = 0;
    for (int i = 0; i < allFileCount && fileCount < MAX_FILES; i++) {
        if (strcmp(allFileList[i].name, "..") == 0 ||
            searchFilter[0] == '\0' ||
            str_has_nocase(path_basename(allFileList[i].name), searchFilter)) {
            fileList[fileCount++] = allFileList[i];
        }
    }

    selectedFile = 0;
    scrollOffset = 0;
    if (prevName[0] != '\0') {
        for (int i = 0; i < fileCount; i++) {
            if (strcmp(fileList[i].name, prevName) == 0) { selectedFile = i; break; }
        }
    }
    if (selectedFile >= CFG_LIST_VISIBLE_ROWS) {
        scrollOffset = selectedFile - CFG_LIST_VISIBLE_ROWS + 1;
    }
}

static int cmp_natural_str(const char* aStr, const char* bStr) {
    const unsigned char* s1 = (const unsigned char*)aStr;
    const unsigned char* s2 = (const unsigned char*)bStr;

    bool d1 = (s1[0] >= '0' && s1[0] <= '9');
    bool d2 = (s2[0] >= '0' && s2[0] <= '9');
    if (d1 != d2) return d1 ? -1 : 1;

    const unsigned char* p1 = s1;
    const unsigned char* p2 = s2;
    while (*p1 && *p2) {
        if ((*p1 >= '0' && *p1 <= '9') && (*p2 >= '0' && *p2 <= '9')) {
            const unsigned char* z1 = p1;
            const unsigned char* z2 = p2;
            while (*p1 == '0') p1++;
            while (*p2 == '0') p2++;
            const unsigned char* n1 = p1;
            const unsigned char* n2 = p2;
            while (*p1 >= '0' && *p1 <= '9') p1++;
            while (*p2 >= '0' && *p2 <= '9') p2++;
            size_t len1 = (size_t)(p1 - n1), len2 = (size_t)(p2 - n2);
            if (len1 != len2) return (len1 < len2) ? -1 : 1;
            for (size_t i = 0; i < len1; i++) {
                if (n1[i] != n2[i]) return (n1[i] < n2[i]) ? -1 : 1;
            }
            size_t full1 = (size_t)(p1 - z1), full2 = (size_t)(p2 - z2);
            if (full1 != full2) return (full1 < full2) ? -1 : 1;
        } else {
            unsigned char c1 = *p1++, c2 = *p2++;
            if (c1 >= 'A' && c1 <= 'Z') c1 = (unsigned char)(c1 + 32);
            if (c2 >= 'A' && c2 <= 'Z') c2 = (unsigned char)(c2 + 32);
            if (c1 != c2) return (c1 < c2) ? -1 : 1;
        }
    }
    if (*p1 != *p2) return (*p1 < *p2) ? -1 : 1;
    return strcmp((const char*)s1, (const char*)s2);
}

static int cmp_entry_asc(const void* a, const void* b) {
    return cmp_natural_str(path_basename(((const FileEntry*)a)->name),
                           path_basename(((const FileEntry*)b)->name));
}

static int cmp_entry_desc(const void* a, const void* b) {
    return -cmp_entry_asc(a, b);
}

static int cmp_bucket_then_name(const void* a, const void* b) {
    const FileEntry* ea = (const FileEntry*)a;
    const FileEntry* eb = (const FileEntry*)b;
    int ra = ea->is_dir ? (strcmp(ea->name, "..") == 0 ? 0 : 1) : (ea->is_playlist ? 2 : 3);
    int rb = eb->is_dir ? (strcmp(eb->name, "..") == 0 ? 0 : 1) : (eb->is_playlist ? 2 : 3);
    if (ra != rb) return (ra < rb) ? -1 : 1;
    return cmp_entry_asc(a, b);
}

typedef struct {
    FileEntry entry;
    char key[64];
} SortTagRow;

#define TAG_CACHE_SLOTS 4096
#define TAG_CACHE_MASK  (TAG_CACHE_SLOTS - 1)
#define TAG_CACHE_MAGIC 0x4652544Eu

typedef struct {
    uint64_t hash;
    char artist[64];
    char album[64];
} TagCacheSlot;

static TagCacheSlot* tagCacheTable = NULL;
static bool tagCacheLoaded = false;
static bool tagCacheDirty = false;

static void load_tag_cache_once(void) {
    if (tagCacheLoaded) return;
    tagCacheLoaded = true;
    tagCacheTable = (TagCacheSlot*)calloc(TAG_CACHE_SLOTS, sizeof(TagCacheSlot));
    if (!tagCacheTable) return;
    FILE* f = fopen(TAG_CACHE_PATH, "rb");
    if (!f) return;
    uint32_t magic = 0, count = 0;
    if (fread(&magic, sizeof(uint32_t), 1, f) == 1 &&
        fread(&count, sizeof(uint32_t), 1, f) == 1 &&
        magic == TAG_CACHE_MAGIC && count <= TAG_CACHE_SLOTS) {
        TagCacheSlot tmp;
        for (uint32_t i = 0; i < count; i++) {
            if (fread(&tmp, sizeof(TagCacheSlot), 1, f) != 1) break;
            if (tmp.hash == 0) continue;
            uint32_t pos = (uint32_t)(tmp.hash & TAG_CACHE_MASK);
            for (uint32_t p = 0; p < TAG_CACHE_SLOTS; p++) {
                uint32_t idx = (pos + p) & TAG_CACHE_MASK;
                if (tagCacheTable[idx].hash == 0 || tagCacheTable[idx].hash == tmp.hash) {
                    tagCacheTable[idx] = tmp;
                    break;
                }
            }
        }
    }
    fclose(f);
}

static bool find_tag_cache(uint64_t h, char* outArtist, size_t aSz, char* outAlbum, size_t alSz) {
    if (!tagCacheTable || h == 0) return false;
    uint32_t pos = (uint32_t)(h & TAG_CACHE_MASK);
    for (uint32_t p = 0; p < TAG_CACHE_SLOTS; p++) {
        uint32_t idx = (pos + p) & TAG_CACHE_MASK;
        if (tagCacheTable[idx].hash == 0) return false;
        if (tagCacheTable[idx].hash == h) {
            if (outArtist && aSz > 0) snprintf(outArtist, aSz, "%s", tagCacheTable[idx].artist);
            if (outAlbum && alSz > 0) snprintf(outAlbum, alSz, "%s", tagCacheTable[idx].album);
            return true;
        }
    }
    return false;
}

static void put_tag_cache(uint64_t h, const char* artist, const char* album) {
    if (!tagCacheTable || h == 0) return;
    uint32_t pos = (uint32_t)(h & TAG_CACHE_MASK);
    for (uint32_t p = 0; p < TAG_CACHE_SLOTS; p++) {
        uint32_t idx = (pos + p) & TAG_CACHE_MASK;
        if (tagCacheTable[idx].hash == 0 || tagCacheTable[idx].hash == h) {
            tagCacheTable[idx].hash = h;
            snprintf(tagCacheTable[idx].artist, sizeof(tagCacheTable[idx].artist), "%.*s", 63, artist ? artist : "");
            snprintf(tagCacheTable[idx].album, sizeof(tagCacheTable[idx].album), "%.*s", 63, album ? album : "");
            tagCacheDirty = true;
            return;
        }
    }
}

static void flush_tag_cache(void) {
    if (!tagCacheTable || !tagCacheDirty) return;
    make_app_dirs();
    FILE* f = fopen(TAG_CACHE_PATH, "wb");
    if (!f) return;
    uint32_t magic = TAG_CACHE_MAGIC, count = 0;
    for (uint32_t i = 0; i < TAG_CACHE_SLOTS; i++) if (tagCacheTable[i].hash != 0) count++;
    fwrite(&magic, sizeof(uint32_t), 1, f);
    fwrite(&count, sizeof(uint32_t), 1, f);
    for (uint32_t i = 0; i < TAG_CACHE_SLOTS; i++) {
        if (tagCacheTable[i].hash != 0) fwrite(&tagCacheTable[i], sizeof(TagCacheSlot), 1, f);
    }
    fclose(f);
    tagCacheDirty = false;
}

static int cmp_tag_rows(const void* a, const void* b) {
    const SortTagRow* ra = (const SortTagRow*)a;
    const SortTagRow* rb = (const SortTagRow*)b;
    bool ea = (ra->key[0] == '\0'), eb = (rb->key[0] == '\0');
    if (ea != eb) return ea ? 1 : -1;
    int c = cmp_natural_str(ra->key, rb->key);
    return (c != 0) ? c : cmp_natural_str(path_basename(ra->entry.name), path_basename(rb->entry.name));
}

static void shuffle_entry_range(FileEntry* list, int count) {
    srand((unsigned int)(osGetTime() ^ (u64)rand()));
    for (int i = count - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        FileEntry tmp = list[i];
        list[i] = list[j];
        list[j] = tmp;
    }
}

static void sort_browser_list(void) {
    if (!allFileList || allFileCount <= 1) return;

    int startIdx = (allFileList[0].is_dir && strcmp(allFileList[0].name, "..") == 0) ? 1 : 0;
    int audioStart = startIdx;
    while (audioStart < allFileCount && (allFileList[audioStart].is_dir || allFileList[audioStart].is_playlist)) {
        audioStart++;
    }

    if (audioStart - startIdx > 1) {
        qsort(&allFileList[startIdx], (size_t)(audioStart - startIdx), sizeof(FileEntry),
              (fileSortMode == 1) ? cmp_entry_desc : cmp_entry_asc);
    }

    int audioCount = allFileCount - audioStart;
    if (audioCount <= 1) return;

    if (fileSortMode == 0) {
        qsort(&allFileList[audioStart], (size_t)audioCount, sizeof(FileEntry), cmp_entry_asc);
    } else if (fileSortMode == 1) {
        qsort(&allFileList[audioStart], (size_t)audioCount, sizeof(FileEntry), cmp_entry_desc);
    } else if (fileSortMode == 2 || fileSortMode == 3) {
        SortTagRow* rows = (SortTagRow*)malloc((size_t)audioCount * sizeof(SortTagRow));
        if (!rows) return;
        load_tag_cache_once();
        int misses = 0;
        for (int i = 0; i < audioCount; i++) {
            rows[i].entry = allFileList[audioStart + i];
            rows[i].key[0] = '\0';
            char fp[1280];
            join_path(fp, sizeof(fp), currentDir, rows[i].entry.name);
            uint64_t ph = hash_path_fnv64(fp);
            char aBuf[64] = "", alBuf[64] = "";
            if (!find_tag_cache(ph, aBuf, sizeof(aBuf), alBuf, sizeof(alBuf))) {
                char tBuf[64] = "";
                float tmpBpm = 0.0f;
                bool tmpHasBpm = false;
                grab_song_tags(fp, path_basename(rows[i].entry.name),
                               tBuf, sizeof(tBuf), aBuf, sizeof(aBuf), alBuf, sizeof(alBuf),
                               &tmpBpm, &tmpHasBpm);
                if (strcmp(aBuf, "3DS Music Library") == 0) aBuf[0] = '\0';
                put_tag_cache(ph, aBuf, alBuf);
                if ((++misses & 15) == 0) svcSleepThread(0);
            }
            const char* picked = (fileSortMode == 2) ? aBuf : alBuf;
            if (picked[0] != '\0') snprintf(rows[i].key, sizeof(rows[i].key), "%s", picked);
        }
        flush_tag_cache();
        qsort(rows, (size_t)audioCount, sizeof(SortTagRow), cmp_tag_rows);
        for (int i = 0; i < audioCount; i++) allFileList[audioStart + i] = rows[i].entry;
        free(rows);
    } else if (fileSortMode == 4) {
        shuffle_entry_range(&allFileList[audioStart], audioCount);
    }
}

static int playSourceTab = -1;
static int playSourceSort = -1;
static bool playSourceInPlaylist = false;
static char playSourcePlaylistPath[1024] = "";
static int prevNonShuffleSort = 0;

static bool browser_matches_queue(void) {
    if (playCount <= 0 || playSourceTab != filesTab || playSourceSort != fileSortMode ||
        playSourceInPlaylist != inPlaylistView) return false;
    if (inPlaylistView) return strcmp(playSourcePlaylistPath, activePlaylistPath) == 0;
    if (filesTab == 0) return strcmp(currentDir, playDir) == 0;
    return true;
}

static void resync_queue_after_sort(bool forceShuffle) {
    if (!playList || playCount <= 0) return;

    bool syncedFromBrowser = false;
    if (currentTrackPath[0] != '\0' && allFileList) {
        for (int i = 0; i < allFileCount; i++) {
            if (allFileList[i].is_dir || allFileList[i].is_playlist) continue;
            char fp[1280];
            join_path(fp, sizeof(fp), currentDir, allFileList[i].name);
            if (strcmp(fp, currentTrackPath) == 0) {
                int newIdx = -1;
                sync_play_queue(allFileList[i].name, &newIdx);
                if (newIdx >= 0) { playingFileIdx = newIdx; refresh_the_3_covers(); }
                syncedFromBrowser = true;
                break;
            }
        }
    }

    if (!syncedFromBrowser && playCount > 1) {
        char playingName[256] = "";
        if (playingFileIdx >= 0 && playingFileIdx < playCount) {
            snprintf(playingName, sizeof(playingName), "%s", playList[playingFileIdx].name);
        }
        if (forceShuffle) shuffle_entry_range(playList, playCount);
        else qsort(playList, (size_t)playCount, sizeof(FileEntry), (fileSortMode == 1) ? cmp_entry_desc : cmp_entry_asc);

        if (playingName[0] != '\0') {
            for (int i = 0; i < playCount; i++) {
                if (strcmp(playList[i].name, playingName) == 0) { playingFileIdx = i; break; }
            }
        }
        playSourceSort = fileSortMode;
        for (int s = 0; s < 4; s++) if (s != slotCurrent) slotSongIdx[s] = -1;
        peekNext2SongIdx = peekPrev2SongIdx = -1;
        refresh_the_3_covers();
    }
}

void toggle_shuffle_mode(bool enable) {
    if (enable) {
        if (fileSortMode != 4) prevNonShuffleSort = fileSortMode;
        shuffleEnabled = true;
        fileSortMode = 4;
        sort_browser_list();
        filter_da_files();
        resync_queue_after_sort(true);
    } else {
        shuffleEnabled = false;
        fileSortMode = (prevNonShuffleSort >= 0 && prevNonShuffleSort < 4) ? prevNonShuffleSort : 0;
        if (filesTab == 3 && !inPlaylistView && fileSortMode == 0) {
            open_files_tab(3);
        } else {
            sort_browser_list();
            filter_da_files();
        }
        resync_queue_after_sort(false);
    }
    nuke_files_preview_cache();
}

void next_sort_mode(void) {
    int nextMode = (fileSortMode + 1) % 5;
    if (nextMode == 4) {
        toggle_shuffle_mode(true);
    } else {
        shuffleEnabled = false;
        fileSortMode = nextMode;
        prevNonShuffleSort = nextMode;
        if (filesTab == 3 && !inPlaylistView && fileSortMode == 0) {
            open_files_tab(3);
        } else {
            sort_browser_list();
            filter_da_files();
        }
        resync_queue_after_sort(false);
        nuke_files_preview_cache();
    }
    static const char* const modeNames[5] = {
        "Sort: Name A-Z", "Sort: Name Z-A", "Sort: Artist", "Sort: Album", "Sort: Shuffle"
    };
    snprintf(pairNoticeText, sizeof(pairNoticeText), "%s", modeNames[fileSortMode]);
    pairNoticeTimer = 1.6f;
}

static char (*favCache)[256] = NULL;
static uint64_t* favHashes = NULL;
static int favCacheCap = 0, favCacheCount = 0;
static bool favCacheLoaded = false;

static bool grow_fav_cache(int need) {
    if (need <= favCacheCap) return true;
    int newCap = (favCacheCap > 0) ? (favCacheCap * 2) : 64;
    while (newCap < need) newCap *= 2;
    if (newCap > MAX_FILES) newCap = MAX_FILES;
    if (newCap < need) return false;
    char (*newPaths)[256] = (char (*)[256])realloc(favCache, (size_t)newCap * 256);
    if (!newPaths) return false;
    favCache = newPaths;
    uint64_t* newHashes = (uint64_t*)realloc(favHashes, (size_t)newCap * sizeof(uint64_t));
    if (!newHashes) return false;
    favHashes = newHashes;
    favCacheCap = newCap;
    return true;
}

static void load_favs_once(void) {
    if (favCacheLoaded) return;
    favCacheLoaded = true;
    favCacheCount = 0;
    FILE* f = fopen(FAVS_M3U_PATH, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f) && favCacheCount < MAX_FILES) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        char* p = line;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
        if (p[0] == '\0' || p[0] == '#' || !grow_fav_cache(favCacheCount + 1)) continue;
        snprintf(favCache[favCacheCount], 256, "%.*s", 255, p);
        favHashes[favCacheCount] = hash_path_fnv64(favCache[favCacheCount]);
        favCacheCount++;
    }
    fclose(f);
}

static void save_favs_file(void) {
    make_app_dirs();
    FILE* f = fopen(FAVS_M3U_PATH, "w");
    if (!f) return;
    fprintf(f, "#EXTM3U\n");
    for (int i = 0; i < favCacheCount; i++) fprintf(f, "%s\n", favCache[i]);
    fclose(f);
}

bool is_song_fav(const char* fullPath) {
    if (!fullPath || fullPath[0] == '\0') return false;
    load_favs_once();
    uint64_t h = hash_path_fnv64(fullPath);
    for (int i = 0; i < favCacheCount; i++) {
        if (favHashes[i] == h && strcmp(favCache[i], fullPath) == 0) return true;
    }
    return false;
}

bool flip_song_fav(const char* fullPath) {
    if (!fullPath || fullPath[0] == '\0') return false;
    load_favs_once();
    uint64_t h = hash_path_fnv64(fullPath);
    for (int i = 0; i < favCacheCount; i++) {
        if (favHashes[i] == h && strcmp(favCache[i], fullPath) == 0) {
            for (int j = i; j < favCacheCount - 1; j++) {
                memmove(favCache[j], favCache[j + 1], 256);
                favHashes[j] = favHashes[j + 1];
            }
            favCacheCount--;
            save_favs_file();
            return false;
        }
    }
    if (favCacheCount < MAX_FILES && grow_fav_cache(favCacheCount + 1)) {
        snprintf(favCache[favCacheCount], 256, "%.*s", 255, fullPath);
        favHashes[favCacheCount] = h;
        favCacheCount++;
        save_favs_file();
    }
    return true;
}

void nuke_filezz_caches(void) {
    if (tagCacheTable) { flush_tag_cache(); free(tagCacheTable); tagCacheTable = NULL; }
    tagCacheLoaded = false;
    free(favCache); favCache = NULL;
    free(favHashes); favHashes = NULL;
    favCacheCap = favCacheCount = 0;
    favCacheLoaded = false;
}

static char recentCache[MAX_RECENT_SONGS][256];
static int recentCacheCount = 0;
static bool recentCacheLoaded = false;

static void load_recent_once(void) {
    if (recentCacheLoaded) return;
    recentCacheLoaded = true;
    recentCacheCount = 0;
    FILE* f = fopen(RECENT_TXT_PATH, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f) && recentCacheCount < MAX_RECENT_SONGS) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (line[0] == '\0') continue;
        snprintf(recentCache[recentCacheCount++], 256, "%.*s", 255, line);
    }
    fclose(f);
}

void log_recent_song(const char* fullPath) {
    if (!fullPath || fullPath[0] == '\0') return;
    load_recent_once();
    int existing = -1;
    for (int i = 0; i < recentCacheCount; i++) {
        if (strcmp(recentCache[i], fullPath) == 0) { existing = i; break; }
    }
    if (existing == 0) return;

    int moveFrom = (existing > 0) ? existing
                 : ((recentCacheCount < MAX_RECENT_SONGS) ? recentCacheCount : (MAX_RECENT_SONGS - 1));
    for (int i = moveFrom; i > 0; i--) {
        snprintf(recentCache[i], sizeof(recentCache[i]), "%s", recentCache[i - 1]);
    }
    if (existing < 0 && recentCacheCount < MAX_RECENT_SONGS) recentCacheCount++;
    snprintf(recentCache[0], sizeof(recentCache[0]), "%.*s", 255, fullPath);

    make_app_dirs();
    FILE* f = fopen(RECENT_TXT_PATH, "w");
    if (!f) return;
    for (int i = 0; i < recentCacheCount; i++) fprintf(f, "%s\n", recentCache[i]);
    fclose(f);
}

static void resolve_m3u_path(const char* baseDir, const char* rawLine, char* out, size_t outSz) {
    char cleaned[512];
    size_t n = 0;
    for (size_t i = 0; rawLine[i] != '\0' && n + 1 < sizeof(cleaned); i++) {
        cleaned[n++] = (rawLine[i] == '\\') ? '/' : rawLine[i];
    }
    cleaned[n] = '\0';

    char combined[1024];
    if (strncmp(cleaned, "sdmc:/", 6) == 0) snprintf(combined, sizeof(combined), "%s", cleaned);
    else if (cleaned[0] == '/') snprintf(combined, sizeof(combined), "sdmc:%s", cleaned);
    else join_path(combined, sizeof(combined), baseDir, cleaned);

    char* segs[32];
    int segCount = 0;
    char* p = (strncmp(combined, "sdmc:/", 6) == 0) ? (combined + 6) : combined;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char* start = p;
        while (*p && *p != '/') p++;
        if (*p == '/') *p++ = '\0';
        if (strcmp(start, ".") == 0) continue;
        if (strcmp(start, "..") == 0) { if (segCount > 0) segCount--; }
        else if (segCount < 32) segs[segCount++] = start;
    }

    size_t pos = (size_t)snprintf(out, outSz, "sdmc:/");
    for (int i = 0; i < segCount && pos + 2 < outSz; i++) {
        if (i > 0) out[pos++] = '/';
        size_t slen = strlen(segs[i]);
        if (pos + slen >= outSz) slen = outSz - pos - 1;
        memcpy(out + pos, segs[i], slen);
        pos += slen;
        out[pos] = '\0';
    }
}

static void push_file_entry(const char* name, bool isDir, bool isPl) {
    if (!allFileList || allFileCount >= MAX_FILES) return;
    snprintf(allFileList[allFileCount].name, sizeof(allFileList[allFileCount].name), "%.*s", 255, name);
    allFileList[allFileCount].is_dir = isDir;
    allFileList[allFileCount].is_playlist = isPl;
    allFileCount++;
}

void open_m3u_list(const char* m3uPath) {
    allFileCount = fileCount = selectedFile = scrollOffset = 0;
    searchFilter[0] = '\0';
    inPlaylistView = true;
    snprintf(activePlaylistPath, sizeof(activePlaylistPath), "%.*s", (int)(sizeof(activePlaylistPath) - 1), m3uPath);
    push_file_entry("..", true, false);

    char baseDir[1024];
    extract_parent_dir(m3uPath, baseDir, sizeof(baseDir));

    FILE* f = fopen(m3uPath, "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f) && allFileCount < MAX_FILES) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) {
                line[--len] = '\0';
            }
            char* p = line;
            if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
            while (*p == ' ' || *p == '\t') p++;
            if (p[0] == '\0' || p[0] == '#') continue;

            char resolved[1024];
            resolve_m3u_path(baseDir, p, resolved, sizeof(resolved));
            if (is_audio_file_name(resolved)) push_file_entry(resolved, false, false);
        }
        fclose(f);
    }

    if (fileSortMode != 0) sort_browser_list();
    filter_da_files();
}

static void add_playlists_from_dir(const char* dirPath) {
    if (!allFileList) return;
    DIR* d = opendir(dirPath);
    if (!d) return;
    struct dirent* ent;
    while (allFileCount < MAX_FILES && (ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (!is_playlist_file_name(ent->d_name) || is_entry_dir(dirPath, ent)) continue;

        char full[512];
        join_path(full, sizeof(full), dirPath, ent->d_name);
        bool dup = false;
        for (int i = 0; i < allFileCount; i++) {
            if (strcmp(allFileList[i].name, full) == 0) { dup = true; break; }
        }
        if (!dup) push_file_entry(full, false, true);
    }
    closedir(d);
}

void open_files_tab(int tab) {
    filesTab = tab;
    inPlaylistView = false;
    activePlaylistPath[0] = '\0';
    if (tab == 0) { open_dir_list(currentDir); return; }

    allFileCount = fileCount = selectedFile = scrollOffset = 0;
    searchFilter[0] = '\0';
    if (!allFileList) return;

    if (tab == 1) {
        add_playlists_from_dir("sdmc:/music");
        add_playlists_from_dir("sdmc:/music/playlists");
        add_playlists_from_dir(PLAYLISTS_DIR);
        if (strcmp(currentDir, "sdmc:/music") != 0) add_playlists_from_dir(currentDir);
        sort_browser_list();
    } else if (tab == 2) {
        load_favs_once();
        for (int i = 0; i < favCacheCount; i++) push_file_entry(favCache[i], false, false);
        if (fileSortMode != 0) sort_browser_list();
    } else if (tab == 3) {
        load_recent_once();
        for (int i = 0; i < recentCacheCount; i++) {
            struct stat st;
            if (stat(recentCache[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
                push_file_entry(recentCache[i], false, false);
            }
        }
        if (fileSortMode != 0) sort_browser_list();
    }
    filter_da_files();
}

bool go_up_dir(void) {
    if (inPlaylistView) {
        inPlaylistView = false;
        activePlaylistPath[0] = '\0';
        open_files_tab(filesTab);
        return true;
    }
    if (filesTab != 0) return false;
    clean_dir_path(currentDir);
    if (strcmp(currentDir, "sdmc:/") == 0) return false;
    extract_parent_dir(currentDir, currentDir, sizeof(currentDir));
    open_dir_list(currentDir);
    return true;
}

//ok
void open_dir_list(const char* path) {
    allFileCount = fileCount = selectedFile = scrollOffset = 0;
    searchFilter[0] = '\0';
    inPlaylistView = false;
    activePlaylistPath[0] = '\0';
    if (!allFileList) return;

    if (path && path != currentDir) snprintf(currentDir, sizeof(currentDir), "%s", path);
    clean_dir_path(currentDir);

    DIR* probe = opendir(currentDir);
    while (!probe && strcmp(currentDir, "sdmc:/") != 0) {
        extract_parent_dir(currentDir, currentDir, sizeof(currentDir));
        probe = opendir(currentDir);
    }
    if (!probe) { filter_da_files(); return; }

    if (strcmp(currentDir, "sdmc:/") != 0) push_file_entry("..", true, false);

    //load folders first, then the audios
    struct dirent* ent;
    while (allFileCount < MAX_FILES && (ent = readdir(probe)) != NULL) {
        const char* name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        bool isDir = (ent->d_type == DT_DIR);
        if (!isDir && ent->d_type == DT_UNKNOWN && !is_audio_file_name(name) && !is_playlist_file_name(name)) {
            isDir = is_entry_dir(currentDir, ent);
        }
        if (isDir) push_file_entry(name, true, false);
        else if (is_playlist_file_name(name)) push_file_entry(name, false, true);
        else if (is_audio_file_name(name)) push_file_entry(name, false, false);
    }
    closedir(probe);

    if (allFileCount > 1) qsort(allFileList, (size_t)allFileCount, sizeof(FileEntry), cmp_bucket_then_name);
    if (fileSortMode != 0) sort_browser_list();
    filter_da_files();
}

static void copy_tag_val(const char* src, int len, char* dst, size_t dstSz) {
    if (!dst || dstSz == 0 || len <= 0) return;
    char raw[256], clean[256];
    int n = (len < (int)sizeof(raw) - 1) ? len : ((int)sizeof(raw) - 1);
    memcpy(raw, src, (size_t)n);
    raw[n] = '\0';
    nuke_weird_utf8_chars(raw, clean, sizeof(clean));
    if (clean[0] != '\0') snprintf(dst, dstSz, "%s", clean);
}

void apply_oggshit_kv(const char* comment, int len,
                      char* outTitle, size_t titleSz,
                      char* outArtist, size_t artistSz,
                      char* outAlbum, size_t albumSz,
                      float* outBpm, bool* outHasBpm) {
    if (!comment || len <= 0) return;
    if (len > 6 && strncasecmp(comment, "TITLE=", 6) == 0) {
        copy_tag_val(comment + 6, len - 6, outTitle, titleSz);
    } else if (len > 7 && strncasecmp(comment, "ARTIST=", 7) == 0) {
        copy_tag_val(comment + 7, len - 7, outArtist, artistSz);
    } else if (len > 6 && strncasecmp(comment, "ALBUM=", 6) == 0) {
        copy_tag_val(comment + 6, len - 6, outAlbum, albumSz);
    } else if (len > 4 && strncasecmp(comment, "BPM=", 4) == 0 && outBpm) {
        char raw[32];
        int n = (len - 4 < 31) ? (len - 4) : 31;
        memcpy(raw, comment + 4, (size_t)n);
        raw[n] = '\0';
        float b = (float)atof(raw);
        if (b >= 40.0f && b <= 240.0f) {
            *outBpm = b;
            if (outHasBpm) *outHasBpm = true;
        }
    }
}

void parse_oggshits_array(char** comments, const int* lengths, int count,
                          char* outTitle, size_t titleSz,
                          char* outArtist, size_t artistSz,
                          char* outAlbum, size_t albumSz,
                          float* outBpm, bool* outHasBpm) {
    if (!comments || count <= 0) return;
    for (int i = 0; i < count; i++) {
        if (!comments[i]) continue;
        int clen = (lengths && lengths[i] >= 0) ? lengths[i] : (int)strlen(comments[i]);
        apply_oggshit_kv(comments[i], clen, outTitle, titleSz, outArtist, artistSz, outAlbum, albumSz, outBpm, outHasBpm);
    }
}

void ihateflac_meta_shit(void* pUserData, drflac_metadata* pMetadata) {
    (void)pUserData;
    if (pMetadata->type != DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) return;
    drflac_vorbis_comment_iterator iter;
    drflac_init_vorbis_comment_iterator(&iter, pMetadata->data.vorbis_comment.commentCount, pMetadata->data.vorbis_comment.pComments);
    const char* comment;
    drflac_uint32 len;
    while ((comment = drflac_next_vorbis_comment(&iter, &len)) != NULL) {
        apply_oggshit_kv(comment, (int)len,
                         currentTrackTitle, sizeof(currentTrackTitle),
                         currentTrackArtist, sizeof(currentTrackArtist),
                         currentTrackAlbum, sizeof(currentTrackAlbum),
                         &detectedBPM, &hasTrackBpmTag);
    }
}

static void decode_id3_str(const uint8_t* data, uint32_t len, char* dst, size_t dstSize) {
    if (!data || len == 0 || !dst || dstSize == 0) {
        if (dst && dstSize > 0) dst[0] = '\0';
        return;
    }
    uint8_t enc = data[0];
    const uint8_t* p = data + 1;
    uint32_t rem = len - 1;
    char utf8Buf[512];
    size_t u = 0;

    if (enc == 0) {
        for (uint32_t i = 0; i < rem && u + 3 < sizeof(utf8Buf); i++) {
            uint8_t c = p[i];
            if (c == 0) break;
            if (c < 0x80) utf8Buf[u++] = (char)c;
            else { utf8Buf[u++] = (char)(0xC0 | (c >> 6)); utf8Buf[u++] = (char)(0x80 | (c & 0x3F)); }
        }
    } else if (enc == 1 || enc == 2) {
        bool isLE = false;
        uint32_t i = 0;
        if (rem >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) { isLE = true; i = 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { isLE = false; i = 2; }
        }
        while (i + 1 < rem && u + 4 < sizeof(utf8Buf)) {
            uint16_t cp = isLE ? ((uint16_t)p[i] | ((uint16_t)p[i + 1] << 8))
                               : (((uint16_t)p[i] << 8) | (uint16_t)p[i + 1]);
            i += 2;
            if (cp == 0) break;
            if (cp >= 0xD800 && cp <= 0xDFFF) continue;
            if (cp < 0x80) utf8Buf[u++] = (char)cp;
            else if (cp < 0x800) {
                utf8Buf[u++] = (char)(0xC0 | (cp >> 6));
                utf8Buf[u++] = (char)(0x80 | (cp & 0x3F));
            } else {
                utf8Buf[u++] = (char)(0xE0 | (cp >> 12));
                utf8Buf[u++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                utf8Buf[u++] = (char)(0x80 | (cp & 0x3F));
            }
        }
    } else {
        for (uint32_t i = 0; i < rem && u + 1 < sizeof(utf8Buf); i++) {
            if (p[i] == 0) break;
            utf8Buf[u++] = (char)p[i];
        }
    }
    utf8Buf[u] = '\0';
    nuke_weird_utf8_chars(utf8Buf, dst, dstSize);
}

void parse_mp3_id3v2_meta_into(FILE* f,
                               char* outTitle, size_t titleSz,
                               char* outArtist, size_t artistSz,
                               char* outAlbum, size_t albumSz,
                               float* outBpm, bool* outHasBpm,
                               long* outAudioOffset, float* outTlenSec) {
    long offset = 0;
    float tlenSec = 0.0f;
    fseek(f, 0, SEEK_SET);

    for (int tagPass = 0; tagPass < 4; tagPass++) {
        uint8_t id3Hdr[10];
        if (fread(id3Hdr, 1, 10, f) != 10 || memcmp(id3Hdr, "ID3", 3) != 0) break;
        uint8_t ver = id3Hdr[3], flags = id3Hdr[5];
        uint32_t tagBodySize = ((uint32_t)(id3Hdr[6] & 0x7F) << 21) | ((uint32_t)(id3Hdr[7] & 0x7F) << 14) |
                               ((uint32_t)(id3Hdr[8] & 0x7F) << 7)  | (uint32_t)(id3Hdr[9] & 0x7F);
        long tagEnd = offset + 10 + (long)tagBodySize;

        if (flags & 0x40) {
            uint8_t extHdr[4];
            if (fread(extHdr, 1, 4, f) == 4) {
                uint32_t extSz = (ver == 4)
                    ? (((uint32_t)(extHdr[0]&0x7F)<<21)|((uint32_t)(extHdr[1]&0x7F)<<14)|((uint32_t)(extHdr[2]&0x7F)<<7)|(uint32_t)(extHdr[3]&0x7F))
                    : (((uint32_t)extHdr[0]<<24)|((uint32_t)extHdr[1]<<16)|((uint32_t)extHdr[2]<<8)|(uint32_t)extHdr[3]);
                long skip = (ver == 4) ? ((long)extSz - 4) : (long)extSz;
                if (skip > 0 && ftell(f) + skip < tagEnd) fseek(f, skip, SEEK_CUR);
            }
        }

        int hdrSz = (ver == 2) ? 6 : 10;
        while (ftell(f) + hdrSz <= tagEnd) {
            long curPos = ftell(f);
            uint8_t fh[10];
            if (fread(fh, 1, (size_t)hdrSz, f) != (size_t)hdrSz || fh[0] == 0) break;

            uint32_t fSize = (ver == 2)
                ? (((uint32_t)fh[3] << 16) | ((uint32_t)fh[4] << 8) | (uint32_t)fh[5])
                : ((ver == 4)
                    ? (((uint32_t)(fh[4]&0x7F)<<21)|((uint32_t)(fh[5]&0x7F)<<14)|((uint32_t)(fh[6]&0x7F)<<7)|(uint32_t)(fh[7]&0x7F))
                    : (((uint32_t)fh[4]<<24)|((uint32_t)fh[5]<<16)|((uint32_t)fh[6]<<8)|(uint32_t)fh[7]));
            if (fSize == 0 || curPos + hdrSz + (long)fSize > tagEnd) break;

            int kind = 0; // 1: title 2: artist 3: album 4: len 5: bpm, typed for the remember
            if (ver == 2) {
                if (memcmp(fh, "TT2", 3) == 0) kind = 1;
                else if (memcmp(fh, "TP1", 3) == 0) kind = 2;
                else if (memcmp(fh, "TAL", 3) == 0) kind = 3;
                else if (memcmp(fh, "TLE", 3) == 0) kind = 4;
                else if (memcmp(fh, "TBP", 3) == 0) kind = 5;
            } else {
                if (memcmp(fh, "TIT2", 4) == 0) kind = 1;
                else if (memcmp(fh, "TPE1", 4) == 0) kind = 2;
                else if (memcmp(fh, "TALB", 4) == 0) kind = 3;
                else if (memcmp(fh, "TLEN", 4) == 0) kind = 4;
                else if (memcmp(fh, "TBPM", 4) == 0) kind = 5;
            }

            if (kind != 0) {
                uint8_t buf[512];
                uint32_t rLen = (fSize < sizeof(buf)) ? fSize : (uint32_t)sizeof(buf);
                if (fread(buf, 1, rLen, f) == rLen) {
                    char cleanVal[256];
                    decode_id3_str(buf, rLen, cleanVal, sizeof(cleanVal));
                    if (cleanVal[0] != '\0') {
                        if (kind == 1 && outTitle && titleSz > 0) snprintf(outTitle, titleSz, "%s", cleanVal);
                        else if (kind == 2 && outArtist && artistSz > 0) snprintf(outArtist, artistSz, "%s", cleanVal);
                        else if (kind == 3 && outAlbum && albumSz > 0) snprintf(outAlbum, albumSz, "%s", cleanVal);
                        else if (kind == 4) { long ms = atol(cleanVal); if (ms > 500) tlenSec = (float)ms / 1000.0f; }
                        else if (kind == 5 && outBpm) {
                            float b = (float)atof(cleanVal);
                            if (b >= 40.0f && b <= 240.0f) { *outBpm = b; if (outHasBpm) *outHasBpm = true; }
                        }
                    }
                }
                if (fSize > rLen) fseek(f, (long)(fSize - rLen), SEEK_CUR);
            } else {
                fseek(f, (long)fSize, SEEK_CUR);
            }
        }

        offset = tagEnd + ((flags & 0x10) ? 10 : 0);
        fseek(f, offset, SEEK_SET);
    }

    if (outAudioOffset) *outAudioOffset = offset;
    if (outTlenSec) *outTlenSec = tlenSec;
}

typedef struct {
    char* outTitle;  size_t titleSz;
    char* outArtist; size_t artistSz;
    char* outAlbum;  size_t albumSz;
    float* outBpm;   bool* outHasBpm;
} OggMetaCtx;

static void on_ogg_meta_comment(const char* comment, int len, void* userData) {
    OggMetaCtx* ctx = (OggMetaCtx*)userData;
    if (!ctx) return;
    apply_oggshit_kv(comment, len, ctx->outTitle, ctx->titleSz, ctx->outArtist, ctx->artistSz,
                     ctx->outAlbum, ctx->albumSz, ctx->outBpm, ctx->outHasBpm);
}

void grab_song_tags(const char* filePath, const char* fileName,
                    char* outTitle, size_t titleSz,
                    char* outArtist, size_t artistSz,
                    char* outAlbum, size_t albumSz,
                    float* outBpm, bool* outHasBpm) {
    if (!filePath || !fileName) return;

    if (has_extension(fileName, ".mp3") || has_extension(fileName, ".aac")) {
        FILE* f = fopen(filePath, "rb");
        if (f) {
            parse_mp3_id3v2_meta_into(f, outTitle, titleSz, outArtist, artistSz, outAlbum, albumSz,
                                      outBpm, outHasBpm, NULL, NULL);
            fclose(f);
        }
    } else if (has_extension(fileName, ".flac")) {
        FILE* f = fopen(filePath, "rb");
        if (f) {
            uint8_t hdr[4];
            if (fread(hdr, 1, 4, f) == 4 && memcmp(hdr, "fLaC", 4) == 0) {
                bool isLast = false;
                while (!isLast && !feof(f)) {
                    uint8_t bHdr[4];
                    if (fread(bHdr, 1, 4, f) != 4) break;
                    isLast = (bHdr[0] & 0x80) != 0;
                    uint8_t bType = bHdr[0] & 0x7F;
                    uint32_t bLen = ((uint32_t)bHdr[1] << 16) | ((uint32_t)bHdr[2] << 8) | (uint32_t)bHdr[3];
                    if (bType == 4 && bLen >= 8 && bLen <= 64 * 1024) {
                        uint8_t* vcBuf = (uint8_t*)malloc(bLen);
                        if (vcBuf) {
                            if (fread(vcBuf, 1, bLen, f) == bLen) {
                                uint32_t vLen = (uint32_t)vcBuf[0] | ((uint32_t)vcBuf[1] << 8) | ((uint32_t)vcBuf[2] << 16) | ((uint32_t)vcBuf[3] << 24);
                                uint32_t pos = 4 + vLen;
                                if (pos + 4 <= bLen) {
                                    uint32_t cnt = (uint32_t)vcBuf[pos] | ((uint32_t)vcBuf[pos+1] << 8) | ((uint32_t)vcBuf[pos+2] << 16) | ((uint32_t)vcBuf[pos+3] << 24);
                                    pos += 4;
                                    for (uint32_t c = 0; c < cnt && pos + 4 <= bLen; c++) {
                                        uint32_t slen = (uint32_t)vcBuf[pos] | ((uint32_t)vcBuf[pos+1] << 8) | ((uint32_t)vcBuf[pos+2] << 16) | ((uint32_t)vcBuf[pos+3] << 24);
                                        pos += 4;
                                        if (slen > bLen - pos) break;
                                        apply_oggshit_kv((const char*)(vcBuf + pos), (int)slen,
                                                         outTitle, titleSz, outArtist, artistSz,
                                                         outAlbum, albumSz, outBpm, outHasBpm);
                                        pos += slen;
                                    }
                                }
                            }
                            free(vcBuf);
                        }
                        break;
                    }
                    fseek(f, (long)bLen, SEEK_CUR);
                }
            }
            fclose(f);
        }
    } else if (has_extension(fileName, ".ogg") || has_extension(fileName, ".opus")) {
        OggMetaCtx ctx = { outTitle, titleSz, outArtist, artistSz, outAlbum, albumSz, outBpm, outHasBpm };
        ogg_scan(filePath, 1024 * 1024, on_ogg_meta_comment, &ctx);
    } else if (has_extension(fileName, ".m4a") || has_extension(fileName, ".mp4")) {
        m4a_read_metadata(filePath, outTitle, titleSz, outArtist, artistSz, outAlbum, albumSz,
                          outBpm, outHasBpm, NULL, NULL);
    }
}

int find_next_song(int fromIdx, int step) {
    if (playCount <= 0) return -1;
    if (fromIdx < 0 || fromIdx >= playCount) fromIdx = 0;
    for (int k = 1; k <= playCount; k++) {
        int idx = (fromIdx + step * k) % playCount;
        if (idx < 0) idx += playCount;
        if (!playList[idx].is_dir) return idx;
    }
    return -1;
}

void sync_play_queue(const char* targetSongName, int* outPlayIdx) {
    playCount = 0;
    if (!allFileList || !playList) { if (outPlayIdx) *outPlayIdx = -1; return; }

    snprintf(playDir, sizeof(playDir), "%s", currentDir);
    playSourceTab = filesTab;
    playSourceSort = fileSortMode;
    playSourceInPlaylist = inPlaylistView;
    snprintf(playSourcePlaylistPath, sizeof(playSourcePlaylistPath), "%.*s", (int)(sizeof(playSourcePlaylistPath) - 1), activePlaylistPath);

    for (int i = 0; i < allFileCount && playCount < MAX_FILES; i++) {
        if (!allFileList[i].is_dir && !allFileList[i].is_playlist) {
            playList[playCount++] = allFileList[i];
        }
    }
    for (int s = 0; s < 4; s++) slotSongIdx[s] = -1;
    peekNext2SongIdx = peekPrev2SongIdx = -1;
    deferredNextCoverIdx = deferredPrevCoverIdx = deferredNext2CoverIdx = deferredPrev2CoverIdx = -1;

    int found = -1;
    if (targetSongName && targetSongName[0] != '\0') {
        for (int i = 0; i < playCount; i++) {
            if (strcmp(playList[i].name, targetSongName) == 0) { found = i; break; }
        }
    }
    if (outPlayIdx) *outPlayIdx = found;
}

void play_queue_idx(int idx, TransitionDir dir) {
    if (idx < 0 || idx >= playCount || playList[idx].is_dir || playList[idx].is_playlist) return;
    savedResumePos = 0.0f;

    if (browser_matches_queue()) {
        for (int i = 0; i < fileCount; i++) {
            if (!fileList[i].is_dir && !fileList[i].is_playlist && strcmp(fileList[i].name, playList[idx].name) == 0) {
                selectedFile = i;
                if (selectedFile < scrollOffset) scrollOffset = selectedFile;
                if (selectedFile >= scrollOffset + CFG_LIST_VISIBLE_ROWS) scrollOffset = selectedFile - (CFG_LIST_VISIBLE_ROWS - 1);
                if (scrollOffset < 0) scrollOffset = 0;
                break;
            }
        }
    }

    char fp[1280];
    join_path(fp, sizeof(fp), playDir, playList[idx].name);
    log_recent_song(fp);
    play_song_now(fp, path_basename(playList[idx].name), idx, dir);
}

void play_browser_row(int browserIdx) {
    if (browserIdx < 0 || browserIdx >= fileCount || fileList[browserIdx].is_dir || fileList[browserIdx].is_playlist) return;
    const char* name = fileList[browserIdx].name;

    if (browser_matches_queue()) {
        for (int i = 0; i < playCount; i++) {
            if (strcmp(playList[i].name, name) == 0) {
                TransitionDir pickDir = (playingFileIdx >= 0 && i < playingFileIdx) ? TRANS_PREV : TRANS_NEXT;
                play_queue_idx(i, pickDir);
                return;
            }
        }
    }

    int newIdx = -1;
    sync_play_queue(name, &newIdx);
    playingFileIdx = -1;
    if (newIdx >= 0) play_queue_idx(newIdx, TRANS_NONE);
}

typedef struct {
    const char* targetBase;
    const char* targetStem;
    const char* targetTitle;
    int bestScore;
    int visited;
    char bestDir[1024];
    char bestFile[256];
} TrackMatchCtx;

static void normalize_match_str_3ds(const char* src, char* dst, size_t dstSz) {
    if (!dst || dstSz == 0) return;
    dst[0] = '\0';
    if (!src) return;
    const char* p = src;
    while (*p == ' ' || *p == '\t') p++;
    const char* q = p;
    while (isdigit((unsigned char)*q)) q++;
    if (q > p && (*q == '.' || *q == '-' || *q == '_' || *q == ' ' || *q == ')')) {
        while (*q == '.' || *q == '-' || *q == '_' || *q == ' ' || *q == ')') q++;
        if (*q != '\0') p = q;
    }
    size_t d = 0;
    bool prevSpace = true;
    for (; *p != '\0' && d + 1 < dstSz; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c)) {
            dst[d++] = (char)tolower(c);
            prevSpace = false;
        } else if (!prevSpace) {
            dst[d++] = ' ';
            prevSpace = true;
        }
    }
    while (d > 0 && dst[d - 1] == ' ') d--;
    dst[d] = '\0';
}

static bool str_contains_sub_3ds(const char* hay, const char* needle) {
    if (!hay || !needle || strlen(needle) < 4) return false;
    return (strstr(hay, needle) != NULL);
}

static int score_name_match(const char* entryName, const char* entryTitle,
                            const char* targetBase, const char* targetStem, const char* targetTitle) {
    const char* base = path_basename(entryName);
    if (!base || base[0] == '\0') return 0;
    if (targetBase && targetBase[0] != '\0' && strcasecmp(base, targetBase) == 0) return 5;
    char stem[256];
    chop_ext_copy(base, stem, sizeof(stem));
    if (targetStem && targetStem[0] != '\0' && strcasecmp(stem, targetStem) == 0) return 4;
    if (entryTitle && entryTitle[0] != '\0' && targetTitle && targetTitle[0] != '\0' &&
        strcasecmp(entryTitle, targetTitle) == 0) return 4;
    if (targetTitle && targetTitle[0] != '\0' && strcasecmp(stem, targetTitle) == 0) return 3;

    char nStem[256], nTStem[256], nTTitle[256], nETitle[256];
    normalize_match_str_3ds(stem, nStem, sizeof(nStem));
    normalize_match_str_3ds(targetStem, nTStem, sizeof(nTStem));
    normalize_match_str_3ds(targetTitle, nTTitle, sizeof(nTTitle));
    normalize_match_str_3ds(entryTitle, nETitle, sizeof(nETitle));

    if (nStem[0] != '\0' && nTStem[0] != '\0' && strcmp(nStem, nTStem) == 0) return 3;
    if (nETitle[0] != '\0' && nTTitle[0] != '\0' && strcmp(nETitle, nTTitle) == 0) return 3;
    if (nStem[0] != '\0' && nTTitle[0] != '\0' && strcmp(nStem, nTTitle) == 0) return 3;
    if (nTTitle[0] != '\0' && (str_contains_sub_3ds(nStem, nTTitle) || str_contains_sub_3ds(nTTitle, nStem))) return 2;
    if (nTStem[0] != '\0' && (str_contains_sub_3ds(nStem, nTStem) || str_contains_sub_3ds(nTStem, nStem))) return 2;
    return 0;
}

static void hunt_dir_for_song(const char* dirPath, int depth, TrackMatchCtx* ctx) {
    if (depth > 6 || ctx->bestScore >= 5 || ctx->visited >= 12000) return;
    DIR* d = opendir(dirPath);
    if (!d) return;

    char (*subDirs)[256] = NULL;
    int subCnt = 0, subCap = 0;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL && ctx->visited < 12000 && ctx->bestScore < 5) {
        const char* name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        ctx->visited++;

        bool isDir = (ent->d_type == DT_DIR);
        if (!isDir && ent->d_type == DT_UNKNOWN && !is_audio_file_name(name) && !is_playlist_file_name(name)) {
            isDir = is_entry_dir(dirPath, ent);
        }
        if (isDir) {
            if (depth < 6 && subCnt < 256) {
                if (subCnt >= subCap) {
                    int newCap = (subCap == 0) ? 16 : (subCap * 2);
                    if (newCap > 256) newCap = 256;
                    char (*nb)[256] = (char (*)[256])realloc(subDirs, (size_t)newCap * sizeof(*nb));
                    if (nb) { subDirs = nb; subCap = newCap; }
                }
                if (subCnt < subCap) snprintf(subDirs[subCnt++], 256, "%.*s", 255, name);
            }
        } else if (is_audio_file_name(name)) {
            int sc = score_name_match(name, NULL, ctx->targetBase, ctx->targetStem, ctx->targetTitle);
            if (sc > ctx->bestScore) {
                ctx->bestScore = sc;
                snprintf(ctx->bestDir, sizeof(ctx->bestDir), "%.*s", (int)(sizeof(ctx->bestDir) - 1), dirPath);
                snprintf(ctx->bestFile, sizeof(ctx->bestFile), "%.*s", (int)(sizeof(ctx->bestFile) - 1), name);
            }
        }
    }
    closedir(d);

    for (int i = 0; i < subCnt && ctx->bestScore < 5 && ctx->visited < 12000; i++) {
        char childDir[1024];
        join_path(childDir, sizeof(childDir), dirPath, subDirs[i]);
        hunt_dir_for_song(childDir, depth + 1, ctx);
    }
    free(subDirs);
}

static void seek_after_match(float seekSec) {
    if (seekSec > 0.25f && isPlaying) {
        if (songDuration > 1.5f && seekSec > songDuration - 0.5f) seekSec = songDuration - 0.5f;
        jump_song_time(seekSec);
    }
}

static void split_parent_dir_3ds(const char* fullPath, char* outDir, size_t outSz) {
    if (!outDir || outSz == 0) return;
    outDir[0] = '\0';
    if (!fullPath || fullPath[0] == '\0') return;
    const char* sl = strrchr(fullPath, '/');
    if (!sl || sl <= fullPath) return;
    size_t len = (size_t)(sl - fullPath);
    if (len >= outSz) len = outSz - 1;
    memcpy(outDir, fullPath, len);
    outDir[len] = '\0';
}

void get_received_songs_dir(char* outDir, size_t outSz) {
    if (!outDir || outSz == 0) return;
    mkdir("sdmc:/music", 0777);
    snprintf(outDir, outSz, "sdmc:/music");
}

static bool search_song_match_3ds(const char* targetFileName, const char* targetTitle, bool allowQueue, bool allowLists,
                                  int* outQueueIdx, char* outDir, size_t outDirSz, char* outFile, size_t outFileSz) {
    const char* tBase = (targetFileName && targetFileName[0]) ? path_basename(targetFileName) : "";
    char tStem[256] = "";
    if (tBase[0] != '\0') chop_ext_copy(tBase, tStem, sizeof(tStem));
    const char* tTitle = (targetTitle && targetTitle[0]) ? targetTitle : "";
    if (tBase[0] == '\0' && tTitle[0] == '\0') return false;

    int bestPlIdx = -1, bestPlScore = 0;
    if (allowQueue) {
        for (int i = 0; i < playCount; i++) {
            if (playList[i].is_dir || playList[i].is_playlist) continue;
            int sc = score_name_match(playList[i].name, NULL, tBase, tStem, tTitle);
            if (sc > bestPlScore) { bestPlScore = sc; bestPlIdx = i; if (sc >= 5) break; }
        }
        if (bestPlIdx >= 0 && bestPlScore >= 3) {
            *outQueueIdx = bestPlIdx;
            return true;
        }
    }

    TrackMatchCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.targetBase = tBase;
    ctx.targetStem = tStem;
    ctx.targetTitle = tTitle;

    if (allowLists) {
        load_recent_once();
        for (int i = 0; i < recentCacheCount && ctx.bestScore < 5; i++) {
            int sc = score_name_match(recentCache[i], NULL, tBase, tStem, tTitle);
            if (sc > ctx.bestScore) {
                struct stat st;
                if (stat(recentCache[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
                    ctx.bestScore = sc;
                    split_parent_dir_3ds(recentCache[i], ctx.bestDir, sizeof(ctx.bestDir));
                    snprintf(ctx.bestFile, sizeof(ctx.bestFile), "%.*s", (int)(sizeof(ctx.bestFile) - 1), path_basename(recentCache[i]));
                }
            }
        }
        load_favs_once();
        for (int i = 0; i < favCacheCount && ctx.bestScore < 5; i++) {
            int sc = score_name_match(favCache[i], NULL, tBase, tStem, tTitle);
            if (sc > ctx.bestScore) {
                struct stat st;
                if (stat(favCache[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
                    ctx.bestScore = sc;
                    split_parent_dir_3ds(favCache[i], ctx.bestDir, sizeof(ctx.bestDir));
                    snprintf(ctx.bestFile, sizeof(ctx.bestFile), "%.*s", (int)(sizeof(ctx.bestFile) - 1), path_basename(favCache[i]));
                }
            }
        }
    }

    if (ctx.bestScore < 5 && currentDir[0] != '\0' && strcmp(currentDir, "sdmc:/music") != 0) hunt_dir_for_song(currentDir, 0, &ctx);
    if (ctx.bestScore < 5) hunt_dir_for_song("sdmc:/music", 0, &ctx);
    if (ctx.bestScore <= 0 || ctx.bestFile[0] == '\0') {
        if (allowQueue && bestPlIdx >= 0) {
            *outQueueIdx = bestPlIdx;
            return true;
        }
        return false;
    }

    *outQueueIdx = -1;
    snprintf(outDir, outDirSz, "%.*s", (int)(outDirSz - 1), ctx.bestDir);
    snprintf(outFile, outFileSz, "%.*s", (int)(outFileSz - 1), ctx.bestFile);
    return true;
}

bool find_song_path_for_lan(const char* targetFileName, const char* targetTitle, char* outFullPath, size_t outSz) {
    if (!outFullPath || outSz == 0) return false;
    outFullPath[0] = '\0';
    const char* tBase = (targetFileName && targetFileName[0]) ? path_basename(targetFileName) : "";
    char tStem[256] = "";
    if (tBase[0] != '\0') chop_ext_copy(tBase, tStem, sizeof(tStem));
    const char* tTitle = (targetTitle && targetTitle[0]) ? targetTitle : "";

    if (currentTrackPath[0] != '\0') {
        int curSc = score_name_match(currentTrackPath, currentTrackTitle, tBase, tStem, tTitle);
        if (curSc >= 4) {
            struct stat st;
            if (stat(currentTrackPath, &st) == 0 && !S_ISDIR(st.st_mode)) {
                snprintf(outFullPath, outSz, "%.*s", (int)(outSz - 1), currentTrackPath);
                return true;
            }
        }
    }

    int qIdx = -1;
    char dirBuf[1024] = "", fileBuf[256] = "";
    if (!search_song_match_3ds(targetFileName, targetTitle, false, false, &qIdx, dirBuf, sizeof(dirBuf), fileBuf, sizeof(fileBuf))) {
        return false;
    }
    join_path(outFullPath, outSz, dirBuf, fileBuf);
    return (outFullPath[0] != '\0');
}

bool hunt_and_play_song(const char* targetFileName, const char* targetTitle, float seekSec) {
    const char* tBase = (targetFileName && targetFileName[0]) ? path_basename(targetFileName) : "";
    char tStem[256] = "";
    if (tBase[0] != '\0') chop_ext_copy(tBase, tStem, sizeof(tStem));
    const char* tTitle = (targetTitle && targetTitle[0]) ? targetTitle : "";
    if (tBase[0] == '\0' && tTitle[0] == '\0') return false;

    if (currentTrackPath[0] != '\0' && isPlaying) {
        int curSc = score_name_match(currentTrackPath, currentTrackTitle, tBase, tStem, tTitle);
        if (curSc >= 4) {
            jump_song_time((seekSec > 0.25f) ? seekSec : 0.0f);
            isPaused = false;
            ndspChnSetPaused(AUDIO_CHANNEL, false);
            return true;
        }
    }

    int qIdx = -1;
    char bestDir[1024] = "", bestFile[256] = "";
    if (!search_song_match_3ds(targetFileName, targetTitle, true, true, &qIdx, bestDir, sizeof(bestDir), bestFile, sizeof(bestFile))) {
        return false;
    }
    if (qIdx >= 0) {
        play_queue_idx(qIdx, TRANS_NONE);
        seek_after_match(seekSec);
        return true;
    }

    searchFilter[0] = '\0';
    filesTab = 0;
    open_dir_list(bestDir);
    int newIdx = -1;
    sync_play_queue(bestFile, &newIdx);
    if (newIdx < 0) return false;

    playingFileIdx = -1;
    play_queue_idx(newIdx, TRANS_NONE);
    seek_after_match(seekSec);
    return true;
}

static void clean_pl_filename(const char* raw, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    size_t j = 0;
    if (raw) {
        for (size_t i = 0; raw[i] != '\0' && j + 1 < outSz; i++) {
            char c = raw[i];
            if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
                c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char)c < 32) continue;
            out[j++] = c;
        }
    }
    while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '.')) j--;
    out[j] = '\0';
}

static bool rewrite_m3u_file(const char* m3uPath, const char* newImgPath, bool updateImg,
                             const char* addTrack, const char* removeTrack, bool* outChanged) {
    if (outChanged) *outChanged = false;
    if (!m3uPath || m3uPath[0] == '\0') return false;

    char baseDir[512];
    extract_parent_dir(m3uPath, baseDir, sizeof(baseDir));

    char curImg[256] = "";
    char (*tracks)[512] = (char (*)[512])calloc(512, 512);
    if (!tracks) return false;
    int tCnt = 0;

    FILE* f = fopen(m3uPath, "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            char* nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (line[0] == '\0') continue;
            if (strncmp(line, "#EXTIMG:", 8) == 0) {
                snprintf(curImg, sizeof(curImg), "%.*s", (int)(sizeof(curImg) - 1), line + 8);
                continue;
            }
            if (line[0] == '#') continue;
            char resolved[1024];
            resolve_m3u_path(baseDir, line, resolved, sizeof(resolved));
            if (removeTrack && removeTrack[0] != '\0' && strcasecmp(resolved, removeTrack) == 0) {
                if (outChanged) *outChanged = true;
                continue;
            }
            if (tCnt < 512) snprintf(tracks[tCnt++], 512, "%.*s", 511, resolved);
        }
        fclose(f);
    }

    if (updateImg) {
        snprintf(curImg, sizeof(curImg), "%.*s", (int)(sizeof(curImg) - 1), newImgPath ? newImgPath : "");
        if (outChanged) *outChanged = true;
    }
    if (addTrack && addTrack[0] != '\0') {
        bool exists = false;
        for (int i = 0; i < tCnt; i++) if (strcasecmp(tracks[i], addTrack) == 0) { exists = true; break; }
        if (!exists && tCnt < 512) {
            snprintf(tracks[tCnt++], 512, "%.*s", 511, addTrack);
            if (outChanged) *outChanged = true;
        }
    }

    FILE* wf = fopen(m3uPath, "w");
    if (!wf) { free(tracks); return false; }
    fprintf(wf, "#EXTM3U\n");
    if (curImg[0] != '\0') fprintf(wf, "#EXTIMG:%s\n", curImg);
    for (int i = 0; i < tCnt; i++) fprintf(wf, "%s\n", tracks[i]);
    fclose(wf);
    free(tracks);
    return true;
}

bool set_playlist_pic(const char* m3uPath, const char* imgPath) {
    return rewrite_m3u_file(m3uPath, imgPath, true, NULL, NULL, NULL);
}

bool make_playlist(const char* name, char* outPath, size_t outSz) {
    char clean[96];
    clean_pl_filename(name, clean, sizeof(clean));
    if (clean[0] == '\0') return false;

    make_app_dirs();
    mkdir(PLAYLISTS_DIR, 0777);

    char full[512];
    snprintf(full, sizeof(full), PLAYLISTS_DIR "/%s.m3u8", clean);
    struct stat st;
    if (stat(full, &st) == 0) {
        for (int n = 2; n < 99; n++) {
            snprintf(full, sizeof(full), PLAYLISTS_DIR "/%s %d.m3u8", clean, n);
            if (stat(full, &st) != 0) break;
        }
    }
    FILE* f = fopen(full, "w");
    if (!f) return false;
    fprintf(f, "#EXTM3U\n");
    fclose(f);
    if (outPath && outSz > 0) snprintf(outPath, outSz, "%s", full);
    return true;
}

bool rename_playlist(const char* oldPath, const char* newName, char* outNewPath, size_t outSz) {
    if (!oldPath || oldPath[0] == '\0') return false;
    char clean[96];
    clean_pl_filename(newName, clean, sizeof(clean));
    if (clean[0] == '\0') return false;

    char dirBuf[400];
    snprintf(dirBuf, sizeof(dirBuf), "%.*s", (int)(sizeof(dirBuf) - 1), oldPath);
    char* sl = strrchr(dirBuf, '/');
    if (!sl) return false;
    *sl = '\0';

    char newPath[512];
    snprintf(newPath, sizeof(newPath), "%s/%s.m3u8", dirBuf, clean);
    if (strcasecmp(oldPath, newPath) != 0 && rename(oldPath, newPath) != 0) return false;
    if (outNewPath && outSz > 0) snprintf(outNewPath, outSz, "%s", newPath);
    return true;
}

bool yeet_playlist(const char* m3uPath) {
    return (m3uPath && m3uPath[0] != '\0' && remove(m3uPath) == 0);
}

bool playlist_has_song(const char* m3uPath, const char* trackFullPath) {
    if (!m3uPath || !trackFullPath || m3uPath[0] == '\0' || trackFullPath[0] == '\0') return false;
    char baseDir[512];
    extract_parent_dir(m3uPath, baseDir, sizeof(baseDir));

    FILE* f = fopen(m3uPath, "r");
    if (!f) return false;
    char line[512];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        char* nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (line[0] == '\0' || line[0] == '#') continue;
        char resolved[1024];
        resolve_m3u_path(baseDir, line, resolved, sizeof(resolved));
        if (strcasecmp(resolved, trackFullPath) == 0) { found = true; break; }
    }
    fclose(f);
    return found;
}

bool add_to_playlist(const char* m3uPath, const char* trackFullPath) {
    bool ch = false;
    rewrite_m3u_file(m3uPath, NULL, false, trackFullPath, NULL, &ch);
    return ch;
}

bool cut_from_playlist(const char* m3uPath, const char* trackFullPath) {
    bool ch = false;
    rewrite_m3u_file(m3uPath, NULL, false, NULL, trackFullPath, &ch);
    return ch;
}

bool flip_in_playlist(const char* m3uPath, const char* trackFullPath) {
    if (playlist_has_song(m3uPath, trackFullPath)) {
        cut_from_playlist(m3uPath, trackFullPath);
        return false;
    }
    add_to_playlist(m3uPath, trackFullPath);
    return true;
}

static void collect_pl_info_dir(const char* dirPath, PlaylistInfo* out, int maxOut, int* ioCount) {
    if (!dirPath || dirPath[0] == '\0' || !out || !ioCount) return;
    DIR* d = opendir(dirPath);
    if (!d) return;
    struct dirent* ent;
    while (*ioCount < maxOut && (ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (!is_playlist_file_name(ent->d_name) || is_entry_dir(dirPath, ent)) continue;

        char full[512];
        join_path(full, sizeof(full), dirPath, ent->d_name);
        bool dup = false;
        for (int i = 0; i < *ioCount; i++) if (strcasecmp(out[i].path, full) == 0) { dup = true; break; }
        if (dup) continue;

        PlaylistInfo* pi = &out[(*ioCount)++];
        memset(pi, 0, sizeof(*pi));
        chop_ext_copy(ent->d_name, pi->name, sizeof(pi->name));
        snprintf(pi->path, sizeof(pi->path), "%.*s", (int)(sizeof(pi->path) - 1), full);
        FILE* pf = fopen(full, "r");
        if (pf) {
            char ln[512];
            while (fgets(ln, sizeof(ln), pf)) {
                char* nl = strpbrk(ln, "\r\n");
                if (nl) *nl = '\0';
                if (strncmp(ln, "#EXTIMG:", 8) == 0 && ln[8] != '\0') {
                    snprintf(pi->imagePath, sizeof(pi->imagePath), "%.*s", (int)(sizeof(pi->imagePath) - 1), ln + 8);
                } else if (ln[0] != '\0' && ln[0] != '#') {
                    pi->trackCount++;
                }
            }
            fclose(pf);
        }
    }
    closedir(d);
}

int list_all_playlists(PlaylistInfo* out, int maxOut) {
    if (!out || maxOut <= 0) return 0;
    int cnt = 0;
    collect_pl_info_dir(PLAYLISTS_DIR, out, maxOut, &cnt);
    collect_pl_info_dir("sdmc:/music", out, maxOut, &cnt);
    collect_pl_info_dir("sdmc:/music/playlists", out, maxOut, &cnt);
    return cnt;
}

static void collect_pics_dir(const char* dirPath, int depth, char outPaths[][256], int maxOut, int* ioCount) {
    if (depth > 2 || !dirPath || *ioCount >= maxOut) return;
    DIR* d = opendir(dirPath);
    if (!d) return;
    char subDirs[24][64];
    int subCnt = 0;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL && *ioCount < maxOut) {
        const char* name = ent->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        bool isDir = (ent->d_type == DT_DIR);
        if (!isDir && ent->d_type == DT_UNKNOWN && !is_photo_file_name(name)) {
            isDir = is_entry_dir(dirPath, ent);
        }
        if (isDir) {
            if (depth < 2 && subCnt < 24) snprintf(subDirs[subCnt++], sizeof(subDirs[0]), "%.*s", 63, name);
        } else if (is_photo_file_name(name)) {
            char full[256];
            join_path(full, sizeof(full), dirPath, name);
            snprintf(outPaths[(*ioCount)++], 256, "%s", full);
        }
    }
    closedir(d);
    for (int i = subCnt - 1; i >= 0 && *ioCount < maxOut; i--) {
        char child[256];
        join_path(child, sizeof(child), dirPath, subDirs[i]);
        collect_pics_dir(child, depth + 1, outPaths, maxOut, ioCount);
    }
}

static int cmp_photo_desc(const void* a, const void* b) {
    return strcasecmp((const char*)b, (const char*)a);
}

int scan_3ds_pics(char outPaths[][256], int maxOut) {
    if (!outPaths || maxOut <= 0) return 0;
    int cnt = 0;
    collect_pics_dir("sdmc:/DCIM", 0, outPaths, maxOut, &cnt);
    if (cnt > 1) qsort(outPaths, (size_t)cnt, 256, cmp_photo_desc);
    collect_pics_dir("sdmc:/luma/screenshots", 0, outPaths, maxOut, &cnt);
    collect_pics_dir("sdmc:/screenshots", 0, outPaths, maxOut, &cnt);
    return cnt;
}
