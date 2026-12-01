/* engine_time.c - one injectable UTC clock for the whole engine (tests replace the pointer). */
#include "engine_time.h"
#include <time.h>

static int64_t real_now(void) { return (int64_t)time(NULL); }

int64_t (*engine_utc_now)(void) = real_now;
