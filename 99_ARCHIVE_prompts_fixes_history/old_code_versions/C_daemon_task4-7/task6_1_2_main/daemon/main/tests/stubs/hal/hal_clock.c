#include <stdlib.h>
#include "hal_clock.h"
#include "engine_time.h"
struct hal_clock { bool forced_ok, ok; };
hal_clock_t *clock_open(char *err, size_t en) { (void)err; (void)en; hal_clock_t *c = calloc(1, sizeof *c); if (c) c->forced_ok = true; return c; }
int clock_update(hal_clock_t *c) { c->ok = c->forced_ok && engine_utc_now() > 1577836800LL; return 0; }
bool clock_ok(const hal_clock_t *c) { return c->ok; }
void clock_close(hal_clock_t *c) { free(c); }
void clock_stub_set_ok(hal_clock_t *c, bool ok) { c->forced_ok = ok; }
