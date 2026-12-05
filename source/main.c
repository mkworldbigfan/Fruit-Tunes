#include "app_state.h"

u32 __stacksize__ = 256 * 1024;

C3D_Tex customAgustinaTex[10];
Tex3DS_SubTexture customAgustinaSubtex[10]; //mod shit ok
bool hasCustomAgustina[10] = {false};

// audio sync and allat
volatile uint64_t samplesCompleted = 0;
volatile uint64_t samplesFed = 0;
volatile bool trackFinished = false;
volatile bool seamlessRepeatWrapped = false;

float pendingBeatTimes[MAX_PENDING_BEATS];
volatile int beatQueueHead = 0;
volatile int beatQueueTail = 0;
float beatLpBass = 0.0f;
float lastDetectedBeatTime = -1.0f;
float nextVisualBeatTime = 0.0f;
bool visualBeatLocked = false;
bool visualPhaseLocked = false;
int visualOffbeatStreak = 0;
bool beatSideToggle = false;
bool hasTrackBpmTag = false;

Thread audioThread = NULL;
volatile bool audioThreadRun = true;
LightLock audioLock;
volatile bool isAppSuspended = false;
aptHookCookie appAptHookCookie;

volatile bool isPlaying = false;
volatile bool isPaused = false;
char currentTrackPath[1024] = "";
char currentTrackName[256] = "Select a songg!";
char currentTrackTitle[256] = "";
char currentTrackArtist[256] = "";
char currentTrackAlbum[256] = "";
int currentSampleRate = 44100;
int currentChannels = 2;
float volumeGain = 1.0f;
bool headphonesConnected = false;
int headphonePollCounter = 15;
bool bottomWaveThingyMode = false;
bool lrControlsLocked = false;
int deferredPrevCoverIdx = -1;
int deferredNextCoverIdx = -1;
volatile float songTime = 0.0f;
float songDuration = 0.0f;
float detectedBPM = 120.0f;
float fullSongWaveform[NUM_WAVE_SAMPLES];

// fnf lyrcs
LrcLine lrcLines[MAX_LRC_LINES];
int lrcLineCount = 0;
int currentLrcIndex = -1;
float lyricScrollPos = -1.0f;
bool lyricsEnabled = true;

Thread lyricsThread = NULL;
volatile bool lyricsThreadRun = true;
LightLock lyricsLock;
LyricsFetchJob pendingLyricsJob;
volatile bool hasPendingLyricsJob = false;
volatile bool downloadedLrcReady = false;
volatile uint32_t currentTrackGeneration = 0;
bool hasAcService = false;
bool hasHttpcService = false;
bool isWifiConnected = false;
char lyricsDebugStatus[24] = "";

// lastfm again
char lastfm_session_key[128] = "";
char lastfm_username[64] = "";
bool lastfm_has_session = false;
bool lastfm_scrobbled_track = false;
float lastfm_played_seconds = 0.0f;
u32 lastfm_track_start_ts = 0;
s32 lastfm_utc_offset = 0;
bool lastfm_has_utc_offset = false;
LightLock lastfmLock;

bool lfm_qr_ready = false;
float lfm_poll_timer = 0.0f;
float lfm_done_timer = 0.0f;
bool g_lastfm_login_active = false;
bool g_lastfm_login_done = false;
char g_lastfm_login_status[64] = "";

// filez
FileEntry* allFileList = NULL;
int allFileCount = 0;
FileEntry* fileList = NULL;
int fileCount = 0;
int selectedFile = 0;
int scrollOffset = 0;
char currentDir[1024] = "sdmc:/music";
FileEntry* playList = NULL;
int playCount = 0;
char playDir[1024] = "";
float savedResumePos = 0.0f;
char searchFilter[64] = "";
float uiElapsedTime = 0.0f;

// cover
C3D_RenderTarget* topTarget = NULL;
C3D_RenderTarget* botTarget = NULL;
C2D_SpriteSheet spriteSheet = NULL;
C2D_SpriteSheet uiSheet = NULL;
C2D_SpriteSheet uiSheet2 = NULL;
C2D_TextBuf sysTextBuf = NULL;

C3D_Tex coverTextures[4];
C3D_Tex coverBlurTextures[4];
C3D_Tex coverPeekNext2Tex;
C3D_Tex coverPeekPrev2Tex;
bool hasPeekNext2Tex = false;
bool hasPeekPrev2Tex = false;
int peekNext2SongIdx = -1;
int peekPrev2SongIdx = -1;
int deferredNext2CoverIdx = -1;
int deferredPrev2CoverIdx = -1;
Tex3DS_SubTexture cover64Subtex;
Tex3DS_SubTexture coverSubtex;
Tex3DS_SubTexture coverBlurSubtex;
bool hasCoverTex[4] = {false};
int slotSongIdx[4] = {-1, -1, -1, -1};
uint8_t coverAvgR[4] = {255, 255, 255, 255};
uint8_t coverAvgG[4] = {255, 255, 255, 255};
uint8_t coverAvgB[4] = {255, 255, 255, 255};
int slotCurrent = 0, slotPrev = 1, slotNext = 2, slotOld = 3;

TransitionDir coverTransDir = TRANS_NONE;
float coverTransProgress = 1.0f;
int playingFileIdx = -1;
int coverScrollQueue[8] = {0};
int coverScrollCount = 0;
int coverScrollPos = 0;
TransitionDir coverScrollDir = TRANS_NONE;
float coverBgPanX = 0.0f, coverBgPanY = 0.0f;
float noLyricsFocus = 0.0f, longBreakFocus = 0.0f, idleDimFocus = 0.0f, idleTimer = 0.0f;
float repeatFade = 0.0f, lyricsViewMix = 0.0f;
float speakerVolumeGain = 1.0f, headphoneVolumeGain = 1.0f;
bool prevHeadphonesConnected = false;
float beatPulseVal = 0.0f;

// agustina again!!
AgustinaState agustinaState = AGUSTINA_NOTHING;
int agustinaFrame = 0;
float agustinaFrameTimer = 0.0f;
float agustinaSquashTime = 0.0f;
u8 batteryLevel = 5;
bool batteryCharging = false;
int global10FpsFrame = 0;
float global10FpsTimer = 0.0f;
float bgScrollX = 0.0f, bgScrollY = 0.0f;

int bottomScreenMode = 0;
int activeSubMenu = 1;
float menuSlideProgress = 0.0f;
int filesTab = 0;
float filesTabSlideX = 0.0f;
int fileSortMode = 0;
bool inPlaylistView = false;
char activePlaylistPath[1024] = "";
bool volMenuOpen = false;
float volMenuAnim = 0.0f;
bool volConnectSubmenu = false;
float volSubAnim = 0.0f;
int volDeviceScroll = 0, volNearbyScroll = 0;
float pairNoticeTimer = 0.0f;
char pairNoticeText[48] = "Coming soon!";
bool pairNoticeIsFav = false;
float pairNoticeElapsed = 0.0f;
C3D_Tex plAddCoverTex;
bool hasPlAddCoverTex = false;
int settingsCursor = 0, settingsScroll = 0;
float settingsBracketY = CFG_SETTINGS_START_Y;
bool uiSfxEnabled = true;
bool afkModeEnabled = true;
bool lightEventEnabled = true;
bool pauseBgmEnabled = true;
bool touchStarsEnabled = true;
C3D_Tex filesPreviewTex;
bool hasFilesPreviewTex = false;
int filesPreviewIdx = -1;
char filesPreviewDir[1024] = "";
char filesPreviewTitle[256] = "";
char filesPreviewArtist[256] = "";
char filesPreviewAlbum[256] = "";
bool filesPreviewIsDir = true;
bool filesPreviewIsFav = false;
bool filesPreviewHasPlCover = false;
float filesPreviewDebounce = 0.0f;
int wheelTouchSprite = ui_sprites_control1_idx;
bool repeatEnabled = false;
bool shuffleEnabled = false;
bool appStateDirty = false;

bool plPickerOpen = false;
char plPickerTrackPath[512] = "";
char plPickerTrackTitle[128] = "";
PlaylistInfo plPickerList[MAX_MANAGED_PLAYLISTS];
int plPickerCount = 0, plPickerSel = 0, plPickerScroll = 0;
bool photoPickerOpen = false;
char photoPickerTargetPl[512] = "";
char photoPickerPaths[MAX_3DS_PHOTOS][256];
int photoPickerCount = 0, photoPickerSel = 0, photoPickerScroll = 0;
C3D_Tex photoPreviewTex;
bool hasPhotoPreviewTex = false;
int photoPreviewLoadedIdx = -1;
bool plAddSongMode = false;
char plAddSongTargetPath[512] = "";
char plAddSongTargetName[128] = "";

static float appStateSaveTimer = 0.0f;

// inputs
static int lrHoldBtn = 0, lrTapBtn = 0, lrTapCount = 0;
static float lrHoldTime = 0.0f, lrVolRepeatTimer = 0.0f, lrTapTimer = 0.0f;
static bool lrHoldDidVol = false;

static int volHoldDir = 0, trackHoldDir = 0, listHoldDir = 0;
static float volHoldTime = 0.0f, volRepeatTimer = 0.0f;
static float trackHoldTime = 0.0f, trackSeekTimer = 0.0f;
static bool trackDidSeek = false;
static float listHoldTime = 0.0f, listRepeatTimer = 0.0f;

void flag_state_dirty(void) { appStateDirty = true; }

void save_my_state(void) {
    make_app_dirs();
    FILE* f = fopen(STATE_CFG_PATH, "w");
    if (!f) return;
    const char* saveDir = currentDir;
    const char* songName = "";
    float savePos = 0.0f;
    if (playDir[0] != '\0' && playingFileIdx >= 0 && playingFileIdx < playCount && !playList[playingFileIdx].is_dir) {
        saveDir = playDir;
        songName = playList[playingFileIdx].name;
        savePos = (songTime > 0.0f) ? songTime : 0.0f;
    } else if (selectedFile >= 0 && selectedFile < fileCount && !fileList[selectedFile].is_dir) {
        songName = fileList[selectedFile].name;
    }
    fprintf(f, "dir=%s\nsong=%s\npos=%.2f\nspk_vol=%.2f\nhp_vol=%.2f\n"
               "repeat=%d\nshuffle=%d\nlyrics=%d\nui_sfx=%d\nafk_mode=%d\n"
               "light_event=%d\npause_bgm=%d\ntouch_stars=%d\n",
            saveDir, songName, savePos, speakerVolumeGain, headphoneVolumeGain,
            repeatEnabled ? 1 : 0, shuffleEnabled ? 1 : 0, lyricsEnabled ? 1 : 0,
            uiSfxEnabled ? 1 : 0, afkModeEnabled ? 1 : 0, lightEventEnabled ? 1 : 0,
            pauseBgmEnabled ? 1 : 0, touchStarsEnabled ? 1 : 0);
    if (lastfm_has_utc_offset) fprintf(f, "utc_off=%ld\n", (long)lastfm_utc_offset);
    fclose(f);
    appStateDirty = false;
}

