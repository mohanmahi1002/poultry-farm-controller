#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "io.h"
#include "minijson.h"
#define MAXCH 32
struct io { struct { char name[24]; bool out, val, safe; } ch[MAXCH]; int n; bool fail; char backend[16]; };
io_t *io_open(const char *path, const char *backend, char *err, size_t en)
{
	static char buf[8192]; static mj_doc_t d; size_t n; io_t *io;
	if (!backend || strcmp(backend, "sim")) { snprintf(err, en, "stub io supports only the sim backend"); return NULL; }
	if (mj_read_file(path, buf, sizeof buf, &n) || mj_parse(buf, n, &d)) { snprintf(err, en, "cannot read/parse %s", path); return NULL; }
	if (!(io = calloc(1, sizeof *io))) return NULL;
	snprintf(io->backend, sizeof io->backend, "%s", backend);
	for (int i = 0; i < d.n; i++) {
		char nm[24], *dot; const char *k = d.kv[i].key;
		if (strncmp(k, "channels.", 9) || !(dot = strrchr(k, '.')) || dot < k + 10 || io->n >= MAXCH) continue;
		snprintf(nm, sizeof nm, "%.*s", (int)(dot - k - 9), k + 9);
		int j; for (j = 0; j < io->n; j++) if (!strcmp(io->ch[j].name, nm)) break;
		if (j == io->n) { snprintf(io->ch[j].name, sizeof io->ch[j].name, "%s", nm); io->n++; io->ch[j].out = true; }
		if (!strcmp(dot, ".dir")) io->ch[j].out = !strcmp(d.kv[i].val, "out");
		if (!strcmp(dot, ".safe")) io->ch[j].safe = atoi(d.kv[i].val) != 0;
		if (!strcmp(dot, ".init")) io->ch[j].val = atoi(d.kv[i].val) != 0;
	}
	io_all_safe(io);
	return io;
}
static int find(const io_t *io, const char *nm) { for (int i = 0; i < io->n; i++) if (!strcmp(io->ch[i].name, nm)) return i; return -1; }
bool io_has_channel(const io_t *io, const char *nm) { return find(io, nm) >= 0; }
int io_write(io_t *io, const char *nm, bool v) { int i = find(io, nm); if (io->fail || i < 0 || !io->ch[i].out) return -1; io->ch[i].val = v; return 0; }
int io_read(io_t *io, const char *nm, bool *v) { int i = find(io, nm); if (i < 0) return -1; *v = io->ch[i].val; return 0; }
void io_all_safe(io_t *io) { for (int i = 0; i < io->n; i++) if (io->ch[i].out) io->ch[i].val = io->ch[i].safe; }
const char *io_backend(const io_t *io) { return io->backend; }
void io_close(io_t *io) { free(io); }
void io_sim_set(io_t *io, const char *nm, bool v) { int i = find(io, nm); if (i >= 0) io->ch[i].val = v; }
bool io_sim_get(const io_t *io, const char *nm) { int i = find(io, nm); return i >= 0 && io->ch[i].val; }
void io_sim_fail_writes(io_t *io, bool f) { io->fail = f; }
