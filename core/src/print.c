#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"
#include "urf.h"
#include "wprint_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* 打印通道：把 1bpp 位图封装成设备自述支持的光栅格式再送出去。
 * 选格式只看 formats（来自 IPP document-format-supported / 1284 CMD: / pdl=），
 * 不看型号。 */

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
            /* 用 <= 而不是 <：bay[0][0]=0 时阈值为 0，纯黑会被判成白点，
             * 黑色块里就会出现均匀白麻点。 */
            if (g <= t)
                out[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        }
    }
}

/* 一行的 modified PackBits（CUPS 写法）：0x00–0x7F 重复下一字节 N+1 次，
 * 0x81–0xFF 原样 N 字节。返回写入长度；out 至少 bpl*2+2 字节。 */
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
            /* 遇到两个相同字节就收尾，交给重复段去写 */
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

/* PWG Raster 按 CUPS 的实际输出写：文件头 4 字节同步字，每页再来 1796 字节
 * 的 cups_page_header2_t（网络序，首字段 MediaClass = "PwgRaster"），
 * 之后每行是「重复行数 − 1」再跟 PackBits 数据。
 * 字段位置由 cups_page_header2_t 的布局决定：宽度 372、高度 376、
 * 每色位数 384、每像位数 388、每行字节 392、色彩序 396、色彩空间 400。 */