static void load_my_state(char* outLastSong, size_t outSize, float* outPos) {
    if (outLastSong && outSize > 0) outLastSong[0] = '\0';
    if (outPos) *outPos = 0.0f;
    FILE* f = fopen(STATE_CFG_PATH, "r");
    if (!f) return;
    char line[1280];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (strncmp(line, "dir=", 4) == 0 && line[4] != '\0') {
            DIR* d = opendir(line + 4);
            if (d) { closedir(d); snprintf(currentDir, sizeof(currentDir), "%.*s", (int)(sizeof(currentDir) - 1), line + 4); }
        } else if (strncmp(line, "song=", 5) == 0 && outLastSong && outSize > 0) {
            snprintf(outLastSong, outSize, "%.*s", (int)(outSize - 1), line + 5);
        } else if (strncmp(line, "pos=", 4) == 0 && outPos) {
            float p = strtof(line + 4, NULL);
            if (p >= 0.0f) *outPos = p;
        } else if (strncmp(line, "spk_vol=", 8) == 0) {
            float v = strtof(line + 8, NULL);
            if (v >= 0.10f && v <= 1.0f) speakerVolumeGain = v;
        } else if (strncmp(line, "hp_vol=", 7) == 0) {
            float v = strtof(line + 7, NULL);
            if (v >= 0.10f) headphoneVolumeGain = (v > 2.5f) ? 2.5f : v;
        } else if (strncmp(line, "repeat=", 7) == 0) repeatEnabled = (atoi(line + 7) != 0);
        else if (strncmp(line, "shuffle=", 8) == 0) shuffleEnabled = (atoi(line + 8) != 0);
        else if (strncmp(line, "lyrics=", 7) == 0) lyricsEnabled = (atoi(line + 7) != 0);
        else if (strncmp(line, "ui_sfx=", 7) == 0) uiSfxEnabled = (atoi(line + 7) != 0);
        else if (strncmp(line, "afk_mode=", 9) == 0) afkModeEnabled = (atoi(line + 9) != 0);
        else if (strncmp(line, "light_event=", 12) == 0) lightEventEnabled = (atoi(line + 12) != 0);
        else if (strncmp(line, "pause_bgm=", 10) == 0) pauseBgmEnabled = (atoi(line + 10) != 0);
        else if (strncmp(line, "touch_stars=", 12) == 0) touchStarsEnabled = (atoi(line + 12) != 0);
        else if (strncmp(line, "utc_off=", 8) == 0) {
            long off = atol(line + 8);
            if (off >= -54000 && off <= 54000) { lastfm_utc_offset = (s32)off; lastfm_has_utc_offset = true; }
        }
    }
    fclose(f);
}

static void app_apt_hook(APT_HookType hook, void* param) {
    (void)param;
    switch (hook) {
        case APTHOOK_ONSUSPEND:
        case APTHOOK_ONSLEEP:
            isAppSuspended = true;
            LightLock_Lock(&audioLock);
            LightLock_Unlock(&audioLock);
            break;
        case APTHOOK_ONRESTORE:
        case APTHOOK_ONWAKEUP:
            isAppSuspended = false;
            break;
        case APTHOOK_ONEXIT:
            isAppSuspended = true;
            audioThreadRun = false;
            lyricsThreadRun = false;
            break;
        default:
            break;
    }
}

static void nudge_vol(float delta) {
    if (lanControlRemote) {
        float prev = lanRemoteVolume;
        lanRemoteVolume = fminf(fmaxf(lanRemoteVolume + delta, 0.0f), 2.0f);
        if (lanRemoteVolume != prev) {
            beep_vol_sfx();
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "VOL|%.2f", lanRemoteVolume);
            send_lan_cmd(cmd);
        }
        return;
    }
    float maxVol = headphonesConnected ? 2.5f : 1.0f;
    float prevGain = volumeGain;
    volumeGain = fminf(fmaxf(volumeGain + delta, 0.10f), maxVol);
    if (headphonesConnected) headphoneVolumeGain = volumeGain;
    else speakerVolumeGain = volumeGain;
    if (volumeGain != prevGain) beep_vol_sfx();
    appStateDirty = true;
}

static void flip_play_pause(u64* lastTickPtr) {
    if (lanTxActive) {
        snprintf(pairNoticeText, sizeof(pairNoticeText), "transferring...");
        pairNoticeTimer = 1.2f;
        return;
    }
    if (lanControlRemote) { send_lan_cmd("PLAYPAUSE"); return; }
    if (isPlaying) {
        isPaused = !isPaused;
        ndspChnSetPaused(AUDIO_CHANNEL, isPaused);
        if (!isPaused) claim_local_play();
        appStateDirty = true;
    } else if (playCount > 0) {
        claim_local_play();
        int startIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
        float resumePos = savedResumePos;
        savedResumePos = 0.0f;
        play_queue_idx(startIdx, TRANS_NONE);
        if (resumePos > 0.5f && (songDuration <= 0.0f || resumePos < songDuration - 0.5f)) jump_song_time(resumePos);
        if (lastTickPtr) *lastTickPtr = osGetTime();
    } else {
        for (int i = 0; i < fileCount; i++) {
            if (!fileList[i].is_dir) {
                claim_local_play();
                play_browser_row(i);
                if (lastTickPtr) *lastTickPtr = osGetTime();
                break;
            }
        }
    }
}

static void go_prev_song(u64* lastTickPtr) {
    if (lanControlRemote) { send_lan_cmd("PREV"); return; }
    if (isPlaying && songTime > 3.0f) {
        jump_song_time(0.0f);
        if (lastTickPtr) *lastTickPtr = osGetTime();
        return;
    }
    int curIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
    int prevSong = find_next_song(curIdx, -1);
    if (prevSong >= 0) { play_queue_idx(prevSong, TRANS_PREV); if (lastTickPtr) *lastTickPtr = osGetTime(); }
}

static void go_next_song(u64* lastTickPtr) {
    if (lanControlRemote) { send_lan_cmd("NEXT"); return; }
    int curIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
    int nextSong = find_next_song(curIdx, 1);
    if (nextSong >= 0) { play_queue_idx(nextSong, TRANS_NEXT); if (lastTickPtr) *lastTickPtr = osGetTime(); }
}

static void reset_lr_controls(void) {
    lrHoldBtn = lrTapBtn = lrTapCount = 0;
    lrHoldTime = lrVolRepeatTimer = lrTapTimer = 0.0f;
    lrHoldDidVol = false;
}

static void yeet_bottom_screen_to(int newMode) {
    bottomScreenMode = newMode;
    if (newMode != 0) {
        activeSubMenu = newMode;
        volMenuOpen = false;
        volConnectSubmenu = false;
        bottomWaveThingyMode = false;
    }
    if (newMode == 1) {
        if (filesTab != 0 && !inPlaylistView) open_files_tab(filesTab);
        nuke_files_preview_cache();
    }
    reset_lr_controls();
}

static void switch_files_tab(int step) {
    filesTabSlideX = (step > 0) ? 115.0f : -115.0f;
    open_files_tab((filesTab + step + 4) % 4);
    nuke_files_preview_cache();
}

static void flip_selected_fav(void) {
    if (fileCount <= 0 || selectedFile < 0 || selectedFile >= fileCount) return;
    if (fileList[selectedFile].is_dir || fileList[selectedFile].is_playlist) return;
    char fullPath[1280];
    join_path(fullPath, sizeof(fullPath), currentDir, fileList[selectedFile].name);
    bool added = flip_song_fav(fullPath);
    filesPreviewIsFav = added;
    if (added) {
        pairNoticeText[0] = '\0';
        pairNoticeIsFav = true;
        pairNoticeElapsed = 0.0f;
        pairNoticeTimer = 1.6f;
    } else {
        snprintf(pairNoticeText, sizeof(pairNoticeText), "removed,, ugh,,");
        pairNoticeIsFav = false;
        pairNoticeElapsed = 0.0f;
        pairNoticeTimer = 1.5f;
    }
    if (filesTab == 2 && !inPlaylistView && !added) {
        int prevSel = selectedFile;
        open_files_tab(2);
        if (prevSel >= fileCount) prevSel = fileCount - 1;
        selectedFile = (prevSel < 0) ? 0 : prevSel;
        nuke_files_preview_cache();
    }
}

static void poke_settings_thingy(int row) {
    if (row == 0) {
        beep_click_sfx();
        if (g_lastfm_login_active) g_lastfm_login_active = false;
        else open_lastfm_login();
    } else if (row == 1) {
        beep_click_sfx();
        lrControlsLocked = !lrControlsLocked;
    } else if (row == 2) {
        uiSfxEnabled = !uiSfxEnabled;
        if (uiSfxEnabled) beep_click_sfx();
        appStateDirty = true;
    } else if (row == 3) {
        beep_click_sfx();
        afkModeEnabled = !afkModeEnabled;
        if (!afkModeEnabled) idleTimer = 0.0f;
        appStateDirty = true;
    } else if (row == 4) {
        beep_click_sfx();
        lightEventEnabled = !lightEventEnabled;
        appStateDirty = true;
    } else if (row == 5) {
        beep_click_sfx();
        pauseBgmEnabled = !pauseBgmEnabled;
        appStateDirty = true;
    } else if (row == 6) {
        beep_click_sfx();
        touchStarsEnabled = !touchStarsEnabled;
        appStateDirty = true;
    }
}

