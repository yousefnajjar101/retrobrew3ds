#include "t.h"
#include "feed.h"
#include "appver.h"
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_appver(void) {
    CHECK(appver_cmp("2.0.0", "1.10.0") > 0);
    CHECK(appver_cmp("1.2", "1.2.0") == 0);
    CHECK(appver_cmp("1.9.9", "1.10") < 0);
    CHECK(appver_cmp("", "0.0.1") < 0);
    CHECK(appver_cmp(NULL, "0.0.1") < 0);
    CHECK(appver_cmp("v2.0", "2.0.0") == 0);
    CHECK(appver_cmp("V1.5", "1.10") < 0);
    CHECK(appver_cmp("2.0.0-beta", "2.0.0") == 0);
}

static Game mk(const char *id, const char *title, const char *dev, const char *sys,
               const char *date, const char *added, bool ft, int src) {
    Game g; memset(&g, 0, sizeof g);
    g.id = (char *)id; g.title = (char *)title; g.dev = (char *)dev; g.sys = (char *)sys;
    g.date = (char *)date; g.added = (char *)added; g.featured = ft; g.src = src;
    g.url = (char *)"http://u/a";
    return g;
}

static void test_sort_handles_empty_and_utf8(void) {
    Game gs[3] = {
        mk("z", "Zed", "", "gb", "2026-01-01", "", false, 0),
        mk("e", "\xc3\xa9" "clair", "b", "gb", "", "", false, 0),
        mk("a", "alpha", "a", "gb", "2026-03-01", "", false, 0),
    };
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 3;
    int idx[3] = {0, 1, 2};
    feed_sort(&c, idx, 3, SORT_NAME, false);
    CHECK(idx[0] == 2 && idx[1] == 0 && idx[2] == 1);
    feed_sort(&c, idx, 3, SORT_NAME, true);
    CHECK(idx[0] == 1 && idx[1] == 0 && idx[2] == 2);
    int i2[3] = {0, 1, 2};
    feed_sort(&c, i2, 3, SORT_DEV, false);
    CHECK(i2[0] == 2 && i2[1] == 1 && i2[2] == 0);
    int i3[3] = {0, 1, 2};
    feed_sort(&c, i3, 3, SORT_DATE, true);
    CHECK(i3[0] == 2 && i3[1] == 0 && i3[2] == 1);
    /* stability */
    Game eq[4] = {
        mk("1", "same", "d", "gb", "x", "", false, 0), mk("2", "same", "d", "gb", "x", "", false, 0),
        mk("3", "same", "d", "gb", "x", "", false, 0), mk("4", "same", "d", "gb", "x", "", false, 0),
    };
    Catalog ce; memset(&ce, 0, sizeof ce); ce.games = eq; ce.count = 4;
    int ie[4] = {0, 1, 2, 3};
    feed_sort(&ce, ie, 4, SORT_NAME, false);
    CHECK(ie[0] == 0 && ie[1] == 1 && ie[2] == 2 && ie[3] == 3);
    feed_sort(&ce, ie, 4, SORT_NAME, true);
    CHECK(ie[0] == 0 && ie[1] == 1 && ie[2] == 2 && ie[3] == 3);
}

static void test_filter(void) {
    Game gs[3] = {
        mk("a", "alpha", "x", "gb", "", "", false, 0),
        mk("b", "beta", "ALPine", "gb", "", "", false, 1),
        mk("c", "alpha2", "x", "nes", "", "", false, 1),
    };
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 3;
    int out[3];
    int n = feed_filter(&c, out, "gb", "ALP", 0);
    CHECK(n == 1 && out[0] == 0);
    n = feed_filter(&c, out, "gb", "ALP", -1);
    CHECK(n == 2 && out[0] == 0 && out[1] == 1);   /* dev match too */
    n = feed_filter(&c, out, NULL, NULL, 1);
    CHECK(n == 2 && out[0] == 1 && out[1] == 2);
    n = feed_filter(&c, out, NULL, "", -1);
    CHECK(n == 3);
}

