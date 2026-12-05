#include "app_state.h"
#include <malloc.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define LAN_DISC_PORT     41234
#define LAN_CTRL_PORT     41235
#define SOC_BUF_SIZE      0x100000
#define LAN_CMD_Q_LEN     32
#define LAN_COV_CHUNKS    32
#define LAN_COV_CHUNK_SZ  256
#define LAN_COV_HDR_SZ    26
#define LAN_TX_BUF_SZ     16384
#define SOC_RAW_EINPROGRESS 26
#define DEV_SELF_PATH     APP_INNER_DATA_DIR "/device.cfg"
#define DEV_LIST_PATH     APP_INNER_DATA_DIR "/devices.cfg"

char myDeviceId[16] = "";
char myDeviceName[40] = "my 3ds";
char lanLocalIp[40] = "";
FrDevice pairedDevices[MAX_PAIRED_DEVICES];
int pairedDeviceCount = 0;
FrDevice nearbyDevices[MAX_NEARBY_DEVICES];
int nearbyDeviceCount = 0;
int activeRemoteIdx = -1;

volatile bool lanPeerPlaying = false;
volatile bool lanPeerPaused = true;
volatile bool lanControlRemote = false;
FrDeviceType lanActiveRemoteType = DEV_TYPE_PC;
char lanRemoteTitle[256] = "";
char lanRemoteArtist[256] = "";
char lanRemoteAlbum[256] = "";
float lanRemoteTime = 0.0f;
float lanRemoteDuration = 0.0f;
float lanRemoteVolume = 1.0f;
bool lanRemoteRepeat = false;
bool lanRemoteShuffle = false;
float lanRemoteBpm = 120.0f;
uint8_t lanLocalVisFlags = 0;
uint8_t lanRemoteVisFlags = 0;

C3D_Tex lanCoverTex;
C3D_Tex lanCoverBlurTex;
Tex3DS_SubTexture lanCoverSubtex;
bool hasLanCoverTex = false;
bool hasLanCoverBlurTex = false;
uint8_t lanCoverAvgR = 90;
uint8_t lanCoverAvgG = 90;
uint8_t lanCoverAvgB = 110;

volatile bool lanTxActive = false;
volatile bool lanTxIsUpload = false;
volatile float lanTxProgress = 0.0f;
bool lanTxShowCover = false;
C3D_Tex lanTxCoverTex;
C3D_Tex lanTxGrayTex;
C3D_Tex lanTxBlurTex;
bool hasLanTxCoverTex = false;
bool hasLanTxGrayTex = false;
bool hasLanTxBlurTex = false;
char lanTxTitle[128] = "";
char lanTxArtist[128] = "";
char lanTxAlbum[128] = "";

static u32* socBuffer = NULL;
static bool socReady = false;
static Thread lanThread = NULL;
static Thread uploadThread = NULL;
static Thread downloadThread = NULL;
static volatile bool lanThreadRun = false;
static LightLock lanLock;
static int myCtrlPort = LAN_CTRL_PORT;

typedef struct {
    bool playing;
    bool paused;
    float curTime;
    float duration;
    float volume;
    bool repeat;
    bool shuffle;
    float bpm;
    uint32_t covRev;
    uint8_t visFlags;
    char title[256];
    char artist[256];
    char album[256];
    char fileName[128];
} LanSnapshot;

typedef struct {
    char id[16];
    char ip[40];
    int port;
    char cmd[256];
} OutCmd;

static LanSnapshot localSnap;
static LanSnapshot remoteSnap;
static char lanRemoteFile[128] = "";
static bool remoteSnapDirty = false;
static u64 localOverrideUntilMs = 0;

static uint16_t localCover565[64 * 64];
static uint32_t localCoverCachedRev = 0;

static uint32_t remoteCovRev = 0;
static uint32_t fetchedCovRev = 0;
static uint16_t downloadedCov565[64 * 64];
static uint16_t rxCovBuf[64 * 64];
static uint16_t txCovTmp[64 * 64];
static uint32_t rxCovRev = 0;
static uint32_t rxCovMask = 0;
static int rxCovBatch = 0;
static u64 nextCovReqMs = 0;
static volatile bool downloadedCovReady = false;
static volatile bool clearLanCoverRequested = false;
static volatile bool forceStatePush = false;

static volatile bool gUploadBusy = false;
static volatile bool gDownloadBusy = false;
static volatile bool gDownloadCancel = false;
static volatile bool pendingTxCovReady = false;
static uint16_t pendingTxCov565[64 * 64];
static float lanTxHoldTimer = 0.0f;
static volatile bool lanTxDoneNotice = false;
static volatile bool lanTxAutoPlayPending = false;
static char lanTxSavedLabel[64] = "";
static char lanTxSavedDir[512] = "";
static char lanTxSavedFile[160] = "";
static char lanTxSavedFullPath[768] = "";
static char gLastPullFile[128] = "";
static char gLastPullTitle[96] = "";

static OutCmd outCmdQ[LAN_CMD_Q_LEN];
static int outCmdHead = 0, outCmdTail = 0;
static char inCmdQ[LAN_CMD_Q_LEN][256];
static int inCmdHead = 0, inCmdTail = 0;

static const char* dev_type_str(FrDeviceType t) {
    if (t == DEV_TYPE_3DS) return "3DS";
    if (t == DEV_TYPE_WII) return "WII";
    if (t == DEV_TYPE_PHONE) return "PHONE";
    return "PC";
}

static FrDeviceType parse_dev_type(const char* s) {
    if (!s) return DEV_TYPE_PC;
    if (strcasecmp(s, "3DS") == 0) return DEV_TYPE_3DS;
    if (strcasecmp(s, "WII") == 0) return DEV_TYPE_WII;
    if (strcasecmp(s, "PHONE") == 0) return DEV_TYPE_PHONE;
    return DEV_TYPE_PC;
}

static int split_pipes(char* s, char** out, int maxFields) {
    int n = 0;
    char* p = s;
    while (n < maxFields) {
        out[n++] = p;
        char* bar = strchr(p, '|');
        if (!bar) break;
        *bar = '\0';
        p = bar + 1;
    }
    return n;
}

static void clean_pipe_copy(const char* src, char* dst, size_t dstSize) {
    if (!dst || dstSize == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < dstSize; i++) {
        char c = src[i];
        dst[j++] = (c == '|' || c == '\r' || c == '\n') ? ' ' : c;
    }
    dst[j] = '\0';
}

static void save_self_dev_cfg(void) {
    make_app_dirs();
    FILE* f = fopen(DEV_SELF_PATH, "w");
    if (!f) return;
    fprintf(f, "id=%s\nname=%s\n", myDeviceId, myDeviceName);
    fclose(f);
}

static void load_self_dev_cfg(void) {
    myDeviceId[0] = '\0';
    snprintf(myDeviceName, sizeof(myDeviceName), "My 3DS");
    FILE* f = fopen(DEV_SELF_PATH, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            char* nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "id=", 3) == 0 && line[3] != '\0') {
                snprintf(myDeviceId, sizeof(myDeviceId), "%.15s", line + 3);
            } else if (strncmp(line, "name=", 5) == 0 && line[5] != '\0') {
                clean_pipe_copy(line + 5, myDeviceName, sizeof(myDeviceName));
            }
        }
        fclose(f);
    }
    if (myDeviceId[0] == '\0') {
        u32 r1 = (u32)rand() ^ (u32)(osGetTime() & 0xFFFFFFFFu);
        u32 r2 = (u32)rand() ^ (r1 * 2654435761u);
        snprintf(myDeviceId, sizeof(myDeviceId), "%04X%04X", (unsigned)(r1 & 0xFFFFu), (unsigned)(r2 & 0xFFFFu));
        save_self_dev_cfg();
    }
}

static void save_paired_locked(void) {
    make_app_dirs();
    FILE* f = fopen(DEV_LIST_PATH, "w");
    if (!f) return;
    for (int i = 0; i < pairedDeviceCount; i++) {
        char cleanName[40];
        clean_pipe_copy(pairedDevices[i].name, cleanName, sizeof(cleanName));
        int p = (pairedDevices[i].port > 0) ? pairedDevices[i].port : LAN_CTRL_PORT;
        fprintf(f, "%s|%s|%s|%s|%d|%d\n",
                pairedDevices[i].id, dev_type_str(pairedDevices[i].type), cleanName,
                pairedDevices[i].ip, pairedDevices[i].customName ? 1 : 0, p);
    }
    fclose(f);
}

static void load_paired_devs(void) {
    pairedDeviceCount = 0;
    FILE* f = fopen(DEV_LIST_PATH, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f) && pairedDeviceCount < MAX_PAIRED_DEVICES) {
        char* nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char* flds[6];
        int n = split_pipes(line, flds, 6);
        if (n < 4 || flds[0][0] == '\0') continue;
        FrDevice* d = &pairedDevices[pairedDeviceCount++];
        memset(d, 0, sizeof(*d));
        snprintf(d->id, sizeof(d->id), "%.*s", (int)(sizeof(d->id) - 1), flds[0]);
        d->type = parse_dev_type(flds[1]);
        snprintf(d->name, sizeof(d->name), "%.*s", (int)(sizeof(d->name) - 1), flds[2]);
        snprintf(d->ip, sizeof(d->ip), "%.*s", (int)(sizeof(d->ip) - 1), flds[3]);
        d->customName = (n >= 5) ? (atoi(flds[4]) != 0) : true;
        d->port = (n >= 6 && atoi(flds[5]) > 0) ? atoi(flds[5]) : LAN_CTRL_PORT;
    }
    fclose(f);
}

static int find_dev_by_id(const FrDevice* list, int count, const char* id) {
    for (int i = 0; i < count; i++) if (strcmp(list[i].id, id) == 0) return i;
    return -1;
}

static int upsert_paired_locked(const char* id, FrDeviceType type, const char* name, const char* ip, int port, bool markOnline, u64 nowMs) {
    if (!id || id[0] == '\0' || strcmp(id, myDeviceId) == 0) return -1;
    if (port <= 0) port = LAN_CTRL_PORT;
    int idx = find_dev_by_id(pairedDevices, pairedDeviceCount, id);
    bool changed = false;
    if (idx < 0) {
        if (pairedDeviceCount >= MAX_PAIRED_DEVICES) return -1;
        idx = pairedDeviceCount++;
        memset(&pairedDevices[idx], 0, sizeof(FrDevice));
        snprintf(pairedDevices[idx].id, sizeof(pairedDevices[idx].id), "%.*s", (int)(sizeof(pairedDevices[idx].id) - 1), id);
        pairedDevices[idx].type = type;
        snprintf(pairedDevices[idx].name, sizeof(pairedDevices[idx].name), "%.*s", (int)(sizeof(pairedDevices[idx].name) - 1), (name && name[0]) ? name : dev_type_str(type));
        pairedDevices[idx].port = port;
        changed = true;
    } else {
        pairedDevices[idx].type = type;
        if (pairedDevices[idx].port != port) { pairedDevices[idx].port = port; changed = true; }
        if (!pairedDevices[idx].customName && name && name[0] && strcmp(pairedDevices[idx].name, name) != 0) {
            snprintf(pairedDevices[idx].name, sizeof(pairedDevices[idx].name), "%.*s", (int)(sizeof(pairedDevices[idx].name) - 1), name);
            changed = true;
        }
    }
    if (ip && ip[0] && strcmp(pairedDevices[idx].ip, ip) != 0) {
        snprintf(pairedDevices[idx].ip, sizeof(pairedDevices[idx].ip), "%.*s", (int)(sizeof(pairedDevices[idx].ip) - 1), ip);
        changed = true;
    }
    if (markOnline) { pairedDevices[idx].online = true; pairedDevices[idx].lastSeenMs = nowMs; }

    int nIdx = find_dev_by_id(nearbyDevices, nearbyDeviceCount, id);
    if (nIdx >= 0) {
        for (int i = nIdx; i + 1 < nearbyDeviceCount; i++) nearbyDevices[i] = nearbyDevices[i + 1];
        nearbyDeviceCount--;
    }
    if (changed) save_paired_locked();
    return idx;
}

static void format_state_msg(char* out, size_t outSz, bool forUdp) {
    LanSnapshot s;
    LightLock_Lock(&lanLock);
    s = localSnap;
    LightLock_Unlock(&lanLock);

    char t[160], a[160], al[160], fn[96];
    clean_pipe_copy(s.title, t, forUdp ? 96 : sizeof(t));
    clean_pipe_copy(s.artist, a, forUdp ? 80 : sizeof(a));
    clean_pipe_copy(s.album, al, forUdp ? 80 : sizeof(al));
    clean_pipe_copy(s.fileName, fn, sizeof(fn));

    if (forUdp) {
        snprintf(out, outSz, "FRTN_STATE|%s|%d|%d|%.2f|%.2f|%.2f|%d|%d|%.1f|%s|%s|%s|%u|%s|%u",
                 myDeviceId, s.playing ? 1 : 0, s.paused ? 1 : 0, s.curTime, s.duration,
                 s.volume, s.repeat ? 1 : 0, s.shuffle ? 1 : 0, s.bpm, t, a, al, (unsigned)s.covRev, fn, (unsigned)s.visFlags);
    } else {
        snprintf(out, outSz, "STATE|%d|%d|%.2f|%.2f|%.2f|%d|%d|%.1f|%s|%s|%s|%u|%s|%u\n",
                 s.playing ? 1 : 0, s.paused ? 1 : 0, s.curTime, s.duration,
                 s.volume, s.repeat ? 1 : 0, s.shuffle ? 1 : 0, s.bpm, t, a, al, (unsigned)s.covRev, fn, (unsigned)s.visFlags);
    }
}