static void handle_lr_buttons(u32 kDown, u32 kHeld, float dt, u64* lastTickPtr) {
    if (lrHoldBtn == 0 && (kDown & (KEY_R | KEY_L))) {
        beep_click_sfx();
        lrHoldBtn = (kDown & KEY_R) ? 1 : -1;
        lrHoldTime = lrVolRepeatTimer = 0.0f;
        lrHoldDidVol = false;
    }
    if (lrHoldBtn != 0) {
        bool stillHeld = (lrHoldBtn > 0) ? ((kHeld & KEY_R) != 0) : ((kHeld & KEY_L) != 0);
        if (stillHeld) {
            lrHoldTime += dt;
            if (lrHoldTime >= 0.35f) {
                bool fireSeek = false;
                if (!lrHoldDidVol) {
                    lrHoldDidVol = true;
                    lrTapCount = lrTapBtn = 0; lrTapTimer = lrVolRepeatTimer = 0.0f;
                    fireSeek = true;
                } else {
                    lrVolRepeatTimer += dt;
                    if (lrVolRepeatTimer >= 0.12f) { lrVolRepeatTimer -= 0.12f; fireSeek = true; }
                }
                if (fireSeek && !lrControlsLocked && isPlaying) {
                    jump_song_time(songTime + ((float)lrHoldBtn * 2.0f));
                    if (lastTickPtr) *lastTickPtr = osGetTime();
                }
            }
        } else {
            if (!lrHoldDidVol) {
                lrTapCount = (lrTapCount > 0 && lrTapBtn != lrHoldBtn) ? 1 : (lrTapCount + 1);
                lrTapBtn = lrHoldBtn;
                lrTapTimer = 0.0f;
                if (lrTapCount >= 3) {
                    lrControlsLocked = !lrControlsLocked;
                    lrTapCount = lrTapBtn = 0; lrTapTimer = 0.0f;
                }
            }
            lrHoldBtn = 0; lrHoldTime = lrVolRepeatTimer = 0.0f; lrHoldDidVol = false;
        }
    }
    if (lrTapCount > 0 && lrHoldBtn == 0) {
        lrTapTimer += dt;
        if (lrTapTimer >= 0.32f) {
            if (!lrControlsLocked) {
                if (lrTapCount == 1) flip_play_pause(lastTickPtr);
                else if (lrTapCount == 2) { if (lrTapBtn > 0) go_next_song(lastTickPtr); else go_prev_song(lastTickPtr); }
            }
            lrTapCount = lrTapBtn = 0; lrTapTimer = 0.0f;
        }
    }
}

static bool try_hit_mode_btns(int px, int py) {
    float dxRep = (float)px - CFG_REPEAT_ICON_X, dyRep = (float)py - CFG_REPEAT_ICON_Y;
    float dxShf = (float)px - CFG_SHUFFLE_ICON_X, dyShf = (float)py - CFG_SHUFFLE_ICON_Y;
    if (dxRep * dxRep + dyRep * dyRep <= CFG_MODE_BTN_HIT_RADIUS * CFG_MODE_BTN_HIT_RADIUS) {
        beep_click_sfx();
        if (lanControlRemote) { lanRemoteRepeat = !lanRemoteRepeat; send_lan_cmd("REPEAT"); }
        else { repeatEnabled = !repeatEnabled; appStateDirty = true; }
        return true;
    }
    if (dxShf * dxShf + dyShf * dyShf <= CFG_MODE_BTN_HIT_RADIUS * CFG_MODE_BTN_HIT_RADIUS) {
        beep_click_sfx();
        if (lanControlRemote) { lanRemoteShuffle = !lanRemoteShuffle; send_lan_cmd("SHUFFLE"); }
        else { toggle_shuffle_mode(!shuffleEnabled); appStateDirty = true; }
        return true;
    }
    return false;
}

static void begin_pl_add_mode(const char* m3uPath) {
    plAddSongMode = true;
    snprintf(plAddSongTargetPath, sizeof(plAddSongTargetPath), "%.*s", (int)(sizeof(plAddSongTargetPath) - 1), m3uPath);
    chop_ext_copy(path_basename(m3uPath), plAddSongTargetName, sizeof(plAddSongTargetName));
    load_pl_add_cover(m3uPath);
    open_files_tab(0);
    nuke_files_preview_cache();
    snprintf(pairNoticeText, sizeof(pairNoticeText), "add ur songs touching,, them !");
    pairNoticeTimer = 1.6f;
}

static void toggle_3ds_screens_pls(bool on) {
    if (R_SUCCEEDED(gspLcdInit())) {
        if (on) GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTH);
        else GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTH);
        gspLcdExit();
    }
}

static void poll_battery_status(bool hasPtmu) {
    if (!hasPtmu) return;
    u8 lvl = 5;
    if (R_SUCCEEDED(PTMU_GetBatteryLevel(&lvl))) batteryLevel = lvl;
    u8 chg = 0; bool adapter = false;
    bool gotChg = R_SUCCEEDED(PTMU_GetBatteryChargeState(&chg));
    bool gotAdp = R_SUCCEEDED(PTMU_GetAdapterState(&adapter));
    if (gotChg || gotAdp) batteryCharging = (adapter || chg != 0);
}

static void step_loading_splash(float* animTime, int frames) {
    for (int f = 0; f < frames; f++) {
        *animTime += 1.0f / 60.0f;
        global10FpsTimer += 1.0f / 60.0f;
        if (global10FpsTimer >= 0.10f) { global10FpsTimer = 0.0f; global10FpsFrame ^= 1; }
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TargetClear(topTarget, C2D_Color32(0, 0, 0, 255));
        C2D_TargetClear(botTarget, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(topTarget);
        draw_boing_loading(12.0f, 206.0f, 0.45f, *animTime, 255);
        C2D_SceneBegin(botTarget);
        C3D_FrameEnd(0);
    }
}

static void handle_player_input(u32 kDown, u32 kHeld, touchPosition touch, float dt, u64* lastTickPtr) {
    static bool wheelTouchBlocked = false;
    int curVolDir = 0, curTrackDir = 0;
    if (volMenuOpen || volMenuAnim > 0.05f) wheelTouchBlocked = true;
    else if (!(kHeld & KEY_TOUCH)) wheelTouchBlocked = false;

    if (kDown & KEY_SELECT) { beep_click_sfx(); bottomWaveThingyMode = !bottomWaveThingyMode; }
    if ((kDown & KEY_B) && volMenuOpen) {
        beep_click_sfx();
        if (volConnectSubmenu) volConnectSubmenu = false;
        else volMenuOpen = false;
    }
    handle_lr_buttons(kDown, kHeld, dt, lastTickPtr);

    if (kHeld & KEY_A) wheelTouchSprite = ui_sprites_controlPause_idx;
    if (kDown & KEY_A) { beep_click_sfx(); flip_play_pause(lastTickPtr); }

    if (kHeld & KEY_DUP) { wheelTouchSprite = ui_sprites_controlVolumeUp_idx; curVolDir = 1; }
    else if (kHeld & KEY_DDOWN) { wheelTouchSprite = ui_sprites_controlVolumeDown_idx; curVolDir = -1; }
    if (kDown & (KEY_DLEFT | KEY_DRIGHT)) beep_click_sfx();
    if (kHeld & KEY_DLEFT) { wheelTouchSprite = ui_sprites_controlBack_idx; curTrackDir = -1; }
    else if (kHeld & KEY_DRIGHT) { wheelTouchSprite = ui_sprites_controlNextSong_idx; curTrackDir = 1; }

    if (kHeld & KEY_TOUCH) {
        if (bottomWaveThingyMode && touch.py >= 198 && touch.py <= 240 && touch.px >= 4 && touch.px <= 316) {
            float wDur = lanControlRemote ? lanRemoteDuration : songDuration;
            float wTime = lanControlRemote ? lanRemoteTime : songTime;
            if ((lanControlRemote || isPlaying) && wDur > 0.0f) {
                float pct = fminf(fmaxf((float)(touch.px - 14) / 292.0f, 0.0f), 1.0f);
                float targetSec = pct * wDur;
                if (kDown & KEY_TOUCH) beep_click_sfx();
                if ((kDown & KEY_TOUCH) || fabsf(targetSec - wTime) > 0.45f) {
                    if (lanControlRemote) {
                        lanRemoteTime = targetSec;
                        char cmd[32];
                        snprintf(cmd, sizeof(cmd), "SEEK|%.2f", targetSec);
                        send_lan_cmd(cmd);
                    } else {
                        jump_song_time(targetSec);
                        *lastTickPtr = osGetTime();
                    }
                }
            }
        } else if (volMenuOpen) {
            if (touch.px >= 90 && touch.px <= 118 && touch.py >= 32 && touch.py <= 64) curVolDir = -1;
            else if (touch.px >= 119 && touch.px <= 150 && touch.py >= 32 && touch.py <= 64) curVolDir = 1;
        } else if (!wheelTouchBlocked && volMenuAnim <= 0.05f && touch.py >= 28 && touch.py < 200) {
            float dx = (float)touch.px - CFG_WHEEL_CENTER_X, dy = (float)touch.py - CFG_WHEEL_CENTER_Y;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist <= CFG_WHEEL_INNER_RADIUS) {
                wheelTouchSprite = ui_sprites_controlPause_idx;
                if (kDown & KEY_TOUCH) { beep_click_sfx(); flip_play_pause(lastTickPtr); }
            } else if (dist <= CFG_WHEEL_OUTER_RADIUS) {
                float angle = atan2f(dy, dx) * (180.0f / 3.14159265f);
                if (angle < 0) angle += 360.0f;
                if (angle >= 45.0f && angle < 135.0f) { wheelTouchSprite = ui_sprites_controlVolumeDown_idx; curVolDir = -1; }
                else if (angle >= 135.0f && angle < 225.0f) { wheelTouchSprite = ui_sprites_controlBack_idx; if (kDown & KEY_TOUCH) beep_click_sfx(); curTrackDir = -1; }
                else if (angle >= 225.0f && angle < 315.0f) { wheelTouchSprite = ui_sprites_controlVolumeUp_idx; curVolDir = 1; }
                else { wheelTouchSprite = ui_sprites_controlNextSong_idx; if (kDown & KEY_TOUCH) beep_click_sfx(); curTrackDir = 1; }
            }
        }
    }

    if (curVolDir != 0) {
        if (volHoldDir != curVolDir) {
            volHoldDir = curVolDir; volHoldTime = volRepeatTimer = 0.0f;
            nudge_vol((float)curVolDir * 0.10f);
        } else {
            volHoldTime += dt;
            if (volHoldTime >= 0.28f) {
                volRepeatTimer += dt;
                while (volRepeatTimer >= 0.05f) { volRepeatTimer -= 0.05f; nudge_vol((float)curVolDir * 0.05f); }
            }
        }
    } else {
        volHoldDir = 0; volHoldTime = volRepeatTimer = 0.0f;
    }

    if (curTrackDir != 0) {
        if (trackHoldDir != curTrackDir) {
            trackHoldDir = curTrackDir; trackHoldTime = trackSeekTimer = 0.0f; trackDidSeek = false;
        } else {
            trackHoldTime += dt;
            if (trackHoldTime >= 0.35f && (isPlaying || lanControlRemote)) {
                if (!trackDidSeek) { trackDidSeek = true; trackSeekTimer = 0.12f; }
                else trackSeekTimer += dt;
                if (trackSeekTimer >= 0.12f) {
                    trackSeekTimer = 0.0f;
                    if (lanControlRemote) {
                        float ns = fmaxf(lanRemoteTime + ((float)curTrackDir * 2.0f), 0.0f);
                        if (lanRemoteDuration > 0.0f && ns > lanRemoteDuration) ns = lanRemoteDuration;
                        lanRemoteTime = ns;
                        char cmd[32];
                        snprintf(cmd, sizeof(cmd), "SEEK|%.2f", ns);
                        send_lan_cmd(cmd);
                    } else {
                        jump_song_time(songTime + ((float)curTrackDir * 2.0f));
                        *lastTickPtr = osGetTime();
                    }
                }
            }
        }
    } else if (trackHoldDir != 0) {
        if (!trackDidSeek) { if (trackHoldDir < 0) go_prev_song(lastTickPtr); else go_next_song(lastTickPtr); }
        trackHoldDir = 0; trackHoldTime = trackSeekTimer = 0.0f; trackDidSeek = false;
    }

    if (!(kDown & KEY_TOUCH)) return;

    if (touch.py >= 200) {
        if (!bottomWaveThingyMode) {
            beep_click_sfx();
            if (touch.px < 102) yeet_bottom_screen_to(1);
            else if (touch.px < 222) { lyricsEnabled = !lyricsEnabled; appStateDirty = true; }
            else yeet_bottom_screen_to(2);
        }
    } else if (touch.px >= 244 && touch.px <= 318 && touch.py >= 178 && touch.py <= 199) {
        beep_click_sfx();
        bottomWaveThingyMode = !bottomWaveThingyMode;
    } else if (touch.px <= 76 && touch.py <= 28) {
        beep_click_sfx();
        volMenuOpen = !volMenuOpen;
        if (!volMenuOpen) volConnectSubmenu = false;
    } else if (try_hit_mode_btns(touch.px, touch.py)) {
        return;
    } else if (volMenuOpen) {
        if (touch.px >= 10 && touch.px <= 150 && touch.py >= 19 && touch.py <= 200) {
            if (!volConnectSubmenu) {
                if (pairedDeviceCount == 0) {
                    if (touch.py >= 66 && touch.py <= 131) {
                        beep_click_sfx();
                        if (touch.px >= 110 && touch.py <= 94) rename_this_3ds(lastTickPtr);
                        else { pick_lan_device(-1); volMenuOpen = false; }
                    } else if (touch.py >= 133 && touch.py <= 198) {
                        beep_click_sfx(); volConnectSubmenu = true; volNearbyScroll = 0;
                    }
                } else {
                    if (touch.py >= 66 && touch.py <= 102) {
                        beep_click_sfx();
                        if (touch.px >= 110) rename_this_3ds(lastTickPtr);
                        else { pick_lan_device(-1); volMenuOpen = false; }
                    } else if (touch.py >= 103 && touch.py <= 164) {
                        int idx = (pairedDeviceCount == 1) ? 0 : (volDeviceScroll + ((touch.py - 104) / 30));
                        if (idx >= 0 && idx < pairedDeviceCount) {
                            beep_click_sfx();
                            if (touch.px >= 120) yeet_paired_dev(idx);
                            else if (touch.px >= 99) rename_lan_dev(idx, lastTickPtr);
                            else { pick_lan_device(idx); if (lanControlRemote) volMenuOpen = false; }
                        }
                    } else if (touch.py >= 166 && touch.py <= 198) {
                        beep_click_sfx();
                        if (pairedDeviceCount > 2 && touch.px <= 37) { if (volDeviceScroll > 0) volDeviceScroll--; }
                        else if (pairedDeviceCount > 2 && touch.px >= 121) { if (volDeviceScroll < pairedDeviceCount - 2) volDeviceScroll++; }
                        else { volConnectSubmenu = true; volNearbyScroll = 0; }
                    }
                }
            } else {
                if (touch.py >= 65 && touch.py <= 89) {
                    beep_click_sfx();
                    if (nearbyDeviceCount > 3 && touch.px >= 104 && touch.px <= 122) { if (volNearbyScroll > 0) volNearbyScroll--; }
                    else if (nearbyDeviceCount > 3 && touch.px >= 123) { if (volNearbyScroll < nearbyDeviceCount - 3) volNearbyScroll++; }
                    else volConnectSubmenu = false;
                } else if (touch.py >= 90 && touch.py <= 198) {
                    int slot = (touch.py - 92) / 34, idx = volNearbyScroll + slot;
                    if (slot >= 0 && slot < 3 && idx >= 0 && idx < nearbyDeviceCount) {
                        beep_click_sfx(); pair_nearby_dev(idx); volConnectSubmenu = false;
                    }
                }
            }
        } else if (touch.px >= 165 && touch.px <= 316 && touch.py >= 16 && touch.py < 200) {
            bonk_agustina();
        } else {
            beep_click_sfx(); volMenuOpen = false; volConnectSubmenu = false;
        }
    } else if (touch.px >= 165 && touch.px <= 316 && touch.py >= 16 && touch.py < 200) {
        bonk_agustina();
    }
}

