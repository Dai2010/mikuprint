#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

/* Reads the status line out of an HTTP response, e.g. "HTTP/1.1 200 OK". */
static int parse_status(const char *s)
{
    int code = 0;
    if (sscanf(s, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
}

/* chunked 编码是否已经收到结尾的 0 块。
 * 打印机普遍用 keep-alive，不自己判完就会一直等到超时。 */
static int chunked_complete(const char *b, size_t len)
{
    size_t i = 0;
    while (i < len) {
        const char *cr = memchr(b + i, '\r', len - i);
        if (!cr)
            return 0;
        size_t line = (size_t)(cr - (b + i));
        char buf[24];
        size_t n = line < sizeof buf - 1 ? line : sizeof buf - 1;
        memcpy(buf, b + i, n);
        buf[n] = '\0';

        char *end = NULL;
        unsigned long sz = strtoul(buf, &end, 16);
        if (end == buf)
            return 0;

        size_t next = i + line + 2;
        if (sz == 0)
            return 1;
        if (next + sz > len)
            return 0;
        next += sz;
        if (next + 1 >= len)
            return 0;
        next += 2; /* chunk 尾的 CRLF */
        i = next;
    }
    return 0;
}

/* 响应是否已经完整：有 Content-Length 就等到那么多字节，
 * chunked 就等结尾块，两者都没有才靠 EOF。 */
static int response_complete(const char *raw, size_t len)
{
    const char *hdr_end = strstr(raw, "\r\n\r\n");
    if (!hdr_end)
        return 0;
    size_t hlen = (size_t)(hdr_end - raw);
    const char *body = hdr_end + 4;
    size_t blen = len - hlen - 4;

    char *hcopy = malloc(hlen + 1);
    if (!hcopy)
        return 1;
    memcpy(hcopy, raw, hlen);
    hcopy[hlen] = '\0';

    int done = 0;
    if (strcasestr(hcopy, "transfer-encoding:") && strcasestr(hcopy, "chunked")) {
        done = chunked_complete(body, blen);
    } else {
        const char *cl = strcasestr(hcopy, "content-length:");
        if (cl) {
            unsigned long want = strtoul(cl + strlen("content-length:"), NULL, 10);
            done = blen >= want;
        }
    }
    free(hcopy);
    return done;
}

/* 读到响应自己声明的结尾就停：有 Content-Length 就等够那么多字节，
 * chunked 就等结尾块。打印机普遍 keep-alive，不自己判完就会一直等到
 * 超时 —— IPP 一单能白等满 8 秒才返回。 */
long kp_tcp_read_http(int fd, kp_buf_t *out, int timeout_ms)
{
    long long deadline = kp_now_ms() + timeout_ms;
    char tmp[8192];
    for (;;) {
        long long left = deadline - kp_now_ms();
        if (left <= 0)
            break;
        struct pollfd pfd = {fd, POLLIN, 0};
        if (poll(&pfd, 1, (int)left) <= 0)
            break;
        ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r <= 0)
            break;
        if (kp_buf_add(out, tmp, (size_t)r) < 0)
            break;
        if (response_complete(out->p, out->len))
            break;
    }
    return (long)out->len;
}

static void read_response(int fd, kp_buf_t *raw, int timeout_ms)
{
    kp_tcp_read_http(fd, raw, timeout_ms);
}

int kp_http_request(const char *ip, int port, const char *method, const char *path,
                    const char *ctype, const void *body, size_t body_len,
                    int timeout_ms, int *status_out,
                    kp_buf_t *headers, kp_buf_t *out_body)
{
    if (status_out)
        *status_out = -1;

    int fd = kp_tcp_connect(ip, port, timeout_ms);
    if (fd < 0)
        return -1;

    kp_buf_t req = {0};
    int bad = kp_buf_addf(&req,
                          "%s %s HTTP/1.1\r\n"
                          "Host: %s:%d\r\n"
                          "User-Agent: mikuprint/0.1\r\n"
                          "Accept: */*\r\n"
                          "Connection: close\r\n",
                          method, path, ip, port);
    if (!bad && body && body_len)
        bad = kp_buf_addf(&req, "Content-Type: %s\r\nContent-Length: %zu\r\n",
                          ctype ? ctype : "application/octet-stream", body_len);
    if (!bad)
        bad = kp_buf_add(&req, "\r\n", 2);
    if (!bad && body && body_len)
        bad = kp_buf_add(&req, body, body_len);

    int send_failed = bad < 0 || kp_tcp_send_all(fd, req.p, req.len) != 0;
    kp_buf_free(&req);
    if (send_failed) {
        close(fd);
        /* -2：连上了但请求没干净写出去，对端可能已经收到一部分。 */
        return -2;
    }

    kp_buf_t raw = {0};
    read_response(fd, &raw, timeout_ms);
    close(fd);

    if (!raw.p || raw.len == 0) {
        kp_buf_free(&raw);
        /* -3：请求发出去了，对端一个字节都没回 —— 作业可能已被收下。 */
        return -3;
    }

    char *hdr_end = strstr(raw.p, "\r\n\r\n");
    size_t hlen = hdr_end ? (size_t)(hdr_end - raw.p) : raw.len;

    /* strcasestr 需要 NUL 结尾，而 body 可能是二进制，单独拷一份头。 */
    char *hcopy = malloc(hlen + 1);
    if (!hcopy) {
        kp_buf_free(&raw);
        return -3;
    }
    memcpy(hcopy, raw.p, hlen);
    hcopy[hlen] = '\0';

    int code = parse_status(hcopy);
    if (status_out)
        *status_out = code;
    if (headers)
        kp_buf_add(headers, hcopy, hlen);

    int chunked = strcasestr(hcopy, "transfer-encoding:") != NULL &&
                  strcasestr(hcopy, "chunked") != NULL;
    free(hcopy);

    if (out_body) {
        if (hdr_end)
            kp_buf_add(out_body, hdr_end + 4, raw.len - (size_t)(hdr_end + 4 - raw.p));
        else
            kp_buf_add(out_body, raw.p, raw.len);
        if (chunked && out_body->len)
            kp_dechunk(out_body);
    }
    if (kp_log_active()) {
        kp_log_line("HTTP %s %s://%s:%d%s -> %d req=%zu resp=%zu",
                    method, port == 443 ? "https" : "http", ip, port, path,
                    code, body_len, raw.len);
        if (body && body_len)
            kp_log_blob("  >", body, body_len);
        kp_log_blob("  <", raw.p, raw.len);
    }
    kp_buf_free(&raw);
    return 0;
}

int kp_http_get(const char *ip, int port, const char *path, int timeout_ms,
                int *status_out, kp_buf_t *body)
{
    return kp_http_request(ip, port, "GET", path, NULL, NULL, 0, timeout_ms,
                           status_out, NULL, body);
}
