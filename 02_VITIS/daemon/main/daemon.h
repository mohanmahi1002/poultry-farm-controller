#ifndef DAEMON_H
#define DAEMON_H
#include <signal.h>
#include <stdio.h>
#include "daemon_api.h"
#include "hal_glue.h"
#include "status.h"
#include "cmdq.h"
#include "settings.h"
#include "state_store.h"
#define DAEMON_VERSION "0.1.0"
#define DAEMON_LATE_MS 2000u
#define DAEMON_HTTP_POLL_MS 10        /* max sleep in daemon_run while an HTTP server exists (Fix 4) */
extern uint32_t (*daemon_mono_ms)(void);                 /* default CLOCK_MONOTONIC in ms */
extern volatile sig_atomic_t daemon_sig_term, daemon_sig_hup, daemon_sig_usr1;
daemon_t *daemon_create(const daemon_cfg_t *cfg, char *err, size_t en);   /* full startup order, no HTTP */
int  daemon_step(daemon_t *d, uint32_t now_ms);           /* runs one tick if due; 1 = ran, 0 = not due */
int  daemon_poll_signals(daemon_t *d);                    /* 1 = stop requested */
int  daemon_run(daemon_t *d, http_server_t *h);           /* loop until SIGTERM/SIGINT */
void daemon_shutdown(daemon_t *d);                        /* clean: state, outputs safe, wd disarm, log close */
void daemon_destroy(daemon_t *d);
int  daemon_reload_settings(daemon_t *d);                 /* 0 applied, <0 kept old */
void daemon_dump_status(daemon_t *d);
const daemon_status_t *daemon_status(const daemon_t *d);
hal_glue_t *daemon_glue(daemon_t *d);                     /* tests */
int  daemon_selftest(const daemon_cfg_t *cfg, FILE *out); /* 0 PASS */
#endif
