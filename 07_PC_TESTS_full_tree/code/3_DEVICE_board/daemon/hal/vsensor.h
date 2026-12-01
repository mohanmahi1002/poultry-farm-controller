/* Virtual sensor for simulator mode: piecewise-linear scripted ramps. */
#ifndef HAL_VSENSOR_H
#define HAL_VSENSOR_H
#include "hal_types.h"
#include <stddef.h>
typedef struct vsensor vsensor_t;
/* script: {"temp":[[t_s,dC],...], "rh":[[t_s,dPct],...], "loop":true, "dropouts":[[from_s,to_s],...]} */
vsensor_t *vsensor_load(const char *path, char *err, size_t el);
vsensor_t *vsensor_ramp(int from_dC, int to_dC, unsigned seconds, bool loop);   /* convenience, constant 50.0 %RH */
void vsensor_get(const vsensor_t *v, uint32_t now_ms, hal_sensor_t *out);        /* now_ms relative to start */
void vsensor_free(vsensor_t *v);
#endif
