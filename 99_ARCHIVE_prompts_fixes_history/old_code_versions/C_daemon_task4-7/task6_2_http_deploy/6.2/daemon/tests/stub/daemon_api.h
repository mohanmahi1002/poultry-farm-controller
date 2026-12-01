/*
 * tests/stub/daemon_api.h
 *
 * ASSUMPTION: the real daemon/main/daemon_api.h from Task 6.1 was NOT provided.
 * This file is a stand-in that records the interface http_server.c expects.
 * It is ONLY used by the PC test build (-Itests/stub). In the real build the
 * 6.1 header is used. If 6.1 names differ, adapt the thin adapter block at the
 * top of main/http_server.c (section "ENGINE ADAPTER"), nothing else.
 */
#ifndef DAEMON_API_H
#define DAEMON_API_H

#include <stddef.h>
#include <stdint.h>

typedef enum { SRC_LOCAL = 0, SRC_CLOUD = 1, SRC_SIM = 2 } daemon_src_t;

#define DAEMON_OK                0
#define DAEMON_ERR_INVALID      (-1)  /* bad content (command or settings)   */
#define DAEMON_ERR_PRECEDENCE   (-2)  /* rejected by source precedence       */
#define DAEMON_ERR_QUEUE_FULL   (-3)  /* command queue full                  */
#define DAEMON_ERR_INTERNAL     (-4)

typedef struct {
    daemon_src_t src;       /* set by the HTTP layer from authentication only */
    char   cmd[24];         /* e.g. "set_output", "set_mode", "arm", "disarm" */
    char   channel[32];     /* optional                                       */
    double value;           /* valid if has_value                             */
    int    has_value;
    char   reason[64];      /* optional free text for the event log           */
} daemon_cmd_t;

/* All JSON getters write a NUL terminated string and return its length,
 * or a negative DAEMON_ERR_* code. They must be fast (no blocking I/O). */
int daemon_get_status_json(char *buf, size_t n);
int daemon_get_health_json(char *buf, size_t n);   /* includes "version" */
int daemon_get_settings_json(char *buf, size_t n);
int daemon_get_events_json(uint32_t since, int max, char *buf, size_t n);

/* err receives a short human readable reason on failure */
int daemon_put_settings_json(const char *json, char *err, size_t errn);
int daemon_submit_cmd(const daemon_cmd_t *cmd, char *err, size_t errn);

#endif
