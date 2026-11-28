/* App core: shared state, catalog refresh, status line, modal dialogs, input helpers. */
#include "app.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include "art.h"
#include "cJSON.h"
#include "net.h"
#include "queue.h"
#include "screens.h"
#include "update.h"

#ifndef CATALOG_URL
#define CATALOG_URL "https://raw.githubusercontent.com/YOUR_GITHUB_NAME/retrobrew3ds/main/catalog/catalog.json"
#endif
#ifndef SOURCES_URL
#define SOURCES_URL "" /* derived from CATALOG_URL at runtime */
#endif

#define OLD_CACHE_PATH APP_DIR "/catalog.json"      /* v1.x official cache */
#define OFFICIAL_CACHE SOURCES_DIR "/official.json"
#define SOURCES_CACHE  SOURCES_DIR "/sources.json"
#define URL_OVERRIDE   APP_DIR "/catalog_url.txt"
#define ROMFS_CATALOG  "romfs:/catalog.json"

App app = { .scr = SCR_HOME, .prev = SCR_HOME, .details_game = -1, .rows_dirty = true };
TouchState touch;

static char status[128] = "";
static u32 status_col = 0;
static u64 status_time = 0;
static char queue_line[96] = ""; /* "Downloading (2 in queue) - 45%", refreshed each frame */

/* download progress overlay */
static struct {
    bool active;
    const char *title, *label;
    double now, total;
    u64 last_draw;
} prog;
static double prog_cap;    /* abort a download past this many bytes (0 = no cap) */
static bool prog_too_big;

/* ------------------------------------------------------------ helpers */

void app_status(u32 col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof status, fmt, ap);
    va_end(ap);
    status_col = col;
    status_time = osGetTime();
}

void app_status_clear(void) { status[0] = 0; }

static bool status_msg_visible(void) {
    return status[0] && osGetTime() - status_time < 6000;
}

bool app_status_visible(void) { return status_msg_visible() || queue_line[0]; }

void app_mkdirs(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 6; *p; p++) { /* skip "sdmc:/" */
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

bool app_file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static void today(char out[16]) {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (!tm || strftime(out, 16, "%Y-%m-%d", tm) == 0) snprintf(out, 16, "2000-01-01");
}

/* "YYYY-MM-DD" -> days since 1970-01-01, or LONG_MIN-ish (-1000000) if unparsable */
#define NO_DAY (-1000000L)
static long day_num(const char *s) {
    int y, m, d;
    if (!s || sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31 ||
        y < 1970)
        return NO_DAY;
    y -= m <= 2;
    long era = y / 400;
    long yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* "sdmc:/roms/gb/x.gb" -> "sd:/roms/gb/x.gb" */
static const char *pretty_path(const char *p, char *buf, size_t n) {
    if (strncmp(p, "sdmc:/", 6) == 0) { snprintf(buf, n, "sd:/%s", p + 6); return buf; }
    return p;
}

void app_rom_path(int gi, char *out, size_t n) {
    /* app_file_exists: never pick a file this game didn't download (net_download replaces it) */
    store_rom_path(&app.store, &app.cat.games[gi], app_file_exists, out, n);
}

bool app_is_installed(int gi) {
    return store_installed(&app.store, app.cat.games[gi].id) != NULL;
}

bool app_has_update(int gi) {
    return store_update_available(&app.store, &app.cat.games[gi]);
}

bool app_is_new(int gi) {
    const char *a = app.cat.games[gi].added;
    if (!a || !a[0] || strcmp(a, "2000-01-01") == 0) return false;
    long da = day_num(a), du = day_num(app.cat.updated);
    if (da == NO_DAY || du == NO_DAY) return false;
    return du - da <= 14;
}

bool app_is_custom(int gi) {
    int s = app.cat.games[gi].src;
    return s >= 0 && s < app.n_sources && app.sources[s].custom;
}

const char *app_sys_name(const char *id) {
    const SystemInfo *s = system_find(id);
    return s ? s->name : id;
}

u32 app_sys_color(const char *id) {
    if (!id) return COL_BRAND;
    if (!strcmp(id, "gb"))   return RGBA(0x9b, 0xbc, 0x0f, 0xff);
    if (!strcmp(id, "gbc"))  return RGBA(0xb0, 0x5c, 0xe0, 0xff);
    if (!strcmp(id, "gba"))  return RGBA(0x5b, 0x6c, 0xf0, 0xff);
    if (!strcmp(id, "nes"))  return RGBA(0xe2, 0x4a, 0x3b, 0xff);
    if (!strcmp(id, "snes")) return RGBA(0x8e, 0x7c, 0xe8, 0xff);
    if (!strcmp(id, "md"))   return RGBA(0x2f, 0x86, 0xeb, 0xff);
    if (!strcmp(id, "sms") || !strcmp(id, "gg")) return RGBA(0x24, 0xb5, 0xc9, 0xff);
    return RGBA(0x4c, 0xc2, 0x9a, 0xff);
}

void app_sys_short(const char *id, char *out, size_t n) {
    snprintf(out, n, "%s", id);
    for (char *p = out; *p; p++) *p = (char)toupper((unsigned char)*p);
}

u32 app_dim_color(u32 c, float f) {
    u8 r = c & 0xff, g = (c >> 8) & 0xff, b = (c >> 16) & 0xff;
    return RGBA((u8)(r * f), (u8)(g * f), (u8)(b * f), 0xff);
}

void app_fmt_count(int n, char *out, size_t sz) {
    if (n >= 1000) snprintf(out, sz, "%d,%03d", n / 1000, n % 1000);
    else snprintf(out, sz, "%d", n);
}

/* ------------------------------------------------------------ catalog */

/* ".../catalog/catalog.json" -> ".../sources/sources.json"; "" if it doesn't end that way */
static void derive_sources_url(const char *cat, char *out, size_t n) {
    static const char tail[] = "catalog/catalog.json";
    size_t cl = strlen(cat), tl = sizeof tail - 1;
    out[0] = 0;
    if (cl < tl || strcmp(cat + cl - tl, tail) != 0) return;
    snprintf(out, n, "%.*ssources/sources.json", (int)(cl - tl), cat);
}

/* Official catalog URL (compiled in, or APP_DIR/catalog_url.txt) and the sources.json URL
   that goes with it ("" = use only the official catalog). */
static void get_urls(char *cat, size_t cn, char *src, size_t sn) {
    snprintf(cat, cn, "%s", CATALOG_URL);
    snprintf(src, sn, "%s", SOURCES_URL);
    bool overridden = false;
    FILE *f = fopen(URL_OVERRIDE, "r");
    if (f) {
        char line[400];
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n ")] = 0;
            if (strncmp(line, "http", 4) == 0) { snprintf(cat, cn, "%s", line); overridden = true; }
        }
        fclose(f);
    }
    if (overridden || !src[0]) derive_sources_url(cat, src, sn);
}

static char *read_text(const char *path, long max) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long len = ftell(f);
        if (len > 0 && len <= max && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc(len + 1))) {
            if (fread(buf, 1, len, f) == (size_t)len) buf[len] = 0;
            else { free(buf); buf = NULL; }
        }
    }
    fclose(f);
    return buf;
}

