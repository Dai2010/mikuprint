#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"
#include "wprint_bridge.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cups.h"
#include "ipp.h"
#include "ipphelper.h"
#include "media.h"

/* IPP 能力查询与 Print-Job，基于内嵌 libcups。
 * 只读探测阶段只做 Get-Printer-Attributes；不会产生打印作业。 */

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

static const char *kp_password_cb(const char *prompt)
{
    (void)prompt;
    return "";
}

static void cups_prepare_auth(void)
{
    /* 局域网打印机的 Digest 认证通常接受 guest / 空口令；显式设置避免
     * libcups 退回到需要控制台的默认密码回调。 */
    cupsSetUser("guest");
    cupsSetPasswordCB(kp_password_cb);
}

static http_t *kp_http_connect(const char *ip, int timeout_ms)
{
    cups_prepare_auth();
    if (timeout_ms <= 0)
        timeout_ms = 5000;
    http_t *http = httpConnect2(ip, kp_ipp_port(), NULL, AF_INET,
                                HTTP_ENCRYPTION_IF_REQUESTED, 1,
                                timeout_ms, NULL);
    if (!http)
        return NULL;
    httpSetTimeout(http, (double)timeout_ms / 1000.0, NULL, NULL);
    return http;
}

static void copy_attr_string(char *dst, size_t n, ipp_t *resp, const char *name)
{
    if (!dst || !n || dst[0])
        return;
    ipp_attribute_t *a = ippFindAttribute(resp, name, IPP_TAG_ZERO);
    if (!a || ippGetCount(a) <= 0)
        return;
    const char *v = ippGetString(a, 0, NULL);
    if (v)
        snprintf(dst, n, "%s", v);
}

static void add_attr_keywords(void *base, size_t stride, uint8_t *count,
                              int max, ipp_t *resp, const char *name)
{
    ipp_attribute_t *a = ippFindAttribute(resp, name, IPP_TAG_ZERO);
    if (!a || !base || !count || stride < 2)
        return;
    int n = ippGetCount(a);
    for (int i = 0; i < n && *count < max; i++) {
        const char *v = ippGetString(a, i, NULL);
        if (!v || !*v)
            continue;
        int dup = 0;
        for (int k = 0; k < *count; k++) {
            if (!strcmp((char *)base + (size_t)k * stride, v)) {
                dup = 1;
                break;
            }
        }
        if (dup)
            continue;
        char *slot = (char *)base + (size_t)(*count) * stride;
        snprintf(slot, stride, "%.*s", (int)stride - 1, v);
        (*count)++;
    }
}

static int mime_to_fmt(const char *m)
{
    if (!m)
        return 0;
    if (!strcasecmp(m, "image/urf")) return KP_FMT_URF;
    if (!strcasecmp(m, "image/pwg-raster")) return KP_FMT_PWG;
    if (!strcasecmp(m, "application/PCLm")) return KP_FMT_PCLM;
    if (!strcasecmp(m, "application/pdf")) return KP_FMT_PDF;
    if (!strcasecmp(m, "application/vnd.hp-PCLXL")) return KP_FMT_PCL6;
    if (!strcasecmp(m, "application/vnd.hp-PCL")) return KP_FMT_PCL5;
    if (!strcasecmp(m, "application/postscript")) return KP_FMT_PS;
    return 0;
}

static const char *const kp_requested_attrs[] = {
    "ipp-versions-supported",
    "printer-make-and-model",
    "printer-info",
    "printer-dns-sd-name",
    "printer-name",
    "printer-location",
    "printer-uuid",
    "printer-uri-supported",
    "uri-security-supported",
    "uri-authentication-supported",
    "color-supported",
    "copies-supported",
    "document-format-supported",
    "media-col-default",
    "media-default",
    "media-left-margin-supported",
    "media-right-margin-supported",
    "media-top-margin-supported",
    "media-bottom-margin-supported",
    "media-supported",
    "media-type-supported",
    "media-source-supported",
    "media-ready",
    "media-col-ready",
    "output-bin-supported",
    "print-color-mode-supported",
    "print-quality-supported",
    "printer-output-tray",
    "printer-resolution-supported",
    "sides-supported",
    "printer-device-id",
    "epcl-version-supported",
    "pclm-raster-back-side",
    "pclm-strip-height-preferred",
    "pclm-compression-method-preferred",
    "pclm-source-resolution-supported",
    "pwg-raster-document-sheet-back",
    "document-format-details-supported",
    "print-scaling-supported",
    "print-scaling-default",
    "job-pages-per-set-supported",
    "mopria-certified",
    "mopria_certified",
    "printer-state",
    "printer-is-accepting-jobs",
    "printer-state-message",
    "printer-state-reasons",
};

