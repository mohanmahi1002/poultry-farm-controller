#ifndef HAL_CLOCK_H
#define HAL_CLOCK_H
/* ASSUMED API (stub): HAL clock supplies VALIDITY only; UTC comes from engine_utc_now. */
#include <stdbool.h>
#include <stddef.h>
typedef struct hal_clock hal_clock_t;
hal_clock_t *clock_open(char *err, size_t en);
int  clock_update(hal_clock_t *c);
bool clock_ok(const hal_clock_t *c);
void clock_close(hal_clock_t *c);
void clock_stub_set_ok(hal_clock_t *c, bool ok);   /* stub-only test hook */
#endif
