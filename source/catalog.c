#include "catalog.h"
#include "cJSON.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

/* Everything the 3DS / New 3DS can emulate well. Systems with no games in
   the catalog are hidden from the menu automatically. */
const SystemInfo SYSTEMS[] = {
    { "gb",   "Game Boy",               "mGBA / RetroArch Gambatte",                 ".gb .gbc" },
    { "gbc",  "Game Boy Color",         "mGBA / RetroArch Gambatte",                 ".gbc .gb" },
    { "gba",  "Game Boy Advance",       "mGBA / open_agb_firm",                      ".gba" },
    { "nes",  "NES",                    "RetroArch FCEUmm / QuickNES",               ".nes" },
    { "snes", "Super Nintendo",         "RetroArch Snes9x 2005 (New 3DS best)",      ".sfc .smc" },
    { "md",   "Sega Genesis",           "RetroArch PicoDrive",                       ".md .bin .gen" },
    { "sms",  "Sega Master System",     "RetroArch PicoDrive / Genesis Plus GX",     ".sms" },
    { "gg",   "Sega Game Gear",         "RetroArch Genesis Plus GX",                 ".gg" },
    { "pce",  "PC Engine / TG-16",      "RetroArch Beetle PCE Fast",                 ".pce" },
    { "ngp",  "Neo Geo Pocket",         "RetroArch Beetle NeoPop",                   ".ngp .ngc" },
    { "ws",   "WonderSwan",             "RetroArch Beetle Cygne",                    ".ws .wsc" },
    { "a26",  "Atari 2600",             "RetroArch Stella 2014",                     ".a26 .bin" },
    { "lynx", "Atari Lynx",             "RetroArch Handy",                           ".lnx" },
};
const int SYSTEM_COUNT = sizeof(SYSTEMS) / sizeof(SYSTEMS[0]);

const SystemInfo *system_find(const char *id) {
    for (int i = 0; i < SYSTEM_COUNT; i++)
        if (strcmp(SYSTEMS[i].id, id) == 0) return &SYSTEMS[i];
    return NULL;
}

const char *const GENRE_IDS[GENRE_COUNT] = {
    "action", "adventure", "arcade", "platformer", "puzzle", "rpg",
    "shooter", "racing", "sports", "strategy", "music",
};
const char *const GENRE_NAMES[GENRE_COUNT] = {
    "Action", "Adventure", "Arcade", "Platformer", "Puzzle", "RPG",
    "Shooter", "Racing", "Sports", "Strategy", "Music",
};

int genre_find(const char *id) {
    if (!id) return -1;
    for (int i = 0; i < GENRE_COUNT; i++)
        if (strcmp(GENRE_IDS[i], id) == 0) return i;
    return -1;
}

bool game_is_rated(const Game *g) {
    return g->rating >= 0 && g->rating_count >= RATED_MIN;
}

#define UNTRUSTED_MAX_BYTES (8L * 1024 * 1024)
#define TRUSTED_MAX_BYTES   (16L * 1024 * 1024)
#define UNTRUSTED_MAX_GAMES 5000
#define UNTRUSTED_MAX_GENRES 4

static char *dup_n(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

/* Copy a JSON string field, cut to at most cap bytes on a UTF-8 boundary
   (cap 0 = no cap). *absurd is set when the source is longer than 4x the cap;
   untrusted entries like that are rejected instead of truncated. */
static char *dup_cap(const cJSON *o, const char *key, size_t cap, bool *absurd) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    const char *s = cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
    size_t n = strlen(s);
    if (cap && n > cap) {
        if (absurd && n > cap * 4) *absurd = true;
        n = cap;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    }
    return dup_n(s, n);
}

static size_t raw_len(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) && v->valuestring ? strlen(v->valuestring) : 0;
}

static bool safe_id(const char *s) {
    size_t n = strlen(s);
    if (n < 1 || n > 64) return false;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (!(ch < 128 && (isalnum(ch) || ch == '.' || ch == '_' || ch == '-'))) return false;
    }
    return true;
}

static char *read_file(const char *path, long max_bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > max_bytes) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    return buf;
}

bool catalog_safe_filename(const char *file, const char *sys) {
    if (!file || !file[0] || file[0] == '.') return false; /* no hidden / dot files */
    const SystemInfo *si = system_find(sys ? sys : "");
    if (!si) return false;
    for (const char *p = file; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-') || ch > 127) return false;
    }
    if (strstr(file, "..")) return false;
    const char *dot = strrchr(file, '.');
    if (!dot || dot == file) return false;
    size_t el = strlen(dot);
    const char *p = si->exts;
    while (*p) {
        while (*p == ' ') p++;
        const char *q = p;
        while (*q && *q != ' ') q++;
        if ((size_t)(q - p) == el) {
            size_t i = 0;
            while (i < el && tolower((unsigned char)dot[i]) == p[i]) i++;
            if (i == el) return true;
        }
        p = q;
    }
    return false;
}

