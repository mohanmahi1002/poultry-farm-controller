/* Tiny strict JSON reader (no deps). Config values may be the string "TODO_USER"/"TODO_FROM_XSA":
 * the cfg_* getters report those distinctly so nothing is ever guessed. */
#ifndef HAL_JSON_H
#define HAL_JSON_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } jtype_t;
typedef struct jv { jtype_t t; double num; bool b; char *str; struct jv **items; char **keys; size_t n; } jv_t;
jv_t *json_parse(const char *text, char *err, size_t el);
jv_t *json_load(const char *path, char *err, size_t el);
void json_free(jv_t *v);
const jv_t *jget(const jv_t *o, const char *key);     /* NULL if absent / not object */
size_t jlen(const jv_t *a);                            /* array length (0 if not array) */
const jv_t *jat(const jv_t *a, size_t i);
bool j_is_todo(const jv_t *v);                         /* string starting with TODO */
#define CFG_OK 0
#define CFG_MISSING (-1)
#define CFG_TODO (-2)
#define CFG_BADTYPE (-3)
int cfg_i64(const jv_t *o, const char *key, int64_t *out);   /* number or "0x.." string */
int cfg_dbl(const jv_t *o, const char *key, double *out);
int cfg_bool(const jv_t *o, const char *key, bool *out);
const char *cfg_str(const jv_t *o, const char *key, const char *def);
/* Calls cb(path) for every TODO string in the tree (used by `hal_test modbus todo`). */
void json_list_todos(const jv_t *v, const char *prefix, void (*cb)(const char *path, void *u), void *u);
#endif
