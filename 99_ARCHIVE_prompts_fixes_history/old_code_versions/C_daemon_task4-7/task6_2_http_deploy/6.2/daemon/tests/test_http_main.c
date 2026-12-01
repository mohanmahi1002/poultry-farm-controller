/*
 * tests/test_http_main.c - PC test harness for the HTTP server (Task 6.2)
 *
 * A mock engine implementing the ASSUMED daemon_api.h (tests/stub), plus a
 * 10 ms tick loop that calls http_service() and measures loop lag.
 * Usage: test_http_server --port N [--token T] [--trust-loopback]
 * On SIGTERM prints:  LOOPLAG max_gap_ms=<n> max_service_ms=<n>
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "http_server.h"
#include "http_util.h"
#include "daemon_api.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;
static double g_setpoint = 24.0;

int daemon_get_status_json(char *b, size_t n)
{
    return snprintf(b, n, "{\"sim\":true,\"mode\":\"auto\",\"temp_c\":23.5,"
                          "\"setpoint_c\":%.1f,\"outputs\":{\"fan1\":false}}", g_setpoint);
}
int daemon_get_health_json(char *b, size_t n)
{
    return snprintf(b, n, "{\"ok\":true,\"version\":\"test-1.0\",\"uptime_s\":1}");
}
int daemon_get_settings_json(char *b, size_t n)
{
    return snprintf(b, n, "{\"setpoint_c\":%.1f}", g_setpoint);
}
int daemon_get_events_json(uint32_t since, int max, char *b, size_t n)
{
    int o = snprintf(b, n, "{\"since\":%u,\"max\":%d,\"events\":[", since, max);
    int i, cnt = 0;
    for (i = (int)since + 1; i <= 120 && cnt < max; i++, cnt++)
        o += snprintf(b + o, n - (size_t)o, "%s{\"seq\":%d}", cnt ? "," : "", i);
    return o + snprintf(b + o, n - (size_t)o, "]}");
}
int daemon_put_settings_json(const char *j, char *err, size_t en)
{
    double v;
    if (http_json_get_num(j, "setpoint_c", &v) != 1 || v < 10.0 || v > 40.0) {
        snprintf(err, en, "setpoint_c must be a number 10..40");
        return DAEMON_ERR_INVALID;
    }
    g_setpoint = v;
    return DAEMON_OK;
}
int daemon_submit_cmd(const daemon_cmd_t *c, char *err, size_t en)
{
    if (strcmp(c->channel, "full") == 0)  { snprintf(err, en, "command queue full"); return DAEMON_ERR_QUEUE_FULL; }
    if (strcmp(c->channel, "local_only") == 0 && c->src != SRC_LOCAL) {
        snprintf(err, en, "rejected: local operator has precedence"); return DAEMON_ERR_PRECEDENCE;
    }
    if (strcmp(c->cmd, "bogus") == 0)     { snprintf(err, en, "unknown cmd"); return DAEMON_ERR_INVALID; }
    return DAEMON_OK;
}

static void on_term(int s) { (void)s; g_stop = 1; }

static long ms(const struct timespec *a, const struct timespec *b)
{
    return (long)((b->tv_sec - a->tv_sec) * 1000 + (b->tv_nsec - a->tv_nsec) / 1000000);
}

int main(int argc, char **argv)
{
    http_cfg_t cfg;
    struct timespec prev, t0, t1;
    long max_gap = 0, max_svc = 0;
    int i;

    http_cfg_defaults(&cfg);
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc)  cfg.port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--token") && i + 1 < argc)
            snprintf(cfg.token, sizeof cfg.token, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--trust-loopback")) cfg.trust_loopback = 1;
        else { fprintf(stderr, "bad arg %s\n", argv[i]); return 2; }
    }
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGPIPE, SIG_IGN);
    if (http_start(&cfg) != 0)
        return 1;

    clock_gettime(CLOCK_MONOTONIC, &prev);
    while (!g_stop) {
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (ms(&prev, &t0) > max_gap) max_gap = ms(&prev, &t0);
        prev = t0;
        http_service();
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (ms(&t0, &t1) > max_svc) max_svc = ms(&t0, &t1);
        { struct timespec nap = {0, 10 * 1000 * 1000}; nanosleep(&nap, NULL); }
    }
    http_stop();
    printf("LOOPLAG max_gap_ms=%ld max_service_ms=%ld\n", max_gap, max_svc);
    return 0;
}
