/* logstore.c - local log: samples + events. SQLite (optional, -DHAVE_SQLITE3) or rotating CSV.
 * Rules: a write problem never stops the caller: it is counted, the item is dropped, the next call retries.
 * Event seq is gapless (only committed on success) and recovered from storage at open. */
#define _POSIX_C_SOURCE 200809L
#include "logstore.h"
#include "engine_time.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef HAVE_SQLITE3
#include <sqlite3.h>
#endif

#define EV_BASE "events.csv"
#define SM_BASE "samples.csv"
#define EV_HDR "seq,utc,level,code,text\n"
#define SM_HDR "utc,temp_c10,rh10,outputs_mask,alarms_mask,mode\n"
#define LP 300
#define LINE_LEN 640
#define HK_PERIOD_S 3600
#define TEXT_MAX 119
#define CODE_MAX 23

enum { B_NONE, B_CSV, B_SQLITE };

static struct {
	int backend; char dir[200]; logstore_cfg_t cfg;
	uint64_t seq; uint32_t werr; bool hk_done; int64_t hk_last;
#ifdef HAVE_SQLITE3
	sqlite3 *db; sqlite3_stmt *ins_ev, *ins_sm, *sel_ev;
#endif
} g;

/* ================= CSV backend ================= */

static void cpath(char *o, const char *base, int idx)
{
	if (idx) snprintf(o, LP, "%s/%s.%d", g.dir, base, idx);
	else snprintf(o, LP, "%s/%s", g.dir, base);
}

static void rotate(const char *base)
{
	char a[LP], b[LP]; int keep = g.cfg.csv_keep;
	if (keep <= 1) { cpath(a, base, 0); unlink(a); return; }
	cpath(a, base, keep - 1); unlink(a);
	for (int i = keep - 2; i >= 1; i--) { cpath(a, base, i); cpath(b, base, i + 1); rename(a, b); }
	cpath(a, base, 0); cpath(b, base, 1); rename(a, b);
}

static int write_all(int fd, const char *p, size_t n)
{
	while (n) {
		ssize_t w = write(fd, p, n);
		if (w < 0) { if (errno == EINTR) continue; return -1; }
		p += w; n -= (size_t)w;
	}
	return 0;
}

/* open per call (rare writes): a vanished or unwritable directory shows up as an error right away */
static int csv_append(const char *base, const char *hdr, const char *line, bool sync)
{
	char p[LP]; struct stat st; size_t ll = strlen(line); char last;
	cpath(p, base, 0);
	int fd = open(p, O_RDWR | O_APPEND | O_CREAT, 0644);
	if (fd < 0) return -1;
	if (fstat(fd, &st) < 0) { close(fd); return -1; }
	if (st.st_size > 0 && (uint64_t)st.st_size + ll > g.cfg.csv_max_bytes) {
		close(fd); rotate(base);
		fd = open(p, O_RDWR | O_APPEND | O_CREAT, 0644);
		if (fd < 0) return -1;
		st.st_size = 0;
	}
	if (st.st_size == 0 && write_all(fd, hdr, strlen(hdr)) < 0) { close(fd); return -1; }
	if (st.st_size > 0 && pread(fd, &last, 1, st.st_size - 1) == 1 && last != '\n' && write_all(fd, "\n", 1) < 0) { close(fd); return -1; }   /* heal a torn line */
	if (write_all(fd, line, ll) < 0 || (sync && fsync(fd) < 0)) { close(fd); return -1; }
	return close(fd);
}

