#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *kp_cap_source_name(uint8_t source)
{
    switch (source) {
    case KP_CAP_SRC_IPP:     return "ipp";
    case KP_CAP_SRC_MDNS:    return "mdns";
    case KP_CAP_SRC_1284:    return "ieee1284";
    case KP_CAP_SRC_PJL:     return "pjl";
    case KP_CAP_SRC_HISTORY: return "history";
    default:                 return "none";
    }
}

void kp_cap_merge_formats(kp_device_profile_t *p, uint32_t formats, uint8_t source)
{
    if (!p || !formats)
        return;
    p->supported_formats |= formats;
    if (source > p->format_source)
        p->format_source = source;
}

void kp_cap_derive_flags(kp_device_profile_t *p)
{
    if (!p)
        return;
    uint32_t f = p->supported_formats;
    p->can_print_pdf  = (f & KP_FMT_PDF) != 0;
    p->can_print_pclm = (f & KP_FMT_PCLM) != 0;
    p->can_print_pwg  = (f & KP_FMT_PWG) != 0;
    p->can_print_urf  = (f & KP_FMT_URF) != 0;
    p->can_print_pcl5 = (f & KP_FMT_PCL5) != 0;
    p->can_print_pcl6 = (f & KP_FMT_PCL6) != 0;
    p->can_print_ps   = (f & KP_FMT_PS) != 0;
}

static void merge_str(char *dst, size_t n, const char *v)
{
    if (!dst || !n || dst[0] || !v || !*v)
        return;
    snprintf(dst, n, "%s", v);
}

void kp_cap_profile_merge(kp_device_profile_t *dst,
                          const kp_device_profile_t *src, uint8_t source)
{
    if (!dst || !src)
        return;

    merge_str(dst->ip, sizeof dst->ip, src->ip);
    merge_str(dst->name, sizeof dst->name, src->name);
    merge_str(dst->model, sizeof dst->model, src->model);
    merge_str(dst->uuid, sizeof dst->uuid, src->uuid);
    if (src->ipp_path[0] && (!dst->ipp_path[0] || source >= dst->rp_source)) {
        snprintf(dst->ipp_path, sizeof dst->ipp_path, "%s", src->ipp_path);
        dst->rp_source = source;
    }
    merge_str(dst->mdns_pdl, sizeof dst->mdns_pdl, src->mdns_pdl);
    merge_str(dst->fail_reason, sizeof dst->fail_reason, src->fail_reason);
    dst->open_ports |= src->open_ports;
    dst->usable_protocols |= src->usable_protocols;
    if (!dst->ipp_version_major && src->ipp_version_major) {
        dst->ipp_version_major = src->ipp_version_major;
        dst->ipp_version_minor = src->ipp_version_minor;
    }
    if (!dst->preferred_protocol)
        dst->preferred_protocol = src->preferred_protocol;
    dst->scan_protocols |= src->scan_protocols;

    uint8_t fsrc = src->format_source ? src->format_source : source;
    kp_cap_merge_formats(dst, src->supported_formats, fsrc);

    if (src->duplex != KP_DUPLEX_UNKNOWN &&
        (dst->duplex == KP_DUPLEX_UNKNOWN || source > dst->duplex_source)) {
        dst->duplex = src->duplex;
        dst->duplex_source = source;
    }
    if ((src->color != KP_COLOR_UNKNOWN || src->color_declared) &&
        (dst->color == KP_COLOR_UNKNOWN || source > dst->color_source)) {
        dst->color = src->color;
        dst->color_declared = src->color_declared;
        dst->color_source = source;
    }
    if ((src->state || src->status[0] || src->state_message[0]) &&
        ((!dst->state && !dst->status[0] && !dst->state_message[0]) ||
         source > dst->state_source)) {
        dst->state = src->state;
        dst->accepting_jobs = src->accepting_jobs;
        snprintf(dst->status, sizeof dst->status, "%s", src->status);
        snprintf(dst->state_message, sizeof dst->state_message, "%s",
                 src->state_message);
        dst->state_source = source;
    }

    int have_media = src->media_default[0] || src->media_size_count ||
                     src->media_type_count || src->media_tray_count ||
                     src->color_mode_count || src->sides_count ||
                     src->resolution_count || src->print_quality_count ||
                     src->max_copies > 0 || src->borderless;
    if (have_media && (source >= dst->media_source)) {
        if (src->media_default[0])
            snprintf(dst->media_default, sizeof dst->media_default, "%s",
                     src->media_default);
        if (src->media_size_count) {
            memcpy(dst->media_sizes, src->media_sizes, sizeof dst->media_sizes);
            dst->media_size_count = src->media_size_count;
        }
        if (src->media_type_count) {
            memcpy(dst->media_types, src->media_types, sizeof dst->media_types);
            dst->media_type_count = src->media_type_count;
        }
        if (src->media_tray_count) {
            memcpy(dst->media_trays, src->media_trays, sizeof dst->media_trays);
            dst->media_tray_count = src->media_tray_count;
        }
        if (src->color_mode_count) {
            memcpy(dst->color_modes, src->color_modes, sizeof dst->color_modes);
            dst->color_mode_count = src->color_mode_count;
        }
        if (src->sides_count) {
            memcpy(dst->sides, src->sides, sizeof dst->sides);
            dst->sides_count = src->sides_count;
        }
        if (src->resolution_count) {
            memcpy(dst->resolutions, src->resolutions, sizeof dst->resolutions);
            dst->resolution_count = src->resolution_count;
        }
        if (src->print_quality_count) {
            memcpy(dst->print_qualities, src->print_qualities,
                   sizeof dst->print_qualities);
            dst->print_quality_count = src->print_quality_count;
        }
        if (src->max_copies > 0)
            dst->max_copies = src->max_copies;
        if (src->borderless)
            dst->borderless = src->borderless;
        dst->media_source = source;
    }

    if (!dst->preferred_protocol) {
        if (dst->usable_protocols & KP_PORT_IPP_631)
            dst->preferred_protocol = KP_PORT_IPP_631;
        else if (dst->usable_protocols & KP_PORT_RAW_9100)
            dst->preferred_protocol = KP_PORT_RAW_9100;
        else if (dst->usable_protocols & KP_PORT_LPD_515)
            dst->preferred_protocol = KP_PORT_LPD_515;
    }
    kp_cap_derive_flags(dst);
}

