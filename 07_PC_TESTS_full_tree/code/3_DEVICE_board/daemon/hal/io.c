#define _GNU_SOURCE
#include "io.h"
#include "hal_json.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_CH 64
#define MAX_AXI 4
typedef enum { BE_SIM, BE_SYSFS, BE_GPIOD, BE_AXI, BE_LED } be_t;
typedef struct { char name[32], chip[128], led[64]; bool out, active_low, safe, hold, sim_val; be_t be; int line, fd, axi, ach, bit; } chan_t;
typedef struct {
	char id[16]; int fd; uint8_t *map; size_t maplen, pgoff; bool used, uio, dual, todo, has_base, has_out; char device[64]; uint64_t base; size_t size;
	uint32_t data[2], tri[2];
} axi_t;
struct io { chan_t ch[MAX_CH]; int n; axi_t axi[MAX_AXI]; int naxi; char root[96], led_root[160], uio_dev_root[96], uio_sys_root[128]; int chip_base; FILE *log; };

#define AXI_DATA(c) ((c) ? 0x8 : 0x0)
#define AXI_TRI(c) ((c) ? 0xC : 0x4)
static volatile uint32_t *reg(axi_t *a, unsigned off) { return (volatile uint32_t *)(void *)(a->map + a->pgoff + off); }

static int wfile(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY); if (fd < 0) return -errno;
	size_t len = strlen(s);
	ssize_t r = write(fd, s, len);
	int e = (r == (ssize_t)len) ? 0 : (r < 0 ? -errno : -EIO); close(fd); return e;
}
static int fail(char *err, size_t el, const char *fmt, const char *a, const char *b)
{
	if (err && el) snprintf(err, el, fmt, a, b ? b : "");
	return -1;
}

static int sysfs_setup(io_t *io, chan_t *c, char *err, size_t el)
{
	char p[160], num[16]; int g = io->chip_base + c->line;
	snprintf(p, sizeof p, "%s/gpio%d", io->root, g);
	if (access(p, F_OK) != 0) { snprintf(p, sizeof p, "%s/export", io->root); snprintf(num, sizeof num, "%d", g); int e = wfile(p, num);
		if (e && e != -EBUSY) return fail(err, el, "sysfs export failed for %s: %s", c->name, strerror(-e)); }
	snprintf(p, sizeof p, "%s/gpio%d/direction", io->root, g);
	if (c->out && c->hold) {   /* Fix 5c: a held output that is already an output keeps its level (writing "out" would set it low) */
		char cur[8] = ""; FILE *df = fopen(p, "r");
		if (df) { if (!fgets(cur, sizeof cur, df)) cur[0] = 0; fclose(df); }
		if (!strncmp(cur, "out", 3)) goto open_value;
	}
	int e = wfile(p, c->out ? ((c->safe ^ c->active_low) ? "high" : "low") : "in");   /* initial level set atomically */
	if (e) return fail(err, el, "sysfs direction failed for %s: %s", c->name, strerror(-e));
open_value:
	snprintf(p, sizeof p, "%s/gpio%d/value", io->root, g);
	c->fd = open(p, O_RDWR); if (c->fd < 0) return fail(err, el, "sysfs value open failed for %s: %s", c->name, strerror(errno));
	return 0;
}
static int led_setup(io_t *io, chan_t *c, char *err, size_t el)
{
	char p[256];
	if (!c->led[0] || strchr(c->led, '/') || strstr(c->led, ".."))
		return fail(err, el, "LED class name is invalid for %s: %s", c->name, c->led);
	if (snprintf(p, sizeof p, "%s/%s/brightness", io->led_root, c->led) >= (int)sizeof p)
		return fail(err, el, "LED path too long for %s: %s", c->name, c->led);
	c->fd = open(p, c->out ? O_RDWR : O_RDONLY);
	if (c->fd < 0) return fail(err, el, "LED brightness open failed for %s: %s", c->name, strerror(errno));
	return 0;
}
static int led_write(chan_t *c, bool on)
{
	const char v = on ? '1' : '0';
	ssize_t r = pwrite(c->fd, &v, 1, 0);
	return r == 1 ? 0 : (r < 0 ? -errno : -EIO);
}
static int led_read(chan_t *c, bool *on)
{
	char b[16] = {0};
	if (pread(c->fd, b, sizeof b - 1, 0) <= 0) return -EIO;
	*on = atoi(b) > 0;
	return 0;
}

