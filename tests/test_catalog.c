#include "t.h"
#include "catalog.h"
#include <string.h>

static const Game *find(const Catalog *c, const char *id) {
    for (int i = 0; i < c->count; i++)
        if (strcmp(c->games[i].id, id) == 0) return &c->games[i];
    return NULL;
}

static void test_official_reads_new_fields(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/official.json"));
    CHECK(c.count == 2);
    CHECK(c.games[0].featured);
    CHECK(strcmp(c.games[0].added, "2026-11-01") == 0);
    CHECK(!c.games[1].featured);
    CHECK(strcmp(c.games[1].added, "") == 0);
    CHECK(c.games[0].src == 0);
    CHECK(strcmp(c.games[0].id, "star-hopper") == 0);
    CHECK(c.app.present);
    CHECK(strcmp(c.app.version, "2.0.0") == 0);
    CHECK(strcmp(c.app.cia, "https://x/c.cia") == 0);
    CHECK(strcmp(c.app.tdsx, "https://x/r.3dsx") == 0);
    CHECK(strcmp(c.app.notes, "n") == 0);
    CHECK(strcmp(c.updated, "2026-11-01") == 0);
    catalog_free(&c);
}

static void test_untrusted_ignores_ft_and_app(void) {
    Catalog c = {0};
    int n = catalog_append_file(&c, "data/official.json", 3, "c-1", false);
    CHECK(n == 2);
    CHECK(c.count == 2);
    CHECK(!c.games[0].featured);
    CHECK(!c.app.present);
    CHECK(strcmp(c.games[0].id, "c-1/star-hopper") == 0);
    CHECK(c.games[0].src == 3);
    CHECK(c.games[1].src == 3);
    catalog_free(&c);
}

static void test_untrusted_rejects_bad_entries(void) {
    Catalog c = {0};
    int n = catalog_append_file(&c, "data/evil.json", 2, "evil", false);
    CHECK(n == 1);
    CHECK(c.count == 1);
    if (c.count == 1) {
        CHECK(strcmp(c.games[0].id, "evil/ok") == 0);
        CHECK(strcmp(c.games[0].title, "Good Game") == 0);
    }
    catalog_free(&c);
}

static void test_trusted_long_title_truncated_on_utf8_boundary(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/trusted_long.json"));
    CHECK(c.count == 1);
    if (c.count == 1) {
        size_t len = strlen(c.games[0].title);
        CHECK(len <= 60);
        CHECK(len == 59); /* 'a' + 29 two-byte chars; byte 60 would split one */
        CHECK(((unsigned char)c.games[0].title[len - 1] & 0xC0) == 0x80); /* ends on a continuation byte: whole char kept */
        CHECK(strncmp(c.games[0].title, "a\xC3\xA9", 3) == 0);
    }
    catalog_free(&c);
}

static void test_untrusted_long_but_not_absurd_title_truncated(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/trusted_long.json", 1, "u", false) == 1);
    if (c.count == 1) CHECK(strlen(c.games[0].title) == 59);
    catalog_free(&c);
}

static void test_append_keeps_existing(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/official.json"));
    CHECK(catalog_append_file(&c, "data/untrusted.json", 1, "c-1", false) == 1);
    CHECK(c.count == 3);
    if (c.count == 3) {
        CHECK(strcmp(c.games[0].id, "star-hopper") == 0);
        CHECK(strcmp(c.games[1].id, "moon-maze") == 0);
        CHECK(strcmp(c.games[2].id, "c-1/cave-run") == 0);
        CHECK(c.games[2].src == 1);
        CHECK(!c.games[2].featured);
    }
    CHECK(c.app.present); /* official app info survives an untrusted append */
    catalog_free(&c);
}

static void test_bad_json_returns_minus_one(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/official.json"));
    CHECK(catalog_append_file(&c, "data/bad.json", 1, "b", false) == -1);
    CHECK(catalog_append_file(&c, "data/does-not-exist.json", 1, "b", false) == -1);
    CHECK(c.count == 2);
    CHECK(strcmp(c.games[0].id, "star-hopper") == 0);
    catalog_free(&c);
}

static void test_safe_filename(void) {
    CHECK(catalog_safe_filename("a-b_c.gb", "gb"));
    CHECK(!catalog_safe_filename("a.gba", "gb"));
    CHECK(!catalog_safe_filename("a b.gb", "gb"));
    CHECK(!catalog_safe_filename("", "gb"));
    CHECK(catalog_safe_filename("A.GBC", "gb"));      /* extension match is case-insensitive */
    CHECK(catalog_safe_filename("x.bin", "md"));
    CHECK(!catalog_safe_filename("x.gb", "psx"));     /* unknown system */
    CHECK(!catalog_safe_filename("noext", "gb"));
    CHECK(!catalog_safe_filename("../x.gb", "gb"));
    CHECK(!catalog_safe_filename(".x.gb", "gb"));     /* no leading dot */
    CHECK(!catalog_safe_filename(".gb", "gb"));
}

static void test_untrusted_hardening(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/hardening.json", 1, "h", false) == 2);
    CHECK(c.count == 2);
    if (c.count == 2) {
        /* bad ids ('/', newline, space), 501-byte url, 65-byte file and 241-byte title are rejected */
        CHECK(strcmp(c.games[0].id, "h/t240") == 0);
        CHECK(strlen(c.games[0].title) == 60);
        CHECK(strcmp(c.games[1].id, "h/kind40") == 0);
        CHECK(strlen(c.games[1].kind) == 16);
        CHECK(strcmp(c.games[1].date, "") == 0); /* not a valid YYYY-MM-DD: dropped */
    }
    catalog_free(&c);
}