/* Approved list from the cached sources.json (if use_cache), else built in. The official entry is always
   present, and its url is the (possibly overridden) official catalog url. */
static int load_approved(Source *out, const char *cat_url, bool use_cache) {
    int n = 0;
    char *txt = use_cache ? read_text(SOURCES_CACHE, 256 * 1024) : NULL;
    if (txt) { n = sources_parse_approved(txt, out, MAX_SOURCES); free(txt); }
    int off = -1;
    for (int i = 0; i < n; i++) if (out[i].official) { off = i; break; }
    if (off < 0) {
        if (n == MAX_SOURCES) n--;
        memmove(out + 1, out, (size_t)n * sizeof *out);
        memset(&out[0], 0, sizeof out[0]);
        snprintf(out[0].id, sizeof out[0].id, "official");
        snprintf(out[0].name, sizeof out[0].name, "RetroBrew");
        snprintf(out[0].by, sizeof out[0].by, "RetroBrew");
        snprintf(out[0].about, sizeof out[0].about, "Free, openly licensed homebrew, checked by hand.");
        out[0].official = true;
        off = 0;
        n++;
    }
    snprintf(out[off].url, sizeof out[off].url, "%s", cat_url);
    return n;
}

/* tmp -> path, replacing path (newlib rename does not overwrite on FAT) */
static bool replace_file(const char *tmp, const char *path) {
    remove(path);
    if (rename(tmp, path) == 0) return true;
    remove(tmp);
    return false;
}

static void screens_on_reload(void) {
    browse_on_reload();
    details_on_reload();
    home_on_reload();
}

/* ---- fast existence checks for store_migrate: one readdir per folder instead of one
   stat per game (stat on the 3DS SD card costs several ms each) ---- */
typedef struct { char dir[200]; char **names; int n; } DirList;
#define DIR_CACHE_MAX 32
static DirList dcache[DIR_CACHE_MAX];
static int n_dcache = 0;

static int cmp_name_ci(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static DirList *dir_list(const char *dir) {
    for (int i = 0; i < n_dcache; i++)
        if (strcmp(dcache[i].dir, dir) == 0) return &dcache[i];
    if (n_dcache >= DIR_CACHE_MAX) return NULL;
    DirList *d = &dcache[n_dcache++];
    memset(d, 0, sizeof *d);
    snprintf(d->dir, sizeof d->dir, "%s", dir);
    DIR *dp = opendir(dir);
    if (!dp) return d; /* missing folder: nothing in it */
    int cap = 0;
    struct dirent *e;
    while ((e = readdir(dp))) {
        if (e->d_name[0] == '.') continue;
        if (d->n == cap) {
            int nc = cap ? cap * 2 : 64;
            char **nn = realloc(d->names, sizeof(char *) * nc);
            if (!nn) break;
            d->names = nn;
            cap = nc;
        }
        d->names[d->n] = strdup(e->d_name);
        if (d->names[d->n]) d->n++;
    }
    closedir(dp);
    if (d->n > 1) qsort(d->names, d->n, sizeof(char *), cmp_name_ci);
    return d;
}

static void dir_cache_free(void) {
    for (int i = 0; i < n_dcache; i++) {
        for (int k = 0; k < dcache[i].n; k++) free(dcache[i].names[k]);
        free(dcache[i].names);
    }
    n_dcache = 0;
}

/* FAT is case-insensitive, so names compare case-insensitively (like stat would) */
static bool cached_exists(const char *path) {
    const char *slash = strrchr(path, '/');
    if (!slash || (size_t)(slash - path) >= sizeof dcache[0].dir) return app_file_exists(path);
    char dir[200];
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path);
    DirList *d = dir_list(dir);
    if (!d) return app_file_exists(path);
    const char *name = slash + 1;
    return d->n > 0 && bsearch(&name, d->names, d->n, sizeof(char *), cmp_name_ci) != NULL;
}

static bool migrated = false; /* store_migrate runs once per session */

