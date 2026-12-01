#define _POSIX_C_SOURCE 200809L
/* STUB of Part 1 state_store: raw struct file, atomic by rename. */
#include <stdio.h>
#include <string.h>
#include "state_store.h"
void state_defaults(persist_state_t *p)
{
	memset(p, 0, sizeof *p); p->version = 1; p->mode = MODE_AUTO; p->mode_source = SRC_AUTO; p->clean_shutdown = true;
}
static int rd(const char *f, persist_state_t *p)
{
	FILE *h = fopen(f, "rb"); persist_state_t t; size_t n;
	if (!h) return -1;
	n = fread(&t, 1, sizeof t, h); fclose(h);
	if (n != sizeof t || t.version != 1 || t.n_ov > STATE_MAX_OVERRIDES) return -1;
	*p = t; return 0;
}
int state_load(const char *dir, persist_state_t *p)
{
	char a[300], b[300];
	snprintf(a, sizeof a, "%s/state.bin", dir); snprintf(b, sizeof b, "%s/state.bin.bak", dir);
	if (!rd(a, p)) return 0;
	if (!rd(b, p)) return 1;
	state_defaults(p); return 2;
}
int state_save(const char *dir, const persist_state_t *p)
{
	char a[300], t[300], b[300]; FILE *h;
	snprintf(a, sizeof a, "%s/state.bin", dir); snprintf(t, sizeof t, "%s/state.bin.tmp", dir); snprintf(b, sizeof b, "%s/state.bin.bak", dir);
	if (!(h = fopen(t, "wb"))) return -1;
	if (fwrite(p, 1, sizeof *p, h) != sizeof *p) { fclose(h); return -1; }
	fclose(h); rename(a, b);
	return rename(t, a) ? -1 : 0;
}
int state_prune_expired(persist_state_t *p, int64_t now)
{
	int k = 0, removed = 0;
	for (int i = 0; i < p->n_ov; i++) { if (p->ov[i].expiry_utc > now) p->ov[k++] = p->ov[i]; else removed++; }
	p->n_ov = (uint8_t)k;
	if (p->mode == MODE_MANUAL && p->mode_expiry_utc <= now) { p->mode = MODE_AUTO; p->mode_source = SRC_AUTO; p->mode_expiry_utc = 0; removed++; }
	return removed;
}
int32_t compute_age_days(int64_t b, int64_t now, bool ok, int32_t last, bool *held)
{
	int64_t d;
	if (!ok) { *held = true; return last; }
	*held = false;
	if (b <= 0 || now < b) return 0;
	d = (now - b) / 86400;
	return d > 65535 ? 65535 : (int32_t)d;
}
