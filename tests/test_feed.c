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

static void rate(Game *g, float r, int rc) { g->rating = r; g->rating_count = rc; }
static void clean_dir(const char *dir) {
    mkdir("build", 0755); mkdir(dir, 0755);
    const char *names[] = {"installed.json", "favorites.json", "settings.json", "custom_sources.json"};
    for (int i = 0; i < 4; i++) { char p[200]; snprintf(p, sizeof p, "%s/%s", dir, names[i]); remove(p); }
}

static void test_score_and_top_rated(void) {
    /* rated: A 5.0x5, B 4.9x200, E 3.0x50; unrated: C 4.9x2, D none */
    Game gs[5] = {
        mk("a", "A", "d", "gb", "", "", false, 0), mk("b", "B", "d", "gb", "", "", false, 0),
        mk("c", "C", "d", "gb", "", "", false, 0), mk("d", "D", "d", "gb", "", "", false, 0),
        mk("e", "E", "d", "gb", "", "", false, 0),
    };
    rate(&gs[0], 5.0f, 5); rate(&gs[1], 4.9f, 200); rate(&gs[2], 4.9f, 2);
    rate(&gs[3], -1.0f, 0); rate(&gs[4], 3.0f, 50);
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 5;
    float m = feed_mean_rating(&c);
    CHECK(m > 4.29f && m < 4.31f);
    CHECK(feed_score(&gs[1], m) > feed_score(&gs[0], m)); /* many votes beat few */
    int idx[5] = {0, 1, 2, 3, 4};
    feed_sort(&c, idx, 5, SORT_RATING, true);
    CHECK(idx[0] == 1 && idx[1] == 0 && idx[2] == 4);
    CHECK(idx[3] == 2 && idx[4] == 3);           /* unrated last, input order kept */
    int i2[5] = {0, 1, 2, 3, 4};
    feed_sort(&c, i2, 5, SORT_RATING, false);
    CHECK(i2[0] == 4 && i2[1] == 0 && i2[2] == 1);
    CHECK(i2[3] == 2 && i2[4] == 3);             /* still unrated last when ascending */
}

static void test_home_rows_with_ratings_and_genres(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed3-%d", (int)getpid());
    clean_dir(dir);
    Store s; store_init(&s, dir);
    /* 0 featured; 1-4 rpg (1,2 rated); 5-6 puzzle */
    Game gs[7] = {
        mk("f", "F", "d", "gb", "", "", true, 0),
        mk("r1", "Rpg1", "d", "gb", "", "", false, 0), mk("r2", "Rpg2", "d", "gb", "", "", false, 0),
        mk("r3", "Rpg3", "d", "gb", "", "", false, 0), mk("r4", "Rpg4", "d", "gb", "", "", false, 0),
        mk("p1", "Puz1", "d", "gb", "", "", false, 0), mk("p2", "Puz2", "d", "gb", "", "", false, 0),
    };
    int rpg = genre_find("rpg"), puz = genre_find("puzzle");
    for (int i = 1; i <= 4; i++) gs[i].genres = (uint16_t)(1u << rpg);
    gs[5].genres = gs[6].genres = (uint16_t)(1u << puz);
    for (int i = 0; i < 7; i++) rate(&gs[i], -1.0f, 0);
    rate(&gs[1], 4.5f, 10); rate(&gs[2], 3.5f, 50);
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 7;
    FeedRow rows[32];
    int n = feed_build_home(&c, &s, rows, 32);
    CHECK(rows[0].kind == ROW_FEATURED && rows[1].kind == ROW_TOP && rows[2].kind == ROW_POPULAR);
    CHECK(strcmp(rows[1].title, "Top rated") == 0 && strcmp(rows[2].title, "Popular") == 0);
    CHECK(rows[1].n == 2 && rows[1].items[0] == 1);   /* higher score first */
    CHECK(rows[2].n == 2 && rows[2].items[0] == 2 && rows[2].items[1] == 1); /* more votes first */
    CHECK(rows[0].genre == -1 && rows[1].genre == -1);
    CHECK(rows[n - 1].kind == ROW_GENRE && rows[n - 1].genre == rpg && rows[n - 1].n == 4);
    CHECK(strcmp(rows[n - 1].title, "RPG") == 0);
    CHECK(rows[n - 1].items[0] == 1 && rows[n - 1].items[3] == 4);
    int genre_rows = 0;
    for (int i = 0; i < n; i++) if (rows[i].kind == ROW_GENRE) genre_rows++;
    CHECK(genre_rows == 1);                           /* puzzle has only 2 games */
    feed_free_rows(rows, n);
    store_free(&s);
}

