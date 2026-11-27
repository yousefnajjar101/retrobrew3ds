/*
 * RetroBrew 3DS - a homebrew store for free retro homebrew games.
 * Browse Homebrew Hub (Game Boy / Color / Advance) plus curated sources,
 * download straight to sdmc:/roms/<system>/ and play in mGBA / RetroArch.
 */
#include <3ds.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "catalog.h"
#include "net.h"

#define APP_VERSION "1.0.0"
#ifndef CATALOG_URL
#define CATALOG_URL "https://raw.githubusercontent.com/YOUR_GITHUB_NAME/retrobrew3ds/main/catalog/catalog.json"
#endif

#define APP_DIR      "sdmc:/3ds/RetroBrew"
#define CACHE_PATH   APP_DIR "/catalog.json"
#define URL_OVERRIDE APP_DIR "/catalog_url.txt"
#define ROM_ROOT     "sdmc:/roms"

#define TOP_W 50
#define BOT_W 40
#define LIST_ROWS 25

/* ANSI colours understood by the libctru console */
#define C_RESET  "\x1b[0m"
#define C_TITLE  "\x1b[36;1m"
#define C_SEL    "\x1b[47;30m"
#define C_DIM    "\x1b[37;2m"
#define C_OK     "\x1b[32;1m"
#define C_WARN   "\x1b[33;1m"
#define C_ERR    "\x1b[31;1m"

static PrintConsole top, bot;
static Catalog cat;

typedef enum { SCR_MENU, SCR_LIST } Screen;

/* menu entries: index -1 = "All games", otherwise index into SYSTEMS */
static int menu_items[32];
static int menu_count = 0;
static int menu_sel = 0;

static int *view = NULL;   /* indices into cat.games after filtering */
static int view_count = 0;
static int list_sel = 0, list_top = 0;
static const char *cur_sys = NULL; /* NULL = all */
static char search[64] = "";
static char status[96] = "";

/* ------------------------------------------------------------ helpers */

