//dont know what to listen? listen to femtanyl! o-or.. rick and morty soundtrack!
#ifndef APP_STATE_H
#define APP_STATE_H

#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
#include <math.h>

#include <tremor/ivorbisfile.h> //someone is rlly watching this?
#include <opus/opusfile.h>

#include "sprites.h"
#include "ui_sprites.h"
#include "ui2_sprites.h"
#include "qrcodegen.h"
#include "m4a_demux.h"
#include "neaacdec.h"

#define CFG_QUAD_X0             22.0f
#define CFG_QUAD_Y0             26.0f
#define CFG_QUAD_X1             142.0f
#define CFG_QUAD_Y1             64.0f
#define CFG_QUAD_X2             142.0f
#define CFG_QUAD_Y2             172.0f
#define CFG_QUAD_X3             22.0f
#define CFG_QUAD_Y3             206.0f

#define CFG_PERSPECTIVE_SLICES  16      // fun
#define CFG_SUBPIXEL_OVERLAP    0.95f
#define CFG_COVER_SHADOW_OFF_X  4.0f
#define CFG_COVER_SHADOW_OFF_Y  4.0f
#define CFG_COVER_SHADOW_ALPHA  160

#define CFG_PEEK_TOP_X          82.0f
#define CFG_PEEK_TOP_Y          -14.0f
#define CFG_PEEK_BOT_X          82.0f
#define CFG_PEEK_BOT_Y          222.0f
#define CFG_PEEK_COVER_SCALE    0.70f
#define CFG_PEEK_COVER_ALPHA    180
#define CFG_COVER_HALF_SIZE     44.0f

#define CFG_TRANS_SPEED         2.8f

#define CFG_DEPTH_BG_BLUR       0.05f
#define CFG_DEPTH_BG_DIMMER     0.08f
#define CFG_DEPTH_PEEK_COVERS   0.25f
#define CFG_DEPTH_TRANS_OLD     0.35f
#define CFG_DEPTH_COVER_SHADOW  0.40f
#define CFG_DEPTH_COVER_MAIN    0.45f
#define CFG_DEPTH_WAVEFORM      0.65f
#define CFG_DEPTH_PLAYHEAD      0.70f
#define CFG_DEPTH_TEXTS         0.85f

#define CFG_BG_PAN_X_AMP        15.0f
#define CFG_BG_PAN_Y_AMP        8.0f
#define CFG_BG_PAN_SPEED_X      0.25f
#define CFG_BG_PAN_SPEED_Y      0.18f

#define CFG_LYRICS_CENTER_X     275.0f
#define CFG_LYRICS_ACTIVE_Y     88.0f
#define CFG_LYRICS_NEXT_Y       128.0f
#define CFG_LYRICS_ACTIVE_SCALE 0.52f
#define CFG_LYRICS_SUB_SCALE    0.38f
#define CFG_LYRICS_MAX_WIDTH    225.0f

#define CFG_CLOCK_X             316.0f
#define CFG_CLOCK_Y             8.0f
#define CFG_CLOCK_SCALE         0.48f
#define CFG_WIFI_ICON_X         298.0f
#define CFG_WIFI_ICON_Y         16.0f
#define CFG_WIFI_ICON_SCALE     0.36f
#define CFG_BATTERY_ICON_X      372.0f
#define CFG_BATTERY_ICON_Y      31.0f
#define CFG_BATTERY_ICON_SCALE  0.33f
#define CFG_CHARGING_ICON_X     355.0f
#define CFG_CHARGING_ICON_Y     31.0f
#define CFG_CHARGING_ICON_SCALE 0.22f

#define CFG_TIME_COUNTER_X      276.0f
#define CFG_TIME_COUNTER_Y      186.0f
#define CFG_TIME_COUNTER_SCALE  0.54f

#define CFG_META_ICONS_X        172.0f
#define CFG_META_ICON_SONG_Y    52.0f
#define CFG_META_ICON_ARTIST_Y  90.0f
#define CFG_META_ICON_ALBUM_Y   125.0f
#define CFG_META_ICONS_SCALE    0.75f