static size_t pwg_encode(const uint8_t *bits, int w, int h, int dpi, kp_buf_t *out)
{
    int bpl = (w + 7) / 8;

    kp_buf_add(out, "RaS2", 4);

    uint8_t *hdr = calloc(1, PWG_HS);
    if (!hdr)
        return 0;

    memcpy(hdr, "PwgRaster", 9);          /* MediaClass */
    uint32_t pw = (uint32_t)((long)w * 72 / dpi);  /* PageSize 点数 */
    uint32_t ph_pt = (uint32_t)((long)h * 72 / dpi);
    put_be32(hdr + 276, (uint32_t)dpi);   /* HWResolution[0] */
    put_be32(hdr + 280, (uint32_t)dpi);   /* HWResolution[1] */
    put_be32(hdr + 292, (uint32_t)w);     /* ImagingBoundingBox right (点) */
    put_be32(hdr + 296, (uint32_t)h);     /* ImagingBoundingBox top */
    put_be32(hdr + 340, 1);               /* NumCopies */
    put_be32(hdr + 352, pw);              /* PageSize[0] */
    put_be32(hdr + 356, ph_pt);           /* PageSize[1] */
    put_be32(hdr + 372, (uint32_t)w);     /* cupsWidth */
    put_be32(hdr + 376, (uint32_t)h);     /* cupsHeight */
    put_be32(hdr + 384, 1);               /* cupsBitsPerColor */
    put_be32(hdr + 388, 1);               /* cupsBitsPerPixel */
    put_be32(hdr + 392, (uint32_t)bpl);   /* cupsBytesPerLine */
    put_be32(hdr + 396, 0);               /* cupsColorOrder: chunky */
    put_be32(hdr + 400, 3);               /* cupsColorSpace: K */
    put_be32(hdr + 420, 1);               /* cupsNumColors */
    /* cupsInteger[3..6] 是成像框像素。[5][6] 从 PageSize 点数反算，
     * 跟 CUPS 一样会有 1–4 像素的取整差，别直接塞 w/h。 */
    put_be32(hdr + 464, 0);
    put_be32(hdr + 468, 0);
    put_be32(hdr + 472, pw * (uint32_t)dpi / 72);
    put_be32(hdr + 476, ph_pt * (uint32_t)dpi / 72);
    put_be32(hdr + 480, 0xffffff);

    kp_buf_add(out, hdr, PWG_HS);
    free(hdr);

    /* K 通道 1 = 墨，内部 1 也是墨，不取反。 */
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

static void pcl5_page(const uint8_t *bits, int w, int h, int dpi, kp_buf_t *out)
{
    int bpl = (w + 7) / 8;
    char cmd[64];

    kp_buf_adds(out, "\x1b" "E");           /* reset */
    kp_buf_adds(out, "\x1b&l0O");           /* portrait */
    kp_buf_adds(out, "\x1b&l26A");          /* A4 */
    kp_buf_adds(out, "\x1b&l0E");           /* top margin 0 */
    snprintf(cmd, sizeof cmd, "\x1b*t%dR", dpi);
    kp_buf_adds(out, cmd);
    kp_buf_adds(out, "\x1b*r1A");           /* 1bpp raster */

    for (int y = 0; y < h; y++) {
        snprintf(cmd, sizeof cmd, "\x1b*b%dW", bpl);
        kp_buf_adds(out, cmd);
        kp_buf_add(out, bits + (size_t)y * bpl, (size_t)bpl);
    }
    kp_buf_adds(out, "\x1b*rB");
    kp_buf_adds(out, "\x0c");
}

static size_t pcl5_encode(const uint8_t *bits, int w, int h, int dpi,
                          int copies, int duplex, kp_buf_t *out)
{
    char cmd[64];
    for (int c = 0; c < (copies > 0 ? copies : 1); c++) {
        if (c == 0) {
            snprintf(cmd, sizeof cmd, "%s", duplex ? "\x1b&l1S" : "\x1b&l0S");
            kp_buf_adds(out, cmd);
        }
        pcl5_page(bits, w, h, dpi, out);
    }
    return out->len;
}

static int raw_send(const char *ip, const char *lang,
                    const uint8_t *data, size_t n, int timeout_ms)
{
    int fd = kp_tcp_connect(ip, 9100, timeout_ms);
    if (fd < 0)
        return -1;

    char hdr[96];
    int hn = snprintf(hdr, sizeof hdr, "\x1b%%-12345X@PJL ENTER LANGUAGE=%s\r\n", lang);

    int rc = 0;
    if (kp_tcp_send_all(fd, hdr, (size_t)hn) != 0 ||
        kp_tcp_send_all(fd, data, n) != 0 ||
        kp_tcp_send_all(fd, "\x1b%-12345X", 9) != 0)
        rc = -2;   /* 写了一半：设备那边可能已经收到作业 */

    if (kp_log_active()) {
        kp_log_line("9100 %s %zu bytes -> %s", lang, n, rc == 0 ? "sent" : "failed");
        kp_log_blob("  >", data, n);
    }

    shutdown(fd, SHUT_WR);
    close(fd);
    return rc;
}

/* URF 编码在 core/src/urf.c，打印路径与 wprint 插件共用同一份实现。 */

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* 调试：把文件原样从 9100 送出去（PJL 指定语言）。 */
int kp_raw9100_send_file(const char *ip, const char *lang,
                         const uint8_t *data, size_t len)
{
    return raw_send(ip, lang, data, len, 8000);
}

/* 调试：把一页 RGBA 编码成 URF 写到文件，便于离线核对字节流。
 * color=1 走 24 位 sRGB，和打印通道用的是同一条路。 */
/* 调试：PWG 页落盘，核对 1796 字节头与 K 反相。 */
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

/* ---------- 候选链 ---------- */

enum { TP_IPP = 0, TP_RAW = 1 };

typedef struct {
    uint32_t fmt;
    uint8_t  transport;
} cand_t;

static const char *fmt_mime(uint32_t f)
{
    switch (f) {
    case KP_FMT_PDF:  return "application/pdf";
    case KP_FMT_URF:  return "image/urf";
    case KP_FMT_PWG:  return "image/pwg-raster";
    case KP_FMT_PCLM: return "application/PCLm";
    default:          return "application/octet-stream";
    }
}

static int build_candidates(uint8_t protocol, uint32_t formats,
                            const printer_capabilities_t *caps, cand_t *c)
{
    uint32_t eff = formats;
    if (caps) {
        if (caps->canPrintPDF) eff |= KP_FMT_PDF;
        if (caps->canPrintURF) eff |= KP_FMT_URF;
        if (caps->canPrintPWG) eff |= KP_FMT_PWG;
        if (caps->canPrintPCLm) eff |= KP_FMT_PCLM;
        if (caps->canPrintPCL5) eff |= KP_FMT_PCL5;
        if (caps->canPrintPCL6) eff |= KP_FMT_PCL6;
        if (caps->canPrintPostScript) eff |= KP_FMT_PS;
    }

    int n = 0;
    if (protocol & KP_PORT_IPP_631) {
        if (eff & KP_FMT_PDF)  c[n++] = (cand_t){KP_FMT_PDF, TP_IPP};
        if (eff & KP_FMT_URF)  c[n++] = (cand_t){KP_FMT_URF, TP_IPP};
        if (eff & KP_FMT_PWG)  c[n++] = (cand_t){KP_FMT_PWG, TP_IPP};
        if (eff & KP_FMT_PCLM) c[n++] = (cand_t){KP_FMT_PCLM, TP_IPP};
    }
    if (protocol & KP_PORT_RAW_9100) {
        if (eff & KP_FMT_PCL5) c[n++] = (cand_t){KP_FMT_PCL5, TP_RAW};
        if (eff & KP_FMT_PCL6) c[n++] = (cand_t){KP_FMT_PCL6, TP_RAW};
        if (eff & KP_FMT_PS)   c[n++] = (cand_t){KP_FMT_PS, TP_RAW};
        /* 同一份光栅换个通道再试一次：631 常因格式名或头字段被判 0x0411，
         * 而 9100 加 PJL 进同一个解码器反而过。 */
        if (eff & KP_FMT_URF)  c[n++] = (cand_t){KP_FMT_URF, TP_RAW};
        if (eff & KP_FMT_PWG)  c[n++] = (cand_t){KP_FMT_PWG, TP_RAW};
        /* 什么都没声明时盲猜 PCL。631 还活着就说明设备能被好好问清楚，
         * 别拿猜出来的格式去赌纸；只有 9100 是唯一通道时才试。 */
        if (!(protocol & KP_PORT_IPP_631) &&
            !(eff & (KP_FMT_PCL5 | KP_FMT_PCL6 | KP_FMT_PS |
                     KP_FMT_PWG | KP_FMT_URF)))
            c[n++] = (cand_t){KP_FMT_PCL6, TP_RAW};
    }
    return n;
}

/* 按 IP 记住上一次成功的格式，下次优先。 */
static struct {
    char     ip[46];
    uint32_t fmt;
} g_learned[8];

static uint32_t learned_get(const char *ip)
{
    for (size_t i = 0; i < sizeof g_learned / sizeof g_learned[0]; i++)
        if (g_learned[i].ip[0] && !strcmp(g_learned[i].ip, ip))
            return g_learned[i].fmt;
    return 0;
}

static void learned_set(const char *ip, uint32_t fmt)
{
    size_t slot = 0;
    for (size_t i = 0; i < sizeof g_learned / sizeof g_learned[0]; i++) {
        if (!g_learned[i].ip[0] || !strcmp(g_learned[i].ip, ip)) {
            slot = i;
            break;
        }
    }
    snprintf(g_learned[slot].ip, sizeof g_learned[slot].ip, "%s", ip);
    g_learned[slot].fmt = fmt;
}

static int send_candidate(const char *ip, const cand_t *c,
                          const uint8_t *rgba,
                          const uint8_t *bits, const uint8_t *gray, int color,
                          int w, int h, int dpi, int copies, int duplex,
                          int *ipp_status, char *err, size_t errsz)
{
    kp_buf_t doc = {0};
    int rc = -1;
    int built = 0;

    /* 先按格式编码，再看从哪个口送出去 —— 同一份 PWG 既能进 631 也能进 9100。 */
    if (c->fmt == KP_FMT_PWG) {
#ifdef KP_LEGACY_PRINT_PATH
        built = pwg_encode(bits, w, h, dpi, &doc) > 0;
#else
        built = kp_wprint_encode_rgba(KP_FMT_PWG, rgba, w, h, dpi, copies,
                                      duplex, color, &doc) == 0 && doc.len > 0;
#endif
    } else if (c->fmt == KP_FMT_PCLM) {
        built = kp_wprint_encode_rgba(KP_FMT_PCLM, rgba, w, h, dpi, copies,
                                      duplex, color, &doc) == 0 && doc.len > 0;
    } else if (c->fmt == KP_FMT_URF) {
        built = kp_urf_encode_rgba(rgba, w, h, dpi, color, &doc) == 0 && doc.len > 0;
    } else if (c->fmt == KP_FMT_PCL5 || c->fmt == KP_FMT_PCL6) {
        built = pcl5_encode(bits, w, h, dpi, copies, duplex, &doc) > 0;
    }

    if (!built) {
        if (err && errsz)
            snprintf(err, errsz, "%s 编码尚未实现", kp_format_name(c->fmt));
        kp_buf_free(&doc);
        return -1;
    }

    if (c->transport == TP_IPP) {
        rc = kp_ipp_send_document(ip, "/ipp/print", fmt_mime(c->fmt),
                                  (const uint8_t *)doc.p, doc.len,
                                  copies, duplex, ipp_status, err, errsz);
    } else {
        const char *lang = (c->fmt == KP_FMT_PWG)   ? "PWG"
                           : (c->fmt == KP_FMT_URF) ? "URF"
                                                    : "PCL";
        rc = raw_send(ip, lang, (const uint8_t *)doc.p, doc.len, 8000);
        if (rc != 0) {
            /* 9100 没有回执通道：写失败就是「不知道设备收下了没有」。 */
            if (ipp_status)
                *ipp_status = (rc == -2) ? -2 : -1;
            if (err && errsz)
                snprintf(err, errsz, rc == -2 ? "9100 已发出，没有回执" : "9100 连不上");
        }
    }

    kp_buf_free(&doc);
    return rc;
}

int kp_print_document(const char *ip, const char *mime,
                      const uint8_t *data, size_t len,
                      int copies, int duplex, char *err, size_t errsz)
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

    int st = -1;
    const char *fmt = mime && *mime ? mime : "application/pdf";
    int rc = kp_ipp_send_document(ip, "/ipp/print", fmt,
                                  data, len, copies, duplex, &st, err, errsz);
    /* 0x0507 busy：作业没被收下，等两秒原地重发一次，和光栅路径一致。 */
    if (rc != 0 && st == 0x0507) {
        sleep(2);
        st = -1;
        rc = kp_ipp_send_document(ip, "/ipp/print", fmt,
                                  data, len, copies, duplex, &st, err, errsz);
    }
    if (rc == 0)
        return 0;

    /* 0x040A unsupported / 0x0411 document-format-error：设备不收这种格式。 */
    if (err && errsz && (st == 0x040A || st == 0x0411))
        snprintf(err, errsz, "设备不接受 %s", fmt);
    else if (err && errsz && st == 0x0507)
        snprintf(err, errsz, "设备忙");
    return -1;
}

