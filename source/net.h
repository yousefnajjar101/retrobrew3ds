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

/* Reusable session for many small downloads (keeps the HTTPS connection
   alive, so the TLS handshake happens once). Not shared between threads. */
void *net_session_new(void);
void net_session_free(void *session);

/* Download url into a malloc'd buffer (caller frees *out). Fails if the
   body is larger than max_bytes. */
NetResult net_fetch_mem(void *session, const char *url, size_t max_bytes,
                        unsigned char **out, size_t *out_len,
                        NetProgressFn progress, void *user,
                        char *err, size_t errlen);
