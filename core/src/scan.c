#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define KP_WINDOW 512
#define KP_HOSTS  254
#define KP_MDNS_EXTRA 64

typedef struct {
    uint32_t ip;
    int      port;
    int      slot;   /* host number - 1 */
    uint8_t  mask;
} kp_target_t;

static void merge_into(kp_discovered_device_t *dst,
                       const kp_discovered_device_t *src)
{
    if (!dst->name[0] && src->name[0])
        snprintf(dst->name, sizeof dst->name, "%s", src->name);
    if (!dst->uuid[0] && src->uuid[0])
        snprintf(dst->uuid, sizeof dst->uuid, "%s", src->uuid);
    if (!dst->mdns_pdl[0] && src->mdns_pdl[0])
        snprintf(dst->mdns_pdl, sizeof dst->mdns_pdl, "%s", src->mdns_pdl);
    if (!dst->mdns_ty[0] && src->mdns_ty[0])
        snprintf(dst->mdns_ty, sizeof dst->mdns_ty, "%s", src->mdns_ty);
    if (!dst->mdns_rp[0] && src->mdns_rp[0])
        snprintf(dst->mdns_rp, sizeof dst->mdns_rp, "%s", src->mdns_rp);
    if (!dst->mdns_note[0] && src->mdns_note[0])
        snprintf(dst->mdns_note, sizeof dst->mdns_note, "%s", src->mdns_note);
    if (!dst->mdns_product[0] && src->mdns_product[0])
        snprintf(dst->mdns_product, sizeof dst->mdns_product, "%s", src->mdns_product);
    if (!dst->mdns_adminurl[0] && src->mdns_adminurl[0])
        snprintf(dst->mdns_adminurl, sizeof dst->mdns_adminurl, "%s",
                 src->mdns_adminurl);
    if (!dst->lpd_queue[0] && src->lpd_queue[0])
        snprintf(dst->lpd_queue, sizeof dst->lpd_queue, "%s", src->lpd_queue);
    dst->open_ports |= src->open_ports;
    dst->scan_protocols |= src->scan_protocols;
    dst->is_cups |= src->is_cups;
}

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
            slots[t[i].slot].open_ports |= t[i].mask;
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

    if (!nfd)
        return;

    long long deadline = kp_now_ms() + timeout_ms;
    int remaining = nfd;
    while (remaining > 0) {
        long long left = deadline - kp_now_ms();
        if (left <= 0)
            break;
        int pr = poll(fds, (nfds_t)nfd, (int)left);
        if (pr <= 0)
            break;
        for (int k = 0; k < nfd; k++) {
            if (fds[k].fd < 0 || fds[k].revents == 0)
                continue;
            int err = 0;
            socklen_t el = sizeof err;
            if (getsockopt(fds[k].fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0)
                slots[t[idx[k]].slot].open_ports |= t[idx[k]].mask;
            close(fds[k].fd);
            fds[k].fd = -1;
            remaining--;
        }
    }
    for (int k = 0; k < nfd; k++)
        if (fds[k].fd >= 0)
            close(fds[k].fd);
}

static int detect_cups(const char *ip, int timeout_ms)
{
    kp_buf_t hdr = {0};
    int status = 0;
    int rc = kp_http_request(ip, 631, "GET", "/", NULL, NULL, 0, timeout_ms,
                             &status, &hdr, NULL);
    int is_cups = 0;
    if (rc == 0 && hdr.p && hdr.len) {
        char *s = malloc(hdr.len + 1);
        if (s) {
            memcpy(s, hdr.p, hdr.len);
            s[hdr.len] = '\0';
            if (strcasestr(s, "cups"))
                is_cups = 1;
            free(s);
        }
    }
    kp_buf_free(&hdr);
    return is_cups;
}

