#include <stdlib.h>
#include "watchdog.h"
struct wd { int unused; };
wd_t *wd_open(const char *device, uint32_t timeout_s, char *err, size_t en) { (void)device; (void)timeout_s; (void)err; (void)en; return calloc(1, sizeof(struct wd)); }
int wd_kick(wd_t *w) { (void)w; return 0; }
void wd_close(wd_t *w, bool disarm) { (void)disarm; free(w); }
