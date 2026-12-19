#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    const char       *ip;
    int               timeout_ms;
    const char       *mdns_pdl;
    const char       *mdns_rp;
    kp_device_profile_t tmp;      /* 631 侧结果 */
    char              raw_model[128];
    uint32_t          raw_formats;
    uint8_t           raw_format_source;
    int               raw_ok;
    int32_t           raw_state;
    char              raw_state_msg[128];
} probe_ctx_t;

static void normalize_path(const char *rp, char *out, size_t n)
{
    if (!rp || !*rp) {
        snprintf(out, n, "/ipp/print");
        return;
    }
    if (rp[0] == '/')
        snprintf(out, n, "%s", rp);
    else
        snprintf(out, n, "/%s", rp);
}

static void *th_631(void *arg)
{
    probe_ctx_t *c = arg;
    char path[160];
    normalize_path(c->mdns_rp, path, sizeof path);
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    if (kp_ipp_get_attributes_path(c->ip, path, c->timeout_ms, &p) == 0)
        c->tmp = p;
    return NULL;
}

static void *th_9100(void *arg)
{
    probe_ctx_t *c = arg;
    c->raw_ok = (kp_raw9100_probe_ex(c->ip, c->mdns_pdl, c->timeout_ms,
                                     c->raw_model, sizeof c->raw_model,
                                     &c->raw_formats, &c->raw_format_source,
                                     &c->raw_state, c->raw_state_msg,
                                     sizeof c->raw_state_msg) == 0);
    return NULL;
}

int kp_probe_device(const kp_discovered_device_t *dev, int timeout_ms,
                    kp_device_profile_t *out)
{
    if (!dev || !out)
        return -1;
    memset(out, 0, sizeof *out);
    if (timeout_ms <= 0)
        timeout_ms = 3500;

    probe_ctx_t ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.ip = dev->ip;
    ctx.timeout_ms = timeout_ms;
    ctx.mdns_pdl = dev->mdns_pdl;
    ctx.mdns_rp = dev->mdns_rp;

    int want631 = (dev->open_ports & KP_PORT_IPP_631) != 0;
    int want9100 = (dev->open_ports & KP_PORT_RAW_9100) != 0;

    pthread_t t1, t2;
    if (want631)
        pthread_create(&t1, NULL, th_631, &ctx);
    if (want9100)
        pthread_create(&t2, NULL, th_9100, &ctx);
    if (want631)
        pthread_join(t1, NULL);
    if (want9100)
        pthread_join(t2, NULL);

    snprintf(out->ip, sizeof out->ip, "%s", dev->ip);
    snprintf(out->mdns_pdl, sizeof out->mdns_pdl, "%s", dev->mdns_pdl);
    snprintf(out->lpd_queue, sizeof out->lpd_queue, "%s", dev->lpd_queue);
    normalize_path(dev->mdns_rp, out->ipp_path, sizeof out->ipp_path);
    out->rp_source = dev->mdns_rp[0] ? KP_CAP_SRC_MDNS : KP_CAP_SRC_NONE;

    if (want631 && ctx.tmp.usable_protocols)
        kp_cap_profile_merge(out, &ctx.tmp, KP_CAP_SRC_IPP);

    if (dev->mdns_pdl[0])
        kp_cap_merge_formats(out, kp_parse_pdl_formats(dev->mdns_pdl),
                             KP_CAP_SRC_MDNS);

    if (ctx.raw_ok) {
        out->usable_protocols |= KP_PORT_RAW_9100;
        if (ctx.raw_formats)
            kp_cap_merge_formats(out, ctx.raw_formats,
                                 ctx.raw_format_source ? ctx.raw_format_source
                                                       : KP_CAP_SRC_1284);
        if (!out->model[0] && ctx.raw_model[0])
            snprintf(out->model, sizeof out->model, "%s", ctx.raw_model);
        if (!out->state && ctx.raw_state) {
            out->state = ctx.raw_state;
            snprintf(out->state_message, sizeof out->state_message, "%s",
                     ctx.raw_state_msg);
            out->state_source = KP_CAP_SRC_PJL;
        }
    }

    if (!out->name[0]) {
        if (dev->name[0])
            snprintf(out->name, sizeof out->name, "%s", dev->name);
        else if (out->model[0])
            snprintf(out->name, sizeof out->name, "%s", out->model);
    }
    if (!out->uuid[0])
        snprintf(out->uuid, sizeof out->uuid, "%s", dev->uuid);

    out->open_ports = dev->open_ports;
    out->scan_protocols = dev->scan_protocols;
    if (out->lpd_queue[0] && (dev->open_ports & KP_PORT_LPD_515))
        out->usable_protocols |= KP_PORT_LPD_515;
    kp_cap_derive_flags(out);

    if (out->usable_protocols & KP_PORT_IPP_631)
        out->preferred_protocol = KP_PORT_IPP_631;
    else if (out->usable_protocols & KP_PORT_RAW_9100)
        out->preferred_protocol = KP_PORT_RAW_9100;
    else if (out->usable_protocols & KP_PORT_LPD_515)
        out->preferred_protocol = KP_PORT_LPD_515;

    if (!out->usable_protocols)
        snprintf(out->fail_reason, sizeof out->fail_reason, "设备没有可用的打印通道");
    else if (!out->supported_formats)
        snprintf(out->fail_reason, sizeof out->fail_reason, "设备未声明可用格式");

    kp_cap_cache_store(out);
    return out->usable_protocols ? 0 : -2;
}