/* ---- in-process capability registry ---------------------------------- */

#define KP_CAP_SLOTS 16

static pthread_mutex_t g_cap_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int valid;
    char ip[46];
    char uuid[64];
    kp_device_profile_t p;
} g_caps[KP_CAP_SLOTS];

void kp_cap_cache_store(const kp_device_profile_t *p)
{
    if (!p || (!p->ip[0] && !p->uuid[0]))
        return;
    pthread_mutex_lock(&g_cap_lock);
    int slot = -1, existing = -1;
    for (int i = 0; i < KP_CAP_SLOTS; i++) {
        if (g_caps[i].valid &&
            ((p->ip[0] && !strcmp(g_caps[i].ip, p->ip)) ||
             (p->uuid[0] && g_caps[i].uuid[0] &&
              !strcasecmp(g_caps[i].uuid, p->uuid)))) {
            slot = i;
            existing = i;
            break;
        }
        if (slot < 0 && !g_caps[i].valid)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    char keep_lpd[128] = "";
    if (existing >= 0 && !p->lpd_queue[0] && g_caps[existing].p.lpd_queue[0])
        snprintf(keep_lpd, sizeof keep_lpd, "%s", g_caps[existing].p.lpd_queue);
    g_caps[slot].valid = 1;
    snprintf(g_caps[slot].ip, sizeof g_caps[slot].ip, "%s", p->ip);
    snprintf(g_caps[slot].uuid, sizeof g_caps[slot].uuid, "%s", p->uuid);
    g_caps[slot].p = *p;
    if (keep_lpd[0])
        snprintf(g_caps[slot].p.lpd_queue, sizeof g_caps[slot].p.lpd_queue,
                 "%s", keep_lpd);
    pthread_mutex_unlock(&g_cap_lock);
}

void kp_cap_cache_set_lpd(const char *ip, const char *queue)
{
    if (!ip || !*ip || !queue || !*queue)
        return;
    pthread_mutex_lock(&g_cap_lock);
    int slot = -1;
    for (int i = 0; i < KP_CAP_SLOTS; i++) {
        if (g_caps[i].valid && !strcmp(g_caps[i].ip, ip)) {
            slot = i;
            break;
        }
        if (slot < 0 && !g_caps[i].valid)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    if (!g_caps[slot].valid) {
        memset(&g_caps[slot], 0, sizeof g_caps[slot]);
        g_caps[slot].valid = 1;
        snprintf(g_caps[slot].ip, sizeof g_caps[slot].ip, "%s", ip);
        snprintf(g_caps[slot].p.ip, sizeof g_caps[slot].p.ip, "%s", ip);
    }
    snprintf(g_caps[slot].p.lpd_queue, sizeof g_caps[slot].p.lpd_queue,
             "%s", queue);
    pthread_mutex_unlock(&g_cap_lock);
}

/* ---- 631 health circuit breaker -------------------------------------- */

#define KP_HEALTH_SLOTS 16
static pthread_mutex_t g_health_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int used;
    char ip[46];
    int fails;
    long long open_until;
} g_health[KP_HEALTH_SLOTS];

static long long circuit_cooldown_ms(int fails)
{
    long long base = 60000;
    const char *e = getenv("KP_IPP_CIRCUIT_MS");
    if (e && *e) {
        long long v = atoll(e);
        if (v > 0)
            base = v;
    }
    if (fails < 1)
        fails = 1;
    if (fails > 5)
        fails = 5;
    return base * fails;
}

int kp_ipp_circuit_open(const char *ip)
{
    if (!ip || !*ip)
        return 0;
    int open = 0;
    pthread_mutex_lock(&g_health_lock);
    for (int i = 0; i < KP_HEALTH_SLOTS; i++) {
        if (g_health[i].used && !strcmp(g_health[i].ip, ip)) {
            if (g_health[i].open_until > kp_now_ms())
                open = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_health_lock);
    return open;
}

void kp_ipp_health_ok(const char *ip)
{
    if (!ip || !*ip)
        return;
    pthread_mutex_lock(&g_health_lock);
    for (int i = 0; i < KP_HEALTH_SLOTS; i++) {
        if (g_health[i].used && !strcmp(g_health[i].ip, ip)) {
            memset(&g_health[i], 0, sizeof g_health[i]);
            break;
        }
    }
    pthread_mutex_unlock(&g_health_lock);
}

void kp_ipp_health_fail(const char *ip)
{
    if (!ip || !*ip)
        return;
    pthread_mutex_lock(&g_health_lock);
    int slot = -1;
    for (int i = 0; i < KP_HEALTH_SLOTS; i++) {
        if (g_health[i].used && !strcmp(g_health[i].ip, ip)) {
            slot = i;
            break;
        }
        if (slot < 0 && !g_health[i].used)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    if (!g_health[slot].used) {
        memset(&g_health[slot], 0, sizeof g_health[slot]);
        g_health[slot].used = 1;
        snprintf(g_health[slot].ip, sizeof g_health[slot].ip, "%s", ip);
    }
    g_health[slot].fails++;
    g_health[slot].open_until =
        kp_now_ms() + circuit_cooldown_ms(g_health[slot].fails);
    pthread_mutex_unlock(&g_health_lock);
}

int kp_cap_cache_get(const char *id, kp_device_profile_t *out)
{
    if (!id || !*id || !out)
        return 0;
    int found = 0;
    pthread_mutex_lock(&g_cap_lock);
    for (int i = 0; i < KP_CAP_SLOTS; i++) {
        if (!g_caps[i].valid)
            continue;
        if (!strcmp(g_caps[i].ip, id) ||
            (g_caps[i].uuid[0] && !strcasecmp(g_caps[i].uuid, id))) {
            *out = g_caps[i].p;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_cap_lock);
    return found;
}
