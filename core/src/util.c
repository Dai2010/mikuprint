#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

int kp_raw_port(void)
{
    const char *e = getenv("KP_RAW_PORT");
    if (e && *e) {
        int p = atoi(e);
        if (p > 0 && p < 65536)
            return p;
    }
    return 9100;
}

long long kp_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int kp_str_eqi(const char *a, const char *b)
{
    return strcasecmp(a, b) == 0;
}

void kp_trim(char *s)
{
    char *p = s;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
}

int kp_ip4_parse(const char *s, uint32_t *out)
{
    unsigned a, b, c, d;
    char tail;
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4)
        return -1;
    if (a > 255 || b > 255 || c > 255 || d > 255)
        return -1;
    *out = (a << 24) | (b << 16) | (c << 8) | d;
    return 0;
}

void kp_ip4_format(uint32_t ip, char *buf, size_t n)
{
    snprintf(buf, n, "%u.%u.%u.%u",
             (ip >> 24) & 0xff, (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff);
}

void kp_buf_free(kp_buf_t *b)
{
    free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
}

int kp_buf_add(kp_buf_t *b, const void *data, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->len + n + 1)
            cap *= 2;
        char *p = realloc(b->p, cap);
        if (!p)
            return -1;
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->len, data, n);
    b->len += n;
    b->p[b->len] = '\0';
    return 0;
}

int kp_buf_adds(kp_buf_t *b, const char *s)
{
    return kp_buf_add(b, s, strlen(s));
}

int kp_buf_addf(kp_buf_t *b, const char *fmt, ...)
{
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0)
        return -1;
    if ((size_t)n >= sizeof tmp)
        n = (int)sizeof tmp - 1;
    return kp_buf_add(b, tmp, (size_t)n);
}

/* HTTP/1.1 chunked: <hex>[;ext]\r\n<data>\r\n ... 0\r\n\r\n */
int kp_dechunk(kp_buf_t *b)
{
    if (!b || !b->p || !b->len)
        return -1;

    kp_buf_t out = {0};
    size_t i = 0;
    while (i < b->len) {
        size_t start = i;
        while (i < b->len && b->p[i] != '\r')
            i++;
        if (i >= b->len)
            break;

        char sizebuf[24];
        size_t sl = i - start;
        if (sl >= sizeof sizebuf)
            sl = sizeof sizebuf - 1;
        memcpy(sizebuf, b->p + start, sl);
        sizebuf[sl] = '\0';

        unsigned long sz = strtoul(sizebuf, NULL, 16);
        i += 2; /* CRLF */
        if (sz == 0)
            break;
        if (i + sz > b->len)
            sz = b->len - i;
        kp_buf_add(&out, b->p + i, sz);
        i += sz;
        if (i + 1 < b->len && b->p[i] == '\r')
            i += 2;
    }

    if (!out.p) {
        kp_buf_free(&out);
        return -1;
    }
    kp_buf_free(b);
    *b = out;
    return 0;
}
