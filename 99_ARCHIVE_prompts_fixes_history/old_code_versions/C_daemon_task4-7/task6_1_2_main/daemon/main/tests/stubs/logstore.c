/* STUB of Part 1 logstore: in-memory ring of 512 events; echoes to stderr unless POULTRYD_QUIET is set. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "logstore.h"
#include "engine_time.h"
#define RING 512
static daemon_event_t ev[RING];
static uint64_t last_seq;
static bool is_open;
int logstore_open(const logstore_cfg_t *c) { (void)c; memset(ev, 0, sizeof ev); last_seq = 0; is_open = true; return 0; }
void logstore_close(void) { is_open = false; }
uint64_t log_event(uint8_t level, const char *code, const char *text)
{
	daemon_event_t *e;
	if (!is_open) return 0;
	e = &ev[last_seq % RING];
	memset(e, 0, sizeof *e);
	e->seq = ++last_seq; e->utc = engine_utc_now ? engine_utc_now() : 0; e->level = level;
	snprintf(e->code, sizeof e->code, "%s", code); snprintf(e->text, sizeof e->text, "%s", text);
	if (!getenv("POULTRYD_QUIET")) fprintf(stderr, "[%lld] L%u %s: %s\n", (long long)e->utc, level, e->code, e->text);
	return e->seq;
}
int log_events_since(uint64_t seq, int max, daemon_event_t *out)
{
	int n = 0; uint64_t first = last_seq > RING ? last_seq - RING + 1 : 1;
	for (uint64_t s = seq + 1 > first ? seq + 1 : first; s <= last_seq && n < max; s++) out[n++] = ev[(s - 1) % RING];
	return n;
}
int logstore_sample(const log_sample_t *s) { (void)s; return 0; }
void logstore_housekeeping(int64_t now) { (void)now; }
uint32_t logstore_write_errors(void) { return 0; }
uint64_t logstore_last_seq(void) { return last_seq; }
const char *logstore_backend_name(void) { return "stub-mem"; }
