#define _GNU_SOURCE
#include "modbus_rtu.h"
#include "hal_json.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <linux/serial.h>

typedef enum { DIR_NONE, DIR_KERNEL, DIR_GPIO } dir_t;
typedef struct { bool used; int reg; double scale, offset; bool is_signed; double min, max; int ninv; uint16_t inv[4]; } field_t;
typedef struct {
	char name[32]; bool complete; uint8_t slave, func; field_t t, h; uint32_t stale_s;
	bool have_t, have_h; int16_t last_t, last_h; uint32_t t_ms, h_ms; int err;
} sens_t;
struct mb {
	char dev[64]; int baud, stop, timeout_ms, retries, fd, last_exc; char parity; dir_t dir; char de_name[32]; int pre_us, post_us;
	mb_de_fn de; void *de_ctx; sens_t s[MB_MAX_SENSORS]; int ns;
};

uint16_t mb_crc16(const uint8_t *b, size_t n)
{
	uint16_t crc = 0xFFFF;
	while (n--) { crc ^= *b++; for (int i = 0; i < 8; i++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1); }
	return crc;
}
const char *mb_strerr(int e)
{
	switch (e) {
	case MB_OK: return "ok"; case MB_ERR_IO: return "i/o error"; case MB_ERR_TIMEOUT: return "timeout";
	case MB_ERR_CRC: return "crc error"; case MB_ERR_SHORT: return "short/garbled frame"; case MB_ERR_EXC: return "slave exception";
	case MB_ERR_MISMATCH: return "unexpected slave/function"; case MB_ERR_CONSOLE: return "refusing console tty";
	case MB_ERR_CFG: return "bad config"; case MB_ERR_UNCONFIGURED: return "sensor config incomplete (TODO_USER)";
	}
	return "unknown";
}

bool mb_is_console_tty(const char *dev)
{
	char real[PATH_MAX]; const char *d = realpath(dev, real) ? real : dev;
	const char *b = strrchr(d, '/'); b = b ? b + 1 : d;
	if (!strcmp(b, "ttyPS0") || !strcmp(b, "console") || !strcmp(b, "tty0")) return true;
	FILE *f = fopen("/proc/cmdline", "r");
	if (f) {
		char line[1024] = ""; if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f);
		for (char *p = strstr(line, "console="); p; p = strstr(p + 1, "console=")) {
			char name[32]; size_t n = strcspn(p + 8, ", \n"); if (n >= sizeof name) n = sizeof name - 1;
			memcpy(name, p + 8, n); name[n] = 0;
			if (!strcmp(name, b)) return true;
		}
	}
	return false;
}

static int need(const jv_t *j, const char *key, double *d, bool allow_todo, bool *complete, char *err, size_t el, int si, const char *what)
{
	int r = cfg_dbl(j, key, d);
	if (r == CFG_OK) return 0;
	if (allow_todo && (r == CFG_TODO || r == CFG_MISSING)) { *complete = false; return 1; }
	snprintf(err, el, "sensors[%d].%s.%s is %s - fill it in (never guessed)", si, what, key,
	         r == CFG_TODO ? "TODO_USER" : r == CFG_MISSING ? "missing" : "invalid");
	return -1;
}
static int load_field(const jv_t *j, const char *what, field_t *f, bool allow_todo, bool *complete, char *err, size_t el, int si)
{
	if (!j) { f->used = false; return 0; }
	f->used = true; double d; int r;
	r = need(j, "reg", &d, allow_todo, complete, err, el, si, what); if (r < 0) return -1;
	if (r == 0) { if (d < 0 || d > 0xFFFF) { snprintf(err, el, "sensors[%d].%s.reg out of range", si, what); return -1; } f->reg = (int)d; }
	r = need(j, "scale", &d, allow_todo, complete, err, el, si, what); if (r < 0) return -1; if (r == 0) f->scale = d;
	r = cfg_dbl(j, "offset", &d); if (r == CFG_TODO && !allow_todo) { snprintf(err, el, "sensors[%d].%s.offset is TODO_USER", si, what); return -1; }
	f->offset = r == CFG_OK ? d : 0; if (r == CFG_TODO) *complete = false;
	bool b = true; r = cfg_bool(j, "signed", &b); f->is_signed = r == CFG_OK ? b : true;
	r = cfg_dbl(j, "min", &d); f->min = r == CFG_OK ? d : -1e9;
	r = cfg_dbl(j, "max", &d); f->max = r == CFG_OK ? d : 1e9;
	const jv_t *inv = jget(j, "invalid_raw");
	for (size_t i = 0; i < jlen(inv) && f->ninv < 4; i++) { const jv_t *x = jat(inv, i); if (x && x->t == J_NUM) f->inv[f->ninv++] = (uint16_t)(int)x->num; }
	return 0;
}

