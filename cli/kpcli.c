#define _POSIX_C_SOURCE 200809L
#include "../core/include/mikuprint.h"
#include "../core/src/kp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void progress(int done, int total, void *ud)
{
    (void)ud;
    fprintf(stderr, "\r扫描 %d/%d", done, total);
    if (done == total)
        fputc('\n', stderr);
}

static void dump_device(const kp_discovered_device_t *d)
{
    printf("%-16s  ports=%s%s%s%s  scan=%s  name=%s\n", d->ip,
           (d->open_ports & KP_PORT_IPP_631) ? "631 " : "",
           (d->open_ports & KP_PORT_RAW_9100) ? "9100 " : "",
           (d->open_ports & KP_PORT_LPD_515) ? "515 " : "",
           d->is_cups ? "(CUPS) " : "",
           d->scan_protocols ? "yes" : "no",
           d->name[0] ? d->name : "未命名设备");
}

static int cmd_scan(int argc, char **argv)
{
    const char *net = argc > 2 ? argv[2] : NULL;
    static kp_discovered_device_t list[128];
    int n = kp_scan_lan(net, 900, list, 128, progress, NULL);
    if (n < 0) {
        fprintf(stderr, "扫描失败\n");
        return 1;
    }
    printf("发现 %d 台：\n", n);
    for (int i = 0; i < n; i++)
        dump_device(&list[i]);
    return 0;
}

static void print_profile(const kp_device_profile_t *pp, int rc)
{
    const kp_device_profile_t p = *pp;
    char fmt[128];
    kp_formats_to_string(p.supported_formats, fmt, sizeof fmt);

    printf("rc=%d\n", rc);
    printf("ip        : %s\n", p.ip);
    printf("name      : %s\n", p.name[0] ? p.name : "未命名设备");
    printf("model     : %s\n", p.model);
    printf("uuid      : %s\n", p.uuid);
    printf("usable    : %s%s%s\n",
           (p.usable_protocols & KP_PORT_IPP_631) ? "IPP(631) " : "",
           (p.usable_protocols & KP_PORT_RAW_9100) ? "Raw(9100) " : "",
           (p.usable_protocols & KP_PORT_LPD_515) ? "LPD(515)" : "");
    printf("preferred : %s\n", kp_protocol_name(p.preferred_protocol));
    printf("ipp-path  : %s\n", p.ipp_path);
    printf("lpd-queue : %s\n", p.lpd_queue[0] ? p.lpd_queue : "");
    printf("formats   : %s\n", fmt);
    printf("duplex    : %d\n", (int)p.duplex);
    printf("color     : %d\n", (int)p.color);
    printf("status    : %s\n", p.status);
    printf("state     : %d %s\n", (int)p.state, p.state_message);
    printf("caps      : media=%u type=%u tray=%u cmode=%u sides=%u res=%u quality=%u "
           "copies=%d borderless=%u\n",
           p.media_size_count, p.media_type_count, p.media_tray_count,
           p.color_mode_count, p.sides_count, p.resolution_count,
           p.print_quality_count, (int)p.max_copies, p.borderless);
    printf("media     :");
    for (int i = 0; i < p.media_size_count; i++)
        printf(" %s", p.media_sizes[i]);
    printf("\nmedia-def : %s\n", p.media_default);
    printf("cmode     :");
    for (int i = 0; i < p.color_mode_count; i++)
        printf(" %s", p.color_modes[i]);
    printf("\ntrays     :");
    for (int i = 0; i < p.media_tray_count; i++)
        printf(" %s", p.media_trays[i]);
    printf("\nsides     :");
    for (int i = 0; i < p.sides_count; i++)
        printf(" %s", p.sides[i]);
    printf("\nres       :");
    for (int i = 0; i < p.resolution_count; i++)
        printf(" %d", (int)p.resolutions[i]);
    printf("\nflags     : pdf=%u pclm=%u pwg=%u urf=%u pcl5=%u pcl6=%u ps=%u\n",
           p.can_print_pdf, p.can_print_pclm, p.can_print_pwg, p.can_print_urf,
           p.can_print_pcl5, p.can_print_pcl6, p.can_print_ps);
}

static int cmd_probe(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli probe <ip>\n");
        return 1;
    }
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    int rc = kp_probe_address(argv[2], 4000, &p);
    print_profile(&p, rc);
    return 0;
}

