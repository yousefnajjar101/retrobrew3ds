#include "appver.h"

static const char *next_part(const char *p, long *out) {
    long v = 0;
    while (*p >= '0' && *p <= '9') { if (v < 100000000) v = v * 10 + (*p - '0'); p++; }
    *out = v;
    while (*p && *p != '.') p++;   /* skip junk up to the separator */
    if (*p == '.') p++;
    return p;
}

int appver_cmp(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    for (int i = 0; i < 3; i++) {
        long x, y;
        a = next_part(a, &x);
        b = next_part(b, &y);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}
