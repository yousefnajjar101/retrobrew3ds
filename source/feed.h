#pragma once
#include <stdbool.h>
#include "catalog.h"
#include "store.h"

/* Stable sort of catalog indices. Name: ASCII-lowercased byte order. Dev/date: empty values
   always sort last, in both directions. Rating (SORT_RATING): by feed_score; unrated games
   always sort last, in both directions. Equal keys keep their input order. */
void feed_sort(const Catalog *c, int *idx, int n, SortKey key, bool desc);
/* sys NULL = all; search matches title or dev, ASCII case-insensitive (NULL/"" = all);
   src -1 = all. Writes catalog indices (catalog order) into out, returns count. */
int  feed_filter(const Catalog *c, int *out, const char *sys, const char *search, int src);

/* Popular order (what the Home row uses): most ratings first, then higher feed_score; unrated
   last. Stable. */
void feed_sort_popular(const Catalog *c, int *idx, int n);

#define SCORE_C 10.0f
#define GENRE_ROW_MIN 3
/* Mean rating over rated games (0 if none: never divide by it unguarded). */
float feed_mean_rating(const Catalog *c);
/* Weighted score (C*m + r*rc) / (C + rc); only meaningful for rated games. */
float feed_score(const Game *g, float m);
/* New kinds are appended: stored values stay stable. Use int, never RowKind, for "no row". */
typedef enum { ROW_FEATURED, ROW_NEW, ROW_ADDED, ROW_FAVORITES, ROW_INSTALLED, ROW_SYSTEM,
               ROW_TOP, ROW_POPULAR, ROW_GENRE } RowKind;
typedef struct { RowKind kind; const char *sys; int genre; /* GENRE_IDS index for ROW_GENRE, else -1 */ char title[40]; int *items; int n; int updates; } FeedRow;
/* Fills rows (each items array malloc'd, max 20 per row except system and genre rows which hold all);
   rows with no items (New, Recently added, Favorites, Installed, Featured) are omitted. Returns row count. */
int  feed_build_home(const Catalog *c, const Store *s, FeedRow *rows, int max_rows);
/* Full (uncapped) members of a row kind, catalog order; used by Browse. ROW_SYSTEM not handled. */
int  feed_filter_row(const Catalog *c, const Store *s, int *out, int row, int genre);
void feed_free_rows(FeedRow *rows, int n);