/* 离线测试用：给定 IP、端口集合与 mDNS 自述，走完整的 kp_probe_device 合并路径。 */
static int cmd_probe_dev(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr,
                "用法: kpcli probe-dev <ip> <631|9100|515|both> [pdl] [rp] [lpd_queue]\n");
        return 1;
    }
    kp_discovered_device_t dev;
    memset(&dev, 0, sizeof dev);
    snprintf(dev.ip, sizeof dev.ip, "%s", argv[2]);
    if (!strcmp(argv[3], "631"))
        dev.open_ports = KP_PORT_IPP_631;
    else if (!strcmp(argv[3], "9100"))
        dev.open_ports = KP_PORT_RAW_9100;
    else if (!strcmp(argv[3], "515"))
        dev.open_ports = KP_PORT_LPD_515;
    else
        dev.open_ports = KP_PORT_IPP_631 | KP_PORT_RAW_9100;
    if (argc > 4)
        snprintf(dev.mdns_pdl, sizeof dev.mdns_pdl, "%s", argv[4]);
    if (argc > 5)
        snprintf(dev.mdns_rp, sizeof dev.mdns_rp, "%s", argv[5]);
    if (argc > 6 && argv[6][0]) {
        dev.open_ports |= KP_PORT_LPD_515;
        snprintf(dev.lpd_queue, sizeof dev.lpd_queue, "%s", argv[6]);
    }

    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    int rc = kp_probe_device(&dev, 3000, &p);
    print_profile(&p, rc);
    return 0;
}

static uint32_t parse_fmt_list(const char *s)
{
    if (!s || !*s || !strcmp(s, "none") || !strcmp(s, "0"))
        return KP_FMT_NONE;
    uint32_t mask = 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", s);
    char *save = NULL;
    for (char *t = strtok_r(buf, ",+ ", &save); t; t = strtok_r(NULL, ",+ ", &save)) {
        if (!strcasecmp(t, "URF")) mask |= KP_FMT_URF;
        else if (!strcasecmp(t, "PWG")) mask |= KP_FMT_PWG;
        else if (!strcasecmp(t, "PCLM")) mask |= KP_FMT_PCLM;
        else if (!strcasecmp(t, "PDF")) mask |= KP_FMT_PDF;
        else if (!strcasecmp(t, "PCL6")) mask |= KP_FMT_PCL6;
        else if (!strcasecmp(t, "PCL5")) mask |= KP_FMT_PCL5;
        else if (!strcasecmp(t, "HBP")) mask |= KP_FMT_HBP;
        else if (!strcasecmp(t, "PS")) mask |= KP_FMT_PS;
    }
    return mask;
}

static const char *transport_name(uint8_t t)
{
    if (t == KP_TRANSPORT_RAW) return "raw";
    if (t == KP_TRANSPORT_LPD) return "lpd";
    return "ipp";
}

/* 离线测试用：只跑纯函数规划层，不碰网络。 */
static int cmd_plan(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr,
                "用法: kpcli plan <631|9100|lpd|both|...> <formats> [learned]\n");
        return 1;
    }
    uint8_t protocol = 0;
    char pbuf[64];
    snprintf(pbuf, sizeof pbuf, "%s", argv[2]);
    char *psave = NULL;
    for (char *t = strtok_r(pbuf, "+, ", &psave); t;
         t = strtok_r(NULL, "+, ", &psave)) {
        if (!strcasecmp(t, "631") || !strcasecmp(t, "ipp"))
            protocol |= KP_PORT_IPP_631;
        else if (!strcasecmp(t, "9100") || !strcasecmp(t, "raw"))
            protocol |= KP_PORT_RAW_9100;
        else if (!strcasecmp(t, "lpd") || !strcasecmp(t, "515"))
            protocol |= KP_PORT_LPD_515;
        else if (!strcasecmp(t, "both"))
            protocol |= KP_PORT_IPP_631 | KP_PORT_RAW_9100;
        else {
            fprintf(stderr, "未知协议: %s\n", t);
            return 1;
        }
    }

    uint32_t formats = parse_fmt_list(argv[3]);
    uint32_t learned = argc > 4 ? parse_fmt_list(argv[4]) : 0;
    kp_device_profile_t prof;
    memset(&prof, 0, sizeof prof);
    prof.supported_formats = formats;
    if (protocol & KP_PORT_LPD_515)
        snprintf(prof.lpd_queue, sizeof prof.lpd_queue, "testq");

    kp_print_plan_t plan;
    kp_plan_print(&prof, protocol, formats, learned, &plan);
    printf("count=%d\n", plan.count);
    for (int i = 0; i < plan.count; i++) {
        printf("%d %s %s\n", i + 1,
               kp_format_name(plan.items[i].format),
               transport_name(plan.items[i].transport));
    }
    printf("error=%s\n", plan.error);
    return 0;
}

