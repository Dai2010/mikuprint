#define _POSIX_C_SOURCE 200809L
#include "../core/include/mikuprint.h"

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

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr,
                "用法: kpcli scan [a.b.c.0/24] | kpcli probe <ip>\n"
                "      kpcli scan-cap <ip>\n"
                "      kpcli scan-run <ip> [platen|adf|adf-duplex] [dpi] [outdir]\n");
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
    fprintf(stderr, "未知子命令: %s\n", argv[1]);
    return 1;
}