static void parse_state_fields(const char* payload, u64 nowMs) {
    char copy[768];
    snprintf(copy, sizeof(copy), "%.*s", (int)(sizeof(copy) - 1), payload);
    char* nl = strpbrk(copy, "\r\n");
    if (nl) *nl = '\0';

    char* fields[14];
    int n = split_pipes(copy, fields, 14);
    if (n < 11) return;

    LightLock_Lock(&lanLock);
    remoteSnap.playing  = (atoi(fields[0]) != 0);
    remoteSnap.paused   = (atoi(fields[1]) != 0);
    remoteSnap.curTime  = (float)atof(fields[2]);
    remoteSnap.duration = (float)atof(fields[3]);
    remoteSnap.volume   = (float)atof(fields[4]);
    remoteSnap.repeat   = (atoi(fields[5]) != 0);
    remoteSnap.shuffle  = (atoi(fields[6]) != 0);
    remoteSnap.bpm      = (float)atof(fields[7]);
    snprintf(remoteSnap.title, sizeof(remoteSnap.title), "%.*s", (int)(sizeof(remoteSnap.title) - 1), fields[8]);
    snprintf(remoteSnap.artist, sizeof(remoteSnap.artist), "%.*s", (int)(sizeof(remoteSnap.artist) - 1), fields[9]);
    snprintf(remoteSnap.album, sizeof(remoteSnap.album), "%.*s", (int)(sizeof(remoteSnap.album) - 1), fields[10]);
    if (n >= 12) {
        remoteSnap.covRev = (uint32_t)strtoul(fields[11], NULL, 10);
        remoteCovRev = remoteSnap.covRev;
    }
    if (n >= 13) snprintf(remoteSnap.fileName, sizeof(remoteSnap.fileName), "%.*s", (int)(sizeof(remoteSnap.fileName) - 1), fields[12]);
    else remoteSnap.fileName[0] = '\0';
    remoteSnap.visFlags = (n >= 14) ? (uint8_t)atoi(fields[13]) : 0;

    lanPeerPlaying = remoteSnap.playing;
    lanPeerPaused = remoteSnap.paused;
    if (activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
        pairedDevices[activeRemoteIdx].online = true;
        pairedDevices[activeRemoteIdx].playing = remoteSnap.playing;
        pairedDevices[activeRemoteIdx].paused = remoteSnap.paused;
        pairedDevices[activeRemoteIdx].lastSeenMs = nowMs;
    }
    remoteSnapDirty = true;
    LightLock_Unlock(&lanLock);
}

static void set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int bufSize = LAN_TX_BUF_SZ;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufSize, sizeof(bufSize));
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bufSize, sizeof(bufSize));
}

static bool send_exact_stream(int s, const void* data, size_t len, u64 timeoutMs) {
    const uint8_t* ptr = (const uint8_t*)data;
    size_t sent = 0;
    u64 lastOk = osGetTime();
    while (sent < len && lanThreadRun) {
        int n = send(s, ptr + sent, len - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
            lastOk = osGetTime();
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) return false;
        if (osGetTime() - lastOk >= timeoutMs) return false;
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(s, &wfds);
        struct timeval tv = { 0, 100000 };
        select(s + 1, NULL, &wfds, NULL, &tv);
    }
    return (sent == len);
}

static bool recv_exact_stream(int s, void* dst, size_t len, u64 timeoutMs, const volatile bool* cancelFlag) {
    uint8_t* ptr = (uint8_t*)dst;
    size_t got = 0;
    u64 lastOk = osGetTime();
    while (got < len && lanThreadRun && (!cancelFlag || !*cancelFlag)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        struct timeval tv = { 0, 100000 };
        if (select(s + 1, &rfds, NULL, NULL, &tv) > 0) {
            int n = recv(s, ptr + got, len - got, 0);
            if (n > 0) {
                got += (size_t)n;
                lastOk = osGetTime();
                continue;
            }
            if (n == 0) return false;
        }
        if (osGetTime() - lastOk >= timeoutMs) return false;
    }
    return (got == len);
}

static bool recv_line_stream(int s, char* out, size_t outSz, u64 timeoutMs, const volatile bool* cancelFlag) {
    if (!out || outSz < 2) return false;
    size_t got = 0;
    out[0] = '\0';
    u64 dl = osGetTime() + timeoutMs;
    while (got + 1 < outSz && osGetTime() < dl && lanThreadRun && (!cancelFlag || !*cancelFlag)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        struct timeval tv = { 0, 80000 };
        if (select(s + 1, &rfds, NULL, NULL, &tv) > 0) {
            int n = recv(s, out + got, 1, 0);
            if (n == 1) {
                if (out[got] == '\n') { out[got] = '\0'; break; }
                if (out[got] != '\r') got++;
                out[got] = '\0';
            } else if (n == 0) return false;
        }
    }
    return (got > 0);
}

static void send_all_timeout(int s, const void* data, size_t len, u64 timeoutMs) {
    (void)send_exact_stream(s, data, len, timeoutMs);
}

static int tcp_connect_nb(const char* ip, int port) {
    if (!ip || ip[0] == '\0') return -1;
    if (port <= 0) port = LAN_CTRL_PORT;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    set_nonblock(s);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_aton(ip, &addr.sin_addr) == 0) { close(s); return -1; }

    int rc = connect(s, (struct sockaddr*)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) {
        close(s);
        return -1;
    }
    if (rc < 0) {
        int connectError = 0;
        u64 connectDeadline = osGetTime() + 5000;
        for (;;) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            struct timeval tv = { 0, 100000 };
            int selected = select(s + 1, NULL, &wfds, NULL, &tv);
            if (selected < 0) {
                connectError = errno;
                break;
            }
            if (selected == 0) {
                if (osGetTime() >= connectDeadline) connectError = ETIMEDOUT;
                if (connectError) break;
                continue;
            }

            int soErr = 0;
            socklen_t len = sizeof(soErr);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soErr, &len) < 0) {
                connectError = errno;
                break;
            }
            if (soErr == 0) break;
            if (soErr != -SOC_RAW_EINPROGRESS && soErr != EINPROGRESS) {
                connectError = soErr;
                break;
            }
            if (osGetTime() >= connectDeadline) {
                connectError = ETIMEDOUT;
                break;
            }
            svcSleepThread(50 * 1000 * 1000LL);
        }
        if (connectError != 0) {
            close(s);
            return -1;
        }
    }
    return s;
}

static bool tcp_talk_peer(const char* ip, int port, const char* cmdLine, char* respBuf, size_t respSz) {
    int s = tcp_connect_nb(ip, port);
    if (s < 0) return false;

    char sendBuf[128];
    snprintf(sendBuf, sizeof(sendBuf), "%.*s\n", (int)(sizeof(sendBuf) - 2), cmdLine);
    send_all_timeout(s, sendBuf, strlen(sendBuf), 450);

    size_t got = 0;
    respBuf[0] = '\0';
    u64 deadline = osGetTime() + 550;
    while (got + 1 < respSz && osGetTime() < deadline) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        struct timeval tv = { 0, 80000 };
        if (select(s + 1, &rfds, NULL, NULL, &tv) > 0) {
            int n = recv(s, respBuf + got, respSz - 1 - got, 0);
            if (n > 0) {
                got += (size_t)n;
                respBuf[got] = '\0';
                if (strchr(respBuf, '\n') != NULL) break;
            } else if (n == 0) break;
        }
    }
    close(s);
    return (got > 0);
}

static void push_in_cmd(const char* cmd) {
    LightLock_Lock(&lanLock);
    int next = (inCmdTail + 1) % LAN_CMD_Q_LEN;
    if (next != inCmdHead) {
        snprintf(inCmdQ[inCmdTail], sizeof(inCmdQ[0]), "%.*s", (int)(sizeof(inCmdQ[0]) - 1), cmd);
        inCmdTail = next;
    }
    LightLock_Unlock(&lanLock);
}

static void push_out_cmd(const char* id, const char* ip, int port, const char* cmd) {
    if (!ip || ip[0] == '\0' || !cmd || cmd[0] == '\0') return;
    if (port <= 0) port = LAN_CTRL_PORT;
    LightLock_Lock(&lanLock);
    int next = (outCmdTail + 1) % LAN_CMD_Q_LEN;
    if (next != outCmdHead) {
        snprintf(outCmdQ[outCmdTail].id, sizeof(outCmdQ[0].id), "%.*s", (int)(sizeof(outCmdQ[0].id) - 1), id ? id : "");
        snprintf(outCmdQ[outCmdTail].ip, sizeof(outCmdQ[0].ip), "%.*s", (int)(sizeof(outCmdQ[0].ip) - 1), ip);
        outCmdQ[outCmdTail].port = port;
        snprintf(outCmdQ[outCmdTail].cmd, sizeof(outCmdQ[0].cmd), "%.*s", (int)(sizeof(outCmdQ[0].cmd) - 1), cmd);
        outCmdTail = next;
    }
    LightLock_Unlock(&lanLock);
}

static void make_beacon_pkt(char* pkt, size_t pktSz) {
    LanSnapshot s;
    char cleanName[40], tClean[96];
    LightLock_Lock(&lanLock);
    s = localSnap;
    clean_pipe_copy(myDeviceName, cleanName, sizeof(cleanName));
    LightLock_Unlock(&lanLock);
    clean_pipe_copy(s.title, tClean, sizeof(tClean));
    snprintf(pkt, pktSz, "FRTN_PAIR|%s|3DS|%s|%d|%d|%d|%s",
             myDeviceId, cleanName, myCtrlPort, s.playing ? 1 : 0, s.paused ? 1 : 0, tClean);
}

static void udp_send_raw(int udpSock, const char* ip, const void* data, size_t len) {
    if (udpSock < 0 || !ip || ip[0] == '\0' || !data || len == 0) return;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(LAN_DISC_PORT);
    if (inet_aton(ip, &dst.sin_addr) != 0) {
        sendto(udpSock, data, len, 0, (struct sockaddr*)&dst, sizeof(dst));
    }
}

static void udp_send_str(int udpSock, const char* ip, const char* pkt) {
    if (pkt && pkt[0] != '\0') udp_send_raw(udpSock, ip, pkt, strlen(pkt));
}

static void udp_send_all_paired(int udpSock, const char* pkt) {
    if (udpSock < 0 || !pkt || pkt[0] == '\0') return;
    char savedIps[MAX_PAIRED_DEVICES][40];
    int savedCnt = 0;
    LightLock_Lock(&lanLock);
    for (int i = 0; i < pairedDeviceCount; i++) {
        if (pairedDevices[i].ip[0] != '\0') {
            snprintf(savedIps[savedCnt++], 40, "%s", pairedDevices[i].ip);
        }
    }
    LightLock_Unlock(&lanLock);
    for (int i = 0; i < savedCnt; i++) udp_send_str(udpSock, savedIps[i], pkt);
}

static void udp_send_cover_chunks(int udpSock, const char* ip, uint32_t missingMask) {
    if (udpSock < 0 || !ip || ip[0] == '\0' || missingMask == 0) return;
    LightLock_Lock(&lanLock);
    uint32_t curRev = localSnap.covRev;
    if (curRev != 0) memcpy(txCovTmp, localCover565, sizeof(txCovTmp));
    LightLock_Unlock(&lanLock);
    if (curRev == 0) return;

    const uint8_t* rawBytes = (const uint8_t*)txCovTmp;
    uint8_t pkt[LAN_COV_HDR_SZ + LAN_COV_CHUNK_SZ];
    int sentCount = 0;
    for (int idx = 0; idx < LAN_COV_CHUNKS && sentCount < 2; idx++) {
        if (!(missingMask & (1u << idx))) continue;
        memcpy(pkt, "FRCV", 4);
        memset(pkt + 4, 0, 16);
        snprintf((char*)(pkt + 4), 16, "%s", myDeviceId);
        pkt[20] = (uint8_t)(curRev & 0xFF);
        pkt[21] = (uint8_t)((curRev >> 8) & 0xFF);
        pkt[22] = (uint8_t)((curRev >> 16) & 0xFF);
        pkt[23] = (uint8_t)((curRev >> 24) & 0xFF);
        pkt[24] = (uint8_t)idx;
        pkt[25] = (uint8_t)LAN_COV_CHUNKS;
        memcpy(pkt + LAN_COV_HDR_SZ, rawBytes + idx * LAN_COV_CHUNK_SZ, LAN_COV_CHUNK_SZ);
        udp_send_raw(udpSock, ip, pkt, sizeof(pkt));
        if (++sentCount < 2) svcSleepThread(3 * 1000 * 1000LL);
    }
}

static void udp_broadcast_pkt(int udpSock, const char* pkt) {
    if (udpSock < 0 || !pkt || pkt[0] == '\0') return;
    size_t plen = strlen(pkt);
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(LAN_DISC_PORT);

    struct in_addr myIp = {0}, myMask = {0}, myBcast = {0};
    if (SOCU_GetIPInfo(&myIp, &myMask, &myBcast) == 0) {
        if (myIp.s_addr != 0) {
            const char* ipStr = inet_ntoa(myIp);
            if (ipStr) snprintf(lanLocalIp, sizeof(lanLocalIp), "%s", ipStr);
        }
        if (myBcast.s_addr != 0) {
            dst.sin_addr = myBcast;
            sendto(udpSock, pkt, plen, 0, (struct sockaddr*)&dst, sizeof(dst));
        }
    }
    dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    sendto(udpSock, pkt, plen, 0, (struct sockaddr*)&dst, sizeof(dst));
    udp_send_all_paired(udpSock, pkt);
}