/* 离线测试用：按 RFC 1179 把一份数据投进 LPD 队列。 */
static int cmd_lpd_send(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "用法: kpcli lpd-send <ip> <queue> <文件>\n");
        return 1;
    }
    FILE *f = fopen(argv[4], "rb");
    if (!f) {
        fprintf(stderr, "打不开 %s\n", argv[4]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc((size_t)len);
    if (!buf || (len > 0 && fread(buf, 1, (size_t)len, f) != (size_t)len)) {
        fclose(f);
        free(buf);
        fprintf(stderr, "读文件失败\n");
        return 1;
    }
    fclose(f);
    char err[192] = "";
    int rc = kp_lpd_send_file(argv[2], argv[3], buf, (size_t)len, 5000,
                              err, sizeof err);
    printf("rc=%d %s\n", rc, err);
    free(buf);
    return rc == 0 ? 0 : 1;
}

/* 离线测试用：同一进程连续探测两次 IPP，验证第二次是否被熔断跳过。 */
static int cmd_circuit_probe(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli circuit-probe <ip> [timeout_ms]\n");
        return 1;
    }
    int ms = argc > 3 ? atoi(argv[3]) : 500;
    if (ms <= 0) ms = 500;
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    long long t0 = kp_now_ms();
    int r1 = kp_ipp_get_attributes(argv[2], ms, &p);
    long long d1 = kp_now_ms() - t0;
    memset(&p, 0, sizeof p);
    t0 = kp_now_ms();
    int r2 = kp_ipp_get_attributes(argv[2], ms, &p);
    long long d2 = kp_now_ms() - t0;
    printf("first=%d first_ms=%lld second=%d second_ms=%lld\n",
           r1, d1, r2, d2);
    return 0;
}

/* 离线测试用：把 mDNS 查询报文打印成十六进制。 */
static int cmd_mdnsquery(void)
{
    uint8_t q[512];
    int n = kp_mdns_build_query(q, sizeof q);
    if (n <= 0) {
        fprintf(stderr, "构造失败\n");
        return 1;
    }
    printf("len=%d\n", n);
    for (int i = 0; i < n; i++)
        printf("%02x", q[i]);
    printf("\n");
    return 0;
}

static int cmd_scan_cap(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli scan-cap <ip>\n");
        return 1;
    }
    kp_scanner_caps_t c;
    if (kp_scanner_capabilities(argv[2], 3000, &c) != 0) {
        fprintf(stderr, "读不到 ScannerCapabilities\n");
        return 1;
    }
    printf("platen   : %s\n", c.has_platen ? "yes" : "no");
    printf("adf      : %s\n", c.has_adf_duplex ? "duplex"
                             : c.has_adf_simplex ? "simplex" : "no");
    printf("color    :%s%s%s\n", c.has_rgb ? " RGB24" : "",
           c.has_gray ? " Grayscale8" : "", c.has_bw ? " BlackAndWhite1" : "");
    printf("region   : %dx%d (1/300 in)\n", c.max_width, c.max_height);
    printf("dpi      :");
    for (int i = 0; i < c.resolution_count; i++)
        printf(" %u", c.resolutions[i]);
    printf("\n");
    return 0;
}

