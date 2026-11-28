#include "net.h"

#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SOC_ALIGN      0x1000
#define SOC_BUFFERSIZE 0x100000

static u32 *soc_buf = NULL;

/* CA bundle, read from romfs once at net_init so no download touches romfs afterwards
   (the self-update unmounts romfs while it swaps the .3dsx). NUL-terminated; ca_len excludes it. */
static char *ca_buf = NULL;
static size_t ca_len = 0;

static void load_ca(void) {
    FILE *f = fopen("romfs:/cacert.pem", "rb");
    if (!f) return;
    long len = -1;
    if (fseek(f, 0, SEEK_END) == 0) len = ftell(f);
    if (len > 0 && len < 4 * 1024 * 1024 && fseek(f, 0, SEEK_SET) == 0 && (ca_buf = malloc((size_t)len + 1))) {
        if (fread(ca_buf, 1, (size_t)len, f) == (size_t)len) {
            ca_buf[len] = 0;
            ca_len = (size_t)len;
        } else {
            free(ca_buf);
            ca_buf = NULL;
        }
    }
    fclose(f);
}

static void set_ca(CURL *h) {
    if (ca_buf) {
        struct curl_blob blob = { ca_buf, ca_len, CURL_BLOB_NOCOPY }; /* ca_buf lives until net_exit */
        curl_easy_setopt(h, CURLOPT_CAINFO_BLOB, &blob);
    } else {
        curl_easy_setopt(h, CURLOPT_CAINFO, "romfs:/cacert.pem"); /* fallback; normally unused */
    }
}

bool net_init(void) {
    soc_buf = (u32 *)memalign(SOC_ALIGN, SOC_BUFFERSIZE);
    if (!soc_buf) return false;
    if (R_FAILED(socInit(soc_buf, SOC_BUFFERSIZE))) {
        free(soc_buf);
        soc_buf = NULL;
        return false;
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);
    load_ca();
    return true;
}

void net_exit(void) {
    curl_global_cleanup();
    free(ca_buf);
    ca_buf = NULL;
    ca_len = 0;
    if (soc_buf) {
        socExit();
        free(soc_buf);
        soc_buf = NULL;
    }
}

typedef struct {
    NetProgressFn fn;
    void *user;
    bool cancelled;
} ProgCtx;

static int xfer_cb(void *p, curl_off_t dltotal, curl_off_t dlnow,
                   curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal; (void)ulnow;
    ProgCtx *c = (ProgCtx *)p;
    if (c->fn && !c->fn((double)dlnow, (double)dltotal, c->user)) {
        c->cancelled = true;
        return 1; /* abort transfer */
    }
    return 0;
}

NetResult net_download(const char *url, const char *path,
                       NetProgressFn progress, void *user,
                       char *err, size_t errlen) {
    char part[512];
    snprintf(part, sizeof part, "%s.part", path);
    if (err && errlen) err[0] = 0;

    FILE *f = fopen(part, "wb");
    if (!f) {
        if (err) snprintf(err, errlen, "Can't write to SD card");
        return NET_FAIL;
    }
    /* Bigger stdio buffer = much faster SD writes on 3DS. Per call (not static): the
       download queue thread and a blocking download on the UI thread may overlap. */
    char *iobuf = (char *)malloc(64 * 1024);
    if (iobuf) setvbuf(f, iobuf, _IOFBF, 64 * 1024);

    CURL *h = curl_easy_init();
    if (!h) {
        fclose(f);
        free(iobuf);
        remove(part);
        if (err) snprintf(err, errlen, "curl init failed");
        return NET_FAIL;
    }

    ProgCtx ctx = { progress, user, false };
    char curlerr[CURL_ERROR_SIZE] = {0};

    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, f); /* default writer = fwrite */
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "RetroBrew3DS/1.0");
    set_ca(h);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 64L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(h, CURLOPT_BUFFERSIZE, 64L * 1024L);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, xfer_cb);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, &ctx);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, curlerr);

    CURLcode rc = curl_easy_perform(h);
    curl_easy_cleanup(h);
    if (fclose(f) != 0 && rc == CURLE_OK) rc = CURLE_WRITE_ERROR; /* truncated .part */
    free(iobuf); /* after fclose: stdio flushes into it */

    if (rc != CURLE_OK) {
        remove(part);
        if (ctx.cancelled) return NET_CANCELLED;
        if (err) snprintf(err, errlen, "%s", curlerr[0] ? curlerr : curl_easy_strerror(rc));
        return NET_FAIL;
    }

    remove(path); /* rename fails if the target exists */
    if (rename(part, path) != 0) {
        remove(part);
        if (err) snprintf(err, errlen, "Couldn't save file");
        return NET_FAIL;
    }
    return NET_OK;
}

/* ------------------------------------------------------------ in-memory fetch */

typedef struct {
    unsigned char *buf;
    size_t len, cap, max;
    bool too_big;
} MemBuf;

static size_t mem_write(char *p, size_t sz, size_t n, void *u) {
    MemBuf *m = (MemBuf *)u;
    size_t add = sz * n;
    if (m->len + add > m->max) { m->too_big = true; return 0; }
    if (m->len + add > m->cap) {
        size_t cap = m->cap ? m->cap * 2 : 64 * 1024;
        while (cap < m->len + add) cap *= 2;
        if (cap > m->max) cap = m->max;
        unsigned char *nb = (unsigned char *)realloc(m->buf, cap);
        if (!nb) return 0;
        m->buf = nb;
        m->cap = cap;
    }
    memcpy(m->buf + m->len, p, add);
    m->len += add;
    return add;
}

void *net_session_new(void) { return curl_easy_init(); }

void net_session_free(void *session) {
    if (session) curl_easy_cleanup((CURL *)session);
}

NetResult net_fetch_mem(void *session, const char *url, size_t max_bytes,
                        unsigned char **out, size_t *out_len,
                        NetProgressFn progress, void *user,
                        char *err, size_t errlen) {
    CURL *h = (CURL *)session;
    *out = NULL;
    *out_len = 0;
    if (err && errlen) err[0] = 0;
    if (!h) return NET_FAIL;

    MemBuf m = { NULL, 0, 0, max_bytes, false };
    ProgCtx ctx = { progress, user, false };
    char curlerr[CURL_ERROR_SIZE] = {0};

    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, mem_write);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "RetroBrew3DS/1.2");
    set_ca(h);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 64L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, progress ? 0L : 1L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, xfer_cb);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, &ctx);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, curlerr);

    CURLcode rc = curl_easy_perform(h);
    if (rc != CURLE_OK) {
        free(m.buf);
        if (ctx.cancelled) return NET_CANCELLED;
        if (err) snprintf(err, errlen, "%s", m.too_big ? "file too large"
                          : curlerr[0] ? curlerr : curl_easy_strerror(rc));
        return NET_FAIL;
    }
    *out = m.buf;
    *out_len = m.len;
    return NET_OK;
}