#define CFG_META_TEXT_X         190.0f
#define CFG_META_TEXT_WIDTH     198.0f
#define CFG_META_TITLE_Y        40.0f
#define CFG_META_TITLE_SCALE    0.70f
#define CFG_META_ARTIST_Y       76.0f
#define CFG_META_ARTIST_SCALE   0.50f
#define CFG_META_ALBUM_Y        112.0f
#define CFG_META_ALBUM_SCALE    0.50f

#define CFG_WAVE_CENTER_Y       230.0f
#define CFG_WAVE_START_X        10.0f
#define CFG_WAVE_MAX_HEIGHT     24.0f
#define CFG_WAVE_BAR_STEP       4
#define CFG_WAVE_BAR_WIDTH      3.0f
#define CFG_PLAYHEAD_WIDTH      2.5f

#define CFG_BOT_BG_SCROLL_SPD_X 25.0f
#define CFG_BOT_BG_SCROLL_SPD_Y 25.0f

#define CFG_AGUSTINA_X          244.0f
#define CFG_AGUSTINA_Y          112.0f
#define CFG_AGUSTINA_SCALE_X    1.26f
#define CFG_AGUSTINA_SCALE_Y    1.26f
#define CFG_AGUSTINA_FRAME_TIME 0.08f

#define CFG_WHEEL_CENTER_X      82.0f
#define CFG_WHEEL_CENTER_Y      114.0f
#define CFG_WHEEL_SCALE         1.28f
#define CFG_WHEEL_INNER_RADIUS  30.0f
#define CFG_WHEEL_OUTER_RADIUS  83.0f

#define CFG_VOL_ICON_X          18.0f
#define CFG_VOL_ICON_Y          13.0f
#define CFG_VOL_ICON_SCALE      0.48f
#define CFG_VOL_TEXT_X          32.0f
#define CFG_VOL_TEXT_Y          5.0f
#define CFG_VOL_TEXT_SCALE      0.46f

//funkn with hitler :joy
#define CFG_REPEAT_ICON_X       98.0f
#define CFG_REPEAT_ICON_Y       13.0f
#define CFG_REPEAT_ICON_SCALE   0.42f

#define CFG_SHUFFLE_ICON_X      138.0f
#define CFG_SHUFFLE_ICON_Y      13.0f
#define CFG_SHUFFLE_ICON_SCALE  0.44f
#define CFG_MODE_BTN_HIT_RADIUS 18.0f

#define CFG_LIST_FOLDER_ICON_X  300.0f
#define CFG_LIST_FOLDER_ICON_Y  48.0f
#define CFG_LIST_DIR_TEXT_X     170.0f
#define CFG_LIST_DIR_TEXT_Y     40.0f
#define CFG_LIST_VISIBLE_ROWS   7
#define CFG_LIST_ROW_START_Y    44.0f
#define CFG_LIST_ROW_HEIGHT     27.0f
#define CFG_LIST_TEXT_SCALE     0.38f
#define CFG_LIST_BOX_X          4.0f
#define CFG_LIST_BOX_WIDTH      148.0f
#define CFG_LIST_BOX_HEIGHT     23.0f
#define CFG_LIST_CURSOR_X       12.0f
#define CFG_LIST_CURSOR_SCALE   0.42f
#define CFG_LIST_SCROLL_X       154.0f
#define CFG_LIST_TEXT_X         24.0f
#define CFG_LIST_TEXT_Y_OFFSET  0.0f
#define CFG_LIST_ROW_ICON_H     15.0f
#define CFG_LIST_ICON_Y_OFFSET  5.0f
#define CFG_LIST_ICON_GAP       4.0f
#define CFG_LIST_BAR_DEPTH      0.72f
#define CFG_LIST_ICON_DEPTH     0.78f

