#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <string.h>

#ifdef KP_HAVE_TLS

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int kp_tls_available(void) { return 1; }

static int tcp_connect_blocking(const char *ip, int port, int timeout_ms)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &sa.sin_addr) != 1)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int kp_http_get_tls(const char *ip, int port, const char *path, int timeout_ms,
                    int *status_out, kp_buf_t *body)
{
    static int inited;
    if (!inited) {
        SSL_library_init();
        SSL_load_error_strings();
        OpenSSL_add_all_algorithms();
        inited = 1;
    }

    int fd = tcp_connect_blocking(ip, port, timeout_ms);
    if (fd < 0)
        return -1;

    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        close(fd);
        return -1;
    }
    /* 打印机基本都用自签证书，这里不做链路校验，只取状态。 */
    SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);

    SSL *ssl = SSL_new(ctx);
    if (!ssl) {
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }
    SSL_set_fd(ssl, fd);
    SSL_set_tlsext_host_name(ssl, ip);

    if (SSL_connect(ssl) != 1) {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        close(fd);
        return -1;
    }

    char req[512];
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\n"
                     "Host: %s:%d\r\n"
                     "User-Agent: kamiprint/0.1\r\n"
                     "Accept: */*\r\n"
                     "Connection: close\r\n\r\n",
                     path, ip, port);
    if (n > 0)
        SSL_write(ssl, req, n);

    kp_buf_t raw = {0};
    char tmp[4096];
    for (;;) {
        int r = SSL_read(ssl, tmp, sizeof tmp);
        if (r <= 0)
            break;
        if (kp_buf_add(&raw, tmp, (size_t)r) < 0)
            break;
    }

    SSL_shutdown(ssl);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
    close(fd);

    if (!raw.p) {
        kp_buf_free(&raw);
        return -1;
    }

    int code = -1;
    sscanf(raw.p, "HTTP/%*d.%*d %d", &code);
    if (status_out)
        *status_out = code;

    if (body) {
        char *hdr_end = strstr(raw.p, "\r\n\r\n");
        if (hdr_end)
            kp_buf_add(body, hdr_end + 4, raw.len - (size_t)(hdr_end + 4 - raw.p));
        else
            kp_buf_add(body, raw.p, raw.len);
    }
    kp_buf_free(&raw);
    return 0;
}

#else

int kp_tls_available(void) { return 0; }

int kp_http_get_tls(const char *ip, int port, const char *path, int timeout_ms,
                    int *status_out, kp_buf_t *body)
{
    (void)ip;
    (void)port;
    (void)path;
    (void)timeout_ms;
    (void)status_out;
    (void)body;
    return -1;
}

#endif
