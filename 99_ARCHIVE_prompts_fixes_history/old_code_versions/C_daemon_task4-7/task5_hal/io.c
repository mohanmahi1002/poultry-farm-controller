#define _GNU_SOURCE
#include "io.h"
#include "hal_json.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define MAX_CH 64
#define MAX_AXI 4
typedef enum { BE_SIM, BE_SYSFS, BE_AXI } be_t;
typedef struct { char name[32]; bool out, active_low, safe, sim_val; be_t be; int line, fd, axi, ach, bit; } chan_t;
typedef struct {
	char id[16]; int fd; uint8_t *map; size_t maplen, pgoff; bool used, uio; char device[64]; uint64_t base; size_t size;
	uint32_t data[2], tri[2];
} axi_t;
struct io { chan_t ch[MAX_CH]; int n; axi_t axi[MAX_AXI]; int naxi; char root[96]; int chip_base; FILE *log; };

#define AXI_DATA(c) ((c) ? 0x8 : 0x0)
#define AXI_TRI(c) ((c) ? 0xC : 0x4)
static volatile uint32_t *reg(axi_t *a, unsigned off) { return (volatile uint32_t *)(void *)(a->map + a->pgoff + off); }

static int wfile(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY); if (fd < 0) return -errno;
	ssize_t r = write(fd, s, strlen(s)); int e = r < 0 ? -errno : 0; close(fd); return e;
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
	int e = wfile(p, c->out ? ((c->safe ^ c->active_low) ? "high" : "low") : "in");   /* initial level set atomically */
	if (e) return fail(err, el, "sysfs direction failed for %s: %s", c->name, strerror(-e));
	snprintf(p, sizeof p, "%s/gpio%d/value", io->root, g);
	c->fd = open(p, O_RDWR); if (c->fd < 0) return fail(err, el, "sysfs value open failed for %s: %s", c->name, strerror(errno));
	return 0;
}
static int axi_map(axi_t *a, char *err, size_t el)
{
	if (a->map) return 0;
	long pg = sysconf(_SC_PAGESIZE); a->fd = open(a->device, O_RDWR | O_SYNC);
	if (a->fd < 0) return fail(err, el, "cannot open %s: %s", a->device, strerror(errno));
	off_t off = a->uio ? 0 : (off_t)(a->base & ~(uint64_t)(pg - 1)); a->pgoff = a->uio ? 0 : (size_t)(a->base & (uint64_t)(pg - 1));
	a->maplen = a->size + a->pgoff;
	void *m = mmap(NULL, a->maplen, PROT_READ | PROT_WRITE, MAP_SHARED, a->fd, off);
	if (m == MAP_FAILED) return fail(err, el, "mmap %s failed: %s", a->device, strerror(errno));
	a->map = m; a->tri[0] = *reg(a, 0x4); a->tri[1] = *reg(a, 0xC); a->data[0] = *reg(a, 0x0); a->data[1] = *reg(a, 0x8);
	return 0;
}
static void axi_write(axi_t *a, chan_t *c, bool phys)
{
	if (phys) a->data[c->ach] |= 1u << c->bit; else a->data[c->ach] &= ~(1u << c->bit);
	*reg(a, AXI_DATA(c->ach)) = a->data[c->ach];
}
static void drive(io_t *io, chan_t *c, bool logical)
{
	bool phys = logical ^ c->active_low;
	if (c->be == BE_SIM) { if (c->sim_val != logical && io->log) fprintf(io->log, "[sim] %s = %d\n", c->name, logical); c->sim_val = logical; }
	else if (c->be == BE_SYSFS) { if (pwrite(c->fd, phys ? "1" : "0", 1, 0) < 0) {} }
	else axi_write(&io->axi[c->axi], c, phys);
}

