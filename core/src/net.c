#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "kp_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int kp_tcp_connect(const char *ip, int port, int timeout_ms)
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
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc == 0) {
        fcntl(fd, F_SETFL, fl); /* 立即连上时也得把非阻塞撤掉，否则大包发送会 EAGAIN */
        return fd;
    }
    if (errno != EINPROGRESS) {
        close(fd);
        return -1;
    }

    struct pollfd pfd = {fd, POLLOUT, 0};
    rc = poll(&pfd, 1, timeout_ms);
    if (rc <= 0) {
        close(fd);
        return -1;
    }
    int err = 0;
    socklen_t el = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) < 0 || err != 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, fl);
    return fd;
}

int kp_tcp_send_all(int fd, const void *data, size_t n)
{
    const unsigned char *p = data;
    long long deadline = kp_now_ms() + 8000;
    while (n) {
        ssize_t w = send(fd, p, n, 0);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            /* 发送缓冲满了：等可写再续，别把一张 A4 判成大失败。 */
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                long long left = deadline - kp_now_ms();
                if (left <= 0)
                    return -1;
                struct pollfd pfd = {fd, POLLOUT, 0};
                if (poll(&pfd, 1, (int)left) <= 0)
                    return -1;
                continue;
            }
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

long kp_tcp_read_all(int fd, kp_buf_t *out, int timeout_ms)
{
    char tmp[8192];
    long total = 0;
    long long deadline = kp_now_ms() + timeout_ms;
    for (;;) {
        long long left = deadline - kp_now_ms();
        if (left <= 0)
            break;
        struct pollfd pfd = {fd, POLLIN, 0};
        int pr = poll(&pfd, 1, (int)left);
        if (pr <= 0)
            break;
        ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r <= 0)
            break;
        if (kp_buf_add(out, tmp, (size_t)r) < 0)
            break;
        total += r;
    }
    return total;
}

int kp_local_subnet(char *buf, size_t n)
{
    struct ifaddrs *ifa0 = NULL, *ifa;
    uint32_t best = 0;
    uint32_t best_mask = 0;

    if (getifaddrs(&ifa0) != 0)
        return -1;

    for (ifa = ifa0; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (!(ifa->ifa_flags & IFF_UP) || (ifa->ifa_flags & IFF_LOOPBACK))
            continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
        uint32_t ip = ntohl(sin->sin_addr.s_addr);
        /* Skip link-local and CGNAT-ish ranges that cannot hold a printer. */
        if ((ip >> 24) == 127 || (ip >> 16) == 0xA9FE)
            continue;
        uint32_t mask = 0xFFFFFF00u;
        if (ifa->ifa_netmask) {
            struct sockaddr_in *m = (struct sockaddr_in *)ifa->ifa_netmask;
            if (m->sin_addr.s_addr)
                mask = ntohl(m->sin_addr.s_addr);
        }
        /* Prefer Wi-Fi/Ethernet style private ranges. */
        if (!best || ((ip >> 16) == 0xC0A8 || (ip >> 16) == 0x0A00)) {
            best = ip;
            best_mask = mask;
        }
    }
    freeifaddrs(ifa0);

    if (!best)
        return -1;
    if (best_mask == 0 || best_mask == 0xFFFFFFFFu)
        best_mask = 0xFFFFFF00u;

    /* Keep it to a /24 so a scan stays fast on phones. */
    uint32_t net = best & 0xFFFFFF00u;
    char s[32];
    kp_ip4_format(net, s, sizeof s);
    snprintf(buf, n, "%s/24", s);
    return 0;
}