#define CFG_SETTINGS_COUNT      7
#define CFG_SETTINGS_VISIBLE    6
#define CFG_SETTINGS_START_Y    46.0f
#define CFG_SETTINGS_ROW_H      31.0f

#define APP_DATA_DIR        "sdmc:/3ds/FRTN"
#define APP_INNER_DATA_DIR  APP_DATA_DIR "/data"
#define STATE_CFG_PATH      APP_INNER_DATA_DIR "/state.cfg"
#define COVER_CACHE_DIR     APP_DATA_DIR "/cache"
#define MODS_DIR            APP_DATA_DIR "/mods"
#define LASTFM_CFG_PATH     APP_INNER_DATA_DIR "/lastfm.cfg"
#define LASTFM_QUEUE_PATH   APP_INNER_DATA_DIR "/lfm_queue.txt"
#define FAVS_M3U_PATH       APP_INNER_DATA_DIR "/favs.m3u8"
#define RECENT_TXT_PATH     APP_INNER_DATA_DIR "/recent.txt"
#define TAG_CACHE_PATH      APP_INNER_DATA_DIR "/tags.cache"
#define PLAYLISTS_DIR       APP_DATA_DIR "/playlists"
#define REMOTE_LRC_DIR      COVER_CACHE_DIR "/remote_lrc"
#define LASTFM_WORKER_BASE  "http://mycoollyricsapi.kirb2109.workers.dev"
#define LRCLIB_WORKER_BASE  LASTFM_WORKER_BASE

#define MAX_RECENT_SONGS    32
#define MAX_FILES           3000
#define MAX_LRC_LINES       512
#define MAX_PENDING_BEATS   64
#define MAX_MANAGED_PLAYLISTS 64
#define MAX_3DS_PHOTOS      256
#define MAX_PAIRED_DEVICES  16
#define MAX_NEARBY_DEVICES  16

#define AUDIO_CHANNEL       0
#define NUM_WAVE_BUFS       6
#define SAMPLES_PER_BUF     4096
#define STREAM_BUF_SIZE     (SAMPLES_PER_BUF * 2 * sizeof(int16_t))
#define FILE_READ_CHUNK     (32 * 1024)
#define NUM_WAVE_SAMPLES    380

#define PAUSE_BGM_CHANNEL   1
#define PAUSE_NUM_BUFS      4
#define PAUSE_BUF_FRAMES    4096
#define SQUASH_SFX_CHANNEL  2
#define SQUASH_SFX_VOICES   6
#define CLICK_SFX_CHANNEL   8
#define CLICK_SFX_VOICES    4
#define VOL_SFX_CHANNEL     12
#define VOL_SFX_VOICES      4
#define HI_SFX_CHANNEL      16
#define HI_SFX_VOICES       1
#define GOODBYE_SFX_CHANNEL 17
#define GOODBYE_SFX_VOICES  1

typedef enum {
    FORMAT_NONE,
    FORMAT_MP3,
    FORMAT_WAV,
    FORMAT_FLAC, //i wanna kill you
    FORMAT_OGG,
    FORMAT_OPUS,
    FORMAT_M4A,
    FORMAT_AAC
} AudioFormat;

typedef enum {
    AGUSTINA_NOTHING,
    AGUSTINA_BOP_LEFT,
    AGUSTINA_BOP_RIGHT,
    AGUSTINA_IDLE
} AgustinaState;

typedef struct {
    char name[256];
    bool is_dir;
    bool is_playlist;
} FileEntry;

typedef struct {
    float timestamp;
    char text[256];
} LrcLine;

typedef struct {
    char songPath[1024];
    char title[256];
    char artist[256];
    char album[256];
    int durationSec;
    uint32_t generation;
    u64 enqueueTimeMs;
} LyricsFetchJob;

typedef enum {
    TRANS_NONE, //i love transfems
    TRANS_NEXT,
    TRANS_PREV
} TransitionDir;

typedef struct {
    char name[128];
    char path[512];
    char imagePath[256];
    int trackCount;
} PlaylistInfo;