void app_reload(bool migrate) {
    u64 t_all = osGetTime(), t0;
    char cat_url[400], src_url[400];
    get_urls(cat_url, sizeof cat_url, src_url, sizeof src_url);
    app_mkdirs(SOURCES_DIR);
    /* one-time move of the v1.x cache */
    if (!app_file_exists(OFFICIAL_CACHE) && app_file_exists(OLD_CACHE_PATH))
        rename(OLD_CACHE_PATH, OFFICIAL_CACHE);

    app.n_approved = load_approved(app.approved, cat_url, src_url[0] != 0);
    app.n_sources = sources_active(app.approved, app.n_approved, &app.store, app.sources, MAX_SOURCES);

    /* sources[0] is always the official one; if its cache is missing, bad or empty, the
       catalog bundled in romfs takes its place. Loaded first, so official games come first. */
    t0 = osGetTime();
    catalog_free(&app.cat);
    if (catalog_append_file(&app.cat, OFFICIAL_CACHE, 0, "official", true) <= 0)
        catalog_append_file(&app.cat, ROMFS_CATALOG, 0, "official", true);
    TIMING_LOG("load official", t0);
    t0 = osGetTime();
    /* the other sources: same as sources_load_all, keeping src = index into app.sources */
    for (int i = 1; i < app.n_sources; i++) {
        char path[160];
        snprintf(path, sizeof path, "%s/%.31s.json", SOURCES_DIR, app.sources[i].id);
        catalog_append_file(&app.cat, path, i, app.sources[i].id, app.sources[i].official);
    }
    TIMING_LOG("load other sources", t0);

    if (migrate && !migrated) {
        migrated = true;
        t0 = osGetTime();
        char date[16];
        today(date);
        int added = store_migrate(&app.store, &app.cat, cached_exists, date);
        dir_cache_free();
        if (added > 0) store_save_installed(&app.store);
        TIMING_LOG("store_migrate", t0);
    }

    app.details_game = -1;
    app.rows_dirty = true;
    t0 = osGetTime();
    screens_on_reload();
    TIMING_LOG("screens_on_reload", t0);
    TIMING_LOG("app_reload total", t_all);
}

bool app_update_rows(void) {
    if (!app.rows_dirty) return false;
    u64 t0 = osGetTime();
    feed_free_rows(app.rows, app.n_rows);
    app.n_rows = feed_build_home(&app.cat, &app.store, app.rows, MAX_ROWS);
    app.rows_dirty = false;
    TIMING_LOG("feed rebuild", t0);
    return true;
}

#ifdef RB_TIMING
void app_timing_log(const char *what, u64 t0) {
    static FILE *f = NULL;
    static bool opened = false;
    if (!opened) { opened = true; f = fopen(APP_DIR "/timing.txt", "w"); } /* new file each launch */
    if (!f) return;
    fprintf(f, "%-22s %6llu ms  (games %d)\n", what, (unsigned long long)(osGetTime() - t0), app.cat.count);
    fflush(f);
}
#endif

/* ------------------------------------------------------------ drawing */

void app_draw_app_bar(void) {
    ui_vgrad(0, 0, TOP_W, 30, COL_BAR, RGBA(0x15, 0x18, 0x24, 0xff));
    ui_text(12, 4, 0.62f, COL_BRAND, 0, "Retro");
    float w = ui_text_width("Retro", 0.62f);
    ui_text(12 + w, 4, 0.62f, COL_TEXT, 0, "Brew");
    float w2 = ui_text_width("Brew", 0.62f);
    ui_rrect(18 + w + w2, 8, 30, 15, 4, COL_PANEL_HI);
    ui_text(33 + w + w2, 8, 0.42f, COL_DIM, 1, "3DS");

    int act = queue_active_count();
    if (act > 0) { /* queue indicator */
        char q[16];
        snprintf(q, sizeof q, "DL %d", act);
        float qw = ui_text_width(q, 0.42f) + 12;
        ui_rrect(54 + w + w2, 8, qw, 15, 4, RGBA(0x1d, 0x4d, 0x37, 0xff));
        ui_text(54 + w + w2 + qw / 2, 8, 0.42f, COL_OK, 1, q);
    }

    char info[64], n[16];
    app_fmt_count(app.cat.count, n, sizeof n);
    snprintf(info, sizeof info, "%s games  |  %s", n, app.cat.updated[0] ? app.cat.updated : "built-in");
    if (!app.net) {
        ui_rrect(TOP_W - 64, 7, 54, 16, 5, RGBA(0x5a, 0x23, 0x27, 0xff));
        ui_text(TOP_W - 37, 8, 0.42f, COL_ERR, 1, "Offline");
        ui_text(TOP_W - 72, 9, 0.42f, COL_DIM, 2, info);
    } else {
        ui_text(TOP_W - 12, 9, 0.42f, COL_DIM, 2, info);
    }
    ui_rect(0, 30, TOP_W, 1, COL_LINE);
}

void app_draw_footer(const char *hint) {
    ui_rect(0, 212, TOP_W, 28, COL_BAR);
    ui_rect(0, 212, TOP_W, 1, COL_LINE);
    if (status_msg_visible()) ui_text_fit(TOP_W / 2, 218, 0.5f, status_col, 1, status, TOP_W - 20);
    else if (queue_line[0]) ui_text_fit(TOP_W / 2, 218, 0.5f, COL_OK, 1, queue_line, TOP_W - 20);
    else ui_text_fit(TOP_W / 2, 219, 0.45f, COL_DIM, 1, hint, TOP_W - 20);
}

void app_draw_status(void) { app_draw_footer(""); }

void app_draw_bottom_header(const char *title, bool back, bool search_btn, bool update_btn) {
    ui_rect(0, 0, BOT_W, HEADER_H, COL_BAR);
    ui_rect(0, HEADER_H - 1, BOT_W, 1, COL_LINE);
    float tx = 12, tw = BOT_W - 24;
    if (back) {
        ui_button(6, 5, 62, 24, "< Back", 0.47f, COL_PANEL_HI, COL_TEXT);
        tx = 76; tw -= 64;
    }
    if (search_btn) {
        ui_button(BOT_W - 72, 5, 66, 24, "Search", 0.47f, COL_PANEL_HI, COL_TEXT);
        tw -= 72;
    }
    if (update_btn) {
        ui_button(BOT_W - 144, 5, 66, 24, "Update", 0.47f, COL_PANEL_HI, COL_TEXT);
        tw -= 72;
    }
    ui_text_fit(tx, 8, 0.55f, COL_TEXT, 0, title, tw);
}

