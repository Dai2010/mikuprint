#define _POSIX_C_SOURCE 200809L
#include "wprint_bridge.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ifc_print_job.h"
#include "ifc_wprint.h"
#include "ipphelper.h"
#include "lib_pcl.h"
#include "lib_wprint.h"
#include "media.h"

/* ---- capability cache -------------------------------------------------- */

#define KP_CAPS_SLOTS 8

static pthread_mutex_t g_caps_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    char ip[46];
    int valid;
    printer_capabilities_t caps;
} g_caps[KP_CAPS_SLOTS];

void kp_wprint_caps_store(const char *ip, const printer_capabilities_t *caps)
{
    if (!ip || !*ip || !caps)
        return;
    pthread_mutex_lock(&g_caps_lock);
    int slot = -1;
    for (int i = 0; i < KP_CAPS_SLOTS; i++) {
        if (g_caps[i].valid && !strcmp(g_caps[i].ip, ip)) {
            slot = i;
            break;
        }
        if (slot < 0 && !g_caps[i].valid)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    snprintf(g_caps[slot].ip, sizeof g_caps[slot].ip, "%s", ip);
    g_caps[slot].caps = *caps;
    g_caps[slot].valid = 1;
    pthread_mutex_unlock(&g_caps_lock);
}

int kp_wprint_caps_load(const char *ip, printer_capabilities_t *caps)
{
    if (!ip || !caps)
        return 0;
    int found = 0;
    pthread_mutex_lock(&g_caps_lock);
    for (int i = 0; i < KP_CAPS_SLOTS; i++) {
        if (g_caps[i].valid && !strcmp(g_caps[i].ip, ip)) {
            *caps = g_caps[i].caps;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_caps_lock);
    return found;
}

void kp_wprint_caps_from_formats(uint8_t protocol, uint32_t formats,
                                 printer_capabilities_t *caps)
{
    (void)protocol;
    memset(caps, 0, sizeof *caps);
    caps->canPrintPDF = (formats & KP_FMT_PDF) != 0;
    caps->canPrintPCLm = (formats & KP_FMT_PCLM) != 0;
    caps->canPrintPWG = (formats & KP_FMT_PWG) != 0;
    caps->canPrintURF = (formats & KP_FMT_URF) != 0;
    caps->canPrintPCL5 = (formats & KP_FMT_PCL5) != 0;
    caps->canPrintPCL6 = (formats & KP_FMT_PCL6) != 0;
    caps->canPrintPostScript = (formats & KP_FMT_PS) != 0;
    caps->stripHeight = 64;
    caps->ippVersionMajor = 1;
    caps->ippVersionMinor = 1;
    snprintf(caps->httpResource, sizeof caps->httpResource, "/ipp/print");
}

void kp_wprint_caps_from_profile(const kp_device_profile_t *p,
                                 printer_capabilities_t *caps)
{
    memset(caps, 0, sizeof *caps);
    if (!p)
        return;
    uint32_t formats = p->supported_formats;
    caps->canPrintPDF = (formats & KP_FMT_PDF) != 0;
    caps->canPrintPCLm = (formats & KP_FMT_PCLM) != 0;
    caps->canPrintPWG = (formats & KP_FMT_PWG) != 0;
    caps->canPrintURF = (formats & KP_FMT_URF) != 0;
    caps->canPrintPCL5 = (formats & KP_FMT_PCL5) != 0;
    caps->canPrintPCL6 = (formats & KP_FMT_PCL6) != 0;
    caps->canPrintPostScript = (formats & KP_FMT_PS) != 0;
    caps->color = (p->color == KP_COLOR_COLOR || p->color_declared) ? 1 : 0;
    caps->duplex = p->duplex == KP_DUPLEX_SUPPORTED ? 1 : 0;
    caps->borderless = p->borderless;
    caps->copiesSupported = p->max_copies > 0 ? p->max_copies : 1;
    caps->canCopy = p->max_copies > 1 ? 1 : 0;
    caps->stripHeight = 64;
    caps->ippVersionMajor = p->ipp_version_major ? p->ipp_version_major : 1;
    caps->ippVersionMinor = p->ipp_version_minor ? p->ipp_version_minor : 1;
    snprintf(caps->make, sizeof caps->make, "%s", p->model);
    snprintf(caps->name, sizeof caps->name, "%s", p->name);
    snprintf(caps->uuid, sizeof caps->uuid, "%s", p->uuid);
    snprintf(caps->mediaDefault, sizeof caps->mediaDefault, "%s", p->media_default);
    snprintf(caps->httpResource, sizeof caps->httpResource, "%s",
             p->ipp_path[0] ? p->ipp_path : "/ipp/print");

    for (int i = 0; i < p->media_size_count && caps->numSupportedMediaSizes < MAX_SIZES_SUPPORTED; i++) {
        media_size_t ms;
        if (ipp_find_media_size(p->media_sizes[i], &ms) >= 0)
            caps->supportedMediaSizes[caps->numSupportedMediaSizes++] = ms;
    }
    for (int i = 0; i < p->resolution_count && caps->numSupportedResolutions < MAX_RESOLUTIONS_SUPPORTED; i++) {
        if (p->resolutions[i] > 0)
            caps->supportedResolutions[caps->numSupportedResolutions++] = p->resolutions[i];
    }
    for (int i = 0; i < p->color_mode_count && caps->numColorModesSupported < 8; i++) {
        snprintf(caps->colorModesSupported[caps->numColorModesSupported++],
                 MAX_PRINT_SCALING_LENGTH, "%s", p->color_modes[i]);
    }
    for (int i = 0; i < p->sides_count && caps->numSidesSupported < 8; i++) {
        snprintf(caps->sidesSupportedValues[caps->numSidesSupported++],
                 MAX_PRINT_SCALING_LENGTH, "%s", p->sides[i]);
    }
    if (caps->numSidesSupported)
        caps->sidesSupported = 1;
    for (int i = 0; i < p->print_quality_count && caps->numSupportedQuality < MAX_QUALITY_SUPPORTED; i++) {
        caps->supportedQuality[caps->numSupportedQuality++] = p->print_qualities[i];
    }
    snprintf(caps->stateMessage, sizeof caps->stateMessage, "%s", p->state_message);
    snprintf(caps->stateReasons, sizeof caps->stateReasons, "%s", p->status);
    caps->printerState = p->state;
    caps->acceptingJobs = p->accepting_jobs;
}

/* ---- in-memory wprint print_ifc --------------------------------------- */

typedef struct {
    ifc_print_job_t ifc;
    kp_buf_t *out;
    int failed;
} mem_ifc_t;

static int mem_send_data(const ifc_print_job_t *this_p, const char *buffer,
                         size_t len)
{
    mem_ifc_t *m = (mem_ifc_t *)this_p;
    if (!m || m->failed || !m->out)
        return -1;
    if (kp_buf_add(m->out, buffer, len) < 0) {
        m->failed = 1;
        return -1;
    }
    return (int)len;
}

static const ifc_wprint_debug_stream_t *mem_debug_stream(wJob_t id)
{
    (void)id;
    return NULL;
}

static const ifc_wprint_t mem_wprint_ifc = {
    .msgQCreate = NULL,
    .msgQDelete = NULL,
    .msgQSend = NULL,
    .msgQReceive = NULL,
    .msgQNumMsgs = NULL,
    .get_debug_stream_ifc = mem_debug_stream,
};

media_size_t kp_wprint_media_for_pixels(int w, int h, int dpi)
{
    double wi = (double)w * 1000.0 / (double)dpi;
    double hi = (double)h * 1000.0 / (double)dpi;
    int best = 0;
    double best_diff = 1e18;

    for (int i = 0; i < SUPPORTED_MEDIA_SIZE_COUNT; i++) {
        double dw = wi - SupportedMediaSizes[i].WidthInInches;
        double dh = hi - SupportedMediaSizes[i].HeightInInches;
        double diff = dw * dw + dh * dh;
        if (diff < best_diff) {
            best_diff = diff;
            best = i;
        }
    }
    media_size_t m = SupportedMediaSizes[best].media_size;
    if (m == US_LETTER || m == ISO_A5 || m == ISO_AND_JIS_A6 || m == JIS_B5 ||
        m == INDEX_CARD_4X6 || m == US_LEGAL || m == ISO_A4)
        return m;
    /* Keep mainstream paper choices exact for the common app sizes. */
    if (best_diff < 40000.0)
        return m;
    return ISO_A4;
}

int kp_wprint_encode_pages(uint32_t fmt, const uint8_t *const *pages, int page_count,
                           int width, int height, int dpi, int copies, int duplex,
                           int color, const char *media_name, kp_buf_t *out)
{
    if (!pages || page_count <= 0 || !out || width <= 0 || height <= 0)
        return -1;
    if (dpi <= 0)
        dpi = 300;
    if (copies <= 0)
        copies = 1;
    if (fmt != KP_FMT_PWG && fmt != KP_FMT_PCLM)
        return -1;

    ifc_pcl_t *enc = (fmt == KP_FMT_PCLM) ? pclm_connect() : pwg_connect();
    if (!enc)
        return -1;

    mem_ifc_t mem;
    memset(&mem, 0, sizeof mem);
    mem.ifc.send_data = mem_send_data;
    mem.out = out;

    pcl_job_info_t job;
    memset(&job, 0, sizeof job);
    job.wprint_ifc = &mem_wprint_ifc;
    job.print_ifc = &mem.ifc;
    job.num_components = 3;
    job.strip_height = 64;

    media_size_t media = ISO_A4;
    if (!media_name || !*media_name || ipp_find_media_size(media_name, &media) < 0)
        media = kp_wprint_media_for_pixels(width, height, dpi);

    wJob_t h = enc->start_job(1, &job, media, MEDIA_AUTO, dpi,
                              duplex ? DUPLEX_MODE_BOOK : DUPLEX_MODE_NONE,
                              DUPLEX_DRY_TIME_NORMAL,
                              color ? COLOR_SPACE_COLOR : COLOR_SPACE_MONO,
                              TRAY_SRC_AUTO_SELECT, 0.0f, 0.0f);
    if (h == _WJOBH_NONE || mem.failed)
        return -1;

    size_t row_bytes = (size_t)width * 3;
    size_t strip_bytes = (size_t)job.strip_height * row_bytes;
    uint8_t *strip = malloc(strip_bytes);
    if (!strip) {
        enc->end_job(&job);
        return -1;
    }

    int rc = 0;
    for (int c = 0; c < copies && rc == 0; c++) {
        for (int p = 0; p < page_count && rc == 0; p++) {
            const uint8_t *rgba = pages[p];
            if (!rgba) {
                rc = -1;
                break;
            }
            int page = enc->start_page(&job, width, height);
            if (page == ERROR) {
                rc = -1;
                break;
            }
            for (int y0 = 0; y0 < height && rc == 0; y0 += job.strip_height) {
                int rows = height - y0;
                if (rows > job.strip_height)
                    rows = job.strip_height;
                memset(strip, 0xFF, strip_bytes);
                for (int r = 0; r < rows; r++) {
                    const uint8_t *src = rgba + (size_t)(y0 + r) * width * 4;
                    uint8_t *dst = strip + (size_t)r * row_bytes;
                    for (int x = 0; x < width; x++) {
                        dst[x * 3 + 0] = src[x * 4 + 0];
                        dst[x * 3 + 1] = src[x * 4 + 1];
                        dst[x * 3 + 2] = src[x * 4 + 2];
                    }
                }
                if (enc->print_swath(&job, (char *)strip, y0, rows, (int)row_bytes) == ERROR)
                    rc = -1;
                if (mem.failed)
                    rc = -1;
            }
            enc->end_page(&job, page);
        }
    }
    free(strip);
    enc->end_job(&job);
    return rc;
}

int kp_wprint_encode_rgba(uint32_t fmt, const uint8_t *rgba, int width, int height,
                          int dpi, int copies, int duplex, int color, kp_buf_t *out)
{
    const uint8_t *pages[1] = { rgba };
    return kp_wprint_encode_pages(fmt, pages, 1, width, height, dpi,
                                  copies, duplex, color, NULL, out);
}

int kp_wprint_dump(const char *path, const char *fmt, const uint8_t *rgba,
                   int width, int height, int dpi, int color)
{
    if (!path || !fmt)
        return -1;
    uint32_t f = 0;
    if (!strcmp(fmt, "pwg"))
        f = KP_FMT_PWG;
    else if (!strcasecmp(fmt, "pclm"))
        f = KP_FMT_PCLM;
    else
        return -1;

    kp_buf_t out = {0};
    if (kp_wprint_encode_rgba(f, rgba, width, height, dpi, 1, 0, color, &out) != 0 ||
        out.len == 0) {
        kp_buf_free(&out);
        return -1;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        kp_buf_free(&out);
        return -1;
    }
    size_t expect = out.len;
    size_t w = fwrite(out.p, 1, expect, fp);
    fclose(fp);
    kp_buf_free(&out);
    return w == expect ? 0 : -1;
}
