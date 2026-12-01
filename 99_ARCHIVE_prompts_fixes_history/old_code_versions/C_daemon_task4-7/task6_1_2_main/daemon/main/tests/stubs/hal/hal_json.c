#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hal_json.h"
#include "minijson.h"
struct hj { mj_doc_t d; };
hj_t *hj_open_file(const char *path, char *err, size_t en)
{
	static char buf[16384]; size_t n; hj_t *h;
	if (mj_read_file(path, buf, sizeof buf, &n)) { snprintf(err, en, "cannot read %s", path); return NULL; }
	h = calloc(1, sizeof *h);
	if (!h || mj_parse(buf, n, &h->d)) { snprintf(err, en, "bad json in %s", path); free(h); return NULL; }
	return h;
}
bool hj_has(const hj_t *h, const char *k) { return mj_find(&h->d, k) != NULL; }
const char *hj_str(const hj_t *h, const char *k, const char *def) { const mj_kv_t *e = mj_find(&h->d, k); return e && e->kind != 'a' ? e->val : def; }
int64_t hj_int(const hj_t *h, const char *k, int64_t def) { const mj_kv_t *e = mj_find(&h->d, k); return e && (e->kind == 'n' || e->kind == 'b') ? strtoll(e->val, NULL, 10) : def; }
void hj_close(hj_t *h) { free(h); }