static void draw_progress_overlay(void) {
    ui_rect(0, 0, BOT_W, SCR_H, COL_SHADE);
    ui_rrect(16, 52, BOT_W - 32, 136, 12, COL_PANEL);
    ui_text(32, 62, 0.55f, COL_TEXT, 0, prog.label);
    ui_text_fit(32, 84, 0.45f, COL_DIM, 0, prog.title, BOT_W - 64);

    float bx = 32, bw = BOT_W - 64, by = 110;
    ui_rrect(bx, by, bw, 12, 6, COL_BG_BOT);
    float f = prog.total > 0 ? (float)(prog.now / prog.total) : 0;
    if (f > 1) f = 1;
    if (prog.total > 0) {
        if (f > 0.02f) ui_rrect(bx, by, bw * f, 12, 6, COL_BRAND);
    } else { /* unknown size: bouncing block */
        float t = (float)(osGetTime() % 1200) / 1200.0f;
        float p = t < 0.5f ? t * 2 : 2 - t * 2;
        ui_rrect(bx + (bw - 60) * p, by, 60, 12, 6, COL_BRAND);
    }
    char line[64];
    if (prog.total > 0)
        snprintf(line, sizeof line, "%d%%   %.0f / %.0f KB", (int)(f * 100), prog.now / 1024,
                 prog.total / 1024);
    else snprintf(line, sizeof line, "%.0f KB", prog.now / 1024);
    ui_text(32, 128, 0.45f, COL_DIM, 0, line);
    ui_button(BOT_W / 2 - 60, 152, 120, 28, GLYPH_B " Cancel", 0.5f, COL_PANEL_HI, COL_TEXT);
}

/* the current screen, without overlays */
static void draw_screens(void) {
    ui_target_top();
    switch (app.scr) {
    case SCR_HOME:    home_draw_top(); break;
    case SCR_DETAILS: details_draw_top(); break;
    case SCR_DOWNLOADS: downloads_draw_top(); break;
    case SCR_SOURCES: sources_draw_top(); break;
    case SCR_SETTINGS: settings_draw_top(); break;
    default:          browse_draw_top(); break;
    }
    ui_target_bottom();
    switch (app.scr) {
    case SCR_HOME:    home_draw_bottom(); break;
    case SCR_DETAILS: details_draw_bottom(); break;
    case SCR_DOWNLOADS: downloads_draw_bottom(); break;
    case SCR_SOURCES: sources_draw_bottom(); break;
    case SCR_SETTINGS: settings_draw_bottom(); break;
    default:          browse_draw_bottom(); break;
    }
}

void app_draw_frame(void) {
    ui_frame_begin();
    draw_screens();
    if (prog.active) draw_progress_overlay();
    ui_frame_end();
}

int app_art_game(void) {
    switch (app.scr) {
    case SCR_HOME:    return home_art_game();
    case SCR_DETAILS: return details_art_game();
    case SCR_BROWSE:  return browse_art_game();
    default:          return -1;
    }
}

void app_open(ScreenId s) {
    app.prev = app.scr;
    app.scr = s;
    switch (s) {
    case SCR_HOME:    home_enter(); break;
    case SCR_DETAILS: details_enter(); break;
    case SCR_BROWSE:  browse_enter(); break;
    case SCR_DOWNLOADS: downloads_enter(); break;
    case SCR_SOURCES: sources_enter(); break;
    case SCR_SETTINGS: settings_enter(); break;
    default:          break;
    }
}

/* modal yes/no dialog on the bottom screen */
bool app_confirm(const char *question, const char *detail, const char *yes) {
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & KEY_A) return true;
        if (k & KEY_B) return false;
        if (k & KEY_TOUCH) {
            touchPosition t;
            hidTouchRead(&t);
            if (ui_hit(28, 136, 124, 32, t.px, t.py)) return true;
            if (ui_hit(168, 136, 124, 32, t.px, t.py)) return false;
        }
        ui_frame_begin();
        draw_screens();
        ui_rect(0, 0, BOT_W, SCR_H, COL_SHADE);
        ui_rrect(16, 56, BOT_W - 32, 128, 12, COL_PANEL);
        ui_text(BOT_W / 2, 70, 0.6f, COL_TEXT, 1, question);
        if (ui_text_width(detail, 0.47f) <= BOT_W - 60)
            ui_text_fit(BOT_W / 2, 100, 0.47f, COL_DIM, 1, detail, BOT_W - 60);
        else /* long detail (e.g. the custom-source warning): wrap, never cut */
            ui_text_wrap(30, 94, 0.42f, 13, COL_DIM, detail, BOT_W - 60, 3);
        ui_button(28, 136, 124, 32, yes, 0.5f, RGBA(0x5a, 0x23, 0x27, 0xff), COL_ERR);
        ui_button(168, 136, 124, 32, GLYPH_B " Cancel", 0.5f, COL_PANEL_HI, COL_TEXT);
        ui_frame_end();
    }
    return false;
}

/* ------------------------------------------------------------ refresh */

static bool on_progress(double now, double total, void *user) {
    (void)user;
    if (!aptMainLoop()) return false;
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_B) return false;
    if (k & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        if (ui_hit(BOT_W / 2 - 60, 152, 120, 28, t.px, t.py)) return false;
    }
    if (prog_cap > 0 && (now > prog_cap || total > prog_cap)) { prog_too_big = true; return false; }
    prog.now = now;
    prog.total = total;
    u64 tm = osGetTime();
    if (tm - prog.last_draw >= 33) {
        prog.last_draw = tm;
        app_draw_frame();
    }
    return true;
}