int kp_ipp_get_attributes(const char *ip, int timeout_ms,
                          kp_device_profile_t *out)
{
    if (!ip || !out)
        return -1;

    memset(out, 0, sizeof *out);
    snprintf(out->ip, sizeof out->ip, "%s", ip);

    const char *path = "/ipp/print";
    char uri[128];
    snprintf(uri, sizeof uri, "ipp://%s:%d%s", ip, kp_ipp_port(), path);

    http_t *http = kp_http_connect(ip, timeout_ms);
    if (!http)
        return -1;

    ipp_t *req = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
    if (!req) {
        httpClose(http);
        return -1;
    }
    ippSetVersion(req, 1, 1);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", NULL, uri);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name",
                 NULL, "mikuprint");
    int nattrs = (int)(sizeof kp_requested_attrs / sizeof kp_requested_attrs[0]);
    ippAddStrings(req, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes",
                  nattrs, NULL, (const char * const *)kp_requested_attrs);

    ipp_t *resp = cupsDoRequest(http, req, path);
    if (getenv("KP_DEBUG"))
        fprintf(stderr, "[ipp] %s %s resp=%s err=%s\n", ip, path,
                resp ? "ok" : "null", cupsLastErrorString());
    if (!resp) {
        httpClose(http);
        return -1;
    }
    if (ippGetStatusCode(resp) != IPP_STATUS_OK) {
        ippDelete(resp);
        httpClose(http);
        return -1;
    }

    char make_model[128] = "";
    char name[128] = "";
    char status[192] = "";
    ipp_attribute_t *a;

    copy_attr_string(name, sizeof name, resp, "printer-name");
    copy_attr_string(out->uuid, sizeof out->uuid, resp, "printer-uuid");
    copy_attr_string(make_model, sizeof make_model, resp, "printer-make-and-model");
    if (!name[0])
        copy_attr_string(name, sizeof name, resp, "printer-info");
    if (make_model[0]) {
        snprintf(out->name, sizeof out->name, "%s", make_model);
        snprintf(out->model, sizeof out->model, "%s", make_model);
    } else if (name[0]) {
        snprintf(out->name, sizeof out->name, "%s", name);
    }

    if ((a = ippFindAttribute(resp, "sides-supported", IPP_TAG_ZERO)) != NULL) {
        for (int i = 0; i < ippGetCount(a) && out->sides_count < 6; i++) {
            const char *v = ippGetString(a, i, NULL);
            if (!v)
                continue;
            snprintf(out->sides[out->sides_count++], 24, "%s", v);
            if (strstr(v, "two-sided"))
                out->duplex = KP_DUPLEX_SUPPORTED;
        }
        if (out->duplex == KP_DUPLEX_UNKNOWN)
            out->duplex = KP_DUPLEX_SIMPLEX_ONLY;
    }

    if ((a = ippFindAttribute(resp, "color-supported", IPP_TAG_ZERO)) != NULL) {
        if (ippGetBoolean(a, 0))
            out->color = KP_COLOR_COLOR;
        out->color_declared = ippGetBoolean(a, 0) ? 1 : 0;
    }

    if ((a = ippFindAttribute(resp, "document-format-supported", IPP_TAG_ZERO)) != NULL) {
        for (int i = 0; i < ippGetCount(a); i++)
            out->supported_formats |= (uint32_t)mime_to_fmt(ippGetString(a, i, NULL));
    }

    if ((a = ippFindAttribute(resp, "printer-state-reasons", IPP_TAG_ZERO)) != NULL) {
        for (int i = 0; i < ippGetCount(a); i++) {
            const char *v = ippGetString(a, i, NULL);
            if (!v)
                continue;
            size_t used = strlen(status);
            if (used && used + 1 < sizeof status)
                strcat(status, ",");
            strncat(status, v, sizeof status - strlen(status) - 1);
        }
    }
    snprintf(out->status, sizeof out->status, "%s", status);

    if ((a = ippFindAttribute(resp, "printer-is-accepting-jobs", IPP_TAG_ZERO)) != NULL)
        out->accepting_jobs = ippGetBoolean(a, 0) ? 1 : 0;
    if ((a = ippFindAttribute(resp, "printer-state", IPP_TAG_ZERO)) != NULL)
        out->state = ippGetInteger(a, 0);
    copy_attr_string(out->state_message, sizeof out->state_message, resp,
                     "printer-state-message");

    copy_attr_string(out->media_default, sizeof out->media_default, resp,
                     "media-default");
    add_attr_keywords(out->media_sizes, 40, &out->media_size_count, 8, resp,
                      "media-supported");
    add_attr_keywords(out->media_types, 40, &out->media_type_count, 8, resp,
                      "media-type-supported");
    add_attr_keywords(out->media_trays, 40, &out->media_tray_count, 8, resp,
                      "media-source-supported");
    add_attr_keywords(out->color_modes, 24, &out->color_mode_count, 6, resp,
                      "print-color-mode-supported");

    if ((a = ippFindAttribute(resp, "print-quality-supported", IPP_TAG_ZERO)) != NULL) {
        for (int i = 0; i < ippGetCount(a) && out->print_quality_count < 4; i++)
            out->print_qualities[out->print_quality_count++] = ippGetInteger(a, i);
    }

    if ((a = ippFindAttribute(resp, "printer-resolution-supported", IPP_TAG_ZERO)) == NULL)
        a = ippFindAttribute(resp, "pclm-source-resolution-supported", IPP_TAG_ZERO);
    if (a) {
        for (int i = 0; i < ippGetCount(a) && out->resolution_count < 10; i++) {
            ipp_res_t units;
            int yres = 0;
            int xres = ippGetResolution(a, i, &yres, &units);
            if (xres > 0) {
                int dup = 0;
                for (int k = 0; k < out->resolution_count; k++)
                    if (out->resolutions[k] == xres)
                        dup = 1;
                if (!dup)
                    out->resolutions[out->resolution_count++] = xres;
            }
        }
    }

    if ((a = ippFindAttribute(resp, "copies-supported", IPP_TAG_ZERO)) != NULL) {
        int upper = 1;
        ippGetRange(a, 0, &upper);
        out->max_copies = upper;
    }

    /* Feed the same response through the AOSP wprint capability model. */
    printer_capabilities_t caps;
    memset(&caps, 0, sizeof caps);
    parse_printerAttributes(resp, &caps);
    kp_wprint_caps_store(ip, &caps);

    if (!out->name[0] && caps.name[0])
        snprintf(out->name, sizeof out->name, "%s", caps.name);
    if (!out->model[0] && caps.make[0])
        snprintf(out->model, sizeof out->model, "%s", caps.make);
    if (!out->uuid[0] && caps.uuid[0])
        snprintf(out->uuid, sizeof out->uuid, "%s", caps.uuid);
    if (!out->media_default[0] && caps.mediaDefault[0])
        snprintf(out->media_default, sizeof out->media_default, "%s", caps.mediaDefault);

    if (out->media_size_count == 0 && caps.numSupportedMediaSizes > 0) {
        for (unsigned i = 0; i < caps.numSupportedMediaSizes && out->media_size_count < 8; i++) {
            for (int j = 0; j < SUPPORTED_MEDIA_SIZE_COUNT; j++) {
                if (SupportedMediaSizes[j].media_size == caps.supportedMediaSizes[i]) {
                    snprintf(out->media_sizes[out->media_size_count++], 40, "%s",
                             SupportedMediaSizes[j].PWGName);
                    break;
                }
            }
        }
    }
    if (out->resolution_count == 0 && caps.numSupportedResolutions > 0) {
        for (unsigned i = 0; i < caps.numSupportedResolutions && out->resolution_count < 10; i++)
            out->resolutions[out->resolution_count++] = caps.supportedResolutions[i];
    }
    if (out->sides_count == 0 && caps.numSidesSupported > 0) {
        for (unsigned i = 0; i < caps.numSidesSupported && out->sides_count < 6; i++)
            snprintf(out->sides[out->sides_count++], 24, "%s",
                     caps.sidesSupportedValues[i]);
    }
    if (out->color_mode_count == 0 && caps.numColorModesSupported > 0) {
        for (unsigned i = 0; i < caps.numColorModesSupported &&
                 out->color_mode_count < 6; i++)
            snprintf(out->color_modes[out->color_mode_count++], 24, "%s",
                     caps.colorModesSupported[i]);
    }

    if (out->duplex == KP_DUPLEX_UNKNOWN && caps.duplex)
        out->duplex = KP_DUPLEX_SUPPORTED;
    if (out->color == KP_COLOR_UNKNOWN) {
        if (caps.color)
            out->color = KP_COLOR_COLOR;
    }
    if (out->max_copies <= 0 && caps.copiesSupported > 0)
        out->max_copies = caps.copiesSupported;

    out->borderless = caps.borderless ? 1 : 0;
    out->can_print_pdf = caps.canPrintPDF ? 1 : 0;
    out->can_print_pclm = caps.canPrintPCLm ? 1 : 0;
    out->can_print_pwg = caps.canPrintPWG ? 1 : 0;
    out->can_print_urf = caps.canPrintURF ? 1 : 0;
    out->can_print_pcl5 = caps.canPrintPCL5 ? 1 : 0;
    out->can_print_pcl6 = caps.canPrintPCL6 ? 1 : 0;
    out->can_print_ps = caps.canPrintPostScript ? 1 : 0;

    out->usable_protocols |= KP_PORT_IPP_631;
    ippDelete(resp);
    httpClose(http);
    return 0;
}