typedef enum {
    DEV_TYPE_3DS = 0,
    DEV_TYPE_PC = 1,
    DEV_TYPE_WII = 2,
    DEV_TYPE_PHONE = 3
} FrDeviceType;

typedef struct {
    char id[16];
    FrDeviceType type;
    char name[40];
    char ip[40];
    int port;
    bool customName;
    bool online;
    bool playing;
    bool paused;
    u64 lastSeenMs;
} FrDevice;

// math helperzz!
static inline float smooth_curve(float t) {
    return t * t * (3.0f - 2.0f * t);
}

static inline void nudge_float_to(float* val, float target, float upSpeed, float downSpeed, float dt) {
    if (*val < target) {
        *val += dt * upSpeed;
        if (*val > target) *val = target;
    } else if (*val > target) {
        *val -= dt * downSpeed;
        if (*val < target) *val = target;
    }
}

//i dont rlly wanna rename all 
extern C3D_Tex customAgustinaTex[10];
extern Tex3DS_SubTexture customAgustinaSubtex[10];
extern bool hasCustomAgustina[10];

// audioo sync
extern volatile uint64_t samplesCompleted;
extern volatile uint64_t samplesFed;
extern volatile bool trackFinished;
extern volatile bool seamlessRepeatWrapped;

extern float pendingBeatTimes[MAX_PENDING_BEATS];
extern volatile int beatQueueHead;
extern volatile int beatQueueTail;
extern float beatLpBass;
extern float lastDetectedBeatTime;
extern float nextVisualBeatTime;
extern bool visualBeatLocked;
extern bool visualPhaseLocked;
extern int visualOffbeatStreak;
extern bool beatSideToggle;
extern bool hasTrackBpmTag;

extern Thread audioThread;
extern volatile bool audioThreadRun;
extern LightLock audioLock;
extern volatile bool isAppSuspended;
extern aptHookCookie appAptHookCookie;

extern volatile bool isPlaying;
extern volatile bool isPaused;
extern char currentTrackPath[1024];
extern char currentTrackName[256];
extern char currentTrackTitle[256];
extern char currentTrackArtist[256];
extern char currentTrackAlbum[256];
extern int currentSampleRate;
extern int currentChannels;
extern float volumeGain;
extern bool headphonesConnected;
extern int headphonePollCounter;
extern bool bottomWaveThingyMode;
extern bool lrControlsLocked;
extern int deferredPrevCoverIdx;
extern int deferredNextCoverIdx;
extern volatile float songTime;
extern float songDuration;
extern float detectedBPM;

extern float fullSongWaveform[NUM_WAVE_SAMPLES];

// lyrics shittt
extern LrcLine lrcLines[MAX_LRC_LINES];
extern int lrcLineCount;
extern int currentLrcIndex;
extern float lyricScrollPos;
extern bool lyricsEnabled;

extern Thread lyricsThread;
extern volatile bool lyricsThreadRun;
extern LightLock lyricsLock;
extern LyricsFetchJob pendingLyricsJob;
extern volatile bool hasPendingLyricsJob;
extern volatile bool downloadedLrcReady;
extern char activeLyricsPath[1024];
extern volatile uint32_t currentTrackGeneration;
extern bool hasAcService;
extern bool hasHttpcService;
extern bool isWifiConnected;
extern char lyricsDebugStatus[24];

// a lot of bullshit for the lastfm integ
extern char lastfm_session_key[128];
extern char lastfm_username[64];
extern bool lastfm_has_session;
extern bool lastfm_scrobbled_track;
extern float lastfm_played_seconds;
extern u32 lastfm_track_start_ts;
extern s32 lastfm_utc_offset;
extern bool lastfm_has_utc_offset;
extern LightLock lastfmLock;

extern bool lfm_qr_ready;
extern float lfm_poll_timer;
extern float lfm_done_timer;
extern bool g_lastfm_login_active;
extern bool g_lastfm_login_done;
extern char g_lastfm_login_status[64];