static NetResult run_download(const char *url, const char *path, const char *label,
                              const char *title, double cap, char *err, size_t errlen) {
    prog_cap = cap;
    prog_too_big = false;
    prog.active = true;
    prog.title = title;
    prog.label = label;
    prog.now = prog.total = 0;
    prog.last_draw = 0;
    app_draw_frame();
    NetResult r = net_download(url, path, on_progress, NULL, err, errlen);
    prog.active = false;
    prog_cap = 0;
    return r;
}

/* Downloads one source's catalog to <id>.json.tmp, checks it parses with at least one game,
   then replaces <id>.json. A bad download never replaces a good cache. */
static NetResult fetch_source(const Source *s, int i, int n, char *err, size_t errlen) {
    char path[160], tmp[170], title[96];
    snprintf(path, sizeof path, "%s/%.31s.json", SOURCES_DIR, s->id);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(title, sizeof title, "%.63s (%d of %d)", s->name, i + 1, n);
    u64 td = osGetTime();
    NetResult r = run_download(s->url, tmp, "Updating game list", title,
                              s->official ? 0 : 8.0 * 1024 * 1024, err, errlen);
    if (prog_too_big) {
        remove(tmp);
        snprintf(err, errlen, "Source is too big (over 8 MB)");
        return NET_FAIL;
    }
    TIMING_LOG("download source", td);
    if (r != NET_OK) { remove(tmp); return r; }
    Catalog scratch;
    memset(&scratch, 0, sizeof scratch);
    u64 t0 = osGetTime();
    int added = catalog_append_file(&scratch, tmp, i, s->id, s->official);
    TIMING_LOG("validate parse", t0);
    catalog_free(&scratch);
    if (added <= 0) {
        remove(tmp);
        snprintf(err, errlen, "%s: not a valid game list", s->name);
        return NET_FAIL;
    }
    if (!replace_file(tmp, path)) {
        snprintf(err, errlen, "%s: couldn't save the list", s->name);
        return NET_FAIL;
    }
    return NET_OK;
}

static bool official_fresh; /* the last refresh downloaded the official catalog */

/* returns false if the user cancelled */
static bool refresh_catalogs(void) {
    static Source approved[MAX_SOURCES], active[MAX_SOURCES]; /* app.sources stays in use while drawing */
    u64 t_ref = osGetTime();
    char cat_url[400], src_url[400], err[128] = "", first_err[128] = "";
    get_urls(cat_url, sizeof cat_url, src_url, sizeof src_url);
    app_mkdirs(SOURCES_DIR);
    bool cancelled = false;
    int ok = 0, failed = 0;
    official_fresh = false;

    /* 1. the approved sources list (on failure the cached copy, else built in, is used) */
    if (src_url[0]) {
        char tmp[96];
        snprintf(tmp, sizeof tmp, "%s.tmp", SOURCES_CACHE);
        NetResult r = run_download(src_url, tmp, "Updating game list", "Checking sources...", 0,
                                   err, sizeof err);
        if (r == NET_CANCELLED) cancelled = true;
        bool valid = false;
        if (r == NET_OK) {
            char *txt = read_text(tmp, 256 * 1024);
            Source *chk = active; /* scratch */
            valid = txt && sources_parse_approved(txt, chk, MAX_SOURCES) > 0;
            free(txt);
        }
        if (valid) replace_file(tmp, SOURCES_CACHE);
        else remove(tmp);
    }

    /* 2. every active source's catalog; one failing doesn't stop the others */
    if (!cancelled) {
        int na = load_approved(approved, cat_url, src_url[0] != 0);
        int n = sources_active(approved, na, &app.store, active, MAX_SOURCES);
        for (int i = 0; i < n; i++) {
            err[0] = 0;
            NetResult r = fetch_source(&active[i], i, n, err, sizeof err);
            if (r == NET_CANCELLED) { cancelled = true; break; }
            if (r == NET_OK) {
                ok++;
                if (active[i].official) official_fresh = true;
            } else {
                failed++;
                if (!first_err[0]) snprintf(first_err, sizeof first_err, "%s", err[0] ? err : "Unknown error");
            }
        }
    }

    app_reload(true); /* migrate once, after the fresh catalogs are in */
    TIMING_LOG("refresh total", t_ref);
    char cnt[16];
    app_fmt_count(app.cat.count, cnt, sizeof cnt);
    if (cancelled) app_status(COL_WARN, "Update cancelled");
    else if (failed == 0) app_status(COL_OK, "Game list updated: %s games", cnt);
    else if (ok > 0) app_status(COL_WARN, "%s games - %d source%s failed: %.60s", cnt, failed,
                                failed == 1 ? "" : "s", first_err);
    else app_status(COL_ERR, "Update failed: %.80s", first_err);
    return !cancelled;
}

/* ---- self-update ---- */

/* Modal that ends the session: A (or the button) leaves the app through main's cleanup.
   ok: "Update installed / Restart RetroBrew to finish"; else "Update failed" + msg (wrapped). */
static void restart_modal(bool ok, const char *msg) {
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & KEY_A) break;
        if (k & KEY_TOUCH) {
            touchPosition t;
            hidTouchRead(&t);
            if (ui_hit(BOT_W / 2 - 70, 140, 140, 32, t.px, t.py)) break;
        }
        ui_frame_begin();
        draw_screens();
        ui_rect(0, 0, BOT_W, SCR_H, COL_SHADE);
        ui_rrect(16, 56, BOT_W - 32, 128, 12, COL_PANEL);
        if (ok) {
            ui_text(BOT_W / 2, 70, 0.6f, COL_OK, 1, "Update installed");
            ui_text(BOT_W / 2, 100, 0.5f, COL_TEXT, 1, "Restart RetroBrew to finish");
        } else {
            ui_text(BOT_W / 2, 64, 0.6f, COL_ERR, 1, "Update failed");
            ui_text_wrap(28, 86, 0.4f, 12, COL_TEXT, msg, BOT_W - 56, 4);
        }
        ui_button(BOT_W / 2 - 70, 140, 140, 32, GLYPH_A " Exit", 0.5f, COL_BRAND,
                  RGBA(0x0e, 0x10, 0x16, 0xff));
        ui_frame_end();
    }
    app.quit = true;
}