static int gpiod_setup(chan_t *c, char *err, size_t el)
{
	if (c->out && c->hold) return fail(err, el, "channel %s: gpiod does not support hold:true%s", c->name, "");
	int chipfd = open(c->chip, O_RDONLY | O_CLOEXEC);
	if (chipfd < 0) return fail(err, el, "gpiod chip open failed for %s: %s", c->name, strerror(errno));
	struct gpio_v2_line_request req; memset(&req, 0, sizeof req);
	req.offsets[0] = (uint32_t)c->line; req.num_lines = 1;
	snprintf(req.consumer, sizeof req.consumer, "pg-%.26s", c->name);
	req.config.flags = c->out ? GPIO_V2_LINE_FLAG_OUTPUT : GPIO_V2_LINE_FLAG_INPUT;
	if (c->active_low) req.config.flags |= GPIO_V2_LINE_FLAG_ACTIVE_LOW;
	if (c->out) {
		req.config.num_attrs = 1;
		req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
		req.config.attrs[0].attr.values = c->safe ? 1u : 0u;
		req.config.attrs[0].mask = 1u;
	}
	int rc = ioctl(chipfd, GPIO_V2_GET_LINE_IOCTL, &req), saved = errno;
	close(chipfd);
	if (rc < 0) return fail(err, el, "gpiod line request failed for %s: %s", c->name, strerror(saved));
	c->fd = req.fd;
	return 0;
}
static int gpiod_write(chan_t *c, bool logical)
{
	struct gpio_v2_line_values v; memset(&v, 0, sizeof v);
	v.mask = 1u; v.bits = logical ? 1u : 0u;
	return ioctl(c->fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v) == 0 ? 0 : -errno;
}
static int gpiod_read(chan_t *c, bool *logical)
{
	struct gpio_v2_line_values v; memset(&v, 0, sizeof v); v.mask = 1u;
	if (ioctl(c->fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) < 0) return -errno;
	*logical = (v.bits & 1u) != 0; return 0;
}

