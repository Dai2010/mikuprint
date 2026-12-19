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
#define MAX_MDNS_DEV 64

/* 纯被动发现：只发 PTR 查询，不碰任何设备端口。 */
typedef struct {
    char     name[192];
    uint16_t type;
    char     target[192];   /* PTR/SRV 目标 */
    uint16_t port;
    uint32_t ip;
    uint8_t  has_ip;
    uint8_t  txt[1024];     /* 原始 TXT 段（保留长度前缀，不破坏逗号值） */
    uint16_t txt_len;
} rr_t;

static const char *kServices[] = {
    "_ipp._tcp.local",
    "_ipps._tcp.local",
    "_pdl-datastream._tcp.local",
    "_printer._tcp.local",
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
        memset(&rr[n], 0, sizeof rr[n]);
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
            rr[n].txt_len = rdlen < sizeof rr[n].txt ? rdlen : (uint16_t)(sizeof rr[n].txt - 1);
            memcpy(rr[n].txt, p + off, rr[n].txt_len);
        }
        off += rdlen;
        n++;
    }
    return n;
}

int kp_mdns_build_query(uint8_t *buf, size_t cap)
{
    int nsvc = (int)(sizeof kServices / sizeof kServices[0]);
    if (!buf || cap < 12 + sizeof kServices / sizeof kServices[0] * 40)
        return -1;
    memset(buf, 0, 12);
    buf[5] = (uint8_t)nsvc;

    size_t off = 12;
    for (int i = 0; i < nsvc; i++) {
        const char *s = kServices[i];
        while (*s) {
            const char *dot = strchr(s, '.');
            size_t l = dot ? (size_t)(dot - s) : strlen(s);
            if (off + 1 + l + 5 > cap)
                return -1;
            buf[off++] = (uint8_t)l;
            memcpy(buf + off, s, l);
            off += l;
            s += l;
            if (*s == '.')
                s++;
        }
        buf[off++] = 0;
        buf[off++] = 0;
        buf[off++] = 12;
        /* QU 位：请求单播回复。部分设备不回应绑定 5353 后的组播查询。 */
        buf[off++] = 0x80;
        buf[off++] = 1;
    }
    return (int)off;
}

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

/* TXT 里每个 key=value 是带长度前缀的一段；直接按原始记录解析，
 * 不再先拼成逗号串，避免值里本来带逗号时被切错。 */
static int txt_get(const uint8_t *txt, uint16_t len, const char *key,
                   char *out, size_t n)
{
    out[0] = '\0';
    size_t klen = strlen(key);
    size_t o = 0;
    while (o < len) {
        uint8_t sl = txt[o++];
        if (o + sl > len)
            break;
        if (sl > klen && strncasecmp((const char *)txt + o, key, klen) == 0 &&
            txt[o + klen] == '=') {
            size_t vlen = sl - klen - 1;
            if (vlen >= n)
                vlen = n - 1;
            memcpy(out, txt + o + klen + 1, vlen);
            out[vlen] = '\0';
            return 0;
        }
        o += sl;
    }
    return -1;
}

static int collect_rr(int listen_ms, rr_t *rr, int maxrr)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 0;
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
        addr.sin_port = 0;
        if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
            close(fd);
            return 0;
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
    int qlen = kp_mdns_build_query(q, sizeof q);
    if (qlen <= 0) {
        close(fd);
        return 0;
    }
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(MDNS_PORT);
    inet_pton(AF_INET, MDNS_GROUP, &to.sin_addr);
    sendto(fd, q, (size_t)qlen, 0, (struct sockaddr *)&to, sizeof to);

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
        nrr += parse_packet(pkt, (size_t)r, rr + nrr, maxrr - nrr);
        if (nrr >= maxrr)
            break;
    }
    close(fd);
    return nrr;
}

static kp_discovered_device_t *find_or_add(kp_discovered_device_t *out, int *count,
                                           int max, uint32_t ip)
{
    char ipbuf[46];
    kp_ip4_format(ip, ipbuf, sizeof ipbuf);
    for (int i = 0; i < *count; i++) {
        if (!strcmp(out[i].ip, ipbuf))
            return &out[i];
    }
    if (*count >= max)
        return NULL;
    kp_discovered_device_t *d = &out[(*count)++];
    memset(d, 0, sizeof *d);
    snprintf(d->ip, sizeof d->ip, "%s", ipbuf);
    return d;
}

