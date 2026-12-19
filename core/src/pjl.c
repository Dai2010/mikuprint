#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* 9100 只在用户点选设备后才碰（阶段 1 只握手不写字节）。
 * PJL INFO ID 是控制命令，不会打出测试页。 */

static const char kPjl[] =
    "\x1b%-12345X@PJL INFO ID\r\n"
    "@PJL INFO STATUS\r\n"
    "\x1b%-12345X";

/* IEEE 1284 device ID 里的 CMD: 字段才是真正的能力声明，与厂商/型号无关：
 *   MFG:HP;MDL:...;CMD:PCL,PCLXL,URF;CLS:PRINTER;
 * 这里只认设备自己说的，不按型号猜。 */
static uint32_t parse_cmd_field(const char *resp)
{
    uint32_t f = KP_FMT_NONE;
    const char *p = resp;

    while ((p = strcasestr(p, "CMD:")) != NULL) {
        p += 4;
        const char *end = p;
        while (*end && *end != ';' && *end != '\r' && *end != '\n')
            end++;

        char buf[256];
        size_t n = (size_t)(end - p);
        if (n >= sizeof buf)
            n = sizeof buf - 1;
        memcpy(buf, p, n);
        buf[n] = '\0';

        char *save = NULL;
        for (char *t = strtok_r(buf, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
            kp_trim(t);
            if (!strcasecmp(t, "PCLXL") || !strcasecmp(t, "PCL-XL") ||
                !strcasecmp(t, "PCL6") || !strcasecmp(t, "PCL XL"))
                f |= KP_FMT_PCL6;
            else if (!strcasecmp(t, "PCLM"))
                f |= KP_FMT_PCLM;
            else if (!strcasecmp(t, "PCL") ||
                     !strcasecmp(t, "PCL5") || !strcasecmp(t, "PCL5C") ||
                     !strcasecmp(t, "PCL5E"))
                f |= KP_FMT_PCL5;
            else if (!strcasecmp(t, "POSTSCRIPT") || !strcasecmp(t, "PS"))
                f |= KP_FMT_PS;
            else if (!strcasecmp(t, "PDF"))
                f |= KP_FMT_PDF;
            else if (!strcasecmp(t, "URF"))
                f |= KP_FMT_URF;
            else if (!strcasecmp(t, "PWG"))
                f |= KP_FMT_PWG;
            else if (!strcasecmp(t, "HBP"))
                f |= KP_FMT_HBP;
        }
        p = end;
    }
    return f;
}

/* mDNS 的 pdl= 是 mime 列表，同样是设备自述。 */
uint32_t kp_parse_pdl_formats(const char *pdl)
{
    uint32_t f = KP_FMT_NONE;
    if (!pdl || !*pdl)
        return f;
    static const struct { const char *mime; uint32_t bit; } types[] = {
        {"image/pwg-raster", KP_FMT_PWG}, {"image/urf", KP_FMT_URF},
        {"application/pdf", KP_FMT_PDF}, {"application/postscript", KP_FMT_PS},
        {"application/pclm", KP_FMT_PCLM}, {"application/vnd.hp-pclm", KP_FMT_PCLM},
        {"application/vnd.hp-pcl", KP_FMT_PCL5}, {"application/pcl", KP_FMT_PCL5},
        {"application/pcl5", KP_FMT_PCL5}, {"application/vnd.hp-pcl5", KP_FMT_PCL5},
        {"application/vnd.hp-pclxl", KP_FMT_PCL6}, {"application/pclxl", KP_FMT_PCL6},
        {"application/pcl6", KP_FMT_PCL6}, {"application/vnd.hp-pcl6", KP_FMT_PCL6}
    };
    while (*pdl) {
        pdl += strspn(pdl, " \t\r\n,");
        size_t n = strcspn(pdl, ",; \t\r\n");
        for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
            if (n == strlen(types[i].mime) && !strncasecmp(pdl, types[i].mime, n)) {
                f |= types[i].bit;
                break;
            }
        }
        pdl += strcspn(pdl, ",");
    }
    return f;
}