static void toggle_pl_picker_row(int idx) {
    if (plPickerCount <= 0 || idx < 0 || idx >= plPickerCount) return;
    bool added = flip_in_playlist(plPickerList[idx].path, plPickerTrackPath);
    char toggledPath[512];
    snprintf(toggledPath, sizeof(toggledPath), "%s", plPickerList[idx].path);
    plPickerCount = list_all_playlists(plPickerList, MAX_MANAGED_PLAYLISTS);
    snprintf(pairNoticeText, sizeof(pairNoticeText), added ? "added to playlis !" : "removed,");
    pairNoticeTimer = 1.5f;
    if (inPlaylistView && strcasecmp(activePlaylistPath, toggledPath) == 0) {
        open_m3u_list(activePlaylistPath);
        nuke_files_preview_cache();
    }
}

static void handle_files_input(u32 kDown, u32 kHeld, touchPosition touch, float dt, u64* lastTickPtr) {
    if (plPickerOpen) {
        if ((kDown & KEY_DUP) && plPickerSel > 0) {
            beep_click_sfx();
            if (--plPickerSel < plPickerScroll) plPickerScroll = plPickerSel;
        } else if ((kDown & KEY_DDOWN) && plPickerSel + 1 < plPickerCount) {
            beep_click_sfx();
            if (++plPickerSel >= plPickerScroll + 3) plPickerScroll = plPickerSel - 2;
        } else if (kDown & KEY_A) {
            beep_click_sfx(); toggle_pl_picker_row(plPickerSel);
        } else if (kDown & KEY_B) {
            beep_click_sfx(); plPickerOpen = false;
        } else if (kDown & KEY_TOUCH) {
            float dxX = (float)touch.px - 286.0f;
            float dyX = (float)touch.py - 55.0f;
            if ((dxX * dxX + dyX * dyX) <= 24.0f * 24.0f || touch.px < 10 || touch.px > 310 || touch.py < 32 || touch.py > 216) {
                beep_click_sfx(); plPickerOpen = false;
            } else if (touch.py >= 174 && touch.py <= 212) {
                beep_click_sfx();
                char newName[48] = "", created[512] = "";
                if (ask_playlist_name("new playlist,,,", "", newName, sizeof(newName), lastTickPtr) &&
                    make_playlist(newName, created, sizeof(created))) {
                    add_to_playlist(created, plPickerTrackPath);
                    plPickerCount = list_all_playlists(plPickerList, MAX_MANAGED_PLAYLISTS);
                    snprintf(pairNoticeText, sizeof(pairNoticeText), "created an added !");
                    pairNoticeTimer = 1.6f;
                }
            } else if (touch.py >= 90 && touch.py < 90 + 3 * 26 && touch.px >= 24 && touch.px <= 286) {
                int row = (touch.py - 90) / 26, idx = plPickerScroll + row;
                if (row >= 0 && row < 3 && idx >= 0 && idx < plPickerCount) {
                    beep_click_sfx(); plPickerSel = idx; toggle_pl_picker_row(idx);
                }
            }
        }
        return;
    }

    if (photoPickerOpen) {
        if ((kDown & KEY_DUP) && photoPickerSel > 0) {
            beep_click_sfx();
            if (--photoPickerSel < photoPickerScroll) photoPickerScroll = photoPickerSel;
            update_pic_preview();
        } else if ((kDown & KEY_DDOWN) && photoPickerSel + 1 < photoPickerCount) {
            beep_click_sfx();
            if (++photoPickerSel >= photoPickerScroll + 4) photoPickerScroll = photoPickerSel - 3;
            update_pic_preview();
        } else if (kDown & KEY_A) {
            if (photoPickerCount > 0 && photoPickerSel >= 0 && photoPickerSel < photoPickerCount) {
                beep_click_sfx();
                set_playlist_pic(photoPickerTargetPl, photoPickerPaths[photoPickerSel]);
                photoPickerOpen = false;
                nuke_files_preview_cache();
                snprintf(pairNoticeText, sizeof(pairNoticeText), "updated cover !");
                pairNoticeTimer = 1.6f;
            }
        } else if (kDown & KEY_B) {
            beep_click_sfx(); photoPickerOpen = false;
        } else if (kDown & KEY_TOUCH) {
            float dxX = (float)touch.px - 28.0f;
            float dyX = (float)touch.py - 38.0f;
            if ((dxX * dxX + dyX * dyX) <= 24.0f * 24.0f || touch.px < 6 || touch.px > 314 || touch.py < 16 || touch.py > 230 || photoPickerCount == 0) {
                beep_click_sfx(); photoPickerOpen = false;
            } else if (touch.px >= 28 && touch.px <= 194 && touch.py >= 98 && touch.py < 98 + 4 * 23) {
                int row = (touch.py - 98) / 23, idx = photoPickerScroll + row;
                if (row >= 0 && row < 4 && idx >= 0 && idx < photoPickerCount) {
                    beep_click_sfx(); photoPickerSel = idx; update_pic_preview();
                }
            } else if (touch.px >= 230 && touch.px <= 306 && touch.py >= 194 && touch.py <= 228) {
                beep_click_sfx();
                if (photoPickerSel >= 0 && photoPickerSel < photoPickerCount) {
                    set_playlist_pic(photoPickerTargetPl, photoPickerPaths[photoPickerSel]);
                    photoPickerOpen = false; nuke_files_preview_cache();
                    snprintf(pairNoticeText, sizeof(pairNoticeText), "cover updated !");
                    pairNoticeTimer = 1.6f;
                }
            }
        }
        return;
    }

    if (kDown & KEY_SELECT) { beep_click_sfx(); open_3ds_keyboard_thingy(lastTickPtr); nuke_files_preview_cache(); }
    if (kDown & KEY_L) { beep_click_sfx(); switch_files_tab(-1); }
    else if (kDown & KEY_R) { beep_click_sfx(); switch_files_tab(1); }
    if (kDown & KEY_X) { beep_click_sfx(); flip_selected_fav(); }

    int curListDir = (kHeld & KEY_DDOWN) ? 1 : ((kHeld & KEY_DUP) ? -1 : 0);
    if (curListDir != 0) {
        bool moveStep = false;
        if (listHoldDir != curListDir) {
            listHoldDir = curListDir; listHoldTime = listRepeatTimer = 0.0f; moveStep = true;
        } else {
            listHoldTime += dt;
            if (listHoldTime >= 0.30f) {
                float repInt = (listHoldTime >= 1.15f && fileCount > 80) ? 0.035f : 0.075f;
                listRepeatTimer += dt;
                if (listRepeatTimer >= repInt) { listRepeatTimer = 0.0f; moveStep = true; }
            }
        }
        if (moveStep && fileCount > 0) {
            int prevSel = selectedFile;
            int stepSize = (listHoldTime >= 1.80f && fileCount > 300) ? 3 : ((listHoldTime >= 1.15f && fileCount > 150) ? 2 : 1);
            selectedFile += curListDir * stepSize;
            if (selectedFile < 0) selectedFile = 0;
            if (selectedFile >= fileCount) selectedFile = fileCount - 1;
            if (selectedFile != prevSel) beep_click_sfx();
            if (selectedFile < scrollOffset) scrollOffset = selectedFile;
            if (selectedFile >= scrollOffset + CFG_LIST_VISIBLE_ROWS) scrollOffset = selectedFile - CFG_LIST_VISIBLE_ROWS + 1;
        }
    } else {
        listHoldDir = 0; listHoldTime = listRepeatTimer = 0.0f;
    }

    if ((kDown & KEY_DLEFT) && fileCount > 0) {
        beep_click_sfx();
        selectedFile -= CFG_LIST_VISIBLE_ROWS;
        if (selectedFile < 0) selectedFile = 0;
        if (selectedFile < scrollOffset) scrollOffset = selectedFile;
    }
    if ((kDown & KEY_DRIGHT) && fileCount > 0) {
        beep_click_sfx();
        selectedFile += CFG_LIST_VISIBLE_ROWS;
        if (selectedFile >= fileCount) selectedFile = fileCount - 1;
        if (selectedFile >= scrollOffset + CFG_LIST_VISIBLE_ROWS) scrollOffset = selectedFile - CFG_LIST_VISIBLE_ROWS + 1;
    }

    bool triggerOpen = (kDown & KEY_A) != 0;
    if (triggerOpen) beep_click_sfx();
    bool triggerParent = false;

    if (kDown & KEY_TOUCH) {
        if (touch.py <= 34) {
            beep_click_sfx();
            if (touch.px < 36) yeet_bottom_screen_to(0);
            else if (touch.px < 138) switch_files_tab(-1);
            else if (touch.px < 246) switch_files_tab(1);
            else if (touch.px < 282) { next_sort_mode(); appStateDirty = true; *lastTickPtr = osGetTime(); }
            else { open_3ds_keyboard_thingy(lastTickPtr); nuke_files_preview_cache(); }
        } else if (touch.px >= (int)CFG_LIST_BOX_X && touch.px <= (int)(CFG_LIST_BOX_X + CFG_LIST_BOX_WIDTH)) {
            float topY = CFG_LIST_ROW_START_Y - 4.0f, botY = topY + (float)CFG_LIST_VISIBLE_ROWS * CFG_LIST_ROW_HEIGHT;
            if ((float)touch.py >= topY && (float)touch.py < botY) {
                int targetIdx = scrollOffset + (int)(((float)touch.py - topY) / CFG_LIST_ROW_HEIGHT);
                if (targetIdx >= 0 && targetIdx < fileCount) {
                    beep_click_sfx();
                    if (selectedFile == targetIdx) triggerOpen = true;
                    else selectedFile = targetIdx;
                }
            }
        } else if (touch.px >= 282 && touch.px <= 318 && touch.py >= 132 && touch.py <= 170) {
            beep_click_sfx(); flip_selected_fav();
        } else if (touch.px >= 282 && touch.px <= 318 && touch.py >= 98 && touch.py < 132) {
            if (fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount &&
                !fileList[selectedFile].is_dir && !fileList[selectedFile].is_playlist) {
                beep_click_sfx();
                char fp[1280];
                join_path(fp, sizeof(fp), currentDir, fileList[selectedFile].name);
                open_pl_picker(fp, filesPreviewTitle);
            }
        } else if (inPlaylistView && touch.px >= 282 && touch.px <= 318 && touch.py >= 68 && touch.py < 98) {
            if (fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount &&
                !fileList[selectedFile].is_dir && !fileList[selectedFile].is_playlist) {
                beep_click_sfx();
                char fp[1280];
                join_path(fp, sizeof(fp), currentDir, fileList[selectedFile].name);
                cut_from_playlist(activePlaylistPath, fp);
                open_m3u_list(activePlaylistPath);
                nuke_files_preview_cache();
                snprintf(pairNoticeText, sizeof(pairNoticeText), "removed !");
                pairNoticeTimer = 1.4f;
            }
        } else if (plAddSongMode && touch.px >= 238 && touch.px <= 306 && touch.py >= 34 && touch.py <= 72) {
            beep_click_sfx(); plAddSongMode = false; open_files_tab(1); nuke_files_preview_cache();
        } else if (filesTab == 1 && !inPlaylistView && touch.px >= 270 && touch.py >= 36 && touch.py <= 58) {
            beep_click_sfx();
            char newName[48] = "", created[512] = "";
            if (ask_playlist_name("new name,,,", "", newName, sizeof(newName), lastTickPtr) &&
                make_playlist(newName, created, sizeof(created))) {
                open_files_tab(1);
                for (int i = 0; i < fileCount; i++) {
                    if (strcasecmp(fileList[i].name, created) == 0) {
                        selectedFile = i;
                        if (selectedFile >= CFG_LIST_VISIBLE_ROWS) scrollOffset = selectedFile - CFG_LIST_VISIBLE_ROWS + 1;
                        break;
                    }
                }
                nuke_files_preview_cache();
                snprintf(pairNoticeText, sizeof(pairNoticeText), "playlist createdd !");
                pairNoticeTimer = 1.6f;
            }
        } else if (inPlaylistView && touch.px >= 270 && touch.py >= 36 && touch.py <= 58) {
            beep_click_sfx(); begin_pl_add_mode(activePlaylistPath);
        } else if (fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount &&
                   fileList[selectedFile].is_playlist && !inPlaylistView &&
                   touch.px >= 170 && touch.py >= 190 && touch.py <= 238) {
            char m3uFull[1280];
            join_path(m3uFull, sizeof(m3uFull), currentDir, fileList[selectedFile].name);
            beep_click_sfx();
            if (touch.px < 207) {
                open_pic_picker(m3uFull);
            } else if (touch.px < 242) {
                char curN[48] = "", newN[48] = "", renamed[512] = "";
                chop_ext_copy(path_basename(m3uFull), curN, sizeof(curN));
                if (ask_playlist_name("rename,,,", curN, newN, sizeof(newN), lastTickPtr) &&
                    rename_playlist(m3uFull, newN, renamed, sizeof(renamed))) {
                    open_files_tab(1); nuke_files_preview_cache();
                    snprintf(pairNoticeText, sizeof(pairNoticeText), "renamed !");
                    pairNoticeTimer = 1.5f;
                }
            } else if (touch.px < 278) {
                begin_pl_add_mode(m3uFull);
            } else if (yeet_playlist(m3uFull)) {
                open_files_tab(1); nuke_files_preview_cache();
                snprintf(pairNoticeText, sizeof(pairNoticeText), "deleted,,, bye,,,");
                pairNoticeTimer = 1.5f;
            }
        } else if (touch.px >= 166 && touch.py >= 36 && touch.py <= 58) {
            beep_click_sfx(); triggerParent = true;
        } else if (touch.px >= 172 && touch.px <= 280 && touch.py >= 60 && touch.py <= 168) {
            beep_click_sfx(); triggerOpen = true;
        }
    }

    if ((kHeld & KEY_TOUCH) && fileCount > CFG_LIST_VISIBLE_ROWS &&
        touch.px >= 149 && touch.px <= 164 && touch.py >= 38 && touch.py <= 235) {
        float barTop = CFG_LIST_ROW_START_Y - 4.0f, barH = (float)CFG_LIST_VISIBLE_ROWS * CFG_LIST_ROW_HEIGHT - 4.0f;
        float frac = fminf(fmaxf(((float)touch.py - barTop) / barH, 0.0f), 1.0f);
        int maxScroll = fileCount - CFG_LIST_VISIBLE_ROWS;
        scrollOffset = (int)(frac * (float)maxScroll + 0.5f);
        if (scrollOffset < 0) scrollOffset = 0; else if (scrollOffset > maxScroll) scrollOffset = maxScroll;
        if (selectedFile < scrollOffset) selectedFile = scrollOffset;
        if (selectedFile >= scrollOffset + CFG_LIST_VISIBLE_ROWS) selectedFile = scrollOffset + CFG_LIST_VISIBLE_ROWS - 1;
    }

    if (triggerOpen && fileCount > 0 && selectedFile >= 0 && selectedFile < fileCount) {
        if (fileList[selectedFile].is_dir) {
            if (strcmp(fileList[selectedFile].name, "..") == 0) go_up_dir();
            else {
                char temp[1280];
                join_path(temp, sizeof(temp), currentDir, fileList[selectedFile].name);
                snprintf(currentDir, sizeof(currentDir), "%.*s", (int)(sizeof(currentDir) - 1), temp);
                open_dir_list(currentDir);
            }
            nuke_files_preview_cache();
        } else if (fileList[selectedFile].is_playlist) {
            char m3uFull[1280];
            join_path(m3uFull, sizeof(m3uFull), currentDir, fileList[selectedFile].name);
            open_m3u_list(m3uFull);
            nuke_files_preview_cache();
        } else if (plAddSongMode) {
            char fp[1280];
            join_path(fp, sizeof(fp), currentDir, fileList[selectedFile].name);
            bool added = add_to_playlist(plAddSongTargetPath, fp);
            snprintf(pairNoticeText, sizeof(pairNoticeText), added ? "added !" : "already on it,");
            pairNoticeTimer = 1.4f;
        } else if (lanControlRemote) {
            const char* selName = fileList[selectedFile].name;
            send_lan_remote_play(selName, path_basename(selName));
            *lastTickPtr = osGetTime();
            yeet_bottom_screen_to(0);
        } else {
            claim_local_play();
            play_browser_row(selectedFile);
            *lastTickPtr = osGetTime();
            yeet_bottom_screen_to(0);
        }
    }

    if (triggerParent) {
        if (searchFilter[0] != '\0') { searchFilter[0] = '\0'; filter_da_files(); }
        else go_up_dir();
        nuke_files_preview_cache();
    }

    if (kDown & KEY_B) {
        beep_click_sfx();
        if (plAddSongMode) { plAddSongMode = false; open_files_tab(1); nuke_files_preview_cache(); }
        else if (searchFilter[0] != '\0') { searchFilter[0] = '\0'; filter_da_files(); nuke_files_preview_cache(); }
        else if (!go_up_dir()) yeet_bottom_screen_to(0);
        else nuke_files_preview_cache();
    }
}

