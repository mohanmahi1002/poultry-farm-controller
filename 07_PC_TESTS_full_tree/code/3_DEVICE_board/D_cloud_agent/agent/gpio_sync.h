#ifndef POULTRY_GPIO_SYNC_H
#define POULTRY_GPIO_SYNC_H
#include <stddef.h>

typedef struct gpio_sync gpio_sync_t;
typedef int (*gpio_post_fn)(void *context, const char *body, size_t body_len, char *response, size_t response_cap);

typedef struct {
    const char *sysfs_root;
    const char *led_root;
    const char *dev_root;
    const char *proc_root;
    const char *debug_gpio_file;
    const char *legacy_conf;
    const char *legacy_scripts_dir;
    const char *legacy_aux_dir;
    const char *tmp_dir;
    int gpio_only;
} gpio_sync_options_t;

/* Missing/empty poultry io_map is permitted only when gpio_only is enabled and
 * no poultryd process is present. Unknown legacy ownership fails closed. */
gpio_sync_t *gpio_sync_open_ex(const char *pins_path, const char *poultry_io_map_path,
                               const gpio_sync_options_t *options,
                               char *err, size_t err_cap);
/* Compatibility wrapper for existing host callers. */
gpio_sync_t *gpio_sync_open(const char *pins_path, const char *poultry_io_map_path,
                            const char *sysfs_root, const char *tmp_dir,
                            char *err, size_t err_cap);
int gpio_sync_write_draft(const char *out_path, const char *dev_root,
                          const char *sysfs_root, const char *led_root,
                          const char *debug_gpio_file, char *err, size_t err_cap);
int gpio_sync_boot_report(gpio_sync_t *gpio, const char *device_key,
                          gpio_post_fn post, void *post_context);
int gpio_sync_tick(gpio_sync_t *gpio, const char *device_key,
                   gpio_post_fn post, void *post_context);
int gpio_sync_interval_s(const gpio_sync_t *gpio, int idle_s, int pending_s);
int gpio_sync_pending(const gpio_sync_t *gpio);
void gpio_sync_close(gpio_sync_t *gpio);
#endif