io_t *io_open(const char *path, const char *force, char *err, size_t el)
{
	jv_t *root = json_load(path, err, el); if (!root) return NULL;
	io_t *io = calloc(1, sizeof *io); if (!io) { json_free(root); return NULL; }
	bool simall = force && !strcmp(force, "sim");
	const jv_t *sf = jget(root, "sysfs_gpio"); int64_t v;
	snprintf(io->root, sizeof io->root, "%s", cfg_str(sf, "root", "/sys/class/gpio"));
	io->chip_base = cfg_i64(sf, "chip_base", &v) == CFG_OK ? (int)v : 512;
	bool pr = false; cfg_bool(jget(root, "sim"), "print", &pr); io->log = pr ? stdout : NULL;
	const jv_t *ab = jget(root, "axi_gpio");
	for (size_t i = 0; i < jlen(ab) && io->naxi < MAX_AXI; i++) {
		const jv_t *b = jat(ab, i); axi_t *a = &io->axi[io->naxi++];
		snprintf(a->id, sizeof a->id, "%s", cfg_str(b, "id", "")); snprintf(a->device, sizeof a->device, "%s", cfg_str(b, "device", ""));
		a->uio = !strcmp(cfg_str(b, "mode", "devmem"), "uio"); a->fd = -1;
		a->base = cfg_i64(b, "base", &v) == CFG_OK ? (uint64_t)v : 0; a->size = cfg_i64(b, "size", &v) == CFG_OK ? (size_t)v : 0x10000;
		a->used = false; a->maplen = 0;
		/* base/size TODO is only an error if a non-sim channel uses this block (checked below) */
		if (cfg_i64(b, "base", &v) == CFG_TODO) a->size = 0;
	}
	const jv_t *chs = jget(root, "channels"); const char *defbe = cfg_str(root, "default_backend", "sim");
	for (size_t i = 0; i < jlen(chs); i++) {
		const jv_t *j = jat(chs, i);
		if (io->n >= MAX_CH) { fail(err, el, "too many channels%s%s", "", NULL); goto bad; }
		chan_t *c = &io->ch[io->n]; memset(c, 0, sizeof *c); c->fd = -1; c->axi = -1;
		snprintf(c->name, sizeof c->name, "%s", cfg_str(j, "name", ""));
		if (!c->name[0]) { fail(err, el, "channel %s has no name%s", "", NULL); goto bad; }
		if (io_find(io, c->name) >= 0) { fail(err, el, "duplicate channel name %s%s", c->name, NULL); goto bad; }
		c->out = strcmp(cfg_str(j, "dir", "out"), "in") != 0;
		bool b; if (cfg_bool(j, "active_low", &b) == CFG_OK) c->active_low = b;
		if (cfg_bool(j, "safe", &b) == CFG_OK) c->safe = b;
		const char *be = simall ? "sim" : cfg_str(j, "backend", defbe);
		if (!strcmp(be, "sim")) c->be = BE_SIM;
		else if (!strcmp(be, "sysfs_gpio")) {
			c->be = BE_SYSFS; int r = cfg_i64(j, "line", &v);
			if (r != CFG_OK) { fail(err, el, "channel %s: 'line' is %s (set it in io_map.json)", c->name, r == CFG_TODO ? "TODO" : "missing/invalid"); goto bad; }
			c->line = (int)v;
		} else if (!strcmp(be, "axi_gpio")) {
			c->be = BE_AXI; const char *id = cfg_str(j, "axi", ""); int k;
			for (k = 0; k < io->naxi; k++) if (!strcmp(io->axi[k].id, id)) break;
			if (k == io->naxi) { fail(err, el, "channel %s: unknown axi block '%s'", c->name, id); goto bad; }
			if (!io->axi[k].size || !io->axi[k].device[0]) { fail(err, el, "channel %s: axi block %s has TODO base/size/device", c->name, id); goto bad; }
			c->axi = k; io->axi[k].used = true;
			int64_t ch = 1, bit = -1; cfg_i64(j, "channel", &ch); int r = cfg_i64(j, "bit", &bit);
			if ((ch != 1 && ch != 2) || r != CFG_OK || bit < 0 || bit > 31) { fail(err, el, "channel %s: bad axi channel/bit%s", c->name, ""); goto bad; }
			c->ach = (int)ch - 1; c->bit = (int)bit;
		} else { fail(err, el, "channel %s: unknown backend %s", c->name, be); goto bad; }
		io->n++;
	}
	/* hardware bring-up: every output goes to its safe level immediately */
	for (int i = 0; i < io->n; i++) {
		chan_t *c = &io->ch[i];
		if (c->be == BE_SYSFS && sysfs_setup(io, c, err, el)) goto bad;
		if (c->be == BE_AXI) {
			axi_t *a = &io->axi[c->axi]; if (axi_map(a, err, el)) goto bad;
			if (c->out) { a->tri[c->ach] &= ~(1u << c->bit); *reg(a, AXI_TRI(c->ach)) = a->tri[c->ach]; }
			else { a->tri[c->ach] |= 1u << c->bit; *reg(a, AXI_TRI(c->ach)) = a->tri[c->ach]; }
		}
		if (c->out) drive(io, c, c->safe);
	}
	json_free(root); return io;
bad:
	json_free(root); io_close(io); return NULL;
}

int io_count(const io_t *io) { return io->n; }
int io_find(const io_t *io, const char *name) { for (int i = 0; i < io->n; i++) if (!strcmp(io->ch[i].name, name)) return i; return -1; }
const char *io_name(const io_t *io, int i) { return i >= 0 && i < io->n ? io->ch[i].name : NULL; }
bool io_is_output(const io_t *io, int i) { return i >= 0 && i < io->n && io->ch[i].out; }
const char *io_backend_name(const io_t *io, int i)
{ static const char *n[] = { "sim", "sysfs_gpio", "axi_gpio" }; return i >= 0 && i < io->n ? n[io->ch[i].be] : "?"; }
int io_set(io_t *io, int i, bool on)
{
	if (i < 0 || i >= io->n || !io->ch[i].out) return -EINVAL;
	drive(io, &io->ch[i], on); io->ch[i].sim_val = on; return 0;
}
int io_get(io_t *io, int i, bool *on)
{
	if (i < 0 || i >= io->n) return -EINVAL;
	chan_t *c = &io->ch[i]; bool phys;
	if (c->be == BE_SIM) { *on = c->sim_val; return 0; }
	if (c->be == BE_SYSFS) { char b = 0; if (pread(c->fd, &b, 1, 0) != 1) return -EIO; phys = b == '1'; }
	else { axi_t *a = &io->axi[c->axi]; phys = ((*reg(a, AXI_DATA(c->ach))) >> c->bit) & 1u; }
	*on = phys ^ c->active_low; return 0;
}
void io_all_safe(io_t *io) { for (int i = 0; i < io->n; i++) if (io->ch[i].out) { drive(io, &io->ch[i], io->ch[i].safe); io->ch[i].sim_val = io->ch[i].safe; } }
void io_set_sim_log(io_t *io, FILE *f) { io->log = f; }
int io_sim_set_input(io_t *io, const char *name, bool on)
{ int i = io_find(io, name); if (i < 0 || io->ch[i].out || io->ch[i].be != BE_SIM) return -EINVAL; io->ch[i].sim_val = on; return 0; }
void io_close(io_t *io)
{
	if (!io) return;
	io_all_safe(io);
	for (int i = 0; i < io->n; i++) if (io->ch[i].fd >= 0) close(io->ch[i].fd);
	for (int k = 0; k < io->naxi; k++) { if (io->axi[k].map) munmap(io->axi[k].map, io->axi[k].maplen); if (io->axi[k].fd >= 0) close(io->axi[k].fd); }
	free(io);
}