static int uio_verify_sysfs(const io_t *io, const axi_t *a, char *err, size_t el)
{
	const char *slash = strrchr(a->device, '/');
	if (!slash || strncmp(slash, "/uio", 4) != 0 || !slash[4])
		return fail(err, el, "axi block %s: invalid UIO device '%s'", a->id, a->device);
	const char *idx = slash + 4;
	for (const char *p = idx; *p; p++)
		if (*p < '0' || *p > '9') return fail(err, el, "axi block %s: non-numeric UIO index '%s'", a->id, a->device);
	char sp[224], buf[64], *ep = NULL;
	if (snprintf(sp, sizeof sp, "%s/uio%s/maps/map0/size", io->uio_sys_root, idx) >= (int)sizeof sp)
		return fail(err, el, "axi block %s: UIO sysfs path too long%s", a->id, "");
	FILE *f = fopen(sp, "r");
	if (!f) return fail(err, el, "axi block %s: cannot read UIO map0 size (%s)", a->id, sp);
	if (!fgets(buf, sizeof buf, f)) { fclose(f); return fail(err, el, "axi block %s: empty UIO map0 size%s", a->id, ""); }
	fclose(f);
	unsigned long long sz = strtoull(buf, &ep, 0);
	if (ep == buf || (*ep && *ep != '\n' && *ep != '\r') || sz < (unsigned long long)a->size)
		return fail(err, el, "axi block %s: UIO map0 size insufficient%s", a->id, "");
	if (snprintf(sp, sizeof sp, "%s/uio%s/maps/map0/addr", io->uio_sys_root, idx) >= (int)sizeof sp)
		return fail(err, el, "axi block %s: UIO sysfs path too long%s", a->id, "");
	f = fopen(sp, "r");
	if (!f) return fail(err, el, "axi block %s: cannot read UIO map0 addr (%s)", a->id, sp);
	if (!fgets(buf, sizeof buf, f)) { fclose(f); return fail(err, el, "axi block %s: empty UIO map0 addr%s", a->id, ""); }
	fclose(f);
	ep = NULL; unsigned long long addr = strtoull(buf, &ep, 0);
	if (ep == buf || (*ep && *ep != '\n' && *ep != '\r') || addr != (unsigned long long)a->base)
		return fail(err, el, "axi block %s: UIO map0 addr mismatch%s", a->id, "");
	return 0;
}
static int axi_map(const io_t *io, axi_t *a, char *err, size_t el)
{
	if (a->map) return 0;
	long pgl = sysconf(_SC_PAGESIZE);
	if (pgl <= 0) return fail(err, el, "axi block %s: invalid page size%s", a->id, "");
	uint64_t pg = (uint64_t)pgl;
	if ((pg & (pg - 1)) != 0) return fail(err, el, "axi block %s: invalid page alignment%s", a->id, "");
	size_t min_sz = a->dual ? (size_t)0x10 : (size_t)0x8;
	if (a->size < min_sz) return fail(err, el, "axi block %s: mapping size too small%s", a->id, "");
	uint64_t page_base = 0, pgoff64 = 0;
	if (!a->uio) {
		if ((a->base & 3u) != 0) return fail(err, el, "axi block %s: unaligned base address%s", a->id, "");
		page_base = a->base & ~(pg - 1);
		pgoff64 = a->base & (pg - 1);
	}
	if (pgoff64 > (uint64_t)SIZE_MAX - (uint64_t)a->size)
		return fail(err, el, "axi block %s: mapping size overflow%s", a->id, "");
	size_t maplen = a->size + (size_t)pgoff64;
	uintmax_t off_max = ((uintmax_t)1 << (sizeof(off_t) * CHAR_BIT - 1)) - 1u;
	if (page_base > off_max || (uintmax_t)maplen > off_max - page_base)
		return fail(err, el, "axi block %s: mapping offset exceeds off_t%s", a->id, "");
	int fd = open(a->device, O_RDWR | O_SYNC | O_CLOEXEC);
	if (fd < 0) return fail(err, el, "cannot open %s: %s", a->device, strerror(errno));
	if (a->uio && uio_verify_sysfs(io, a, err, el)) { close(fd); return -1; }
	if (a->uio && a->has_out && flock(fd, LOCK_EX | LOCK_NB) < 0) {
		int saved = errno; close(fd); return fail(err, el, "axi block %s locked by another writer: %s", a->id, strerror(saved));
	}
	struct stat st;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
		uint64_t need = page_base + (uint64_t)maplen;
		if (st.st_size < 0 || (uint64_t)st.st_size < need) {
			close(fd); return fail(err, el, "axi block %s: device/file smaller than mapped span%s", a->id, "");
		}
	}
	void *m = mmap(NULL, maplen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)page_base);
	if (m == MAP_FAILED) { int saved = errno; close(fd); return fail(err, el, "mmap %s failed: %s", a->device, strerror(saved)); }
	a->fd = fd; a->pgoff = (size_t)pgoff64; a->maplen = maplen; a->map = m;
	a->tri[0] = *reg(a, AXI_TRI(0)); a->data[0] = *reg(a, AXI_DATA(0));
	if (a->dual) { a->tri[1] = *reg(a, AXI_TRI(1)); a->data[1] = *reg(a, AXI_DATA(1)); }
	return 0;
}
static void axi_write(axi_t *a, chan_t *c, bool phys)
{
	/* Refresh before read/modify/write: GPIO sync may own one HAL handle per pin,
	 * so a cached 32-bit register image can be stale after another pin changed. */
	a->data[c->ach] = *reg(a, AXI_DATA(c->ach));
	if (phys) a->data[c->ach] |= 1u << c->bit; else a->data[c->ach] &= ~(1u << c->bit);
	*reg(a, AXI_DATA(c->ach)) = a->data[c->ach];
}
static int drive(io_t *io, chan_t *c, bool logical)
{
	bool phys = logical ^ c->active_low;
	if (c->be == BE_SIM) { if (c->sim_val != logical && io->log) fprintf(io->log, "[sim] %s = %d\n", c->name, logical); c->sim_val = logical; return 0; }
	if (c->be == BE_SYSFS) { if (c->fd < 0) return -EBADF; ssize_t r = pwrite(c->fd, phys ? "1" : "0", 1, 0); return r == 1 ? 0 : (r < 0 ? -errno : -EIO); }
	if (c->be == BE_GPIOD) return c->fd < 0 ? -EBADF : gpiod_write(c, logical);
	if (c->be == BE_LED) return c->fd < 0 ? -EBADF : led_write(c, logical);
	if (c->be != BE_AXI || c->axi < 0 || c->axi >= io->naxi || !io->axi[c->axi].map) return -EINVAL;
	axi_write(&io->axi[c->axi], c, phys);
	return 0;
}
static void io_free(io_t *io)
{
	if (!io) return;
	for (int i = 0; i < MAX_CH; i++) if (io->ch[i].fd >= 0) close(io->ch[i].fd);
	for (int k = 0; k < MAX_AXI; k++) { if (io->axi[k].map) munmap(io->axi[k].map, io->axi[k].maplen); if (io->axi[k].fd >= 0) close(io->axi[k].fd); }
	free(io);
}