static void apply_pair_cmd(const char* payload, const char* ipStr, u64 now) {
    char copy[160];
    snprintf(copy, sizeof(copy), "%.*s", (int)(sizeof(copy) - 1), payload);
    char* f[4];
    int fn = split_pipes(copy, f, 4);
    if (fn >= 3 && ipStr) {
        int pt = (fn >= 4 && atoi(f[3]) > 0) ? atoi(f[3]) : LAN_CTRL_PORT;
        LightLock_Lock(&lanLock);
        upsert_paired_locked(f[0], parse_dev_type(f[1]), f[2], ipStr, pt, true, now);
        LightLock_Unlock(&lanLock);
    }
}

static void handle_udp_pkt(const uint8_t* rxRaw, int rxLen, const char* ipStr, int udpSock, struct sockaddr_in* src, u64 now) {
    if (!ipStr || !rxRaw || rxLen <= 0) return;

    if (rxLen == LAN_COV_HDR_SZ + LAN_COV_CHUNK_SZ && memcmp(rxRaw, "FRCV", 4) == 0) {
        char senderId[16];
        memcpy(senderId, rxRaw + 4, 15);
        senderId[15] = '\0';
        if (strcmp(senderId, myDeviceId) == 0) return;

        uint32_t rev = (uint32_t)rxRaw[20] | ((uint32_t)rxRaw[21] << 8) |
                       ((uint32_t)rxRaw[22] << 16) | ((uint32_t)rxRaw[23] << 24);
        uint8_t idx = rxRaw[24], tot = rxRaw[25];
        if (tot != LAN_COV_CHUNKS || idx >= LAN_COV_CHUNKS || rev == 0) return;

        bool matchActive = false;
        LightLock_Lock(&lanLock);
        int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, senderId);
        if (pIdx >= 0) {
            pairedDevices[pIdx].online = true;
            pairedDevices[pIdx].lastSeenMs = now;
            matchActive = (lanControlRemote && activeRemoteIdx == pIdx);
        }
        LightLock_Unlock(&lanLock);
        if (!matchActive) return;

        if (rxCovRev != rev) { rxCovRev = rev; rxCovMask = 0; rxCovBatch = 0; }
        memcpy(((uint8_t*)rxCovBuf) + (size_t)idx * LAN_COV_CHUNK_SZ, rxRaw + LAN_COV_HDR_SZ, LAN_COV_CHUNK_SZ);
        rxCovMask |= (1u << idx);
        rxCovBatch++;

        if (rxCovMask == 0xFFFFFFFFu) {
            LightLock_Lock(&lanLock);
            memcpy(downloadedCov565, rxCovBuf, sizeof(rxCovBuf));
            remoteCovRev = rev;
            fetchedCovRev = rev;
            downloadedCovReady = true;
            LightLock_Unlock(&lanLock);
            rxCovBatch = 0;
        } else if (rxCovBatch >= 2) {
            rxCovBatch = 0;
            nextCovReqMs = now;
        }
        return;
    }

    const char* rx = (const char*)rxRaw;

    if (strncmp(rx, "FRTN_STATE|", 11) == 0) {
        const char* bar = strchr(rx + 11, '|');
        if (!bar) return;
        size_t idLen = (size_t)(bar - (rx + 11));
        if (idLen == 0 || idLen >= 16) return;
        char senderId[16];
        memcpy(senderId, rx + 11, idLen);
        senderId[idLen] = '\0';
        if (strcmp(senderId, myDeviceId) == 0) return;

        int stPlay = 0, stPaus = 1;
        sscanf(bar + 1, "%d|%d", &stPlay, &stPaus);

        bool matchActive = false;
        LightLock_Lock(&lanLock);
        int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, senderId);
        if (pIdx >= 0) {
            bool ipChanged = (strcmp(pairedDevices[pIdx].ip, ipStr) != 0);
            if (ipChanged) snprintf(pairedDevices[pIdx].ip, sizeof(pairedDevices[pIdx].ip), "%s", ipStr);
            pairedDevices[pIdx].online = true;
            pairedDevices[pIdx].playing = (stPlay != 0);
            pairedDevices[pIdx].paused = (stPaus != 0);
            pairedDevices[pIdx].lastSeenMs = now;
            if (ipChanged) save_paired_locked();
            matchActive = (lanControlRemote && activeRemoteIdx == pIdx);
        }
        LightLock_Unlock(&lanLock);
        if (matchActive) parse_state_fields(bar + 1, now);
        return;
    }

    if (strncmp(rx, "FRTN_CMD|", 9) == 0) {
        const char* bar = strchr(rx + 9, '|');
        if (!bar) return;
        size_t idLen = (size_t)(bar - (rx + 9));
        if (idLen == 0 || idLen >= 16) return;
        char targetId[16];
        memcpy(targetId, rx + 9, idLen);
        targetId[idLen] = '\0';
        if (strcmp(targetId, myDeviceId) != 0) return;

        const char* cmd = bar + 1;
        if (strncmp(cmd, "PAIR|", 5) == 0) {
            apply_pair_cmd(cmd + 5, ipStr, now);
        } else if (strncmp(cmd, "COVREQ|", 7) == 0) {
            char* end1 = NULL;
            (void)strtoul(cmd + 7, &end1, 10);
            uint32_t reqMask = (end1 && *end1 == '|') ? (uint32_t)strtoul(end1 + 1, NULL, 16) : 0xFFFFFFFFu;
            udp_send_cover_chunks(udpSock, ipStr, reqMask);
        } else if (strcmp(cmd, "STATUS") == 0) {
            char spkt[512];
            format_state_msg(spkt, sizeof(spkt), true);
            udp_send_str(udpSock, ipStr, spkt);
        } else if (cmd[0] != '\0') {
            push_in_cmd(cmd);
            forceStatePush = true;
        }
        return;
    }

    if (strncmp(rx, "FRTN_PAIR|", 10) != 0) return;
    char copy[320];
    snprintf(copy, sizeof(copy), "%.*s", (int)(sizeof(copy) - 1), rx + 10);
    char* nl = strpbrk(copy, "\r\n");
    if (nl) *nl = '\0';

    char* f[7];
    if (split_pipes(copy, f, 7) < 6) return;
    const char* id = f[0];
    if (strcmp(id, myDeviceId) == 0) return;
    FrDeviceType dtype = parse_dev_type(f[1]);
    const char* dname = f[2];
    int dport = atoi(f[3]);
    if (dport <= 0) dport = LAN_CTRL_PORT;
    bool dplay = (atoi(f[4]) != 0), dpaus = (atoi(f[5]) != 0);

    bool sendReply = false;
    LightLock_Lock(&lanLock);
    int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, id);
    if (pIdx >= 0) {
        if (!pairedDevices[pIdx].online) sendReply = true;
        pairedDevices[pIdx].type = dtype;
        if (!pairedDevices[pIdx].customName && dname[0]) {
            snprintf(pairedDevices[pIdx].name, sizeof(pairedDevices[pIdx].name), "%.*s", (int)(sizeof(pairedDevices[pIdx].name) - 1), dname);
        }
        bool changed = (strcmp(pairedDevices[pIdx].ip, ipStr) != 0 || pairedDevices[pIdx].port != dport);
        snprintf(pairedDevices[pIdx].ip, sizeof(pairedDevices[pIdx].ip), "%.*s", (int)(sizeof(pairedDevices[pIdx].ip) - 1), ipStr);
        pairedDevices[pIdx].port = dport;
        pairedDevices[pIdx].online = true;
        pairedDevices[pIdx].playing = dplay;
        pairedDevices[pIdx].paused = dpaus;
        pairedDevices[pIdx].lastSeenMs = now;
        if (changed) save_paired_locked();
        if (activeRemoteIdx == pIdx) { lanPeerPlaying = dplay; lanPeerPaused = dpaus; }
    } else {
        int nIdx = find_dev_by_id(nearbyDevices, nearbyDeviceCount, id);
        if (nIdx < 0 && nearbyDeviceCount < MAX_NEARBY_DEVICES) {
            nIdx = nearbyDeviceCount++;
            memset(&nearbyDevices[nIdx], 0, sizeof(FrDevice));
            sendReply = true;
        }
        if (nIdx >= 0) {
            snprintf(nearbyDevices[nIdx].id, sizeof(nearbyDevices[nIdx].id), "%.*s", (int)(sizeof(nearbyDevices[nIdx].id) - 1), id);
            nearbyDevices[nIdx].type = dtype;
            snprintf(nearbyDevices[nIdx].name, sizeof(nearbyDevices[nIdx].name), "%.*s", (int)(sizeof(nearbyDevices[nIdx].name) - 1), dname[0] ? dname : dev_type_str(dtype));
            snprintf(nearbyDevices[nIdx].ip, sizeof(nearbyDevices[nIdx].ip), "%.*s", (int)(sizeof(nearbyDevices[nIdx].ip) - 1), ipStr);
            nearbyDevices[nIdx].port = dport;
            nearbyDevices[nIdx].online = true;
            nearbyDevices[nIdx].playing = dplay;
            nearbyDevices[nIdx].paused = dpaus;
            nearbyDevices[nIdx].lastSeenMs = now;
        }
    }
    LightLock_Unlock(&lanLock);

    if (sendReply && udpSock >= 0 && src) {
        char replyPkt[256];
        make_beacon_pkt(replyPkt, sizeof(replyPkt));
        struct sockaddr_in dst = *src;
        dst.sin_port = htons(LAN_DISC_PORT);
        sendto(udpSock, replyPkt, strlen(replyPkt), 0, (struct sockaddr*)&dst, sizeof(dst));
    }
}

static void send_tcp_ident(int cs) {
    char cleanN[40], reply[128];
    LightLock_Lock(&lanLock);
    clean_pipe_copy(myDeviceName, cleanN, sizeof(cleanN));
    LightLock_Unlock(&lanLock);
    snprintf(reply, sizeof(reply), "IDENT|%s|3DS|%s|%d\n", myDeviceId, cleanN, myCtrlPort);
    send_all_timeout(cs, reply, strlen(reply), 450);
}

typedef struct {
    int cs;
    char songPath[1024];
    uint16_t cov565[64 * 64];
    bool hasCov;
    uint64_t offset;
} SongUploadJob3ds;

typedef struct {
    char srcId[16];
    char ip[40];
    int port;
    char reqFile[128];
    char reqTitle[128];
    bool hasPreCover;
    uint16_t preCover565[64 * 64];
} SongDownloadJob3ds;

static void sanitize_tx_filename_3ds(const char* raw, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    const char* base = (raw && raw[0]) ? path_basename(raw) : "";
    size_t d = 0;
    for (size_t i = 0; base[i] != '\0' && d + 1 < outSz; i++) {
        unsigned char ch = (unsigned char)base[i];
        if (ch < 32 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
            out[d++] = '_';
        } else {
            out[d++] = (char)ch;
        }
    }
    while (d > 0 && (out[d - 1] == ' ' || out[d - 1] == '.')) d--;
    out[d] = '\0';
    size_t lead = 0;
    while (out[lead] == ' ' || out[lead] == '.') lead++;
    if (lead > 0) memmove(out, out + lead, strlen(out + lead) + 1);
    if (out[0] == '\0' || strcmp(out, "..") == 0) snprintf(out, outSz, "track.mp3");
}

static void song_upload_thread_entry(void* arg) {
    SongUploadJob3ds* job = (SongUploadJob3ds*)arg;
    FILE* f = (job->songPath[0] != '\0') ? fopen(job->songPath, "rb") : NULL;
    uint64_t fsize = 0;
    if (f) {
        if (fseek(f, 0, SEEK_END) == 0) {
            long sz = ftell(f);
            if (sz > 0) fsize = (uint64_t)sz;
            fseek(f, 0, SEEK_SET);
        }
    }
    if (!f || fsize == 0 || job->offset >= fsize) {
        if (f) fclose(f);
        send_exact_stream(job->cs, "ERR\n", 4, 500);
        close(job->cs);
        gUploadBusy = false;
        free(job);
        threadExit(0);
        return;
    }

    if (job->offset > 0) fseek(f, (long)job->offset, SEEK_SET);

    char safeName[160];
    sanitize_tx_filename_3ds(path_basename(job->songPath), safeName, sizeof(safeName));
    clean_pipe_copy(safeName, safeName, sizeof(safeName));

    char txT[128] = "", txA[128] = "", txB[128] = "";
    float txBpm = 0.0f;
    bool txHasBpm = false;
    grab_song_tags(job->songPath, safeName, txT, sizeof(txT), txA, sizeof(txA), txB, sizeof(txB), &txBpm, &txHasBpm);
    clean_pipe_copy(txT, txT, sizeof(txT));
    clean_pipe_copy(txA, txA, sizeof(txA));
    clean_pipe_copy(txB, txB, sizeof(txB));
    snprintf(lanTxTitle, sizeof(lanTxTitle), "%s", txT);
    snprintf(lanTxArtist, sizeof(lanTxArtist), "%s", txA);
    snprintf(lanTxAlbum, sizeof(lanTxAlbum), "%s", txB);

    if (!job->hasCov) {
        job->hasCov = extract_song_cover_565(job->songPath, job->cov565);
    }
    if (job->hasCov) {
        LightLock_Lock(&lanLock);
        memcpy(pendingTxCov565, job->cov565, sizeof(pendingTxCov565));
        pendingTxCovReady = true;
        LightLock_Unlock(&lanLock);
    }

    lanTxIsUpload = true;
    lanTxProgress = (float)((double)job->offset / (double)fsize);
    lanTxHoldTimer = 0.0f;
    lanTxShowCover = true;
    lanTxActive = true;

    int sendCov = (job->offset == 0 && job->hasCov) ? 1 : 0;
    char hdr[640];
    snprintf(hdr, sizeof(hdr), "SONG|%llu|%d|%s|%s|%s|%s\n", (unsigned long long)fsize, sendCov, safeName, txT, txA, txB);
    bool ok = send_exact_stream(job->cs, hdr, strlen(hdr), 4000);
    if (ok && sendCov) {
        ok = send_exact_stream(job->cs, job->cov565, sizeof(job->cov565), 4000);
    }

    uint8_t* buf = (uint8_t*)malloc(8192);
    uint64_t sent = job->offset;
    if (ok && buf) {
        while (sent < fsize && lanThreadRun) {
            size_t rd = fread(buf, 1, 8192, f);
            if (rd == 0) { ok = false; break; }
            if (!send_exact_stream(job->cs, buf, rd, 15000)) { ok = false; break; }
            sent += rd;
            lanTxProgress = (float)((double)sent / (double)fsize);
            svcSleepThread(1 * 1000 * 1000LL);
        }
    }
    free(buf);
    fclose(f);
    if (ok && sent == fsize) {
        shutdown(job->cs, SHUT_WR);
        u64 drainDl = osGetTime() + 1500;
        char drainBuf[64];
        while (osGetTime() < drainDl && lanThreadRun) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(job->cs, &rfds);
            struct timeval tv = { 0, 100000 };
            if (select(job->cs + 1, &rfds, NULL, NULL, &tv) > 0) {
                int r = recv(job->cs, drainBuf, sizeof(drainBuf), 0);
                if (r <= 0) break;
            }
        }
    }
    close(job->cs);

    if (ok && sent == fsize) {
        lanTxProgress = 1.0f;
        lanTxHoldTimer = 0.45f;
    } else {
        lanTxActive = false;
        lanTxShowCover = false;
    }
    gUploadBusy = false;
    free(job);
    threadExit(0);
}

