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
    printf("%-16s  ports=%s%s%s  scan=%s  name=%s\n", d->ip,
           (d->open_ports & KP_PORT_IPP_631) ? "631 " : "",
           (d->open_ports & KP_PORT_RAW_9100) ? "9100 " : "",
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

static int cmd_probe(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli probe <ip>\n");
        return 1;
    }
    kp_discovered_device_t d;
    memset(&d, 0, sizeof d);
    snprintf(d.ip, sizeof d.ip, "%s", argv[2]);
    d.open_ports = KP_PORT_IPP_631 | KP_PORT_RAW_9100;

    kp_device_profile_t p;
    int rc = kp_probe_device(&d, 4000, &p);
    char fmt[128];
    kp_formats_to_string(p.supported_formats, fmt, sizeof fmt);

    printf("rc=%d\n", rc);
    printf("ip        : %s\n", p.ip);
    printf("name      : %s\n", p.name[0] ? p.name : "未命名设备");
    printf("model     : %s\n", p.model);
    printf("uuid      : %s\n", p.uuid);
    printf("usable    : %s%s\n",
           (p.usable_protocols & KP_PORT_IPP_631) ? "IPP(631) " : "",
           (p.usable_protocols & KP_PORT_RAW_9100) ? "Raw(9100)" : "");
    printf("preferred : %s\n", kp_protocol_name(p.preferred_protocol));
    printf("formats   : %s\n", fmt);
    printf("duplex    : %d\n", (int)p.duplex);
    printf("color     : %d\n", (int)p.color);
    printf("status    : %s\n", p.status);
    printf("state     : %d %s\n", (int)p.state, p.state_message);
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
        fprintf(stderr, "用法: kpcli print <ip> <文件> [mime]\n");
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
    int rc = kp_print_document(argv[2], mime, buf, (size_t)len, 1, 0, err, sizeof err);
    printf("rc=%d %s\n", rc, err);
    free(buf);
    return rc == 0 ? 0 : 1;
}

/* 生成一张 A4 测试页（白底 + 黑框 + 粗横条），
 * 用来确认设备到底吃哪种光栅格式。 */
static int cmd_testpage(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli testpage <ip> [pwg|pcl|urf|urf-color] [dpi] [ipp|raw]\n");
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
        }
    }
    int dpi = argc > 4 ? atoi(argv[4]) : 300;
    uint8_t port = KP_PORT_IPP_631;
    if (argc > 5 && strcmp(argv[5], "raw") == 0)
        port = KP_PORT_RAW_9100;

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
    int rc = kp_print_rgba(ip, port, fmt, rgba, w, h, dpi, 1, 0, color,
                           err, sizeof err);
    printf("rc=%d %s\n", rc, err);
    free(rgba);
    return rc == 0 ? 0 : 1;
}

/* 把测试页写成 URF 文件，用来离线核对编码。 */
static int cmd_urfdump(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: kpcli urfdump <文件> [color]\n");
        return 1;
    }
    int color = argc > 3 && strcmp(argv[3], "color") == 0;
    int dpi = argc > 4 ? atoi(argv[4]) : 300;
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

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr,
                "用法: kpcli scan [a.b.c.0/24] | kpcli probe <ip>\n"
                "      kpcli scan-cap <ip>\n"
                "      kpcli scan-run <ip> [platen|adf|adf-duplex] [dpi] [outdir]\n"
                "      kpcli print <ip> <文件> [mime]\n"
                "      kpcli print-raw <ip> <文件> <PDF|PCL|POSTSCRIPT>\n"
                "      kpcli testpage <ip> [pwg|pcl|urf|urf-color] [dpi]\n"
                "      kpcli urfdump <文件> [color]\n"
                "      kpcli pwgdump <文件> [dpi]\n");
        return 1;
    }
    if (strcmp(argv[1], "scan") == 0)
        return cmd_scan(argc, argv);
    if (strcmp(argv[1], "probe") == 0)
        return cmd_probe(argc, argv);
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
    if (strcmp(argv[1], "pwgdump") == 0)
        return cmd_pwgdump(argc, argv);
    fprintf(stderr, "未知子命令: %s\n", argv[1]);
    return 1;
}
