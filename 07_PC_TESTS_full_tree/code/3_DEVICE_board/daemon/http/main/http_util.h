/*
 * http_util.h - small helpers for the poultryd HTTP server (Task 6.2)
 *
 * ASSUMPTION: the hal_json API of Task 5 was not provided, so a minimal flat
 * JSON reader is kept here. It only reads TOP LEVEL keys of an object, which
 * is all the command, settings and daemon.json handling needs. If hal_json
 * offers an equivalent, swap the bodies in http_util.c; the prototypes stay.
 */
#ifndef HTTP_UTIL_H
#define HTTP_UTIL_H

#include <stddef.h>

/* 1 if equal, 0 otherwise; run time does not depend on where they differ. */
int http_ct_equal(const char *a, const char *b);

const char *http_status_text(int code);

/* Strict syntax check: the whole text is exactly one JSON object
 * (nesting <= 16). Returns 1 valid, 0 invalid. */
int http_json_validate(const char *json);

/* Top level key readers. Return 1 found, 0 key absent, -1 present but wrong
 * type (or string too long for out). Unknown keys are simply never asked for. */
int http_json_get_str(const char *json, const char *key, char *out, size_t n);
int http_json_get_num(const char *json, const char *key, double *out);
int http_json_get_bool(const char *json, const char *key, int *out);

/* Escape s as JSON string content (no surrounding quotes). Always NUL
 * terminates (if n>0); returns the length written. */
size_t http_json_escape(char *out, size_t n, const char *s);

/* Query string: "since=5&max=10". Return 1 found, 0 absent, -1 malformed
 * (not an integer, or out of long range). *out = def when absent. */
int http_query_long(const char *query, const char *key, long def, long *out);

#endif
