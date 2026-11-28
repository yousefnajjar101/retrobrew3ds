/* Self-update: download the new build named by the official catalog and put it in place. */
#include "update.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "app.h"
#include "appver.h"

#define UPDATE_CIA   APP_DIR "/update.cia"
#define UPDATE_3DSX  APP_DIR "/update.3dsx"
#define DEFAULT_3DSX "sdmc:/3ds/retrobrew3ds.3dsx"
#define CHUNK        (64 * 1024)

bool update_available(const AppInfo *a) {
    return a && a->present && a->version[0] && appver_cmp(a->version, APP_VERSION) > 0;
}

static bool url_ok(const char *u) {
    if (!u || strncmp(u, "https://", 8) != 0) return false; /* update binaries: https only */
    for (const char *p = u; *p; p++)
        if ((unsigned char)*p <= 0x20 || (unsigned char)*p == 0x7f) return false;
    return true;
}

/* first 4 bytes of a file, false if it's shorter than min_size */
static bool file_head(const char *path, unsigned char head[4], long min_size) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(head, 1, 4, f) == 4 && fseek(f, 0, SEEK_END) == 0 && ftell(f) >= min_size;
    fclose(f);
    return ok;
}

static void running_3dsx(const char *argv0, char *out, size_t n) {
    size_t l = argv0 ? strlen(argv0) : 0;
    if (l > 11 && l < n && strncmp(argv0, "sdmc:/", 6) == 0 && strcasecmp(argv0 + l - 5, ".3dsx") == 0 &&
        !strstr(argv0, ".."))
        snprintf(out, n, "%s", argv0);
    else snprintf(out, n, "%s", DEFAULT_3DSX);
}

static NetResult update_3dsx(const AppInfo *a, const char *argv0, NetProgressFn fn, void *user,
                             char *err, size_t errlen) {
    if (!url_ok(a->tdsx)) { snprintf(err, errlen, "No valid download for the .3dsx build"); return NET_FAIL; }
    char target[256], old[264];
    running_3dsx(argv0, target, sizeof target);
    snprintf(old, sizeof old, "%s.old", target);
    remove(UPDATE_3DSX);
    /* download beside the app data first, then swap with renames: the running .3dsx is held
       open by romfs until romfsExit, and a failed download never touches it */
    NetResult r = net_download(a->tdsx, UPDATE_3DSX, fn, user, err, errlen);
    if (r != NET_OK) { remove(UPDATE_3DSX); return r; }
    unsigned char h[4];
    if (!file_head(UPDATE_3DSX, h, 64) || memcmp(h, "3DSX", 4) != 0) {
        remove(UPDATE_3DSX);
        snprintf(err, errlen, "The download isn't a 3DS homebrew file");
        return NET_FAIL;
    }
    romfsExit(); /* nothing reads romfs from here until romfsInit below (net.c keeps the CA bundle in memory) */
    remove(old);
    bool had_old = rename(target, old) == 0; /* keep the old build until the new one is in place */
    bool ok = rename(UPDATE_3DSX, target) == 0;
    bool rollback_failed = false;
    if (ok) remove(old);
    else if (had_old && rename(old, target) != 0) rollback_failed = true;
    bool romfs_ok = R_SUCCEEDED(romfsInit());
    if (!rollback_failed) remove(UPDATE_3DSX);
    if (!romfs_ok) app.quit = true; /* romfs is gone: the app can't safely keep running */
    if (rollback_failed) {
        snprintf(err, errlen, "Couldn't replace the app. Your old version is saved as %.120s - rename it to %.120s",
                 old, target);
        app.quit = true;
        return NET_FAIL;
    }
    if (!ok) {
        snprintf(err, errlen, "Couldn't replace %.200s%s", target, romfs_ok ? "" : ". Restart RetroBrew.");
        return NET_FAIL;
    }
    return NET_OK;
}

static NetResult install_cia(const char *path, NetProgressFn fn, void *user, char *err, size_t errlen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "Couldn't open the downloaded update"); return NET_FAIL; }
    long total = -1;
    if (fseek(f, 0, SEEK_END) == 0) total = ftell(f);
    if (total <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        snprintf(err, errlen, "The downloaded update is empty");
        return NET_FAIL;
    }
    unsigned char *buf = malloc(CHUNK);
    if (!buf) { fclose(f); snprintf(err, errlen, "Out of memory"); return NET_FAIL; }

    NetResult r = NET_OK;
    Result rc = amInit();
    if (R_FAILED(rc)) {
        snprintf(err, errlen, "Couldn't start the installer (0x%08lX)", (unsigned long)rc);
        free(buf);
        fclose(f);
        return NET_FAIL;
    }
    Handle h = 0;
    rc = AM_StartCiaInstall(MEDIATYPE_SD, &h);
    if (R_FAILED(rc)) {
        snprintf(err, errlen, "Couldn't start the install (0x%08lX)", (unsigned long)rc);
        r = NET_FAIL;
    } else {
        u64 off = 0;
        while (off < (u64)total) {
            size_t n = fread(buf, 1, CHUNK, f);
            if (n == 0) { snprintf(err, errlen, "Couldn't read the downloaded update"); r = NET_FAIL; break; }
            u32 written = 0;
            rc = FSFILE_Write(h, &written, off, buf, (u32)n, 0);
            if (R_FAILED(rc) || written != n) {
                snprintf(err, errlen, "Install failed (0x%08lX)", (unsigned long)rc);
                r = NET_FAIL;
                break;
            }
            off += n;
            if (fn && !fn((double)off, (double)total, user)) { r = NET_CANCELLED; break; }
        }
        if (r == NET_OK) {
            rc = AM_FinishCiaInstall(h);
            if (R_FAILED(rc)) {
                snprintf(err, errlen, "Couldn't finish the install (0x%08lX)", (unsigned long)rc);
                r = NET_FAIL;
            }
        } else {
            AM_CancelCIAInstall(h);
        }
    }
    amExit();
    free(buf);
    fclose(f);
    return r;
}

static NetResult update_cia(const AppInfo *a, NetProgressFn fn, void *user, char *err, size_t errlen) {
    if (!url_ok(a->cia)) { snprintf(err, errlen, "No valid download for the CIA build"); return NET_FAIL; }
    remove(UPDATE_CIA);
    NetResult r = net_download(a->cia, UPDATE_CIA, fn, user, err, errlen);
    if (r == NET_OK) {
        unsigned char h[4];
        /* a CIA starts with its header size, 0x2020 little-endian */
        if (!file_head(UPDATE_CIA, h, 0x2020) || h[0] != 0x20 || h[1] != 0x20 || h[2] || h[3]) {
            snprintf(err, errlen, "The download isn't a CIA file");
            r = NET_FAIL;
        } else {
            r = install_cia(UPDATE_CIA, fn, user, err, errlen);
        }
    }
    remove(UPDATE_CIA);
    return r;
}

NetResult update_run(const AppInfo *a, const char *argv0, NetProgressFn fn, void *user,
                     char *err, size_t errlen) {
    if (errlen) err[0] = 0;
    if (!update_available(a)) { snprintf(err, errlen, "No update available"); return NET_FAIL; }
    app_mkdirs(APP_DIR);
    return envIsHomebrew() ? update_3dsx(a, argv0, fn, user, err, errlen)
                           : update_cia(a, fn, user, err, errlen);
}
