#ifndef HAL_VSENSOR_H
#define HAL_VSENSOR_H
/* ASSUMED API (stub). Script = CSV lines "t_s,temp_c,rh_pct[,valid]" (# comments), linear interpolation. */
#include "modbus_rtu.h"
typedef struct vsensor vsensor_t;
vsensor_t *vsensor_open(const char *script_path, char *err, size_t en);
int vsensor_poll(vsensor_t *v, uint32_t t_s, hal_sensor_t *out, int max);
void vsensor_close(vsensor_t *v);
#endif
