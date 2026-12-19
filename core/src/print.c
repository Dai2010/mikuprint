#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"
#include "urf.h"
#include "wprint_bridge.h"
#include "wprint_engine.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

/* 打印通道：IPP 631 交给内嵌 wprint/ipphelper 引擎；非 IPP（9100 / LPD）
 * 走纯函数规划层与 wprint 编码器 / URF / PCL5 编码器。 */

#define PWG_HS 1796

/* PWG 页头是网络序。 */
static void put_be32(uint8_t *p, uint32_t v);

/* RGBA -> 8 位灰度。URF 直接用它，保留抗锯齿；其余格式再抖成 1bpp。 */
static void rgba_to_gray(const uint8_t *rgba, int w, int h, uint8_t *gray)
{
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = rgba + i * 4;
        gray[i] = (uint8_t)((p[0] * 299 + p[1] * 587 + p[2] * 114) / 1000);
    }
}

/* Bayer 8x8 有序抖动：灰度 -> 1bpp，1 表示黑。 */
static void gray_to_1bpp(const uint8_t *gray, int w, int h, uint8_t *bits)
{
    static const int bay[8][8] = {
        { 0, 32,  8, 40,  2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26},
        {12, 44,  4, 36, 14, 46,  6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
        { 3, 35, 11, 43,  1, 33,  9, 41}, {51, 19, 59, 27, 49, 17, 57, 25},
        {15, 47,  7, 39, 13, 45,  5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}
    };
    int bpl = (w + 7) / 8;
    memset(bits, 0, (size_t)bpl * h);

    for (int y = 0; y < h; y++) {
        const uint8_t *row = gray + (size_t)y * w;
        uint8_t *out = bits + (size_t)y * bpl;
        for (int x = 0; x < w; x++) {
            int g = row[x];
            int t = (bay[y & 7][x & 7] * 255) / 64;
            if (g <= t)
                out[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        }
    }
}

static size_t pwg_packbits(const uint8_t *line, int bpl, uint8_t *out)
{
    size_t o = 0;
    int i = 0;
    while (i < bpl) {
        int run = 1;
        while (i + run < bpl && line[i + run] == line[i] && run < 128)
            run++;

        if (run >= 2) {
            out[o++] = (uint8_t)(run - 1);
            out[o++] = line[i];
            i += run;
            continue;
        }

        int start = i;
        int lit = 1;
        i++;
        while (i < bpl && lit < 128) {
            if (i + 1 < bpl && line[i] == line[i + 1])
                break;
            lit++;
            i++;
        }
        out[o++] = (uint8_t)(257 - lit);
        memcpy(out + o, line + start, (size_t)lit);
        o += (size_t)lit;
    }
    return o;
}

static size_t pwg_encode(const uint8_t *bits, int w, int h, int dpi, kp_buf_t *out)
{
    int bpl = (w + 7) / 8;

    kp_buf_add(out, "RaS2", 4);

    uint8_t *hdr = calloc(1, PWG_HS);
    if (!hdr)
        return 0;

    memcpy(hdr, "PwgRaster", 9);
    uint32_t pw = (uint32_t)((long)w * 72 / dpi);
    uint32_t ph_pt = (uint32_t)((long)h * 72 / dpi);
    put_be32(hdr + 276, (uint32_t)dpi);
    put_be32(hdr + 280, (uint32_t)dpi);
    put_be32(hdr + 292, (uint32_t)w);
    put_be32(hdr + 296, (uint32_t)h);
    put_be32(hdr + 340, 1);
    put_be32(hdr + 352, pw);
    put_be32(hdr + 356, ph_pt);
    put_be32(hdr + 372, (uint32_t)w);
    put_be32(hdr + 376, (uint32_t)h);
    put_be32(hdr + 384, 1);
    put_be32(hdr + 388, 1);
    put_be32(hdr + 392, (uint32_t)bpl);
    put_be32(hdr + 396, 0);
    put_be32(hdr + 400, 3);
    put_be32(hdr + 420, 1);
    put_be32(hdr + 464, 0);
    put_be32(hdr + 468, 0);
    put_be32(hdr + 472, pw * (uint32_t)dpi / 72);
    put_be32(hdr + 476, ph_pt * (uint32_t)dpi / 72);
    put_be32(hdr + 480, 0xffffff);

    kp_buf_add(out, hdr, PWG_HS);
    free(hdr);

    uint8_t *row = malloc((size_t)bpl);
    uint8_t *prev = malloc((size_t)bpl);
    uint8_t *packed = malloc((size_t)bpl * 2 + 8);
    if (!row || !prev || !packed) {
        free(row);
        free(prev);
        free(packed);
        return 0;
    }

    int prev_len = 0;
    int repeat = 0;
    for (int y = 0; y < h; y++) {
        memcpy(row, bits + (size_t)y * bpl, (size_t)bpl);

        if (prev_len && memcmp(row, prev, (size_t)bpl) == 0 && repeat < 255) {
            repeat++;
            continue;
        }
        if (prev_len) {
            uint8_t rc = (uint8_t)repeat;
            size_t n = pwg_packbits(prev, bpl, packed);
            kp_buf_add(out, &rc, 1);
            kp_buf_add(out, packed, n);
        }
        memcpy(prev, row, (size_t)bpl);
        prev_len = bpl;
        repeat = 0;
    }
    if (prev_len) {
        uint8_t rc = (uint8_t)repeat;
        size_t n = pwg_packbits(prev, bpl, packed);
        kp_buf_add(out, &rc, 1);
        kp_buf_add(out, packed, n);
    }

    free(row);
    free(prev);
    free(packed);
    return out->len;
}

static int urf_encode_pages(const uint8_t *const *pages, int page_count,
                            int w, int h, int dpi, int copies, int duplex,
                            int color, kp_buf_t *out)
{
    if (!pages || page_count <= 0)
        return -1;
    int ncopies = copies > 0 ? copies : 1;
    uint32_t total = (uint32_t)(page_count * ncopies);
    int first = 1;
    for (int c = 0; c < ncopies; c++) {
        for (int p = 0; p < page_count; p++) {
            kp_buf_t one = {0};
            if (kp_urf_encode_rgba_ex(pages[p], w, h, dpi, color, duplex,
                                      &one) != 0 || one.len <= 12) {
                kp_buf_free(&one);
                return -1;
            }
            if (first) {
                kp_buf_add(out, one.p, one.len);
                first = 0;
            } else {
                /* 跳过后续单页的 12 字节 UNIRAST 文件头，只追加页头和位图。 */
                kp_buf_add(out, one.p + 12, one.len - 12);
            }
            kp_buf_free(&one);
        }
    }
    if (out->len >= 12)
        put_be32((uint8_t *)out->p + 8, total);
    return out->len > 12 ? 0 : -1;
}

static int raw_send(const char *ip, const char *lang,
                    const uint8_t *data, size_t n, int timeout_ms)
{
    int fd = kp_tcp_connect(ip, kp_raw_port(), timeout_ms);
    if (fd < 0)
        return -1;

    char hdr[96];
    int hn = snprintf(hdr, sizeof hdr, "\x1b%%-12345X@PJL ENTER LANGUAGE=%s\r\n", lang);

    int rc = 0;
    if (kp_tcp_send_all(fd, hdr, (size_t)hn) != 0 ||
        kp_tcp_send_all(fd, data, n) != 0 ||
        kp_tcp_send_all(fd, "\x1b%-12345X", 9) != 0)
        rc = -2;

    if (kp_log_active()) {
        kp_log_line("9100 %s %zu bytes -> %s", lang, n, rc == 0 ? "sent" : "failed");
        kp_log_blob("  >", data, n);
    }

    shutdown(fd, SHUT_WR);
    close(fd);
    return rc;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

int kp_raw9100_send_file(const char *ip, const char *lang,
                         const uint8_t *data, size_t len)
{
    return raw_send(ip, lang, data, len, 8000);
}

int kp_pwg_dump(const char *path, const uint8_t *rgba, int width, int height, int dpi)
{
    if (!path || !rgba || width <= 0 || height <= 0)
        return -1;

    int bpl = (width + 7) / 8;
    uint8_t *bits = calloc(1, (size_t)bpl * height);
    uint8_t *gray = malloc((size_t)width * height);
    if (!bits || !gray) {
        free(bits);
        free(gray);
        return -1;
    }
    rgba_to_gray(rgba, width, height, gray);
    gray_to_1bpp(gray, width, height, bits);
    free(gray);

    kp_buf_t out = {0};
    size_t n = pwg_encode(bits, width, height, dpi, &out);
    free(bits);
    if (!n) {
        kp_buf_free(&out);
        return -1;
    }

    FILE *f = fopen(path, "wb");
    if (!f) {
        kp_buf_free(&out);
        return -1;
    }
    size_t w = fwrite(out.p, 1, out.len, f);
    fclose(f);
    kp_buf_free(&out);
    return w == n ? 0 : -1;
}

int kp_urf_dump(const char *path, const uint8_t *rgba, int width, int height,
                int dpi, int color)
{
    if (!path || !rgba || width <= 0 || height <= 0)
        return -1;

    kp_buf_t out = {0};
    if (kp_urf_encode_rgba(rgba, width, height, dpi, color, &out) != 0 ||
        out.len == 0) {
        kp_buf_free(&out);
        return -1;
    }

    FILE *f = fopen(path, "wb");
    if (!f) {
        kp_buf_free(&out);
        return -1;
    }
    size_t expect = out.len;
    size_t wrote = fwrite(out.p, 1, expect, f);
    fclose(f);
    kp_buf_free(&out);
    return wrote == expect ? 0 : -1;
}

/* ---------- 兼容封装与规划接线 ---------- */

static const char *raw_pjl_lang(uint32_t fmt)
{
    switch (fmt) {
    case KP_FMT_PCL5: return "PCL";
    case KP_FMT_PCL6: return "PCLXL";
    case KP_FMT_PS:   return "POSTSCRIPT";
    case KP_FMT_PDF:  return "PDF";
    case KP_FMT_PWG:  return "PWG";
    case KP_FMT_URF:  return "URF";
    default:          return NULL;
    }
}

static struct {
    char     ip[46];
    char     uuid[64];
    uint32_t fmt;
} g_learned[8];

static uint32_t learned_get(const char *ip, const char *uuid)
{
    for (size_t i = 0; i < sizeof g_learned / sizeof g_learned[0]; i++) {
        if (g_learned[i].fmt == 0)
            continue;
        if ((g_learned[i].ip[0] && !strcmp(g_learned[i].ip, ip)) ||
            (uuid && uuid[0] && g_learned[i].uuid[0] &&
             !strcasecmp(g_learned[i].uuid, uuid)))
            return g_learned[i].fmt;
    }
    return 0;
}

static void learned_set(const char *ip, const char *uuid, uint32_t fmt)
{
    size_t slot = 0;
    for (size_t i = 0; i < sizeof g_learned / sizeof g_learned[0]; i++) {
        if (!g_learned[i].fmt || !strcmp(g_learned[i].ip, ip)) {
            slot = i;
            break;
        }
    }
    snprintf(g_learned[slot].ip, sizeof g_learned[slot].ip, "%s", ip);
    snprintf(g_learned[slot].uuid, sizeof g_learned[slot].uuid, "%s",
             uuid ? uuid : "");
    g_learned[slot].fmt = fmt;
}

static int write_file_temp(const uint8_t *data, size_t len, char *path, size_t n)
{
    const char *td = getenv("TMPDIR");
    if (!td || !*td)
        td = "/tmp";
    snprintf(path, n, "%s/kpf-XXXXXX", td);
    int fd = mkstemp(path);
    if (fd < 0)
        return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w <= 0) {
            close(fd);
            unlink(path);
            path[0] = '\0';
            return -1;
        }
        off += (size_t)w;
    }
    close(fd);
    return 0;
}

static int write_ppm_temp(const uint8_t *rgba, int w, int h, int dpi,
                          char *path, size_t n)
{
    const char *td = getenv("TMPDIR");
    if (!td || !*td)
        td = "/tmp";
    snprintf(path, n, "%s/kpp-XXXXXX", td);
    int fd = mkstemp(path);
    if (fd < 0)
        return -1;
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        unlink(path);
        path[0] = '\0';
        return -1;
    }
    int ok = fprintf(f, "P6\n%d\n%d %d\n255\n", dpi, w, h) > 0;
    if (ok) {
        size_t row = (size_t)w * 3;
        uint8_t *buf = malloc(row);
        if (!buf) {
            ok = 0;
        } else {
            for (int y = 0; y < h && ok; y++) {
                const uint8_t *src = rgba + (size_t)y * w * 4;
                for (int x = 0; x < w; x++) {
                    buf[x * 3 + 0] = src[x * 4 + 0];
                    buf[x * 3 + 1] = src[x * 4 + 1];
                    buf[x * 3 + 2] = src[x * 4 + 2];
                }
                if (fwrite(buf, 1, row, f) != row)
                    ok = 0;
            }
            free(buf);
        }
    }
    fclose(f);
    if (!ok) {
        unlink(path);
        path[0] = '\0';
        return -1;
    }
    return 0;
}

