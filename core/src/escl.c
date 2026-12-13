#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* eSCL / AirScan 取图。
 * 能力与页面参数全部来自设备自述的 ScannerCapabilities，
 * 不按型号写死平板尺寸或色彩模式。 */

#define KP_ESCL_STATUS  "/eSCL/ScannerStatus"
#define KP_ESCL_CAPS    "/eSCL/ScannerCapabilities"
#define KP_ESCL_JOBS    "/eSCL/ScanJobs"
#define KP_SCAN_WAIT_MS 60000

/* 同一标签可能出现多次（平板与送稿器的 MaxWidth 不同），取最大值当默认扫描区。 */
static int tag_int_max(const char *xml, const char *open)
{
    int best = 0;
    const char *p = xml;
    while ((p = strcasestr(p, open)) != NULL) {
        p += strlen(open);
        int v = atoi(p);
        if (v > best)
            best = v;
    }
    return best;
}

static void add_resolution(kp_scanner_caps_t *c, int dpi)
{
    if (dpi < 50 || dpi > 4800)
        return;
    for (int i = 0; i < c->resolution_count; i++)
        if (c->resolutions[i] == dpi)
            return;
    if (c->resolution_count >= 8)
        return;
    /* 保持升序 */
    int i = c->resolution_count;
    while (i > 0 && c->resolutions[i - 1] > dpi) {
        c->resolutions[i] = c->resolutions[i - 1];
        i--;
    }
    c->resolutions[i] = (uint16_t)dpi;
    c->resolution_count++;
}

int kp_scanner_capabilities(const char *ip, int timeout_ms, kp_scanner_caps_t *out)
{
    if (!ip || !out)
        return -1;
    memset(out, 0, sizeof *out);
    if (timeout_ms <= 0)
        timeout_ms = 3000;

    int status = 0;
    kp_buf_t body = {0};
    if (kp_http_get(ip, 80, KP_ESCL_CAPS, timeout_ms, &status, &body) != 0 ||
        status != 200 || !body.p) {
        kp_buf_free(&body);
        return -1;
    }

    const char *x = body.p;

    out->has_platen = strcasestr(x, "PlatenInputCaps") != NULL ||
                      strcasestr(x, "<scan:Platen>") != NULL;
    if (strcasestr(x, "AdfDuplexInputCaps") != NULL) {
        out->has_adf_duplex = 1;
        out->has_adf_simplex = 1;
    } else if (strcasestr(x, "AdfSimplexInputCaps") != NULL ||
               strcasestr(x, "<scan:Adf>") != NULL) {
        out->has_adf_simplex = 1;
    }

    out->has_rgb = strcasestr(x, "RGB24") != NULL;
    out->has_gray = strcasestr(x, "Grayscale8") != NULL;
    out->has_bw = strcasestr(x, "BlackAndWhite1") != NULL;

    out->max_width = (int32_t)tag_int_max(x, "<scan:MaxWidth>");
    out->max_height = (int32_t)tag_int_max(x, "<scan:MaxHeight>");
    if (out->max_width <= 0)
        out->max_width = 2480;  /* A4 兜底，单位 1/300 英寸 */
    if (out->max_height <= 0)
        out->max_height = 3508;

    const char *p = x;
    while ((p = strcasestr(p, "<scan:XResolution>")) != NULL) {
        p += strlen("<scan:XResolution>");
        add_resolution(out, atoi(p));
    }
    if (!out->resolution_count) {
        add_resolution(out, 150);
        add_resolution(out, 300);
    }

    kp_buf_free(&body);
    return 0;
}

/* Location: http://ip:80/eSCL/ScanJobs/<id> -> /eSCL/ScanJobs/<id> */
static int parse_location(const char *headers, char *out, size_t n)
{
    const char *p = strcasestr(headers, "\nlocation:");
    if (!p)
        return -1;
    p += strlen("\nlocation:");
    while (*p == ' ' || *p == '\t')
        p++;
    const char *e = p;
    while (*e && *e != '\r' && *e != '\n')
        e++;

    const char *scheme = strstr(p, "://");
    if (scheme && scheme < e) {
        const char *q = memchr(scheme + 3, '/', (size_t)(e - (scheme + 3)));
        if (q)
            p = q;
    }
    size_t l = (size_t)(e - p);
    if (l == 0 || l >= n)
        return -1;
    memcpy(out, p, l);
    out[l] = '\0';
    return 0;
}

