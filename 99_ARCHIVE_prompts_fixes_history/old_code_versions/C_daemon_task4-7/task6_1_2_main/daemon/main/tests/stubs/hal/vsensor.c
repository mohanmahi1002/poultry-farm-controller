#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vsensor.h"
typedef struct { uint32_t t; double temp, rh; bool valid; } row_t;
struct vsensor { row_t r[256]; int n; };
vsensor_t *vsensor_open(const char *path, char *err, size_t en)
{
	FILE *f = fopen(path, "r"); char line[128]; vsensor_t *v;
	if (!f) { snprintf(err, en, "cannot open vsensor script %s", path); return NULL; }
	v = calloc(1, sizeof *v);
	while (v && fgets(line, sizeof line, f) && v->n < 256) {
		unsigned t; double a, b; int ok = 1;
		if (line[0] == '#') continue;
		if (sscanf(line, "%u,%lf,%lf,%d", &t, &a, &b, &ok) < 3) continue;
		v->r[v->n++] = (row_t){ t, a, b, ok != 0 };
	}
	fclose(f);
	if (!v || v->n == 0) { snprintf(err, en, "vsensor script %s has no rows", path); free(v); return NULL; }
	return v;
}
int vsensor_poll(vsensor_t *v, uint32_t t, hal_sensor_t *out, int max)
{
	int i = 0; row_t cur; double temp, rh;
	if (max < 1) return 0;
	while (i + 1 < v->n && v->r[i + 1].t <= t) i++;
	cur = v->r[i]; temp = cur.temp; rh = cur.rh;
	if (cur.valid && i + 1 < v->n && v->r[i + 1].valid && v->r[i + 1].t > cur.t) {
		double k = (double)(t - cur.t) / (double)(v->r[i + 1].t - cur.t);
		temp += (v->r[i + 1].temp - cur.temp) * k; rh += (v->r[i + 1].rh - cur.rh) * k;
	}
	memset(out, 0, sizeof *out);
	snprintf(out->name, sizeof out->name, "sim1");
	out->valid = cur.valid; out->temp_c = temp; out->rh_pct = rh; out->age_s = 0;
	return 1;
}
void vsensor_close(vsensor_t *v) { free(v); }
