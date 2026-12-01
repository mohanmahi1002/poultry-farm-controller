/* STUB of Part 1 json_out (minimal but correct). */
#include <stdio.h>
#include <string.h>
#include "json_out.h"
static void put(jw_t *w, const char *s, size_t n)
{
	if (w->overflow) return;
	if (w->len + n + 1 > w->cap) { w->overflow = true; return; }
	memcpy(w->buf + w->len, s, n); w->len += n; w->buf[w->len] = 0;
}
static void putz(jw_t *w, const char *s) { put(w, s, strlen(s)); }
static void putq(jw_t *w, const char *s)
{
	char t[8];
	put(w, "\"", 1);
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') { t[0] = '\\'; t[1] = (char)c; put(w, t, 2); }
		else if (c < 0x20) { snprintf(t, sizeof t, "\\u%04x", c); putz(w, t); }
		else put(w, (const char *)&c, 1);
	}
	put(w, "\"", 1);
}
static void pre(jw_t *w, const char *key)
{
	uint32_t bit = (w->depth < 31) ? (1u << w->depth) : 0;
	if (w->need_comma & bit) put(w, ",", 1);
	w->need_comma |= bit;
	if (key) { putq(w, key); put(w, ":", 1); }
}
void jw_init(jw_t *w, char *buf, size_t cap)
{
	w->buf = buf; w->cap = cap; w->len = 0; w->overflow = false; w->depth = 0; w->need_comma = 0;
	if (cap) buf[0] = 0; else w->overflow = true;
}
static void open_(jw_t *w, const char *key, const char *c)
{
	pre(w, key); putz(w, c); w->depth++;
	if (w->depth < 31) w->need_comma &= ~(1u << w->depth);
}
static void close_(jw_t *w, const char *c) { putz(w, c); if (w->depth > 0) w->depth--; }
void jw_obj_begin(jw_t *w, const char *key) { open_(w, key, "{"); }
void jw_obj_end(jw_t *w) { close_(w, "}"); }
void jw_arr_begin(jw_t *w, const char *key) { open_(w, key, "["); }
void jw_arr_end(jw_t *w) { close_(w, "]"); }
void jw_str(jw_t *w, const char *key, const char *val) { pre(w, key); putq(w, val ? val : ""); }
void jw_int(jw_t *w, const char *key, int64_t v) { char t[32]; pre(w, key); snprintf(t, sizeof t, "%lld", (long long)v); putz(w, t); }
void jw_uint(jw_t *w, const char *key, uint64_t v) { char t[32]; pre(w, key); snprintf(t, sizeof t, "%llu", (unsigned long long)v); putz(w, t); }
void jw_dbl(jw_t *w, const char *key, double v, int dec) { char t[64]; pre(w, key); snprintf(t, sizeof t, "%.*f", dec, v); putz(w, t); }
void jw_bool(jw_t *w, const char *key, bool v) { pre(w, key); putz(w, v ? "true" : "false"); }
void jw_null(jw_t *w, const char *key) { pre(w, key); putz(w, "null"); }
int jw_finish(jw_t *w) { return w->overflow ? -1 : (int)w->len; }