/* manual: the user asked ("Check now"), so it ignores the auto_update switch and reports
   "up to date" too */
static void offer_update(bool manual) {
    AppInfo info = app.cat.app; /* copy: the catalog isn't touched during the update, but be safe */
    if (!update_available(&info)) {
        if (manual && !official_fresh) app_status(COL_ERR, "Couldn't check for updates");
        else if (manual) app_status(COL_OK, "You're up to date (RetroBrew %s)", APP_VERSION);
        return;
    }
    if (!manual && !app.store.set.auto_update) return;
    char q[48], title[48], err[320] = "";
    snprintf(q, sizeof q, "RetroBrew %.15s is available", info.version);
    if (!app_confirm(q, info.notes[0] ? info.notes : "A new version of RetroBrew is ready.", GLYPH_A " Update"))
        return;
    snprintf(title, sizeof title, "Version %.15s", info.version);
    prog_cap = 0;
    prog_too_big = false;
    prog.active = true;
    prog.title = title;
    prog.label = "Updating RetroBrew";
    prog.now = prog.total = 0;
    prog.last_draw = 0;
    app_draw_frame();
    NetResult r = update_run(&info, app.argv0, on_progress, NULL, err, sizeof err);
    prog.active = false;
    if (r == NET_OK) restart_modal(true, NULL);
    else if (app.quit) /* update.c couldn't remount romfs or put the old build back */
        restart_modal(false, err[0] ? err : "Restart RetroBrew.");
    else if (r == NET_CANCELLED) app_status(COL_WARN, "Update cancelled");
    else app_status(COL_ERR, "Update failed: %.100s", err[0] ? err : "unknown error");
}

void app_refresh_catalogs(void) {
    if (refresh_catalogs()) offer_update(false);
}

void app_check_now(void) {
    if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
    if (refresh_catalogs()) offer_update(true);
}

/* ---- custom sources ---- */

#define CUSTOM_WARNING "RetroBrew doesn't check this source. Only add sources you trust, and only download games you're allowed to."

/* host part of an http(s) url, "" if none */
static void url_host(const char *url, char *out, size_t n) {
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    const char *at = p, *e = p + strcspn(p, "/?#");
    for (const char *q = p; q < e; q++) if (*q == '@') at = q + 1;
    p = at;
    size_t len = strcspn(p, "/:?#");
    if (len >= n) len = n - 1;
    memcpy(out, p, len);
    out[len] = 0;
}

/* optional top-level "name" of a catalog file, cleaned: control chars out, <= 63 bytes on a UTF-8 boundary */
static bool catalog_file_name(const char *path, char *out, size_t n) {
    out[0] = 0;
    char *txt = read_text(path, 8 * 1024 * 1024);
    if (!txt) return false;
    cJSON *root = cJSON_Parse(txt);
    free(txt);
    if (!root) return false;
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(root, "name");
    if (cJSON_IsString(nm) && nm->valuestring) {
        size_t o = 0;
        const unsigned char *p = (const unsigned char *)nm->valuestring;
        for (; *p && o < n - 1; p++)
            if (*p >= 0x20 && *p != 0x7f) out[o++] = (char)*p;
        if (*p && (*p & 0xC0) == 0x80) { /* cut inside a UTF-8 sequence: drop the partial character */
            while (o > 0 && ((unsigned char)out[o - 1] & 0xC0) == 0x80) o--;
            if (o > 0) o--;
        }
        out[o] = 0;
        while (o > 0 && out[o - 1] == ' ') out[--o] = 0;
        size_t lead = strspn(out, " ");
        if (lead) memmove(out, out + lead, strlen(out + lead) + 1);
    }
    cJSON_Delete(root);
    return true;
}

