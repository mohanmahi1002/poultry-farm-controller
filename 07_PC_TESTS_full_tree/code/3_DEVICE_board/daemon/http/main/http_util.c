/*
 * http_util.c - helpers for the poultryd HTTP server (Task 6.2)
 *
 * Minimal top level JSON reader. Not a general parser: it validates syntax,
 * then finds a key at nesting depth 1 and reads a string, number or bool.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "http_util.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MAX_DEPTH 16

int http_ct_equal(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned d = (unsigned)(la ^ lb);
    size_t i;

    for (i = 0; i < 256; i++) {
        unsigned char ca = (i < la) ? (unsigned char)a[i] : 0u;
        unsigned char cb = (i < lb) ? (unsigned char)b[i] : 0u;
        d |= (unsigned)(ca ^ cb);
    }
    return d == 0;
}

const char *http_status_text(int code)
{
    switch (code) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 422: return "Unprocessable Entity";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    default:  return "Error";
    }
}

/* ---- JSON scanning ------------------------------------------------------ */

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

static const char *skip_string(const char *p)   /* p at opening quote */
{
    p++;
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (c == '\\') {
            if (p[1] == '\0')
                return NULL;
            p += 2;
            continue;
        }
        if (c == '"')
            return p + 1;
        if (c < 0x20)
            return NULL;
        p++;
    }
    return NULL;
}

static const char *skip_value(const char *p, int depth)
{
    p = skip_ws(p);
    if (depth > JSON_MAX_DEPTH)
        return NULL;

    if (*p == '"')
        return skip_string(p);

    if (*p == '{') {
        p = skip_ws(p + 1);
        if (*p == '}')
            return p + 1;
        for (;;) {
            p = skip_ws(p);
            if (*p != '"')
                return NULL;
            p = skip_string(p);
            if (!p)
                return NULL;
            p = skip_ws(p);
            if (*p != ':')
                return NULL;
            p = skip_value(p + 1, depth + 1);
            if (!p)
                return NULL;
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == '}')  return p + 1;
            return NULL;
        }
    }

    if (*p == '[') {
        p = skip_ws(p + 1);
        if (*p == ']')
            return p + 1;
        for (;;) {
            p = skip_value(p, depth + 1);
            if (!p)
                return NULL;
            p = skip_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == ']')  return p + 1;
            return NULL;
        }
    }

    if (strncmp(p, "true", 4) == 0)  return p + 4;
    if (strncmp(p, "false", 5) == 0) return p + 5;
    if (strncmp(p, "null", 4) == 0)  return p + 4;

    if (*p == '-' || (*p >= '0' && *p <= '9')) {
        char *end;
        (void)strtod(p, &end);
        if (end == p)
            return NULL;
        /* strtod accepts hex, inf, nan and leading '+': JSON does not. */
        {
            const char *q;
            for (q = p; q < end; q++)
                if (!((*q >= '0' && *q <= '9') || *q == '-' || *q == '+' ||
                      *q == '.' || *q == 'e' || *q == 'E'))
                    return NULL;
        }
        return end;
    }
    return NULL;
}

int http_json_validate(const char *json)
{
    const char *p;

    if (!json)
        return 0;
    p = skip_ws(json);
    if (*p != '{')
        return 0;
    p = skip_value(p, 0);
    if (!p)
        return 0;
    p = skip_ws(p);
    return *p == '\0';
}

/* Find top level key; returns pointer to the value start, NULL if absent
 * or the text is malformed. */
static const char *find_key(const char *json, const char *key)
{
    size_t klen = strlen(key);
    const char *p = skip_ws(json);

    if (*p != '{')
        return NULL;
    p = skip_ws(p + 1);
    if (*p == '}')
        return NULL;
    for (;;) {
        const char *ks, *ke;

        p = skip_ws(p);
        if (*p != '"')
            return NULL;
        ks = p + 1;
        p = skip_string(p);
        if (!p)
            return NULL;
        ke = p - 1;
        p = skip_ws(p);
        if (*p != ':')
            return NULL;
        p = skip_ws(p + 1);
        if ((size_t)(ke - ks) == klen && memcmp(ks, key, klen) == 0)
            return p;
        p = skip_value(p, 1);
        if (!p)
            return NULL;
        p = skip_ws(p);
        if (*p == ',') { p++; continue; }
        return NULL;
    }
}

