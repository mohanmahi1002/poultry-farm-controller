#ifndef JSON_OUT_H
#define JSON_OUT_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef struct { char *buf; size_t cap, len; bool overflow; int depth; uint32_t need_comma; } jw_t;
void jw_init(jw_t *w, char *buf, size_t cap);
void jw_obj_begin(jw_t *w, const char *key);   /* key NULL at root or inside an array */
void jw_obj_end(jw_t *w);
void jw_arr_begin(jw_t *w, const char *key);
void jw_arr_end(jw_t *w);
void jw_str(jw_t *w, const char *key, const char *val);
void jw_int(jw_t *w, const char *key, int64_t v);
void jw_uint(jw_t *w, const char *key, uint64_t v);
void jw_dbl(jw_t *w, const char *key, double v, int decimals);
void jw_bool(jw_t *w, const char *key, bool v);
void jw_null(jw_t *w, const char *key);
int  jw_finish(jw_t *w);                       /* NUL-terminates; returns length, or -1 on overflow */
#endif