static int service_kind(const char *instance)
{
    if (strcasestr(instance, "._uscan._tcp"))
        return 3;
    if (strcasestr(instance, "._uscans._tcp"))
        return 4;
    if (strcasestr(instance, "._scantype._tcp"))
        return 5;
    if (strcasestr(instance, "._pdl-datastream._tcp"))
        return 2;
    if (strcasestr(instance, "._printer._tcp"))
        return 6;
    if (strcasestr(instance, "._ipps._tcp"))
        return 1;
    if (strcasestr(instance, "._ipp._tcp"))
        return 0;
    return -1;
}

static void set_if_empty(char *dst, size_t n, const char *v)
{
    if (!dst[0] && v && *v)
        snprintf(dst, n, "%s", v);
}

int kp_mdns_lpd_queue(const char *ip, char *queue, size_t n, int listen_ms)
{
    if (!ip || !*ip || !queue || n < 2)
        return -1;
    queue[0] = '\0';
    kp_discovered_device_t found[MAX_MDNS_DEV];
    int nf = kp_mdns_discover(found, MAX_MDNS_DEV,
                              listen_ms > 0 ? listen_ms : 1200);
    for (int i = 0; i < nf; i++) {
        if (!strcmp(found[i].ip, ip) && found[i].lpd_queue[0]) {
            snprintf(queue, n, "%s", found[i].lpd_queue);
            kp_lpd_register(ip, queue);
            return 0;
        }
    }
    return -1;
}

int kp_mdns_discover(kp_discovered_device_t *out, int max, int listen_ms)
{
    if (!out || max <= 0)
        return 0;
    if (listen_ms <= 0)
        listen_ms = 1500;
    memset(out, 0, sizeof(*out) * (size_t)max);

    rr_t *rr = calloc(MAX_RR, sizeof *rr);
    if (!rr) return 0;
    int nrr = collect_rr(listen_ms, rr, MAX_RR);

    int count = 0;
    for (int r = 0; r < nrr; r++) {
        if (rr[r].type != 33 || !rr[r].name[0] || !rr[r].target[0])
            continue;
        int kind = service_kind(rr[r].name);
        if (kind < 0)
            continue;

        uint32_t ip = 0;
        int have_ip = 0;
        for (int a = 0; a < nrr; a++) {
            if (rr[a].type == 1 && rr[a].has_ip &&
                strcasecmp(rr[a].name, rr[r].target) == 0) {
                ip = rr[a].ip;
                have_ip = 1;
                break;
            }
        }
        if (!have_ip)
            continue;

        kp_discovered_device_t *d = find_or_add(out, &count, max, ip);
        if (!d)
            break;

        int port = rr[r].port;
        if (kind == 0 || kind == 1) {
            if (port == 631 || port == 0)
                d->open_ports |= KP_PORT_IPP_631;
        } else if (kind == 2) {
            if (port == 9100 || port == 0)
                d->open_ports |= KP_PORT_RAW_9100;
        } else if (kind == 6) {
            if (port == 515 || port == 0)
                d->open_ports |= KP_PORT_LPD_515;
        } else if (kind == 3) {
            d->scan_protocols |= KP_SCAN_ESCL;
            d->open_ports |= KP_PORT_HTTP;
        } else if (kind == 4) {
            d->scan_protocols |= KP_SCAN_ESCL_TLS;
            d->open_ports |= KP_PORT_HTTP;
        } else if (kind == 5) {
            d->scan_protocols |= KP_SCAN_WSD;
            d->open_ports |= KP_PORT_HTTP;
        }

        char instance_name[128] = "";
        if ((kind == 0 || kind == 1 || kind == 2 || kind == 6) &&
            !instance_name[0])
            strip_service(rr[r].name, instance_name, sizeof instance_name);
        if (instance_name[0])
            set_if_empty(d->name, sizeof d->name, instance_name);

        for (int t = 0; t < nrr; t++) {
            if (rr[t].type != 16 || strcasecmp(rr[t].name, rr[r].name) != 0)
                continue;
            char v[256];
            if ((kind == 0 || kind == 1 || kind == 2 || kind == 6) &&
                txt_get(rr[t].txt, rr[t].txt_len, "pdl", v, sizeof v) == 0 &&
                (kp_parse_pdl_formats(v) & ~kp_parse_pdl_formats(d->mdns_pdl))) {
                size_t used = strlen(d->mdns_pdl);
                if (used + (used != 0) + strlen(v) < sizeof d->mdns_pdl)
                    snprintf(d->mdns_pdl + used, sizeof d->mdns_pdl - used,
                             "%s%s", used ? "," : "", v);
            }
            if (txt_get(rr[t].txt, rr[t].txt_len, "ty", v, sizeof v) == 0)
                set_if_empty(d->mdns_ty, sizeof d->mdns_ty, v);
            if (txt_get(rr[t].txt, rr[t].txt_len, "UUID", v, sizeof v) == 0)
                set_if_empty(d->uuid, sizeof d->uuid, v);
            if (txt_get(rr[t].txt, rr[t].txt_len, "rp", v, sizeof v) == 0) {
                if (kind == 6)
                    set_if_empty(d->lpd_queue, sizeof d->lpd_queue, v);
                else if ((kind == 0 || kind == 1) && strlen(v) < sizeof d->mdns_rp)
                    set_if_empty(d->mdns_rp, sizeof d->mdns_rp, v);
            }
            if (txt_get(rr[t].txt, rr[t].txt_len, "note", v, sizeof v) == 0)
                set_if_empty(d->mdns_note, sizeof d->mdns_note, v);
            if (txt_get(rr[t].txt, rr[t].txt_len, "product", v, sizeof v) == 0)
                set_if_empty(d->mdns_product, sizeof d->mdns_product, v);
            if (txt_get(rr[t].txt, rr[t].txt_len, "adminurl", v, sizeof v) == 0)
                set_if_empty(d->mdns_adminurl, sizeof d->mdns_adminurl, v);
        }
        if (d->name[0] == '\0' && d->mdns_product[0])
            snprintf(d->name, sizeof d->name, "%s", d->mdns_product);
    }
    free(rr);
    return count;
}

