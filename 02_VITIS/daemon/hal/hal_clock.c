#define _GNU_SOURCE
#include "hal_clock.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <linux/i2c-dev.h>

uint32_t clock_mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u); }
int64_t clock_utc_now(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec; }

static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
	y -= m <= 2; int64_t era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
	unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int64_t)doe - 719468;
}
static void civil_from_days(int64_t z, civil_t *c)
{
	z += 719468; int64_t era = (z >= 0 ? z : z - 146096) / 146097; unsigned doe = (unsigned)(z - era * 146097);
	unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; int64_t y = (int64_t)yoe + era * 400;
	unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100); unsigned mp = (5 * doy + 2) / 153;
	unsigned d = doy - (153 * mp + 2) / 5 + 1; unsigned m = mp + (mp < 10 ? 3 : -9);
	c->year = (int)(y + (m <= 2)); c->mon = (int)m; c->day = (int)d;
}
int64_t clock_civil_to_epoch(const civil_t *c)
{ return days_from_civil(c->year, (unsigned)c->mon, (unsigned)c->day) * 86400 + c->hour * 3600 + c->min * 60 + c->sec; }
static void from_epoch(int64_t t, civil_t *c)
{
	int64_t days = t >= 0 ? t / 86400 : -((-t + 86399) / 86400); int64_t rem = t - days * 86400;
	civil_from_days(days, c); c->hour = (int)(rem / 3600); c->min = (int)(rem % 3600 / 60); c->sec = (int)(rem % 60);
}
#define IST_OFFSET 19800
void clock_utc_to_ist(int64_t utc, civil_t *o) { from_epoch(utc + IST_OFFSET, o); }
uint16_t clock_ist_minute_of_day(int64_t utc) { civil_t c; clock_utc_to_ist(utc, &c); return (uint16_t)(c.hour * 60 + c.min); }

void clock_init(hal_clock_t *c, const char *dev, uint8_t addr)
{
	memset(c, 0, sizeof *c); snprintf(c->i2c_dev, sizeof c->i2c_dev, "%s", dev ? dev : ""); c->addr = addr ? addr : 0x68;
	c->min_epoch = 1735689600; /* 2025-01-01 */ c->max_skew_s = 300;
}
static int i2c_xfer(hal_clock_t *c, uint8_t reg, uint8_t *buf, size_t n, bool wr)
{
	int fd = open(c->i2c_dev, O_RDWR); if (fd < 0) return -errno; int rc = 0; struct stat st;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {                 /* test mode: file image of the register map */
		ssize_t r = wr ? pwrite(fd, buf, n, reg) : pread(fd, buf, n, reg); if (r != (ssize_t)n) rc = -EIO;
	} else if (ioctl(fd, I2C_SLAVE_FORCE, c->addr) < 0) rc = -errno;   /* FORCE: kernel rtc-ds1307 may already own 0x68 */
	else if (wr) { uint8_t t[16]; if (n > 15) rc = -EINVAL; else { t[0] = reg; memcpy(t + 1, buf, n); rc = write(fd, t, n + 1) == (ssize_t)(n + 1) ? 0 : -EIO; } }
	else rc = (write(fd, &reg, 1) == 1 && read(fd, buf, n) == (ssize_t)n) ? 0 : -EIO;
	close(fd); return rc;
}
static int bcd(uint8_t b) { return (b >> 4) * 10 + (b & 15); }
static uint8_t tobcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
int rtc_read(hal_clock_t *c, int64_t *utc, bool *osf)
{
	if (!c->i2c_dev[0]) return -ENODEV;
	uint8_t r[7], st; int e = i2c_xfer(c, 0x00, r, 7, false); if (e) return e;
	e = i2c_xfer(c, 0x0F, &st, 1, false); if (e) return e;
	civil_t t; t.sec = bcd(r[0] & 0x7F); t.min = bcd(r[1] & 0x7F);
	if (r[2] & 0x40) { t.hour = bcd(r[2] & 0x1F) % 12 + ((r[2] & 0x20) ? 12 : 0); } else t.hour = bcd(r[2] & 0x3F);
	t.day = bcd(r[4] & 0x3F); t.mon = bcd(r[5] & 0x1F); t.year = 2000 + bcd(r[6]);
	if (t.sec > 59 || t.min > 59 || t.hour > 23 || t.day < 1 || t.day > 31 || t.mon < 1 || t.mon > 12) return -EBADMSG;
	int64_t v = clock_civil_to_epoch(&t); if (c->rtc_is_ist) v -= IST_OFFSET;
	*utc = v; if (osf) *osf = (st & 0x80) != 0; return 0;
}
int rtc_write(hal_clock_t *c, int64_t utc)
{
	if (!c->i2c_dev[0]) return -ENODEV;
	civil_t t; from_epoch(c->rtc_is_ist ? utc + IST_OFFSET : utc, &t);
	if (t.year < 2000 || t.year > 2099) return -ERANGE;
	int64_t days = clock_civil_to_epoch(&t) / 86400; int dow = (int)((days + 4) % 7); if (dow < 0) dow += 7;   /* 1970-01-01 = Thu */
	uint8_t r[7] = { tobcd(t.sec), tobcd(t.min), tobcd(t.hour), (uint8_t)(dow + 1), tobcd(t.day), tobcd(t.mon), tobcd(t.year - 2000) };
	int e = i2c_xfer(c, 0x00, r, 7, true); if (e) return e;
	uint8_t st; e = i2c_xfer(c, 0x0F, &st, 1, false); if (e) return e;
	st &= (uint8_t)~0x80; return i2c_xfer(c, 0x0F, &st, 1, true);   /* clear oscillator-stop flag */
}
void clock_update(hal_clock_t *c)
{
	int64_t now = clock_utc_now(); bool plausible = now >= c->min_epoch;
	c->rtc_read_ok = false; c->rtc_osf = false; c->skew_s = 0;
	if (!c->i2c_dev[0]) { c->clock_ok = plausible; return; }
	int64_t r; bool osf = false;
	if (rtc_read(c, &r, &osf) == 0) { c->rtc_read_ok = true; c->rtc_osf = osf; c->rtc_utc = r; c->skew_s = now - r; }
	int64_t sk = c->skew_s < 0 ? -c->skew_s : c->skew_s;
	c->clock_ok = plausible && c->rtc_read_ok && !c->rtc_osf && sk <= c->max_skew_s;
}
int clock_set_system(int64_t utc)
{
    time_t tv = (time_t)utc;
    /* A 32-bit signed time_t cannot represent the full 2025..2099 contract range.
     * Detect narrowing before calling clock_settime; never wrap into 1901. */
    if (((time_t)-1 < (time_t)0 && (int64_t)tv != utc) ||
        ((time_t)-1 > (time_t)0 && (utc < 0 || (uint64_t)tv != (uint64_t)utc)))
        return -EOVERFLOW;
    struct timespec t = { tv, 0 };
    return clock_settime(CLOCK_REALTIME, &t) ? -errno : 0;
}