static void resolve_caps(const char *ip, uint32_t formats,
                         kp_device_profile_t *prof, printer_capabilities_t *caps)
{
    int have = kp_cap_cache_get(ip, prof);
    if (!have) {
        memset(prof, 0, sizeof *prof);
        snprintf(prof->ip, sizeof prof->ip, "%s", ip);
    }
    if (formats)
        prof->supported_formats = formats;
    kp_cap_derive_flags(prof);

    if (!kp_wprint_caps_load(ip, caps)) {
        kp_wprint_caps_from_profile(prof, caps);
    } else if (formats) {
        caps->canPrintPDF &= (formats & KP_FMT_PDF) != 0;
        caps->canPrintPCLm &= (formats & KP_FMT_PCLM) != 0;
        caps->canPrintPWG &= (formats & KP_FMT_PWG) != 0;
        caps->canPrintURF &= (formats & KP_FMT_URF) != 0;
        caps->canPrintPCL5 &= (formats & KP_FMT_PCL5) != 0;
        caps->canPrintPCL6 &= (formats & KP_FMT_PCL6) != 0;
        caps->canPrintPostScript &= (formats & KP_FMT_PS) != 0;
    }
    if (prof->ipp_path[0])
        snprintf(caps->httpResource, sizeof caps->httpResource, "%s", prof->ipp_path);
    if (!caps->httpResource[0])
        snprintf(caps->httpResource, sizeof caps->httpResource, "/ipp/print");
}

