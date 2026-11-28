#pragma once
#include <stdbool.h>
#include "catalog.h"
#include "store.h"

/* Stable sort of catalog indices. Name: ASCII-lowercased byte order. Dev/date: empty values
   always sort last, in both directions. Equal keys keep their input order. */
void feed_sort(const Catalog *c, int *idx, int n, SortKey key, bool desc);
/* sys NULL = all; search matches title or dev, ASCII case-insensitive (NULL/"" = all);
   src -1 = all. Writes catalog indices (catalog order) into out, returns count. */
int  feed_filter(const Catalog *c, int *out, const char *sys, const char *search, int src);

typedef enum { ROW_FEATURED, ROW_NEW, ROW_ADDED, ROW_FAVORITES, ROW_INSTALLED, ROW_SYSTEM } RowKind;
typedef struct { RowKind kind; const char *sys; char title[40]; int *items; int n; int updates; } FeedRow;
/* Fills rows (each items array malloc'd, max 20 per row except system rows which hold all);
   rows with no items (New, Recently added, Favorites, Installed, Featured) are omitted. Returns row count. */
int  feed_build_home(const Catalog *c, const Store *s, FeedRow *rows, int max_rows);
void feed_free_rows(FeedRow *rows, int n);
