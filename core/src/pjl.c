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

static void guess_formats(const char *model, const char *pdl,
                          uint32_t *formats)
{
    uint32_t f = *formats;

    if (pdl && *pdl) {
        if (strcasestr(pdl, "pwg-raster"))
            f |= KP_FMT_PWG;
        if (strcasestr(pdl, "pcl"))
            f |= KP_FMT_PCL6;
        if (strcasestr(pdl, "urf"))
            f |= KP_FMT_URF;
    }

    if (model && *model) {
        if (strcasestr(model, "LaserJet"))
            f |= KP_FMT_PCL6;
        else if (strcasestr(model, "Brother"))
            f |= KP_FMT_PWG | KP_FMT_HBP;
        else if (strcasestr(model, "Smart Tank") || strcasestr(model, "OfficeJet") ||
                 strcasestr(model, "DeskJet"))
            f |= KP_FMT_URF;
    }

    /* 一点证据都没有时按最常见的 PCL6 兜底。 */
    if (!f)
        f = KP_FMT_PCL6;
    *formats = f;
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

    const char *d = strcasestr(resp, "DISPLAY=");
    if (!d) {
        if (strcasestr(resp, "ONLINE=TRUE") && state)
            *state = 3;
        return;
    }
    d += 8;
    if (*d == '"')
        d++;
    char disp[64] = "";
    size_t i = 0;
    while (*d && *d != '"' && *d != '\r' && *d != '\n' && i < sizeof disp - 1)
        disp[i++] = *d++;
    disp[i] = '\0';
    kp_trim(disp);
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
             strcasestr(disp, "Offline") )
        *state = 5;
}

int kp_raw9100_probe(const char *ip, const char *mdns_pdl, int timeout_ms,
                     char *model, size_t model_sz, uint32_t *formats,
                     int32_t *state, char *state_msg, size_t state_sz)
{
    if (model && model_sz)
        model[0] = '\0';
    if (formats)
        *formats = KP_FMT_NONE;
    if (state)
        *state = 0;
    if (state_msg && state_sz)
        state_msg[0] = '\0';
    if (!ip || !*ip)
        return -1;
    if (timeout_ms <= 0)
        timeout_ms = 1800;

    int fd = kp_tcp_connect(ip, 9100, timeout_ms);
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

    /* 连得上就算 9100 可用：有的机型不回 PJL，但 raw 照样能收作业。 */
    if (formats)
        guess_formats(model, mdns_pdl, formats);

    kp_buf_free(&resp);
    return 0;
}
