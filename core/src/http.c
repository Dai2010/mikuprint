#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* Reads the status line out of an HTTP response, e.g. "HTTP/1.1 200 OK". */
static int parse_status(const char *s)
{
    int code = 0;
    if (sscanf(s, "HTTP/%*d.%*d %d", &code) != 1)
        return -1;
    return code;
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

    int send_failed = bad < 0 ||
                      kp_tcp_send_all(fd, req.p, req.len) != 0;
    kp_buf_free(&req);
    if (send_failed) {
        close(fd);
        return -1;
    }

    kp_buf_t raw = {0};
    kp_tcp_read_all(fd, &raw, timeout_ms);
    close(fd);

    if (!raw.p || raw.len == 0) {
        kp_buf_free(&raw);
        return -1;
    }

    char *hdr_end = strstr(raw.p, "\r\n\r\n");
    size_t hlen = hdr_end ? (size_t)(hdr_end - raw.p) : raw.len;

    /* strcasestr 需要 NUL 结尾，而 body 可能是二进制，单独拷一份头。 */
    char *hcopy = malloc(hlen + 1);
    if (!hcopy) {
        kp_buf_free(&raw);
        return -1;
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
    kp_buf_free(&raw);
    return 0;
}

int kp_http_get(const char *ip, int port, const char *path, int timeout_ms,
                int *status_out, kp_buf_t *body)
{
    return kp_http_request(ip, port, "GET", path, NULL, NULL, 0, timeout_ms,
                           status_out, NULL, body);
}