// the best file browser eva
extern FileEntry* allFileList;
extern int allFileCount;
extern FileEntry* fileList;
extern int fileCount;
extern int selectedFile;
extern int scrollOffset;
extern char currentDir[1024];
extern FileEntry* playList;
extern int playCount;
extern char playDir[1024];
extern float savedResumePos;
extern char searchFilter[64];
extern float uiElapsedTime;

// gcoevrss
extern C3D_RenderTarget* topTarget;
extern C3D_RenderTarget* botTarget;
extern C2D_SpriteSheet spriteSheet;
extern C2D_SpriteSheet uiSheet;
extern C2D_SpriteSheet uiSheet2;
void draw_back_icon_3ds(float cx, float cy, float targetPx, float depth, u32 col);
extern C2D_TextBuf sysTextBuf;

extern C3D_Tex coverTextures[4];
extern C3D_Tex coverBlurTextures[4];
extern C3D_Tex coverPeekNext2Tex;
extern C3D_Tex coverPeekPrev2Tex;
extern bool hasPeekNext2Tex;
extern bool hasPeekPrev2Tex;
extern int peekNext2SongIdx;
extern int peekPrev2SongIdx;
extern int deferredNext2CoverIdx;
extern int deferredPrev2CoverIdx;
extern Tex3DS_SubTexture cover64Subtex;
extern Tex3DS_SubTexture coverSubtex;
extern Tex3DS_SubTexture coverBlurSubtex;
extern bool hasCoverTex[4];
extern int slotSongIdx[4];
extern uint8_t coverAvgR[4];
extern uint8_t coverAvgG[4];
extern uint8_t coverAvgB[4];
extern int slotCurrent;
extern int slotPrev;
extern int slotNext;
extern int slotOld;

#define coverTexCurrent     (coverTextures[slotCurrent])
#define coverBlurTexCurrent (coverBlurTextures[slotCurrent])
#define coverTexPrev        (coverTextures[slotPrev])
#define coverTexNext        (coverTextures[slotNext])
#define coverTexOld         (coverTextures[slotOld])
#define hasCoverCurrent     (hasCoverTex[slotCurrent])
#define hasCoverPrev        (hasCoverTex[slotPrev])
#define hasCoverNext        (hasCoverTex[slotNext])
#define hasCoverOld         (hasCoverTex[slotOld])

extern TransitionDir coverTransDir;
extern float coverTransProgress;
extern int playingFileIdx;
extern int coverScrollQueue[8];
extern int coverScrollCount;
extern int coverScrollPos;
extern TransitionDir coverScrollDir;
extern float coverBgPanX;
extern float coverBgPanY;
extern float noLyricsFocus;
extern float longBreakFocus;
extern float idleDimFocus;
extern float idleTimer;
extern float repeatFade;
extern float lyricsViewMix;
extern float speakerVolumeGain;
extern float headphoneVolumeGain;
extern bool prevHeadphonesConnected;
extern float beatPulseVal;

// AGUSTINA
extern AgustinaState agustinaState;
extern int agustinaFrame;
extern float agustinaFrameTimer;
extern float agustinaSquashTime;
extern u8 batteryLevel;
extern bool batteryCharging;
extern int global10FpsFrame;
extern float global10FpsTimer;
extern float bgScrollX;
extern float bgScrollY;