static int cmd_scan_run(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli scan-run <ip> [platen|adf|adf-duplex] [dpi] [outdir]\n");
        return 1;
    }
    const char *ip = argv[2];
    uint8_t src = KP_SRC_PLATEN;
    if (argc > 3) {
        if (!strcmp(argv[3], "adf"))
            src = KP_SRC_ADF_SIMPLEX;
        else if (!strcmp(argv[3], "adf-duplex"))
            src = KP_SRC_ADF_DUPLEX;
    }
    int dpi = argc > 4 ? atoi(argv[4]) : 300;
    const char *dir = argc > 5 ? argv[5] : "scanout";

    kp_scanner_caps_t caps;
    if (kp_scanner_capabilities(ip, 3000, &caps) != 0) {
        fprintf(stderr, "读不到 ScannerCapabilities\n");
        return 1;
    }

    char job[256], err[192];
    if (kp_scan_begin(ip, src, KP_SCANCOLOR_RGB, dpi,
                      caps.max_width, caps.max_height,
                      job, sizeof job, err, sizeof err) != 0) {
        fprintf(stderr, "开始扫描失败: %s\n", err);
        return 1;
    }
    printf("job %s\n", job);

    int pages = 0;
    for (;;) {
        char saved[512];
        int r = kp_scan_next(ip, job, dir, pages + 1, saved, sizeof saved,
                             err, sizeof err);
        if (r == 0)
            break;
        if (r < 0) {
            fprintf(stderr, "第 %d 页失败: %s\n", pages + 1, err);
            return 1;
        }
        pages++;
        printf("page %d -> %s\n", pages, saved);
    }
    printf("共 %d 页\n", pages);
    return pages > 0 ? 0 : 1;
}

/* 原样投递一个文件，用来验证设备到底收哪种 document-format。 */
static int cmd_print(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "用法: kpcli print <ip> <文件> [mime] [copies] [probe]\n");
        return 1;
    }
    const char *mime = argc > 4 ? argv[4] : "application/pdf";

    FILE *f = fopen(argv[3], "rb");
    if (!f) {
        fprintf(stderr, "打不开 %s\n", argv[3]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc((size_t)len);
    if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(buf);
        fprintf(stderr, "读文件失败\n");
        return 1;
    }
    fclose(f);


    char err[192] = "";
    int copies = argc > 5 ? atoi(argv[5]) : 1;
    if (argc > 6 && !strcmp(argv[6], "probe")) {
        kp_device_profile_t profile;
        if (kp_probe_ipp(argv[2], 3000, &profile) != 0) {
            free(buf);
            return 1;
        }
    }
    int rc = kp_print_document(argv[2], mime, buf, (size_t)len, copies, 0, err, sizeof err);
    printf("rc=%d %s\n", rc, err);
    free(buf);
    return rc == 0 ? 0 : 1;
}

/* 生成一张 A4 测试页（白底 + 黑框 + 粗横条），
 * 用来确认设备到底吃哪种光栅格式。 */
static int cmd_testpage(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli testpage <ip> [pwg|pcl|urf|urf-color] [dpi] [ipp|raw|lpd|both] [duplex]\n");
        return 1;
    }
    const char *ip = argv[2];
    uint32_t fmt = KP_FMT_PWG;
    int color = 0;
    if (argc > 3) {
        if (strcmp(argv[3], "pcl") == 0)
            fmt = KP_FMT_PCL5;
        else if (strcmp(argv[3], "urf") == 0)
            fmt = KP_FMT_URF;
        else if (strcmp(argv[3], "urf-color") == 0) {
            fmt = KP_FMT_URF;
            color = 1;
        } else if (strcmp(argv[3], "none") == 0) {
            fmt = KP_FMT_NONE;
        }
    }
    int dpi = argc > 4 ? atoi(argv[4]) : 300;
    uint8_t port = KP_PORT_IPP_631;
    if (argc > 5 && strcmp(argv[5], "raw") == 0)
        port = KP_PORT_RAW_9100;
    if (argc > 5 && strcmp(argv[5], "both") == 0)
        port |= KP_PORT_RAW_9100;
    if (argc > 5 && strcmp(argv[5], "lpd") == 0) {
        port = KP_PORT_LPD_515;
        const char *q = getenv("KP_LPD_QUEUE");
        kp_lpd_register(ip, (q && *q) ? q : "duerqxesz5090");
    }

    int w = dpi * 2480 / 300;
    int h = dpi * 3508 / 300;
    size_t n = (size_t)w * h * 4;
    unsigned char *rgba = malloc(n);
    if (!rgba) {
        fprintf(stderr, "内存不足\n");
        return 1;
    }
    memset(rgba, 0xFF, n);

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int edge = x < 20 || y < 20 || x >= w - 20 || y >= h - 20;
            int band = (y % 400) < 60 && y > 200 && y < h - 200;
            if (edge) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = p[1] = p[2] = 0;
            } else if (band) {
                /* 彩色模式下每条不同颜色，一眼能看出是彩色还是灰度 */
                static const unsigned char cols[5][3] = {
                    {255, 0, 0}, {0, 160, 0}, {0, 0, 255}, {0, 180, 200}, {200, 0, 200}
                };
                int idx = (y / 400) % 5;
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = cols[idx][0];
                p[1] = cols[idx][1];
                p[2] = cols[idx][2];
            }
        }
    }

    char err[192] = "";
    int duplex = argc > 6 && !strcmp(argv[6], "duplex");
    int rc = kp_print_rgba(ip, port, fmt, rgba, w, h, dpi, 1, duplex, color,
                           err, sizeof err);
    printf("rc=%d %s\n", rc, err);
    free(rgba);
    return rc == 0 ? 0 : 1;
}

