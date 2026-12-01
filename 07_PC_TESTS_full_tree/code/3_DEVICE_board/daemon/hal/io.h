/* io.h - digital I/O with backends chosen per channel from io_map.json:
 *   sysfs_gpio  (/sys/class/gpio, global number = chip_base + line; chip_base default 512)
 *   gpiod       (Linux GPIO character-device ABI v2; chip path + line offset)
 *   axi_gpio    (Xilinx AXI GPIO registers via UIO or /dev/mem; addresses from config)
 *   led         (/sys/class/leds/<name>/brightness; read-back is LED-driver state, not an electrical measurement)
 *   sim         (in-memory, optionally logged)
 * Logical levels in/out: true = "active" (active_low handled here). Outputs are driven to
 * their `safe` level on open and on io_close / io_all_safe, EXCEPT outputs marked "hold":true (Fix 5c), which keep their last value. */
#ifndef HAL_IO_H
#define HAL_IO_H
#include <stdbool.h>
#include <stdio.h>
#include <stddef.h>
typedef struct io io_t;
io_t *io_open(const char *map_path, const char *force_backend /* "sim" or NULL */, char *err, size_t el);
int io_count(const io_t *io);
int io_find(const io_t *io, const char *name);          /* index or -1 */
const char *io_name(const io_t *io, int idx);
bool io_is_output(const io_t *io, int idx);
bool io_is_hold(const io_t *io, int idx);              /* Fix 5c: output with "hold":true (skipped by safe / close / open) */
const char *io_backend_name(const io_t *io, int idx);
int io_set(io_t *io, int idx, bool on);                 /* 0 ok, <0 -errno-ish */
int io_get(io_t *io, int idx, bool *on);
int  io_all_safe(io_t *io);                             /* drives all !hold outputs safe; 0 ok or first <0 error */
int  io_close(io_t *io);                                /* drives outputs safe first, always frees; 0 ok or <0 */
void io_set_sim_log(io_t *io, FILE *f);                 /* sim output changes are printed here */
int io_sim_set_input(io_t *io, const char *name, bool on);
#endif
