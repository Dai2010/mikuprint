#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define KP_WINDOW 512
#define KP_HOSTS  254

typedef struct {
    uint32_t ip;
    int      port;
    int      slot;   /* host number - 1 */
} kp_target_t;

/* Never writes a byte: a printer woken on 9100 could print a probe page. */
static void scan_window(kp_target_t *t, int cnt, int timeout_ms,
                        kp_discovered_device_t *slots)
{
    static struct pollfd fds[KP_WINDOW];
    int idx[KP_WINDOW];
    int nfd = 0;

    for (int i = 0; i < cnt; i++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            continue;
        int fl = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);

        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)t[i].port);
        sa.sin_addr.s_addr = htonl(t[i].ip);

        if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
            slots[t[i].slot].open_ports |=
                (t[i].port == 631) ? KP_PORT_IPP_631
                : (t[i].port == 9100) ? KP_PORT_RAW_9100
                                      : KP_PORT_HTTP;
            close(fd);
            continue;
        }
        if (errno != EINPROGRESS) {
            close(fd);
            continue;
        }
        fds[nfd].fd = fd;
        fds[nfd].events = POLLOUT;
        fds[nfd].revents = 0;
        idx[nfd] = i;
        nfd++;
    }

    if (!nfd) return;

    long long deadline = kp_now_ms() + timeout_ms;
    int remaining = nfd;
    while (remaining > 0) {
        long long left = deadline - kp_now_ms();
        if (left <= 0) break;
        int pr = poll(fds, (nfds_t)nfd, (int)left);
        if (pr <= 0) break;
        for (int k = 0; k < nfd; k++) {
            if (fds[k].fd < 0 || fds[k].revents == 0)
                continue;
            int err = 0;
            socklen_t el = sizeof err;
            if (getsockopt(fds[k].fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                slots[t[idx[k]].slot].open_ports |=
                    (t[idx[k]].port == 631) ? KP_PORT_IPP_631
                    : (t[idx[k]].port == 9100) ? KP_PORT_RAW_9100
                                               : KP_PORT_HTTP;
            close(fds[k].fd);
            fds[k].fd = -1;
            remaining--;
        }
    }
    for (int k = 0; k < nfd; k++)
        if (fds[k].fd >= 0)
            close(fds[k].fd);
}

int kp_scan_lan(const char *subnet, int timeout_ms,
                kp_discovered_device_t *out, int max,
                kp_progress_fn fn, void *ud)
{
    char netbuf[64];
    if (subnet && *subnet)
        snprintf(netbuf, sizeof netbuf, "%s", subnet);
    else if (kp_local_subnet(netbuf, sizeof netbuf) != 0)
        return -1;

    char base[40];
    if (sscanf(netbuf, "%39[^/]", base) != 1)
        return -1;
    uint32_t net = 0;
    if (kp_ip4_parse(base, &net) != 0)
        return -1;
    net &= 0xFFFFFF00u;
    if (timeout_ms <= 0)
        timeout_ms = 900;

    static kp_discovered_device_t slots[KP_HOSTS];
    memset(slots, 0, sizeof slots);
    for (int h = 1; h <= KP_HOSTS; h++)
        kp_ip4_format(net | (uint32_t)h, slots[h - 1].ip, sizeof slots[h - 1].ip);

    static kp_target_t targets[KP_HOSTS * 3];
    int nt = 0;
    for (int h = 1; h <= KP_HOSTS; h++) {
        targets[nt++] = (kp_target_t){net | (uint32_t)h, 631, h - 1};
        targets[nt++] = (kp_target_t){net | (uint32_t)h, 9100, h - 1};
        targets[nt++] = (kp_target_t){net | (uint32_t)h, 80, h - 1};
    }

    for (int b = 0; b < nt; b += KP_WINDOW) {
        int cnt = nt - b;
        if (cnt > KP_WINDOW)
            cnt = KP_WINDOW;
        scan_window(&targets[b], cnt, timeout_ms, slots);
    }

    /* mDNS 只发查询包，不碰设备端口；先拿到名字与 _uscan / _scantype。 */
    kp_mdns_collect(slots, KP_HOSTS, 1500);

    /* TODO: CUPS filter for 631-only. */
    int kept = 0;
    for (int i = 0; i < KP_HOSTS; i++) {
        if (!slots[i].open_ports)
            continue;
        if (kept >= max)
            break;

        int printerish = slots[i].open_ports & (KP_PORT_IPP_631 | KP_PORT_RAW_9100);
        /* 有打印端口给足时间；只有 80 的多半是网页设备，缩短超时。 */
        uint8_t sc = kp_scanner_probe(slots[i].ip, printerish ? 900 : 600);
        if (!printerish && !sc)
            continue; /* 既不能打印也不能扫描，丢掉 */

        out[kept] = slots[i];
        out[kept].scan_protocols |= sc;
        kept++;
        if (fn)
            fn(kept, kept, ud);
    }
    if (fn)
        fn(kept, kept, ud);
    return kept;
}
