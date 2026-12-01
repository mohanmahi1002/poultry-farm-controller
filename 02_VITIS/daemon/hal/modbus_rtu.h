/* Modbus RTU master over a tty. Never opens the console UART (ttyPS0 / console= from /proc/cmdline). */
#ifndef HAL_MODBUS_H
#define HAL_MODBUS_H
#include "hal_types.h"
#include <stddef.h>
#define MB_OK 0
#define MB_ERR_IO (-1)
#define MB_ERR_TIMEOUT (-2)
#define MB_ERR_CRC (-3)
#define MB_ERR_SHORT (-4)
#define MB_ERR_EXC (-5)         /* slave exception; code in mb_last_exception() */
#define MB_ERR_MISMATCH (-6)
#define MB_ERR_CONSOLE (-7)
#define MB_ERR_CFG (-8)
#define MB_ERR_UNCONFIGURED (-9)
#define MB_MAX_SENSORS 16
typedef struct mb mb_t;
typedef void (*mb_de_fn)(void *ctx, bool transmit);       /* RS-485 DE/RE control hook (direction "gpio") */
uint16_t mb_crc16(const uint8_t *buf, size_t len);
const char *mb_strerr(int err);
bool mb_is_console_tty(const char *dev);                  /* true for ttyPS0, /dev/console, console= in /proc/cmdline */
/* allow_todo=false: any TODO_USER value is a load error (listing the field); never guessed. */
mb_t *mb_load_config(const char *path, bool allow_todo, char *err, size_t el);
int mb_open(mb_t *m, mb_de_fn de, void *de_ctx);
const char *mb_de_channel(const mb_t *m);                 /* io channel name for direction "gpio" ("" if none) */
int mb_sensor_count(const mb_t *m);
const char *mb_sensor_name(const mb_t *m, int i);
int mb_read_regs(mb_t *m, uint8_t slave, uint8_t func, uint16_t start, uint16_t count, uint16_t *out);
int mb_last_exception(const mb_t *m);
int mb_poll(mb_t *m, int sensor_idx, uint32_t now_ms, hal_sensor_t *out);   /* never blocks longer than retries*timeout */
void mb_close(mb_t *m);
#endif