static int tcp_connect_nb(const char* ip, int port);

static void song_download_thread_entry(void* arg) {
    SongDownloadJob3ds* job = (SongDownloadJob3ds*)arg;
    LightLock_Lock(&lanLock);
    pendingTxCovReady = false;
    if (job->hasPreCover) {
        memcpy(pendingTxCov565, job->preCover565, sizeof(pendingTxCov565));
        pendingTxCovReady = true;
    }
    LightLock_Unlock(&lanLock);
    hasLanTxCoverTex = false;
    hasLanTxGrayTex = false;

    lanTxIsUpload = false;
    lanTxProgress = 0.0f;
    lanTxHoldTimer = 0.0f;
    snprintf(lanTxTitle, sizeof(lanTxTitle), "%s", (job->reqTitle[0]) ? job->reqTitle : job->reqFile);
    lanTxArtist[0] = '\0';
    lanTxAlbum[0] = '\0';
    lanTxShowCover = true;
    lanTxActive = true;

    uint64_t fsize = 0;
    uint64_t got = 0;
    char safeName[160] = "";
    char finalPath[1024] = "", partPath[1024] = "";
    bool ok = false;
    uint8_t* buf = (uint8_t*)malloc(8192);
    const char* failReason = buf ? "transfer interrupted" : "memory error";

    for (int attempt = 0; attempt < 4 && buf && lanThreadRun && !gDownloadCancel; attempt++) {
        if (attempt > 0) {
            for (int w = 0; w < 30 && lanThreadRun && !gDownloadCancel; w++) svcSleepThread(50 * 1000 * 1000LL);
            if (!lanThreadRun || gDownloadCancel) break;
        }
        if (!isWifiConnected) {
            for (int w = 0; w < 60 && !isWifiConnected && lanThreadRun && !gDownloadCancel; w++) svcSleepThread(50 * 1000 * 1000LL);
        }

        int s = tcp_connect_nb(job->ip, job->port);
        if (s < 0) {
            failReason = "connect failed";
            continue;
        }

        char cmd[320], cFile[128], cTitle[128];
        clean_pipe_copy(job->reqFile, cFile, sizeof(cFile));
        clean_pipe_copy(job->reqTitle, cTitle, sizeof(cTitle));
        snprintf(cmd, sizeof(cmd), "GET_SONG|%s|%s|%llu\n", cFile, cTitle, (unsigned long long)got);
        if (!send_exact_stream(s, cmd, strlen(cmd), 2500)) {
            failReason = "request send failed";
            close(s);
            continue;
        }

        char hdr[640];
        bool gotHeader = recv_line_stream(s, hdr, sizeof(hdr), 15000, &gDownloadCancel);
        if (!gotHeader || strncmp(hdr, "SONG|", 5) != 0) {
            if (gotHeader && strncmp(hdr, "ERR", 3) == 0) failReason = "PC file unavailable";
            else if (gotHeader && strncmp(hdr, "BUSY", 4) == 0) failReason = "PC busy";
            else failReason = "no response header";
            close(s);
            if (strncmp(hdr, "ERR", 3) == 0) break;
            continue;
        }

        char* f[6];
        int fn = split_pipes(hdr + 5, f, 6);
        if (fn < 2) { failReason = "bad response header"; close(s); break; }
        uint64_t totalSz = (uint64_t)strtoull(f[0], NULL, 10);
        int hasCovInline = (fn >= 3) ? atoi(f[1]) : 0;
        const char* rawName = (fn >= 3) ? f[2] : f[1];
        if (fsize != 0 && totalSz != fsize) {
            failReason = "file size changed";
            close(s);
            remove(partPath);
            got = 0;
            fsize = 0;
            finalPath[0] = '\0';
            partPath[0] = '\0';
            continue;
        }
        if (fn >= 4 && f[3][0] != '\0') snprintf(lanTxTitle, sizeof(lanTxTitle), "%.*s", (int)(sizeof(lanTxTitle) - 1), f[3]);
        else if (rawName && rawName[0] != '\0') snprintf(lanTxTitle, sizeof(lanTxTitle), "%.*s", (int)(sizeof(lanTxTitle) - 1), rawName);
        if (fn >= 5 && f[4][0] != '\0') snprintf(lanTxArtist, sizeof(lanTxArtist), "%.*s", (int)(sizeof(lanTxArtist) - 1), f[4]);
        if (fn >= 6 && f[5][0] != '\0') snprintf(lanTxAlbum, sizeof(lanTxAlbum), "%.*s", (int)(sizeof(lanTxAlbum) - 1), f[5]);
        if (totalSz == 0 || totalSz > (256ULL * 1024ULL * 1024ULL)) {
            failReason = "unsupported file size";
            close(s);
            break;
        }

        if (hasCovInline) {
            uint16_t cov565[64 * 64];
            if (!recv_exact_stream(s, cov565, sizeof(cov565), 4000, &gDownloadCancel)) {
                failReason = "cover receive failed";
                close(s);
                continue;
            }
            LightLock_Lock(&lanLock);
            memcpy(pendingTxCov565, cov565, sizeof(pendingTxCov565));
            pendingTxCovReady = true;
            LightLock_Unlock(&lanLock);
        }

        if (fsize == 0) {
            fsize = totalSz;
            sanitize_tx_filename_3ds(rawName, safeName, sizeof(safeName));
            char rxDir[512];
            get_received_songs_dir(rxDir, sizeof(rxDir));
            join_path(finalPath, sizeof(finalPath), rxDir, safeName);
            snprintf(partPath, sizeof(partPath), "%.*s.part", (int)(sizeof(partPath) - 6), finalPath);
        }

        FILE* out = fopen(partPath, (got > 0) ? "ab" : "wb");
        if (!out) { failReason = "SD card open failed"; close(s); break; }

        bool stepOk = true;
        while (got < fsize && lanThreadRun && !gDownloadCancel) {
            uint64_t rem = fsize - got;
            size_t chunk = (rem > 8192) ? 8192 : (size_t)rem;
            if (!recv_exact_stream(s, buf, chunk, 15000, &gDownloadCancel)) {
                failReason = "data receive failed";
                stepOk = false;
                break;
            }
            if (fwrite(buf, 1, chunk, out) != chunk) {
                failReason = "SD card write failed";
                stepOk = false;
                break;
            }
            got += chunk;
            lanTxProgress = (float)((double)got / (double)fsize);
        }
        fclose(out);
        close(s);

        if (stepOk && got == fsize) {
            ok = true;
            break;
        }
    }

    free(buf);

    if (ok && got == fsize && finalPath[0] != '\0') {
        remove(finalPath);
        if (rename(partPath, finalPath) == 0) {
            char rxDir[512];
            get_received_songs_dir(rxDir, sizeof(rxDir));
            snprintf(lanTxSavedDir, sizeof(lanTxSavedDir), "%s", rxDir);
            snprintf(lanTxSavedFile, sizeof(lanTxSavedFile), "%s", safeName);
            snprintf(lanTxSavedFullPath, sizeof(lanTxSavedFullPath), "%s", finalPath);
            snprintf(lanTxSavedLabel, sizeof(lanTxSavedLabel), "saved: %.24s", safeName);
            lanTxProgress = 1.0f;
            lanTxHoldTimer = 0.0f;
            lanTxAutoPlayPending = true;
            lanTxDoneNotice = true;
        } else {
            failReason = "SD card rename failed";
            remove(partPath);
            lanTxActive = false;
            lanTxShowCover = false;
            if (!gDownloadCancel) {
                snprintf(lanTxSavedLabel, sizeof(lanTxSavedLabel), "tx failed: %.44s", failReason);
                lanTxDoneNotice = true;
            }
        }
    } else {
        if (partPath[0] != '\0') remove(partPath);
        lanTxActive = false;
        lanTxShowCover = false;
        if (!gDownloadCancel) {
            snprintf(lanTxSavedLabel, sizeof(lanTxSavedLabel), "tx failed: %.44s", failReason);
            lanTxDoneNotice = true;
        }
    }
    gDownloadBusy = false;
    free(job);
    threadExit(0);
}

static void start_lan_song_pull(const char* srcId, const char* ip, int port, const char* reqFile, const char* reqTitle, const uint16_t* optCover565) {
    if (!ip || ip[0] == '\0') return;
    if ((reqFile == NULL || reqFile[0] == '\0') && (reqTitle == NULL || reqTitle[0] == '\0')) return;
    if (gDownloadBusy) {
        if (strcmp(gLastPullFile, reqFile ? reqFile : "") == 0 &&
            strcmp(gLastPullTitle, reqTitle ? reqTitle : "") == 0) return;
        gDownloadCancel = true;
        if (downloadThread) {
            if (R_SUCCEEDED(threadJoin(downloadThread, 1500000000ULL))) threadFree(downloadThread);
            downloadThread = NULL;
        }
        gDownloadCancel = false;
    } else if (downloadThread) {
        if (R_SUCCEEDED(threadJoin(downloadThread, 1000000000ULL))) threadFree(downloadThread);
        downloadThread = NULL;
    }

    SongDownloadJob3ds* job = (SongDownloadJob3ds*)calloc(1, sizeof(SongDownloadJob3ds));
    if (!job) return;
    snprintf(job->srcId, sizeof(job->srcId), "%.*s", (int)(sizeof(job->srcId) - 1), srcId ? srcId : "");
    snprintf(job->ip, sizeof(job->ip), "%.*s", (int)(sizeof(job->ip) - 1), ip);
    job->port = (port > 0) ? port : LAN_CTRL_PORT;
    snprintf(job->reqFile, sizeof(job->reqFile), "%.*s", (int)(sizeof(job->reqFile) - 1), reqFile ? reqFile : "");
    snprintf(job->reqTitle, sizeof(job->reqTitle), "%.*s", (int)(sizeof(job->reqTitle) - 1), reqTitle ? reqTitle : "");
    if (optCover565) {
        memcpy(job->preCover565, optCover565, sizeof(job->preCover565));
        job->hasPreCover = true;
    }
    snprintf(gLastPullFile, sizeof(gLastPullFile), "%.*s", (int)(sizeof(gLastPullFile) - 1), job->reqFile);
    snprintf(gLastPullTitle, sizeof(gLastPullTitle), "%.*s", (int)(sizeof(gLastPullTitle) - 1), job->reqTitle);
    gDownloadBusy = true;
    downloadThread = threadCreate(song_download_thread_entry, job, 24 * 1024, 0x3E, -1, false);
    if (!downloadThread) {
        gDownloadBusy = false;
        free(job);
    }
}

static void queue_lan_song_pull_by_id(const char* srcId, const char* reqFile, const char* reqTitle) {
    if (!srcId || srcId[0] == '\0') return;
    char ip[40] = "";
    int port = LAN_CTRL_PORT;
    LightLock_Lock(&lanLock);
    int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, srcId);
    if (pIdx >= 0 && pairedDevices[pIdx].online) {
        snprintf(ip, sizeof(ip), "%.*s", (int)(sizeof(ip) - 1), pairedDevices[pIdx].ip);
        port = (pairedDevices[pIdx].port > 0) ? pairedDevices[pIdx].port : LAN_CTRL_PORT;
    }
    LightLock_Unlock(&lanLock);
    if (ip[0] != '\0') start_lan_song_pull(srcId, ip, port, reqFile, reqTitle, NULL);
}