/* 把测试页写成 URF 文件，用来离线核对编码。 */
static int cmd_urfdump(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli urfdump <文件> [color] [dpi] [宽度] [高度]\n");
        return 1;
    }
    int color = argc > 3 && strcmp(argv[3], "color") == 0;
    int dpi = argc > 4 ? atoi(argv[4]) : 300;
    int w = argc > 5 ? atoi(argv[5]) : dpi * 2480 / 300;
    int h = argc > 6 ? atoi(argv[6]) : dpi * 3508 / 300;

    size_t n = (size_t)w * h * 4;
    unsigned char *rgba = malloc(n);
    if (!rgba) {
        fprintf(stderr, "内存不足\n");
        return 1;
    }
    memset(rgba, 0xFF, n);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int edge = x < 20 || y < 20 || x >= w - 20 || y >= h - 20;
            int bar = (y % 400) < 40 && y > 200 && y < h - 200;
            if (edge || bar) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = p[1] = p[2] = 0;
            }
        }
    }

    if (color) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = (unsigned char)(x * 255 / w);
                p[1] = (unsigned char)(y * 255 / h);
                p[2] = 200;
            }
        }
    }

    /* 复用打印通道的编码，只把字节写进文件，用来离线核对。 */
    int rc = kp_urf_dump(argv[2], rgba, w, h, dpi, color);
    printf("rc=%d\n", rc);
    free(rgba);
    return rc == 0 ? 0 : 1;
}

/* 用 wprint 编码器把测试页写成 PWG/PCLm 文件，做离线回归。 */
static int cmd_wprintdump(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "用法: kpcli wprintdump <文件> <pwg|pclm> [color] [dpi] [宽度] [高度]\n");
        return 1;
    }
    int color = argc > 4 && strcmp(argv[4], "color") == 0;
    int dpi = argc > 5 ? atoi(argv[5]) : 300;
    int w = argc > 6 ? atoi(argv[6]) : dpi * 2480 / 300;
    int h = argc > 7 ? atoi(argv[7]) : dpi * 3508 / 300;

    size_t n = (size_t)w * h * 4;
    unsigned char *rgba = malloc(n);
    if (!rgba) {
        fprintf(stderr, "内存不足\n");
        return 1;
    }
    memset(rgba, 0xFF, n);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int edge = x < 20 || y < 20 || x >= w - 20 || y >= h - 20;
            int bar = (y % 400) < 40 && y > 200 && y < h - 200;
            if (edge || bar) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = p[1] = p[2] = 0;
            } else if (color) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = (unsigned char)(x * 255 / w);
                p[1] = (unsigned char)(y * 255 / h);
                p[2] = 200;
            }
        }
    }

    int rc = kp_wprint_dump(argv[2], argv[3], rgba, w, h, dpi, color);
    printf("rc=%d\n", rc);
    free(rgba);
    return rc == 0 ? 0 : 1;
}

/* 把测试页写成 PWG 文件，核对 1796 字节头。 */
static int cmd_pwgdump(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli pwgdump <文件> [dpi]\n");
        return 1;
    }
    int dpi = argc > 3 ? atoi(argv[3]) : 300;
    int w = dpi * 2480 / 300;
    int h = dpi * 3508 / 300;

    size_t n = (size_t)w * h * 4;
    unsigned char *rgba = malloc(n);
    if (!rgba) {
        fprintf(stderr, "内存不足\n");
        return 1;
    }
    memset(rgba, 0xFF, n);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int edge = x < 20 || y < 20 || x >= w - 20 || y >= h - 20;
            int bar = (y % 400) < 60 && y > 200 && y < h - 200;
            if (edge || bar) {
                unsigned char *p = rgba + ((size_t)y * w + x) * 4;
                p[0] = p[1] = p[2] = 0;
            }
        }
    }

    int rc = kp_pwg_dump(argv[2], rgba, w, h, dpi);
    printf("rc=%d\n", rc);
    free(rgba);
    return rc == 0 ? 0 : 1;
}

