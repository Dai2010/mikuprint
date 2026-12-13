#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define MDNS_GROUP "224.0.0.251"
#define MDNS_PORT  5353
#define MAX_RR     192

/* 纯被动发现：只发 PTR 查询，不碰任何设备端口。 */
typedef struct {
    char     name[192];
    uint16_t type;
    char     target[192];   /* PTR/SRV 目标；TXT 时是逗号拼接的 key=value */
    uint16_t port;
    uint32_t ip;
    uint8_t  has_ip;
} rr_t;

static const char *kServices[] = {
    "_ipp._tcp.local",
    "_ipps._tcp.local",
    "_pdl-datastream._tcp.local",
    "_uscan._tcp.local",
    "_uscans._tcp.local",
    "_scantype._tcp.local",
};

static int read_name(const uint8_t *p, size_t len, size_t *off, char *out, size_t outsz)
{
    size_t o = *off, olen = 0;
    int jumped = 0, jumps = 0;

    while (o < len) {
        uint8_t l = p[o];
        if ((l & 0xC0) == 0xC0) {
            if (o + 1 >= len)
                return -1;
            size_t ptr = ((size_t)(l & 0x3F) << 8) | p[o + 1];
            if (!jumped)
                *off = o + 2;
            jumped = 1;
            if (++jumps > 8)
                return -1;
            o = ptr;
            continue;
        }
        if (l == 0) {
            if (!jumped)
                *off = o + 1;
            break;
        }
        if (o + 1 + l > len || olen + l + 2 >= outsz)
            return -1;
        if (olen)
            out[olen++] = '.';
        memcpy(out + olen, p + o + 1, l);
        olen += l;
        o += 1 + l;
    }
    out[olen] = '\0';
    return 0;
}

static int parse_packet(const uint8_t *p, size_t len, rr_t *rr, int maxrr)
{
    if (len < 12)
        return 0;
    uint16_t qd = (uint16_t)((p[4] << 8) | p[5]);
    uint16_t an = (uint16_t)((p[6] << 8) | p[7]);
    uint16_t ns = (uint16_t)((p[8] << 8) | p[9]);
    uint16_t ar = (uint16_t)((p[10] << 8) | p[11]);

    size_t off = 12;
    char nm[192];
    for (int i = 0; i < qd; i++) {
        if (read_name(p, len, &off, nm, sizeof nm) != 0)
            return 0;
        off += 4;
        if (off > len)
            return 0;
    }

    int n = 0;
    int total = an + ns + ar;
    for (int i = 0; i < total && n < maxrr; i++) {
        if (read_name(p, len, &off, rr[n].name, sizeof rr[n].name) != 0)
            break;
        if (off + 10 > len)
            break;

        uint16_t type = (uint16_t)((p[off] << 8) | p[off + 1]);
        uint16_t rdlen = (uint16_t)((p[off + 8] << 8) | p[off + 9]);
        off += 10;
        if (off + rdlen > len)
            break;

        rr[n].type = type;
        rr[n].port = 0;
        rr[n].has_ip = 0;
        rr[n].ip = 0;
        rr[n].target[0] = '\0';

        if (type == 1 && rdlen == 4) {
            rr[n].ip = ((uint32_t)p[off] << 24) | ((uint32_t)p[off + 1] << 16) |
                       ((uint32_t)p[off + 2] << 8) | p[off + 3];
            rr[n].has_ip = 1;
        } else if (type == 12 || type == 5) {
            size_t tmp = off;
            read_name(p, len, &tmp, rr[n].target, sizeof rr[n].target);
        } else if (type == 33) {
            if (rdlen >= 7) {
                rr[n].port = (uint16_t)((p[off + 4] << 8) | p[off + 5]);
                size_t tmp = off + 6;
                read_name(p, len, &tmp, rr[n].target, sizeof rr[n].target);
            }
        } else if (type == 16) {
            size_t o = off, end = off + rdlen, tl = 0;
            while (o < end && tl + 1 < sizeof rr[n].target) {
                uint8_t sl = p[o++];
                if (o + sl > end)
                    break;
                if (tl)
                    rr[n].target[tl++] = ',';
                size_t room = sizeof rr[n].target - tl - 1;
                size_t cp = sl < room ? sl : room;
                memcpy(rr[n].target + tl, p + o, cp);
                tl += cp;
                o += sl;
            }
            rr[n].target[tl] = '\0';
        }
        off += rdlen;
        n++;
    }
    return n;
}

static int build_query(uint8_t *buf, int unicast)
{
    int nsvc = (int)(sizeof kServices / sizeof kServices[0]);
    memset(buf, 0, 12);
    buf[5] = (uint8_t)nsvc; /* qdcount */

    size_t off = 12;
    for (int i = 0; i < nsvc; i++) {
        const char *s = kServices[i];
        while (*s) {
            const char *dot = strchr(s, '.');
            size_t l = dot ? (size_t)(dot - s) : strlen(s);
            buf[off++] = (uint8_t)l;
            memcpy(buf + off, s, l);
            off += l;
            s += l;
            if (*s == '.')
                s++;
        }
        buf[off++] = 0;
        buf[off++] = 0;
        buf[off++] = 12;                    /* PTR */
        buf[off++] = unicast ? 0x80 : 0x00; /* QU 位 -> 单播回包 */
        buf[off++] = 1;
    }
    return (int)off;
}

