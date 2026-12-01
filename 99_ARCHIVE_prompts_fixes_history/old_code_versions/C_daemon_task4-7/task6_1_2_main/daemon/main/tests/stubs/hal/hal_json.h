#ifndef HAL_JSON_H
#define HAL_JSON_H
/* ASSUMED API (stub). Real daemon/hal/hal_json.h was not provided. */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef struct hj hj_t;
hj_t *hj_open_file(const char *path, char *err, size_t en);        /* NULL on error */
bool hj_has(const hj_t *h, const char *dotted_key);
const char *hj_str(const hj_t *h, const char *dotted_key, const char *def);
int64_t hj_int(const hj_t *h, const char *dotted_key, int64_t def);
void hj_close(hj_t *h);
#endif
