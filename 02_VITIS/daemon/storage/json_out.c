/* json_out.c - small bounded JSON writer. No malloc. Overflow is sticky and reported by jw_finish. */
#include "json_out.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define JW_MAX_DEPTH 31

static void put(jw_t *w, const char *s, size_t n)
{
	if (w->overflow) return;
	if (w->len + n + 1 > w->cap) { w->overflow = true; return; }
	memcpy(w->buf + w->len, s, n);
	w->len += n;
}

static void put_c(jw_t *w, char c) { put(w, &c, 1); }

static void put_quoted(jw_t *w, const char *s)
{
	put_c(w, '"');
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') { put_c(w, '\\'); put_c(w, (char)c); }
		else if (c == '\n') put(w, "\\n", 2);
		else if (c == '\r') put(w, "\\r", 2);
		else if (c == '\t') put(w, "\\t", 2);
		else if (c < 0x20) {
			char t[8];
			int n = snprintf(t, sizeof t, "\\u%04x", (unsigned)c);
			if (n > 0 && n < (int)sizeof t) put(w, t, (size_t)n);
		} else put_c(w, (char)c);
	}
	put_c(w, '"');
}

/* comma (if needed) and key; marks the current level as non-empty */
static void pre(jw_t *w, const char *key)
{
	if (w->need_comma & (1u << w->depth)) put_c(w, ',');
	w->need_comma |= 1u << w->depth;
	if (key) { put_quoted(w, key); put_c(w, ':'); }
}

static void open_level(jw_t *w, const char *key, char c)
{
	pre(w, key);
	put_c(w, c);
	if (w->depth >= JW_MAX_DEPTH) { w->overflow = true; return; }
	w->depth++;
	w->need_comma &= ~(1u << w->depth);
}

static void close_level(jw_t *w, char c)
{
	if (w->depth <= 0) { w->overflow = true; return; }
	w->depth--;
	put_c(w, c);
}

void jw_init(jw_t *w, char *buf, size_t cap)
{
	w->buf = buf; w->cap = cap; w->len = 0; w->overflow = (cap == 0); w->depth = 0; w->need_comma = 0;
	if (cap) buf[0] = 0;
}

void jw_obj_begin(jw_t *w, const char *key) { open_level(w, key, '{'); }
void jw_obj_end(jw_t *w) { close_level(w, '}'); }
void jw_arr_begin(jw_t *w, const char *key) { open_level(w, key, '['); }
void jw_arr_end(jw_t *w) { close_level(w, ']'); }

void jw_str(jw_t *w, const char *key, const char *val)
{
	pre(w, key);
	if (!val) put(w, "null", 4); else put_quoted(w, val);
}

void jw_int(jw_t *w, const char *key, int64_t v)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%lld", (long long)v);
	pre(w, key);
	if (n > 0 && n < (int)sizeof t) put(w, t, (size_t)n);
}

void jw_uint(jw_t *w, const char *key, uint64_t v)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%llu", (unsigned long long)v);
	pre(w, key);
	if (n > 0 && n < (int)sizeof t) put(w, t, (size_t)n);
}

void jw_dbl(jw_t *w, const char *key, double v, int decimals)
{
	char t[64];
	pre(w, key);
	if (!isfinite(v)) { put(w, "null", 4); return; }
	if (decimals < 0) decimals = 0;
	if (decimals > 9) decimals = 9;
	int n = snprintf(t, sizeof t, "%.*f", decimals, v);
	if (n > 0 && n < (int)sizeof t) put(w, t, (size_t)n); else w->overflow = true;
}

void jw_bool(jw_t *w, const char *key, bool v)
{
	pre(w, key);
	if (v) put(w, "true", 4); else put(w, "false", 5);
}

void jw_null(jw_t *w, const char *key) { pre(w, key); put(w, "null", 4); }

int jw_finish(jw_t *w)
{
	if (w->overflow || w->depth != 0 || w->cap == 0) return -1;
	w->buf[w->len] = 0;
	return (int)w->len;
}
