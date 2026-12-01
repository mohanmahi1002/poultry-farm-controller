/* atomic_file.c - write temp, fsync, keep .bak, rename, fsync directory. */
#define _POSIX_C_SOURCE 200809L
#include "atomic_file.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int mkpath(char *o, const char *dir, const char *name, const char *suf)
{
	int n = snprintf(o, AF_PATH, "%s/%s%s", dir, name, suf);
	return (n < 0 || n >= AF_PATH) ? -1 : 0;
}

static int write_all(int fd, const char *p, size_t n)
{
	while (n) {
		ssize_t w = write(fd, p, n);
		if (w < 0) { if (errno == EINTR) continue; return -1; }
		p += w; n -= (size_t)w;
	}
	return 0;
}

int af_read(const char *path, char *buf, size_t cap, size_t *len)
{
	int fd = open(path, O_RDONLY);
	size_t n = 0;
	if (fd < 0) return -1;
	while (n < cap - 1) {
		ssize_t r = read(fd, buf + n, cap - 1 - n);
		if (r < 0) { if (errno == EINTR) continue; close(fd); return -1; }
		if (r == 0) break;
		n += (size_t)r;
	}
	if (n == cap - 1) {                      /* full: is there more? */
		char c;
		if (read(fd, &c, 1) > 0) { close(fd); return -2; }
	}
	close(fd);
	buf[n] = 0;
	if (len) *len = n;
	return 0;
}

static int write_plain(const char *path, const char *data, size_t len)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return -1;
	if (write_all(fd, data, len) < 0 || fsync(fd) < 0) { close(fd); return -1; }
	return close(fd);
}

/* the previous file becomes .bak only if it is still good, so a corrupt main never destroys a good .bak */
static void keep_backup(const char *mainp, const char *bakp, af_check_fn chk)
{
	static char buf[AF_MAX];
	size_t n;
	if (af_read(mainp, buf, sizeof buf, &n) < 0) return;
	if (chk && chk(buf, n) != 0) return;
	unlink(bakp);
	if (link(mainp, bakp) == 0) return;
	write_plain(bakp, buf, n);
}

static void sync_dir(const char *dir)
{
	int fd = open(dir, O_RDONLY);
	if (fd < 0) return;
	fsync(fd);
	close(fd);
}

int af_write(const char *dir, const char *name, const char *data, size_t len, af_check_fn check, int *crash_hook)
{
	char mainp[AF_PATH], tmpp[AF_PATH], bakp[AF_PATH];
	if (!dir || !name || !data) return -1;
	if (mkpath(mainp, dir, name, "") < 0 || mkpath(tmpp, dir, name, ".tmp") < 0 || mkpath(bakp, dir, name, ".bak") < 0) return -1;
	if (write_plain(tmpp, data, len) < 0) { unlink(tmpp); return -2; }
	if (crash_hook && *crash_hook) { *crash_hook = 0; return -3; }
	keep_backup(mainp, bakp, check);
	if (rename(tmpp, mainp) < 0) { unlink(tmpp); return -4; }
	sync_dir(dir);
	return 0;
}
