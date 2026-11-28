#pragma once
/* Self-update from the official catalog's "app" block. */
#include <stdbool.h>
#include <stddef.h>

#include "catalog.h"
#include "net.h"

/* a->present && appver_cmp(a->version, APP_VERSION) > 0 */
bool update_available(const AppInfo *a);

/* Blocking (call from a modal flow). fn gets download progress, then install progress.
   .3dsx build (envIsHomebrew()): downloads a->tdsx, then replaces the running file
   (argv0 if it starts with "sdmc:/" and ends with ".3dsx", else "sdmc:/3ds/retrobrew3ds.3dsx").
   CIA build: downloads a->cia to APP_DIR/update.cia and installs it with AM (MEDIATYPE_SD).
   The downloaded file is always removed. Only https:// URLs are accepted. If romfs can't be
   remounted after the .3dsx swap, or the old build can't be put back, it sets app.quit. */
NetResult update_run(const AppInfo *a, const char *argv0, NetProgressFn fn, void *user,
                     char *err, size_t errlen);