static int ipp_print_pages_once(const char *ip, const printer_capabilities_t *caps,
                                const char *mime, const char *const *paths,
                                int count, int pdf_dir_mode,
                                int w, int h, int dpi, int duplex, int color,
                                const char *media, int scale_mode, int borderless,
                                int *ipp_st, int *http_st, char *err, size_t errsz)
{
    int rc = kp_wprint_print_files(ip, caps, mime, paths, count, pdf_dir_mode,
                                   w, h, dpi, duplex, color,
                                   media, scale_mode, borderless,
                                   ipp_st, http_st, err, errsz);
    if (rc != 0 && ipp_st && *ipp_st == 0x0507) {
        sleep(2);
        rc = kp_wprint_print_files(ip, caps, mime, paths, count, pdf_dir_mode,
                                   w, h, dpi, duplex, color,
                                   media, scale_mode, borderless,
                                   ipp_st, http_st, err, errsz);
    }
    return rc;
}

static int ipp_print_once(const char *ip, const printer_capabilities_t *caps,
                          const char *mime, const char *path, int pdf_dir_mode,
                          int w, int h, int dpi, int duplex, int color,
                          const char *media, int scale_mode, int borderless,
                          int *ipp_st, int *http_st, char *err, size_t errsz)
{
    return ipp_print_pages_once(ip, caps, mime, &path, 1, pdf_dir_mode,
                                w, h, dpi, duplex, color,
                                media, scale_mode, borderless,
                                ipp_st, http_st, err, errsz);
}

