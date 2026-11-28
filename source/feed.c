#include "feed.h"
#include <stdlib.h>
#include <string.h>

#define ROW_CAP 20

typedef enum { K_NAME, K_DEV, K_DATE, K_ADDED } Key;

static int lc(int ch) { return (ch >= 'A' && ch <= 'Z') ? ch + 32 : ch; }

static int cmp_ci(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = lc((unsigned char)*a), y = lc((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

static bool contains_ci(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (!nl) return true;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] && lc((unsigned char)hay[i]) == lc((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static const char *nz(const char *s) { return s ? s : ""; }

/* <0 if a goes before b. */
static int game_cmp(const Game *a, const Game *b, Key key, bool desc) {
    const char *x, *y;
    bool empty_last = true;
    switch (key) {
    case K_DEV:   x = nz(a->dev);   y = nz(b->dev);   break;
    case K_DATE:  x = nz(a->date);  y = nz(b->date);  break;
    case K_ADDED: x = nz(a->added); y = nz(b->added); break;
    default:      x = nz(a->title); y = nz(b->title); empty_last = false; break;
    }
    if (empty_last) {
        if (!*x && *y) return 1;
        if (*x && !*y) return -1;
    }
    int r = (key == K_DATE || key == K_ADDED) ? strcmp(x, y) : cmp_ci(x, y);
    return desc ? -r : r;
}

static void merge_sort(const Catalog *c, int *idx, int *tmp, int n, Key key, bool desc) {
    if (n < 2) return;
    int h = n / 2;
    merge_sort(c, idx, tmp, h, key, desc);
    merge_sort(c, idx + h, tmp, n - h, key, desc);
    int i = 0, j = h, k = 0;
    while (i < h && j < n) {
        /* take from the right only if strictly before: keeps it stable */
        if (game_cmp(&c->games[idx[j]], &c->games[idx[i]], key, desc) < 0) tmp[k++] = idx[j++];
        else tmp[k++] = idx[i++];
    }
    while (i < h) tmp[k++] = idx[i++];
    while (j < n) tmp[k++] = idx[j++];
    memcpy(idx, tmp, (size_t)n * sizeof *idx);
}

static void sort_by(const Catalog *c, int *idx, int n, Key key, bool desc) {
    if (n < 2) return;
    int *tmp = malloc((size_t)n * sizeof *tmp);
    if (!tmp) return;
    merge_sort(c, idx, tmp, n, key, desc);
    free(tmp);
}

void feed_sort(const Catalog *c, int *idx, int n, SortKey key, bool desc) {
    sort_by(c, idx, n, key == SORT_DEV ? K_DEV : key == SORT_DATE ? K_DATE : K_NAME, desc);
}

int feed_filter(const Catalog *c, int *out, const char *sys, const char *search, int src) {
    int n = 0;
    for (int i = 0; i < c->count; i++) {
        const Game *g = &c->games[i];
        if (sys && strcmp(nz(g->sys), sys) != 0) continue;
        if (src >= 0 && g->src != src) continue;
        if (search && *search && !contains_ci(nz(g->title), search) && !contains_ci(nz(g->dev), search)) continue;
        out[n++] = i;
    }
    return n;
}

static void add_row(FeedRow *rows, int *n, int max_rows, RowKind kind, const char *sys,
                    const char *title, const int *src, int count, int cap, int updates) {
    if (*n >= max_rows) return;
    if (cap >= 0 && count > cap) count = cap;
    FeedRow *r = &rows[*n];
    memset(r, 0, sizeof *r);
    r->items = malloc((size_t)(count ? count : 1) * sizeof *r->items);
    if (!r->items) return;
    if (count) memcpy(r->items, src, (size_t)count * sizeof *src);
    r->kind = kind; r->sys = sys; r->n = count; r->updates = updates;
    strncpy(r->title, title, sizeof r->title - 1);
    (*n)++;
}

int feed_build_home(const Catalog *c, const Store *s, FeedRow *rows, int max_rows) {
    int n = 0, m;
    int cnt = c->count;
    int *buf = calloc((size_t)(cnt ? cnt : 1), sizeof *buf);
    if (!buf) return 0;

    /* Featured: newest date first */
    m = 0;
    for (int i = 0; i < cnt; i++) if (c->games[i].featured) buf[m++] = i;
    if (m) {
        sort_by(c, buf, m, K_DATE, true);
        add_row(rows, &n, max_rows, ROW_FEATURED, NULL, "Featured", buf, m, ROW_CAP, 0);
    }

    /* New: by release date, games without a date excluded */
    m = 0;
    for (int i = 0; i < cnt; i++) if (*nz(c->games[i].date)) buf[m++] = i;
    sort_by(c, buf, m, K_DATE, true);
    if (m) add_row(rows, &n, max_rows, ROW_NEW, NULL, "New", buf, m, ROW_CAP, 0);

    /* Recently added: by the added date, games without one excluded */
    m = 0;
    for (int i = 0; i < cnt; i++) if (*nz(c->games[i].added)) buf[m++] = i;
    sort_by(c, buf, m, K_ADDED, true);
    if (m) add_row(rows, &n, max_rows, ROW_ADDED, NULL, "Recently added", buf, m, ROW_CAP, 0);

    /* Favorites */
    m = 0;
    for (int i = 0; i < cnt; i++) if (store_is_fav(s, c->games[i].id)) buf[m++] = i;
    if (m) add_row(rows, &n, max_rows, ROW_FAVORITES, NULL, "Your favorites", buf, m, ROW_CAP, 0);

    /* Installed (updates counts all installed games, not just the capped ones) */
    m = 0;
    int updates = 0;
    for (int i = 0; i < cnt; i++)
        if (store_installed(s, c->games[i].id)) {
            buf[m++] = i;
            if (store_update_available(s, &c->games[i])) updates++;
        }
    if (m) add_row(rows, &n, max_rows, ROW_INSTALLED, NULL, "Installed", buf, m, ROW_CAP, updates);

    /* One row per system that has games */
    for (int si = 0; si < SYSTEM_COUNT; si++) {
        m = 0;
        for (int i = 0; i < cnt; i++)
            if (strcmp(nz(c->games[i].sys), SYSTEMS[si].id) == 0) buf[m++] = i;
        if (m) add_row(rows, &n, max_rows, ROW_SYSTEM, SYSTEMS[si].id, SYSTEMS[si].name, buf, m, -1, 0);
    }
    free(buf);
    return n;
}

void feed_free_rows(FeedRow *rows, int n) {
    for (int i = 0; i < n; i++) { free(rows[i].items); rows[i].items = NULL; rows[i].n = 0; }
}