io_t *io_open(const char *path, const char *force, char *err, size_t el)
{
	jv_t *root = json_load(path, err, el); if (!root) return NULL;
	io_t *io = calloc(1, sizeof *io); if (!io) { json_free(root); return NULL; }
	for (int i = 0; i < MAX_CH; i++) { io->ch[i].fd = -1; io->ch[i].axi = -1; }
	for (int k = 0; k < MAX_AXI; k++) io->axi[k].fd = -1;
	bool simall = force && !strcmp(force, "sim");
	const jv_t *sf = jget(root, "sysfs_gpio"); int64_t v;
	snprintf(io->root, sizeof io->root, "%s", cfg_str(sf, "root", "/sys/class/gpio"));
	snprintf(io->led_root, sizeof io->led_root, "%s", cfg_str(jget(root, "leds"), "root", "/sys/class/leds"));
	const jv_t *uj = jget(root, "uio");
	const char *ud = cfg_str(uj, "dev_root", "/dev"), *us = cfg_str(uj, "sys_root", "/sys/class/uio");
	if (!simall && (!ud[0] || ud[0] != '/' || ud[strlen(ud) - 1] == '/' || strlen(ud) >= sizeof io->uio_dev_root || strstr(ud, "..") ||
	                !us[0] || us[0] != '/' || us[strlen(us) - 1] == '/' || strlen(us) >= sizeof io->uio_sys_root || strstr(us, ".."))) {
		fail(err, el, "invalid uio root path%s%s", "", ""); goto bad;
	}
	snprintf(io->uio_dev_root, sizeof io->uio_dev_root, "%s", ud);
	snprintf(io->uio_sys_root, sizeof io->uio_sys_root, "%s", us);
	io->chip_base = cfg_i64(sf, "chip_base", &v) == CFG_OK ? (int)v : 512;
	bool pr = false; cfg_bool(jget(root, "sim"), "print", &pr); io->log = pr ? stdout : NULL;
	const jv_t *ab = jget(root, "axi_gpio");
	if (!simall && jlen(ab) > MAX_AXI) { fail(err, el, "too many axi_gpio blocks%s%s", "", ""); goto bad; }
	for (size_t i = 0; i < jlen(ab) && io->naxi < MAX_AXI; i++) {
		const jv_t *b = jat(ab, i); axi_t *a = &io->axi[io->naxi];
		const char *aid = cfg_str(b, "id", ""), *dev = cfg_str(b, "device", ""), *mode = cfg_str(b, "mode", "devmem");
		if (!simall) {
			if (!aid[0] || strlen(aid) >= sizeof a->id || j_is_todo(jget(b, "id"))) { fail(err, el, "axi block: missing or invalid id%s%s", "", ""); goto bad; }
			for (int p = 0; p < io->naxi; p++) if (!strcmp(io->axi[p].id, aid)) { fail(err, el, "duplicate axi block id '%s'%s", aid, ""); goto bad; }
			if (!dev[0] || dev[0] != '/' || strlen(dev) >= sizeof a->device || !strncmp(dev, "TODO", 4)) {
				fail(err, el, "axi block %s: invalid or TODO device '%s'", aid, dev); goto bad;
			}
			if (strcmp(mode, "devmem") && strcmp(mode, "uio")) { fail(err, el, "axi block %s: invalid mode '%s'", aid, mode); goto bad; }
		}
		snprintf(a->id, sizeof a->id, "%s", aid); snprintf(a->device, sizeof a->device, "%s", dev);
		a->uio = !strcmp(mode, "uio");
		if (!simall && a->uio) {
			size_t dlen = strlen(io->uio_dev_root);
			if (strncmp(dev, io->uio_dev_root, dlen) != 0 || strncmp(dev + dlen, "/uio", 4) != 0 ||
			    !dev[dlen + 4] || strspn(dev + dlen + 4, "0123456789") != strlen(dev + dlen + 4)) {
				fail(err, el, "axi block %s: UIO device must be uioN under %s", aid, io->uio_dev_root); goto bad;
			}
		}
		bool dual = false; int rd = cfg_bool(b, "dual", &dual);
		if (!simall && rd != CFG_OK && rd != CFG_MISSING) {
			if (rd == CFG_TODO) a->todo = true; else { fail(err, el, "axi block %s: invalid dual flag%s", a->id, ""); goto bad; }
		}
		a->dual = dual;
		int rb = cfg_i64(b, "base", &v);
		if (rb == CFG_OK) { if (!simall && v < 0) { fail(err, el, "axi block %s: negative base%s", a->id, ""); goto bad; } a->base = (uint64_t)v; a->has_base = true; }
		else if (rb == CFG_TODO) a->todo = true;
		else if (!simall) { fail(err, el, "axi block %s: invalid or missing base%s", a->id, ""); goto bad; }
		int rs = cfg_i64(b, "size", &v);
		if (rs == CFG_OK) { if (!simall && (v <= 0 || (uint64_t)v > (uint64_t)SIZE_MAX)) { fail(err, el, "axi block %s: invalid size%s", a->id, ""); goto bad; } a->size = (size_t)v; }
		else if (rs == CFG_MISSING) a->size = 0x10000;
		else if (rs == CFG_TODO) a->todo = true;
		else if (!simall) { fail(err, el, "axi block %s: invalid size%s", a->id, ""); goto bad; }
		io->naxi++;
	}
	const jv_t *chs = jget(root, "channels"); const char *defbe = cfg_str(root, "default_backend", "sim");
	for (size_t i = 0; i < jlen(chs); i++) {
		const jv_t *j = jat(chs, i);
		if (io->n >= MAX_CH) { fail(err, el, "too many channels%s%s", "", ""); goto bad; }
		chan_t *c = &io->ch[io->n]; memset(c, 0, sizeof *c); c->fd = -1; c->axi = -1;
		snprintf(c->name, sizeof c->name, "%s", cfg_str(j, "name", ""));
		if (!c->name[0]) { fail(err, el, "channel %s has no name%s", "", ""); goto bad; }
		if (io_find(io, c->name) >= 0) { fail(err, el, "duplicate channel name %s%s", c->name, ""); goto bad; }
		const jv_t *dv = jget(j, "dir");
		if (!dv) c->out = true;
		else if (dv->t == J_STR && !strcmp(dv->str, "in")) c->out = false;
		else if (dv->t == J_STR && !strcmp(dv->str, "out")) c->out = true;
		else { fail(err, el, "channel %s: invalid dir '%s'", c->name, dv->t == J_STR ? dv->str : "(non-string)"); goto bad; }
		bool b; if (cfg_bool(j, "active_low", &b) == CFG_OK) c->active_low = b;
		if (cfg_bool(j, "safe", &b) == CFG_OK) c->safe = b;
		/* Fix 5c: "hold":true (outputs only) = never driven to the safe level on open, io_all_safe or io_close; it keeps its last
		 * value. For the EB / GEN contactors and gen_start: a restart of the daemon must not open or close a contactor.
		 * Sim: "init" gives the starting level of a held output. */
		if (c->out && cfg_bool(j, "hold", &b) == CFG_OK) c->hold = b;
		if (c->out && c->hold && cfg_i64(j, "init", &v) == CFG_OK) c->sim_val = v != 0;
		const char *be = simall ? "sim" : cfg_str(j, "backend", defbe);
		if (!strcmp(be, "sim")) c->be = BE_SIM;
		else if (!strcmp(be, "sysfs_gpio")) {
			c->be = BE_SYSFS; int r = cfg_i64(j, "line", &v);
			if (r != CFG_OK) { fail(err, el, "channel %s: 'line' is %s (set it in io_map.json)", c->name, r == CFG_TODO ? "TODO" : "missing/invalid"); goto bad; }
			c->line = (int)v;
		} else if (!strcmp(be, "gpiod")) {
			c->be = BE_GPIOD;
			if (c->out && c->hold) { fail(err, el, "channel %s: gpiod does not support hold:true%s", c->name, ""); goto bad; }
			const char *chip = cfg_str(j, "chip", "");
			if (!chip[0] || chip[0] != '/') { fail(err, el, "channel %s: gpiod chip path is missing%s", c->name, ""); goto bad; }
			snprintf(c->chip, sizeof c->chip, "%s", chip);
			int r = cfg_i64(j, "line", &v);
			if (r != CFG_OK || v < 0 || v > 65535) { fail(err, el, "channel %s: invalid gpiod line%s", c->name, ""); goto bad; }
			c->line = (int)v;
		} else if (!strcmp(be, "axi_gpio")) {
			c->be = BE_AXI; const char *id = cfg_str(j, "axi", ""); int k;
			for (k = 0; k < io->naxi; k++) if (!strcmp(io->axi[k].id, id)) break;
			if (k == io->naxi) { fail(err, el, "channel %s: unknown axi block '%s'", c->name, id); goto bad; }
			axi_t *ax = &io->axi[k];
			if (ax->todo || !ax->has_base || !ax->device[0]) { fail(err, el, "channel %s: axi block %s has TODO base/size/device", c->name, id); goto bad; }
			size_t min_sz = ax->dual ? (size_t)0x10 : (size_t)0x8;
			if (ax->size < min_sz) { fail(err, el, "channel %s: axi block %s size too small", c->name, id); goto bad; }
			if (!ax->uio && (ax->base & 3u) != 0) { fail(err, el, "channel %s: axi block %s base unaligned", c->name, id); goto bad; }
			c->axi = k; ax->used = true; if (c->out) ax->has_out = true;
			int64_t ch = 1, bit = -1; cfg_i64(j, "channel", &ch); int r = cfg_i64(j, "bit", &bit);
			if ((ch != 1 && ch != 2) || r != CFG_OK || bit < 0 || bit > 31) { fail(err, el, "channel %s: bad axi channel/bit%s", c->name, ""); goto bad; }
			if (ch == 2 && !ax->dual) { fail(err, el, "channel %s: axi block %s is single-channel", c->name, id); goto bad; }
			c->ach = (int)ch - 1; c->bit = (int)bit;
		} else if (!strcmp(be, "led")) {
			c->be = BE_LED;
			const char *led = cfg_str(j, "led", "");
			if (!led[0] || strlen(led) >= sizeof c->led || strchr(led, '/') || strstr(led, "..")) { fail(err, el, "channel %s: invalid LED class name %s", c->name, led); goto bad; }
			snprintf(c->led, sizeof c->led, "%s", led);
		} else { fail(err, el, "channel %s: unknown backend %s", c->name, be); goto bad; }
		io->n++;
	}
	for (int k = 0; k < io->naxi; k++) if (io->axi[k].used) {
		for (int p = k + 1; p < io->naxi; p++) if (io->axi[p].used) {
			const axi_t *a = &io->axi[k], *b = &io->axi[p];
			if (a->uio && b->uio && !strcmp(a->device, b->device)) { fail(err, el, "duplicate uio device '%s'%s", a->device, ""); goto bad; }
			if (!strcmp(a->device, b->device) && !a->uio && !b->uio && a->base <= UINT64_MAX - a->size && b->base <= UINT64_MAX - b->size &&
			    a->base < b->base + b->size && b->base < a->base + a->size) {
				fail(err, el, "overlapping devmem axi blocks '%s' and '%s'", a->id, b->id); goto bad;
			}
		}
	}
	/* Pass 2: acquire resources (AXI/LED map/open without writes before sysfs/gpiod) */
	for (int i = 0; i < io->n; i++)
		if (io->ch[i].be == BE_AXI && axi_map(io, &io->axi[io->ch[i].axi], err, el)) goto bad;
	for (int i = 0; i < io->n; i++)
		if (io->ch[i].be == BE_LED && led_setup(io, &io->ch[i], err, el)) goto bad;
	for (int i = 0; i < io->n; i++) {
		chan_t *c = &io->ch[i];
		if (c->be == BE_SYSFS && sysfs_setup(io, c, err, el)) goto bad;
		if (c->be == BE_GPIOD && gpiod_setup(c, err, el)) goto bad;
	}
	/* Pass 3: commit initial safe levels and enable AXI directions (latch DATA before TRI) */
	for (int i = 0; i < io->n; i++) {
		chan_t *c = &io->ch[i];
		if (c->be != BE_AXI && c->out && !c->hold) {
			int rc = drive(io, c, c->safe);
			if (rc) { fail(err, el, "initial write failed for %s: %s", c->name, strerror(-rc)); goto bad; }
		}
	}
	for (int i = 0; i < io->n; i++) {
		chan_t *c = &io->ch[i];
		if (c->be == BE_AXI) {
			axi_t *a = &io->axi[c->axi];
			if (c->out && !c->hold) axi_write(a, c, c->safe ^ c->active_low);
			if (c->out) { a->tri[c->ach] &= ~(1u << c->bit); *reg(a, AXI_TRI(c->ach)) = a->tri[c->ach]; }
			else { a->tri[c->ach] |= 1u << c->bit; *reg(a, AXI_TRI(c->ach)) = a->tri[c->ach]; }
		}
	}
	json_free(root); return io;
bad:
	json_free(root); io_free(io); return NULL;
}