static void handle_settings_input(u32 kDown, u32 kHeld, touchPosition touch) {
    if (g_lastfm_login_active) return;
    if (kDown & (KEY_DUP | KEY_DDOWN)) {
        beep_click_sfx();
        int delta = (kDown & KEY_DUP) ? (CFG_SETTINGS_COUNT - 1) : 1;
        settingsCursor = (settingsCursor + delta) % CFG_SETTINGS_COUNT;
        if (settingsCursor < settingsScroll) settingsScroll = settingsCursor;
        if (settingsCursor >= settingsScroll + CFG_SETTINGS_VISIBLE) settingsScroll = settingsCursor - CFG_SETTINGS_VISIBLE + 1;
    }
    if (kDown & (KEY_A | KEY_DLEFT | KEY_DRIGHT)) poke_settings_thingy(settingsCursor);
    if (kDown & KEY_B) { beep_click_sfx(); yeet_bottom_screen_to(0); }

    if (kDown & KEY_TOUCH) {
        if (touch.py <= 34) {
            beep_click_sfx(); yeet_bottom_screen_to(0);
        } else if (touch.px >= 20 && touch.px <= 294 && touch.py >= 42) {
            int visRow = (int)(((float)touch.py - (CFG_SETTINGS_START_Y - 2.0f)) / CFG_SETTINGS_ROW_H);
            int targetRow = settingsScroll + visRow;
            if (visRow >= 0 && visRow < CFG_SETTINGS_VISIBLE && targetRow >= 0 && targetRow < CFG_SETTINGS_COUNT) {
                settingsCursor = targetRow;
                poke_settings_thingy(targetRow);
            }
        }
    }
    if ((kHeld & KEY_TOUCH) && CFG_SETTINGS_COUNT > CFG_SETTINGS_VISIBLE &&
        touch.px >= 295 && touch.px <= 320 && touch.py >= 40 && touch.py <= 234) {
        float barTop = CFG_SETTINGS_START_Y - 1.0f, barH = (float)CFG_SETTINGS_VISIBLE * CFG_SETTINGS_ROW_H - 5.0f;
        float frac = fminf(fmaxf(((float)touch.py - barTop) / barH, 0.0f), 1.0f);
        int maxScroll = CFG_SETTINGS_COUNT - CFG_SETTINGS_VISIBLE;
        settingsScroll = (int)(frac * (float)maxScroll + 0.5f);
        if (settingsScroll < 0) settingsScroll = 0; else if (settingsScroll > maxScroll) settingsScroll = maxScroll;
        if (settingsCursor < settingsScroll) settingsCursor = settingsScroll;
        if (settingsCursor >= settingsScroll + CFG_SETTINGS_VISIBLE) settingsCursor = settingsScroll + CFG_SETTINGS_VISIBLE - 1;
    }
}

