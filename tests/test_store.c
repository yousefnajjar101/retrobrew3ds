#include "t.h"
#include "store.h"
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static char dir[128];

static void fresh_dir(void) {
    snprintf(dir, sizeof dir, "build/tmp-%d", (int)getpid());
    mkdir("build", 0755);
    mkdir(dir, 0755);
    const char *names[] = {"installed.json", "favorites.json", "settings.json", "custom_sources.json"};
    for (int i = 0; i < 4; i++) {
        char p[200]; snprintf(p, sizeof p, "%s/%s", dir, names[i]); remove(p);
    }
}

static void write_file(const char *name, const char *txt) {
    char p[200]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb"); fputs(txt, f); fclose(f);
}

static void check_defaults(const Store *s) {
    CHECK(s->set.view == VIEW_GRID);
    CHECK(s->set.sort == SORT_NAME);
    CHECK(strcmp(s->set.rom_root, "sdmc:/roms") == 0);
    CHECK(s->set.show_art);
    CHECK(s->set.auto_update);
    CHECK(s->n_inst == 0 && s->n_fav == 0 && s->n_cus == 0 && s->set.n_disabled == 0);
}

static void test_defaults(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    check_defaults(&s);
    store_free(&s);
}

static void test_roundtrip(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    store_set_installed(&s, "c-1a2b3c4d/g", "http://u/g.gb", "sdmc:/roms/gb/g.gb", "2026-11-27");
    store_toggle_fav(&s, "c-1a2b3c4d/g");
    store_toggle_fav(&s, "other");
    s.set.view = VIEW_LIST; s.set.sort = SORT_DATE; s.set.desc = true;
    strcpy(s.set.rom_root, "sdmc:/games"); s.set.show_art = false; s.set.auto_update = false;
    store_set_src_enabled(&s, "c-1", false);
    CHECK(store_add_custom(&s, "c-1", "My Src", "http://x/cat.json"));
    CHECK(store_save_installed(&s) && store_save_favorites(&s) && store_save_settings(&s) && store_save_custom(&s));
    CHECK(store_save_installed(&s)); /* overwriting an existing file works */
    store_free(&s);

    store_init(&s, dir);
    const InstRec *r = store_installed(&s, "c-1a2b3c4d/g");
    CHECK(r != NULL);
    if (r) {
        CHECK(strcmp(r->url, "http://u/g.gb") == 0);
        CHECK(strcmp(r->path, "sdmc:/roms/gb/g.gb") == 0);
        CHECK(strcmp(r->date, "2026-11-27") == 0);
    }
    CHECK(store_is_fav(&s, "c-1a2b3c4d/g") && store_is_fav(&s, "other") && !store_is_fav(&s, "nope"));
    CHECK(s.set.view == VIEW_LIST && s.set.sort == SORT_DATE && s.set.desc);
    CHECK(strcmp(s.set.rom_root, "sdmc:/games") == 0);
    CHECK(!s.set.show_art && !s.set.auto_update);
    CHECK(!store_src_enabled(&s, "c-1") && store_src_enabled(&s, "c-2"));
    CHECK(s.n_cus == 1);
    if (s.n_cus == 1) {
        CHECK(strcmp(s.cus[0].id, "c-1") == 0);
        CHECK(strcmp(s.cus[0].name, "My Src") == 0);
        CHECK(strcmp(s.cus[0].url, "http://x/cat.json") == 0);
    }
    store_toggle_fav(&s, "other");
    CHECK(!store_is_fav(&s, "other"));
    store_set_src_enabled(&s, "c-1", true);
    CHECK(store_src_enabled(&s, "c-1"));
    store_remove_installed(&s, "c-1a2b3c4d/g");
    CHECK(store_installed(&s, "c-1a2b3c4d/g") == NULL);
    store_remove_custom(&s, "c-1");
    CHECK(s.n_cus == 0);
    store_free(&s);
}

