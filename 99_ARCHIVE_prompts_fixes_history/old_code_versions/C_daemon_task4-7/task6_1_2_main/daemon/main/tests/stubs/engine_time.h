#ifndef ENGINE_TIME_H
#define ENGINE_TIME_H
#include <stdint.h>
extern int64_t (*engine_utc_now)(void);     /* default: time(NULL) */
#endif