extern int bottomScreenMode;
extern int activeSubMenu;
extern float menuSlideProgress;
extern int filesTab;
extern float filesTabSlideX;
extern int fileSortMode;
extern bool inPlaylistView;
extern char activePlaylistPath[1024];
extern bool volMenuOpen;
extern float volMenuAnim;
extern bool volConnectSubmenu;
extern float volSubAnim;
extern int volDeviceScroll;
extern int volNearbyScroll;
extern float pairNoticeTimer;
extern char pairNoticeText[48];
extern bool pairNoticeIsFav;
extern float pairNoticeElapsed;
extern C3D_Tex plAddCoverTex;
extern bool hasPlAddCoverTex;
extern int settingsCursor;
extern int settingsScroll;
extern float settingsBracketY;
extern bool uiSfxEnabled;
extern bool afkModeEnabled;
extern bool lightEventEnabled;
extern bool pauseBgmEnabled;
extern bool touchStarsEnabled;
extern C3D_Tex filesPreviewTex;
extern bool hasFilesPreviewTex;
extern int filesPreviewIdx;
extern char filesPreviewDir[1024];
extern char filesPreviewTitle[256];
extern char filesPreviewArtist[256];
extern char filesPreviewAlbum[256];
extern bool filesPreviewIsDir;
extern bool filesPreviewIsFav;
extern bool filesPreviewHasPlCover;
extern float filesPreviewDebounce;
extern int wheelTouchSprite;
extern bool repeatEnabled;
extern bool shuffleEnabled;
extern bool appStateDirty;

extern bool plPickerOpen;
extern char plPickerTrackPath[512];
extern char plPickerTrackTitle[128];
extern PlaylistInfo plPickerList[MAX_MANAGED_PLAYLISTS];
extern int plPickerCount;
extern int plPickerSel;
extern int plPickerScroll;
extern bool photoPickerOpen;
extern char photoPickerTargetPl[512];
extern char photoPickerPaths[MAX_3DS_PHOTOS][256];
extern int photoPickerCount;
extern int photoPickerSel;
extern int photoPickerScroll;
extern C3D_Tex photoPreviewTex;
extern bool hasPhotoPreviewTex;
extern int photoPreviewLoadedIdx;
extern bool plAddSongMode;
extern char plAddSongTargetPath[512];
extern char plAddSongTargetName[128];

// the devices thing
extern char myDeviceId[16];
extern char myDeviceName[40];
extern char lanLocalIp[40];
extern FrDevice pairedDevices[MAX_PAIRED_DEVICES];
extern int pairedDeviceCount;
extern FrDevice nearbyDevices[MAX_NEARBY_DEVICES];
extern int nearbyDeviceCount;
extern int activeRemoteIdx;
extern volatile bool lanPeerPlaying;
extern volatile bool lanPeerPaused;
extern volatile bool lanControlRemote;
extern FrDeviceType lanActiveRemoteType;
extern char lanRemoteTitle[256];
extern char lanRemoteArtist[256];
extern char lanRemoteAlbum[256];
extern float lanRemoteTime;
extern float lanRemoteDuration;
extern float lanRemoteVolume;
extern bool lanRemoteRepeat;
extern bool lanRemoteShuffle;
extern float lanRemoteBpm;
extern uint8_t lanLocalVisFlags;
extern uint8_t lanRemoteVisFlags;
extern C3D_Tex lanCoverTex;
extern C3D_Tex lanCoverBlurTex;
extern Tex3DS_SubTexture lanCoverSubtex;
extern bool hasLanCoverTex;
extern bool hasLanCoverBlurTex;
extern uint8_t lanCoverAvgR;
extern uint8_t lanCoverAvgG;
extern uint8_t lanCoverAvgB;
extern volatile bool lanTxActive;
extern volatile bool lanTxIsUpload;
extern volatile float lanTxProgress;
extern bool lanTxShowCover;
extern C3D_Tex lanTxCoverTex;
extern C3D_Tex lanTxGrayTex;
extern C3D_Tex lanTxBlurTex;
extern bool hasLanTxCoverTex;
extern bool hasLanTxGrayTex;
extern bool hasLanTxBlurTex;
extern char lanTxTitle[128];
extern char lanTxArtist[128];
extern char lanTxAlbum[128];

// state saving
void save_my_state(void);
void flag_state_dirty(void);

// helper shit
bool has_extension(const char* fn, const char* ext);
bool str_has_nocase(const char* haystack, const char* needle);
uint64_t hash_path_fnv64(const char* s);
void make_app_dirs(void);
SwkbdButton prompt_swkbd_thingy(const char* hint, const char* leftBtn, const char* rightBtn,
                                int maxChars, char* ioBuf, size_t bufSz, u64* lastTickPtr);