static void clean_code(char *o, const char *code)
{
	size_t i = 0;
	for (; code && code[i] && i < CODE_MAX; i++) {
		char c = code[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':';
		o[i] = ok ? c : '_';
	}
	o[i] = 0;
}

static void ev_line(char *o, uint64_t seq, int64_t utc, uint8_t lvl, const char *code, const char *text)
{
	char c[CODE_MAX + 1]; size_t l;
	clean_code(c, code);
	l = (size_t)snprintf(o, LINE_LEN, "%llu,%lld,%u,%s,\"", (unsigned long long)seq, (long long)utc, (unsigned)lvl, c);
	for (size_t i = 0; text && text[i] && i < TEXT_MAX; i++) {
		unsigned char ch = (unsigned char)text[i];
		if (ch == '"') { o[l++] = '"'; o[l++] = '"'; }
		else if (ch == '\n' || ch == '\r' || ch == '\t') o[l++] = ' ';
		else if (ch < 0x20) o[l++] = '?';
		else o[l++] = (char)ch;
	}
	o[l++] = '"'; o[l++] = '\n'; o[l] = 0;
}


static int parse_ev(const char *s, daemon_event_t *e)
{
	char *end; size_t i = 0, k = 0;
	memset(e, 0, sizeof *e);
	e->seq = strtoull(s, &end, 10);
	if (end == s || *end != ',' || e->seq == 0) return -1;
	s = end + 1; e->utc = strtoll(s, &end, 10);
	if (end == s || *end != ',') return -1;
	s = end + 1; e->level = (uint8_t)strtol(s, &end, 10);
	if (end == s || *end != ',') return -1;
	for (s = end + 1; *s && *s != ','; s++) if (i < sizeof e->code - 1) e->code[i++] = *s;
	if (*s != ',' || s[1] != '"') return -1;
	for (s += 2;; s++) {
		if (!*s) return -1;                   /* torn line: no closing quote */
		if (*s == '"') { if (s[1] == '"') s++; else break; }
		if (k < sizeof e->text - 1) e->text[k++] = *s;
	}
	return (s[1] == 0 || s[1] == '\n' || s[1] == '\r') ? 0 : -1;
}

/* visit events.csv.(keep-1) ... events.csv.1, events.csv: oldest first. cb returns non-zero to stop. */
typedef int (*ev_cb)(const daemon_event_t *e, void *u);

static void csv_walk(ev_cb cb, void *u)
{
	char p[LP], line[LINE_LEN]; daemon_event_t e;
	for (int i = g.cfg.csv_keep - 1; i >= 0; i--) {
		cpath(p, EV_BASE, i);
		FILE *f = fopen(p, "r");
		if (!f) continue;
		while (fgets(line, sizeof line, f))
			if (parse_ev(line, &e) == 0 && cb(&e, u)) { fclose(f); return; }
		fclose(f);
	}
}

static int cb_max(const daemon_event_t *e, void *u)
{
	if (e->seq > *(uint64_t *)u) *(uint64_t *)u = e->seq;
	return 0;
}

typedef struct { uint64_t since; int max, n; daemon_event_t *out; } since_t;

static int cb_since(const daemon_event_t *e, void *u)
{
	since_t *s = u;
	if (e->seq <= s->since) return 0;
	s->out[s->n++] = *e;
	return s->n >= s->max;
}

static uint64_t csv_scan_max(void)
{
	uint64_t m = 0;
	csv_walk(cb_max, &m);
	return m;
}

static int csv_event(uint64_t seq, int64_t utc, uint8_t lvl, const char *code, const char *text)
{
	char line[LINE_LEN];
	ev_line(line, seq, utc, lvl, code, text);
	return csv_append(EV_BASE, EV_HDR, line, true);
}

static int csv_sample(const log_sample_t *s)
{
	char line[LINE_LEN];
	snprintf(line, sizeof line, "%lld,%d,%d,%u,%u,%d\n", (long long)s->utc, s->temp_c10, s->rh10,
	         (unsigned)s->outputs_mask, (unsigned)s->alarms_mask, (int)s->mode);
	return csv_append(SM_BASE, SM_HDR, line, false);
}

static void csv_prune(const char *base, int64_t cutoff)
{
	char p[LP]; struct stat st;
	for (int i = 1; i < g.cfg.csv_keep; i++) {
		cpath(p, base, i);
		if (stat(p, &st) == 0 && (int64_t)st.st_mtime < cutoff) unlink(p);
	}
}

/* ================= SQLite backend ================= */
#ifdef HAVE_SQLITE3

static const char SCHEMA_SQL[] =
	"PRAGMA journal_mode=WAL;"
	"PRAGMA synchronous=NORMAL;"
	"CREATE TABLE IF NOT EXISTS events(seq INTEGER PRIMARY KEY, utc INTEGER NOT NULL, level INTEGER NOT NULL, code TEXT NOT NULL, text TEXT NOT NULL);"
	"CREATE TABLE IF NOT EXISTS samples(utc INTEGER NOT NULL, temp_c10 INTEGER, rh10 INTEGER, outputs INTEGER, alarms INTEGER, mode INTEGER);"
	"CREATE INDEX IF NOT EXISTS events_utc ON events(utc);"
	"CREATE INDEX IF NOT EXISTS samples_utc ON samples(utc);";

static void sq_close(void)
{
	if (g.ins_ev) sqlite3_finalize(g.ins_ev);
	if (g.ins_sm) sqlite3_finalize(g.ins_sm);
	if (g.sel_ev) sqlite3_finalize(g.sel_ev);
	if (g.db) sqlite3_close(g.db);
	g.ins_ev = g.ins_sm = g.sel_ev = NULL; g.db = NULL;
}

static int sq_prepare_all(void)
{
	if (sqlite3_prepare_v2(g.db, "INSERT INTO events(seq,utc,level,code,text) VALUES(?1,?2,?3,?4,?5)", -1, &g.ins_ev, NULL) != SQLITE_OK) return -1;
	if (sqlite3_prepare_v2(g.db, "INSERT INTO samples(utc,temp_c10,rh10,outputs,alarms,mode) VALUES(?1,?2,?3,?4,?5,?6)", -1, &g.ins_sm, NULL) != SQLITE_OK) return -1;
	if (sqlite3_prepare_v2(g.db, "SELECT seq,utc,level,code,text FROM events WHERE seq>?1 ORDER BY seq LIMIT ?2", -1, &g.sel_ev, NULL) != SQLITE_OK) return -1;
	return 0;
}

static int sq_max_seq(uint64_t *m)
{
	sqlite3_stmt *s = NULL; int rc = -1;
	if (sqlite3_prepare_v2(g.db, "SELECT COALESCE(MAX(seq),0) FROM events", -1, &s, NULL) != SQLITE_OK) return -1;
	if (sqlite3_step(s) == SQLITE_ROW) { *m = (uint64_t)sqlite3_column_int64(s, 0); rc = 0; }
	sqlite3_finalize(s);
	return rc;
}

static int sq_open(void)
{
	char p[LP]; uint64_t m = 0;
	snprintf(p, sizeof p, "%s/poultry.db", g.dir);
	if (sqlite3_open_v2(p, &g.db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, NULL) != SQLITE_OK) { sq_close(); return -1; }
	sqlite3_busy_timeout(g.db, 500);          /* never block the loop for long */
	if (sqlite3_exec(g.db, SCHEMA_SQL, NULL, NULL, NULL) != SQLITE_OK || sq_prepare_all() < 0 || sq_max_seq(&m) < 0) { sq_close(); return -1; }
	g.seq = m;
	return 0;
}

static int sq_done(sqlite3_stmt *s)
{
	int rc = sqlite3_step(s);
	sqlite3_reset(s);
	sqlite3_clear_bindings(s);
	return rc == SQLITE_DONE ? 0 : -1;
}

static int sq_event(uint64_t seq, int64_t utc, uint8_t lvl, const char *code, const char *text)
{
	char c[CODE_MAX + 1], t[TEXT_MAX + 1];
	clean_code(c, code);
	snprintf(t, sizeof t, "%s", text ? text : "");
	sqlite3_bind_int64(g.ins_ev, 1, (sqlite3_int64)seq); sqlite3_bind_int64(g.ins_ev, 2, utc);
	sqlite3_bind_int64(g.ins_ev, 3, lvl); sqlite3_bind_text(g.ins_ev, 4, c, -1, SQLITE_STATIC);
	sqlite3_bind_text(g.ins_ev, 5, t, -1, SQLITE_STATIC);
	return sq_done(g.ins_ev);
}

static int sq_sample(const log_sample_t *s)
{
	sqlite3_bind_int64(g.ins_sm, 1, s->utc); sqlite3_bind_int64(g.ins_sm, 2, s->temp_c10);
	sqlite3_bind_int64(g.ins_sm, 3, s->rh10); sqlite3_bind_int64(g.ins_sm, 4, s->outputs_mask);
	sqlite3_bind_int64(g.ins_sm, 5, s->alarms_mask); sqlite3_bind_int64(g.ins_sm, 6, (int)s->mode);
	return sq_done(g.ins_sm);
}

static int sq_since(uint64_t since, int max, daemon_event_t *out)
{
	int n = 0;
	sqlite3_bind_int64(g.sel_ev, 1, (sqlite3_int64)since); sqlite3_bind_int64(g.sel_ev, 2, max);
	while (n < max && sqlite3_step(g.sel_ev) == SQLITE_ROW) {
		daemon_event_t *e = &out[n++];
		const char *c = (const char *)sqlite3_column_text(g.sel_ev, 3), *t = (const char *)sqlite3_column_text(g.sel_ev, 4);
		memset(e, 0, sizeof *e);
		e->seq = (uint64_t)sqlite3_column_int64(g.sel_ev, 0); e->utc = sqlite3_column_int64(g.sel_ev, 1);
		e->level = (uint8_t)sqlite3_column_int64(g.sel_ev, 2);
		snprintf(e->code, sizeof e->code, "%s", c ? c : ""); snprintf(e->text, sizeof e->text, "%s", t ? t : "");
	}
	sqlite3_reset(g.sel_ev); sqlite3_clear_bindings(g.sel_ev);
	return n;
}

/* the newest event is never deleted, so the seq high-water mark survives retention */
static void sq_prune(int64_t cutoff)
{
	char q[200];
	snprintf(q, sizeof q, "DELETE FROM samples WHERE utc<%lld;", (long long)cutoff);
	sqlite3_exec(g.db, q, NULL, NULL, NULL);
	snprintf(q, sizeof q, "DELETE FROM events WHERE utc<%lld AND seq<(SELECT MAX(seq) FROM events);", (long long)cutoff);
	sqlite3_exec(g.db, q, NULL, NULL, NULL);
	sqlite3_exec(g.db, "PRAGMA wal_checkpoint(PASSIVE);", NULL, NULL, NULL);
}
#endif /* HAVE_SQLITE3 */

/* ================= public API ================= */

static int csv_probe(void)
{
	char p[LP];
	cpath(p, EV_BASE, 0);
	int fd = open(p, O_RDWR | O_APPEND | O_CREAT, 0644);
	if (fd < 0) return -1;
	close(fd);
	return 0;
}

int logstore_open(const logstore_cfg_t *c)
{
	if (!c || !c->dir || strlen(c->dir) >= sizeof g.dir) return -1;
	if (g.backend != B_NONE) logstore_close();
	memset(&g, 0, sizeof g);
	snprintf(g.dir, sizeof g.dir, "%s", c->dir);
	g.cfg = *c; g.cfg.dir = g.dir;
	if (!g.cfg.csv_max_bytes) g.cfg.csv_max_bytes = 262144;
	if (!g.cfg.csv_keep) g.cfg.csv_keep = 4;
	if (!g.cfg.retention_days) g.cfg.retention_days = 30;
	if (mkdir(g.dir, 0755) < 0 && errno != EEXIST) return -1;
#ifdef HAVE_SQLITE3
	if (c->prefer_sqlite && sq_open() == 0) {
		uint64_t m = csv_scan_max();          /* continue after events written while on the CSV fallback */
		if (m > g.seq) g.seq = m;
		g.backend = B_SQLITE;
		return 0;
	}
#endif
	if (csv_probe() < 0) return -1;
	g.backend = B_CSV;
	g.seq = csv_scan_max();
	if (c->prefer_sqlite) log_event(1, "LOG_FALLBACK", "sqlite unavailable, using csv");
	return 0;
}

void logstore_close(void)
{
#ifdef HAVE_SQLITE3
	sq_close();
#endif
	g.backend = B_NONE;
}

uint64_t log_event(uint8_t level, const char *code, const char *text)
{
	uint64_t seq = g.seq + 1; int64_t utc = engine_utc_now(); int rc;
	if (g.backend == B_NONE) return 0;
#ifdef HAVE_SQLITE3
	if (g.backend == B_SQLITE) rc = sq_event(seq, utc, level, code, text); else
#endif
	rc = csv_event(seq, utc, level, code, text);
	if (rc < 0) { g.werr++; return 0; }
	g.seq = seq;
	return seq;
}

int log_events_since(uint64_t seq, int max, daemon_event_t *out)
{
	if (!out || max < 0 || g.backend == B_NONE) return -1;
	if (max == 0) return 0;
#ifdef HAVE_SQLITE3
	if (g.backend == B_SQLITE) return sq_since(seq, max, out);
#endif
	since_t s = { seq, max, 0, out };
	csv_walk(cb_since, &s);
	return s.n;
}

int logstore_sample(const log_sample_t *s)
{
	int rc;
	if (!s || g.backend == B_NONE) return -1;
#ifdef HAVE_SQLITE3
	if (g.backend == B_SQLITE) rc = sq_sample(s); else
#endif
	rc = csv_sample(s);
	if (rc < 0) { g.werr++; return -1; }
	return 0;
}

void logstore_housekeeping(int64_t now_utc)
{
	if (g.backend == B_NONE) return;
	if (g.hk_done && now_utc >= g.hk_last && now_utc - g.hk_last < HK_PERIOD_S) return;
	g.hk_done = true; g.hk_last = now_utc;
	int64_t cutoff = now_utc - (int64_t)g.cfg.retention_days * 86400;
#ifdef HAVE_SQLITE3
	if (g.backend == B_SQLITE) sq_prune(cutoff);
#endif
	csv_prune(EV_BASE, cutoff);               /* rotated CSV files only; the current file is never deleted */
	csv_prune(SM_BASE, cutoff);
}

uint32_t logstore_write_errors(void) { return g.werr; }
uint64_t logstore_last_seq(void) { return g.seq; }
const char *logstore_backend_name(void) { return g.backend == B_SQLITE ? "sqlite" : (g.backend == B_CSV ? "csv" : "none"); }