int kp_probe_ipp(const char *ip, int timeout_ms, kp_device_profile_t *out)
{
    if (!ip || !out)
        return -1;
    memset(out, 0, sizeof *out);
    snprintf(out->ip, sizeof out->ip, "%s", ip);
    return kp_ipp_get_attributes(ip, timeout_ms, out);
}

int kp_probe_address(const char *ip, int timeout_ms, kp_device_profile_t *out)
{
    if (!ip || !out) return -1;
    kp_discovered_device_t dev = {0};
    snprintf(dev.ip, sizeof dev.ip, "%s", ip);
    return kp_refresh_device(&dev, timeout_ms, out);
}

int kp_refresh_device(const kp_discovered_device_t *saved, int timeout_ms,
                      kp_device_profile_t *out)
{
    if (!saved || !out) return -1;
    const char *ip = saved->ip;
    uint32_t addr = 0;
    if (kp_ip4_parse(ip, &addr) != 0)
        return -2;
    if (timeout_ms <= 0)
        timeout_ms = 4000;

    kp_discovered_device_t dev;
    memset(&dev, 0, sizeof dev);
    snprintf(dev.ip, sizeof dev.ip, "%s", ip);

    int probe_ms = timeout_ms < 700 ? timeout_ms : 700;
    int fd = kp_tcp_connect(ip, kp_ipp_port(), probe_ms);
    if (fd >= 0) {
        close(fd);
        dev.open_ports |= KP_PORT_IPP_631;
    }
    fd = kp_tcp_connect(ip, kp_raw_port(), probe_ms);
    if (fd >= 0) {
        close(fd);
        dev.open_ports |= KP_PORT_RAW_9100;
    }
    fd = kp_tcp_connect(ip, 80, probe_ms);
    if (fd >= 0) {
        close(fd);
        dev.open_ports |= KP_PORT_HTTP;
    }
    fd = kp_tcp_connect(ip, kp_lpd_port(), probe_ms);
    if (fd >= 0) {
        close(fd);
        dev.open_ports |= KP_PORT_LPD_515;
    }
    if (!dev.open_ports)
        return -2;

    uint8_t open = dev.open_ports;
    if (strncmp(ip, "127.", 4) != 0)
        kp_mdns_collect(&dev, 1, timeout_ms < 1200 ? timeout_ms : 1200);
    dev.open_ports = open;
    if (!dev.uuid[0] || !saved->uuid[0] || !strcmp(dev.uuid, saved->uuid)) {
        if (!dev.mdns_rp[0])
            snprintf(dev.mdns_rp, sizeof dev.mdns_rp, "%s", saved->mdns_rp);
        if (!dev.mdns_pdl[0])
            snprintf(dev.mdns_pdl, sizeof dev.mdns_pdl, "%s", saved->mdns_pdl);
        if (!dev.lpd_queue[0] && (open & KP_PORT_LPD_515))
            snprintf(dev.lpd_queue, sizeof dev.lpd_queue, "%s", saved->lpd_queue);
    }
    int rc = kp_probe_device(&dev, timeout_ms, out);
    if (!saved->open_ports && ((dev.open_ports & KP_PORT_HTTP) || rc != 0)) {
        uint8_t sc = kp_scanner_probe(ip, timeout_ms < 1200 ? timeout_ms : 1200);
        if (sc) {
            out->scan_protocols |= sc;
            if (rc != 0)
                rc = 0;
        }
    }
    return rc;
}

int kp_probe_raw(const char *ip, const char *mdns_pdl, int timeout_ms,
                 char *model, size_t model_sz, uint32_t *formats,
                 int32_t *state, char *state_msg, size_t state_sz)
{
    return kp_raw9100_probe(ip, mdns_pdl, timeout_ms, model, model_sz, formats,
                            state, state_msg, state_sz);
}

const char *kp_format_name(uint32_t bit)
{
    switch (bit) {
    case KP_FMT_URF:  return "URF";
    case KP_FMT_PWG:  return "PWG";
    case KP_FMT_PCLM: return "PCLm";
    case KP_FMT_PDF:  return "PDF";
    case KP_FMT_PCL6: return "PCL6";
    case KP_FMT_PCL5: return "PCL5";
    case KP_FMT_HBP:  return "HBP";
    case KP_FMT_PS:   return "PS";
    default:          return NULL;
    }
}

void kp_formats_to_string(uint32_t mask, char *buf, size_t n)
{
    char tmp[128] = "";
    for (uint32_t b = 1; b; b <<= 1) {
        const char *s = kp_format_name(b);
        if (s && (mask & b)) {
            if (tmp[0])
                strncat(tmp, ",", sizeof tmp - strlen(tmp) - 1);
            strncat(tmp, s, sizeof tmp - strlen(tmp) - 1);
        }
    }
    snprintf(buf, n, "%s", tmp[0] ? tmp : "none");
}

const char *kp_protocol_name(uint8_t port_bit)
{
    switch (port_bit) {
    case KP_PORT_IPP_631:  return "IPP(631)";
    case KP_PORT_RAW_9100: return "Raw(9100)";
    case KP_PORT_LPD_515:  return "LPD(515)";
    default:               return "none";
    }
}