/* 从 "@PJL INFO ID" 行里抠出引号中的型号字符串。 */
static void extract_model(const char *resp, char *out, size_t n)
{
    out[0] = '\0';
    const char *p = strcasestr(resp, "INFO ID");
    if (!p)
        return;
    p = strchr(p, '\n');
    if (!p)
        return;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r')
        p++;

    const char *start = p;
    const char *q = strchr(p, '"');
    if (q) {
        start = q + 1;
        const char *e = strchr(start, '"');
        if (!e)
            e = start + strcspn(start, "\r\n");
        size_t l = (size_t)(e - start);
        if (l >= n)
            l = n - 1;
        memcpy(out, start, l);
        out[l] = '\0';
    } else {
        size_t l = strcspn(start, "\r\n");
        if (l >= n)
            l = n - 1;
        memcpy(out, start, l);
        out[l] = '\0';
    }
    kp_trim(out);
}

/* PJL STATUS 的 DISPLAY="..." 文本映射成 IPP 那套 state 值。 */
static void parse_status(const char *resp, int32_t *state, char *msg, size_t msg_sz)
{
    if (msg && msg_sz)
        msg[0] = '\0';
    if (!resp)
        return;

    char disp[64] = "";
    const char *d = strcasestr(resp, "DISPLAY=");
    if (d) {
        d += 8;
        if (*d == '"')
            d++;
        size_t i = 0;
        while (*d && *d != '"' && *d != '\r' && *d != '\n' && i < sizeof disp - 1)
            disp[i++] = *d++;
        disp[i] = '\0';
        kp_trim(disp);
    }
    if (msg && msg_sz)
        snprintf(msg, msg_sz, "%s", disp);
    if (!state)
        return;

    if (strcasestr(disp, "Process") || strcasestr(disp, "Busy"))
        *state = 4;
    else if (strcasestr(disp, "Ready") || strcasestr(disp, "Idle"))
        *state = 3;
    else if (strcasestr(disp, "Sleep") || strcasestr(disp, "Power") ||
             strcasestr(disp, "Energy"))
        *state = 3;
    else if (strcasestr(disp, "Error") || strcasestr(disp, "Paper") ||
             strcasestr(disp, "Jam") || strcasestr(disp, "Door") ||
             strcasestr(disp, "Offline"))
        *state = 5;
    else if (strcasestr(resp, "ONLINE=TRUE"))
        *state = 3;
    else if (strcasestr(resp, "ONLINE=FALSE"))
        *state = 5;
}

int kp_raw9100_probe_ex(const char *ip, const char *mdns_pdl, int timeout_ms,
                        char *model, size_t model_sz, uint32_t *formats,
                        uint8_t *format_source,
                        int32_t *state, char *state_msg, size_t state_sz)
{
    if (model && model_sz)
        model[0] = '\0';
    if (formats)
        *formats = KP_FMT_NONE;
    if (format_source)
        *format_source = KP_CAP_SRC_NONE;
    if (state)
        *state = 0;
    if (state_msg && state_sz)
        state_msg[0] = '\0';
    if (!ip || !*ip)
        return -1;
    if (timeout_ms <= 0)
        timeout_ms = 1800;

    int fd = kp_tcp_connect(ip, kp_raw_port(), timeout_ms);
    if (fd < 0)
        return -1;

    if (kp_tcp_send_all(fd, kPjl, sizeof kPjl - 1) != 0) {
        close(fd);
        return -1;
    }

    kp_buf_t resp = {0};
    kp_tcp_read_all(fd, &resp, timeout_ms);
    close(fd);

    if (model && model_sz && resp.p)
        extract_model(resp.p, model, model_sz);
    if (resp.p)
        parse_status(resp.p, state, state_msg, state_sz);

    /* 只采信设备自述（CMD: / pdl=）。mDNS pdl 优先级高于 1284 CMD。 */
    uint32_t f_cmd = resp.p ? parse_cmd_field(resp.p) : KP_FMT_NONE;
    uint32_t f_pdl = kp_parse_pdl_formats(mdns_pdl);
    if (formats)
        *formats = f_pdl | f_cmd;
    if (format_source)
        *format_source = f_pdl ? KP_CAP_SRC_MDNS : f_cmd ? KP_CAP_SRC_1284 : KP_CAP_SRC_NONE;

    kp_buf_free(&resp);
    /* 连得上就算 9100 可用：有的机型不回 PJL，但 raw 照样能收作业。 */
    return 0;
}

int kp_raw9100_probe(const char *ip, const char *mdns_pdl, int timeout_ms,
                     char *model, size_t model_sz, uint32_t *formats,
                     int32_t *state, char *state_msg, size_t state_sz)
{
    uint8_t src = KP_CAP_SRC_NONE;
    return kp_raw9100_probe_ex(ip, mdns_pdl, timeout_ms, model, model_sz,
                               formats, &src, state, state_msg, state_sz);
}