static void tick_deferred_covers(u64* lastTickPtr) {
    if (coverTransDir != TRANS_NONE || coverScrollCount != 0) return;
    static int cooldown = 0;
    if (cooldown > 0) { cooldown--; return; }

    struct { int* defIdx; int* curSong; C3D_Tex* tex; bool* hasTex; bool lowRes; u8 r, g, b; } jobs[4] = {
        { &deferredNextCoverIdx,  &slotSongIdx[slotNext], &coverTexNext,      &hasCoverNext,    false, 255, 60,  180 },
        { &deferredPrevCoverIdx,  &slotSongIdx[slotPrev], &coverTexPrev,      &hasCoverPrev,    false, 255, 120, 0   },
        { &deferredNext2CoverIdx, &peekNext2SongIdx,      &coverPeekNext2Tex, &hasPeekNext2Tex, true,  255, 60,  180 },
        { &deferredPrev2CoverIdx, &peekPrev2SongIdx,      &coverPeekPrev2Tex, &hasPeekPrev2Tex, true,  255, 120, 0   }
    };

    for (int j = 0; j < 4; j++) {
        int idx = *jobs[j].defIdx;
        if (idx < 0 || idx >= playCount) continue;
        *jobs[j].defIdx = -1;
        if (!playList[idx].is_dir && (*jobs[j].curSong != idx || !(*jobs[j].hasTex))) {
            static char fp[1280];
            join_path(fp, sizeof(fp), playDir, playList[idx].name);
            if (jobs[j].lowRes) grab_song_cover_64(fp, jobs[j].tex, jobs[j].hasTex, jobs[j].r, jobs[j].g, jobs[j].b);
            else grab_song_cover(fp, jobs[j].tex, jobs[j].hasTex, jobs[j].r, jobs[j].g, jobs[j].b);
            *jobs[j].curSong = idx;
            *lastTickPtr = osGetTime();
            cooldown = 4;
            break;
        }
    }
}