bool app_add_custom_source(const char *url_in) {
    char url[400];
    while (*url_in == ' ' || *url_in == '\t') url_in++;
    size_t ul = strlen(url_in);
    while (ul > 0 && (url_in[ul - 1] == ' ' || url_in[ul - 1] == '\t' || url_in[ul - 1] == '\n')) ul--;
    if (ul >= sizeof url) { app_status(COL_ERR, "That address is too long"); return false; }
    memcpy(url, url_in, ul);
    url[ul] = 0;
    bool http = catalog_url_scheme(url); /* any case; stored with a lower-case scheme */
    char host[64];
    url_host(url, host, sizeof host);
    bool clean = true;
    for (const char *p = url; *p; p++) if ((unsigned char)*p <= 0x20 || (unsigned char)*p == 0x7f) clean = false;
    if (!http || !clean || !host[0]) {
        app_status(COL_ERR, "Enter a web address starting with http:// or https://");
        return false;
    }
    if (app.store.n_cus >= STORE_MAX_CUSTOM) { app_status(COL_ERR, "You can add up to 16 sources"); return false; }
    char id[32];
    sources_custom_id(url, id);
    for (int i = 0; i < app.n_approved; i++)
        if (strcmp(app.approved[i].id, id) == 0 || strcmp(app.approved[i].url, url) == 0) {
            app_status(COL_WARN, "That source is already in the approved list");
            return false;
        }
    for (int i = 0; i < app.store.n_cus; i++)
        if (strcmp(app.store.cus[i].id, id) == 0) {
            app_status(COL_WARN, "You've already added that source");
            return false;
        }
    if (!app.net) { app_status(COL_ERR, "No network connection"); return false; }
    if (!app_confirm("Add this source?", CUSTOM_WARNING, GLYPH_A " Add")) return false;

    Source s;
    memset(&s, 0, sizeof s);
    snprintf(s.id, sizeof s.id, "%s", id);
    snprintf(s.name, sizeof s.name, "%s", host);
    snprintf(s.url, sizeof s.url, "%s", url);
    app_mkdirs(SOURCES_DIR);
    char err[128] = "";
    NetResult r = fetch_source(&s, 0, 1, err, sizeof err);
    if (r == NET_CANCELLED) { app_status(COL_WARN, "Cancelled"); return false; }
    if (r != NET_OK) { app_status(COL_ERR, "Couldn't add it: %.90s", err[0] ? err : "download failed"); return false; }

    char path[160], name[64];
    snprintf(path, sizeof path, "%s/%.31s.json", SOURCES_DIR, id);
    catalog_file_name(path, name, sizeof name);
    if (!name[0]) snprintf(name, sizeof name, "%s", host);
    if (!store_add_custom(&app.store, id, name, url)) {
        remove(path);
        app_status(COL_ERR, "Couldn't add it: you can add up to 16 sources");
        return false;
    }
    if (!store_save_custom(&app.store)) {
        store_remove_custom(&app.store, id);
        remove(path);
        app_status(COL_ERR, "Couldn't save the source list");
        return false;
    }
    app_reload(false);
    int n = 0;
    for (int i = 0; i < app.n_sources; i++)
        if (strcmp(app.sources[i].id, id) == 0)
            for (int g = 0; g < app.cat.count; g++) if (app.cat.games[g].src == i) n++;
    app_status(COL_OK, "Added %.40s: %d game%s", name, n, n == 1 ? "" : "s");
    return true;
}

/* ------------------------------------------------------------ actions */

static bool queue_game(int gi) {
    const Game *g = &app.cat.games[gi];
    char path[256];
    app_rom_path(gi, path, sizeof path);
    return queue_add(g->id, g->title, g->url, path);
}

void app_download(int gi) {
    const Game *g = &app.cat.games[gi];
    if (queue_is_pending(g->id)) { /* cancel works offline too */
        queue_cancel(g->id);
        app_status(COL_WARN, "Download cancelled");
        return;
    }
    if (!app.net) { app_status(COL_ERR, "No network connection"); return; }
    if (queue_game(gi)) app_status(COL_OK, "Queued %s", g->title);
    else app_status(COL_ERR, "Can't queue this game right now");
}

int app_update_all(void) {
    if (!app.net) { app_status(COL_ERR, "No network connection"); return 0; }
    int n = 0;
    for (int gi = 0; gi < app.cat.count; gi++)
        if (app_has_update(gi) && !queue_is_pending(app.cat.games[gi].id) && queue_game(gi)) n++;
    if (n) app_status(COL_OK, "Queued %d update%s", n, n == 1 ? "" : "s");
    else app_status(COL_WARN, "No updates to queue");
    app.rows_dirty = true;
    return n;
}

void app_toggle_fav(int gi) {
    const Game *g = &app.cat.games[gi];
    store_toggle_fav(&app.store, g->id);
    bool on = store_is_fav(&app.store, g->id);
    if (store_save_favorites(&app.store))
        app_status(on ? COL_OK : COL_WARN, on ? "Added to favorites" : "Removed from favorites");
    else app_status(COL_ERR, "Couldn't save favorites");
    app.rows_dirty = true;
}

void app_poll_queue(void) {
    QItem fin[8];
    int n;
    while ((n = queue_take_finished(fin, 8)) > 0) /* all of them, 8 at a time */
    for (int i = 0; i < n; i++) {
        char buf[200];
        if (fin[i].state == Q_DONE) {
            char date[16];
            today(date);
            store_set_installed(&app.store, fin[i].id, fin[i].url, fin[i].path, date);
            store_save_installed(&app.store);
            app.rows_dirty = true;
            app_status(COL_OK, "Saved to %.100s", pretty_path(fin[i].path, buf, sizeof buf));
        } else if (fin[i].state == Q_FAILED) {
            app_status(COL_ERR, "Download failed: %.80s", fin[i].err);
        } else if (fin[i].state == Q_CANCELLED) { /* the completed file was deleted */
            store_remove_installed(&app.store, fin[i].id);
            store_save_installed(&app.store);
            app.rows_dirty = true;
        }
    }

    queue_line[0] = 0;
    int act = queue_active_count();
    if (act > 0) {
        static QItem snap[QUEUE_MAX];
        int cnt = queue_snapshot(snap, QUEUE_MAX);
        int pct = -1;
        for (int i = 0; i < cnt; i++) {
            if (snap[i].state != Q_ACTIVE) continue;
            if (snap[i].total > 0) pct = (int)(snap[i].now * 100.0 / snap[i].total);
            break;
        }
        if (pct >= 0)
            snprintf(queue_line, sizeof queue_line, "Downloading (%d in queue) - %d%%", act, pct);
        else
            snprintf(queue_line, sizeof queue_line, "Downloading (%d in queue)...", act);
    }
}

void app_delete(int gi) {
    const Game *g = &app.cat.games[gi];
    const InstRec *rec = store_installed(&app.store, g->id);
    if (!rec) return;
    if (queue_is_pending(g->id)) { app_status(COL_WARN, "Cancel the download first"); return; }
    char path[256];
    snprintf(path, sizeof path, "%s", rec->path); /* rec is freed by store_remove_installed */
    if (!app_confirm("Delete this game?", g->title, GLYPH_A " Delete")) return;
    if (remove(path) == 0 || !app_file_exists(path)) {
        store_remove_installed(&app.store, g->id);
        store_save_installed(&app.store);
        app.rows_dirty = true;
        const char *base = strrchr(path, '/');
        app_status(COL_WARN, "Deleted %s", base ? base + 1 : path);
    } else {
        app_status(COL_ERR, "Couldn't delete the file");
    }
}