static int ipp_can_raster(const printer_capabilities_t *caps)
{
    return caps->canPrintPCLm || caps->canPrintPWG || caps->canPrintURF;
}

static uint32_t ipp_pick_next_raster(const printer_capabilities_t *caps)
{
    if (caps->canPrintPCLm) return KP_FMT_PCLM;
    if (caps->canPrintPWG)  return KP_FMT_PWG;
    if (caps->canPrintURF)  return KP_FMT_URF;
    return 0;
}

static void ipp_clear_format(printer_capabilities_t *caps, uint32_t fmt)
{
    if (fmt == KP_FMT_PCLM) caps->canPrintPCLm = 0;
    else if (fmt == KP_FMT_PWG) caps->canPrintPWG = 0;
    else if (fmt == KP_FMT_URF) caps->canPrintURF = 0;
    else if (fmt == KP_FMT_PDF) caps->canPrintPDF = 0;
}

static void ipp_apply_quirks(printer_capabilities_t *caps, uint32_t rejected)
{
    if (!rejected) return;
    if (rejected & KP_FMT_PCLM) caps->canPrintPCLm = 0;
    if (rejected & KP_FMT_PWG)  caps->canPrintPWG = 0;
    if (rejected & KP_FMT_URF)  caps->canPrintURF = 0;
    if (rejected & KP_FMT_PDF)  caps->canPrintPDF = 0;
}