/* 从 9100 原样投递，PJL 里声明语言，用来验证不走 IPP 的老路。 */
static int cmd_print_raw(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "用法: kpcli print-raw <ip> <文件> <PDF|PCL|POSTSCRIPT>\n");
        return 1;
    }
    FILE *f = fopen(argv[3], "rb");
    if (!f) {
        fprintf(stderr, "打不开 %s\n", argv[3]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc((size_t)len);
    if (!buf || fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        free(buf);
        fprintf(stderr, "读文件失败\n");
        return 1;
    }
    fclose(f);

    int rc = kp_raw9100_send_file(argv[2], argv[4], buf, (size_t)len);
    printf("rc=%d\n", rc);
    free(buf);
    return rc == 0 ? 0 : 1;
}

static uint64_t fnv1a64(const unsigned char *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static int cmd_pdfinfo(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli pdfinfo <文件> [mem]\n");
        return 1;
    }
    char err[192] = "";
    kp_pdf_t *doc = NULL;
    if (argc > 3 && strcmp(argv[3], "mem") == 0) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) {
            fprintf(stderr, "无法打开: %s\n", argv[2]);
            return 1;
        }
        fseek(f, 0, SEEK_END);
        long len = ftell(f);
        fseek(f, 0, SEEK_SET);
        unsigned char *buf = len > 0 ? malloc((size_t)len) : NULL;
        if (!buf || (long)fread(buf, 1, (size_t)len, f) != len) {
            fclose(f);
            free(buf);
            fprintf(stderr, "无法打开: %s\n", argv[2]);
            return 1;
        }
        fclose(f);
        doc = kp_pdf_open_memory(buf, (size_t)len, err, sizeof err);
        free(buf);
    } else {
        doc = kp_pdf_open_file(argv[2], err, sizeof err);
    }
    if (!doc) {
        fprintf(stderr, "无法打开: %s\n", err);
        return 1;
    }
    int n = kp_pdf_page_count(doc);
    printf("pages=%d\n", n);
    for (int i = 0; i < n; i++) {
        double w = 0, h = 0;
        int rc = kp_pdf_page_size(doc, i, &w, &h);
        if (rc != 0) {
            kp_pdf_close(doc);
            fprintf(stderr, "page %d 尺寸读取失败: %d\n", i, rc);
            return 1;
        }
        printf("page %d %.2fx%.2fpt\n", i, w, h);
    }
    kp_pdf_close(doc);
    return 0;
}

static int pdf_render_common(kp_pdf_t *doc, int page, int dpi,
                             int max_w, int max_h, const char *out_path)
{
    unsigned char *rgb = NULL;
    int w = 0, h = 0;
    char err[192] = "";
    int rc;
    if (max_w > 0)
        rc = kp_pdf_render_rgb_fit(doc, page, max_w, max_h, &rgb, &w, &h,
                                   err, sizeof err);
    else
        rc = kp_pdf_render_rgb(doc, page, dpi, &rgb, &w, &h, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "渲染失败 rc=%d %s\n", rc, err);
        return 1;
    }
    size_t bytes = (size_t)w * (size_t)h * 3;
    printf("%dx%d bytes=%zu fnv64=%016llx\n", w, h, bytes,
           (unsigned long long)fnv1a64(rgb, bytes));
    if (out_path) {
        FILE *f = fopen(out_path, "wb");
        if (!f) {
            fprintf(stderr, "写文件失败: %s\n", out_path);
            free(rgb);
            return 1;
        }
        size_t wrote = fwrite(rgb, 1, bytes, f);
        fclose(f);
        if (wrote != bytes) {
            fprintf(stderr, "写文件不完整: %s\n", out_path);
            free(rgb);
            return 1;
        }
    }
    free(rgb);
    return 0;
}