/* ------------------------------------------------------------ input */

void scroll_update(Scroll *s, float max) {
    if (!touch.active) {
        if (s->goal >= 0) {
            s->pos += (s->goal - s->pos) * 0.35f;
            if (fabsf(s->goal - s->pos) < 0.5f) { s->pos = s->goal; s->goal = -1; }
        } else if (s->vel != 0) {
            s->pos += s->vel;
            s->vel *= 0.92f;
            if (fabsf(s->vel) < 0.2f) s->vel = 0;
        }
    }
    if (s->pos < 0) { s->pos = 0; s->vel = 0; }
    if (s->pos > max) { s->pos = max; s->vel = 0; }
}

void ensure_visible(Scroll *s, float top, float h, float view_h, float max) {
    float goal = s->goal >= 0 ? s->goal : s->pos;
    if (top < goal) goal = top;
    else if (top + h > goal + view_h) goal = top + h - view_h;
    if (goal < 0) goal = 0;
    if (goal > max) goal = max;
    s->goal = goal;
    s->vel = 0;
}

int app_touch(u32 down, u32 held) {
    int ev = 0;
    touchPosition t;
    hidTouchRead(&t);
    touch.dx = touch.dy = 0;
    if (down & KEY_TOUCH) {
        /* a press and release inside one frame reports (0,0): ignore those */
        if (!(held & KEY_TOUCH) && t.px == 0 && t.py == 0) return 0;
        touch.active = true;
        touch.moved = false;
        touch.x0 = touch.x = t.px;
        touch.y0 = touch.y = t.py;
        ev |= TOUCH_DOWN;
    } else if (touch.active && (held & KEY_TOUCH)) {
        if (abs(t.py - touch.y0) > 6 || abs(t.px - touch.x0) > 6) touch.moved = true;
        if (touch.moved) {
            touch.dx = t.px - touch.x;
            touch.dy = t.py - touch.y;
            ev |= TOUCH_DRAG;
        }
        touch.x = t.px;
        touch.y = t.py;
    }
    /* released (also covers press+release in the same frame) */
    if (touch.active && !(held & KEY_TOUCH)) {
        touch.active = false;
        ev |= TOUCH_UP;
        if (!touch.moved) ev |= TOUCH_TAP;
    }
    return ev;
}

/* ------------------------------------------------------------ shared widgets */

/* chip that wraps to the next line when it would pass max_x */
void app_draw_chip(float *x, float *y, float x0, float max_x, const char *txt, u32 bg, u32 fg) {
    float w = ui_text_width(txt, 0.42f) + 14;
    if (w > max_x - x0) w = max_x - x0;
    if (*x + w > max_x && *x > x0) { *x = x0; *y += 21; }
    ui_rrect(*x, *y, w, 17, 6, bg);
    ui_text_fit(*x + w / 2, *y + 1, 0.42f, fg, 1, txt, w - 10);
    *x += w + 6;
}

void app_draw_state_chips(int gi, float *x, float *y, float x0, float max_x) {
    if (app_has_update(gi)) app_draw_chip(x, y, x0, max_x, "Update available", RGBA(0x5a, 0x3a, 0x12, 0xff), COL_BRAND);
    else if (app_is_installed(gi)) app_draw_chip(x, y, x0, max_x, "Installed", RGBA(0x1d, 0x4d, 0x37, 0xff), COL_OK);
    else app_draw_chip(x, y, x0, max_x, "Not downloaded", COL_PANEL_HI, COL_DIM);
    if (store_is_fav(&app.store, app.cat.games[gi].id))
        app_draw_chip(x, y, x0, max_x, "Favorite", RGBA(0x4d, 0x42, 0x12, 0xff), COL_WARN);
    if (app_is_new(gi)) app_draw_chip(x, y, x0, max_x, "NEW", COL_BRAND, RGBA(0x10, 0x10, 0x16, 0xff));
    if (app_is_custom(gi)) app_draw_chip(x, y, x0, max_x, "Unverified source", COL_PANEL_HI, COL_DIM);
}

void app_draw_art_frame(float x, float y) {
    float fw = ART_BOX_W + 6, fh = ART_BOX_H + 6;
    ui_rrect(x, y, fw, fh, 8, COL_BAR);
    ArtState st = art_state();
    int gi = app_art_game();
    if (!app.store.set.show_art && gi >= 0) { /* Settings "Show art" off: console tag */
        const char *sys = app.cat.games[gi].sys;
        char sh[12];
        app_sys_short(sys, sh, sizeof sh);
        ui_text(x + fw / 2, y + fh / 2 - 16, 1.0f, app_dim_color(app_sys_color(sys), 0.9f), 1, sh);
    } else if (st == ART_READY) {
        int w, h;
        const C2D_Image *im = art_image(&w, &h);
        float s = fminf((float)ART_BOX_W / w, (float)ART_BOX_H / h);
        s = s >= 1.0f ? floorf(s) : s; /* whole-number zoom keeps pixel art crisp */
        float dw = w * s, dh = h * s;
        C2D_DrawImageAt(*im, x + (fw - dw) / 2, y + (fh - dh) / 2, 0.5f, NULL, s, s);
    } else if (st == ART_LOADING) {
        int phase = (int)(osGetTime() / 250 % 4);
        for (int i = 0; i < 3; i++)
            ui_circle(x + fw / 2 - 14 + i * 14, y + fh / 2, 4, i == phase % 3 ? COL_BRAND : COL_FAINT);
    } else {
        ui_text(x + fw / 2, y + fh / 2 - 8, 0.45f, COL_FAINT, 1, app.net ? "No image" : "Offline");
    }
}
