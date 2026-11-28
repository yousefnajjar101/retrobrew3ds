#pragma once
#include <stdbool.h>

/* Background download queue: one worker thread, one download at a time. */

typedef enum { Q_WAITING, Q_ACTIVE, Q_DONE, Q_FAILED, Q_CANCELLED } QState;
typedef struct {
    char id[128], title[64], url[500], path[256], err[96];
    QState state;
    double now, total;
} QItem;
#define QUEUE_MAX 64

void queue_init(bool have_net);
void queue_stop(void);                     /* cancels the active download, joins the thread;
                                              finished items stay readable (queue_take_finished) */
void queue_exit(void);                     /* queue_stop + forget every item */
/* false if id already waiting/active, another waiting/active item targets the same path,
   the queue is full, or there is no network worker. */
bool queue_add(const char *id, const char *title, const char *url, const char *path);
void queue_cancel(const char *id);
void queue_retry(const char *id);          /* FAILED/CANCELLED -> WAITING */
void queue_clear_finished(void);
int  queue_snapshot(QItem *out, int max);  /* copy under lock, in queue order */
int  queue_active_count(void);             /* waiting + active */
bool queue_is_pending(const char *id);     /* id is waiting or active */
/* Main thread: returns items that finished since the last call (DONE or FAILED), once each.
   Also returns a CANCELLED item whose already-completed file was deleted by the cancel. */
int  queue_take_finished(QItem *out, int max);