static void free_game(Game *g) {
    free(g->id); free(g->title); free(g->dev); free(g->sys); free(g->kind);
    free(g->license); free(g->date); free(g->desc); free(g->url); free(g->file);
    free(g->art); free(g->added);
    memset(g, 0, sizeof *g);
}

bool catalog_url_scheme(char *u) {
    if (!u) return false;
    size_t k = strncasecmp(u, "http://", 7) == 0 ? 4 : strncasecmp(u, "https://", 8) == 0 ? 5 : 0;
    for (size_t i = 0; i < k; i++) u[i] = (char)tolower((unsigned char)u[i]);
    return k != 0;
}

/* strict YYYY-MM-DD with a real month and day */
static bool valid_ymd(const char *d) {
    if (strlen(d) != 10 || d[4] != '-' || d[7] != '-') return false;
    for (int i = 0; i < 10; i++)
        if (i != 4 && i != 7 && !(d[i] >= '0' && d[i] <= '9')) return false;
    int y = atoi(d), m = (d[5] - '0') * 10 + (d[6] - '0'), day = (d[8] - '0') * 10 + (d[9] - '0');
    static const int mdays[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12 || day < 1 || day > mdays[m - 1]) return false;
    if (m == 2 && day == 29 && !((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return false;
    return true;
}

/* replaces *field with "" (returns false if out of memory) */
static bool blank(char **field) {
    char *e = dup_n("", 0);
    if (!e) return false;
    free(*field);
    *field = e;
    return true;
}

/* "r" (0-5) and "rc" (integer >= 0) are taken only as a pair; anything else = no rating */
static void parse_rating(Game *o, const cJSON *g) {
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(g, "r");
    const cJSON *rc = cJSON_GetObjectItemCaseSensitive(g, "rc");
    if (!cJSON_IsNumber(r) || !cJSON_IsNumber(rc)) return;
    double rv = r->valuedouble, cv = rc->valuedouble;
    if (!isfinite(rv) || rv < 0 || rv > 5) return;
    if (!isfinite(cv) || cv < 0 || cv > INT_MAX || cv != (double)(int)cv) return;
    o->rating = (float)rv;
    o->rating_count = (int)cv;
}

/* "g": strings from the fixed list become bits; unknown / non-string entries are ignored.
   max_keep > 0 keeps only the first that many valid genres. */
static void parse_genres(Game *o, const cJSON *g, int max_keep) {
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(g, "g");
    if (!cJSON_IsArray(arr)) return;
    int kept = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, arr) {
        if (!cJSON_IsString(e) || !e->valuestring) continue;
        int i = genre_find(e->valuestring);
        if (i < 0 || (o->genres & (1u << i))) continue;
        o->genres = (uint16_t)(o->genres | (1u << i));
        if (max_keep > 0 && ++kept >= max_keep) break;
    }
}

/* Fills *o from JSON; returns false (with *o freed) if the entry must be skipped. */
static bool make_game(Game *o, const cJSON *g, int src, const char *src_id, bool trusted) {
    memset(o, 0, sizeof *o);
    o->rating = -1.0f;
    bool absurd = false;
    /* caps only apply to untrusted sources, except the 60-byte title */
    o->sys     = dup_cap(g, "s", 0, NULL);
    o->url     = dup_cap(g, "u", trusted ? 0 : 500, &absurd);
    o->file    = dup_cap(g, "f", trusted ? 0 : 64, &absurd);
    /* identifiers (url, file) are never truncated from untrusted sources: over the cap = reject */
    if (!trusted && (raw_len(g, "u") > 500 || raw_len(g, "f") > 64)) absurd = true;
    o->title   = dup_cap(g, "t", 60, &absurd);
    o->dev     = dup_cap(g, "d", trusted ? 0 : 48, &absurd);
    o->license = dup_cap(g, "l", trusted ? 0 : 24, &absurd);
    o->desc    = dup_cap(g, "x", trusted ? 0 : 280, &absurd);
    o->art     = dup_cap(g, "i", trusted ? 0 : 500, &absurd);
    o->kind    = dup_cap(g, "k", trusted ? 0 : 16, &absurd);
    o->date    = dup_cap(g, "y", trusted ? 0 : 16, &absurd);
    o->added   = dup_cap(g, "a", trusted ? 0 : 16, &absurd);

    const cJSON *idv = cJSON_GetObjectItemCaseSensitive(g, "id");
    const char *ids = cJSON_IsString(idv) && idv->valuestring ? idv->valuestring : "";
    size_t idl = strlen(ids);
    if (!trusted && !safe_id(ids)) absurd = true;
    size_t pl = (trusted || !src_id) ? 0 : strlen(src_id) + 1;
    o->id = (char *)malloc(pl + idl + 1);
    if (o->id) {
        if (pl) snprintf(o->id, pl + idl + 1, "%s/%s", src_id, ids);
        else memcpy(o->id, ids, idl + 1);
    }
    o->src = src;
    if (trusted) parse_rating(o, g);
    parse_genres(o, g, trusted ? 0 : UNTRUSTED_MAX_GENRES);

    bool ok = o->id && o->sys && o->url && o->file && o->title && o->dev && o->license &&
              o->desc && o->art && o->kind && o->date && o->added &&
              system_find(o->sys) && o->url[0] && o->file[0];
    if (ok && trusted) {
        ok = !strchr(o->file, '/') && !strstr(o->file, "..");
        const cJSON *ft = cJSON_GetObjectItemCaseSensitive(g, "ft");
        o->featured = cJSON_IsNumber(ft) && ft->valueint == 1;
    } else if (ok) {
        ok = !absurd && catalog_url_scheme(o->url) && catalog_safe_filename(o->file, o->sys) &&
             (!o->art[0] || catalog_url_scheme(o->art));
        /* "a" (date first seen) is the official catalog's; "y" only if it is a real date */
        if (ok) ok = blank(&o->added);
        if (ok && !valid_ymd(o->date)) ok = blank(&o->date);
    }
    if (!ok) free_game(o);
    return ok;
}

static void read_app(Catalog *c, const cJSON *root) {
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(root, "app");
    if (!cJSON_IsObject(a)) return;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(a, "version");
    if (!cJSON_IsString(v) || !v->valuestring[0]) return;
    AppInfo *ai = &c->app;
    memset(ai, 0, sizeof *ai);
    snprintf(ai->version, sizeof ai->version, "%s", v->valuestring);
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(a, "cia");
    if (cJSON_IsString(x)) snprintf(ai->cia, sizeof ai->cia, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(a, "3dsx");
    if (cJSON_IsString(x)) snprintf(ai->tdsx, sizeof ai->tdsx, "%s", x->valuestring);
    x = cJSON_GetObjectItemCaseSensitive(a, "notes");
    if (cJSON_IsString(x)) snprintf(ai->notes, sizeof ai->notes, "%s", x->valuestring);
    ai->present = true;
}

static uint32_t hash_str(const char *p) {
    uint32_t h = 2166136261u;
    for (; *p; p++) { h ^= (unsigned char)*p; h *= 16777619u; }
    return h;
}

int catalog_append_file(Catalog *c, const char *path, int src, const char *src_id, bool trusted) {
    if (!trusted && (!src_id || !src_id[0])) return -1;
    char *text = read_file(path, trusted ? TRUSTED_MAX_BYTES : UNTRUSTED_MAX_BYTES);
    if (!text) return -1;
    cJSON *root = cJSON_Parse(text);
    free(text);
    if (!root) return -1;
    const cJSON *games = cJSON_GetObjectItemCaseSensitive(root, "games");
    if (!cJSON_IsArray(games)) { cJSON_Delete(root); return -1; }

    int n = cJSON_GetArraySize(games);
    if (!trusted && n > UNTRUSTED_MAX_GAMES) n = UNTRUSTED_MAX_GAMES;
    int added = 0;
    if (n > 0) {
        Game *ng = (Game *)realloc(c->games, (size_t)(c->count + n) * sizeof(Game));
        if (!ng) { cJSON_Delete(root); return -1; }
        c->games = ng;
        /* open-addressing set of the ids added so far (indices into c->games): a later
           duplicate id in the same file is skipped, the first one wins */
        size_t cap = 16;
        while (cap < (size_t)n * 2) cap *= 2;
        int *set = (int *)malloc(cap * sizeof(int));
        if (!set) { cJSON_Delete(root); return -1; }
        for (size_t i = 0; i < cap; i++) set[i] = -1;
        const cJSON *g;
        int seen = 0;
        cJSON_ArrayForEach(g, games) {
            if (seen++ >= n) break;
            Game *o = &c->games[c->count];
            if (!make_game(o, g, src, src_id, trusted)) continue;
            size_t h = hash_str(o->id) & (cap - 1);
            bool dup = false;
            while (set[h] >= 0) {
                if (strcmp(c->games[set[h]].id, o->id) == 0) { dup = true; break; }
                h = (h + 1) & (cap - 1);
            }
            if (dup) { free_game(o); continue; }
            set[h] = c->count;
            c->count++;
            added++;
        }
        free(set);
    }
    if (trusted) {
        const cJSON *upd = cJSON_GetObjectItemCaseSensitive(root, "updated");
        if (cJSON_IsString(upd)) snprintf(c->updated, sizeof c->updated, "%s", upd->valuestring);
        read_app(c, root);
    }
    cJSON_Delete(root);
    return added;
}

bool catalog_load(Catalog *c, const char *path) {
    catalog_free(c);
    return catalog_append_file(c, path, 0, "", true) > 0;
}

void catalog_free(Catalog *c) {
    for (int i = 0; i < c->count; i++) free_game(&c->games[i]);
    free(c->games);
    memset(c, 0, sizeof *c);
}

int catalog_count_sys(const Catalog *c, const char *sys) {
    int n = 0;
    for (int i = 0; i < c->count; i++)
        if (!sys || strcmp(c->games[i].sys, sys) == 0) n++;
    return n;
}
