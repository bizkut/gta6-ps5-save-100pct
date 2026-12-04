/* GTA VI (PPSA38500) 100% save companion payload.
 *
 * Talks to an already-injected garlic-savemgr on port 8082; installs the
 * embedded save into the first free manual slot. No manager code is bundled.
 */
#define _BSD_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "blob.h"
#include "sha256.h"

extern int sceUserServiceInitialize(void *);
extern int sceUserServiceGetForegroundUser(int *user_id);
typedef struct { char unused[45]; char message[3075]; } notify_request_t;
extern int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

static void notify(const char *fmt, ...)
{
    notify_request_t req;
    memset(&req, 0, sizeof req);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(req.message, sizeof req.message, fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
    printf("[auto100] %s\n", req.message);
}

#define PORT 8082
#define TITLE "PPSA38500"
#define LOGF "/data/garlic/auto100.log"
#define HDR 0x170

static void alog(const char *m)
{
    int f = open(LOGF, O_CREAT | O_WRONLY | O_APPEND, 0644);
    if (f >= 0) { write(f, m, strlen(m)); write(f, "\n", 1); close(f); }
}

static uint32_t rd32(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put64(uint8_t *p, uint64_t v)
{ for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static uint32_t jenkins(const uint8_t *p, size_t n)
{
    uint32_t h = 0x4BF672EDu;
    for (size_t i = 0; i < n; i++) {
        h += (uint32_t)(int32_t)(int8_t)p[i];
        h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

static int http(int method_get, const char *path, const void *body, size_t len,
                char *out, size_t outlen)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(PORT);
    sa.sin_addr.s_addr = htonl(0x7f000001u);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) { close(fd); return -1; }

    char h[384];
    int n = snprintf(h, sizeof h,
                     "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
                     "Content-Length: %zu\r\nContent-Type: application/octet-stream\r\n\r\n",
                     method_get ? "GET" : "POST", path, len);
    if (send(fd, h, (size_t)n, 0) != n) { close(fd); return -1; }
    const unsigned char *p = body;
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, p + off, len - off, 0);
        if (w <= 0) { close(fd); return -1; }
        off += (size_t)w;
    }
    char tmp[4096];
    char *dst = out ? out : tmp;
    size_t cap = out ? outlen - 1 : sizeof tmp - 1;
    size_t got = 0;
    int truncated = 0;
    for (;;) {
        ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r <= 0) break;
        size_t room = cap > got ? cap - got : 0;
        size_t take = (size_t)r < room ? (size_t)r : room;
        if (take) memcpy(dst + got, tmp, take);
        if ((size_t)r > take) truncated = 1;
        got += take;
    }
    close(fd);
    if (out && outlen) dst[got] = 0;
    if (truncated && out) return -2;
    return (strstr(dst, " 200 ") && !strstr(dst, "\"error\"")) ? 0 : -1;
}

static int upload(const char *name, const void *data, size_t len)
{
    char path[160];
    snprintf(path, sizeof path, "/api/upload_file?name=%s", name);
    return http(0, path, data, len, NULL, 0);
}

static void mark_slots(const char *saves, int used[15])
{
    const char *p = saves;
    while ((p = strstr(p, "\"save_name\":\"sdimg_SAVEDATASARC")) != NULL) {
        const char *digits = p + strlen("\"save_name\":\"sdimg_SAVEDATASARC");
        const char *obj = p > saves + 320 ? p - 320 : saves;
        int mine = 0;
        for (const char *r = obj; r < p; r++)
            if (!strncmp(r, TITLE, 9)) { mine = 1; break; }
        if (mine && digits[0] >= '0' && digits[1] >= '0' &&
            digits[2] >= '0' && digits[3] >= '0') {
            int slot = (digits[0] - '0') * 1000 + (digits[1] - '0') * 100 +
                       (digits[2] - '0') * 10 + (digits[3] - '0');
            if (slot >= 0 && slot < 15) used[slot] = 1;
        }
        p = digits;
    }
}

static int patch_sfo_blocks(uint8_t *sfo, size_t size, uint64_t blocks)
{
    if (size < 20 || memcmp(sfo, "\0PSF", 4)) return -1;
    uint32_t ko = rd32(sfo + 8), dof = rd32(sfo + 12), n = rd32(sfo + 16);
    if (!n || n > (size - 20) / 16 || ko < 20 + n * 16 || ko >= dof || dof > size) return -1;
    int sd = 0, sy = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = sfo + 20 + i * 16;
        uint16_t kr = (uint16_t)(e[0] | (e[1] << 8));
        uint16_t fmt = (uint16_t)(e[2] | (e[3] << 8));
        uint32_t len = rd32(e + 4), cap = rd32(e + 8), vr = rd32(e + 12);
        if (kr >= dof - ko || vr > size - dof) continue;
        const char *key = (const char *)(sfo + ko + kr);
        uint8_t *val = sfo + dof + vr;
        if (!strcmp(key, "SAVEDATA_BLOCKS")) {
            if ((fmt == 0x0404 || fmt == 0x0004) && (len == 4 || len == 8) && cap >= len) {
                put32(val, (uint32_t)blocks);
                if (len == 8) put32(val + 4, 0);
                sd = 1;
            }
        } else if (!strcmp(key, "SYSTEM_BLOCKS")) {
            if ((fmt == 0x0404 || fmt == 0x0004) && (len == 4 || len == 8) && cap >= len) {
                put32(val, 0);
                if (len == 8) put32(val + 4, 0);
                sy = 1;
            }
        }
    }
    return (sd && sy) ? 0 : -1;
}

