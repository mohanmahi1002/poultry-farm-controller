#define _GNU_SOURCE
#include "watchdog.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/watchdog.h>

int wd_open(wd_t *w, const char *path, int timeout_s)
{
	memset(w, 0, sizeof *w); w->fd = -1; w->pl_idx = -1;
	if (path && !strcmp(path, "sim")) return 0;
	w->fd = open(path ? path : "/dev/watchdog", O_WRONLY); if (w->fd < 0) return -errno;   /* opening arms it */
	if (timeout_s > 0) {
		int t = timeout_s;
		if (ioctl(w->fd, WDIOC_SETTIMEOUT, &t) == 0) w->timeout_s = t;
		else if (errno != ENOTTY && errno != EINVAL) { int e = -errno; close(w->fd); w->fd = -1; return e; }
	}
	return wd_kick(w);
}
int wd_kick(wd_t *w)
{
	int keepalive = 0;
	w->kicks++; if (w->fd < 0) return 0;
	if (ioctl(w->fd, WDIOC_KEEPALIVE, &keepalive) == 0) return 0;
	return write(w->fd, "\0", 1) == 1 ? 0 : -errno;       /* fallback: drivers/files without the ioctl */
}
int wd_pl_attach(wd_t *w, io_t *io, const char *ch)
{ int i = io_find(io, ch); if (i < 0 || !io_is_output(io, i)) return -EINVAL; w->io = io; w->pl_idx = i; return 0; }
int wd_pl_toggle(wd_t *w)
{
	if (!w->io) return -ENODEV;
	w->pl_state = !w->pl_state; w->toggles++; return io_set(w->io, w->pl_idx, w->pl_state);
}
int wd_close(wd_t *w, bool disarm)
{
	if (w->fd >= 0) { if (disarm && write(w->fd, "V", 1) < 0) {} close(w->fd); w->fd = -1; }
	return 0;
}
