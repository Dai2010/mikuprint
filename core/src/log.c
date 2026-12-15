#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* 排障用的原始报文日志：默认关闭，打开后把每个 HTTP / 9100 请求与回复
 * 追加到同一个文件。正文只记头尾，避免一页 A4 把日志撑到几十 MB。 */

#define BLOB_HEAD 512
#define BLOB_TAIL 128

static FILE *g_fp;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

int kp_log_active(void)
{
    return g_fp != NULL;
}

int kp_log_enable(const char *path)
{
    kp_log_disable();
    if (!path || !*path)
        return 0;

    FILE *f = fopen(path, "a");
    if (!f)
        return -1;

    pthread_mutex_lock(&g_lock);
    g_fp = f;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

void kp_log_disable(void)
{
    pthread_mutex_lock(&g_lock);
    FILE *f = g_fp;
    g_fp = NULL;
    pthread_mutex_unlock(&g_lock);
    if (f)
        fclose(f);
}

static void stamp(char *out, size_t n)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    snprintf(out, n, "%02d:%02d:%02d.%03d",
             tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(ts.tv_nsec / 1000000));
}

void kp_log_line(const char *fmt, ...)
{
    if (!kp_log_active())
        return;

    char ts[16];
    stamp(ts, sizeof ts);

    pthread_mutex_lock(&g_lock);
    if (g_fp) {
        fprintf(g_fp, "%s ", ts);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(g_fp, fmt, ap);
        va_end(ap);
        fputc('\n', g_fp);
        fflush(g_fp);
    }
    pthread_mutex_unlock(&g_lock);
}

static void hex_dump(FILE *f, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (i && i % 32 == 0)
            fputs("\n    ", f);
        fprintf(f, "%02x", p[i]);
    }
}

void kp_wprint_log(const char *tag, const char *fmt, ...)
{
    if (!kp_log_active())
        return;
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    kp_log_line("%s: %s", tag ? tag : "wprint", msg);
}

void kp_log_blob(const char *tag, const void *data, size_t n)
{
    if (!kp_log_active() || !data || !n)
        return;

    const uint8_t *p = data;
    char ts[16];
    stamp(ts, sizeof ts);

    pthread_mutex_lock(&g_lock);
    if (g_fp) {
        fprintf(g_fp, "%s %s %zu bytes\n    ", ts, tag, n);
        if (n <= BLOB_HEAD) {
            hex_dump(g_fp, p, n);
        } else {
            hex_dump(g_fp, p, BLOB_HEAD);
            fprintf(g_fp, "\n    ... %zu bytes ...\n    ", n - BLOB_HEAD - BLOB_TAIL);
            hex_dump(g_fp, p + n - BLOB_TAIL, BLOB_TAIL);
        }
        fputc('\n', g_fp);
        fflush(g_fp);
    }
    pthread_mutex_unlock(&g_lock);
}
