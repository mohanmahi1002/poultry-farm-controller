/* STUB of Part 1 engine_time. */
#include <time.h>
#include "engine_time.h"
static int64_t def_now(void) { return (int64_t)time(NULL); }
int64_t (*engine_utc_now)(void) = def_now;