/* "HP Smart Tank 710-720 series._ipp._tcp.local" -> "HP Smart Tank 710-720 series" */
static void strip_service(const char *instance, char *out, size_t n)
{
    size_t cut = strlen(instance);
    for (size_t i = 0; i < sizeof kServices / sizeof kServices[0]; i++) {
        const char *hit = strcasestr(instance, kServices[i]);
        if (hit && (size_t)(hit - instance) < cut)
            cut = (size_t)(hit - instance);
    }
    while (cut > 0 && (instance[cut - 1] == '.' || instance[cut - 1] == ' '))
        cut--;
    if (cut >= n)
        cut = n - 1;
    memcpy(out, instance, cut);
    out[cut] = '\0';
}

static void txt_get(const char *txt, const char *key, char *out, size_t n)
{
    out[0] = '\0';
    size_t klen = strlen(key);
    const char *p = txt;
    while (p && *p) {
        const char *end = strchr(p, ',');
        size_t seg = end ? (size_t)(end - p) : strlen(p);
        if (seg > klen && strncasecmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t vlen = seg - klen - 1;
            if (vlen >= n)
                vlen = n - 1;
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = '\0';
            return;
        }
        p = end ? end + 1 : NULL;
    }
}

void kp_mdns_collect(kp_discovered_device_t *list, int n, int listen_ms)
{
    if (!list || n <= 0)
        return;
    if (listen_ms <= 0)
        listen_ms = 1500;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(MDNS_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    int unicast = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        /* 5353 被系统 mDNS 占用时，退到临时端口 + QU 单播回包。 */
        addr.sin_port = 0;
        if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
            close(fd);
            return;
        }
        unicast = 1;
    }

    if (!unicast) {
        struct ip_mreq mreq;
        memset(&mreq, 0, sizeof mreq);
        inet_pton(AF_INET, MDNS_GROUP, &mreq.imr_multiaddr);
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof mreq);
    }

    unsigned char ttl = 255;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);

    uint8_t q[512];
    int qlen = build_query(q, unicast);
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(MDNS_PORT);
    inet_pton(AF_INET, MDNS_GROUP, &to.sin_addr);
    sendto(fd, q, (size_t)qlen, 0, (struct sockaddr *)&to, sizeof to);

    static rr_t rr[MAX_RR];
    int nrr = 0;

    long long deadline = kp_now_ms() + listen_ms;
    uint8_t pkt[4096];
    for (;;) {
        long long left = deadline - kp_now_ms();
        if (left <= 0)
            break;
        struct pollfd pfd = {fd, POLLIN, 0};
        if (poll(&pfd, 1, (int)left) <= 0)
            break;
        ssize_t r = recv(fd, pkt, sizeof pkt, 0);
        if (r <= 0)
            break;
        nrr += parse_packet(pkt, (size_t)r, rr + nrr, MAX_RR - nrr);
        if (nrr >= MAX_RR)
            break;
    }
    close(fd);

    if (nrr <= 0)
        return;

    for (int i = 0; i < n; i++) {
        if (!list[i].open_ports)
            continue;
        uint32_t ip = 0;
        if (kp_ip4_parse(list[i].ip, &ip) != 0)
            continue;

        char host[192] = "";
        for (int r = 0; r < nrr; r++) {
            if (rr[r].has_ip && rr[r].ip == ip && rr[r].name[0]) {
                snprintf(host, sizeof host, "%s", rr[r].name);
                break;
            }
        }
        if (!host[0])
            continue;

        char best_name[192] = "";
        for (int r = 0; r < nrr; r++) {
            if (rr[r].type != 33 || strcasecmp(rr[r].target, host) != 0)
                continue;
            const char *inst = rr[r].name;

            for (int t = 0; t < nrr; t++) {
                if (rr[t].type != 16 || strcasecmp(rr[t].name, inst) != 0)
                    continue;
                char v[128];
                txt_get(rr[t].target, "pdl", v, sizeof v);
                if (v[0] && !list[i].mdns_pdl[0])
                    snprintf(list[i].mdns_pdl, sizeof list[i].mdns_pdl, "%s", v);
                txt_get(rr[t].target, "ty", v, sizeof v);
                if (v[0] && !list[i].mdns_ty[0])
                    snprintf(list[i].mdns_ty, sizeof list[i].mdns_ty, "%s", v);
                txt_get(rr[t].target, "UUID", v, sizeof v);
                if (v[0] && !list[i].uuid[0])
                    snprintf(list[i].uuid, sizeof list[i].uuid, "%s", v);
            }

            for (int t = 0; t < nrr; t++) {
                if (rr[t].type != 12 || strcasecmp(rr[t].target, inst) != 0)
                    continue;
                if (strcasestr(rr[t].name, "_uscan._tcp"))
                    list[i].scan_protocols |= KP_SCAN_ESCL;
                else if (strcasestr(rr[t].name, "_uscans._tcp"))
                    list[i].scan_protocols |= KP_SCAN_ESCL_TLS;
                else if (strcasestr(rr[t].name, "_scantype._tcp"))
                    list[i].scan_protocols |= KP_SCAN_WSD;
                else if (strcasestr(rr[t].name, "_ipp._tcp") && !best_name[0])
                    strip_service(inst, best_name, sizeof best_name);
            }
        }

        if (!list[i].name[0] && best_name[0])
            snprintf(list[i].name, sizeof list[i].name, "%s", best_name);
    }
}