int kp_print_rgba(const char *ip, uint8_t protocol, uint32_t formats,
                  const uint8_t *rgba, int width, int height, int dpi,
                  int copies, int duplex, int color, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (!ip || !rgba || width <= 0 || height <= 0) {
        if (err && errsz) snprintf(err, errsz, "参数无效");
        return -1;
    }
    if (dpi <= 0) dpi = 600;
    if (copies <= 0) copies = 1;

    int bpl = (width + 7) / 8;
    uint8_t *bits = calloc(1, (size_t)bpl * height);
    uint8_t *gray = malloc((size_t)width * height);
    if (!bits || !gray) {
        free(bits);
        free(gray);
        if (err && errsz) snprintf(err, errsz, "内存不足");
        return -1;
    }
    rgba_to_gray(rgba, width, height, gray);
    gray_to_1bpp(gray, width, height, bits);

    printer_capabilities_t caps;
    if (!kp_wprint_caps_load(ip, &caps))
        kp_wprint_caps_from_formats(protocol, formats, &caps);

    cand_t cands[10];
    int n = build_candidates(protocol, formats, &caps, cands);

    uint32_t learned = learned_get(ip);
    if (learned && n > 0) {
        for (int i = 0; i < n; i++) {
            if (cands[i].fmt == learned) {
                cand_t t = cands[0];
                cands[0] = cands[i];
                cands[i] = t;
                break;
            }
        }
    }

    char last[192] = "设备未声明可用格式";
    int rc = -1;

    for (int i = 0; i < n; i++) {
        int st = -1;
        char e[192] = "";
        int r = send_candidate(ip, &cands[i], rgba, bits, gray, color,
                               width, height, dpi, copies, duplex, &st, e, sizeof e);
        if (r == 0) {
            learned_set(ip, cands[i].fmt);
            rc = 0;
            break;
        }

        /* 0x0507 busy：等两秒原地重试一次，不算格式错。 */
        if (st == 0x0507) {
            sleep(2);
            st = -1;
            e[0] = '\0';
            r = send_candidate(ip, &cands[i], rgba, bits, gray, color,
                               width, height, dpi, copies, duplex, &st, e, sizeof e);
            if (r == 0) {
                learned_set(ip, cands[i].fmt);
                rc = 0;
                break;
            }
        }
        /* -2：请求已经送进设备但没等到回执。作业可能已经进队，
         * 这时候换格式或换通道都会再印一份，只能停下让用户确认。 */
        if (st == -2) {
            snprintf(last, sizeof last, "%s：%s", kp_format_name(cands[i].fmt),
                     e[0] ? e : "已发出，没有回执");
            break;
        }

        if (e[0])
            snprintf(last, sizeof last, "%s：%s", kp_format_name(cands[i].fmt), e);
        else
            snprintf(last, sizeof last, "%s 失败", kp_format_name(cands[i].fmt));
    }

    if (rc != 0 && err && errsz)
        snprintf(err, errsz, "%s", last);

    free(bits);
    free(gray);
    return rc;
}
