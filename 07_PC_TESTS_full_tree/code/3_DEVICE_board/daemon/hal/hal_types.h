#ifndef HAL_TYPES_H
#define HAL_TYPES_H
#include <stdint.h>
#include <stdbool.h>
/* Same units as core: temp 0.1 degC, rh 0.1 %RH. */
typedef struct {
	int16_t temp_dC, rh_dPct;
	bool temp_valid, rh_valid;
	bool valid;        /* temp_valid AND fresh (age_s <= stale_s) */
	uint32_t age_s;    /* age of last good temperature; UINT32_MAX = never read */
	int last_err;      /* last transport error (MB_*), 0 = ok */
} hal_sensor_t;
#endif
