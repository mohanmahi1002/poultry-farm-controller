/* Monotonic time, UTC->IST (UTC+05:30, no DST), DS3231 on I2C, clock_ok flag. */
#ifndef HAL_CLOCK_H
#define HAL_CLOCK_H
#include <stdbool.h>
#include <stdint.h>
typedef struct { int year, mon, day, hour, min, sec; } civil_t;
typedef struct {
	char i2c_dev[64];           /* e.g. /dev/i2c-0 ("" = no RTC). A regular file is accepted for tests. */
	uint8_t addr;               /* 0x68 */
	bool rtc_is_ist;            /* false: RTC holds UTC (assumed) */
	int64_t min_epoch;          /* system time before this is "not set" (default 2025-01-01 UTC) */
	int64_t max_skew_s;         /* allowed |system - rtc| for clock_ok (default 300) */
	bool rtc_read_ok, rtc_osf;  /* results of the last clock_update */
	int64_t rtc_utc, skew_s;
	bool clock_ok;
} hal_clock_t;
uint32_t clock_mono_ms(void);                       /* CLOCK_MONOTONIC, never jumps with settime */
int64_t clock_utc_now(void);                        /* seconds since 1970 (system clock) */
void clock_utc_to_ist(int64_t utc, civil_t *out);
uint16_t clock_ist_minute_of_day(int64_t utc);
int64_t clock_civil_to_epoch(const civil_t *c);
void clock_init(hal_clock_t *c, const char *i2c_dev, uint8_t addr);
int rtc_read(hal_clock_t *c, int64_t *utc, bool *osf);     /* 0 ok, <0 errno; DS3231 regs 0x00..0x06, status 0x0F */
int rtc_write(hal_clock_t *c, int64_t utc);                /* sets time and clears OSF */
/* clock_ok = system time plausible AND (no RTC configured OR (RTC readable, OSF clear, skew <= max)). */
void clock_update(hal_clock_t *c);
int clock_set_system(int64_t utc);                         /* needs root; used only on explicit request */
#endif