void nuke_weird_utf8_chars(const char* src, char* dst, size_t dstSize);
void chop_ext_copy(const char* src, char* dst, size_t dstSize);
void chop_utf8_chars(const char* src, char* dst, size_t dstSize, int maxChars);
void init_font_stuff(void);
void nuke_font_stuff(void);
float measure_font_w(float scale, const char* str);
void draw_font_z(float x, float y, float z, float scale, u32 color, const char* str);
void draw_font(float x, float y, float scale, u32 color, const char* str);
void draw_font_mid(float cx, float y, float scale, u32 color, const char* str);
void draw_scrolling_text_z(float x, float y, float z, float maxW, float scale, u32 color, const char* str, float elapsed);
void draw_scrolling_text(float x, float y, float maxW, float scale, u32 color, const char* str, float elapsed);
float how_tall_is_lyric(float maxW, float scale, const char* text);
void draw_lrc_line(float cx, float cy, float maxW, float scale, u32 color, const char* text);
void draw_boing_loading(float x, float y, float scale, float animTime, u8 alpha);

// texture annnd cover stuff
typedef void (*OggCommentVisitor)(const char* comment, int len, void* userData);
bool ogg_scan(const char* filePath, size_t maxPacketBytes, OggCommentVisitor visitor, void* userData);
void put_rgba8_in_tex(C3D_Tex* tex, bool* hasTex, const uint8_t* linear_rgba, int w, int h, int tex_w, int tex_h);
void grab_song_cover(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB);
bool grab_img_cover(const char* imgPath, C3D_Tex* tex, bool* hasTex);
void grab_song_cover_64(const char* filePath, C3D_Tex* tex, bool* hasTex, uint8_t accentR, uint8_t accentG, uint8_t accentB);
void refresh_the_3_covers(void);
void slide_cover_slot(int targetSongIdx, TransitionDir dir, bool fastFlyBy);
void grab_cover_565(uint16_t* out565, uint32_t* outRev);
bool extract_song_cover_565(const char* filePath, uint16_t* out565);
void nuke_cover_textures(void);

// fnf lyrics 2021
bool has_local_lrc(const char* songPath);
void load_lrc_shit(const char* songPath);
void grab_remote_lyrics(const char* title, const char* artist, const char* album, int durSec);
void encode_url_str(const char* src, char* dst, size_t dstSize);
void fnf_lyrics_slave(void* arg);

// i hate lastfm btw
void load_lastfm_cfg(void);
void sync_utc_from_http(httpcContext* ctx);
int check_lastfm_qr(void);
void tell_lastfm_im_listening(void);
void snitch_song_to_lastfm(void);
void lastfm_dump_offline_shit(void);
void tick_lastfm_bg(void);
void draw_lastfm_login(void);
void open_lastfm_login(void);

// oh... another fnf reference....
void reset_bpm_stuff(bool resetTag);
void do_the_bpm_thingy(const int16_t* pcm, int frames);

// audio playback stuff
void init_audio_stuff(void);
void nuke_audio_stuff(void);
void kill_playback(void);
void peek_track_info(const char* filePath, const char* fileName);
void play_song_now(const char* filePath, const char* fileName, int playIdx, TransitionDir transDirection);
void audio_thread_entry(void* arg);
void pump_audio_fallback(void);
void jump_song_time(float targetSec);
void init_pause_bgm(void);
void tick_pause_bgm(float dt);
void init_sfx_stuff(void);
void beep_squash_sfx(void);
void beep_click_sfx(void);
void beep_vol_sfx(void);
void beep_hi_sfx(void);
void beep_goodbye_sfx(void);
void nuke_sfx_stuff(void);