int http_json_get_str(const char *json, const char *key, char *out, size_t n)
{
    const char *p = find_key(json, key);
    size_t o = 0;

    if (!p)
        return 0;
    if (*p != '"' || n == 0)
        return -1;
    p++;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\') {
            char e = *p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case '"': case '\\': case '/': c = e; break;
            case 'u': {
                unsigned v = 0;
                int i;
                for (i = 0; i < 4; i++) {
                    char h = p[i];
                    v <<= 4;
                    if (h >= '0' && h <= '9')      v |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
                    else return -1;
                }
                p += 4;
                c = (v < 0x80u && v != 0u) ? (char)v : '?';
                break;
            }
            default: return -1;
            }
        }
        if (o + 1 >= n)
            return -1;                      /* too long */
        out[o++] = c;
    }
    out[o] = '\0';
    return 1;
}

int http_json_get_num(const char *json, const char *key, double *out)
{
    const char *p = find_key(json, key);
    const char *e;

    if (!p)
        return 0;
    if (!(*p == '-' || (*p >= '0' && *p <= '9')))
        return -1;
    e = skip_value(p, 1);
    if (!e)
        return -1;
    errno = 0;
    *out = strtod(p, NULL);
    return errno == ERANGE ? -1 : 1;
}

int http_json_get_bool(const char *json, const char *key, int *out)
{
    const char *p = find_key(json, key);

    if (!p)
        return 0;
    if (strncmp(p, "true", 4) == 0)  { *out = 1; return 1; }
    if (strncmp(p, "false", 5) == 0) { *out = 0; return 1; }
    return -1;
}

size_t http_json_escape(char *out, size_t n, const char *s)
{
    size_t o = 0;

    if (n == 0)
        return 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        const char *rep = NULL;
        char tmp[8];

        if (c == '"')       rep = "\\\"";
        else if (c == '\\') rep = "\\\\";
        else if (c == '\n') rep = "\\n";
        else if (c == '\r') rep = "\\r";
        else if (c == '\t') rep = "\\t";
        else if (c < 0x20) {
            static const char hex[] = "0123456789abcdef";
            tmp[0] = '\\'; tmp[1] = 'u'; tmp[2] = '0'; tmp[3] = '0';
            tmp[4] = hex[c >> 4]; tmp[5] = hex[c & 15]; tmp[6] = '\0';
            rep = tmp;
        }
        if (rep) {
            size_t l = strlen(rep);
            if (o + l + 1 > n)
                break;
            memcpy(out + o, rep, l);
            o += l;
        } else {
            if (o + 2 > n)
                break;
            out[o++] = (char)c;
        }
    }
    out[o] = '\0';
    return o;
}

int http_query_long(const char *query, const char *key, long def, long *out)
{
    size_t klen = strlen(key);
    const char *p = query;

    *out = def;
    if (!p)
        return 0;
    while (*p) {
        const char *amp = strchr(p, '&');
        size_t seglen = amp ? (size_t)(amp - p) : strlen(p);

        if (seglen > klen && memcmp(p, key, klen) == 0 && p[klen] == '=') {
            char tmp[24];
            char *end;
            size_t vl = seglen - klen - 1;
            long v;

            if (vl == 0 || vl >= sizeof tmp)
                return -1;
            memcpy(tmp, p + klen + 1, vl);
            tmp[vl] = '\0';
            errno = 0;
            v = strtol(tmp, &end, 10);
            if (*end != '\0' || errno == ERANGE)
                return -1;
            *out = v;
            return 1;
        }
        if (!amp)
            break;
        p = amp + 1;
    }
    return 0;
}
