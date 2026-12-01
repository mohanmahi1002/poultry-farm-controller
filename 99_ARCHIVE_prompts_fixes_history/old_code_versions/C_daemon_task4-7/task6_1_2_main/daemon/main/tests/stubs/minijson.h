#ifndef MINIJSON_H
#define MINIJSON_H
/* STUB-only flattening JSON reader: objects -> dotted keys, arrays skipped. */
#include <stddef.h>
typedef struct { char key[64]; char val[160]; char kind; /* s n b z a */ } mj_kv_t;
typedef struct { mj_kv_t kv[96]; int n; } mj_doc_t;
int mj_parse(const char *s, size_t len, mj_doc_t *d);   /* 0 ok, -1 bad */
const mj_kv_t *mj_find(const mj_doc_t *d, const char *key);
int mj_read_file(const char *path, char *buf, size_t cap, size_t *len);
#endif
