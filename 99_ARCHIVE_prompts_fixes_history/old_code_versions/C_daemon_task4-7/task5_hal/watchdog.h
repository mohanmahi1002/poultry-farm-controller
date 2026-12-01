/* /dev/watchdog (cdns) plus the PL heartbeat toggle. Call wd_kick() only when the control loop is healthy. */
#ifndef HAL_WATCHDOG_H
#define HAL_WATCHDOG_H
#include "io.h"
typedef struct { int fd; int timeout_s; unsigned kicks, toggles; io_t *io; int pl_idx; bool pl_state; } wd_t;
/* path NULL -> /dev/watchdog; path "sim" -> no device, only counters. timeout_s<=0 keeps driver default. */
int wd_open(wd_t *w, const char *path, int timeout_s);
int wd_kick(wd_t *w);
int wd_pl_attach(wd_t *w, io_t *io, const char *channel);
int wd_pl_toggle(wd_t *w);
int wd_close(wd_t *w, bool disarm);     /* disarm=true writes magic 'V' (clean shutdown only) */
#endif
