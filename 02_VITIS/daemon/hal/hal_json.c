#include "hal_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef struct { const char *s, *p; char *err; size_t el; int depth; } P;
static jv_t *pval(P *p);
static void perr(P *p, const char *m)
{
	if (p->err && p->el && !p->err[0]) snprintf(p->err, p->el, "json: %s at offset %ld", m, (long)(p->p - p->s));
}
static void ws(P *p) { while (*p->p == ' ' || *p->p == '\t' || *p->p == '\n' || *p->p == '\r') p->p++; }
static jv_t *mk(jtype_t t) { jv_t *v = calloc(1, sizeof *v); if (v) v->t = t; return v; }

void json_free(jv_t *v)
{
	if (!v) return;
	for (size_t i = 0; i < v->n; i++) { json_free(v->items ? v->items[i] : NULL); if (v->keys) free(v->keys[i]); }
	free(v->items); free(v->keys); free(v->str); free(v);
}
static char *pstr(P *p)
{
	if (*p->p != '"') { perr(p, "expected string"); return NULL; }
	p->p++;
	size_t cap = 32, n = 0; char *b = malloc(cap);
	if (!b) return NULL;
	while (*p->p && *p->p != '"') {
		char c = *p->p++;
		if (c == '\\') {
			c = *p->p++;
			switch (c) {
			case 'n': c = '\n'; break; case 't': c = '\t'; break; case 'r': c = '\r'; break;
			case 'b': c = '\b'; break; case 'f': c = '\f'; break; case '"': case '\\': case '/': break;
			case 'u': { unsigned u = 0; for (int i = 0; i < 4; i++) { if (!isxdigit((unsigned char)*p->p)) { perr(p, "bad \\u"); free(b); return NULL; }
				u = u * 16 + (unsigned)(isdigit((unsigned char)*p->p) ? *p->p - '0' : (tolower((unsigned char)*p->p) - 'a' + 10)); p->p++; }
				c = u < 0x80 ? (char)u : '?'; break; }
			default: perr(p, "bad escape"); free(b); return NULL;
			}
		}
		if (n + 2 > cap) { cap *= 2; char *nb = realloc(b, cap); if (!nb) { free(b); return NULL; } b = nb; }
		b[n++] = c;
	}
	if (*p->p != '"') { perr(p, "unterminated string"); free(b); return NULL; }
	p->p++; b[n] = 0; return b;
}
static bool push(jv_t *o, char *key, jv_t *val)
{
	jv_t **ni = realloc(o->items, (o->n + 1) * sizeof *ni); if (!ni) return false; o->items = ni;
	if (o->t == J_OBJ) { char **nk = realloc(o->keys, (o->n + 1) * sizeof *nk); if (!nk) return false; o->keys = nk; o->keys[o->n] = key; }
	o->items[o->n++] = val; return true;
}
static jv_t *pval(P *p)
{
	if (++p->depth > 16) { perr(p, "nesting too deep"); return NULL; }
	ws(p); jv_t *v = NULL; char c = *p->p;
	if (c == '{' || c == '[') {
		bool obj = c == '{'; p->p++; v = mk(obj ? J_OBJ : J_ARR); ws(p);
		if (*p->p == (obj ? '}' : ']')) { p->p++; p->depth--; return v; }
		for (;;) {
			char *k = NULL; ws(p);
			if (obj) { k = pstr(p); if (!k) goto fail; ws(p); if (*p->p++ != ':') { perr(p, "expected ':'"); free(k); goto fail; } }
			jv_t *e = pval(p); if (!e) { free(k); goto fail; }
			if (!push(v, k, e)) { free(k); json_free(e); goto fail; }
			ws(p);
			if (*p->p == ',') { p->p++; continue; }
			if (*p->p == (obj ? '}' : ']')) { p->p++; break; }
			perr(p, "expected ',' or end"); goto fail;
		}
	} else if (c == '"') { v = mk(J_STR); if (!v) goto fail; v->str = pstr(p); if (!v->str) goto fail; }
	else if (!strncmp(p->p, "true", 4)) { v = mk(J_BOOL); v->b = true; p->p += 4; }
	else if (!strncmp(p->p, "false", 5)) { v = mk(J_BOOL); p->p += 5; }
	else if (!strncmp(p->p, "null", 4)) { v = mk(J_NULL); p->p += 4; }
	else if (c == '-' || isdigit((unsigned char)c)) { char *e; double d = strtod(p->p, &e); if (e == p->p) { perr(p, "bad number"); goto fail; } v = mk(J_NUM); v->num = d; p->p = e; }
	else { perr(p, "unexpected character"); goto fail; }
	p->depth--; return v;
fail:
	json_free(v); return NULL;
}
jv_t *json_parse(const char *text, char *err, size_t el)
{
	P p = { text, text, err, el, 0 }; if (err && el) err[0] = 0;
	jv_t *v = pval(&p); if (!v) return NULL;
	ws(&p); if (*p.p) { perr(&p, "trailing data"); json_free(v); return NULL; }
	return v;
}
jv_t *json_load(const char *path, char *err, size_t el)
{
	FILE *f = fopen(path, "rb"); if (!f) { if (err) snprintf(err, el, "cannot open %s", path); return NULL; }
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	if (n < 0 || n > 1 << 20) { fclose(f); if (err) snprintf(err, el, "%s: bad size", path); return NULL; }
	char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
	size_t r = fread(b, 1, (size_t)n, f); fclose(f); b[r] = 0;
	jv_t *v = json_parse(b, err, el); free(b);
	if (!v && err && err[0]) { char t[160]; snprintf(t, sizeof t, "%s: %s", path, err); snprintf(err, el, "%s", t); }
	return v;
}
const jv_t *jget(const jv_t *o, const char *key)
{
	if (!o || o->t != J_OBJ) return NULL;
	for (size_t i = 0; i < o->n; i++) if (!strcmp(o->keys[i], key)) return o->items[i];
	return NULL;
}
size_t jlen(const jv_t *a) { return a && a->t == J_ARR ? a->n : 0; }
const jv_t *jat(const jv_t *a, size_t i) { return a && a->t == J_ARR && i < a->n ? a->items[i] : NULL; }
bool j_is_todo(const jv_t *v) { return v && v->t == J_STR && !strncmp(v->str, "TODO", 4); }
int cfg_i64(const jv_t *o, const char *key, int64_t *out)
{
	const jv_t *v = jget(o, key); if (!v) return CFG_MISSING; if (j_is_todo(v)) return CFG_TODO;
	if (v->t == J_NUM) { *out = (int64_t)v->num; return CFG_OK; }
	if (v->t == J_STR) { char *e; long long x = strtoll(v->str, &e, 0); if (e == v->str || *e) return CFG_BADTYPE; *out = x; return CFG_OK; }
	return CFG_BADTYPE;
}
int cfg_dbl(const jv_t *o, const char *key, double *out)
{
	const jv_t *v = jget(o, key); if (!v) return CFG_MISSING; if (j_is_todo(v)) return CFG_TODO;
	if (v->t == J_NUM) { *out = v->num; return CFG_OK; }
	if (v->t == J_STR) { char *e; double x = strtod(v->str, &e); if (e == v->str || *e) return CFG_BADTYPE; *out = x; return CFG_OK; }
	return CFG_BADTYPE;
}
int cfg_bool(const jv_t *o, const char *key, bool *out)
{
	const jv_t *v = jget(o, key); if (!v) return CFG_MISSING; if (j_is_todo(v)) return CFG_TODO;
	if (v->t == J_BOOL) { *out = v->b; return CFG_OK; }
	if (v->t == J_NUM) { *out = v->num != 0; return CFG_OK; }
	return CFG_BADTYPE;
}
const char *cfg_str(const jv_t *o, const char *key, const char *def)
{
	const jv_t *v = jget(o, key); return v && v->t == J_STR ? v->str : def;
}
void json_list_todos(const jv_t *v, const char *prefix, void (*cb)(const char *, void *), void *u)
{
	char path[200]; if (!v) return;
	if (j_is_todo(v)) { cb(prefix, u); return; }
	for (size_t i = 0; (v->t == J_OBJ || v->t == J_ARR) && i < v->n; i++) {
		if (v->t == J_OBJ) snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "." : "", v->keys[i]);
		else snprintf(path, sizeof path, "%s[%zu]", prefix, i);
		json_list_todos(v->items[i], path, cb, u);
	}
}
