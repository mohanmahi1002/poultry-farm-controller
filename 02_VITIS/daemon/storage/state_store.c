/* state_store.c - small persistent state so a reboot resumes AUTO. core_state_t is never stored. */
#define _POSIX_C_SOURCE 200809L
#include "state_store.h"
#include "atomic_file.h"
#include "hal_json.h"
#include "json_out.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STATE_FILE "state.json"
#define STATE_VERSION 2
#define STATE_MAX_FILE 8192
#define OV_INDEX_MAX 15
#define AGE_MAX 65535

int state_test_crash_after_tmp;     /* test hook, like settings_test_crash_after_tmp (not in the header) */

static const char *const out_names[] = { "fan", "pad", "heater", "light" };

void state_defaults(persist_state_t *p)
{
	memset(p, 0, sizeof *p);
	p->version = STATE_VERSION;
	p->mode = MODE_AUTO;
	p->mode_source = SRC_AUTO;
}

/* ---- JSON out ---- */

static int to_json(const persist_state_t *p, char *buf, size_t n)
{
	jw_t w;
	jw_init(&w, buf, n);
	jw_obj_begin(&w, NULL);
	jw_int(&w, "version", STATE_VERSION);
	jw_str(&w, "mode", p->mode == MODE_MANUAL ? "manual" : "auto");
	jw_int(&w, "mode_source", p->mode_source);
	jw_int(&w, "mode_expiry_utc", p->mode_expiry_utc);
	jw_int(&w, "batch_start_utc", p->batch_start_utc);
	jw_int(&w, "last_age_days", p->last_age_days);
	jw_uint(&w, "revision", p->revision);
	jw_uint(&w, "boot_count", p->boot_count);
	jw_bool(&w, "clean_shutdown", p->clean_shutdown);
	jw_int(&w, "lead_fan", p->lead_fan);
	jw_arr_begin(&w, "overrides");
	for (unsigned i = 0; i < p->n_ov && i < STATE_MAX_OVERRIDES; i++) {
		const saved_override_t *o = &p->ov[i];
		jw_obj_begin(&w, NULL);
		jw_str(&w, "out", out_names[(unsigned)o->out & 3u]);
		jw_int(&w, "index", o->index);
		jw_bool(&w, "on", o->on);
		jw_int(&w, "source", o->source);
		jw_int(&w, "expiry_utc", o->expiry_utc);
		jw_obj_end(&w);
	}
	jw_arr_end(&w);
	jw_obj_end(&w);
	return jw_finish(&w);
}

/* ---- JSON in: anything out of range or mistyped = corrupt file (never clamp persistent state) ---- */

static int get_int(const jv_t *o, const char *key, int64_t lo, int64_t hi, int64_t *out)
{
	const jv_t *v = jget(o, key);
	if (!v) return 0;                         /* missing keeps the default */
	if (v->t != J_NUM || !isfinite(v->num) || v->num != floor(v->num) || v->num < (double)lo || v->num > (double)hi) return -1;
	*out = (int64_t)v->num;
	return 0;
}

static int get_bool(const jv_t *o, const char *key, bool *out)
{
	const jv_t *v = jget(o, key);
	if (!v) return 0;
	if (v->t != J_BOOL) return -1;
	*out = v->b;
	return 0;
}

static cmd_source_t source_from_disk(int64_t src, int version)
{
	if (version >= 2) return (cmd_source_t)src;
	/* v1: 0 AUTO, 1 SCHEDULE, 2 CLOUD, 3 LOCAL. */
	switch (src) {
	case 0: case 1: return SRC_LOCAL_AUTO;
	case 2: return SRC_ONLINE_WEB;
	case 3: return SRC_UART_HMI;
	default: return SRC_LOCAL_AUTO;
	}
}

static int parse_override(const jv_t *o, saved_override_t *s, bool *keep, int version)
{
	int64_t idx = 0, src = 0, exp = 0; const jv_t *k = jget(o, "out"); int out = -1;
	if (o->t != J_OBJ || !k || k->t != J_STR || !k->str) return -1;
	for (int i = 0; i < 4; i++) if (!strcmp(k->str, out_names[i])) out = i;
	if (out < 0) return -1;
	memset(s, 0, sizeof *s);
	s->out = (out_kind_t)out;
	if (get_int(o, "index", 0, OV_INDEX_MAX, &idx) < 0 || get_int(o, "source", 0, 3, &src) < 0) return -1;
	if (get_int(o, "expiry_utc", 0, INT64_C(1) << 52, &exp) < 0 || get_bool(o, "on", &s->on) < 0) return -1;
	s->index = (uint8_t)idx; s->source = source_from_disk(src, version); s->expiry_utc = exp;
	*keep = exp > 0;                          /* an override without expiry would be "forever": drop it */
	return 0;
}

static int parse_overrides(const jv_t *root, persist_state_t *p, int version)
{
	const jv_t *a = jget(root, "overrides");
	if (!a) return 0;
	if (a->t != J_ARR || a->n > STATE_MAX_OVERRIDES) return -1;
	for (size_t i = 0; i < a->n; i++) {
		saved_override_t s; bool keep = false;
		if (parse_override(a->items[i], &s, &keep, version) < 0) return -1;
		if (keep) p->ov[p->n_ov++] = s;
	}
	return 0;
}

