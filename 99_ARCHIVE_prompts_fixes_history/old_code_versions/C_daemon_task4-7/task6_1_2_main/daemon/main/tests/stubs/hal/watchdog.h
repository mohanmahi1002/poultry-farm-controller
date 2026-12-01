#ifndef HAL_WATCHDOG_H
#define HAL_WATCHDOG_H
/* ASSUMED API (stub). */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef struct wd wd_t;
wd_t *wd_open(const char *device, uint32_t timeout_s, char *err, size_t en);
int   wd_kick(wd_t *w);
void  wd_close(wd_t *w, bool disarm);
#endif