static void lan_worker_thread(void* arg) {
    (void)arg;
    int udpSock = -1, tcpListen = -1;
    u64 lastBeaconMs = 0, lastStateUdpMs = 0;
    bool prevPlay = false, prevPause = true, prevRep = false, prevShuf = false;
    float prevVol = -1.0f, prevTime = -1.0f;
    uint32_t prevCov = 0;
    uint8_t prevVis = 0;
    char prevTitle[64] = "";

    while (lanThreadRun) {
        if (!isWifiConnected || isAppSuspended || !socReady) {
            if (udpSock >= 0) { close(udpSock); udpSock = -1; }
            if (tcpListen >= 0) { close(tcpListen); tcpListen = -1; }
            svcSleepThread(250 * 1000 * 1000LL);
            continue;
        }

        if (udpSock < 0) {
            udpSock = socket(AF_INET, SOCK_DGRAM, 0);
            if (udpSock >= 0) {
                int one = 1;
                setsockopt(udpSock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                setsockopt(udpSock, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
                set_nonblock(udpSock);
                struct sockaddr_in baddr;
                memset(&baddr, 0, sizeof(baddr));
                baddr.sin_family = AF_INET;
                baddr.sin_port = htons(LAN_DISC_PORT);
                baddr.sin_addr.s_addr = htonl(INADDR_ANY);
                if (bind(udpSock, (struct sockaddr*)&baddr, sizeof(baddr)) < 0) { close(udpSock); udpSock = -1; }
            }
        }

        if (tcpListen < 0) {
            for (int tryPort = LAN_CTRL_PORT; tryPort < LAN_CTRL_PORT + 32; tryPort++) {
                int s = socket(AF_INET, SOCK_STREAM, 0);
                if (s < 0) break;
                int one = 1;
                setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
                set_nonblock(s);
                struct sockaddr_in laddr;
                memset(&laddr, 0, sizeof(laddr));
                laddr.sin_family = AF_INET;
                laddr.sin_port = htons((uint16_t)tryPort);
                laddr.sin_addr.s_addr = htonl(INADDR_ANY);
                if (bind(s, (struct sockaddr*)&laddr, sizeof(laddr)) == 0 && listen(s, 4) == 0) {
                    tcpListen = s;
                    myCtrlPort = tryPort;
                    break;
                }
                close(s);
            }
        }

        u64 now = osGetTime();
        if (udpSock >= 0 && now - lastBeaconMs >= 3000) {
            lastBeaconMs = now;
            char pkt[256];
            make_beacon_pkt(pkt, sizeof(pkt));
            udp_broadcast_pkt(udpSock, pkt);
        }

        if (udpSock >= 0 && pairedDeviceCount > 0) {
            bool stateDirty = forceStatePush;
            bool isActivelyPlaying = false;
            LightLock_Lock(&lanLock);
            isActivelyPlaying = (localSnap.playing && !localSnap.paused);
            float expectedTime = prevTime + ((prevPlay && !prevPause && lastStateUdpMs > 0) ? ((float)(now - lastStateUdpMs) / 1000.0f) : 0.0f);
            bool seekJumped = (prevTime >= 0.0f && fabsf(localSnap.curTime - expectedTime) > 0.75f);
            if (localSnap.playing != prevPlay || localSnap.paused != prevPause ||
                localSnap.repeat != prevRep || localSnap.shuffle != prevShuf ||
                fabsf(localSnap.volume - prevVol) > 0.01f || localSnap.covRev != prevCov ||
                localSnap.visFlags != prevVis || seekJumped ||
                strncmp(localSnap.title, prevTitle, sizeof(prevTitle) - 1) != 0) {
                stateDirty = true;
            }
            LightLock_Unlock(&lanLock);

            u64 periodicMs = isActivelyPlaying ? 1000 : 2500;
            if ((stateDirty && now - lastStateUdpMs >= 120) || (now - lastStateUdpMs >= periodicMs)) {
                lastStateUdpMs = now;
                forceStatePush = false;
                LightLock_Lock(&lanLock);
                prevPlay = localSnap.playing; prevPause = localSnap.paused;
                prevRep = localSnap.repeat; prevShuf = localSnap.shuffle;
                prevVol = localSnap.volume; prevTime = localSnap.curTime;
                prevCov = localSnap.covRev; prevVis = localSnap.visFlags;
                snprintf(prevTitle, sizeof(prevTitle), "%.*s", (int)(sizeof(prevTitle) - 1), localSnap.title);
                LightLock_Unlock(&lanLock);
                char spkt[512];
                format_state_msg(spkt, sizeof(spkt), true);
                udp_send_all_paired(udpSock, spkt);
            }
        }

        if (udpSock >= 0) {
            for (int r = 0; r < 48; r++) {
                uint8_t rx[768];
                struct sockaddr_in src;
                socklen_t slen = sizeof(src);
                int n = recvfrom(udpSock, rx, sizeof(rx) - 1, 0, (struct sockaddr*)&src, &slen);
                if (n <= 0) break;
                rx[n] = '\0';
                handle_udp_pkt(rx, n, inet_ntoa(src.sin_addr), udpSock, &src, now);
            }
        }

        now = osGetTime();
        LightLock_Lock(&lanLock);
        for (int i = 0; i < pairedDeviceCount; i++) {
            if (pairedDevices[i].online && now > pairedDevices[i].lastSeenMs && (now - pairedDevices[i].lastSeenMs > 18000)) {
                pairedDevices[i].online = false;
                pairedDevices[i].playing = false;
                pairedDevices[i].paused = true;
            }
        }
        for (int i = 0; i < nearbyDeviceCount; ) {
            if (now > nearbyDevices[i].lastSeenMs && (now - nearbyDevices[i].lastSeenMs > 15000)) {
                for (int k = i; k + 1 < nearbyDeviceCount; k++) nearbyDevices[k] = nearbyDevices[k + 1];
                nearbyDeviceCount--;
            } else {
                i++;
            }
        }
        LightLock_Unlock(&lanLock);

        if (tcpListen >= 0) {
            struct sockaddr_in caddr;
            socklen_t clen = sizeof(caddr);
            int cs = accept(tcpListen, (struct sockaddr*)&caddr, &clen);
            if (cs >= 0) {
                set_nonblock(cs);
                const char* cIp = inet_ntoa(caddr.sin_addr);
                char req[320] = "";
                size_t got = 0;
                u64 dl = osGetTime() + 280;
                while (got + 1 < sizeof(req) && osGetTime() < dl) {
                    int n = recv(cs, req + got, sizeof(req) - 1 - got, 0);
                    if (n > 0) {
                        got += (size_t)n;
                        req[got] = '\0';
                        if (strchr(req, '\n') != NULL) break;
                    } else if (n == 0) break;
                    else svcSleepThread(5 * 1000 * 1000LL);
                }
                char* nl = strpbrk(req, "\r\n");
                if (nl) *nl = '\0';

                bool keepSocketOpen = false;
                if (strncmp(req, "GET_SONG|", 9) == 0) {
                    if (gUploadBusy) {
                        send_exact_stream(cs, "BUSY\n", 5, 400);
                    } else {
                        char gCopy[320];
                        snprintf(gCopy, sizeof(gCopy), "%.*s", (int)(sizeof(gCopy) - 1), req + 9);
                        char* gf[3];
                        int gfn = split_pipes(gCopy, gf, 3);
                        const char* reqF = (gfn >= 1) ? gf[0] : "";
                        const char* reqT = (gfn >= 2) ? gf[1] : "";
                        uint64_t reqOff = (gfn >= 3) ? (uint64_t)strtoull(gf[2], NULL, 10) : 0;
                        SongUploadJob3ds* ujob = (SongUploadJob3ds*)calloc(1, sizeof(SongUploadJob3ds));
                        if (ujob) {
                            ujob->cs = cs;
                            ujob->offset = reqOff;
                            find_song_path_for_lan(reqF, reqT, ujob->songPath, sizeof(ujob->songPath));
                            LightLock_Lock(&lanLock);
                            if (currentTrackPath[0] != '\0' && strcasecmp(ujob->songPath, currentTrackPath) == 0 && localSnap.covRev != 0) {
                                ujob->hasCov = true;
                                memcpy(ujob->cov565, localCover565, sizeof(ujob->cov565));
                            } else {
                                ujob->hasCov = false;
                            }
                            LightLock_Unlock(&lanLock);
                            gUploadBusy = true;
                            if (uploadThread) {
                                if (R_SUCCEEDED(threadJoin(uploadThread, 1000000000ULL))) threadFree(uploadThread);
                                uploadThread = NULL;
                            }
                            uploadThread = threadCreate(song_upload_thread_entry, ujob, 24 * 1024, 0x3E, -1, false);
                            if (uploadThread) keepSocketOpen = true;
                            else {
                                gUploadBusy = false;
                                free(ujob);
                            }
                        }
                    }
                } else if (strcmp(req, "COVER") == 0) {
                    LightLock_Lock(&lanLock);
                    memcpy(txCovTmp, localCover565, sizeof(txCovTmp));
                    LightLock_Unlock(&lanLock);
                    send_all_timeout(cs, txCovTmp, sizeof(txCovTmp), 1200);
                } else if (strcmp(req, "IDENT") == 0) {
                    send_tcp_ident(cs);
                } else if (strncmp(req, "PAIR|", 5) == 0) {
                    apply_pair_cmd(req + 5, cIp, now);
                    send_tcp_ident(cs);
                } else {
                    if (req[0] != '\0' && strcmp(req, "STATUS") != 0) {
                        push_in_cmd(req);
                        svcSleepThread(25 * 1000 * 1000LL);
                    }
                    char reply[768];
                    format_state_msg(reply, sizeof(reply), false);
                    send_all_timeout(cs, reply, strlen(reply), 450);
                }
                if (!keepSocketOpen) close(cs);
            }
        }

        char activeId[16] = "", activeIp[40] = "";
        uint32_t wantRev = 0, curFetchedRev = 0;
        for (int burst = 0; burst < 8; burst++) {
            OutCmd pending;
            memset(&pending, 0, sizeof(pending));
            LightLock_Lock(&lanLock);
            if (outCmdHead != outCmdTail) {
                pending = outCmdQ[outCmdHead];
                outCmdHead = (outCmdHead + 1) % LAN_CMD_Q_LEN;
            }
            LightLock_Unlock(&lanLock);
            if (pending.cmd[0] == '\0' || pending.ip[0] == '\0') break;

            bool sentTcp = false;
            if (strncmp(pending.cmd, "PAIR|", 5) == 0 || pending.id[0] == '\0' || udpSock < 0) {
                char resp[768];
                if (tcp_talk_peer(pending.ip, pending.port, pending.cmd, resp, sizeof(resp))) {
                    if (strncmp(resp, "STATE|", 6) == 0) parse_state_fields(resp + 6, osGetTime());
                    sentTcp = true;
                }
            }
            if (!sentTcp && udpSock >= 0 && pending.id[0] != '\0') {
                char ucmd[320];
                snprintf(ucmd, sizeof(ucmd), "FRTN_CMD|%s|%s", pending.id, pending.cmd);
                udp_send_str(udpSock, pending.ip, ucmd);
            }
            if (sentTcp) break;
        }

        LightLock_Lock(&lanLock);
        if (lanControlRemote && activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount && pairedDevices[activeRemoteIdx].online) {
            snprintf(activeId, sizeof(activeId), "%s", pairedDevices[activeRemoteIdx].id);
            snprintf(activeIp, sizeof(activeIp), "%s", pairedDevices[activeRemoteIdx].ip);
        }
        wantRev = remoteCovRev;
        curFetchedRev = fetchedCovRev;
        LightLock_Unlock(&lanLock);

        if (!lanTxActive && udpSock >= 0 && lanControlRemote && activeIp[0] && activeId[0] && wantRev != 0 && wantRev != curFetchedRev) {
            if (rxCovRev != wantRev || (curFetchedRev == 0 && rxCovMask == 0xFFFFFFFFu)) {
                rxCovRev = wantRev; rxCovMask = 0; rxCovBatch = 0; nextCovReqMs = 0;
            }
            uint32_t missing = ~rxCovMask;
            if (missing != 0 && now >= nextCovReqMs) {
                char creq[96];
                snprintf(creq, sizeof(creq), "FRTN_CMD|%s|COVREQ|%u|%08X", activeId, (unsigned)wantRev, (unsigned)missing);
                udp_send_str(udpSock, activeIp, creq);
                rxCovBatch = 0;
                nextCovReqMs = now + 200;
            }
        }

        svcSleepThread(25 * 1000 * 1000LL);
    }

    if (udpSock >= 0) close(udpSock);
    if (tcpListen >= 0) close(tcpListen);
}

void init_lan_stuff(void) {
    LightLock_Init(&lanLock);
    memset(&localSnap, 0, sizeof(localSnap));
    memset(&remoteSnap, 0, sizeof(remoteSnap));
    memset(localCover565, 0, sizeof(localCover565));
    load_self_dev_cfg();
    load_paired_devs();

    lanCoverSubtex.width = 64; lanCoverSubtex.height = 64;
    lanCoverSubtex.left = 0.0f; lanCoverSubtex.top = 1.0f;
    lanCoverSubtex.right = 1.0f; lanCoverSubtex.bottom = 0.0f;

    socBuffer = (u32*)memalign(0x1000, SOC_BUF_SIZE);
    if (socBuffer) {
        if (R_SUCCEEDED(socInit(socBuffer, SOC_BUF_SIZE))) {
            socReady = true;
            lanThreadRun = true;
            lanThread = threadCreate(lan_worker_thread, NULL, 32 * 1024, 0x3C, -1, false);
        } else {
            free(socBuffer);
            socBuffer = NULL;
        }
    }
}

void nuke_lan_stuff(void) {
    lanThreadRun = false;
    gDownloadCancel = true;
    if (uploadThread) {
        if (R_SUCCEEDED(threadJoin(uploadThread, 2000000000ULL))) threadFree(uploadThread);
        uploadThread = NULL;
    }
    if (downloadThread) {
        if (R_SUCCEEDED(threadJoin(downloadThread, 2000000000ULL))) threadFree(downloadThread);
        downloadThread = NULL;
    }
    if (lanThread) {
        if (R_SUCCEEDED(threadJoin(lanThread, 2000000000ULL))) threadFree(lanThread);
        lanThread = NULL;
    }
    if (hasLanCoverTex) { C3D_TexDelete(&lanCoverTex); hasLanCoverTex = false; }
    if (hasLanCoverBlurTex) { C3D_TexDelete(&lanCoverBlurTex); hasLanCoverBlurTex = false; }
    if (hasLanTxCoverTex) { C3D_TexDelete(&lanTxCoverTex); hasLanTxCoverTex = false; }
    if (hasLanTxGrayTex) { C3D_TexDelete(&lanTxGrayTex); hasLanTxGrayTex = false; }
    if (hasLanTxBlurTex) { C3D_TexDelete(&lanTxBlurTex); hasLanTxBlurTex = false; }
    if (socReady) { socExit(); socReady = false; }
    free(socBuffer); socBuffer = NULL;
}

void send_lan_cmd(const char* cmd) {
    if (!cmd || cmd[0] == '\0') return;
    char id[16] = "", ip[40] = "";
    int port = LAN_CTRL_PORT;
    LightLock_Lock(&lanLock);
    if (activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
        snprintf(id, sizeof(id), "%s", pairedDevices[activeRemoteIdx].id);
        snprintf(ip, sizeof(ip), "%s", pairedDevices[activeRemoteIdx].ip);
        port = (pairedDevices[activeRemoteIdx].port > 0) ? pairedDevices[activeRemoteIdx].port : LAN_CTRL_PORT;
    }
    LightLock_Unlock(&lanLock);
    if (ip[0] != '\0') push_out_cmd(id, ip, port, cmd);
}

void send_lan_remote_play(const char* fileName, const char* title) {
    if (!lanControlRemote) return;
    char cFile[128] = "", cTitle[96] = "", cmd[280];
    clean_pipe_copy(path_basename(fileName ? fileName : ""), cFile, sizeof(cFile));
    clean_pipe_copy((title && title[0]) ? title : cFile, cTitle, sizeof(cTitle));
    snprintf(cmd, sizeof(cmd), "PLAY_REMOTE|%s|%s|%s", cFile, cTitle, myDeviceId);
    send_lan_cmd(cmd);
}

static void follow_paired_device_by_id(const char* targetId) {
    if (!targetId || targetId[0] == '\0' || strcmp(targetId, myDeviceId) == 0) return;
    char stId[16] = "", stIp[40] = "";
    int stPort = LAN_CTRL_PORT;
    LightLock_Lock(&lanLock);
    int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, targetId);
    if (pIdx >= 0 && pairedDevices[pIdx].online) {
        bool changed = (!lanControlRemote || activeRemoteIdx != pIdx);
        activeRemoteIdx = pIdx;
        lanControlRemote = true;
        lanActiveRemoteType = pairedDevices[pIdx].type;
        lanPeerPlaying = pairedDevices[pIdx].playing;
        lanPeerPaused = pairedDevices[pIdx].paused;
        if (changed) {
            fetchedCovRev = 0;
            remoteCovRev = 0;
            clearLanCoverRequested = true;
        }
        snprintf(stId, sizeof(stId), "%s", pairedDevices[pIdx].id);
        snprintf(stIp, sizeof(stIp), "%s", pairedDevices[pIdx].ip);
        stPort = (pairedDevices[pIdx].port > 0) ? pairedDevices[pIdx].port : LAN_CTRL_PORT;
    }
    LightLock_Unlock(&lanLock);
    if (stIp[0] != '\0') push_out_cmd(stId, stIp, stPort, "STATUS");
}

static void notify_bystanders_follow(const char* oldDomId, const char* newDomId) {
    if (!newDomId || newDomId[0] == '\0') return;
    char ids[MAX_PAIRED_DEVICES][16];
    char ips[MAX_PAIRED_DEVICES][40];
    int ports[MAX_PAIRED_DEVICES];
    int cnt = 0;
    LightLock_Lock(&lanLock);
    for (int i = 0; i < pairedDeviceCount; i++) {
        if (!pairedDevices[i].online || pairedDevices[i].ip[0] == '\0') continue;
        if (oldDomId && oldDomId[0] != '\0' && strcmp(pairedDevices[i].id, oldDomId) == 0) continue;
        if (strcmp(pairedDevices[i].id, newDomId) == 0) continue;
        snprintf(ids[cnt], sizeof(ids[cnt]), "%.*s", (int)(sizeof(ids[cnt]) - 1), pairedDevices[i].id);
        snprintf(ips[cnt], sizeof(ips[cnt]), "%.*s", (int)(sizeof(ips[cnt]) - 1), pairedDevices[i].ip);
        ports[cnt] = (pairedDevices[i].port > 0) ? pairedDevices[i].port : LAN_CTRL_PORT;
        cnt++;
    }
    LightLock_Unlock(&lanLock);
    if (cnt == 0) return;
    char fcmd[48];
    snprintf(fcmd, sizeof(fcmd), "FOLLOW|%s", newDomId);
    for (int i = 0; i < cnt; i++) push_out_cmd(ids[i], ips[i], ports[i], fcmd);
}

void pick_lan_device(int pairedIdx) {
    if (pairedIdx < 0) {
        char prevId[16] = "", prevIp[40] = "", remFile[128] = "", remTitle[128] = "";
        float remTime = 0.0f;
        int prevPort = LAN_CTRL_PORT;
        bool wasRemote = false;
        bool hasPreCov = false;
        uint16_t preCov565[64 * 64];

        LightLock_Lock(&lanLock);
        if (lanControlRemote && activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
            wasRemote = true;
            snprintf(prevId, sizeof(prevId), "%s", pairedDevices[activeRemoteIdx].id);
            snprintf(prevIp, sizeof(prevIp), "%s", pairedDevices[activeRemoteIdx].ip);
            prevPort = (pairedDevices[activeRemoteIdx].port > 0) ? pairedDevices[activeRemoteIdx].port : LAN_CTRL_PORT;
            snprintf(remFile, sizeof(remFile), "%.*s", (int)(sizeof(remFile) - 1), lanRemoteFile);
            snprintf(remTitle, sizeof(remTitle), "%.*s", (int)(sizeof(remTitle) - 1), lanRemoteTitle);
            remTime = lanRemoteTime;
            if (fetchedCovRev != 0) {
                memcpy(preCov565, rxCovBuf, sizeof(preCov565));
                hasPreCov = true;
            }
        }
        activeRemoteIdx = -1;
        lanControlRemote = false;
        localOverrideUntilMs = osGetTime() + 6000;
        LightLock_Unlock(&lanLock);

        if (wasRemote) {
            bool needSyncFromPeer = (remFile[0] == '\0' && remTitle[0] == '\0');
            if (prevIp[0] != '\0') {
                char ycmd[64];
                snprintf(ycmd, sizeof(ycmd), needSyncFromPeer ? "YIELD|%s|SYNC" : "YIELD|%s", myDeviceId);
                push_out_cmd(prevId, prevIp, prevPort, ycmd);
            }
            notify_bystanders_follow(prevId, myDeviceId);
            beep_hi_sfx();
            if (!needSyncFromPeer) {
                if (hunt_and_play_song(remFile, remTitle, remTime)) {
                    forceStatePush = true;
                    snprintf(pairNoticeText, sizeof(pairNoticeText), "synced: %.22s", myDeviceName);
                    pairNoticeTimer = 1.8f;
                    return;
                }
                if (prevIp[0] != '\0') {
                    start_lan_song_pull(prevId, prevIp, prevPort, remFile, remTitle, hasPreCov ? preCov565 : NULL);
                }
            }
        }
        snprintf(pairNoticeText, sizeof(pairNoticeText), "activv: %.24s", myDeviceName);
        pairNoticeTimer = 1.6f;
        return;
    }

    char prevId[16] = "", prevIp[40] = "";
    int prevPort = LAN_CTRL_PORT;
    char targetId[16] = "", targetIp[40] = "", targetName[40] = "", handoffFile[128] = "", handoffTitle[96] = "";
    float handoffPos = 0.0f;
    bool wasRemote = false, alreadyActive = false, hasHandoff = false, isOnline = false;
    int targetPort = LAN_CTRL_PORT;

    LightLock_Lock(&lanLock);
    if (lanControlRemote && activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
        wasRemote = true;
        alreadyActive = (activeRemoteIdx == pairedIdx);
        snprintf(prevId, sizeof(prevId), "%s", pairedDevices[activeRemoteIdx].id);
        snprintf(prevIp, sizeof(prevIp), "%s", pairedDevices[activeRemoteIdx].ip);
        prevPort = (pairedDevices[activeRemoteIdx].port > 0) ? pairedDevices[activeRemoteIdx].port : LAN_CTRL_PORT;
    }
    if (!wasRemote && currentTrackPath[0] != '\0' && (isPlaying || currentTrackTitle[0] != '\0')) {
        clean_pipe_copy(path_basename(currentTrackPath), handoffFile, sizeof(handoffFile));
        clean_pipe_copy(currentTrackTitle[0] ? currentTrackTitle : currentTrackName, handoffTitle, sizeof(handoffTitle));
        handoffPos = songTime;
        hasHandoff = (handoffFile[0] || handoffTitle[0]);
    } else if (wasRemote && (lanRemoteFile[0] || lanRemoteTitle[0])) {
        clean_pipe_copy(lanRemoteFile, handoffFile, sizeof(handoffFile));
        clean_pipe_copy(lanRemoteTitle, handoffTitle, sizeof(handoffTitle));
        handoffPos = lanRemoteTime;
        hasHandoff = true;
    }
    if (pairedIdx < pairedDeviceCount) {
        isOnline = pairedDevices[pairedIdx].online;
        snprintf(targetId, sizeof(targetId), "%s", pairedDevices[pairedIdx].id);
        snprintf(targetIp, sizeof(targetIp), "%s", pairedDevices[pairedIdx].ip);
        snprintf(targetName, sizeof(targetName), "%s", pairedDevices[pairedIdx].name);
        targetPort = (pairedDevices[pairedIdx].port > 0) ? pairedDevices[pairedIdx].port : LAN_CTRL_PORT;
        if (isOnline && !alreadyActive) {
            activeRemoteIdx = pairedIdx;
            lanControlRemote = true;
            lanActiveRemoteType = pairedDevices[pairedIdx].type;
            lanPeerPlaying = pairedDevices[pairedIdx].playing;
            lanPeerPaused = pairedDevices[pairedIdx].paused;
            fetchedCovRev = remoteCovRev = 0;
            clearLanCoverRequested = true;
        }
    }
    LightLock_Unlock(&lanLock);

    if (!isOnline) {
        snprintf(pairNoticeText, sizeof(pairNoticeText), "device sleepin,,");
        pairNoticeTimer = 1.8f;
        return;
    }
    if (alreadyActive) {
        snprintf(pairNoticeText, sizeof(pairNoticeText), "connectedd: %.24s!", targetName);
        pairNoticeTimer = 1.6f;
        return;
    }

    if (!wasRemote) {
        if (isPlaying && !isPaused) { isPaused = true; ndspChnSetPaused(AUDIO_CHANNEL, true); }
        beep_goodbye_sfx();
    } else if (prevIp[0] != '\0') {
        char ycmd[48];
        snprintf(ycmd, sizeof(ycmd), "YIELD|%s", targetId);
        push_out_cmd(prevId, prevIp, prevPort, ycmd);
    }

    if (hasHandoff) {
        char hcmd[280];
        const char* srcId = wasRemote ? prevId : myDeviceId;
        snprintf(hcmd, sizeof(hcmd), "HANDOFF|%s|%.2f|%s|%s", handoffFile, handoffPos, handoffTitle, srcId);
        push_out_cmd(targetId, targetIp, targetPort, hcmd);
    } else {
        push_out_cmd(targetId, targetIp, targetPort, "TAKEOVER");
    }
    notify_bystanders_follow(wasRemote ? prevId : myDeviceId, targetId);
    snprintf(pairNoticeText, sizeof(pairNoticeText), "connectedd: %.24s!", targetName);
    pairNoticeTimer = 1.8f;
}

void pair_nearby_dev(int nearbyIdx) {
    FrDevice d;
    bool ok = false;
    LightLock_Lock(&lanLock);
    if (nearbyIdx >= 0 && nearbyIdx < nearbyDeviceCount) {
        d = nearbyDevices[nearbyIdx];
        upsert_paired_locked(d.id, d.type, d.name, d.ip, d.port, true, osGetTime());
        ok = true;
    }
    LightLock_Unlock(&lanLock);
    if (!ok) return;

    char cleanN[40], cmd[96];
    clean_pipe_copy(myDeviceName, cleanN, sizeof(cleanN));
    snprintf(cmd, sizeof(cmd), "PAIR|%s|3DS|%s|%d", myDeviceId, cleanN, myCtrlPort);
    push_out_cmd(d.id, d.ip, d.port, cmd);

    snprintf(pairNoticeText, sizeof(pairNoticeText), "paired: %.24s!", d.name);
    pairNoticeTimer = 1.8f;
}

void yeet_paired_dev(int pairedIdx) {
    LightLock_Lock(&lanLock);
    if (pairedIdx >= 0 && pairedIdx < pairedDeviceCount) {
        if (activeRemoteIdx == pairedIdx) { activeRemoteIdx = -1; lanControlRemote = false; }
        else if (activeRemoteIdx > pairedIdx) activeRemoteIdx--;
        for (int i = pairedIdx; i + 1 < pairedDeviceCount; i++) pairedDevices[i] = pairedDevices[i + 1];
        pairedDeviceCount--;
        save_paired_locked();
    }
    LightLock_Unlock(&lanLock);
    snprintf(pairNoticeText, sizeof(pairNoticeText), "device deleted!");
    pairNoticeTimer = 1.5f;
}

void rename_lan_dev(int pairedIdx, u64* lastTickPtr) {
    char inputBuf[40] = "";
    LightLock_Lock(&lanLock);
    if (pairedIdx >= 0 && pairedIdx < pairedDeviceCount) {
        snprintf(inputBuf, sizeof(inputBuf), "%s", pairedDevices[pairedIdx].name);
    }
    LightLock_Unlock(&lanLock);
    if (inputBuf[0] == '\0') return;

    if (prompt_swkbd_thingy("device name,,,", "cancel", "save", 24, inputBuf, sizeof(inputBuf), lastTickPtr) == SWKBD_BUTTON_RIGHT && inputBuf[0]) {
        LightLock_Lock(&lanLock);
        if (pairedIdx >= 0 && pairedIdx < pairedDeviceCount) {
            clean_pipe_copy(inputBuf, pairedDevices[pairedIdx].name, sizeof(pairedDevices[pairedIdx].name));
            pairedDevices[pairedIdx].customName = true;
            save_paired_locked();
        }
        LightLock_Unlock(&lanLock);
        snprintf(pairNoticeText, sizeof(pairNoticeText), "renamed!!");
        pairNoticeTimer = 1.5f;
    }
}

void rename_this_3ds(u64* lastTickPtr) {
    char inputBuf[40] = "";
    LightLock_Lock(&lanLock);
    snprintf(inputBuf, sizeof(inputBuf), "%s", myDeviceName);
    LightLock_Unlock(&lanLock);

    if (prompt_swkbd_thingy("this 3ds name...", "cancel", "save", 24, inputBuf, sizeof(inputBuf), lastTickPtr) == SWKBD_BUTTON_RIGHT && inputBuf[0]) {
        LightLock_Lock(&lanLock);
        clean_pipe_copy(inputBuf, myDeviceName, sizeof(myDeviceName));
        save_self_dev_cfg();
        LightLock_Unlock(&lanLock);
        snprintf(pairNoticeText, sizeof(pairNoticeText), "saved name!");
        pairNoticeTimer = 1.5f;
    }
}

void claim_local_play(void) {
    char pauseId[16] = "", pauseIp[40] = "";
    int pausePort = LAN_CTRL_PORT;
    LightLock_Lock(&lanLock);
    localOverrideUntilMs = osGetTime() + 6000;
    if (lanControlRemote && activeRemoteIdx >= 0 && activeRemoteIdx < pairedDeviceCount) {
        snprintf(pauseId, sizeof(pauseId), "%s", pairedDevices[activeRemoteIdx].id);
        snprintf(pauseIp, sizeof(pauseIp), "%s", pairedDevices[activeRemoteIdx].ip);
        pausePort = pairedDevices[activeRemoteIdx].port;
    }
    lanControlRemote = false;
    activeRemoteIdx = -1;
    LightLock_Unlock(&lanLock);
    if (pauseIp[0] != '\0') push_out_cmd(pauseId, pauseIp, pausePort, "PAUSE_LOCAL");
}

bool is_any_lan_peer_playing(void) {
    if (lanControlRemote && lanPeerPlaying && !lanPeerPaused) return true;
    bool any = false;
    LightLock_Lock(&lanLock);
    for (int i = 0; i < pairedDeviceCount; i++) {
        if (pairedDevices[i].online && pairedDevices[i].playing && !pairedDevices[i].paused) {
            any = true;
            break;
        }
    }
    LightLock_Unlock(&lanLock);
    return any;
}

static void build_gray_tex_from_rgba8(C3D_Tex* src, C3D_Tex* dst, bool* hasDst) {
    if (!src || !src->data || !dst || src->width <= 0 || src->height <= 0) return;
    bool reuse = (dst->data != NULL && dst->width == src->width && dst->height == src->height && (*hasDst));
    if (!reuse) {
        if (dst->data && *hasDst) C3D_TexDelete(dst);
        *hasDst = false;
        if (!C3D_TexInit(dst, src->width, src->height, GPU_RGBA8)) return;
        C3D_TexSetFilter(dst, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(dst, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    }
    const uint32_t* sPx = (const uint32_t*)src->data;
    uint32_t* dPx = (uint32_t*)dst->data;
    if (!sPx || !dPx) return;
    size_t n = (size_t)src->width * (size_t)src->height;
    for (size_t i = 0; i < n; i++) {
        uint32_t p = sPx[i];
        uint32_t r = (p >> 24) & 0xFF;
        uint32_t g = (p >> 16) & 0xFF;
        uint32_t b = (p >> 8) & 0xFF;
        uint32_t a = p & 0xFF;
        uint32_t lum = ((77 * r + 150 * g + 29 * b) >> 8);
        lum = (lum * 208) >> 8;
        dPx[i] = (lum << 24) | (lum << 16) | (lum << 8) | a;
    }
    C3D_TexFlush(dst);
    *hasDst = true;
}

static void build_blurred_tex_from_rgba8(C3D_Tex* dst, bool* hasDst, const uint8_t* rgba) {
    if (!dst || !hasDst || !rgba) return;
    static uint8_t blurA[64 * 64 * 4];
    static uint8_t blurB[64 * 64 * 4];
    memcpy(blurA, rgba, sizeof(blurA));
    for (int pass = 0; pass < 2; pass++) {
        const uint8_t* src = (pass == 0) ? blurA : blurB;
        uint8_t* out = (pass == 0) ? blurB : blurA;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 64; x++) {
                int ar = 0, ag = 0, ab = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    int ny = (y + dy < 0) ? 0 : ((y + dy > 63) ? 63 : y + dy);
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = (x + dx < 0) ? 0 : ((x + dx > 63) ? 63 : x + dx);
                        int si = (ny * 64 + nx) * 4;
                        ar += src[si];
                        ag += src[si + 1];
                        ab += src[si + 2];
                    }
                }
                int di = (y * 64 + x) * 4;
                out[di] = (uint8_t)(ar / 9);
                out[di + 1] = (uint8_t)(ag / 9);
                out[di + 2] = (uint8_t)(ab / 9);
                out[di + 3] = 255;
            }
        }
    }
    put_rgba8_in_tex(dst, hasDst, blurA, 64, 64, 64, 64);
}

