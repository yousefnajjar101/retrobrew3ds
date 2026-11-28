#pragma once
#include <stdbool.h>
#include "catalog.h"
#include "store.h"

typedef struct { char id[32], name[64], url[400], by[64], about[160]; bool custom; bool official; } Source;
#define MAX_SOURCES 48

/* Parses {"v":1,"sources":[...]}; skips entries without id/name/http(s) url or with id not [a-z0-9-]{1,31};
   first entry with id "official" gets official=true. Returns count. */
int  sources_parse_approved(const char *json, Source *out, int max);
/* Approved (minus disabled) followed by the store's custom sources. Official is always included, first. */
int  sources_active(const Source *approved, int n_approved, const Store *s, Source *out, int max);
void sources_custom_id(const char *url, char out[32]); /* "c-" + 8 lowercase hex of FNV-1a(url) */
/* For each source i: catalog_append_file(c, "<cache_dir>/<id>.json", i, id, official).
   Missing or unparsable files are skipped. Returns sources loaded. */
int  sources_load_all(Catalog *c, const Source *src, int n, const char *cache_dir);