static void test_untrusted_needs_src_id(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/untrusted.json", 1, "", false) == -1);
    CHECK(catalog_append_file(&c, "data/untrusted.json", 1, NULL, false) == -1);
    CHECK(c.count == 0);
    catalog_free(&c);
}

static void test_custom_ok_fixture(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/custom_ok.json", 1, "c-test0001", false) == 3);
    CHECK(c.count == 3);
    CHECK(strcmp(c.games[0].id, "c-test0001/t-a26-berta-and-butterflies") == 0);
    CHECK(c.games[0].src == 1);
    catalog_free(&c);
}

static void test_untrusted_dates_dups_scheme(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/untrusted_fields.json", 1, "u", false) == 3);
    CHECK(c.count == 3);
    if (c.count == 3) {
        CHECK(strcmp(c.games[0].id, "u/dated") == 0);
        CHECK(strcmp(c.games[0].title, "Dated") == 0);     /* first of two "dated" wins */
        CHECK(strcmp(c.games[0].date, "2024-02-29") == 0); /* leap day kept */
        CHECK(strcmp(c.games[0].added, "") == 0);          /* "a" is official-only */
        CHECK(strcmp(c.games[0].url, "https://x/a.gb") == 0); /* scheme lower-cased */
        CHECK(strcmp(c.games[0].art, "http://x/a.png") == 0);
        CHECK(strcmp(c.games[1].id, "u/baddate") == 0 && strcmp(c.games[1].date, "") == 0);
        CHECK(strcmp(c.games[2].id, "u/baddate2") == 0 && strcmp(c.games[2].date, "") == 0);
    }
    catalog_free(&c);
    /* trusted: duplicates skipped too, "a" kept */
    CHECK(catalog_append_file(&c, "data/untrusted_fields.json", 0, "official", true) == 4);
    if (c.count == 4) {
        CHECK(strcmp(c.games[0].added, "2026-11-01") == 0);
        CHECK(strcmp(c.games[0].title, "Dated") == 0);
        CHECK(strcmp(c.games[3].id, "dotfile") == 0);
    }
    catalog_free(&c);
}

static void test_url_scheme(void) {
    char a[] = "HTTP://Example.com/X", b[] = "hTtPs://e/Y", d[] = "ftp://x", e[] = "http:/x";
    CHECK(catalog_url_scheme(a) && strcmp(a, "http://Example.com/X") == 0);
    CHECK(catalog_url_scheme(b) && strcmp(b, "https://e/Y") == 0);
    CHECK(!catalog_url_scheme(d) && !catalog_url_scheme(e));
}

static void test_rating_parse(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/rated.json"));
    const Game *a = find(&c, "rated-a");       /* "r":4.7,"rc":23,"g":["rpg","adventure","zzz"] */
    CHECK(a->rating > 4.69f && a->rating < 4.71f && a->rating_count == 23 && game_is_rated(a));
    CHECK(a->genres == ((1u << genre_find("rpg")) | (1u << genre_find("adventure"))));
    const Game *b = find(&c, "few-votes");     /* "r":5,"rc":2 */
    CHECK(!game_is_rated(b) && b->rating_count == 2);
    const Game *n = find(&c, "no-rating");     /* no r/rc/g */
    CHECK(n->rating < 0 && n->rating_count == 0 && n->genres == 0);
    CHECK(genre_find("music") == GENRE_COUNT - 1 && genre_find("zzz") == -1 && genre_find(NULL) == -1);
    CHECK(strcmp(GENRE_NAMES[genre_find("rpg")], "RPG") == 0);
    catalog_free(&c);
}

static void test_rating_bad_values(void) {
    Catalog c = {0};
    CHECK(catalog_load(&c, "data/rated.json"));
    CHECK(find(&c, "bad-str")->rating < 0);
    CHECK(find(&c, "bad-big")->rating < 0);
    CHECK(find(&c, "bad-neg")->rating < 0);
    CHECK(find(&c, "frac-rc")->rating < 0 && find(&c, "frac-rc")->rating_count == 0);
    CHECK(find(&c, "only-r")->rating < 0);
    CHECK(find(&c, "bad-g1")->genres == 0 && find(&c, "bad-g2")->genres == 0);
    CHECK(c.count == 10); /* bad values never drop a game */
    catalog_free(&c);
}

static void test_untrusted_ratings_ignored(void) {
    Catalog c = {0};
    CHECK(catalog_append_file(&c, "data/untrusted_rated.json", 1, "cus", false) == 1);
    CHECK(c.games[0].rating < 0 && c.games[0].rating_count == 0);
    CHECK(__builtin_popcount(c.games[0].genres) == 4 && !(c.games[0].genres & (1u << genre_find("puzzle"))));
    catalog_free(&c);
}

int main(void) {
    RUN(test_official_reads_new_fields);
    RUN(test_untrusted_ignores_ft_and_app);
    RUN(test_untrusted_rejects_bad_entries);
    RUN(test_trusted_long_title_truncated_on_utf8_boundary);
    RUN(test_untrusted_long_but_not_absurd_title_truncated);
    RUN(test_append_keeps_existing);
    RUN(test_bad_json_returns_minus_one);
    RUN(test_safe_filename);
    RUN(test_untrusted_hardening);
    RUN(test_untrusted_needs_src_id);
    RUN(test_custom_ok_fixture);
    RUN(test_untrusted_dates_dups_scheme);
    RUN(test_url_scheme);
    RUN(test_rating_parse);
    RUN(test_rating_bad_values);
    RUN(test_untrusted_ratings_ignored);
    T_MAIN_END("test_catalog");
}
