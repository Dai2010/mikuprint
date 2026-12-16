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
    kp_device_profile_t tmp;      /* 631 侧结果 */
    char              raw_model[128];
    uint32_t          raw_formats;
    int               raw_ok;
    int32_t           raw_state;
    char              raw_state_msg[128];
} probe_ctx_t;

static void *th_631(void *arg)
{
    probe_ctx_t *c = arg;
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    if (kp_ipp_get_attributes(c->ip, c->timeout_ms, &p) == 0) {
        p.usable_protocols |= KP_PORT_IPP_631;
        c->tmp = p;
    }
    return NULL;
}

static void *th_9100(void *arg)
{
    probe_ctx_t *c = arg;
    c->raw_ok = (kp_raw9100_probe(c->ip, c->mdns_pdl, c->timeout_ms,
                                  c->raw_model, sizeof c->raw_model,
                                  &c->raw_formats,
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

    int want631 = (dev->open_ports & KP_PORT_IPP_631) != 0;
    int want9100 = (dev->open_ports & KP_PORT_RAW_9100) != 0;

    pthread_t t1, t2;
    if (want631)
        pthread_create(&t1, NULL, th_631, &ctx);
    if (want9100)
        pthread_create(&t2, NULL, th_9100, &ctx);
    /* 631 与 9100 同步探测，谁先回谁先用。 */
    if (want631)
        pthread_join(t1, NULL);
    if (want9100)
        pthread_join(t2, NULL);

    snprintf(out->ip, sizeof out->ip, "%s", dev->ip);
    out->open_ports = dev->open_ports;
    out->usable_protocols = ctx.tmp.usable_protocols;
    if (ctx.raw_ok)
        out->usable_protocols |= KP_PORT_RAW_9100;

    /* 命名优先级: IPP 型号 > mDNS 名 > 留空(UI 显示未命名设备). */
    if (ctx.tmp.model[0])
        snprintf(out->model, sizeof out->model, "%s", ctx.tmp.model);
    else if (ctx.raw_model[0])
        snprintf(out->model, sizeof out->model, "%s", ctx.raw_model);

    if (ctx.tmp.name[0])
        snprintf(out->name, sizeof out->name, "%s", ctx.tmp.name);
    else if (dev->name[0])
        snprintf(out->name, sizeof out->name, "%s", dev->name);
    else if (out->model[0])
        snprintf(out->name, sizeof out->name, "%s", out->model);

    if (ctx.tmp.uuid[0])
        snprintf(out->uuid, sizeof out->uuid, "%s", ctx.tmp.uuid);
    else
        snprintf(out->uuid, sizeof out->uuid, "%s", dev->uuid);

    /* 9100 侧没有实测证据时只是兜底猜测，别污染 IPP 给出的准确格式。 */
    int raw_evidence = (ctx.raw_model[0] != '\0') || (dev->mdns_pdl[0] != '\0');
    if (ctx.tmp.supported_formats && !raw_evidence)
        out->supported_formats = ctx.tmp.supported_formats;
    else
        out->supported_formats = ctx.tmp.supported_formats | ctx.raw_formats;
    out->duplex = ctx.tmp.duplex;
    out->color = ctx.tmp.color;
    snprintf(out->status, sizeof out->status, "%s", ctx.tmp.status);
    out->accepting_jobs = ctx.tmp.accepting_jobs;
    out->color_declared = ctx.tmp.color_declared;
    out->state = ctx.tmp.state;
    snprintf(out->state_message, sizeof out->state_message, "%s",
             ctx.tmp.state_message);
    /* Extended capability model from wprint / libcups parse. */
    snprintf(out->media_default, sizeof out->media_default, "%s",
             ctx.tmp.media_default);
    memcpy(out->media_sizes, ctx.tmp.media_sizes, sizeof out->media_sizes);
    memcpy(out->media_types, ctx.tmp.media_types, sizeof out->media_types);
    memcpy(out->media_trays, ctx.tmp.media_trays, sizeof out->media_trays);
    memcpy(out->color_modes, ctx.tmp.color_modes, sizeof out->color_modes);
    memcpy(out->sides, ctx.tmp.sides, sizeof out->sides);
    memcpy(out->resolutions, ctx.tmp.resolutions, sizeof out->resolutions);
    memcpy(out->print_qualities, ctx.tmp.print_qualities,
           sizeof out->print_qualities);
    out->max_copies = ctx.tmp.max_copies;
    out->media_size_count = ctx.tmp.media_size_count;
    out->media_type_count = ctx.tmp.media_type_count;
    out->media_tray_count = ctx.tmp.media_tray_count;
    out->color_mode_count = ctx.tmp.color_mode_count;
    out->sides_count = ctx.tmp.sides_count;
    out->resolution_count = ctx.tmp.resolution_count;
    out->print_quality_count = ctx.tmp.print_quality_count;
    out->borderless = ctx.tmp.borderless;
    out->can_print_pdf = (out->supported_formats & KP_FMT_PDF) != 0;
    out->can_print_pclm = (out->supported_formats & KP_FMT_PCLM) != 0;
    out->can_print_pwg = (out->supported_formats & KP_FMT_PWG) != 0;
    out->can_print_urf = (out->supported_formats & KP_FMT_URF) != 0;
    out->can_print_pcl5 = (out->supported_formats & KP_FMT_PCL5) != 0;
    out->can_print_pcl6 = (out->supported_formats & KP_FMT_PCL6) != 0;
    out->can_print_ps = (out->supported_formats & KP_FMT_PS) != 0;
    /* 阶段 1 已经读过扫描仪状态端点，这里直接用；0 表示没有扫描单元。 */
    out->scan_protocols = dev->scan_protocols;
    /* IPP 没给状态时，用 9100 的 PJL STATUS 补上。 */
    if (!out->state && ctx.raw_state) {
        out->state = ctx.raw_state;
        snprintf(out->state_message, sizeof out->state_message, "%s", ctx.raw_state_msg);
    }

    /* 631 可用就用 631（有状态回执），否则落 9100。 */
    if (out->usable_protocols & KP_PORT_IPP_631)
        out->preferred_protocol = KP_PORT_IPP_631;
    else if (out->usable_protocols & KP_PORT_RAW_9100)
        out->preferred_protocol = KP_PORT_RAW_9100;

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
    if (!ip || !out)
        return -1;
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
    if (!dev.open_ports)
        return -2;

    int rc = kp_probe_device(&dev, timeout_ms, out);
    if ((dev.open_ports & KP_PORT_HTTP) || rc != 0) {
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
    default:               return "none";
    }
}
