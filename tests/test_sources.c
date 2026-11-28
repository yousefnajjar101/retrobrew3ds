#include "t.h"
#include "sources.h"
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

static void test_parse_approved(void) {
    const char *j = "{\"v\":1,\"sources\":["
        "{\"id\":\"official\",\"name\":\"RetroBrew\",\"url\":\"https://example.com/o.json\",\"by\":\"me\",\"about\":\"main\"},"
        "{\"id\":\"Bad ID!\",\"name\":\"Bad\",\"url\":\"https://example.com/b.json\"},"
        "{\"id\":\"ftp-one\",\"name\":\"Ftp\",\"url\":\"ftp://example.com/f.json\"}]}";
    Source s[MAX_SOURCES];
    int n = sources_parse_approved(j, s, MAX_SOURCES);
    CHECK(n == 1);
    CHECK(s[0].official);
    CHECK(strcmp(s[0].id, "official") == 0);
    CHECK(!s[0].custom);
    CHECK(sources_parse_approved("{", s, MAX_SOURCES) == 0);
}

static void test_url_scheme_any_case(void) {
    const char *j = "{\"v\":1,\"sources\":["
        "{\"id\":\"official\",\"name\":\"RetroBrew\",\"url\":\"HTTPS://example.com/o.json\"}]}";
    Source s[MAX_SOURCES];
    CHECK(sources_parse_approved(j, s, MAX_SOURCES) == 1);
    CHECK(strcmp(s[0].url, "https://example.com/o.json") == 0);
    Store st; memset(&st, 0, sizeof st);
    CustomSrc cs; memset(&cs, 0, sizeof cs);
    strcpy(cs.id, "c-12345678"); strcpy(cs.name, "Mine"); strcpy(cs.url, "Http://example.com/m.json");
    st.cus = &cs; st.n_cus = 1;
    Source out[MAX_SOURCES];
    CHECK(sources_active(s, 1, &st, out, MAX_SOURCES) == 2);
    CHECK(strcmp(out[1].url, "http://example.com/m.json") == 0);
}

static void test_active_respects_disabled_and_custom(void) {
    Source ap[2]; memset(ap, 0, sizeof ap);
    strcpy(ap[0].id, "official"); strcpy(ap[0].name, "Official"); strcpy(ap[0].url, "https://example.com/o.json"); ap[0].official = true;
    strcpy(ap[1].id, "nes-club"); strcpy(ap[1].name, "NES Club"); strcpy(ap[1].url, "https://example.com/n.json");
    Store st; memset(&st, 0, sizeof st);
    CustomSrc cs; memset(&cs, 0, sizeof cs);
    strcpy(cs.id, "c-12345678"); strcpy(cs.name, "Mine"); strcpy(cs.url, "https://example.com/m.json");
    st.cus = &cs; st.n_cus = 1;
    strcpy(st.set.disabled[0], "nes-club"); st.set.n_disabled = 1;
    Source out[MAX_SOURCES];
    int n = sources_active(ap, 2, &st, out, MAX_SOURCES);
    CHECK(n == 2);
    CHECK(strcmp(out[0].id, "official") == 0 && !out[0].custom);
    CHECK(strcmp(out[1].id, "c-12345678") == 0 && out[1].custom);
    strcpy(st.set.disabled[1], "official"); st.set.n_disabled = 2;
    n = sources_active(ap, 2, &st, out, MAX_SOURCES);
    CHECK(n == 2 && strcmp(out[0].id, "official") == 0);
}

