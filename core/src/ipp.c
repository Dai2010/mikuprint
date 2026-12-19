#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"
#include "wprint_bridge.h"
#include "wprint_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ipphelper.h"
#include "lib_wprint.h"
#include "media.h"

/* IPP 631 兼容封装：能力查询与任务流程都走内嵌 wprint/ipphelper。 */

int kp_ipp_port(void)
{
    const char *e = getenv("KP_IPP_PORT");
    if (e && *e) {
        int p = atoi(e);
        if (p > 0 && p < 65536)
            return p;
    }
    return 631;
}

static void map_caps(const printer_capabilities_t *caps, const char *ip,
                     kp_device_profile_t *out)
{
    memset(out, 0, sizeof *out);
    snprintf(out->ip, sizeof out->ip, "%s", ip);
    snprintf(out->ipp_path, sizeof out->ipp_path, "%s", caps->httpResource);
    out->rp_source = KP_CAP_SRC_IPP;
    snprintf(out->name, sizeof out->name, "%s", caps->name);
    snprintf(out->model, sizeof out->model, "%s", caps->make);
    snprintf(out->uuid, sizeof out->uuid, "%s", caps->uuid);
    out->ipp_version_major = caps->ippVersionMajor ? caps->ippVersionMajor : 1;
    out->ipp_version_minor = caps->ippVersionMinor;

    uint32_t fmt = 0;
    if (caps->canPrintPDF) fmt |= KP_FMT_PDF;
    if (caps->canPrintPCLm) fmt |= KP_FMT_PCLM;
    if (caps->canPrintPWG) fmt |= KP_FMT_PWG;
    if (caps->canPrintURF) fmt |= KP_FMT_URF;
    if (caps->canPrintPCL5) fmt |= KP_FMT_PCL5;
    if (caps->canPrintPCL6) fmt |= KP_FMT_PCL6;
    if (caps->canPrintPostScript) fmt |= KP_FMT_PS;
    kp_cap_merge_formats(out, fmt, KP_CAP_SRC_IPP);
    kp_cap_derive_flags(out);

    out->color = caps->color ? KP_COLOR_COLOR : KP_COLOR_MONO;
    out->color_declared = caps->color ? 1 : 0;
    out->color_source = KP_CAP_SRC_IPP;
    if (caps->sidesSupported || caps->duplex) {
        out->duplex = caps->duplex ? KP_DUPLEX_SUPPORTED : KP_DUPLEX_SIMPLEX_ONLY;
        out->duplex_source = KP_CAP_SRC_IPP;
    }
    for (int i = 0; i < (int)caps->numSidesSupported && out->sides_count < 6; i++)
        snprintf(out->sides[out->sides_count++], sizeof out->sides[0], "%s",
                 caps->sidesSupportedValues[i]);
    for (int i = 0; i < (int)caps->numColorModesSupported && out->color_mode_count < 6; i++)
        snprintf(out->color_modes[out->color_mode_count++], sizeof out->color_modes[0], "%s",
                 caps->colorModesSupported[i]);
    for (int i = 0; i < (int)caps->numSupportedResolutions && out->resolution_count < 10; i++)
        out->resolutions[out->resolution_count++] = caps->supportedResolutions[i];
    for (int i = 0; i < (int)caps->numSupportedQuality && out->print_quality_count < 4; i++)
        out->print_qualities[out->print_quality_count++] = caps->supportedQuality[i];
    out->max_copies = caps->copiesSupported;
    out->borderless = caps->borderless;

    for (int i = 0; i < (int)caps->numSupportedMediaSizes && out->media_size_count < 8; i++) {
        for (int k = 0; k < SUPPORTED_MEDIA_SIZE_COUNT; k++) {
            if (SupportedMediaSizes[k].media_size == caps->supportedMediaSizes[i]) {
                snprintf(out->media_sizes[out->media_size_count++],
                         sizeof out->media_sizes[0], "%s",
                         SupportedMediaSizes[k].PWGName);
                break;
            }
        }
    }
    if (caps->mediaDefault[0])
        snprintf(out->media_default, sizeof out->media_default, "%s", caps->mediaDefault);
    else if (out->media_size_count)
        snprintf(out->media_default, sizeof out->media_default, "%s", out->media_sizes[0]);
    for (int i = 0; i < (int)caps->numMediaSources && out->media_tray_count < 8; i++)
        snprintf(out->media_trays[out->media_tray_count++], sizeof out->media_trays[0], "%s",
                 caps->mediaSources[i]);

    out->media_source = KP_CAP_SRC_IPP;
    if (caps->printerState > 0 || caps->stateMessage[0] || caps->stateReasons[0]) {
        out->state = caps->printerState;
        out->accepting_jobs = caps->acceptingJobs;
        snprintf(out->status, sizeof out->status, "%s", caps->stateReasons);
        snprintf(out->state_message, sizeof out->state_message, "%s", caps->stateMessage);
        out->state_source = KP_CAP_SRC_IPP;
    }
    out->usable_protocols = KP_PORT_IPP_631;
}

int kp_ipp_get_attributes(const char *ip, int timeout_ms,
                          kp_device_profile_t *out)
{
    kp_device_profile_t saved;
    const char *path = kp_cap_cache_get(ip, &saved) ? saved.ipp_path : NULL;
    return kp_ipp_get_attributes_path(ip, path, timeout_ms, out);
}

int kp_ipp_get_attributes_path(const char *ip, const char *path, int timeout_ms,
                               kp_device_profile_t *out)
{
    if (!ip || !out)
        return -1;
    char norm[160] = "";
    const char *first = NULL;
    if (path && *path) {
        if (path[0] == '/')
            snprintf(norm, sizeof norm, "%s", path);
        else
            snprintf(norm, sizeof norm, "/%s", path);
        first = norm;
    }
    const char *paths[] = {first, "/ipp/print", "/ipp", "/"};
    long long deadline = kp_now_ms() + (timeout_ms > 0 ? timeout_ms : 4000);
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        if (!paths[i] || !*paths[i] || (i && first && !strcmp(paths[i], first)))
            continue;
        int left = (int)(deadline - kp_now_ms());
        if (left <= 0) break;
        printer_capabilities_t caps;
        int rc = kp_wprint_probe_caps(ip, paths[i], left, &caps);
        if (rc == WPRINT_CAPS_PATH_NOT_FOUND) continue;
        if (rc != OK || strlen(caps.httpResource) >= sizeof out->ipp_path)
            return -1;
        map_caps(&caps, ip, out);
        kp_wprint_caps_store(ip, &caps);
        kp_cap_cache_store(out);
        return 0;
    }
    return -1;
}

int kp_ipp_state_only(const char *ip, int timeout_ms,
                      char *status, size_t status_sz,
                      uint8_t *accepting)
{
    kp_device_profile_t p;
    if (kp_ipp_get_attributes(ip, timeout_ms, &p) != 0)
        return -1;
    if (status && status_sz)
        snprintf(status, status_sz, "%s", p.status);
    if (accepting)
        *accepting = p.accepting_jobs;
    return 0;
}