static void frame(void) {
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

static void mkdirs(const char *path) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 6; *p; p++) { /* skip "sdmc:/" */
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

static bool file_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static void rom_path(const Game *g, char *out, size_t n) {
    snprintf(out, n, ROM_ROOT "/%s/%s", g->sys, g->file);
}

static bool ci_contains(const char *hay, const char *needle) {
    if (!needle[0]) return true;
    size_t nl = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

/* print s cut/padded to exactly w columns */
static void put_fixed(const char *s, int w) {
    int len = (int)strlen(s);
    if (len > w) printf("%.*s~", w - 1, s);
    else printf("%s%*s", s, w - len, "");
}

/* word-wrap s at width w, at most max_lines lines; returns lines used */
static int put_wrapped(const char *s, int w, int max_lines) {
    int lines = 0;
    while (*s && lines < max_lines) {
        int len = (int)strlen(s);
        int take = len <= w ? len : w;
        if (len > w) {
            int cut = take;
            while (cut > 0 && s[cut] != ' ') cut--;
            if (cut > w / 3) take = cut;
        }
        printf("%.*s\n", take, s);
        s += take;
        while (*s == ' ') s++;
        lines++;
    }
    return lines;
}

static const char *sys_name(const char *id) {
    const SystemInfo *s = system_find(id);
    return s ? s->name : id;
}

/* ------------------------------------------------------------ catalog */

static void get_catalog_url(char *out, size_t n) {
    snprintf(out, n, "%s", CATALOG_URL);
    FILE *f = fopen(URL_OVERRIDE, "r");
    if (!f) return;
    char line[400];
    if (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n ")] = 0;
        if (strncmp(line, "http", 4) == 0) snprintf(out, n, "%s", line);
    }
    fclose(f);
}

static void build_menu(void) {
    menu_count = 0;
    menu_items[menu_count++] = -1;
    for (int i = 0; i < SYSTEM_COUNT && menu_count < 32; i++)
        if (catalog_count_sys(&cat, SYSTEMS[i].id) > 0) menu_items[menu_count++] = i;
    if (menu_sel >= menu_count) menu_sel = 0;
}

static void build_view(void) {
    free(view);
    view = (int *)malloc(sizeof(int) * (cat.count ? cat.count : 1));
    view_count = 0;
    for (int i = 0; i < cat.count; i++) {
        Game *g = &cat.games[i];
        if (cur_sys && strcmp(g->sys, cur_sys) != 0) continue;
        if (search[0] && !ci_contains(g->title, search) && !ci_contains(g->dev, search))
            continue;
        view[view_count++] = i;
    }
    list_sel = list_top = 0;
}

static bool load_best_catalog(void) {
    catalog_free(&cat);
    if (catalog_load(&cat, CACHE_PATH)) return true;
    return catalog_load(&cat, "romfs:/catalog.json"); /* copy bundled at build time */
}

/* ------------------------------------------------------------ progress */

typedef struct { const char *label; u64 last_draw; } Prog;

static bool on_progress(double now, double total, void *user) {
    Prog *p = (Prog *)user;
    if (!aptMainLoop()) return false;
    hidScanInput();
    if (hidKeysDown() & KEY_B) return false;

    u64 t = osGetTime();
    if (t - p->last_draw < 100) return true; /* redraw ~10x per second */
    p->last_draw = t;

    consoleSelect(&bot);
    printf("\x1b[12;1H");
    put_fixed(p->label, BOT_W - 1);
    printf("\n\n");
    int bar = 32;
    int fill = total > 0 ? (int)(bar * now / total) : 0;
    if (fill > bar) fill = bar;
    printf(" [" C_OK);
    for (int i = 0; i < bar; i++) putchar(i < fill ? '#' : '.');
    printf(C_RESET "]\n\n");
    if (total > 0) printf("  %.0f / %.0f KB  (%d%%)     \n", now / 1024, total / 1024,
                          (int)(100 * now / total));
    else printf("  %.0f KB                          \n", now / 1024);
    printf("\n  " C_DIM "B = cancel" C_RESET);
    frame();
    return true;
}

static void progress_screen(const char *title) {
    consoleSelect(&bot);
    consoleClear();
    printf("\n" C_TITLE " %s" C_RESET "\n", title);
}

static void refresh_catalog(void) {
    char url[400], err[128];
    get_catalog_url(url, sizeof url);
    progress_screen("Updating game list...");
    Prog p = { "Downloading catalog", 0 };
    mkdirs(APP_DIR);
    NetResult r = net_download(url, CACHE_PATH, on_progress, &p, err, sizeof err);
    if (r == NET_OK && load_best_catalog())
        snprintf(status, sizeof status, C_OK "Game list updated (%d games)" C_RESET, cat.count);
    else if (r == NET_CANCELLED)
        snprintf(status, sizeof status, C_WARN "Update cancelled" C_RESET);
    else {
        load_best_catalog();
        snprintf(status, sizeof status, C_ERR "Update failed: %.60s" C_RESET, err);
    }
    build_menu();
    build_view();
}

static void download_game(const Game *g) {
    char dir[128], path[256], err[128];
    snprintf(dir, sizeof dir, ROM_ROOT "/%s", g->sys);
    mkdirs(dir);
    rom_path(g, path, sizeof path);
    progress_screen("Downloading game...");
    Prog p = { g->title, 0 };
    NetResult r = net_download(g->url, path, on_progress, &p, err, sizeof err);
    if (r == NET_OK)
        snprintf(status, sizeof status, C_OK "Saved to roms/%s/" C_RESET, g->sys);
    else if (r == NET_CANCELLED)
        snprintf(status, sizeof status, C_WARN "Download cancelled" C_RESET);
    else
        snprintf(status, sizeof status, C_ERR "Failed: %.60s" C_RESET, err);
}

static void delete_game(const Game *g) {
    char path[256];
    rom_path(g, path, sizeof path);
    if (remove(path) == 0) snprintf(status, sizeof status, C_WARN "Deleted %s" C_RESET, g->file);
    else snprintf(status, sizeof status, C_ERR "Couldn't delete file" C_RESET);
}

/* ------------------------------------------------------------ drawing */

static void draw_menu(void) {
    consoleSelect(&top);
    consoleClear();
    printf(C_TITLE " RetroBrew 3DS" C_RESET C_DIM "  v" APP_VERSION " - free homebrew games\n" C_RESET);
    printf(C_DIM "%.*s" C_RESET "\n", TOP_W - 1, "--------------------------------------------------");
    printf("\n Pick a console:\n\n");
    for (int i = 0; i < menu_count; i++) {
        int si = menu_items[i];
        const char *name = si < 0 ? "All games" : SYSTEMS[si].name;
        int n = catalog_count_sys(&cat, si < 0 ? NULL : SYSTEMS[si].id);
        char line[64];
        snprintf(line, sizeof line, "  %-28s %5d games", name, n);
        if (i == menu_sel) { printf(C_SEL); put_fixed(line, TOP_W - 2); printf(C_RESET "\n"); }
        else printf("%s\n", line);
    }
    printf("\x1b[29;1H" C_DIM " Catalog: %s  |  %d games total" C_RESET,
           cat.updated[0] ? cat.updated : "built-in", cat.count);

    consoleSelect(&bot);
    consoleClear();
    printf("\n" C_TITLE " Welcome!" C_RESET "\n\n");
    printf(" Every game here is free homebrew,\n made by indie developers and shared\n"
           " with permission.\n\n");
    int si = menu_items[menu_sel];
    if (si >= 0) printf(" Plays in:\n " C_OK "%s" C_RESET "\n\n", SYSTEMS[si].player);
    printf(" Games save to: " C_WARN "sd:/roms/<console>/" C_RESET "\n");
    printf("\x1b[22;1H %s\n", status);
    printf("\x1b[25;1H" C_DIM " A  open        X  update game list\n"
           " Y  search      START  exit" C_RESET);
}

static void draw_list(void) {
    consoleSelect(&top);
    consoleClear();
    char head[80];
    snprintf(head, sizeof head, " %s (%d)", cur_sys ? sys_name(cur_sys) : "All games", view_count);
    printf(C_TITLE);
    put_fixed(head, search[0] ? 30 : TOP_W - 1);
    printf(C_RESET);
    if (search[0]) printf(C_WARN " \"%.15s\"" C_RESET, search);
    printf("\n" C_DIM "%.*s" C_RESET "\n", TOP_W - 1, "--------------------------------------------------");

    if (view_count == 0) printf("\n  No games found.  Press B to go back.\n");

    for (int r = 0; r < LIST_ROWS && list_top + r < view_count; r++) {
        int idx = list_top + r;
        Game *g = &cat.games[view[idx]];
        char path[256];
        rom_path(g, path, sizeof path);
        bool have = file_exists(path);
        char line[96];
        snprintf(line, sizeof line, "%c %-4s %s", have ? '*' : ' ', g->sys, g->title);
        if (idx == list_sel) { printf(C_SEL); put_fixed(line, TOP_W - 1); printf(C_RESET "\n"); }
        else if (have) { printf(C_OK); put_fixed(line, TOP_W - 1); printf(C_RESET "\n"); }
        else { put_fixed(line, TOP_W - 1); printf("\n"); }
    }
    printf("\x1b[29;1H" C_DIM " %d/%d   * = on your SD card" C_RESET,
           view_count ? list_sel + 1 : 0, view_count);

    consoleSelect(&bot);
    consoleClear();
    if (view_count > 0) {
        Game *g = &cat.games[view[list_sel]];
        char path[256];
        rom_path(g, path, sizeof path);
        bool have = file_exists(path);
        printf(C_TITLE);
        int used = put_wrapped(g->title, BOT_W - 1, 2);
        printf(C_RESET);
        printf(C_DIM "by " C_RESET "%.36s\n", g->dev);
        printf(C_DIM "%s" C_RESET "%s%s%s%s\n", sys_name(g->sys),
               g->date[0] ? "  " : "", g->date,
               g->license[0] ? "  " : "", g->license);
        printf("%s\n", have ? C_OK "Installed" C_RESET : C_DIM "Not downloaded" C_RESET);
        used += 4;
        printf("\n");
        put_wrapped(g->desc[0] ? g->desc : "(no description)", BOT_W - 1, 18 - used);
        const SystemInfo *s = system_find(g->sys);
        printf("\x1b[19;1H" C_DIM "Plays in: " C_RESET "%.30s\n", s ? s->player : "?");
        printf("\x1b[21;1H%s", status);
        printf("\x1b[24;1H" C_DIM " A  %s   Y  search\n",
               have ? "re-download" : "download   ");
        printf(" X  delete        L/R  page\n B  back          START  exit" C_RESET);
    } else {
        printf("\x1b[21;1H%s", status);
        printf("\x1b[24;1H" C_DIM " Y  search   B  back" C_RESET);
    }
}

static void do_search(void) {
    SwkbdState kb;
    char buf[64];
    snprintf(buf, sizeof buf, "%s", search);
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, sizeof buf - 1);
    swkbdSetHintText(&kb, "Search by game or developer");
    swkbdSetInitialText(&kb, buf);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Clear", false);
    SwkbdButton b = swkbdInputText(&kb, buf, sizeof buf);
    if (b == SWKBD_BUTTON_CONFIRM) snprintf(search, sizeof search, "%s", buf);
    else if (b == SWKBD_BUTTON_LEFT) search[0] = 0;
    else return;
    build_view();
}

static bool confirm(const char *question) {
    consoleSelect(&bot);
    printf("\x1b[21;1H%*s\x1b[21;1H" C_WARN "%s" C_RESET, BOT_W - 1, "", question);
    printf("\x1b[24;1H%*s\n%*s\n%*s", BOT_W - 1, "", BOT_W - 1, "", BOT_W - 1, "");
    printf("\x1b[24;1H" C_DIM " A  yes          B  no" C_RESET);
    frame();
    while (aptMainLoop()) {
        hidScanInput();
        u32 k = hidKeysDown();
        if (k & KEY_A) return true;
        if (k & KEY_B) return false;
        frame();
    }
    return false;
}

/* ------------------------------------------------------------ main */

int main(void) {
    gfxInitDefault();
    romfsInit();
    consoleInit(GFX_TOP, &top);
    consoleInit(GFX_BOTTOM, &bot);
    hidSetRepeatParameters(18, 5);

    bool net = net_init();
    mkdirs(APP_DIR);
    mkdirs(ROM_ROOT);
    load_best_catalog();
    if (net) refresh_catalog(); /* B skips; falls back to cached/built-in list */
    else snprintf(status, sizeof status, C_ERR "No network - using saved list" C_RESET);
    build_menu();
    build_view();

    Screen scr = SCR_MENU;
    bool dirty = true;

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 rep = hidKeysDownRepeat();

        if (down & KEY_START) break;

        if (scr == SCR_MENU) {
            if (rep & KEY_DOWN) { menu_sel = (menu_sel + 1) % menu_count; dirty = true; }
            if (rep & KEY_UP)   { menu_sel = (menu_sel + menu_count - 1) % menu_count; dirty = true; }
            if (down & KEY_A) {
                int si = menu_items[menu_sel];
                cur_sys = si < 0 ? NULL : SYSTEMS[si].id;
                status[0] = 0;
                build_view();
                scr = SCR_LIST;
                dirty = true;
            }
            if (down & KEY_Y) { cur_sys = NULL; do_search(); scr = SCR_LIST; dirty = true; }
            if ((down & KEY_X) && net) { refresh_catalog(); dirty = true; }
        } else {
            int old = list_sel;
            if (rep & KEY_DOWN) list_sel++;
            if (rep & KEY_UP) list_sel--;
            if (rep & (KEY_R | KEY_RIGHT)) list_sel += LIST_ROWS;
            if (rep & (KEY_L | KEY_LEFT)) list_sel -= LIST_ROWS;
            if (list_sel >= view_count) list_sel = view_count - 1;
            if (list_sel < 0) list_sel = 0;
            if (list_sel < list_top) list_top = list_sel;
            if (list_sel >= list_top + LIST_ROWS) list_top = list_sel - LIST_ROWS + 1;
            if (list_sel != old) { status[0] = 0; dirty = true; }

            if (down & KEY_B) { scr = SCR_MENU; search[0] = 0; status[0] = 0; dirty = true; }
            if (down & KEY_Y) { do_search(); dirty = true; }
            if ((down & KEY_A) && view_count > 0) {
                if (!net) snprintf(status, sizeof status, C_ERR "No network connection" C_RESET);
                else download_game(&cat.games[view[list_sel]]);
                dirty = true;
            }
            if ((down & KEY_X) && view_count > 0) {
                Game *g = &cat.games[view[list_sel]];
                char path[256];
                rom_path(g, path, sizeof path);
                if (file_exists(path)) {
                    if (confirm("Delete this game from SD?")) delete_game(g);
                    else status[0] = 0;
                    dirty = true;
                }
            }
        }

        if (dirty) {
            if (scr == SCR_MENU) draw_menu(); else draw_list();
            dirty = false;
        }
        frame();
    }

    free(view);
    catalog_free(&cat);
    if (net) net_exit();
    romfsExit();
    gfxExit();
    return 0;
}