int kp_scan_lan_ex(const char *subnet, int timeout_ms,
                   kp_discovered_device_t *out, int max,
                   kp_found_fn on_found, kp_progress_fn fn, void *ud)
{
    if (!out || max <= 0)
        return -1;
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

    int capacity = KP_HOSTS + KP_MDNS_EXTRA;
    kp_discovered_device_t *slots = calloc((size_t)capacity, sizeof *slots);
    kp_discovered_device_t *mdns = calloc(KP_MDNS_EXTRA, sizeof *mdns);
    const struct { int port; uint8_t mask; } ports[] = {
        {631, KP_PORT_IPP_631}, {9100, KP_PORT_RAW_9100},
        {515, KP_PORT_LPD_515}, {80, KP_PORT_HTTP}
    };
    size_t nports = sizeof ports / sizeof ports[0];
    kp_target_t *targets = calloc(KP_HOSTS * nports, sizeof *targets);
    if (!slots || !mdns || !targets) {
        free(slots);
        free(mdns);
        free(targets);
        return -1;
    }

    int slot_count = KP_HOSTS;
    for (int h = 1; h <= KP_HOSTS; h++) {
        kp_ip4_format(net | (uint32_t)h, slots[h - 1].ip, sizeof slots[h - 1].ip);
    }

    /* mDNS only sends queries; merge its results first so callbacks already
     * carry names and TXT fields when the port scan confirms a device. */
    int nm = kp_mdns_discover(mdns, KP_MDNS_EXTRA, 1500);
    for (int i = 0; i < nm; i++) {
        int found = -1;
        for (int s = 0; s < slot_count; s++) {
            if (!strcmp(slots[s].ip, mdns[i].ip)) {
                found = s;
                break;
            }
        }
        if (found >= 0) {
            merge_into(&slots[found], &mdns[i]);
        } else if (slot_count < capacity) {
            slots[slot_count++] = mdns[i];
        }
    }

    int nt = 0;
    for (int h = 1; h <= KP_HOSTS; h++) {
        for (size_t i = 0; i < nports; i++)
            targets[nt++] = (kp_target_t){net | (uint32_t)h, ports[i].port,
                                         h - 1, ports[i].mask};
    }

    for (int b = 0; b < nt; b += KP_WINDOW) {
        int cnt = nt - b;
        if (cnt > KP_WINDOW)
            cnt = KP_WINDOW;
        scan_window(&targets[b], cnt, timeout_ms, slots);
    }

    int kept = 0;
    for (int i = 0; i < slot_count; i++) {
        if (!slots[i].open_ports)
            continue;
        if (kept >= max)
            break;

        int printerish = slots[i].open_ports &
            (KP_PORT_IPP_631 | KP_PORT_RAW_9100 | KP_PORT_LPD_515);
        /* 有打印端口给足时间；只有 80 的多半是网页设备，缩短超时。 */
        uint8_t sc = kp_scanner_probe(slots[i].ip, printerish ? 900 : 600);
        slots[i].scan_protocols |= sc;
        if (!printerish && !slots[i].scan_protocols)
            continue; /* 既不能打印也不能扫描，丢掉 */

        if ((slots[i].open_ports & KP_PORT_IPP_631) &&
            !(slots[i].open_ports & (KP_PORT_RAW_9100 | KP_PORT_LPD_515)) &&
            detect_cups(slots[i].ip, 700))
            slots[i].is_cups = 1;

        out[kept] = slots[i];
        if (on_found)
            on_found(&out[kept], ud);
        kept++;
        if (fn)
            fn(kept, kept, ud);
    }
    if (fn)
        fn(kept, kept, ud);

    free(slots);
    free(mdns);
    free(targets);
    return kept;
}

int kp_scan_lan(const char *subnet, int timeout_ms,
                kp_discovered_device_t *out, int max,
                kp_progress_fn fn, void *ud)
{
    return kp_scan_lan_ex(subnet, timeout_ms, out, max, NULL, fn, ud);
}

int kp_merge_discovered(kp_discovered_device_t *out, int max,
                        const kp_discovered_device_t *a, int na,
                        const kp_discovered_device_t *b, int nb)
{
    if (!out || max <= 0)
        return 0;
    memset(out, 0, sizeof(*out) * (size_t)max);
    int n = 0;
    const kp_discovered_device_t *lists[2] = {a, b};
    int counts[2] = {na, nb};

    for (int l = 0; l < 2; l++) {
        if (!lists[l] || counts[l] <= 0)
            continue;
        for (int i = 0; i < counts[l]; i++) {
            const kp_discovered_device_t *src = &lists[l][i];
            if (!src->ip[0])
                continue;
            int match = -1;
            for (int k = 0; k < n; k++) {
                if (src->ip[0] && out[k].ip[0] && !strcmp(out[k].ip, src->ip)) {
                    match = k;
                    break;
                }
                if (src->uuid[0] && out[k].uuid[0] &&
                    !strcasecmp(out[k].uuid, src->uuid)) {
                    match = k;
                    break;
                }
            }
            if (match >= 0) {
                merge_into(&out[match], src);
                if (!out[match].ip[0])
                    snprintf(out[match].ip, sizeof out[match].ip, "%s", src->ip);
            } else if (n < max) {
                out[n++] = *src;
            }
        }
    }
    return n;
}