int kp_print_document_ex(const char *ip, const char *mime,
                         const uint8_t *data, size_t len,
                         int copies, int duplex,
                         const char *media, int scale_mode, int borderless,
                         char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (!ip || !data || !len) {
        if (err && errsz)
            snprintf(err, errsz, "没有可发送的内容");
        return -1;
    }
    if (copies <= 0)
        copies = 1;
    if (mime && *mime && strcasecmp(mime, "application/pdf")) {
        if (err && errsz) snprintf(err, errsz, "直通仅支持 PDF");
        return -1;
    }
    if (kp_ipp_circuit_open(ip)) {
        if (err && errsz)
            snprintf(err, errsz, "无法连接 631（IP 服务暂不可用）");
        return KP_PRINT_CAN_FALLBACK;
    }

    char tmp[256] = "";
    if (write_file_temp(data, len, tmp, sizeof tmp) != 0) {
        if (err && errsz)
            snprintf(err, errsz, "临时文件创建失败");
        return -1;
    }

    kp_device_profile_t prof;
    printer_capabilities_t caps;
    resolve_caps(ip, 0, &prof, &caps);
    if (!caps.canPrintPDF && !caps.canPrintPCLm && !caps.canPrintPWG &&
        !caps.canPrintURF && !caps.canPrintPCL5 && !caps.canPrintPCL6 &&
        !caps.canPrintPostScript) {
        caps.canPrintPDF = 1;
    }
    if (!caps.canPrintPDF) {
        unlink(tmp);
        if (err && errsz) snprintf(err, errsz, "IPP 不支持 PDF 直通");
        return KP_PRINT_CAN_FALLBACK;
    }

    int rc = -1;
    for (int c = 0; c < copies; c++) {
        int st = -1, http_st = -1;
        rc = ipp_print_once(ip, &caps, "application/pdf", tmp, 1, 0, 0, 0, duplex, 1,
                            media, scale_mode, borderless,
                            &st, &http_st, err, errsz);
        if (rc != 0) {
            if (c > 0) {
                if (err && errsz) snprintf(err, errsz, "已提交 %d 份，请检查队列", c);
                rc = -1;
            }
            break;
        }
    }
    unlink(tmp);
    return rc;
}