static Game mk(const char *id, const char *sys, const char *file, const char *url) {
    Game g; memset(&g, 0, sizeof g);
    g.id = (char *)id; g.sys = (char *)sys; g.file = (char *)file; g.url = (char *)url;
    return g;
}

static void test_update_available(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    store_set_installed(&s, "x", "u1", "sdmc:/roms/gb/x.gb", "d");
    Game a = mk("x", "gb", "x.gb", "u1"), b = mk("x", "gb", "x.gb", "u2"), c = mk("y", "gb", "y.gb", "u2");
    CHECK(!store_update_available(&s, &a));
    CHECK(store_update_available(&s, &b));
    CHECK(!store_update_available(&s, &c));
    store_free(&s);
}

static bool fake_exists(const char *p) { return strcmp(p, "sdmc:/roms/gb/a.gb") == 0; }

static void test_migrate_existing_files(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game gs[2] = { mk("a", "gb", "a.gb", "http://u/a"), mk("b", "gb", "b.gb", "http://u/b") };
    Catalog c = {0}; c.games = gs; c.count = 2;
    CHECK(store_migrate(&s, &c, fake_exists, "2026-11-27") == 1);
    CHECK(store_installed(&s, "a") && strcmp(store_installed(&s, "a")->url, "http://u/a") == 0);
    CHECK(store_installed(&s, "b") == NULL);
    CHECK(!store_update_available(&s, &gs[0]));
    CHECK(store_migrate(&s, &c, fake_exists, "2026-11-27") == 0);
    store_free(&s);
}

static void test_installed_path_survives_root_change(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game g = mk("a", "gb", "a.gb", "u");
    char p[300]; store_rom_path(&s, &g, NULL, p, sizeof p);
    store_set_installed(&s, "a", "u", p, "d");
    strcpy(s.set.rom_root, "sdmc:/games");
    CHECK(strncmp(store_installed(&s, "a")->path, "sdmc:/roms/", 11) == 0);
    store_free(&s);
}

