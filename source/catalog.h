#pragma once
#include <stdbool.h>

typedef struct {
    char *id, *title, *dev, *sys, *kind, *license, *date, *desc, *url, *file;
    char *art; /* screenshot URL, "" if none */
} Game;

typedef struct {
    Game *games;
    int count;
    char updated[16];
} Catalog;

/* Display info for every system the app knows about. */
typedef struct {
    const char *id;     /* catalog id, also the folder name under sdmc:/roms/ */
    const char *name;   /* shown in the menu */
    const char *player; /* which 3DS emulator plays it */
} SystemInfo;

extern const SystemInfo SYSTEMS[];
extern const int SYSTEM_COUNT;
const SystemInfo *system_find(const char *id);

bool catalog_load(Catalog *c, const char *path);
void catalog_free(Catalog *c);
int catalog_count_sys(const Catalog *c, const char *sys);