static void test_home_rows(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed-%d", (int)getpid());
    mkdir("build", 0755); mkdir(dir, 0755);
    const char *names[] = {"installed.json", "favorites.json", "settings.json", "custom_sources.json"};
    for (int i = 0; i < 4; i++) { char p[200]; snprintf(p, sizeof p, "%s/%s", dir, names[i]); remove(p); }

    Game gs[4] = {
        mk("a", "A", "d", "gb", "2026-01-01", "2026-02-01", true, 0),
        mk("b", "B", "d", "gb", "2026-02-01", "2026-01-01", true, 0),
        mk("c", "C", "d", "nes", "2026-03-01", "2026-03-01", false, 0),
        mk("d", "D", "d", "nes", "", "", false, 0),
    };
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 4;
    Store s; store_init(&s, dir);
    FeedRow rows[24];
    int n = feed_build_home(&c, &s, rows, 24);
    CHECK(n >= 4);
    CHECK(rows[0].kind == ROW_FEATURED && strcmp(rows[0].title, "Featured") == 0);
    CHECK(rows[0].n == 2 && rows[0].items[0] == 1 && rows[0].items[1] == 0);
    CHECK(rows[1].kind == ROW_NEW && strcmp(rows[1].title, "New") == 0);
    CHECK(rows[1].n == 3 && rows[1].items[0] == 2);        /* d has no date */
    CHECK(rows[2].kind == ROW_ADDED && strcmp(rows[2].title, "Recently added") == 0);
    CHECK(rows[2].n == 3 && rows[2].items[0] == 2 && rows[2].items[1] == 0);
    CHECK(rows[3].kind == ROW_SYSTEM);                     /* no favs, no installed */
    feed_free_rows(rows, n);

    store_toggle_fav(&s, "a");
    store_set_installed(&s, "c", "http://u/old", "sdmc:/roms/nes/c.nes", "2026-11-27");
    n = feed_build_home(&c, &s, rows, 24);
    CHECK(rows[3].kind == ROW_FAVORITES && strcmp(rows[3].title, "Your favorites") == 0 && rows[3].n == 1);
    CHECK(rows[4].kind == ROW_INSTALLED && strcmp(rows[4].title, "Installed") == 0);
    CHECK(rows[4].n == 1 && rows[4].updates == 1);
    CHECK(rows[3].updates == 0);
    CHECK(rows[5].kind == ROW_SYSTEM && strcmp(rows[5].sys, "gb") == 0 && rows[5].n == 2);
    CHECK(strcmp(rows[5].title, system_find("gb")->name) == 0);
    int sysrows = 0, nes = 0;
    for (int i = 5; i < n; i++) { sysrows++; if (strcmp(rows[i].sys, "nes") == 0) nes = rows[i].n; }
    CHECK(sysrows == 2 && nes == 2);
    feed_free_rows(rows, n);

    /* no featured games: row omitted */
    gs[0].featured = gs[1].featured = false;
    n = feed_build_home(&c, &s, rows, 24);
    CHECK(rows[0].kind == ROW_NEW);
    feed_free_rows(rows, n);
    store_free(&s);
}

static void test_empty_rows_and_caps(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed2-%d", (int)getpid());
    mkdir("build", 0755); mkdir(dir, 0755);
    const char *names[] = {"installed.json", "favorites.json", "settings.json", "custom_sources.json"};
    for (int i = 0; i < 4; i++) { char p[200]; snprintf(p, sizeof p, "%s/%s", dir, names[i]); remove(p); }
    Store s; store_init(&s, dir);

    /* no dates, no added: New and Recently added omitted */
    Game one[1] = { mk("a", "A", "d", "gb", "", "", false, 0) };
    Catalog c1; memset(&c1, 0, sizeof c1); c1.games = one; c1.count = 1;
    FeedRow rows[24];
    int n = feed_build_home(&c1, &s, rows, 24);
    CHECK(n == 1 && rows[0].kind == ROW_SYSTEM);
    feed_free_rows(rows, n);

    /* 25 featured games: Featured capped at 20; max_rows honoured */
    Game many[25];
    for (int i = 0; i < 25; i++) many[i] = mk("g", "G", "d", "gb", "2026-01-01", "2026-01-01", true, 0);
    Catalog c; memset(&c, 0, sizeof c); c.games = many; c.count = 25;
    n = feed_build_home(&c, &s, rows, 24);
    CHECK(rows[0].kind == ROW_FEATURED && rows[0].n == 20);
    CHECK(rows[n - 1].kind == ROW_SYSTEM && rows[n - 1].n == 25);
    feed_free_rows(rows, n);
    n = feed_build_home(&c, &s, rows, 2);
    CHECK(n == 2);
    feed_free_rows(rows, n);
    store_free(&s);
}

int main(void) {
    RUN(test_empty_rows_and_caps);
    RUN(test_appver);
    RUN(test_sort_handles_empty_and_utf8);
    RUN(test_filter);
    RUN(test_home_rows);
    T_MAIN_END("test_feed");
}