static void test_active_drops_bad_custom(void) {
    Source ap[1]; memset(ap, 0, sizeof ap);
    strcpy(ap[0].id, "official"); strcpy(ap[0].name, "Official"); strcpy(ap[0].url, "https://example.com/o.json"); ap[0].official = true;
    CustomSrc cs[4]; memset(cs, 0, sizeof cs);
    strcpy(cs[0].id, "official"); strcpy(cs[0].name, "Dup"); strcpy(cs[0].url, "https://example.com/1.json");
    strcpy(cs[1].id, "../x"); strcpy(cs[1].name, "Trav"); strcpy(cs[1].url, "https://example.com/2.json");
    strcpy(cs[2].id, "c-aaaaaaaa"); strcpy(cs[2].name, "Ok"); strcpy(cs[2].url, "https://example.com/3.json");
    strcpy(cs[3].id, "c-aaaaaaaa"); strcpy(cs[3].name, "Same"); strcpy(cs[3].url, "https://example.com/4.json");
    Store st; memset(&st, 0, sizeof st);
    st.cus = cs; st.n_cus = 4;
    Source out[MAX_SOURCES];
    int n = sources_active(ap, 1, &st, out, MAX_SOURCES);
    CHECK(n == 2);
    CHECK(strcmp(out[0].id, "official") == 0 && !out[0].custom);
    CHECK(strcmp(out[1].id, "c-aaaaaaaa") == 0 && out[1].custom);
    strcpy(cs[2].url, "ftp://example.com/3.json");
    cs[3].id[0] = 0;
    n = sources_active(ap, 1, &st, out, MAX_SOURCES);
    CHECK(n == 1);
}

static void test_custom_id_stable(void) {
    char a[32], b[32], c[32], e[32];
    sources_custom_id("https://example.com/a.json", a);
    sources_custom_id("https://example.com/a.json", b);
    sources_custom_id("https://example.com/b.json", c);
    CHECK(strcmp(a, b) == 0);
    CHECK(strcmp(a, c) != 0);
    CHECK(strlen(a) == 10 && a[0] == 'c' && a[1] == '-');
    for (int i = 2; i < 10; i++) CHECK((a[i] >= '0' && a[i] <= '9') || (a[i] >= 'a' && a[i] <= 'f'));
    sources_custom_id("", e);
    CHECK(strcmp(e, "c-811c9dc5") == 0); /* FNV-1a offset basis */
}

static void test_load_all_skips_missing_and_bad(void) {
    mkdir("build", 0777); mkdir("build/srcs", 0777);
    FILE *in = fopen("data/official.json", "rb");
    FILE *o = fopen("build/srcs/one.json", "wb");
    CHECK(in && o);
    if (in && o) { char buf[4096]; size_t k; while ((k = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, k, o); }
    if (in) fclose(in);
    if (o) fclose(o);
    remove("build/srcs/two.json");
    o = fopen("build/srcs/three.json", "wb");
    if (o) { fputs("{", o); fclose(o); }
    Source s[3]; memset(s, 0, sizeof s);
    strcpy(s[0].id, "one"); strcpy(s[1].id, "two"); strcpy(s[2].id, "three");
    Catalog c; memset(&c, 0, sizeof c);
    int n = sources_load_all(&c, s, 3, "build/srcs");
    CHECK(n == 1);
    CHECK(c.count > 0);
    for (int i = 0; i < c.count; i++) CHECK(c.games[i].src == 0);
    if (c.count > 0) CHECK(strncmp(c.games[0].id, "one/", 4) == 0);
    Source bad; memset(&bad, 0, sizeof bad);
    strcpy(bad.id, "../one");
    Catalog cb; memset(&cb, 0, sizeof cb);
    CHECK(sources_load_all(&cb, &bad, 1, "build/srcs/x") == 0);
    CHECK(sources_load_all(&cb, s, 1, NULL) == 0);
    catalog_free(&cb);
    s[0].official = true;
    Catalog c2; memset(&c2, 0, sizeof c2);
    CHECK(sources_load_all(&c2, s, 3, "build/srcs") == 1);
    if (c2.count > 0) CHECK(strncmp(c2.games[0].id, "one/", 4) != 0);
    catalog_free(&c); catalog_free(&c2);
}

int main(void) {
    RUN(test_url_scheme_any_case);
    RUN(test_parse_approved);
    RUN(test_active_respects_disabled_and_custom);
    RUN(test_active_drops_bad_custom);
    RUN(test_custom_id_stable);
    RUN(test_load_all_skips_missing_and_bad);
    T_MAIN_END("test_sources");
}
