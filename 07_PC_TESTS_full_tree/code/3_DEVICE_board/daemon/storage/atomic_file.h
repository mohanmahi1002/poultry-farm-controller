/* atomic_file.h - crash-safe file replace shared by settings and state (internal helper). */
#ifndef ATOMIC_FILE_H
#define ATOMIC_FILE_H
#include <stddef.h>
#define AF_PATH 320
#define AF_MAX 32768
typedef int (*af_check_fn)(const char *data, size_t len);   /* 0 = content is good */
/* Reads a whole file, NUL-terminates. <0: missing/unreadable (-1) or larger than cap-1 (-2). */
int af_read(const char *path, char *buf, size_t cap, size_t *len);
/* dir/name.tmp -> fsync -> (keep old as name.bak if check() accepts it) -> rename -> fsync(dir).
 * *crash_hook (may be NULL): when non-zero the call stops right after the temp write, returns -3
 * and clears the hook (one-shot, used by tests). Returns 0 or <0. Not thread safe (static buffer). */
int af_write(const char *dir, const char *name, const char *data, size_t len, af_check_fn check, int *crash_hook);
#endif
