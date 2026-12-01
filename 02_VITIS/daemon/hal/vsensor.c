#include "vsensor.h"
#include "hal_json.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAXP 128
#define MAXD 16
typedef struct { double t, v; } pt_t;
struct vsensor { pt_t temp[MAXP], rh[MAXP]; int nt, nh; bool loop; double dro[MAXD][2]; int nd; };

static int load_pts(const jv_t *a, pt_t *p, char *err, size_t el, const char *what)
{
	int n = 0;
	for (size_t i = 0; i < jlen(a); i++) {
		const jv_t *e = jat(a, i); const jv_t *t = jat(e, 0), *v = jat(e, 1);
		if (n >= MAXP || !t || !v || t->t != J_NUM || v->t != J_NUM || (n && t->num <= p[n - 1].t)) {
			snprintf(err, el, "%s[%zu]: need [t_s,value] with ascending t (max %d points)", what, i, MAXP); return -1; }
		p[n].t = t->num; p[n].v = v->num; n++;
	}
	return n;
}
vsensor_t *vsensor_load(const char *path, char *err, size_t el)
{
	jv_t *r = json_load(path, err, el); if (!r) return NULL;
	vsensor_t *v = calloc(1, sizeof *v); if (!v) { json_free(r); return NULL; }
	v->nt = load_pts(jget(r, "temp"), v->temp, err, el, "temp"); v->nh = load_pts(jget(r, "rh"), v->rh, err, el, "rh");
	bool lp = false; cfg_bool(r, "loop", &lp); v->loop = lp;
	const jv_t *d = jget(r, "dropouts");
	for (size_t i = 0; i < jlen(d) && v->nd < MAXD; i++) {
		const jv_t *a = jat(d, 0 + i), *f = jat(a, 0), *t = jat(a, 1);
		if (!f || !t) continue;
		v->dro[v->nd][0] = f->num; v->dro[v->nd][1] = t->num; v->nd++;
	}
	json_free(r);
	if (v->nt <= 0) { if (v->nt == 0) snprintf(err, el, "script has no temp points"); free(v); return NULL; }
	if (v->nh < 0) { free(v); return NULL; }
	return v;
}
vsensor_t *vsensor_ramp(int from, int to, unsigned sec, bool loop)
{
	vsensor_t *v = calloc(1, sizeof *v); if (!v) return NULL;
	v->temp[0] = (pt_t){ 0, from }; v->temp[1] = (pt_t){ sec ? sec : 1, to }; v->nt = 2;
	v->rh[0] = (pt_t){ 0, 500 }; v->nh = 1; v->loop = loop; return v;
}
static double interp(const pt_t *p, int n, double t)
{
	if (n == 0) return 0;
	if (t <= p[0].t) return p[0].v;
	for (int i = 1; i < n; i++) if (t <= p[i].t) return p[i - 1].v + (p[i].v - p[i - 1].v) * (t - p[i - 1].t) / (p[i].t - p[i - 1].t);
	return p[n - 1].v;
}
void vsensor_get(const vsensor_t *v, uint32_t now_ms, hal_sensor_t *o)
{
	memset(o, 0, sizeof *o); double t = now_ms / 1000.0;
	double end = v->temp[v->nt - 1].t; if (v->nh && v->rh[v->nh - 1].t > end) end = v->rh[v->nh - 1].t;
	if (v->loop && end > 0) t = fmod(t, end);
	o->temp_dC = (int16_t)lround(interp(v->temp, v->nt, t)); o->rh_dPct = (int16_t)lround(interp(v->rh, v->nh, t));
	o->temp_valid = true; o->rh_valid = v->nh > 0; o->valid = true; o->age_s = 0;
	for (int i = 0; i < v->nd; i++) if (t >= v->dro[i][0] && t < v->dro[i][1]) {   /* scripted sensor loss */
		o->temp_valid = o->rh_valid = o->valid = false; o->age_s = (uint32_t)(t - v->dro[i][0]); o->last_err = -2; }
}
void vsensor_free(vsensor_t *v) { free(v); }
