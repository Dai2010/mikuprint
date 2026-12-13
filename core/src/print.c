#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* 打印通道：把 1bpp 位图封装成设备自述支持的光栅格式再送出去。
 * 选格式只看 formats（来自 IPP document-format-supported / 1284 CMD: / pdl=），
 * 不看型号。 */

#define PWG_HS 1796

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Bayer 8x8 有序抖动：RGBA -> 1bpp，1 表示黑。 */
static void rgba_to_1bpp(const uint8_t *rgba, int w, int h, uint8_t *bits)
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
        const uint8_t *row = rgba + (size_t)y * w * 4;
        uint8_t *out = bits + (size_t)y * bpl;
        for (int x = 0; x < w; x++) {
            /* 亮度近似，够用且快 */
            int g = (row[x * 4] * 299 + row[x * 4 + 1] * 587 + row[x * 4 + 2] * 114) / 1000;
            int t = (bay[y & 7][x & 7] * 255) / 64;
            if (g < t)
                out[x >> 3] |= (uint8_t)(0x80 >> (x & 7));
        }
    }
}

static size_t pwg_encode(const uint8_t *bits, int w, int h, int dpi, kp_buf_t *out)
{
    int bpl = (w + 7) / 8;
    uint8_t *hdr = calloc(1, PWG_HS);
    if (!hdr)
        return 0;

    memcpy(hdr, "RaS2", 4);
    put_le32(hdr + 4, 2);
    put_le32(hdr + 8, PWG_HS);
    put_le32(hdr + 12, PWG_HS);
    put_le32(hdr + 16, 1);      /* page number */
    put_le32(hdr + 20, 1);      /* total pages */
    put_le32(hdr + 24, 3);      /* colorspace: K */
    put_le32(hdr + 28, 1);      /* duplex: none */
    put_le32(hdr + 32, 1);      /* quality */
    put_le32(hdr + 36, (uint32_t)bpl);
    put_le32(hdr + 40, 0);      /* compression: none */
    put_le32(hdr + 44, 3);
    put_le32(hdr + 48, (uint32_t)w);
    put_le32(hdr + 52, (uint32_t)h);
    put_le32(hdr + 56, (uint32_t)dpi);
    put_le32(hdr + 60, (uint32_t)dpi);
    put_le32(hdr + 64, 0);

    kp_buf_add(out, hdr, PWG_HS);
    free(hdr);

    /* PWG 的 K 通道 1 表示白，与内部「1=黑」相反。 */
    uint8_t *row = malloc((size_t)bpl);
    if (!row)
        return 0;
    for (int y = 0; y < h; y++) {
        const uint8_t *src = bits + (size_t)y * bpl;
        for (int i = 0; i < bpl; i++)
            row[i] = (uint8_t)~src[i];
        kp_buf_add(out, row, (size_t)bpl);
    }
    free(row);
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
        rc = -1;

    shutdown(fd, SHUT_WR);
    close(fd);
    return rc;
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

static int build_candidates(uint8_t protocol, uint32_t formats, cand_t *c)
{
    int n = 0;

    if (protocol & KP_PORT_IPP_631) {
        if (formats & KP_FMT_PDF)  c[n++] = (cand_t){KP_FMT_PDF, TP_IPP};
        if (formats & KP_FMT_URF)  c[n++] = (cand_t){KP_FMT_URF, TP_IPP};
        if (formats & KP_FMT_PWG)  c[n++] = (cand_t){KP_FMT_PWG, TP_IPP};
        if (formats & KP_FMT_PCLM) c[n++] = (cand_t){KP_FMT_PCLM, TP_IPP};
    }
    if (protocol & KP_PORT_RAW_9100) {
        if (formats & KP_FMT_PCL5) c[n++] = (cand_t){KP_FMT_PCL5, TP_RAW};
        if (formats & KP_FMT_PCL6) c[n++] = (cand_t){KP_FMT_PCL6, TP_RAW};
        if (formats & KP_FMT_PS)   c[n++] = (cand_t){KP_FMT_PS, TP_RAW};
        /* 9100 开着但设备什么都没声明：PCL 光栅是唯一能试的，试一次。 */
        if (!(formats & (KP_FMT_PCL5 | KP_FMT_PCL6 | KP_FMT_PS)))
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

static int send_candidate(const char *ip, const cand_t *c, const uint8_t *bits,
                          int w, int h, int dpi, int copies, int duplex,
                          int *ipp_status, char *err, size_t errsz)
{
    kp_buf_t doc = {0};
    int rc = -1;

    if (c->transport == TP_IPP) {
        if (c->fmt != KP_FMT_PWG) {
            if (err && errsz)
                snprintf(err, errsz, "%s 编码尚未实现", kp_format_name(c->fmt));
            return -1;
        }
        if (pwg_encode(bits, w, h, dpi, &doc) > 0)
            rc = kp_ipp_send_document(ip, "/ipp/print", fmt_mime(c->fmt),
                                      (const uint8_t *)doc.p, doc.len,
                                      copies, duplex, ipp_status, err, errsz);
    } else {
        if (c->fmt != KP_FMT_PCL5 && c->fmt != KP_FMT_PCL6) {
            if (err && errsz)
                snprintf(err, errsz, "%s 编码尚未实现", kp_format_name(c->fmt));
            return -1;
        }
        if (pcl5_encode(bits, w, h, dpi, copies, duplex, &doc) > 0)
            rc = raw_send(ip, "PCL", (const uint8_t *)doc.p, doc.len, 8000);
        if (rc != 0 && err && errsz)
            snprintf(err, errsz, "9100 发送失败");
    }

    kp_buf_free(&doc);
    return rc;
}

int kp_print_rgba(const char *ip, uint8_t protocol, uint32_t formats,
                  const uint8_t *rgba, int width, int height, int dpi,
                  int copies, int duplex, char *err, size_t errsz)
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
    if (!bits) {
        if (err && errsz) snprintf(err, errsz, "内存不足");
        return -1;
    }
    rgba_to_1bpp(rgba, width, height, bits);

    cand_t cands[8];
    int n = build_candidates(protocol, formats, cands);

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
        int r = send_candidate(ip, &cands[i], bits, width, height, dpi,
                               copies, duplex, &st, e, sizeof e);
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
            r = send_candidate(ip, &cands[i], bits, width, height, dpi,
                               copies, duplex, &st, e, sizeof e);
            if (r == 0) {
                learned_set(ip, cands[i].fmt);
                rc = 0;
                break;
            }
        }

        if (e[0])
            snprintf(last, sizeof last, "%s：%s", kp_format_name(cands[i].fmt), e);
        else
            snprintf(last, sizeof last, "%s 失败", kp_format_name(cands[i].fmt));
    }

    if (rc != 0 && err && errsz)
        snprintf(err, errsz, "%s", last);

    free(bits);
    return rc;
}