int main(void)
{
    notify("auto100: waiting for garlic-savemgr on %d", PORT);
    sleep(2);

    sceUserServiceInitialize(NULL);
    int uid = 0;
    if (sceUserServiceGetForegroundUser(&uid) != 0 || uid <= 0) {
        alog("no uid");
        notify("auto100: no foreground user; inject garlic-savemgr first");
        return 1;
    }

    char saves[131072];
    memset(saves, 0, sizeof saves);
    int rc = http(1, "/api/saves", NULL, 0, saves, sizeof saves);
    if (rc == -2) {
        alog("save list too large; aborting");
        notify("auto100: save list too large; nothing installed");
        return 1;
    }
    if (rc != 0) {
        alog("no manager on 8082");
        notify("auto100: garlic-savemgr not running on 8082");
        return 1;
    }

    int used[15] = {0};
    mark_slots(saves, used);
    int slot = -1;
    for (int i = 0; i < 15; i++) if (!used[i]) { slot = i; break; }
    if (slot < 0) {
        alog("all slots full");
        notify("auto100: all save slots full; free one and resend");
        return 1;
    }
    char msg[96];
    snprintf(msg, sizeof msg, "using slot %04d", slot);
    alog(msg);
    notify("auto100: installing 100%% save into slot %04d", slot);

    size_t ct_len = blob_ct_len, asav_len = HDR + ct_len + 32;
    uint8_t *asav = malloc(asav_len);
    if (!asav) { alog("oom"); return 1; }
    memcpy(asav, blob_hdr, HDR);
    memcpy(asav + HDR, blob_ct, ct_len);
    char name[16];
    snprintf(name, sizeof name, "SARC%04d", slot);
    memset(asav + 0x128, 0, 0x28);
    memcpy(asav + 0x128, name, strlen(name));
    /* Keep the manual save older than the live autosave: the console expects
     * the autosave to be the newest entry (Continue target). */
#ifndef AUTO100_HEADER_TIME
#define AUTO100_HEADER_TIME 946684800ULL /* 2000-01-01 fallback */
#endif
    put64(asav + 0x20, (uint64_t)AUTO100_HEADER_TIME);
    put32(asav + 0x15C, (uint32_t)slot);
    put32(asav + 0x160, 0);
    put32(asav + 0x160, jenkins(asav, HDR));
    uint8_t d1[32], d2[32];
    sha256_state(blob_inner, 64, asav, HDR + ct_len, d1);
    sha256_state(blob_outer, 64, d1, 32, d2);
    memcpy(asav + HDR + ct_len, d2, 32);

    char path[160];
    snprintf(path, sizeof path, "/api/create_pfs?size=%zu", (size_t)(8u << 20));
    char rb[2048];
    memset(rb, 0, sizeof rb);
    if (http(1, path, NULL, 0, rb, sizeof rb) != 0) {
        alog("create_pfs failed"); alog(rb);
        notify("auto100: create_pfs failed; manager version unsupported?");
        return 1;
    }
    uint64_t blocks = 0;
    char *gb = strstr(rb, "\"blocks\":");
    if (gb) blocks = strtoull(gb + 9, NULL, 10);

    uint8_t *sfo = malloc(blob_sfo_len);
    if (!sfo) { alog("oom"); return 1; }
    memcpy(sfo, blob_sfo, blob_sfo_len);
    const char *old_dir = "SAVEDATASARC0000";
    char new_dir[24];
    snprintf(new_dir, sizeof new_dir, "SAVEDATASARC%04d", slot);
    for (size_t i = 0; i + 18 <= blob_sfo_len; i++)
        if (!memcmp(sfo + i, old_dir, 18)) memcpy(sfo + i, new_dir, 18);
    if (blocks) patch_sfo_blocks(sfo, blob_sfo_len, blocks);

    if (upload(name, asav, asav_len) != 0 ||
        upload("sce_sys/param.sfo", sfo, blob_sfo_len) != 0 ||
        upload("sce_sys/keystone", blob_keystone, blob_keystone_len) != 0 ||
        upload("sce_sys/icon0.png", blob_icon, blob_icon_len) != 0) {
        alog("upload failed");
        notify("auto100: upload failed; nothing installed");
        return 1;
    }
    free(asav); free(sfo);
    alog("uploads ok");

    char chk[4096];
    memset(chk, 0, sizeof chk);
    snprintf(path, sizeof path, "/api/import_check?uid=%x", (unsigned)uid);
    if (http(1, path, NULL, 0, chk, sizeof chk) != 0) {
        alog("import_check failed");
        notify("auto100: import_check failed");
        return 1;
    }
    if (strstr(chk, "\"exists\":true")) {
        alog("slot busy; refusing");
        notify("auto100: slot busy; nothing installed");
        return 1;
    }
    snprintf(path, sizeof path, "/api/import_finish?uid=%x", (unsigned)uid);
    memset(rb, 0, sizeof rb);
    if (http(1, path, NULL, 0, rb, sizeof rb) != 0) {
        alog("import_finish failed"); alog(rb);
        notify("auto100: import_finish failed");
        return 1;
    }
    snprintf(msg, sizeof msg, "installed 100%% save into slot %04d", slot);
    alog(msg);
    notify("auto100: installed 100%% save into slot %04d", slot);
    return 0;
}