int kp_scan_begin(const char *ip, uint8_t source, uint8_t color, int dpi,
                  int width_300, int height_300,
                  char *job_path, size_t job_sz, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (job_path && job_sz)
        job_path[0] = '\0';
    if (!ip || !*ip)
        return -1;
    if (dpi <= 0)
        dpi = 300;
    if (width_300 <= 0)
        width_300 = 2480;
    if (height_300 <= 0)
        height_300 = 3508;

    const char *src = (source == KP_SRC_PLATEN) ? "Platen" : "Feeder";
    const char *cmode = "RGB24";
    if (color == KP_SCANCOLOR_GRAY)
        cmode = "Grayscale8";
    else if (color == KP_SCANCOLOR_BW)
        cmode = "BlackAndWhite1";

    char xml[2048];
    int n = snprintf(xml, sizeof xml,
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<scan:ScanSettings xmlns:scan=\"http://schemas.hp.com/imaging/escl/2011/05/03\""
        " xmlns:pwg=\"http://www.pwg.org/schemas/2010/12/sm\""
        " xmlns:escl=\"http://schemas.hp.com/imaging/escl/2011/05/03\">\n"
        "<pwg:Version>2.6</pwg:Version>\n"
        "<scan:Intent>Document</scan:Intent>\n"
        "<pwg:ScanRegions><pwg:ScanRegion>\n"
        "<pwg:ContentRegionUnits>escl:ThreeHundredthsOfInches</pwg:ContentRegionUnits>\n"
        "<pwg:XOffset>0</pwg:XOffset><pwg:YOffset>0</pwg:YOffset>\n"
        "<pwg:Width>%d</pwg:Width><pwg:Height>%d</pwg:Height>\n"
        "</pwg:ScanRegion></pwg:ScanRegions>\n"
        "<pwg:InputSource>%s</pwg:InputSource>\n"
        "%s"
        "<scan:DocumentFormatExt>image/jpeg</scan:DocumentFormatExt>\n"
        "<scan:XResolution>%d</scan:XResolution>\n"
        "<scan:YResolution>%d</scan:YResolution>\n"
        "<scan:ColorMode>%s</scan:ColorMode>\n"
        "<scan:CompressionFactor>30</scan:CompressionFactor>\n"
        "</scan:ScanSettings>\n",
        width_300, height_300, src,
        (source == KP_SRC_ADF_DUPLEX) ? "<scan:Duplex>true</scan:Duplex>\n"
                                      : "<scan:Duplex>false</scan:Duplex>\n",
        dpi, dpi, cmode);
    if (n <= 0 || (size_t)n >= sizeof xml) {
        if (err && errsz)
            snprintf(err, errsz, "扫描参数过长");
        return -1;
    }

    int status = 0;
    kp_buf_t headers = {0};
    kp_buf_t body = {0};
    int rc = kp_http_request(ip, 80, "POST", KP_ESCL_JOBS, "text/xml",
                             xml, (size_t)n, 8000, &status, &headers, &body);
    if (rc != 0) {
        if (err && errsz)
            snprintf(err, errsz, "连不上扫描仪，可能只开放了 https");
        kp_buf_free(&headers);
        kp_buf_free(&body);
        return -1;
    }

    int ok = 0;
    if (status == 201 || status == 200) {
        ok = headers.p && parse_location(headers.p, job_path, job_sz) == 0;
        if (!ok && err && errsz)
            snprintf(err, errsz, "扫描仪没有返回作业地址");
    } else if (status == 409 || status == 503) {
        if (err && errsz)
            snprintf(err, errsz, "扫描仪忙，请稍后再试");
    } else if (status == 401 || status == 403) {
        if (err && errsz)
            snprintf(err, errsz, "扫描仪要求认证");
    } else {
        if (err && errsz)
            snprintf(err, errsz, "开始扫描失败（HTTP %d）", status);
    }

    kp_buf_free(&headers);
    kp_buf_free(&body);
    return ok ? 0 : -1;
}

static const char *ext_of(const unsigned char *d, size_t n)
{
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
        return "jpg";
    if (n >= 4 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G')
        return "png";
    if (n >= 4 && d[0] == '%' && d[1] == 'P' && d[2] == 'D' && d[3] == 'F')
        return "pdf";
    if (n >= 4 && ((d[0] == 'I' && d[1] == 'I' && d[2] == 0x2A) ||
                   (d[0] == 'M' && d[1] == 'M' && d[2] == 0x00)))
        return "tif";
    return "bin";
}

static int save_page(const char *dir, int index, const void *data, size_t n,
                     char *saved, size_t saved_sz)
{
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
        return -1;

    const char *ext = ext_of(data, n);
    snprintf(saved, saved_sz, "%s/page-%02d.%s", dir, index, ext);

    FILE *f = fopen(saved, "wb");
    if (!f)
        return -1;
    size_t w = fwrite(data, 1, n, f);
    fclose(f);
    if (w != n) {
        unlink(saved);
        return -1;
    }
    return 0;
}

int kp_scan_next(const char *ip, const char *job_path, const char *dir,
                 int index, char *saved, size_t saved_sz,
                 char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (saved && saved_sz)
        saved[0] = '\0';
    if (!ip || !job_path || !*job_path || !dir)
        return -1;

    char path[512];
    int n = snprintf(path, sizeof path, "%s/NextDocument", job_path);
    if (n <= 0 || (size_t)n >= sizeof path)
        return -1;

    /* 设备预热时会回 503，等一会儿再试，总预算 30 秒。 */
    int status = 0;
    kp_buf_t body = {0};
    int rc = -1;

    for (int attempt = 0; attempt < 30; attempt++) {
        kp_buf_free(&body);
        kp_buf_t fresh = {0};
        body = fresh;
        rc = kp_http_get(ip, 80, path, KP_SCAN_WAIT_MS, &status, &body);
        if (rc != 0) {
            if (err && errsz)
                snprintf(err, errsz, "读取扫描页失败");
            kp_buf_free(&body);
            return -1;
        }
        if (status != 503)
            break;
        sleep(1);
    }

    int result = -1;
    if (status == 200 && body.p && body.len > 0) {
        if (save_page(dir, index, body.p, body.len, saved, saved_sz) == 0) {
            result = 1;
        } else if (err && errsz) {
            snprintf(err, errsz, "写入扫描文件失败");
        }
    } else if (status == 404 || status == 410) {
        result = 0;   /* 没有更多页了 */
    } else if (status == 503) {
        if (err && errsz)
            snprintf(err, errsz, "扫描超时，请检查送稿器");
    } else if (err && errsz) {
        snprintf(err, errsz, "扫描失败（HTTP %d）", status);
    }

    kp_buf_free(&body);
    return result;
}
