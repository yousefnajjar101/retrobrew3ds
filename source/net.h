#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { NET_OK = 0, NET_FAIL, NET_CANCELLED } NetResult;

/* Called during a download. Return false to cancel. */
typedef bool (*NetProgressFn)(double now, double total, void *user);

bool net_init(void);
void net_exit(void);

/* Download url to path (written to path.part first, then renamed). */
NetResult net_download(const char *url, const char *path,
                       NetProgressFn progress, void *user,
                       char *err, size_t errlen);
