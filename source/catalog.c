#include "catalog.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Everything the 3DS / New 3DS can emulate well. Systems with no games in
   the catalog are hidden from the menu automatically. */
const SystemInfo SYSTEMS[] = {
    { "gb",   "Game Boy",               "mGBA / RetroArch Gambatte" },
    { "gbc",  "Game Boy Color",         "mGBA / RetroArch Gambatte" },
    { "gba",  "Game Boy Advance",       "mGBA / open_agb_firm" },
    { "nes",  "NES",                    "RetroArch FCEUmm / QuickNES" },
    { "snes", "Super Nintendo",         "RetroArch Snes9x 2005 (New 3DS best)" },
    { "md",   "Sega Genesis",           "RetroArch PicoDrive" },
    { "sms",  "Sega Master System",     "RetroArch PicoDrive / Genesis Plus GX" },
    { "gg",   "Sega Game Gear",         "RetroArch Genesis Plus GX" },
    { "pce",  "PC Engine / TG-16",      "RetroArch Beetle PCE Fast" },
    { "ngp",  "Neo Geo Pocket",         "RetroArch Beetle NeoPop" },
    { "ws",   "WonderSwan",             "RetroArch Beetle Cygne" },
    { "a26",  "Atari 2600",             "RetroArch Stella 2014" },
    { "lynx", "Atari Lynx",             "RetroArch Handy" },
};
const int SYSTEM_COUNT = sizeof(SYSTEMS) / sizeof(SYSTEMS[0]);

const SystemInfo *system_find(const char *id) {
    for (int i = 0; i < SYSTEM_COUNT; i++)
        if (strcmp(SYSTEMS[i].id, id) == 0) return &SYSTEMS[i];
    return NULL;
}

static char *dup_str(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    const char *s = cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
    return strdup(s);
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 16 * 1024 * 1024) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    return buf;
}

bool catalog_load(Catalog *c, const char *path) {
    memset(c, 0, sizeof *c);
    char *text = read_file(path);
    if (!text) return false;
    cJSON *root = cJSON_Parse(text);
    free(text);
    if (!root) return false;

    const cJSON *games = cJSON_GetObjectItemCaseSensitive(root, "games");
    const cJSON *upd = cJSON_GetObjectItemCaseSensitive(root, "updated");
    if (cJSON_IsString(upd))
        snprintf(c->updated, sizeof c->updated, "%s", upd->valuestring);

    int n = cJSON_IsArray(games) ? cJSON_GetArraySize(games) : 0;
    if (n <= 0) { cJSON_Delete(root); return false; }
    c->games = (Game *)calloc((size_t)n, sizeof(Game));
    if (!c->games) { cJSON_Delete(root); return false; }

    const cJSON *g;
    cJSON_ArrayForEach(g, games) {
        Game *o = &c->games[c->count];
        o->sys = dup_str(g, "s");
        o->url = dup_str(g, "u");
        o->file = dup_str(g, "f");
        /* skip entries we can't place or download, and unsafe file names */
        if (!system_find(o->sys) || !o->url[0] || !o->file[0] ||
            strchr(o->file, '/') || strstr(o->file, "..")) {
            free(o->sys); free(o->url); free(o->file);
            continue;
        }
        o->id = dup_str(g, "id");
        o->title = dup_str(g, "t");
        o->dev = dup_str(g, "d");
        o->kind = dup_str(g, "k");
        o->license = dup_str(g, "l");
        o->date = dup_str(g, "y");
        o->desc = dup_str(g, "x");
        o->art = dup_str(g, "i");
        c->count++;
    }
    cJSON_Delete(root);
    return c->count > 0;
}

void catalog_free(Catalog *c) {
    for (int i = 0; i < c->count; i++) {
        Game *g = &c->games[i];
        free(g->id); free(g->title); free(g->dev); free(g->sys); free(g->kind);
        free(g->license); free(g->date); free(g->desc); free(g->url); free(g->file);
        free(g->art);
    }
    free(c->games);
    memset(c, 0, sizeof *c);
}

int catalog_count_sys(const Catalog *c, const char *sys) {
    int n = 0;
    for (int i = 0; i < c->count; i++)
        if (!sys || strcmp(c->games[i].sys, sys) == 0) n++;
    return n;
}
