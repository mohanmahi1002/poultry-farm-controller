#ifndef HAL_MODBUS_RTU_H
#define HAL_MODBUS_RTU_H
/* ASSUMED API (stub). Real daemon/hal/modbus_rtu.h was not provided. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef struct { char name[24]; bool valid; double temp_c; double rh_pct; uint32_t age_s; } hal_sensor_t;
typedef struct mb mb_t;
mb_t *mb_load_config(const char *path, bool allow_todo, char *err, size_t en);   /* NULL on error; err names a TODO_USER field */
int   mb_poll(mb_t *m, hal_sensor_t *out, int max);                               /* count, <0 error; non-blocking-ish, bounded timeouts */
void  mb_close(mb_t *m);
#endif
