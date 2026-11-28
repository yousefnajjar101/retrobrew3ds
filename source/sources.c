#include "sources.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static void copy_str(char *dst, size_t cap, const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    dst[0] = 0;
    if (!cJSON_IsString(v) || !v->valuestring) return;
    size_t n = strlen(v->valuestring);
    if (n >= cap) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)v->valuestring[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, v->valuestring, n);
    dst[n] = 0;
}

static bool id_ok(const char *id) {
    size_t n = strlen(id);
    if (n < 1 || n > 31) return false;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

/* http:// or https:// in any case; the scheme is lower-cased in place */
static bool url_ok(char *u) {
    return catalog_url_scheme(u);
}

/* true when the JSON string is present, non-empty and fits in cap bytes with its terminator
   (identifiers are rejected, never truncated) */
static bool fits(const cJSON *o, const char *key, size_t cap) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) && v->valuestring && v->valuestring[0] && strlen(v->valuestring) < cap;
}

int sources_parse_approved(const char *json, Source *out, int max) {
    if (!json || !out || max <= 0) return 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return 0;
    int n = 0;
    bool have_official = false;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "sources");
    const cJSON *e;
    if (cJSON_IsArray(arr)) cJSON_ArrayForEach(e, arr) {
        if (n >= max) break;
        if (!cJSON_IsObject(e)) continue;
        if (!fits(e, "id", sizeof out[0].id) || !fits(e, "url", sizeof out[0].url)) continue;
        Source s; memset(&s, 0, sizeof s);
        copy_str(s.id, sizeof s.id, e, "id");
        copy_str(s.url, sizeof s.url, e, "url");
        copy_str(s.name, sizeof s.name, e, "name");
        copy_str(s.by, sizeof s.by, e, "by");
        copy_str(s.about, sizeof s.about, e, "about");
        if (!id_ok(s.id) || !url_ok(s.url) || !s.name[0]) continue;
        bool dup = false;
        for (int i = 0; i < n; i++) if (strcmp(out[i].id, s.id) == 0) dup = true;
        if (dup) continue;
        if (!have_official && strcmp(s.id, "official") == 0) { s.official = true; have_official = true; }
        out[n++] = s;
    }
    cJSON_Delete(root);
    return n;
}

int sources_active(const Source *approved, int n_approved, const Store *s, Source *out, int max) {
    int n = 0;
    if (!out || max <= 0) return 0;
    /* official first, always */
    for (int i = 0; i < n_approved && n < max; i++)
        if (approved[i].official) { out[n++] = approved[i]; break; }
    for (int i = 0; i < n_approved && n < max; i++) {
        if (approved[i].official) continue;
        if (s && !store_src_enabled(s, approved[i].id)) continue;
        out[n++] = approved[i];
    }
    if (s) for (int i = 0; i < s->n_cus && n < max; i++) {
        const CustomSrc *cu = &s->cus[i];
        Source c; memset(&c, 0, sizeof c);
        snprintf(c.id, sizeof c.id, "%s", cu->id);
        snprintf(c.name, sizeof c.name, "%s", cu->name);
        snprintf(c.url, sizeof c.url, "%s", cu->url);
        if (!id_ok(c.id) || !url_ok(c.url)) continue;
        bool dup = false;
        for (int k = 0; k < n; k++) if (strcmp(out[k].id, c.id) == 0) dup = true;
        if (dup) continue;
        c.custom = true;
        out[n++] = c;
    }
    return n;
}

void sources_custom_id(const char *url, char out[32]) {
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)(url ? url : ""); *p; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    snprintf(out, 32, "c-%08x", (unsigned)h);
}

int sources_load_all(Catalog *c, const Source *src, int n, const char *cache_dir) {
    int loaded = 0;
    if (!c || !src || !cache_dir) return 0;
    for (int i = 0; i < n; i++) {
        char path[512];
        if (!id_ok(src[i].id)) continue;
        if (snprintf(path, sizeof path, "%s/%s.json", cache_dir, src[i].id) >= (int)sizeof path) continue;
        if (catalog_append_file(c, path, i, src[i].id, src[i].official) >= 0) loaded++;
    }
    return loaded;
}
