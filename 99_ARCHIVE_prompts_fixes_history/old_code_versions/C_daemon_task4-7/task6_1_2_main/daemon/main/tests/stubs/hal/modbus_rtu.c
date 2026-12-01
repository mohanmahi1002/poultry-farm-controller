#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "modbus_rtu.h"
#include "minijson.h"
struct mb { int unused; };
mb_t *mb_load_config(const char *path, bool allow_todo, char *err, size_t en)
{
	static char buf[8192]; static mj_doc_t d; size_t n;
	if (mj_read_file(path, buf, sizeof buf, &n) || mj_parse(buf, n, &d)) { snprintf(err, en, "cannot read/parse %s", path); return NULL; }
	for (int i = 0; i < d.n; i++)
		if (!allow_todo && !strcmp(d.kv[i].val, "TODO_USER")) { snprintf(err, en, "%s: field '%s' is TODO_USER", path, d.kv[i].key); return NULL; }
	return calloc(1, sizeof(struct mb));
}
int mb_poll(mb_t *m, hal_sensor_t *out, int max) { (void)m; (void)out; (void)max; return 0; }   /* stub: no hardware */
void mb_close(mb_t *m) { free(m); }