int kp_ipp_state_only(const char *ip, int timeout_ms,
                      char *status, size_t status_sz,
                      uint8_t *accepting)
{
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    if (kp_ipp_get_attributes(ip, timeout_ms, &p) != 0)
        return -1;
    if (status && status_sz)
        snprintf(status, status_sz, "%s", p.status);
    if (accepting)
        *accepting = p.accepting_jobs;
    return 0;
}

/* ---------- Print-Job ---------- */

int kp_ipp_send_document(const char *ip, const char *path, const char *fmt,
                         const uint8_t *data, size_t len, int copies, int duplex,
                         int *ipp_status, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (ipp_status)
        *ipp_status = -1;
    if (!ip || !path || !fmt || !data || !len) {
        if (err && errsz)
            snprintf(err, errsz, "没有可发送的内容");
        return -1;
    }

    char uri[128];
    snprintf(uri, sizeof uri, "ipp://%s:%d%s", ip, kp_ipp_port(), path);

    http_t *http = kp_http_connect(ip, 8000);
    if (!http) {
        if (err && errsz)
            snprintf(err, errsz, "无法连接 631");
        return -1;
    }

    ipp_t *req = ippNewRequest(IPP_OP_PRINT_JOB);
    if (!req) {
        httpClose(http);
        if (err && errsz)
            snprintf(err, errsz, "内存不足");
        return -1;
    }
    ippSetVersion(req, 1, 1);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", NULL, uri);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name",
                 NULL, "mikuprint");
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "job-name", NULL, "mikuprint");
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_MIMETYPE, "document-format",
                 NULL, fmt);
    ippAddInteger(req, IPP_TAG_JOB, IPP_TAG_INTEGER, "copies",
                  copies > 0 ? copies : 1);
    ippAddString(req, IPP_TAG_JOB, IPP_TAG_KEYWORD, "sides", NULL,
                 duplex ? "two-sided-long-edge" : "one-sided");

    ipp_t *resp = NULL;
    http_status_t hs = HTTP_STATUS_ERROR;
    size_t total = ippLength(req) + len;

    for (int attempt = 0; attempt < 4 && !resp; attempt++) {
        hs = cupsSendRequest(http, req, path, total);
        if (getenv("KP_DEBUG"))
            fprintf(stderr, "[print] send hs=%d state=%d\n", (int)hs,
                    (int)ippGetState(req));
        if (hs == HTTP_STATUS_CONTINUE || hs == HTTP_STATUS_OK) {
            if (ippGetState(req) == IPP_STATE_DATA) {
                hs = cupsWriteRequestData(http, (const char *)data, len);
                if (getenv("KP_DEBUG"))
                    fprintf(stderr, "[print] write hs=%d\n", (int)hs);
                if (hs != HTTP_STATUS_CONTINUE)
                    break;
            }
            resp = cupsGetResponse(http, path);
            if (getenv("KP_DEBUG"))
                fprintf(stderr, "[print] resp=%p status=%d err=%s\n",
                        (void *)resp, (int)httpGetStatus(http),
                        cupsLastErrorString());
        }
        hs = httpGetStatus(http);
        if (resp)
            break;
        if (hs == HTTP_STATUS_UNAUTHORIZED && attempt < 2)
            continue;
        if (hs != HTTP_STATUS_ERROR && hs < HTTP_STATUS_BAD_REQUEST)
            continue;
        break;
    }
    ippDelete(req);

    if (!resp) {
        int hs2 = (int)httpGetStatus(http);
        httpClose(http);
        if (hs2 >= 400) {
            if (err && errsz)
                snprintf(err, errsz, "HTTP %d", hs2);
            /* Explicit HTTP 4xx rejection: caller may try the next format. */
            return -1;
        }
        if (ipp_status)
            *ipp_status = -2;
        if (err && errsz)
            snprintf(err, errsz, "631 已发出，没有回执");
        return -1;
    }

    ipp_status_t st = ippGetStatusCode(resp);
    ippDelete(resp);
    httpClose(http);

    if (st == IPP_STATUS_OK)
        return 0;
    if (ipp_status)
        *ipp_status = (int)st;
    if (err && errsz)
        snprintf(err, errsz, "IPP 状态 0x%04x", (unsigned)st);
    return -1;
}
