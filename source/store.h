#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "catalog.h"

typedef enum { VIEW_GRID = 0, VIEW_LIST = 1 } ViewMode;
typedef enum { SORT_NAME = 0, SORT_DEV = 1, SORT_DATE = 2, SORT_RATING = 3 } SortKey;
typedef struct {
    ViewMode view; SortKey sort; bool desc;
    char rom_root[128];          /* default "sdmc:/roms" */
    bool show_art;               /* default true */
    bool auto_update;            /* default true */
    char disabled[16][32]; int n_disabled; /* approved source ids switched off */
} Settings;
typedef struct { char *id, *url, *path, *date; } InstRec;
typedef struct { char id[32], name[64], url[400]; } CustomSrc;
typedef struct {
    char dir[128];
    InstRec *inst; int n_inst;
    char **fav; int n_fav;
    CustomSrc *cus; int n_cus;
    Settings set;
} Store;

#define STORE_MAX_CUSTOM 16

void store_init(Store *s, const char *dir);  /* sets defaults, loads all four files if present */
void store_free(Store *s);
bool store_save_installed(const Store *s);  bool store_save_favorites(const Store *s);
bool store_save_settings(const Store *s);   bool store_save_custom(const Store *s);
const InstRec *store_installed(const Store *s, const char *id);
void store_set_installed(Store *s, const char *id, const char *url, const char *path, const char *date);
void store_remove_installed(Store *s, const char *id);
bool store_update_available(const Store *s, const Game *g); /* installed && url differs */
bool store_is_fav(const Store *s, const char *id);
void store_toggle_fav(Store *s, const char *id);
bool store_src_enabled(const Store *s, const char *src_id);
void store_set_src_enabled(Store *s, const char *src_id, bool on);
bool store_add_custom(Store *s, const char *id, const char *name, const char *url); /* false if id exists or 16 already */
void store_remove_custom(Store *s, const char *id);
typedef bool (*FileExistsFn)(const char *path);
/* Records every official (src 0) game whose default path exists and isn't recorded yet.
   Returns count added. */
int  store_migrate(Store *s, const Catalog *c, FileExistsFn exists, const char *date);
/* Writes the recorded path if g is installed. Otherwise "<rom_root>/<sys>/<file>"; if that path
   is recorded for a different id or (exists != NULL) already exists on disk, inserts "-<n>"
   before the extension (n = 2,3,...) until free. */
void store_rom_path(const Store *s, const Game *g, FileExistsFn exists, char *out, size_t n);
