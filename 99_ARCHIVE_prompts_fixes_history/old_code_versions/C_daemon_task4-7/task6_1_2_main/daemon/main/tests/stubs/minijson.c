#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "minijson.h"
typedef struct { const char *p, *e; mj_doc_t *d; } mjp_t;
static void ws(mjp_t *x) { while (x->p < x->e && isspace((unsigned char)*x->p)) x->p++; }
static int pstr(mjp_t *x, char *out, size_t cap)
{
	size_t n = 0;
	if (x->p >= x->e || *x->p != '"') return -1;
	x->p++;
	while (x->p < x->e && *x->p != '"') {
		char c = *x->p++;
		if (c == '\\' && x->p < x->e) { c = *x->p++; if (c == 'n') c = '\n'; else if (c == 't') c = '\t'; }
		if (n + 1 < cap) out[n++] = c;
	}
	if (x->p >= x->e) return -1;
	x->p++; out[n] = 0;
	return 0;
}
static int add(mjp_t *x, const char *k, const char *v, char kind)
{
	mj_kv_t *e;
	if (x->d->n >= 96) return -1;
	e = &x->d->kv[x->d->n++];
	snprintf(e->key, sizeof e->key, "%s", k); snprintf(e->val, sizeof e->val, "%s", v); e->kind = kind;
	return 0;
}
static int skip_arr(mjp_t *x)
{
	int dep = 0;
	for (; x->p < x->e; x->p++) {
		char c = *x->p;
		if (c == '"') { char t[2]; if (pstr(x, t, sizeof t)) return -1; x->p--; }
		else if (c == '[' || c == '{') dep++;
		else if (c == ']' || c == '}') { if (--dep == 0) { x->p++; return 0; } }
	}
	return -1;
}
static int pval(mjp_t *x, const char *key, int depth);
static int pobj(mjp_t *x, const char *pre, int depth)
{
	if (depth > 8) return -1;
	x->p++; ws(x);
	if (x->p < x->e && *x->p == '}') { x->p++; return 0; }
	for (;;) {
		char k[40], full[64];
		ws(x);
		if (pstr(x, k, sizeof k)) return -1;
		ws(x);
		if (x->p >= x->e || *x->p != ':') return -1;
		x->p++;
		snprintf(full, sizeof full, "%s%s%s", pre, pre[0] ? "." : "", k);
		if (pval(x, full, depth + 1)) return -1;
		ws(x);
		if (x->p < x->e && *x->p == ',') { x->p++; continue; }
		if (x->p < x->e && *x->p == '}') { x->p++; return 0; }
		return -1;
	}
}
static int pval(mjp_t *x, const char *key, int depth)
{
	char tok[160]; size_t n = 0;
	ws(x);
	if (x->p >= x->e) return -1;
	if (*x->p == '{') return pobj(x, key, depth);
	if (*x->p == '[') { if (skip_arr(x)) return -1; return add(x, key, "", 'a'); }
	if (*x->p == '"') { if (pstr(x, tok, sizeof tok)) return -1; return add(x, key, tok, 's'); }
	while (x->p < x->e && !strchr(",}] \t\r\n", *x->p) && n + 1 < sizeof tok) tok[n++] = *x->p++;
	tok[n] = 0;
	if (!strcmp(tok, "true")) return add(x, key, "1", 'b');
	if (!strcmp(tok, "false")) return add(x, key, "0", 'b');
	if (!strcmp(tok, "null")) return add(x, key, "", 'z');
	{ char *end; (void)strtod(tok, &end); if (n == 0 || *end) return -1; }
	return add(x, key, tok, 'n');
}
int mj_parse(const char *s, size_t len, mj_doc_t *d)
{
	mjp_t x; x.p = s; x.e = s + len; x.d = d; d->n = 0;
	ws(&x);
	if (x.p >= x.e || *x.p != '{') return -1;
	if (pobj(&x, "", 0)) return -1;
	ws(&x);
	return x.p == x.e ? 0 : -1;
}
const mj_kv_t *mj_find(const mj_doc_t *d, const char *key)
{
	for (int i = 0; i < d->n; i++) if (!strcmp(d->kv[i].key, key)) return &d->kv[i];
	return NULL;
}
int mj_read_file(const char *path, char *buf, size_t cap, size_t *len)
{
	FILE *f = fopen(path, "rb"); size_t n;
	if (!f) return -1;
	n = fread(buf, 1, cap - 1, f); fclose(f);
	buf[n] = 0; *len = n;
	return 0;
}
