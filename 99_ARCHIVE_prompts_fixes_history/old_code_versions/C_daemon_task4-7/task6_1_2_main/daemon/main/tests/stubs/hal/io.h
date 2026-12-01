#ifndef HAL_IO_H
#define HAL_IO_H
/* ASSUMED API (stub). Real daemon/hal/io.h was not provided. */
#include <stdbool.h>
#include <stddef.h>
typedef struct io io_t;
io_t *io_open(const char *io_map_path, const char *backend, char *err, size_t en);   /* outputs go safe on open */
bool io_has_channel(const io_t *io, const char *name);
int  io_write(io_t *io, const char *name, bool v);          /* 0 ok, <0 error */
int  io_read(io_t *io, const char *name, bool *v);          /* 0 ok, <0 error */
void io_all_safe(io_t *io);
const char *io_backend(const io_t *io);
void io_close(io_t *io);
/* stub-only test hooks (sim backend) */
void io_sim_set(io_t *io, const char *name, bool v);
bool io_sim_get(const io_t *io, const char *name);
void io_sim_fail_writes(io_t *io, bool fail);
#endif