// metadata?
void filter_da_files(void);
void join_path(char* out, size_t outSz, const char* dir, const char* name);
const char* path_basename(const char* name);
bool go_up_dir(void);
void open_dir_list(const char* path);
void open_m3u_list(const char* m3uPath);
void open_files_tab(int tab);
void next_sort_mode(void);
void toggle_shuffle_mode(bool enable);
bool is_song_fav(const char* fullPath);
bool flip_song_fav(const char* fullPath);
void log_recent_song(const char* fullPath);
void nuke_filezz_caches(void);
void sync_play_queue(const char* targetSongName, int* outPlayIdx);
void play_browser_row(int browserIdx);
void apply_oggshit_kv(const char* comment, int len,
                      char* outTitle, size_t titleSz,
                      char* outArtist, size_t artistSz,
                      char* outAlbum, size_t albumSz,
                      float* outBpm, bool* outHasBpm);
void parse_oggshits_array(char** comments, const int* lengths, int count,
                          char* outTitle, size_t titleSz,
                          char* outArtist, size_t artistSz,
                          char* outAlbum, size_t albumSz,
                          float* outBpm, bool* outHasBpm);
void parse_mp3_id3v2_meta_into(FILE* f,
                               char* outTitle, size_t titleSz,
                               char* outArtist, size_t artistSz,
                               char* outAlbum, size_t albumSz,
                               float* outBpm, bool* outHasBpm,
                               long* outAudioOffset, float* outTlenSec);
void grab_song_tags(const char* filePath, const char* fileName,
                    char* outTitle, size_t titleSz,
                    char* outArtist, size_t artistSz,
                    char* outAlbum, size_t albumSz,
                    float* outBpm, bool* outHasBpm);
int find_next_song(int fromIdx, int step);
int list_all_playlists(PlaylistInfo* out, int maxOut);
bool set_playlist_pic(const char* m3uPath, const char* imgPath);
bool make_playlist(const char* name, char* outPath, size_t outSz);
bool rename_playlist(const char* oldPath, const char* newName, char* outNewPath, size_t outSz);
bool yeet_playlist(const char* m3uPath);
bool playlist_has_song(const char* m3uPath, const char* trackFullPath);
bool add_to_playlist(const char* m3uPath, const char* trackFullPath);
bool cut_from_playlist(const char* m3uPath, const char* trackFullPath);
bool flip_in_playlist(const char* m3uPath, const char* trackFullPath);
int scan_3ds_pics(char outPaths[][256], int maxOut);
void play_queue_idx(int idx, TransitionDir dir);
bool hunt_and_play_song(const char* targetFileName, const char* targetTitle, float seekSec);
bool find_song_path_for_lan(const char* targetFileName, const char* targetTitle, char* outFullPath, size_t outSz);
void get_received_songs_dir(char* outDir, size_t outSz);

// ui!
void draw_top_screen(void);
void draw_bottom_screen(void);
void peek_selected_song(float dt);
void nuke_files_preview_cache(void);
void open_3ds_keyboard_thingy(u64* lastTickPtr);
void load_agustina_mod(void);
void nuke_ui_textures(void);
void open_pl_picker(const char* trackPath, const char* trackTitle);
void open_pic_picker(const char* m3uPath);
bool ask_playlist_name(const char* hint, const char* initial, char* outBuf, size_t outSz, u64* lastTickPtr);
void load_pl_add_cover(const char* m3uPath);
void update_pic_preview(void);
void pop_touch_stars(float x, float y);
void tick_touch_stars(float dt);
void bonk_agustina(void);

// device sync!
void init_lan_stuff(void);
void nuke_lan_stuff(void);
void tick_lan_stuff(float dt, u64* lastTickPtr);
void send_lan_cmd(const char* cmd);
void send_lan_remote_play(const char* fileName, const char* title);
void pick_lan_device(int pairedIdx);
void pair_nearby_dev(int nearbyIdx);
void yeet_paired_dev(int pairedIdx);
void rename_lan_dev(int pairedIdx, u64* lastTickPtr);
void rename_this_3ds(u64* lastTickPtr);
void claim_local_play(void);
bool is_any_lan_peer_playing(void);

#endif
