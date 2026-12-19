#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/*
 * 运行时格式负缓存（quirk cache）：
 * 只记录设备在 IPP 层明确返回 0x040A / 0x0411 拒收的文档格式，
 * 优先按 UUID 索引，缺 UUID 时退回 IP，带 30 分钟 TTL。
 */

#define KP_QUIRK_SLOTS 32
#define KP_QUIRK_TTL_MS (30LL * 60LL * 1000LL)

typedef struct {
    char      ip[46];
    char      uuid[64];
    uint32_t  rejected_formats;
    long long updated_ms;
} kp_quirk_entry_t;

static pthread_mutex_t g_quirk_lock = PTHREAD_MUTEX_INITIALIZER;
static kp_quirk_entry_t g_quirks[KP_QUIRK_SLOTS];

static int match_entry(const kp_quirk_entry_t *e, const char *ip, const char *uuid)
{
    if (!e->rejected_formats)
        return 0;
    if (uuid && uuid[0] && e->uuid[0])
        return strcasecmp(e->uuid, uuid) == 0;
    if (ip && ip[0] && e->ip[0])
        return strcmp(e->ip, ip) == 0;
    return 0;
}

void kp_quirk_reject_format(const char *ip, const char *uuid, uint32_t fmt_bit)
{
    if ((!ip || !*ip) && (!uuid || !*uuid))
        return;
    if (!fmt_bit)
        return;

    long long now = kp_now_ms();
    pthread_mutex_lock(&g_quirk_lock);

    int slot = -1;
    int oldest = 0;
    for (int i = 0; i < KP_QUIRK_SLOTS; i++) {
        if (match_entry(&g_quirks[i], ip, uuid)) {
            slot = i;
            break;
        }
        if (slot < 0 && (!g_quirks[i].rejected_formats ||
                         now - g_quirks[i].updated_ms > KP_QUIRK_TTL_MS)) {
            slot = i;
        }
        if (g_quirks[i].updated_ms < g_quirks[oldest].updated_ms)
            oldest = i;
    }
    if (slot < 0)
        slot = oldest;

    if (!match_entry(&g_quirks[slot], ip, uuid) ||
        now - g_quirks[slot].updated_ms > KP_QUIRK_TTL_MS) {
        memset(&g_quirks[slot], 0, sizeof g_quirks[slot]);
    }
    if (ip && *ip)
        snprintf(g_quirks[slot].ip, sizeof g_quirks[slot].ip, "%s", ip);
    if (uuid && *uuid)
        snprintf(g_quirks[slot].uuid, sizeof g_quirks[slot].uuid, "%s", uuid);
    g_quirks[slot].rejected_formats |= fmt_bit;
    g_quirks[slot].updated_ms = now;

    pthread_mutex_unlock(&g_quirk_lock);
}

uint32_t kp_quirk_rejected_mask(const char *ip, const char *uuid)
{
    if ((!ip || !*ip) && (!uuid || !*uuid))
        return 0;

    long long now = kp_now_ms();
    uint32_t mask = 0;

    pthread_mutex_lock(&g_quirk_lock);
    for (int i = 0; i < KP_QUIRK_SLOTS; i++) {
        if (!match_entry(&g_quirks[i], ip, uuid))
            continue;
        if (now - g_quirks[i].updated_ms > KP_QUIRK_TTL_MS) {
            memset(&g_quirks[i], 0, sizeof g_quirks[i]);
            continue;
        }
        mask |= g_quirks[i].rejected_formats;
    }
    pthread_mutex_unlock(&g_quirk_lock);
    return mask;
}

void kp_quirk_clear(const char *ip, const char *uuid)
{
    pthread_mutex_lock(&g_quirk_lock);
    for (int i = 0; i < KP_QUIRK_SLOTS; i++) {
        if ((!ip && !uuid) || match_entry(&g_quirks[i], ip, uuid))
            memset(&g_quirks[i], 0, sizeof g_quirks[i]);
    }
    pthread_mutex_unlock(&g_quirk_lock);
}
