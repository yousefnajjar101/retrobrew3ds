#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char *id, *title, *dev, *sys, *kind, *license, *date, *desc, *url, *file, *art;
    char *added;   /* "a", "" if none */
    bool featured; /* "ft"==1, trusted sources only */
    int src;       /* index into the app's source list */
    float rating;       /* itch.io average 0-5, -1 if none (never an enum: ARM enums are 1 byte) */
    int rating_count;   /* number of ratings, 0 if none */
    uint16_t genres;    /* bit i set = GENRE_IDS[i] */
} Game;

typedef struct {
    char version[16], cia[400], tdsx[400], notes[160];
    bool present;
} AppInfo;

typedef struct {
    Game *games;
    int count;
    char updated[16];
    AppInfo app;
} Catalog;

/* Fixed genre list (same order = bit order in Game.genres). */
#define GENRE_COUNT 11
extern const char *const GENRE_IDS[GENRE_COUNT];
extern const char *const GENRE_NAMES[GENRE_COUNT];
int genre_find(const char *id); /* index, or -1 */

#define RATED_MIN 5
bool game_is_rated(const Game *g); /* rating >= 0 and rating_count >= RATED_MIN */

/* Display info for every system the app knows about. */
typedef struct {
    const char *id;     /* catalog id, also the folder name under sdmc:/roms/ */
    const char *name;   /* shown in the menu */
    const char *player; /* which 3DS emulator plays it */
    const char *exts;   /* allowed file extensions, space-separated, e.g. ".gb .gbc" */
} SystemInfo;

extern const SystemInfo SYSTEMS[];
extern const int SYSTEM_COUNT;
const SystemInfo *system_find(const char *id);

/* Official catalog: replaces *c (frees it first, so *c must be zeroed or valid).
   src 0, trusted, ids unprefixed. */
bool catalog_load(Catalog *c, const char *path);
/* Appends to c (c may already hold games). Untrusted: limits from Global Constraints,
   ids become "<src_id>/<id>", ft, a and app ignored, y kept only if a valid YYYY-MM-DD.
   In every append a later duplicate id is skipped (first wins). Returns number of games added,
   -1 on parse failure (c is left unchanged). */
int  catalog_append_file(Catalog *c, const char *path, int src, const char *src_id, bool trusted);
bool catalog_safe_filename(const char *file, const char *sys); /* charset + extension check */
/* true if u starts with http:// or https:// in any case; lower-cases that scheme in place */
bool catalog_url_scheme(char *u);
void catalog_free(Catalog *c);
int catalog_count_sys(const Catalog *c, const char *sys);
