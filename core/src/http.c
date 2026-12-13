#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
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

int kp_http_get(const char *ip, int port, const char *path, int timeout_ms,
                int *status_out, kp_buf_t *body)
{
    int fd = kp_tcp_connect(ip, port, timeout_ms);
    if (fd < 0)
        return -1;

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s:%d\r\n"
                     "User-Agent: kamiprint/0.1\r\n"
                     "Accept: */*\r\n"
                     "Connection: close\r\n\r\n",
                     path, ip, port);
    if (n <= 0 || kp_tcp_send_all(fd, req, (size_t)n) != 0) {
        close(fd);
        return -1;
    }

    kp_buf_t raw = {0};
    kp_tcp_read_all(fd, &raw, timeout_ms);
    close(fd);

    if (!raw.p) {
        kp_buf_free(&raw);
        return -1;
    }

    char *hdr_end = strstr(raw.p, "\r\n\r\n");
    int code = parse_status(raw.p);
    if (status_out)
        *status_out = code;

    if (body) {
        if (hdr_end)
            kp_buf_add(body, hdr_end + 4, raw.len - (size_t)(hdr_end + 4 - raw.p));
        else
            kp_buf_add(body, raw.p, raw.len);
    }
    kp_buf_free(&raw);
    return 0;
}