static int parse_scalars(const jv_t *root, persist_state_t *p)
{
	int64_t ver = STATE_VERSION, src = 0, age = 0, rev = 0, boot = 0, lead = 0; const jv_t *m = jget(root, "mode");
	if (get_int(root, "version", 1, STATE_VERSION, &ver) < 0) return -1;   /* newer than known = unusable */
	if (m) {
		if (m->t != J_STR || !m->str) return -1;
		if (!strcmp(m->str, "manual")) p->mode = MODE_MANUAL;
		else if (!strcmp(m->str, "auto")) p->mode = MODE_AUTO;
		else return -1;
	}
	if (get_int(root, "mode_source", 0, 3, &src) < 0 || get_int(root, "mode_expiry_utc", 0, INT64_C(1) << 52, &p->mode_expiry_utc) < 0) return -1;
	if (get_int(root, "batch_start_utc", 0, INT64_C(1) << 52, &p->batch_start_utc) < 0 || get_int(root, "last_age_days", 0, AGE_MAX, &age) < 0) return -1;
	if (get_int(root, "revision", 0, UINT32_MAX, &rev) < 0 || get_int(root, "boot_count", 0, UINT32_MAX, &boot) < 0) return -1;
	if (get_int(root, "lead_fan", 0, OV_INDEX_MAX, &lead) < 0 || get_bool(root, "clean_shutdown", &p->clean_shutdown) < 0) return -1;
	p->mode_source = source_from_disk(src, (int)ver); p->last_age_days = (int32_t)age; p->revision = (uint32_t)rev;
	p->boot_count = (uint32_t)boot; p->lead_fan = (uint8_t)lead; p->version = STATE_VERSION;
	return 0;
}

static int from_json(const char *text, persist_state_t *out)
{
	persist_state_t p; char err[96] = { 0 };
	jv_t *root = json_parse(text, err, sizeof err);
	if (!root) return -1;
	state_defaults(&p);
	int rc = (root->t == J_OBJ && parse_scalars(root, &p) == 0 && parse_overrides(root, &p, (int)(jget(root, "version") ? jget(root, "version")->num : 1)) == 0) ? 0 : -1;
	json_free(root);
	if (rc) return -1;
	if (p.mode == MODE_MANUAL && p.mode_expiry_utc <= 0) { p.mode = MODE_AUTO; p.mode_source = SRC_AUTO; }   /* MANUAL is never forever */
	*out = p;
	return 0;
}

/* ---- files ---- */

static int try_file(const char *dir, const char *suffix, persist_state_t *p)
{
	static char buf[STATE_MAX_FILE + 1];
	char path[AF_PATH]; size_t n;
	int k = snprintf(path, sizeof path, "%s/%s%s", dir, STATE_FILE, suffix);
	if (k < 0 || k >= (int)sizeof path) return -1;
	if (af_read(path, buf, sizeof buf, &n) < 0) return -1;
	return from_json(buf, p);
}

int state_load(const char *dir, persist_state_t *p)
{
	persist_state_t t;
	if (dir) {
		if (try_file(dir, "", &t) == 0) { *p = t; return 0; }
		if (try_file(dir, ".bak", &t) == 0) { *p = t; return 1; }
	}
	state_defaults(p);
	return 2;
}

static int check_content(const char *d, size_t n)
{
	persist_state_t t;
	(void)n;
	return from_json(d, &t);
}

int state_save(const char *dir, const persist_state_t *p)
{
	char buf[STATE_MAX_FILE];
	if (!dir || !p || p->n_ov > STATE_MAX_OVERRIDES) return -1;
	int n = to_json(p, buf, sizeof buf);
	if (n < 0) return -1;
	return af_write(dir, STATE_FILE, buf, (size_t)n, check_content, &state_test_crash_after_tmp);
}

/* ---- expiry and age ---- */

int state_prune_expired(persist_state_t *p, int64_t now_utc)
{
	unsigned before = p->n_ov, keep = 0;
	for (unsigned i = 0; i < p->n_ov; i++)
		if (p->ov[i].expiry_utc > now_utc) p->ov[keep++] = p->ov[i];
	for (unsigned i = keep; i < before; i++) memset(&p->ov[i], 0, sizeof p->ov[i]);
	p->n_ov = (uint8_t)keep;
	/* MANUAL ends when its own expiry passed, or when every saved override expired during the downtime */
	if (p->mode == MODE_MANUAL && (p->mode_expiry_utc <= now_utc || (before > 0 && keep == 0))) {
		p->mode = MODE_AUTO; p->mode_source = SRC_AUTO; p->mode_expiry_utc = 0;
	}
	return (int)(before - keep);
}

int32_t compute_age_days(int64_t batch_start_utc, int64_t now_utc, bool clock_ok, int32_t last_age_days, bool *held)
{
	int64_t d;
	if (held) *held = false;
	if (!clock_ok) { if (held) *held = true; return last_age_days; }   /* no trustworthy clock: never jump */
	if (batch_start_utc <= 0 || now_utc < batch_start_utc) return 0;   /* no batch yet, or batch starts in the future */
	d = (now_utc - batch_start_utc) / 86400;
	return d > AGE_MAX ? AGE_MAX : (int32_t)d;
}