static void merge_fields(kp_discovered_device_t *dst,
                         const kp_discovered_device_t *src)
{
    set_if_empty(dst->name, sizeof dst->name, src->name);
    set_if_empty(dst->uuid, sizeof dst->uuid, src->uuid);
    set_if_empty(dst->mdns_pdl, sizeof dst->mdns_pdl, src->mdns_pdl);
    set_if_empty(dst->mdns_ty, sizeof dst->mdns_ty, src->mdns_ty);
    set_if_empty(dst->mdns_rp, sizeof dst->mdns_rp, src->mdns_rp);
    set_if_empty(dst->mdns_note, sizeof dst->mdns_note, src->mdns_note);
    set_if_empty(dst->mdns_product, sizeof dst->mdns_product, src->mdns_product);
    set_if_empty(dst->mdns_adminurl, sizeof dst->mdns_adminurl, src->mdns_adminurl);
    set_if_empty(dst->lpd_queue, sizeof dst->lpd_queue, src->lpd_queue);
    dst->open_ports |= src->open_ports;
    dst->scan_protocols |= src->scan_protocols;
}

void kp_mdns_collect(kp_discovered_device_t *list, int n, int listen_ms)
{
    if (!list || n <= 0)
        return;
    kp_discovered_device_t *found = calloc(MAX_MDNS_DEV, sizeof *found);
    if (!found)
        return;
    int nf = kp_mdns_discover(found, MAX_MDNS_DEV, listen_ms);
    for (int i = 0; i < n; i++) {
        if (!list[i].ip[0])
            continue;
        for (int f = 0; f < nf; f++) {
            if (!strcmp(list[i].ip, found[f].ip)) {
                merge_fields(&list[i], &found[f]);
                break;
            }
        }
    }
    free(found);
}