mb_t *mb_load_config(const char *path, bool allow_todo, char *err, size_t el)
{
	jv_t *root = json_load(path, err, el); if (!root) return NULL;
	mb_t *m = calloc(1, sizeof *m); if (!m) { json_free(root); return NULL; } m->fd = -1;
	const jv_t *pj = jget(root, "port"); int64_t v; const char *s; int r;
	r = cfg_i64(pj, "baud", &v);
	if (r != CFG_OK) { if (!allow_todo || r != CFG_TODO) { snprintf(err, el, "port.baud is %s", r == CFG_TODO ? "TODO_USER" : "missing"); goto bad; } v = 9600; }
	m->baud = (int)v;
	s = cfg_str(pj, "device", "");
	if (!strncmp(s, "TODO", 4) || !s[0]) { if (!allow_todo) { snprintf(err, el, "port.device is TODO_USER/missing"); goto bad; } m->dev[0] = 0; }
	else snprintf(m->dev, sizeof m->dev, "%s", s);
	s = cfg_str(pj, "parity", "N"); m->parity = s[0] ? s[0] : 'N';
	m->stop = cfg_i64(pj, "stop", &v) == CFG_OK ? (int)v : 1; m->timeout_ms = cfg_i64(pj, "timeout_ms", &v) == CFG_OK ? (int)v : 300;
	m->retries = cfg_i64(pj, "retries", &v) == CFG_OK ? (int)v : 2;
	s = cfg_str(pj, "direction", "none"); m->dir = !strcmp(s, "kernel") ? DIR_KERNEL : !strcmp(s, "gpio") ? DIR_GPIO : DIR_NONE;
	snprintf(m->de_name, sizeof m->de_name, "%s", cfg_str(pj, "de_channel", ""));
	m->pre_us = cfg_i64(pj, "de_pre_us", &v) == CFG_OK ? (int)v : 200; m->post_us = cfg_i64(pj, "de_post_us", &v) == CFG_OK ? (int)v : 200;
	if (m->baud < 1200 || m->timeout_ms < 20 || m->retries < 0 || m->retries > 10 || (m->dir == DIR_GPIO && !m->de_name[0])) { snprintf(err, el, "port settings invalid"); goto bad; }
	const jv_t *sj = jget(root, "sensors");
	for (size_t i = 0; i < jlen(sj) && m->ns < MB_MAX_SENSORS; i++) {
		const jv_t *j = jat(sj, i); sens_t *x = &m->s[m->ns]; x->complete = true;
		snprintf(x->name, sizeof x->name, "%s", cfg_str(j, "name", ""));
		if (!x->name[0]) { snprintf(err, el, "sensors[%zu] has no name", i); goto bad; }
		int rs = cfg_i64(j, "slave", &v); if (rs == CFG_OK && v >= 1 && v <= 247) x->slave = (uint8_t)v;
		else if (allow_todo && (rs == CFG_TODO || rs == CFG_MISSING)) x->complete = false;
		else { snprintf(err, el, "sensors[%zu].slave is %s", i, rs == CFG_TODO ? "TODO_USER" : "missing/invalid"); goto bad; }
		int rf = cfg_i64(j, "function", &v); if (rf == CFG_OK && (v == 3 || v == 4)) x->func = (uint8_t)v;
		else if (allow_todo && (rf == CFG_TODO || rf == CFG_MISSING)) x->complete = false;
		else { snprintf(err, el, "sensors[%zu].function is %s (3 or 4)", i, rf == CFG_TODO ? "TODO_USER" : "missing/invalid"); goto bad; }
		x->stale_s = cfg_i64(j, "stale_s", &v) == CFG_OK ? (uint32_t)v : 30;
		if (load_field(jget(j, "temp"), "temp", &x->t, allow_todo, &x->complete, err, el, (int)i)) goto bad;
		if (load_field(jget(j, "rh"), "rh", &x->h, allow_todo, &x->complete, err, el, (int)i)) goto bad;
		if (!x->t.used) { snprintf(err, el, "sensors[%zu] needs a temp block", i); goto bad; }
		m->ns++;
	}
	json_free(root); return m;
bad:
	json_free(root); free(m); return NULL;
}