static void tick_visuals_and_beats(float dt) {
    static float remoteBeatNext = -1.0f;
    bool effPlaying = lanControlRemote ? lanPeerPlaying : isPlaying;
    float effTime = lanControlRemote ? lanRemoteTime : songTime;
    float effDur = lanControlRemote ? lanRemoteDuration : songDuration;

    bgScrollX += CFG_BOT_BG_SCROLL_SPD_X * dt;
    bgScrollY += CFG_BOT_BG_SCROLL_SPD_Y * dt;
    coverBgPanX = sinf(effTime * CFG_BG_PAN_SPEED_X) * CFG_BG_PAN_X_AMP;
    coverBgPanY = cosf(effTime * CFG_BG_PAN_SPEED_Y) * CFG_BG_PAN_Y_AMP;

    if (coverTransDir != TRANS_NONE) {
        float spd = (coverScrollCount > 0 && coverScrollPos + 1 < coverScrollCount) ? (CFG_TRANS_SPEED * 3.8f) : CFG_TRANS_SPEED;
        coverTransProgress += dt * spd;
        if (coverTransProgress >= 1.0f) {
            if (coverScrollPos + 1 < coverScrollCount) {
                coverScrollPos++;
                slide_cover_slot(coverScrollQueue[coverScrollPos], coverScrollDir, (coverScrollPos + 1 < coverScrollCount));
            } else {
                coverScrollCount = coverScrollPos = 0;
                coverTransProgress = 1.0f;
                coverTransDir = TRANS_NONE;
            }
        }
    }

    global10FpsTimer += dt;
    if (global10FpsTimer >= 0.10f) { global10FpsTimer = 0.0f; global10FpsFrame ^= 1; }

    if (isPlaying && !isPaused) {
        songTime += dt;
        if (currentSampleRate > 0) {
            float audioTime = (float)((double)samplesCompleted / (double)currentSampleRate);
            float diff = songTime - audioTime;
            if (diff > 0.15f || diff < -0.05f) songTime = audioTime;
        }
        if (songDuration > 0.0f && songTime > songDuration) songTime = songDuration;

        if (!isAppSuspended && lastfm_has_session) {
            lastfm_played_seconds += dt;
            if (!lastfm_scrobbled_track && lastfm_played_seconds >= 30.0f &&
                (songDuration <= 0.0f || lastfm_played_seconds >= songDuration * 0.5f || lastfm_played_seconds >= 240.0f)) {
                snitch_song_to_lastfm();
                lastfm_scrobbled_track = true;
            }
        }

        float beatPeriod = (detectedBPM > 40.0f) ? (60.0f / detectedBPM) : 0.5f;
        while (beatQueueHead != beatQueueTail) {
            float bt = pendingBeatTimes[beatQueueHead];
            if (bt > songTime) break;
            beatQueueHead = (beatQueueHead + 1) % MAX_PENDING_BEATS;
            if (!visualPhaseLocked) {
                nextVisualBeatTime = bt; visualBeatLocked = visualPhaseLocked = true; visualOffbeatStreak = 0;
            } else {
                float err = bt - nextVisualBeatTime;
                while (err > beatPeriod * 0.5f) err -= beatPeriod;
                while (err < -beatPeriod * 0.5f) err += beatPeriod;
                float aerr = fabsf(err);
                if (aerr < beatPeriod * 0.25f) { nextVisualBeatTime += err * 0.30f; visualOffbeatStreak = 0; }
                else if (aerr < beatPeriod * 0.42f) { nextVisualBeatTime += err * 0.15f; visualOffbeatStreak++; }
                else visualOffbeatStreak++;
                if (visualOffbeatStreak >= 3) { nextVisualBeatTime = bt; visualOffbeatStreak = 0; }
            }
        }
        if (!visualBeatLocked && songTime >= 0.45f) { nextVisualBeatTime = songTime; visualBeatLocked = true; }
        if (visualBeatLocked && songTime >= nextVisualBeatTime) {
            nextVisualBeatTime = ((songTime - nextVisualBeatTime) > beatPeriod * 2.0f) ? (songTime + beatPeriod) : (nextVisualBeatTime + beatPeriod);
            beatSideToggle = !beatSideToggle;
            agustinaState = beatSideToggle ? AGUSTINA_BOP_RIGHT : AGUSTINA_BOP_LEFT;
            agustinaFrame = 0; agustinaFrameTimer = 0.0f;
            beatPulseVal = 1.0f;
        }
        remoteBeatNext = -1.0f;
    } else if (lanControlRemote && lanPeerPlaying && !lanPeerPaused) {
        float rBpm = (lanRemoteBpm >= 40.0f && lanRemoteBpm <= 240.0f) ? lanRemoteBpm : 120.0f;
        float rPeriod = 60.0f / rBpm;
        if (remoteBeatNext < 0.0f || lanRemoteTime < remoteBeatNext - rPeriod * 1.5f || lanRemoteTime > remoteBeatNext + rPeriod * 2.5f) {
            remoteBeatNext = floorf(lanRemoteTime / rPeriod) * rPeriod + rPeriod;
        }
        if (lanRemoteTime >= remoteBeatNext) {
            remoteBeatNext += rPeriod;
            beatPulseVal = 1.0f;
        }
    } else {
        remoteBeatNext = -1.0f;
    }

    if (beatPulseVal > 0.0f) beatPulseVal = fmaxf(beatPulseVal - dt * 3.2f, 0.0f);

    bool hasNonEmptyLrc = (effPlaying && lrcLineCount > 0 && currentLrcIndex >= 0 && lrcLines[currentLrcIndex].text[0] != '\0');
    bool lrcEmptyNow = (effPlaying && lyricsEnabled && lrcLineCount > 0 && currentLrcIndex >= 0 && lrcLines[currentLrcIndex].text[0] == '\0');
    bool lrcLongBreakNow = false;
    if (lrcEmptyNow) {
        float startEmpty = lrcLines[currentLrcIndex].timestamp;
        for (int k = currentLrcIndex - 1; k >= 0 && lrcLines[k].text[0] == '\0'; k--) startEmpty = lrcLines[k].timestamp;
        float nextText = (effDur > 0.0f) ? effDur : (startEmpty + 20.0f);
        for (int k = currentLrcIndex + 1; k < lrcLineCount; k++) {
            if (lrcLines[k].text[0] != '\0') { nextText = lrcLines[k].timestamp; break; }
        }
        lrcLongBreakNow = ((nextText - startEmpty) > 15.0f);
    }
    if (!lanControlRemote) {
        lanLocalVisFlags = (uint8_t)((lrcEmptyNow ? 1u : 0u) | (lrcLongBreakNow ? 2u : 0u));
    } else {
        lanLocalVisFlags = 0;
    }
    bool remoteEmptyNow = (lanControlRemote && lanPeerPlaying && lyricsEnabled && !hasNonEmptyLrc && ((lanRemoteVisFlags & 1u) != 0));
    bool remoteLongBreakNow = (lanControlRemote && lanPeerPlaying && !hasNonEmptyLrc && ((lanRemoteVisFlags & 2u) != 0));
    bool targetEmptyLyrics = lrcEmptyNow || remoteEmptyNow;
    bool targetLongBreak = lightEventEnabled && (lrcLongBreakNow || remoteLongBreakNow);

    bool targetIdleDim = (afkModeEnabled && idleTimer >= 30.0f && effPlaying && !g_lastfm_login_active && bottomScreenMode == 0 && !targetLongBreak);
    bool hasActiveLyric = (effPlaying && lrcLineCount > 0 && currentLrcIndex >= 0 && lrcLines[currentLrcIndex].text[0] != '\0');
    if (!hasActiveLyric && lyricsViewMix > 0.5f) lyricsViewMix = 0.5f;

    nudge_float_to(&noLyricsFocus,     (targetEmptyLyrics || targetIdleDim) ? 1.0f : 0.0f, 2.4f, 2.8f, dt);
    nudge_float_to(&longBreakFocus,    targetLongBreak ? 1.0f : 0.0f,                      0.9f, 1.4f, dt);
    nudge_float_to(&idleDimFocus,      targetIdleDim ? 1.0f : 0.0f,                        1.4f, 2.8f, dt);
    nudge_float_to(&repeatFade,        (lanControlRemote ? lanRemoteRepeat : repeatEnabled) ? 1.0f : 0.0f, 4.5f, 4.5f, dt);
    nudge_float_to(&lyricsViewMix,     (lyricsEnabled && hasActiveLyric) ? 1.0f : 0.0f,    5.2f, 5.2f, dt);
    nudge_float_to(&menuSlideProgress, (bottomScreenMode == 0) ? 0.0f : 1.0f,              3.8f, 3.8f, dt);
    nudge_float_to(&volMenuAnim,       (volMenuOpen && bottomScreenMode == 0) ? 1.0f : 0.0f, 6.5f, 6.5f, dt);
    nudge_float_to(&volSubAnim,        volConnectSubmenu ? 1.0f : 0.0f,                    7.5f, 7.5f, dt);

    filesTabSlideX = (fabsf(filesTabSlideX) > 0.4f) ? (filesTabSlideX * expf(-dt * 15.0f)) : 0.0f;
    static char prevNoticeText[48] = "";
    static float prevNoticeTimer = 0.0f;
    if (pairNoticeTimer > 0.0f) {
        if (strcmp(prevNoticeText, pairNoticeText) != 0 || pairNoticeTimer > prevNoticeTimer + 0.05f) {
            pairNoticeElapsed = 0.0f;
            if (pairNoticeText[0] != '\0') {
                pairNoticeIsFav = false;
                float tw = measure_font_w(0.48f, pairNoticeText);
                if (tw > 106.0f) {
                    float need = 2.2f + (tw - 106.0f) / 28.0f;
                    if (need > 5.0f) need = 5.0f;
                    if (pairNoticeTimer < need) pairNoticeTimer = need;
                }
            }
            snprintf(prevNoticeText, sizeof(prevNoticeText), "%.*s", (int)(sizeof(prevNoticeText) - 1), pairNoticeText);
        }
        pairNoticeElapsed += dt;
        pairNoticeTimer = fmaxf(pairNoticeTimer - dt, 0.0f);
        if (pairNoticeTimer <= 0.0f) {
            pairNoticeIsFav = false;
            pairNoticeElapsed = 0.0f;
        }
    } else {
        prevNoticeText[0] = '\0';
        pairNoticeIsFav = false;
        pairNoticeElapsed = 0.0f;
    }
    prevNoticeTimer = pairNoticeTimer;
    float targetBrY = CFG_SETTINGS_START_Y + (float)(settingsCursor - settingsScroll) * CFG_SETTINGS_ROW_H;
    settingsBracketY += (targetBrY - settingsBracketY) * (1.0f - expf(-dt * 18.0f));

    if (agustinaState == AGUSTINA_BOP_LEFT || agustinaState == AGUSTINA_BOP_RIGHT) { //shit
        agustinaFrameTimer += dt;
        if (agustinaFrameTimer >= CFG_AGUSTINA_FRAME_TIME) {
            agustinaFrameTimer = 0.0f;
            if (++agustinaFrame > 2) { agustinaState = AGUSTINA_IDLE; agustinaFrame = 0; }
        }
    }

    if (lrcLineCount > 0 && effPlaying) {
        int oldLrc = currentLrcIndex;
        int foundLrc = -1;
        for (int i = 0; i < lrcLineCount; i++) {
            if (effTime >= lrcLines[i].timestamp) foundLrc = i;
            else break;
        }
        currentLrcIndex = foundLrc;
        if (currentLrcIndex != oldLrc && currentLrcIndex >= 0 &&
            (lyricScrollPos < 0.0f || oldLrc < 0 || abs(currentLrcIndex - oldLrc) > 2)) {
            lyricScrollPos = (float)currentLrcIndex;
        }
    }
    if (currentLrcIndex >= 0 && lyricScrollPos >= 0.0f) {
        float diff = (float)currentLrcIndex - lyricScrollPos;
        lyricScrollPos = (fabsf(diff) < 0.002f) ? (float)currentLrcIndex : (lyricScrollPos + diff * (1.0f - expf(-dt * 9.0f)));
    }
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    osSetSpeedupEnable(true);
    aptSetSleepAllowed(false);

    bool hasPtmu = R_SUCCEEDED(ptmuInit());
    bool isShellClosed = false;
    int shellPollCounter = 0, wifiPollCounter = 60, batteryPollCounter = 0;
    srand((unsigned int)osGetTime());
    poll_battery_status(hasPtmu);

    romfsInit();
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    C3D_AlphaTest(true, GPU_GREATER, 0);

    topTarget = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    botTarget = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    LightLock_Init(&audioLock);
    LightLock_Init(&lyricsLock);
    LightLock_Init(&lastfmLock);
    aptHook(&appAptHookCookie, app_apt_hook, NULL);
    hasAcService = R_SUCCEEDED(acInit());
    hasHttpcService = R_SUCCEEDED(httpcInit(0));
    make_app_dirs();
    init_lan_stuff();
    load_lastfm_cfg();

    spriteSheet = C2D_SpriteSheetLoad("romfs:/gfx/sprites.t3x");
    uiSheet = C2D_SpriteSheetLoad("romfs:/gfx/ui.t3x");
    uiSheet2 = C2D_SpriteSheetLoad("romfs:/gfx/ui2.t3x");
    init_font_stuff();

    float loadingAnimTime = 0.0f;
    step_loading_splash(&loadingAnimTime, 2);
    load_agustina_mod();
    step_loading_splash(&loadingAnimTime, 2);

    if (R_FAILED(ndspInit())) {
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            C2D_TargetClear(topTarget, C2D_Color32(0, 0, 0, 255));
            C2D_TargetClear(botTarget, C2D_Color32(0, 0, 0, 255));
            C2D_SceneBegin(topTarget);
            draw_font_mid(200.0f, 84.0f,  0.45f, C2D_Color32(255, 255, 255, 255), "ndspInit() not found,");
            draw_font_mid(200.0f, 112.0f, 0.38f, C2D_Color32(255, 255, 255, 255), "missing sdmc:/3ds/dspfirm.cdc");
            draw_font_mid(200.0f, 142.0f, 0.36f, C2D_Color32(255, 255, 255, 255), "press start to exit,");
            C2D_SceneBegin(botTarget);
            C3D_FrameEnd(0);
        }
        return 1;
    }

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspSetClippingMode(NDSP_CLIP_SOFT);
    ndspSetMasterVol(1.0f);
    init_pause_bgm();
    init_sfx_stuff();
    init_audio_stuff();
    step_loading_splash(&loadingAnimTime, 2);

    audioThreadRun = true;
    audioThread = threadCreate(audio_thread_entry, NULL, 48 * 1024, 0x2E, -2, false);
    lyricsThreadRun = true;
    lyricsThread = threadCreate(fnf_lyrics_slave, NULL, 32 * 1024, 0x3A, -1, false);

    char lastSongName[512] = "";
    float restoredPos = 0.0f;
    load_my_state(lastSongName, sizeof(lastSongName), &restoredPos);
    if (shuffleEnabled) fileSortMode = 4;
    repeatFade = repeatEnabled ? 1.0f : 0.0f;

    bool hpInit = false;
    if (R_SUCCEEDED(DSP_GetHeadphoneStatus(&hpInit))) headphonesConnected = hpInit;
    prevHeadphonesConnected = headphonesConnected;
    volumeGain = headphonesConnected ? headphoneVolumeGain : speakerVolumeGain;

    allFileList = (FileEntry*)calloc(MAX_FILES, sizeof(FileEntry));
    fileList    = (FileEntry*)calloc(MAX_FILES, sizeof(FileEntry));
    playList    = (FileEntry*)calloc(MAX_FILES, sizeof(FileEntry));

    open_dir_list(currentDir);
    int initPlayIdx = -1;
    sync_play_queue(lastSongName, &initPlayIdx);
    bool matchedSavedSong = (initPlayIdx >= 0);
    if (initPlayIdx < 0 && playCount > 0) initPlayIdx = 0;
    if (initPlayIdx >= 0 && initPlayIdx < playCount) {
        playingFileIdx = initPlayIdx;
        for (int i = 0; i < fileCount; i++) {
            if (!fileList[i].is_dir && strcmp(fileList[i].name, playList[initPlayIdx].name) == 0) {
                selectedFile = i;
                if (selectedFile >= CFG_LIST_VISIBLE_ROWS) {
                    scrollOffset = selectedFile - (CFG_LIST_VISIBLE_ROWS / 2);
                    int maxScroll = fileCount - CFG_LIST_VISIBLE_ROWS;
                    if (scrollOffset > maxScroll) scrollOffset = maxScroll;
                    if (scrollOffset < 0) scrollOffset = 0;
                }
                break;
            }
        }
        char previewPath[1280];
        join_path(previewPath, sizeof(previewPath), playDir, playList[initPlayIdx].name);
        peek_track_info(previewPath, playList[initPlayIdx].name);
        if (matchedSavedSong && restoredPos > 0.0f && songDuration > 1.0f) {
            if (restoredPos > songDuration - 0.5f) restoredPos = songDuration - 0.5f;
            songTime = savedResumePos = restoredPos;
        }
    }
    step_loading_splash(&loadingAnimTime, 2);
    refresh_the_3_covers();
    step_loading_splash(&loadingAnimTime, 18);

    float startupFade = 1.0f;
    u64 lastTick = osGetTime();

    while (aptMainLoop()) {
        if (++headphonePollCounter >= 15) {
            headphonePollCounter = 0;
            bool hp = false;
            if (R_SUCCEEDED(DSP_GetHeadphoneStatus(&hp))) {
                if (hp != prevHeadphonesConnected) {
                    if (prevHeadphonesConnected) headphoneVolumeGain = volumeGain;
                    else speakerVolumeGain = volumeGain;
                    headphonesConnected = prevHeadphonesConnected = hp;
                    volumeGain = headphonesConnected ? headphoneVolumeGain : speakerVolumeGain;
                    appStateDirty = true;
                } else {
                    headphonesConnected = hp;
                }
            }
            if (!headphonesConnected && volumeGain > 1.0f) volumeGain = speakerVolumeGain = 1.0f;
        }

        if (hasPtmu && (++shellPollCounter >= 10 || isShellClosed)) {
            shellPollCounter = 0;
            u8 shellOpen = 1;
            if (R_SUCCEEDED(PTMU_GetShellState(&shellOpen))) {
                if (shellOpen == 0 && !isShellClosed) {
                    isShellClosed = true;
                    toggle_3ds_screens_pls(false);
                } else if (shellOpen == 1 && isShellClosed) {
                    isShellClosed = false;
                    toggle_3ds_screens_pls(true);
                    lastTick = osGetTime();
                }
            }
        }

        if (seamlessRepeatWrapped) {
            seamlessRepeatWrapped = false;
            songTime = (currentSampleRate > 0) ? (float)((double)samplesCompleted / (double)currentSampleRate) : 0.0f;
            currentLrcIndex = -1; lyricScrollPos = -1.0f;
            lastDetectedBeatTime = nextVisualBeatTime = 0.0f;
            lastfm_scrobbled_track = false; lastfm_played_seconds = 0.0f;
            lastfm_track_start_ts = (u32)time(NULL);
            if (lastfm_has_session && !isAppSuspended) tell_lastfm_im_listening();
        }

        if (trackFinished) {
            trackFinished = false;
            int curIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
            if (repeatEnabled) play_queue_idx(curIdx, TRANS_NONE);
            else { int nIdx = find_next_song(curIdx, 1); if (nIdx >= 0) play_queue_idx(nIdx, TRANS_NEXT); }
            lastTick = osGetTime();
        }

        if (isShellClosed) {
            u64 curTick = osGetTime();
            float dt = fminf((float)(curTick - lastTick) / 1000.0f, 0.05f);
            lastTick = curTick;
            if (isPlaying && !isPaused && currentSampleRate > 0) {
                songTime = (float)((double)samplesCompleted / (double)currentSampleRate);
                if (songDuration > 0.0f && songTime > songDuration) songTime = songDuration;
            }
            tick_pause_bgm(dt);
            tick_lan_stuff(dt, &lastTick);
            hidScanInput();
            handle_lr_buttons(hidKeysDown(), hidKeysHeld(), dt, &lastTick);
            if (appStateDirty && (appStateSaveTimer += dt) >= 2.0f) { appStateSaveTimer = 0.0f; save_my_state(); }
            pump_audio_fallback();
            svcSleepThread(16 * 1000 * 1000LL);
            continue;
        }

        if (hasPtmu && ++batteryPollCounter >= 60) { batteryPollCounter = 0; poll_battery_status(hasPtmu); }
        if (hasAcService && ++wifiPollCounter >= 60) {
            wifiPollCounter = 0;
            u32 wifiStatus = 0;
            bool prevWifi = isWifiConnected;
            isWifiConnected = (R_SUCCEEDED(ACU_GetStatus(&wifiStatus)) && wifiStatus == 3);
            if (isWifiConnected && !prevWifi && lastfm_has_session) lastfm_dump_offline_shit();
        }

        hidScanInput();
        u32 kDown = hidKeysDown(), kHeld = hidKeysHeld();
        touchPosition touch;
        hidTouchRead(&touch);
        if (kDown & KEY_START) break;

        u64 curTick = osGetTime();
        float dt = fminf((float)(curTick - lastTick) / 1000.0f, 0.05f);
        lastTick = curTick;
        uiElapsedTime += dt;

        tick_pause_bgm(dt);
        tick_lan_stuff(dt, &lastTick);
        tick_touch_stars(dt);
        if (agustinaSquashTime > 0.0f && (agustinaSquashTime += dt) >= 0.20f) agustinaSquashTime = 0.0f;
        if ((kDown & KEY_TOUCH) && (touch.px != 0 || touch.py != 0)) pop_touch_stars((float)touch.px, (float)touch.py);

        u32 idleMask = ~(u32)(KEY_L | KEY_R);
        bool anyActivePlay = lanControlRemote ? (lanPeerPlaying && !lanPeerPaused) : isPlaying;
        if (lanTxActive || (kDown & idleMask) || (kHeld & idleMask) || touch.px || touch.py || !anyActivePlay || g_lastfm_login_active || bottomScreenMode != 0) {
            idleTimer = 0.0f;
        } else {
            idleTimer += dt;
        }

        bool reloadLrc = false;
        char reloadPath[1024] = "";
        LightLock_Lock(&lyricsLock);
        if (downloadedLrcReady) {
            downloadedLrcReady = false;
            reloadLrc = true;
            snprintf(reloadPath, sizeof(reloadPath), "%s", activeLyricsPath[0] ? activeLyricsPath : currentTrackPath);
        }
        LightLock_Unlock(&lyricsLock);
        if (reloadLrc && (isPlaying || lanControlRemote) && reloadPath[0] != '\0') {
            load_lrc_shit(reloadPath);
            currentLrcIndex = -1;
            lyricScrollPos = -1.0f;
        }

        tick_visuals_and_beats(dt);
        peek_selected_song(dt);

        if ((kDown & KEY_X) && bottomScreenMode == 0) { beep_click_sfx(); lyricsEnabled = !lyricsEnabled; appStateDirty = true; }
        if (kDown & KEY_Y) {
            beep_click_sfx();
            yeet_bottom_screen_to((bottomScreenMode == 0) ? 1 : 0);
            volHoldDir = trackHoldDir = listHoldDir = 0;
            trackDidSeek = false;
            listHoldTime = listRepeatTimer = 0.0f;
        }

        wheelTouchSprite = ui_sprites_control1_idx;
        if (bottomScreenMode == 0) handle_player_input(kDown, kHeld, touch, dt, &lastTick);
        else if (bottomScreenMode == 1) handle_files_input(kDown, kHeld, touch, dt, &lastTick);
        else handle_settings_input(kDown, kHeld, touch);

        pump_audio_fallback();
        if (sysTextBuf) C2D_TextBufClear(sysTextBuf);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);

        if (g_lastfm_login_active) {
            if (kDown & KEY_B) {
                beep_click_sfx();
                g_lastfm_login_active = false;
            } else if (g_lastfm_login_done) {
                if ((lfm_done_timer += dt) >= 1.5f) g_lastfm_login_active = false;
            } else if (lfm_qr_ready && (lfm_poll_timer += dt) >= 2.5f) {
                lfm_poll_timer = 0.0f;
                if (check_lastfm_qr() < 0) snprintf(g_lastfm_login_status, sizeof(g_lastfm_login_status), "Auth err");
            }
        }

        draw_top_screen();
        draw_bottom_screen();
        if (startupFade > 0.0f) {
            loadingAnimTime += dt;
            u8 fadeAlpha = (u8)(startupFade * 255.0f);
            C2D_SceneBegin(topTarget);
            C2D_DrawRectSolid(0.0f, 0.0f, 0.98f, 400.0f, 240.0f, C2D_Color32(0, 0, 0, fadeAlpha));
            draw_boing_loading(12.0f, 206.0f, 0.45f, loadingAnimTime, fadeAlpha);
            C2D_SceneBegin(botTarget);
            C2D_DrawRectSolid(0.0f, 0.0f, 0.98f, 320.0f, 240.0f, C2D_Color32(0, 0, 0, fadeAlpha));
            startupFade = fmaxf(startupFade - dt * 2.8f, 0.0f);
        }
        C3D_FrameEnd(0);

        tick_deferred_covers(&lastTick);
        if (appStateDirty && (appStateSaveTimer += dt) >= 2.0f) { appStateSaveTimer = 0.0f; save_my_state(); }
    }

    save_my_state();
    isAppSuspended = true;
    lyricsThreadRun = false;
    bool lyricsJoined = true;
    if (lyricsThread) {
        if (R_SUCCEEDED(threadJoin(lyricsThread, 3000000000ULL))) threadFree(lyricsThread);
        else lyricsJoined = false;
        lyricsThread = NULL;
    }
    audioThreadRun = false;
    if (audioThread) {
        if (R_SUCCEEDED(threadJoin(audioThread, 2000000000ULL))) threadFree(audioThread);
        audioThread = NULL;
    }

    nuke_audio_stuff();
    nuke_sfx_stuff();
    nuke_filezz_caches();
    free(allFileList); allFileList = NULL;
    free(fileList);    fileList = NULL;
    free(playList);    playList = NULL;

    nuke_cover_textures();
    nuke_ui_textures();
    nuke_font_stuff();
    if (uiSheet2) C2D_SpriteSheetFree(uiSheet2);
    if (uiSheet) C2D_SpriteSheetFree(uiSheet);
    if (spriteSheet) C2D_SpriteSheetFree(spriteSheet);

    C2D_Fini();
    C3D_Fini();
    ndspExit();
    nuke_lan_stuff();
    if (hasHttpcService && lyricsJoined) httpcExit();
    if (hasAcService) acExit();
    aptUnhook(&appAptHookCookie);
    if (isShellClosed) toggle_3ds_screens_pls(true);
    if (hasPtmu) ptmuExit();
    aptSetSleepAllowed(true);
    gfxExit();
    romfsExit();
    return 0;
}