static void test_no_rated_games(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed4-%d", (int)getpid());
    clean_dir(dir);
    Store s; store_init(&s, dir);
    Game gs[3] = {
        mk("a", "A", "d", "gb", "2026-01-01", "", false, 0), mk("b", "B", "d", "gb", "", "", false, 0),
        mk("c", "C", "d", "gb", "", "", false, 0),
    };
    for (int i = 0; i < 3; i++) rate(&gs[i], -1.0f, 0);
    rate(&gs[1], 4.0f, 3); /* below RATED_MIN */
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 3;
    CHECK(feed_mean_rating(&c) == 0.0f);
    int idx[3] = {0, 1, 2};
    feed_sort(&c, idx, 3, SORT_RATING, true);
    CHECK(idx[0] == 0 && idx[1] == 1 && idx[2] == 2);
    FeedRow rows[32];
    int n = feed_build_home(&c, &s, rows, 32);
    for (int i = 0; i < n; i++) CHECK(rows[i].kind != ROW_TOP && rows[i].kind != ROW_POPULAR);
    feed_free_rows(rows, n);
    store_free(&s);
}

static void test_top_popular_cap_and_genre_boundary(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed5-%d", (int)getpid());
    clean_dir(dir);
    Store s; store_init(&s, dir);
    enum { N = 25 };
    Game gs[N + 3];
    int puz = genre_find("puzzle"), rpg = genre_find("rpg");
    for (int i = 0; i < N; i++) { gs[i] = mk("g", "G", "d", "gb", "", "", false, 0); rate(&gs[i], 4.0f, 5 + i); }
    for (int i = N; i < N + 3; i++) { gs[i] = mk("p", "P", "d", "gb", "", "", false, 0); rate(&gs[i], -1.0f, 0); }
    for (int i = N; i < N + 3; i++) gs[i].genres = (uint16_t)(1u << puz);   /* exactly 3: row exists */
    for (int i = 0; i < 2; i++) gs[i].genres = (uint16_t)(1u << rpg);       /* 2: no row */
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = N + 3;
    FeedRow rows[32];
    int n = feed_build_home(&c, &s, rows, 32);
    int top = -1, pop = -1, grows = 0, puz_n = 0;
    for (int i = 0; i < n; i++) {
        if (rows[i].kind == ROW_TOP) top = rows[i].n;
        if (rows[i].kind == ROW_POPULAR) pop = rows[i].n;
        if (rows[i].kind == ROW_GENRE) { grows++; if (rows[i].genre == puz) puz_n = rows[i].n; }
    }
    CHECK(top == 20 && pop == 20);
    CHECK(grows == 1 && puz_n == 3);
    feed_free_rows(rows, n);
    store_free(&s);
}

static void test_filter_row_uncapped(void) {
    char dir[128];
    snprintf(dir, sizeof dir, "build/tmp-feed5-%d", (int)getpid());
    clean_dir(dir);
    Store s; store_init(&s, dir);
    Game gs[30];
    int rpg = genre_find("rpg");
    for (int i = 0; i < 30; i++) {
        gs[i] = mk("g", "G", "d", "gb", i < 2 ? "" : "2026-01-01", i < 3 ? "" : "2026-01-01", i == 5, 0);
        rate(&gs[i], 4.0f, 10);
        if (i % 3 == 0) gs[i].genres = (uint16_t)(1u << rpg);
    }
    gs[4].added = (char *)"2000-01-01";
    Catalog c; memset(&c, 0, sizeof c); c.games = gs; c.count = 30;
    int out[30];
    CHECK(feed_filter_row(&c, &s, out, ROW_TOP, -1) == 30);
    CHECK(feed_filter_row(&c, &s, out, ROW_POPULAR, -1) == 30);
    CHECK(feed_filter_row(&c, &s, out, ROW_GENRE, rpg) == 10);
    CHECK(out[0] == 0 && out[1] == 3 && out[9] == 27);
    CHECK(feed_filter_row(&c, &s, out, ROW_GENRE, genre_find("music")) == 0);
    CHECK(feed_filter_row(&c, &s, out, ROW_FEATURED, -1) == 1 && out[0] == 5);
    CHECK(feed_filter_row(&c, &s, out, ROW_NEW, -1) == 28);
    CHECK(feed_filter_row(&c, &s, out, ROW_ADDED, -1) == 26);  /* not 3 empty, not 2000-01-01 */
    CHECK(feed_filter_row(&c, &s, out, ROW_FAVORITES, -1) == 0);
    CHECK(feed_filter_row(&c, &s, out, ROW_INSTALLED, -1) == 0);
    rate(&gs[7], -1.0f, 0);
    CHECK(feed_filter_row(&c, &s, out, ROW_TOP, -1) == 29);
    store_free(&s);
}

int main(void) {
    RUN(test_empty_rows_and_caps);
    RUN(test_appver);
    RUN(test_sort_handles_empty_and_utf8);
    RUN(test_filter);
    RUN(test_home_rows);
    RUN(test_score_and_top_rated);
    RUN(test_home_rows_with_ratings_and_genres);
    RUN(test_no_rated_games);
    RUN(test_top_popular_cap_and_genre_boundary);
    RUN(test_filter_row_uncapped);
    T_MAIN_END("test_feed");
}