static speed_t speed_of(int b)
{
	switch (b) { case 1200: return B1200; case 2400: return B2400; case 4800: return B4800; case 9600: return B9600; case 19200: return B19200;
	case 38400: return B38400; case 57600: return B57600; case 115200: return B115200; default: return 0; }
}
int mb_open(mb_t *m, mb_de_fn de, void *ctx)
{
	if (!m->dev[0]) return MB_ERR_CFG;
	if (mb_is_console_tty(m->dev)) return MB_ERR_CONSOLE;
	if (m->dir == DIR_GPIO && !de) return MB_ERR_CFG;
	speed_t sp = speed_of(m->baud); if (!sp) return MB_ERR_CFG;
	int fd = open(m->dev, O_RDWR | O_NOCTTY | O_NONBLOCK); if (fd < 0) return MB_ERR_IO;
	struct termios t; if (tcgetattr(fd, &t)) { close(fd); return MB_ERR_IO; }
	cfmakeraw(&t); cfsetispeed(&t, sp); cfsetospeed(&t, sp);
	t.c_cflag |= CLOCAL | CREAD; t.c_cflag &= ~(unsigned)(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS); t.c_cflag |= CS8;
	if (m->parity == 'E') t.c_cflag |= PARENB; else if (m->parity == 'O') t.c_cflag |= PARENB | PARODD;
	if (m->stop == 2) t.c_cflag |= CSTOPB;
	t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
	if (tcsetattr(fd, TCSANOW, &t)) { close(fd); return MB_ERR_IO; }
	if (m->dir == DIR_KERNEL) {
		struct serial_rs485 rs; memset(&rs, 0, sizeof rs); rs.flags = SER_RS485_ENABLED | SER_RS485_RTS_ON_SEND;
		if (ioctl(fd, TIOCSRS485, &rs)) { close(fd); return MB_ERR_IO; }
	}
	m->fd = fd; m->de = de; m->de_ctx = ctx; if (m->de) m->de(m->de_ctx, false);   /* start in receive */
	return MB_OK;
}
const char *mb_de_channel(const mb_t *m) { return m->dir == DIR_GPIO ? m->de_name : ""; }
int mb_sensor_count(const mb_t *m) { return m->ns; }
const char *mb_sensor_name(const mb_t *m, int i) { return i >= 0 && i < m->ns ? m->s[i].name : NULL; }
int mb_last_exception(const mb_t *m) { return m->last_exc; }
void mb_close(mb_t *m) { if (!m) return; if (m->fd >= 0) { if (m->de) m->de(m->de_ctx, false); close(m->fd); } free(m); }

static int64_t now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000; }

static int xfer(mb_t *m, const uint8_t *req, size_t rl, uint8_t *rsp, size_t cap, size_t *outn)
{
	int char_us = 11 * 1000000 / m->baud; int gap_ms = (int)(char_us * 5 / 1000) + 30;
	tcflush(m->fd, TCIOFLUSH);
	if (m->de) { m->de(m->de_ctx, true); usleep((useconds_t)m->pre_us); }
	size_t off = 0;
	while (off < rl) {
		ssize_t w = write(m->fd, req + off, rl - off);
		if (w > 0) off += (size_t)w; else if (w < 0 && errno == EAGAIN) usleep(1000); else if (w < 0 && errno != EINTR) { if (m->de) m->de(m->de_ctx, false); return MB_ERR_IO; }
	}
	tcdrain(m->fd);
	if (m->de) { usleep((useconds_t)m->post_us + (useconds_t)char_us); m->de(m->de_ctx, false); }
	int64_t deadline = now_us() + (int64_t)m->timeout_ms * 1000; size_t n = 0;
	for (;;) {
		int64_t left = deadline - now_us(); if (left <= 0) break;
		int wait = n ? gap_ms : (int)(left / 1000 + 1);
		struct pollfd p = { m->fd, POLLIN, 0 }; int pr = poll(&p, 1, wait);
		if (pr < 0 && errno == EINTR) continue;
		if (pr < 0) return MB_ERR_IO;
		if (pr == 0) { if (n) break; continue; }
		ssize_t r = read(m->fd, rsp + n, cap - n);
		if (r > 0) n += (size_t)r; else if (r < 0 && errno != EAGAIN && errno != EINTR) return MB_ERR_IO;
		if (n >= 5) { size_t want = (rsp[1] & 0x80) ? 5 : (n >= 3 ? 5 + (size_t)rsp[2] : 99); if (n >= want) break; }
		if (n >= cap) break;
	}
	*outn = n; return n ? MB_OK : MB_ERR_TIMEOUT;
}