int kp_print_document(const char *ip, const char *mime,
                      const uint8_t *data, size_t len,
                      int copies, int duplex, char *err, size_t errsz)
{
    return kp_print_document_ex(ip, mime, data, len, copies, duplex,
                                NULL, KP_SCALE_FIT, 0, err, errsz);
}

int kp_print_pages_ex(const char *ip, uint8_t protocol, uint32_t formats,
                      const uint8_t *const *pages, int page_count,
                      int width, int height, int dpi,
                      int copies, int duplex, int color,
                      const char *media, int scale_mode, int borderless,
                      char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (!ip || !pages || page_count <= 0 || width <= 0 || height <= 0) {
        if (err && errsz) snprintf(err, errsz, "参数无效");
        return -1;
    }
    for (int p = 0; p < page_count; p++) {
        if (!pages[p]) {
            if (err && errsz) snprintf(err, errsz, "参数无效");
            return -1;
        }
    }
    if (dpi <= 0) dpi = 600;
    if (copies <= 0) copies = 1;

    kp_device_profile_t prof;
    printer_capabilities_t caps;
    resolve_caps(ip, formats, &prof, &caps);

    char last[192] = "设备未声明可用格式";
    if ((protocol & KP_PORT_IPP_631) && kp_ipp_circuit_open(ip))
        snprintf(last, sizeof last, "631 暂不可用");
    if (err && errsz)
        snprintf(err, errsz, "%s", last);

    /* IPP 631：wprint/ipphelper 多页任务流程（含同通道格式回退 + PDF-only 打包兜底）。 */
    if ((protocol & KP_PORT_IPP_631) && !kp_ipp_circuit_open(ip)) {
        printer_capabilities_t try_caps = caps;
        ipp_apply_quirks(&try_caps, kp_quirk_rejected_mask(ip, prof.uuid));

        int ipp_done = 0;
        int ipp_fatal = 0;
        char e[192] = "";

        if (ipp_can_raster(&try_caps)) {
            char (*ppms)[256] = calloc((size_t)page_count, sizeof(*ppms));
            const char **path_ptrs = calloc((size_t)page_count, sizeof(*path_ptrs));
            if (!ppms || !path_ptrs) {
                free(ppms);
                free(path_ptrs);
                if (err && errsz) snprintf(err, errsz, "内存不足");
                return -1;
            }
            int wrote = 0;
            for (int p = 0; p < page_count; p++) {
                if (write_ppm_temp(pages[p], width, height, dpi,
                                   ppms[p], sizeof(ppms[p])) != 0)
                    break;
                path_ptrs[p] = ppms[p];
                wrote++;
            }
            if (wrote != page_count) {
                for (int p = 0; p < wrote; p++)
                    unlink(ppms[p]);
                free(ppms);
                free(path_ptrs);
                if (err && errsz)
                    snprintf(err, errsz, "临时文件创建失败");
                return -1;
            }

            while (ipp_can_raster(&try_caps)) {
                uint32_t tried_fmt = ipp_pick_next_raster(&try_caps);
                int st = -1, http_st = -1;
                int rc = -1;
                int sent = 0;
                e[0] = '\0';
                for (; sent < copies; sent++) {
                    rc = ipp_print_pages_once(ip, &try_caps, "image/x-mikuprint-pixmap",
                                              path_ptrs, page_count, 0,
                                              width, height, dpi, duplex, color,
                                              media, scale_mode, borderless,
                                              &st, &http_st, e, sizeof e);
                    if (rc != 0)
                        break;
                }
                if (rc == 0) {
                    ipp_done = 1;
                    break;
                }
                if (sent) {
                    snprintf(e, sizeof e, "已提交 %d 份，请检查队列", sent);
                    ipp_fatal = 1;
                    break;
                }
                if (rc == KP_PRINT_CAN_FALLBACK && (st == 0x040A || st == 0x0411) && tried_fmt) {
                    kp_quirk_reject_format(ip, prof.uuid, tried_fmt);
                    ipp_clear_format(&try_caps, tried_fmt);
                    continue;
                }
                if (rc != KP_PRINT_CAN_FALLBACK) {
                    ipp_fatal = 1;
                }
                break;
            }

            for (int p = 0; p < page_count; p++)
                unlink(ppms[p]);
            free(ppms);
            free(path_ptrs);
        }

        if (ipp_done)
            return 0;

        /* PDF-only IPP（或光栅格式均被拒收且支持 PDF）：用 MuPDF 合成多页 PDF 交给 wprint plugin_pdf。 */
        if (!ipp_fatal && try_caps.canPrintPDF && !kp_ipp_circuit_open(ip)) {
            const char *td = getenv("TMPDIR");
            if (!td || !*td) td = "/tmp";
            char pdf_tmp[256];
            snprintf(pdf_tmp, sizeof pdf_tmp, "%s/kppdf-XXXXXX", td);
            int fd = mkstemp(pdf_tmp);
            if (fd >= 0) {
                close(fd);
                char perr[192] = "";
                if (kp_docprep_pages_to_pdf(pages, page_count, width, height, dpi,
                                            color, media, pdf_tmp, perr, sizeof perr) == 0) {
                    printer_capabilities_t pdf_caps = try_caps;
                    pdf_caps.canPrintPCLm = 0;
                    pdf_caps.canPrintPWG = 0;
                    pdf_caps.canPrintURF = 0;
                    pdf_caps.canPrintPDF = 1;
                    int st = -1, http_st = -1;
                    int rc = -1;
                    int sent = 0;
                    e[0] = '\0';
                    for (; sent < copies; sent++) {
                        rc = ipp_print_once(ip, &pdf_caps, "application/pdf", pdf_tmp, 1,
                                            0, 0, 0, duplex, color,
                                            media, scale_mode, borderless,
                                            &st, &http_st, e, sizeof e);
                        if (rc != 0)
                            break;
                    }
                    unlink(pdf_tmp);
                    if (rc == 0)
                        return 0;
                    if (sent) {
                        snprintf(e, sizeof e, "已提交 %d 份，请检查队列", sent);
                        ipp_fatal = 1;
                    } else if (rc == KP_PRINT_CAN_FALLBACK && (st == 0x040A || st == 0x0411)) {
                        kp_quirk_reject_format(ip, prof.uuid, KP_FMT_PDF);
                    } else if (rc != KP_PRINT_CAN_FALLBACK) {
                        ipp_fatal = 1;
                    }
                } else {
                    unlink(pdf_tmp);
                    snprintf(e, sizeof e, "%s", perr[0] ? perr : "PDF 打包失败");
                }
            }
        }

        int can_fallback = !ipp_fatal &&
                           (protocol & (KP_PORT_RAW_9100 | KP_PORT_LPD_515));
        if (!can_fallback) {
            if (err && errsz)
                snprintf(err, errsz, "%s", e[0] ? e : last);
            return -1;
        }
        if (e[0])
            snprintf(last, sizeof last, "%s", e);
    }

    if (!(protocol & (KP_PORT_RAW_9100 | KP_PORT_LPD_515))) {
        if (err && errsz)
            snprintf(err, errsz, "%s", last);
        return -1;
    }

    kp_print_plan_t plan;
    kp_plan_print(&prof, protocol, formats, learned_get(ip, prof.uuid), &plan);
    if (plan.count == 0) {
        if (err && errsz)
            snprintf(err, errsz, "%s", plan.error);
        return -1;
    }

    int rc = -1;
    for (int i = 0; i < plan.count; i++) {
        kp_print_candidate_t *c = &plan.items[i];
        int is_lpd = c->transport == KP_TRANSPORT_LPD;
        if (c->transport != KP_TRANSPORT_RAW && !is_lpd)
            continue;

        const char *lang = raw_pjl_lang(c->format);
        if (!is_lpd && !lang) {
            snprintf(last, sizeof last, "%s 编码尚未实现",
                     kp_format_name(c->format));
            continue;
        }

        kp_buf_t doc = {0};
        int built = 0;
        if (c->format == KP_FMT_PWG) {
            built = kp_wprint_encode_pages(KP_FMT_PWG, pages, page_count,
                                           width, height, dpi, copies, duplex,
                                           color, media, &doc) == 0 &&
                    doc.len > 0;
        } else if (c->format == KP_FMT_URF) {
            built = urf_encode_pages(pages, page_count, width, height, dpi,
                                     copies, duplex, color, &doc) == 0 &&
                    doc.len > 0;
        } else if (c->format == KP_FMT_PCL5) {
            built = kp_encode_pcl_mupdf(pages, page_count, width, height, dpi,
                                        copies, duplex, color, media, &doc) == 0 &&
                    doc.len > 0;
        } else if (c->format == KP_FMT_PS) {
            built = kp_encode_ps_mupdf(pages, page_count, width, height, dpi,
                                       copies, color, &doc) == 0 &&
                    doc.len > 0;
        } else if (c->format == KP_FMT_PDF) {
            char perr[128] = "";
            built = kp_docprep_pages_to_pdf_buf(pages, page_count, width, height, dpi,
                                                color, media, &doc, perr, sizeof perr) == 0 &&
                    doc.len > 0;
        }
        if (!built) {
            snprintf(last, sizeof last, "%s 编码尚未实现",
                     kp_format_name(c->format));
            kp_buf_free(&doc);
            continue;
        }

        int r;
        if (is_lpd) {
            char lerr[128] = "";
            kp_log_line("LPD %s %zu bytes", prof.lpd_queue, doc.len);
            r = kp_lpd_send_file(ip, prof.lpd_queue,
                                 (const uint8_t *)doc.p, doc.len, 8000,
                                 lerr, sizeof lerr);
            kp_buf_free(&doc);
            if (r == 0) {
                learned_set(ip, prof.uuid, c->format);
                rc = 0;
                break;
            }
            if (r == -2) {
                snprintf(last, sizeof last, "%s：LPD 已发出，没有回执",
                         kp_format_name(c->format));
                break;
            }
            snprintf(last, sizeof last, "%s：%s", kp_format_name(c->format),
                     lerr[0] ? lerr : "LPD 515 连不上");
            continue;
        }

        r = raw_send(ip, lang, (const uint8_t *)doc.p, doc.len, 8000);
        kp_buf_free(&doc);
        if (r == 0) {
            learned_set(ip, prof.uuid, c->format);
            rc = 0;
            break;
        }
        if (r == -2) {
            snprintf(last, sizeof last, "%s：9100 已发出，没有回执",
                     kp_format_name(c->format));
            break;
        }
        snprintf(last, sizeof last, "%s：9100 连不上",
                 kp_format_name(c->format));
    }

    if (rc != 0 && err && errsz)
        snprintf(err, errsz, "%s", last);
    return rc;
}

int kp_print_rgba_ex(const char *ip, uint8_t protocol, uint32_t formats,
                     const uint8_t *rgba, int width, int height, int dpi,
                     int copies, int duplex, int color,
                     const char *media, int scale_mode, int borderless,
                     char *err, size_t errsz)
{
    const uint8_t *one[1] = { rgba };
    return kp_print_pages_ex(ip, protocol, formats, one, 1,
                             width, height, dpi, copies, duplex, color,
                             media, scale_mode, borderless, err, errsz);
}

int kp_print_rgba(const char *ip, uint8_t protocol, uint32_t formats,
                  const uint8_t *rgba, int width, int height, int dpi,
                  int copies, int duplex, int color, char *err, size_t errsz)
{
    return kp_print_rgba_ex(ip, protocol, formats, rgba, width, height, dpi,
                            copies, duplex, color, NULL, KP_SCALE_FIT, 0,
                            err, errsz);
}
