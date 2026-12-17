#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* LPD (RFC 1179) 最小子集。所有步骤都先等 1 字节 ACK (0x00)：
 *   1. \x02<queue>\n
 *   2. \x02<len> cfA001mikuprint\n + control
 *   3. \x03<len> dfA001mikuprint\n + data
 * 控制文件只含 H/P/J/l/U/N 六行，与 CUPS lpd backend 的线格式一致。 */

int kp_lpd_port(void)
{
    const char *e = getenv("KP_LPD_PORT");
    if (e && *e) {
        int p = atoi(e);
        if (p > 0 && p < 65536)
            return p;
    }
    return 515;
}

/* 返回 0=ACK，1=NAK/拒绝，-1=超时/断开。 */
static int lpd_read_ack(int fd, int timeout_ms)
{
    struct pollfd pfd = {fd, POLLIN, 0};
    int pr = poll(&pfd, 1, timeout_ms > 0 ? timeout_ms : 8000);
    if (pr <= 0)
        return -1;
    unsigned char st = 0;
    ssize_t r = recv(fd, &st, 1, 0);
    if (r != 1)
        return -1;
    return st == 0 ? 0 : 1;
}

static int lpd_cmd(int fd, const char *line, size_t n, int timeout_ms)
{
    if (kp_tcp_send_all(fd, line, n) != 0)
        return -1;
    return lpd_read_ack(fd, timeout_ms);
}

static int lpd_write_step(int fd, const char *hdr, size_t hdr_n,
                          const void *data, size_t data_n,
                          int timeout_ms, int after_data)
{
    int st = lpd_cmd(fd, hdr, hdr_n, timeout_ms);
    if (st != 0)
        return -1;
    if (data_n && kp_tcp_send_all(fd, data, data_n) != 0)
        return -2;
    st = lpd_read_ack(fd, timeout_ms);
    if (st == 0)
        return 0;
    if (after_data)
        return st > 0 ? -1 : -2;
    return -1;
}

int kp_lpd_send_file(const char *ip, const char *queue,
                     const uint8_t *data, size_t len, int timeout_ms,
                     char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (!ip || !queue || !*queue || !data || !len) {
        if (err && errsz)
            snprintf(err, errsz, "没有可发送的内容");
        return -1;
    }
    for (const char *q = queue; *q; q++) {
        if (*q == '\n' || *q == '\r' || *q == ' ' || *q == '\t') {
            if (err && errsz)
                snprintf(err, errsz, "LPD 队列名无效");
            return -1;
        }
    }
    if (timeout_ms <= 0)
        timeout_ms = 8000;

    int fd = kp_tcp_connect(ip, kp_lpd_port(), timeout_ms);
    if (fd < 0) {
        if (err && errsz)
            snprintf(err, errsz, "LPD 515 连不上");
        return -1;
    }

    char line[512];
    int n = snprintf(line, sizeof line, "\x02%s\n", queue);
    int st = lpd_cmd(fd, line, (size_t)n, timeout_ms);
    if (st != 0) {
        close(fd);
        if (err && errsz)
            snprintf(err, errsz, st > 0 ? "LPD 队列被拒绝" : "LPD 队列无响应");
        return -1;
    }

    const char *job = "001mikuprint";
    char control[512];
    int clen = snprintf(control, sizeof control,
                        "Hmikuprint\n"
                        "Pmikuprint\n"
                        "Jmikuprint\n"
                        "ldfA%s\n"
                        "UdfA%s\n"
                        "Nmikuprint\n",
                        job, job);
    if (clen <= 0 || (size_t)clen >= sizeof control) {
        close(fd);
        if (err && errsz)
            snprintf(err, errsz, "LPD 控制文件构造失败");
        return -1;
    }

    n = snprintf(line, sizeof line, "\x02%zu cfA%s\n", (size_t)clen, job);
    st = lpd_write_step(fd, line, (size_t)n, control, (size_t)clen,
                        timeout_ms, 0);
    if (st != 0) {
        close(fd);
        if (err && errsz)
            snprintf(err, errsz, "LPD 控制文件发送失败");
        return -1;
    }

    n = snprintf(line, sizeof line, "\x03%zu dfA%s\n", len, job);
    st = lpd_write_step(fd, line, (size_t)n, data, len, timeout_ms, 1);
    close(fd);
    if (st == 0)
        return 0;
    if (st == -2) {
        if (err && errsz)
            snprintf(err, errsz, "LPD 已发出，没有回执");
        return -2;
    }
    if (err && errsz)
        snprintf(err, errsz, "LPD 数据文件被拒绝");
    return -1;
}

void kp_lpd_register(const char *ip, const char *queue)
{
    if (!ip || !*ip || !queue || !*queue)
        return;
    kp_cap_cache_set_lpd(ip, queue);
}