static void test_unique_path_on_collision(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    store_set_installed(&s, "id1", "u", "sdmc:/roms/gb/a.gb", "d");
    Game g2 = mk("id2", "gb", "a.gb", "u"), g1 = mk("id1", "gb", "a.gb", "u");
    char p[300];
    store_rom_path(&s, &g2, NULL, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a-2.gb") == 0);
    store_rom_path(&s, &g1, NULL, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a.gb") == 0);
    store_set_installed(&s, "id2", "u", "sdmc:/roms/gb/a-2.gb", "d");
    Game g3 = mk("id3", "gb", "a.gb", "u");
    store_rom_path(&s, &g3, NULL, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a-3.gb") == 0);
    store_free(&s);
}

static void test_corrupt_files_fall_back_to_defaults(void) {
    fresh_dir();
    write_file("installed.json", "not json");
    write_file("favorites.json", "not json");
    write_file("settings.json", "not json");
    write_file("custom_sources.json", "not json");
    Store s; store_init(&s, dir);
    check_defaults(&s);
    store_free(&s);
    write_file("installed.json", "[1,2]");
    write_file("favorites.json", "{\"a\":1}");
    write_file("settings.json", "[]");
    write_file("custom_sources.json", "[1,{\"id\":3}]");
    store_init(&s, dir);
    check_defaults(&s);
    store_free(&s);
}

static void test_custom_limits(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    CHECK(store_add_custom(&s, "c-1", "n", "u"));
    CHECK(!store_add_custom(&s, "c-1", "n", "u"));
    for (int i = 2; i <= 16; i++) {
        char id[16]; snprintf(id, sizeof id, "c-%d", i);
        CHECK(store_add_custom(&s, id, "n", "u"));
    }
    CHECK(!store_add_custom(&s, "c-17", "n", "u"));
    CHECK(s.n_cus == 16);
    store_free(&s);
}

static bool all_exist(const char *p) { (void)p; return true; }

static void test_migrate_skips_collisions_and_empty(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game gs[4] = { mk("a1", "gb", "a.gb", "u1"), mk("a2", "gb", "a.gb", "u2"),
                   mk("e1", "", "e.gb", "u3"), mk("e2", "gb", "", "u4") };
    Catalog c = {0}; c.games = gs; c.count = 4;
    CHECK(store_migrate(&s, &c, all_exist, "d") == 1);
    CHECK(store_installed(&s, "a1") != NULL);
    CHECK(store_installed(&s, "a2") == NULL);
    store_free(&s);
}

static void test_rom_path_reuses_recorded(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game g = mk("a", "gb", "a.gb", "u");
    store_set_installed(&s, "a", "u", "sdmc:/roms/gb/a-2.gb", "d");
    strcpy(s.set.rom_root, "sdmc:/games");
    char p[300]; store_rom_path(&s, &g, NULL, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a-2.gb") == 0);
    store_free(&s);
}

static void test_path_collision_case_insensitive(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    store_set_installed(&s, "id1", "u", "sdmc:/roms/gb/Game.gb", "d");
    Game g = mk("id2", "gb", "game.gb", "u");
    char p[300]; store_rom_path(&s, &g, NULL, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/game-2.gb") == 0);
    store_free(&s);
}

static void test_migrate_official_only(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game gs[2] = { mk("c-1/a", "gb", "a.gb", "http://c/a"), mk("b", "gb", "b.gb", "http://u/b") };
    gs[0].src = 2; /* a custom source claiming the user's file */
    Catalog c = {0}; c.games = gs; c.count = 2;
    CHECK(store_migrate(&s, &c, all_exist, "d") == 1);
    CHECK(store_installed(&s, "c-1/a") == NULL);
    CHECK(store_installed(&s, "b") != NULL);
    store_free(&s);
}

static bool a_and_a2_exist(const char *p) {
    return strcmp(p, "sdmc:/roms/gb/a.gb") == 0 || strcmp(p, "sdmc:/roms/gb/a-2.gb") == 0;
}

static void test_rom_path_avoids_unrecorded_files(void) {
    fresh_dir();
    Store s; store_init(&s, dir);
    Game g = mk("c-1/a", "gb", "a.gb", "u");
    char p[300];
    store_rom_path(&s, &g, a_and_a2_exist, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a-3.gb") == 0);
    store_rom_path(&s, &g, fake_exists, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a-2.gb") == 0);
    /* once recorded, the game keeps (and may overwrite) its own file */
    store_set_installed(&s, "c-1/a", "u", "sdmc:/roms/gb/a.gb", "d");
    store_rom_path(&s, &g, all_exist, p, sizeof p);
    CHECK(strcmp(p, "sdmc:/roms/gb/a.gb") == 0);
    store_free(&s);
}

static void test_settings_sort_rating(void) {
    fresh_dir();
    Store s;
    write_file("settings.json", "{\"sort\":3}");
    store_init(&s, dir); CHECK(s.set.sort == SORT_RATING); store_free(&s);
    write_file("settings.json", "{\"sort\":9}");
    store_init(&s, dir); CHECK(s.set.sort == SORT_NAME); store_free(&s);
}

int main(void) {
    RUN(test_defaults);
    RUN(test_roundtrip);
    RUN(test_update_available);
    RUN(test_migrate_existing_files);
    RUN(test_installed_path_survives_root_change);
    RUN(test_unique_path_on_collision);
    RUN(test_corrupt_files_fall_back_to_defaults);
    RUN(test_custom_limits);
    RUN(test_migrate_skips_collisions_and_empty);
    RUN(test_rom_path_reuses_recorded);
    RUN(test_path_collision_case_insensitive);
    RUN(test_migrate_official_only);
    RUN(test_rom_path_avoids_unrecorded_files);
    RUN(test_settings_sort_rating);
    T_MAIN_END("test_store");
}