void tick_lan_stuff(float dt, u64* lastTickPtr) {
    static bool wasRemoteLrc = false;
    static char lastRemoteLrcKey[384] = "";

    if (clearLanCoverRequested) {
        clearLanCoverRequested = false;
        if (hasLanCoverTex) { C3D_TexDelete(&lanCoverTex); hasLanCoverTex = false; }
        if (hasLanCoverBlurTex) { C3D_TexDelete(&lanCoverBlurTex); hasLanCoverBlurTex = false; }
    }

    if (pendingTxCovReady) {
        static uint16_t cov565[64 * 64];
        LightLock_Lock(&lanLock);
        memcpy(cov565, pendingTxCov565, sizeof(cov565));
        pendingTxCovReady = false;
        LightLock_Unlock(&lanLock);

        uint8_t* rgba = (uint8_t*)malloc(64 * 64 * 4);
        if (rgba) {
            for (int i = 0; i < 64 * 64; i++) {
                uint16_t p = cov565[i];
                rgba[i * 4 + 0] = (uint8_t)(((p >> 11) & 0x1F) * 255 / 31);
                rgba[i * 4 + 1] = (uint8_t)(((p >> 5) & 0x3F) * 255 / 63);
                rgba[i * 4 + 2] = (uint8_t)((p & 0x1F) * 255 / 31);
                rgba[i * 4 + 3] = 255;
            }
            put_rgba8_in_tex(&lanTxCoverTex, &hasLanTxCoverTex, rgba, 64, 64, 64, 64);
            if (!lanTxIsUpload) build_blurred_tex_from_rgba8(&lanTxBlurTex, &hasLanTxBlurTex, rgba);
            hasLanTxGrayTex = false;
            free(rgba);
        }
    }

    if (lanTxShowCover && lanTxActive && !hasLanTxGrayTex) {
        if (lanTxIsUpload && hasCoverCurrent && coverTexCurrent.data) {
            build_gray_tex_from_rgba8(&coverTexCurrent, &lanTxGrayTex, &hasLanTxGrayTex);
        } else if (hasLanTxCoverTex && lanTxCoverTex.data) {
            build_gray_tex_from_rgba8(&lanTxCoverTex, &lanTxGrayTex, &hasLanTxGrayTex);
        }
    }

    if (lanTxActive && isPlaying && !isPaused) {
        isPaused = true;
        ndspChnSetPaused(AUDIO_CHANNEL, true);
    }

    if (lanTxDoneNotice) {
        lanTxDoneNotice = false;
        lanTxHoldTimer = 0.0f;
        lanTxActive = false;
        lanTxShowCover = false;
        if (hasLanTxCoverTex) { C3D_TexDelete(&lanTxCoverTex); hasLanTxCoverTex = false; }
        if (hasLanTxGrayTex) { C3D_TexDelete(&lanTxGrayTex); hasLanTxGrayTex = false; }
        if (hasLanTxBlurTex) { C3D_TexDelete(&lanTxBlurTex); hasLanTxBlurTex = false; }
        snprintf(pairNoticeText, sizeof(pairNoticeText), "%.47s", lanTxSavedLabel);
        pairNoticeTimer = 1.8f;
        if (lanTxAutoPlayPending && lanTxSavedFullPath[0] != '\0' && lanTxSavedFile[0] != '\0') {
            lanTxAutoPlayPending = false;
            if (lanTxSavedDir[0] != '\0') open_dir_list(lanTxSavedDir);
            int newIdx = -1;
            sync_play_queue(lanTxSavedFile, &newIdx);
            if (newIdx >= 0) play_queue_idx(newIdx, TRANS_NONE);
            else play_song_now(lanTxSavedFullPath, lanTxSavedFile, -1, TRANS_NONE);
        }
    }
    if (lanTxActive && lanTxHoldTimer > 0.0f) {
        lanTxHoldTimer -= dt;
        if (lanTxHoldTimer <= 0.0f) {
            lanTxHoldTimer = 0.0f;
            lanTxActive = false;
            lanTxShowCover = false;
            if (hasLanTxCoverTex) { C3D_TexDelete(&lanTxCoverTex); hasLanTxCoverTex = false; }
            if (hasLanTxGrayTex) { C3D_TexDelete(&lanTxGrayTex); hasLanTxGrayTex = false; }
            if (hasLanTxBlurTex) { C3D_TexDelete(&lanTxBlurTex); hasLanTxBlurTex = false; }
        }
    }

    if (downloadedCovReady) {
        static uint16_t cov565[64 * 64];
        LightLock_Lock(&lanLock);
        memcpy(cov565, downloadedCov565, sizeof(cov565));
        downloadedCovReady = false;
        LightLock_Unlock(&lanLock);

        uint8_t* rgba = (uint8_t*)malloc(64 * 64 * 4);
        if (rgba) {
            uint64_t sumR = 0, sumG = 0, sumB = 0;
            for (int i = 0; i < 64 * 64; i++) {
                uint16_t p = cov565[i];
                uint8_t r = (uint8_t)(((p >> 11) & 0x1F) * 255 / 31);
                uint8_t g = (uint8_t)(((p >> 5) & 0x3F) * 255 / 63);
                uint8_t b = (uint8_t)((p & 0x1F) * 255 / 31);
                sumR += r; sumG += g; sumB += b;
                rgba[i * 4 + 0] = r;
                rgba[i * 4 + 1] = g;
                rgba[i * 4 + 2] = b;
                rgba[i * 4 + 3] = 255;
            }
            lanCoverAvgR = (uint8_t)(sumR / (64 * 64));
            lanCoverAvgG = (uint8_t)(sumG / (64 * 64));
            lanCoverAvgB = (uint8_t)(sumB / (64 * 64));
            put_rgba8_in_tex(&lanCoverTex, &hasLanCoverTex, rgba, 64, 64, 64, 64);

            build_blurred_tex_from_rgba8(&lanCoverBlurTex, &hasLanCoverBlurTex, rgba);
            free(rgba);
        }
    }

    static uint16_t curCov565[64 * 64];
    uint32_t curCovRev = 0;
    grab_cover_565(curCov565, &curCovRev);
    if (curCovRev != 0 && curCovRev != localCoverCachedRev) {
        LightLock_Lock(&lanLock);
        memcpy(localCover565, curCov565, sizeof(localCover565));
        localCoverCachedRev = curCovRev;
        LightLock_Unlock(&lanLock);
    }

    char autoId[16] = "", autoIp[40] = "";
    int autoPort = LAN_CTRL_PORT;
    u64 now = osGetTime();

    LightLock_Lock(&lanLock);
    localSnap.playing  = isPlaying;
    localSnap.paused   = isPaused;
    localSnap.curTime  = songTime;
    localSnap.duration = songDuration;
    localSnap.volume   = volumeGain;
    localSnap.repeat   = repeatEnabled;
    localSnap.shuffle  = shuffleEnabled;
    localSnap.bpm      = detectedBPM;
    localSnap.covRev   = localCoverCachedRev;
    localSnap.visFlags = lanLocalVisFlags;
    snprintf(localSnap.title, sizeof(localSnap.title), "%s", currentTrackTitle[0] ? currentTrackTitle : currentTrackName);
    snprintf(localSnap.artist, sizeof(localSnap.artist), "%s", currentTrackArtist);
    snprintf(localSnap.album, sizeof(localSnap.album), "%s", currentTrackAlbum);
    snprintf(localSnap.fileName, sizeof(localSnap.fileName), "%.*s", (int)(sizeof(localSnap.fileName) - 1), currentTrackPath[0] ? path_basename(currentTrackPath) : "");

    if (remoteSnapDirty) {
        remoteSnapDirty = false;
        snprintf(lanRemoteTitle, sizeof(lanRemoteTitle), "%s", remoteSnap.title);
        snprintf(lanRemoteArtist, sizeof(lanRemoteArtist), "%s", remoteSnap.artist);
        snprintf(lanRemoteAlbum, sizeof(lanRemoteAlbum), "%s", remoteSnap.album);
        snprintf(lanRemoteFile, sizeof(lanRemoteFile), "%s", remoteSnap.fileName);
        lanRemoteTime = remoteSnap.curTime;
        lanRemoteDuration = remoteSnap.duration;
        lanRemoteVolume = remoteSnap.volume;
        lanRemoteRepeat = remoteSnap.repeat;
        lanRemoteShuffle = remoteSnap.shuffle;
        lanRemoteBpm = remoteSnap.bpm;
        lanRemoteVisFlags = remoteSnap.visFlags;
    }

    char cmdBuf[LAN_CMD_Q_LEN][256];
    int cmdCnt = 0;
    while (inCmdHead != inCmdTail && cmdCnt < LAN_CMD_Q_LEN) {
        snprintf(cmdBuf[cmdCnt++], sizeof(cmdBuf[0]), "%s", inCmdQ[inCmdHead]);
        inCmdHead = (inCmdHead + 1) % LAN_CMD_Q_LEN;
    }

    if (lanControlRemote) {
        if (activeRemoteIdx < 0 || activeRemoteIdx >= pairedDeviceCount || !pairedDevices[activeRemoteIdx].online) {
            lanControlRemote = false;
            activeRemoteIdx = -1;
        }
    } else if ((!isPlaying || isPaused) && now > localOverrideUntilMs) {
        for (int i = 0; i < pairedDeviceCount; i++) {
            if (pairedDevices[i].online && pairedDevices[i].playing && !pairedDevices[i].paused) {
                activeRemoteIdx = i;
                lanControlRemote = true;
                lanActiveRemoteType = pairedDevices[i].type;
                lanPeerPlaying = true;
                lanPeerPaused = false;
                fetchedCovRev = remoteCovRev = 0;
                clearLanCoverRequested = true;
                snprintf(autoId, sizeof(autoId), "%s", pairedDevices[i].id);
                snprintf(autoIp, sizeof(autoIp), "%s", pairedDevices[i].ip);
                autoPort = (pairedDevices[i].port > 0) ? pairedDevices[i].port : LAN_CTRL_PORT;
                break;
            }
        }
    }
    LightLock_Unlock(&lanLock);

    if (autoIp[0] != '\0') push_out_cmd(autoId, autoIp, autoPort, "STATUS");

    if (lanControlRemote && lanPeerPlaying && !lanPeerPaused) {
        lanRemoteTime += dt;
        if (lanRemoteDuration > 0.0f && lanRemoteTime > lanRemoteDuration) lanRemoteTime = lanRemoteDuration;
    }

    for (int i = 0; i < cmdCnt; i++) {
        forceStatePush = true;
        const char* cmd = cmdBuf[i];
        if (strcmp(cmd, "PLAYPAUSE") == 0) {
            if (isPlaying) {
                isPaused = !isPaused;
                ndspChnSetPaused(AUDIO_CHANNEL, isPaused);
                if (!isPaused) { lanControlRemote = false; activeRemoteIdx = -1; localOverrideUntilMs = now + 5000; }
            } else if (playCount > 0) {
                int idx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
                play_queue_idx(idx, TRANS_NONE);
                lanControlRemote = false; activeRemoteIdx = -1; localOverrideUntilMs = now + 5000;
                if (lastTickPtr) *lastTickPtr = osGetTime();
            }
        } else if (strncmp(cmd, "PLAY_REMOTE|", 12) == 0) {
            if (lanControlRemote) continue;
            char rCopy[280];
            snprintf(rCopy, sizeof(rCopy), "%.*s", (int)(sizeof(rCopy) - 1), cmd + 12);
            char* rf[3];
            int rfn = split_pipes(rCopy, rf, 3);
            const char* rFile = (rfn >= 1) ? rf[0] : "";
            const char* rTitle = (rfn >= 2) ? rf[1] : "";
            const char* rSrcId = (rfn >= 3) ? rf[2] : "";
            if (hunt_and_play_song(rFile, rTitle, 0.0f)) {
                if (lastTickPtr) *lastTickPtr = osGetTime();
            } else if (rSrcId[0] != '\0') {
                if (isPlaying && !isPaused) { isPaused = true; ndspChnSetPaused(AUDIO_CHANNEL, true); }
                queue_lan_song_pull_by_id(rSrcId, rFile, rTitle);
            }
        } else if (strncmp(cmd, "HANDOFF|", 8) == 0 || strncmp(cmd, "HANDOFF_SYNC|", 13) == 0 || strcmp(cmd, "TAKEOVER") == 0) {
            bool isSilentSync = (strncmp(cmd, "HANDOFF_SYNC|", 13) == 0);
            if (isSilentSync && lanControlRemote) continue;
            lanControlRemote = false; activeRemoteIdx = -1; localOverrideUntilMs = now + 6000;
            if (!isSilentSync) beep_hi_sfx();
            bool matched = false;
            if (cmd[0] == 'H') {
                char hCopy[280];
                snprintf(hCopy, sizeof(hCopy), "%.*s", (int)(sizeof(hCopy) - 1), cmd + (isSilentSync ? 13 : 8));
                char* hf[4];
                int hfn = split_pipes(hCopy, hf, 4);
                const char* hFile = (hfn >= 1) ? hf[0] : "";
                float hPos = (hfn >= 2) ? (float)atof(hf[1]) : 0.0f;
                const char* hTitle = (hfn >= 3) ? hf[2] : "";
                const char* hSrcId = (hfn >= 4) ? hf[3] : "";
                matched = hunt_and_play_song(hFile, hTitle, hPos);
                if (matched) {
                    if (lastTickPtr) *lastTickPtr = osGetTime();
                    snprintf(pairNoticeText, sizeof(pairNoticeText), "syncd song !!");
                    pairNoticeTimer = 1.8f;
                } else if (hSrcId[0] != '\0') {
                    if (isPlaying && !isPaused) { isPaused = true; ndspChnSetPaused(AUDIO_CHANNEL, true); }
                    queue_lan_song_pull_by_id(hSrcId, hFile, hTitle);
                }
            }
            if (!matched && !isSilentSync && !lanTxActive && !gDownloadBusy) {
                if (isPlaying && isPaused) { isPaused = false; ndspChnSetPaused(AUDIO_CHANNEL, false); }
                else if (!isPlaying && playCount > 0) {
                    int idx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
                    play_queue_idx(idx, TRANS_NONE);
                    if (lastTickPtr) *lastTickPtr = osGetTime();
                }
            }
        } else if (strcmp(cmd, "YIELD") == 0 || strncmp(cmd, "YIELD|", 6) == 0) {
            float yieldPos = songTime;
            char yFile[128] = "", yTitle[96] = "";
            if (currentTrackPath[0] != '\0' && (isPlaying || currentTrackTitle[0] != '\0')) {
                clean_pipe_copy(path_basename(currentTrackPath), yFile, sizeof(yFile));
                clean_pipe_copy(currentTrackTitle[0] ? currentTrackTitle : currentTrackName, yTitle, sizeof(yTitle));
            }
            if (isPlaying && !isPaused) { isPaused = true; ndspChnSetPaused(AUDIO_CHANNEL, true); }
            localOverrideUntilMs = 0;
            beep_goodbye_sfx();
            if (cmd[5] == '|' && cmd[6] != '\0') {
                char yCopy[64];
                snprintf(yCopy, sizeof(yCopy), "%.*s", (int)(sizeof(yCopy) - 1), cmd + 6);
                char* yf[2];
                int yfn = split_pipes(yCopy, yf, 2);
                const char* newDomId = yf[0];
                bool wantSync = (yfn >= 2 && strcmp(yf[1], "SYNC") == 0);
                if (wantSync && newDomId[0] != '\0' && (yFile[0] != '\0' || yTitle[0] != '\0')) {
                    char sId[16] = "", sIp[40] = "";
                    int sPort = LAN_CTRL_PORT;
                    LightLock_Lock(&lanLock);
                    int pIdx = find_dev_by_id(pairedDevices, pairedDeviceCount, newDomId);
                    if (pIdx >= 0 && pairedDevices[pIdx].online) {
                        snprintf(sId, sizeof(sId), "%.*s", (int)(sizeof(sId) - 1), pairedDevices[pIdx].id);
                        snprintf(sIp, sizeof(sIp), "%.*s", (int)(sizeof(sIp) - 1), pairedDevices[pIdx].ip);
                        sPort = (pairedDevices[pIdx].port > 0) ? pairedDevices[pIdx].port : LAN_CTRL_PORT;
                    }
                    LightLock_Unlock(&lanLock);
                    if (sIp[0] != '\0') {
                        char scmd[280];
                        snprintf(scmd, sizeof(scmd), "HANDOFF_SYNC|%s|%.2f|%s|%s", yFile, yieldPos, yTitle, myDeviceId);
                        push_out_cmd(sId, sIp, sPort, scmd);
                    }
                }
                follow_paired_device_by_id(newDomId);
            }
        } else if (strncmp(cmd, "FOLLOW|", 7) == 0) {
            if (cmd[7] != '\0' && (lanControlRemote || !isPlaying || isPaused)) {
                follow_paired_device_by_id(cmd + 7);
            }
        } else if (strcmp(cmd, "PAUSE_LOCAL") == 0) {
            if (isPlaying && !isPaused) { isPaused = true; ndspChnSetPaused(AUDIO_CHANNEL, true); }
        } else if (strcmp(cmd, "NEXT") == 0) {
            int curIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
            int nextSong = find_next_song(curIdx, 1);
            if (nextSong >= 0) { play_queue_idx(nextSong, TRANS_NEXT); if (lastTickPtr) *lastTickPtr = osGetTime(); }
        } else if (strcmp(cmd, "PREV") == 0) {
            if (isPlaying && songTime > 3.0f) {
                jump_song_time(0.0f);
                if (lastTickPtr) *lastTickPtr = osGetTime();
            } else {
                int curIdx = (playingFileIdx >= 0 && playingFileIdx < playCount) ? playingFileIdx : 0;
                int prevSong = find_next_song(curIdx, -1);
                if (prevSong >= 0) { play_queue_idx(prevSong, TRANS_PREV); if (lastTickPtr) *lastTickPtr = osGetTime(); }
            }
        } else if (strncmp(cmd, "SEEK|", 5) == 0) {
            if (isPlaying) { jump_song_time((float)atof(cmd + 5)); if (lastTickPtr) *lastTickPtr = osGetTime(); }
        } else if (strncmp(cmd, "VOL|", 4) == 0) {
            float nv = (float)atof(cmd + 4);
            float maxV = headphonesConnected ? 2.5f : 1.0f;
            if (nv < 0.10f) nv = 0.10f;
            if (nv > maxV) nv = maxV;
            volumeGain = nv;
            if (headphonesConnected) headphoneVolumeGain = nv; else speakerVolumeGain = nv;
            appStateDirty = true;
        } else if (strcmp(cmd, "REPEAT") == 0) {
            repeatEnabled = !repeatEnabled;
            appStateDirty = true;
        } else if (strcmp(cmd, "SHUFFLE") == 0) {
            toggle_shuffle_mode(!shuffleEnabled);
            appStateDirty = true;
        }
    }

    if (lanControlRemote) {
        wasRemoteLrc = true;
        char curKey[384];
        snprintf(curKey, sizeof(curKey), "%.200s|%.170s", lanRemoteTitle, lanRemoteArtist);
        if (lanRemoteTitle[0] != '\0' && strcmp(curKey, lastRemoteLrcKey) != 0) {
            snprintf(lastRemoteLrcKey, sizeof(lastRemoteLrcKey), "%s", curKey);
            grab_remote_lyrics(lanRemoteTitle, lanRemoteArtist, lanRemoteAlbum, (int)(lanRemoteDuration + 0.5f));
        }
    } else if (wasRemoteLrc) {
        wasRemoteLrc = false;
        lastRemoteLrcKey[0] = '\0';
        lanRemoteVisFlags = 0;
        if (currentTrackPath[0] != '\0') {
            load_lrc_shit(currentTrackPath);
            LightLock_Lock(&lyricsLock);
            snprintf(activeLyricsPath, sizeof(activeLyricsPath), "%s", currentTrackPath);
            LightLock_Unlock(&lyricsLock);
        } else {
            lrcLineCount = 0;
            currentLrcIndex = -1;
            lyricScrollPos = -1.0f;
        }
    }
}
