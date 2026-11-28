#include "t.h"
#include "catalog.h"
#include <string.h>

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
        CHECK(strlen(c.games[1].date) == 16);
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
    T_MAIN_END("test_catalog");
}