int mb_read_regs(mb_t *m, uint8_t slave, uint8_t func, uint16_t start, uint16_t count, uint16_t *out)
{
	if (m->fd < 0) return MB_ERR_IO;
	if (count < 1 || count > 32 || (func != 3 && func != 4)) return MB_ERR_CFG;
	uint8_t req[8] = { slave, func, (uint8_t)(start >> 8), (uint8_t)start, (uint8_t)(count >> 8), (uint8_t)count };
	uint16_t c = mb_crc16(req, 6); req[6] = (uint8_t)c; req[7] = (uint8_t)(c >> 8);   /* CRC low byte first */
	int rc = MB_ERR_TIMEOUT;
	for (int attempt = 0; attempt <= m->retries; attempt++) {
		uint8_t rsp[96]; size_t n = 0;
		if (attempt) usleep(5000);
		rc = xfer(m, req, sizeof req, rsp, sizeof rsp, &n);
		if (rc == MB_ERR_IO) return rc;
		if (rc == MB_OK) {
			if (n < 5) rc = MB_ERR_SHORT;
			else if (mb_crc16(rsp, n - 2) != (uint16_t)(rsp[n - 2] | (rsp[n - 1] << 8))) rc = MB_ERR_CRC;
			else if (rsp[0] != slave) rc = MB_ERR_MISMATCH;
			else if (rsp[1] == (func | 0x80)) { m->last_exc = rsp[2]; return MB_ERR_EXC; }   /* slave said no: do not retry */
			else if (rsp[1] != func) rc = MB_ERR_MISMATCH;
			else if (rsp[2] != count * 2 || n != (size_t)(5 + rsp[2])) rc = MB_ERR_SHORT;
			else { for (unsigned i = 0; i < count; i++) out[i] = (uint16_t)((rsp[3 + 2 * i] << 8) | rsp[4 + 2 * i]); return MB_OK; }
		}
	}
	return rc;
}

static bool conv(const field_t *f, uint16_t raw, int16_t *out)
{
	for (int i = 0; i < f->ninv; i++) if (f->inv[i] == raw) return false;
	double x = (f->is_signed ? (double)(int16_t)raw : (double)raw) * f->scale + f->offset;
	if (!isfinite(x) || x < f->min || x > f->max) return false;
	*out = (int16_t)lround(x * 10.0); return true;         /* 0.1 unit fixed point */
}

int mb_poll(mb_t *m, int idx, uint32_t now_ms, hal_sensor_t *o)
{
	memset(o, 0, sizeof *o); o->age_s = UINT32_MAX;
	if (idx < 0 || idx >= m->ns) return MB_ERR_CFG;
	sens_t *s = &m->s[idx]; int rc = MB_OK;
	if (!s->complete) rc = MB_ERR_UNCONFIGURED;
	else {
		int lo = s->t.reg, hi = s->t.reg;
		if (s->h.used) { if (s->h.reg < lo) lo = s->h.reg; if (s->h.reg > hi) hi = s->h.reg; }
		uint16_t r[32]; rc = hi - lo + 1 > 32 ? MB_ERR_CFG : mb_read_regs(m, s->slave, s->func, (uint16_t)lo, (uint16_t)(hi - lo + 1), r);
		if (rc == MB_OK) {
			int16_t v;
			if (conv(&s->t, r[s->t.reg - lo], &v)) { s->last_t = v; s->t_ms = now_ms; s->have_t = true; }
			if (s->h.used && conv(&s->h, r[s->h.reg - lo], &v)) { s->last_h = v; s->h_ms = now_ms; s->have_h = true; }
			/* a successful frame with an out-of-range/invalid value simply does not refresh that field */
		}
	}
	s->err = rc; o->last_err = rc;
	if (s->have_t) {
		uint32_t age = (now_ms - s->t_ms) / 1000; o->temp_dC = s->last_t; o->age_s = age; o->temp_valid = age <= s->stale_s;
	}
	if (s->have_h && (now_ms - s->h_ms) / 1000 <= s->stale_s) { o->rh_dPct = s->last_h; o->rh_valid = true; }
	o->valid = o->temp_valid; return rc;
}