int io_count(const io_t *io) { return io ? io->n : 0; }
int io_find(const io_t *io, const char *name) { if (!io || !name) return -1; for (int i = 0; i < io->n; i++) if (!strcmp(io->ch[i].name, name)) return i; return -1; }
const char *io_name(const io_t *io, int i) { return io && i >= 0 && i < io->n ? io->ch[i].name : NULL; }
bool io_is_output(const io_t *io, int i) { return io && i >= 0 && i < io->n && io->ch[i].out; }
bool io_is_hold(const io_t *io, int i) { return io && i >= 0 && i < io->n && io->ch[i].out && io->ch[i].hold; }
const char *io_backend_name(const io_t *io, int i)
{ static const char *n[] = { "sim", "sysfs_gpio", "gpiod", "axi_gpio", "led" }; return io && i >= 0 && i < io->n ? n[io->ch[i].be] : "?"; }
int io_set(io_t *io, int i, bool on)
{
	if (!io || i < 0 || i >= io->n || !io->ch[i].out) return -EINVAL;
	int rc = drive(io, &io->ch[i], on);
	if (rc) return rc;
	io->ch[i].sim_val = on; return 0;
}
int io_get(io_t *io, int i, bool *on)
{
	if (!io || !on || i < 0 || i >= io->n) return -EINVAL;
	chan_t *c = &io->ch[i]; bool phys;
	if (c->be == BE_SIM) { *on = c->sim_val; return 0; }
	if (c->be == BE_SYSFS) { if (c->fd < 0) return -EBADF; char b = 0; if (pread(c->fd, &b, 1, 0) != 1) return -EIO; phys = b == '1'; *on = phys ^ c->active_low; return 0; }
	if (c->be == BE_GPIOD) return c->fd < 0 ? -EBADF : gpiod_read(c, on);
	if (c->be == BE_LED) return c->fd < 0 ? -EBADF : led_read(c, on);
	if (c->be != BE_AXI || c->axi < 0 || c->axi >= io->naxi || !io->axi[c->axi].map || c->ach < 0 || c->ach > 1 || c->bit < 0 || c->bit > 31) return -EINVAL;
	{ axi_t *a = &io->axi[c->axi]; if (!a->dual && c->ach != 0) return -EINVAL; phys = ((*reg(a, AXI_DATA(c->ach))) >> c->bit) & 1u; }
	*on = phys ^ c->active_low; return 0;
}
int io_all_safe(io_t *io)
{
	if (!io) return -EINVAL;
	int first_err = 0;
	for (int i = 0; i < io->n; i++) if (io->ch[i].out && !io->ch[i].hold) {
		int rc = drive(io, &io->ch[i], io->ch[i].safe);
		if (rc == 0) io->ch[i].sim_val = io->ch[i].safe;
		else if (first_err == 0) first_err = rc;
	}
	return first_err;
}
void io_set_sim_log(io_t *io, FILE *f) { if (io) io->log = f; }
int io_sim_set_input(io_t *io, const char *name, bool on)
{ int i = io_find(io, name); if (i < 0 || io->ch[i].out || io->ch[i].be != BE_SIM) return -EINVAL; io->ch[i].sim_val = on; return 0; }
int io_close(io_t *io)
{
	if (!io) return 0;
	int rc = io_all_safe(io);
	if (rc < 0) fprintf(stderr, "hal: io_close failed driving safe outputs: %s\n", strerror(-rc));
	io_free(io);
	return rc;
}