static int cmd_pdfrender(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr,
                "用法: kpcli pdfrender <文件> <页码> <dpi> [输出.rgb]\n"
                "      kpcli pdfrender <文件> <页码> fit <最大宽> <最大高> [输出.rgb]\n");
        return 1;
    }
    char err[192] = "";
    kp_pdf_t *doc = kp_pdf_open_file(argv[2], err, sizeof err);
    if (!doc) {
        fprintf(stderr, "无法打开: %s\n", err);
        return 1;
    }
    int page = atoi(argv[3]);
    int rc;
    if (strcmp(argv[4], "fit") == 0) {
        if (argc < 7) {
            kp_pdf_close(doc);
            fprintf(stderr, "fit 需要最大宽和最大高\n");
            return 1;
        }
        int mw = atoi(argv[5]), mh = atoi(argv[6]);
        const char *out = argc > 7 ? argv[7] : NULL;
        rc = pdf_render_common(doc, page, 0, mw, mh, out);
    } else {
        int dpi = atoi(argv[4]);
        const char *out = argc > 5 ? argv[5] : NULL;
        rc = pdf_render_common(doc, page, dpi, 0, 0, out);
    }
    kp_pdf_close(doc);
    return rc;
}

int main(int argc, char **argv)
{
    const char *logp = getenv("KP_LOG");
    if (logp && *logp) kp_log_enable(logp);
    if (argc < 2) {
        fprintf(stderr,
                "用法: kpcli scan [a.b.c.0/24] | kpcli probe <ip>\n"
                "      kpcli probe-dev <ip> <631|9100|515|both> [pdl] [rp]\n"
                "      kpcli mdnsquery\n"
                "      kpcli plan <631|9100|lpd|both|...> <formats> [learned]\n"
                "      kpcli lpd-send <ip> <queue> <文件>\n"
                "      kpcli circuit-probe <ip> [timeout_ms]\n"
                "      kpcli scan-cap <ip>\n"
                "      kpcli scan-run <ip> [platen|adf|adf-duplex] [dpi] [outdir]\n"
                "      kpcli print <ip> <文件> [mime] [copies] [probe]\n"
                "      kpcli print-raw <ip> <文件> <PDF|PCL|POSTSCRIPT>\n"
                "      kpcli testpage <ip> [pwg|pcl|urf|urf-color] [dpi] [ipp|raw|lpd|both] [duplex]\n"
                "      kpcli urfdump <文件> [color] [dpi] [w] [h]\n"
                "      kpcli wprintdump <文件> <pwg|pclm> [color] [dpi] [w] [h]\n"
                "      kpcli pwgdump <文件> [dpi]\n"
                "      kpcli pdfinfo <文件>\n"
                "      kpcli pdfrender <文件> <页码> <dpi> [输出.rgb]\n"
                "      kpcli pdfrender <文件> <页码> fit <最大宽> <最大高> [输出.rgb]\n");
        return 1;
    }
    if (strcmp(argv[1], "scan") == 0)
        return cmd_scan(argc, argv);
    if (strcmp(argv[1], "probe") == 0)
        return cmd_probe(argc, argv);
    if (strcmp(argv[1], "probe-dev") == 0)
        return cmd_probe_dev(argc, argv);
    if (strcmp(argv[1], "mdnsquery") == 0)
        return cmd_mdnsquery();
    if (strcmp(argv[1], "plan") == 0)
        return cmd_plan(argc, argv);
    if (strcmp(argv[1], "lpd-send") == 0)
        return cmd_lpd_send(argc, argv);
    if (strcmp(argv[1], "circuit-probe") == 0)
        return cmd_circuit_probe(argc, argv);
    if (strcmp(argv[1], "scan-cap") == 0)
        return cmd_scan_cap(argc, argv);
    if (strcmp(argv[1], "scan-run") == 0)
        return cmd_scan_run(argc, argv);
    if (strcmp(argv[1], "print") == 0)
        return cmd_print(argc, argv);
    if (strcmp(argv[1], "print-raw") == 0)
        return cmd_print_raw(argc, argv);
    if (strcmp(argv[1], "testpage") == 0)
        return cmd_testpage(argc, argv);
    if (strcmp(argv[1], "urfdump") == 0)
        return cmd_urfdump(argc, argv);
    if (strcmp(argv[1], "wprintdump") == 0)
        return cmd_wprintdump(argc, argv);
    if (strcmp(argv[1], "pwgdump") == 0)
        return cmd_pwgdump(argc, argv);
    if (strcmp(argv[1], "pdfinfo") == 0)
        return cmd_pdfinfo(argc, argv);
    if (strcmp(argv[1], "pdfrender") == 0)
        return cmd_pdfrender(argc, argv);
    fprintf(stderr, "未知子命令: %s\n", argv[1]);
    return 1;
}
