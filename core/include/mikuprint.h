/*
 * mikuprint - LAN printer discovery and printing
 * Copyright (C) 2026 Dai2010
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */
#ifndef MIKUPRINT_H
#define MIKUPRINT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ports are aggregated per IP: one device, one entry, both ports in the mask. */
enum {
    KP_PORT_NONE     = 0,
    KP_PORT_IPP_631  = 1 << 0,
    KP_PORT_RAW_9100 = 1 << 1,
    KP_PORT_HTTP     = 1 << 2,  /* 只为发现「只有扫描单元」的设备 */
    KP_PORT_LPD_515  = 1 << 3
};

enum {
    KP_FMT_NONE = 0,
    KP_FMT_URF  = 1 << 0,
    KP_FMT_PWG  = 1 << 1,
    KP_FMT_PCLM = 1 << 2,
    KP_FMT_PDF  = 1 << 3,
    KP_FMT_PCL6 = 1 << 4,
    KP_FMT_PCL5 = 1 << 5,
    KP_FMT_HBP  = 1 << 6,
    KP_FMT_PS   = 1 << 7
};

/* Scanner capability bits. Detection is read-only: only GET on the status
 * endpoints, never POST to ScanJobs, so the carriage never moves. */
enum {
    KP_SCAN_NONE     = 0,
    KP_SCAN_ESCL     = 1 << 0,  /* AirScan over http: /eSCL/ScannerStatus */
    KP_SCAN_STATUS   = 1 << 1,  /* GET /Scan/Status, vendor endpoint */
    KP_SCAN_WSD      = 1 << 2,  /* _scantype._tcp, mDNS only */
    KP_SCAN_ESCL_TLS = 1 << 3   /* eSCL reachable over https 443 */
};

typedef enum {
    KP_DUPLEX_UNKNOWN      = 0,
    KP_DUPLEX_SIMPLEX_ONLY = 1,
    KP_DUPLEX_SUPPORTED    = 2
} kp_duplex_t;

typedef enum {
    KP_COLOR_UNKNOWN = 0,
    KP_COLOR_MONO    = 1,
    KP_COLOR_COLOR   = 2
} kp_color_t;

/* Capability field source; larger value wins during merge. */
enum {
    KP_CAP_SRC_NONE    = 0,
    KP_CAP_SRC_HISTORY = 1,
    KP_CAP_SRC_PJL     = 2,
    KP_CAP_SRC_1284    = 3,
    KP_CAP_SRC_MDNS    = 4,
    KP_CAP_SRC_IPP     = 5
};

/* Stage 1 output. */
typedef struct {
    char    ip[46];
    char    name[128];      /* empty -> UI shows the untitled placeholder */
    char    uuid[64];
    uint8_t open_ports;     /* KP_PORT_* */
    char    mdns_pdl[256];  /* pdl= from mDNS TXT */
    char    mdns_ty[128];   /* ty= from mDNS TXT */
    uint8_t is_cups;        /* 631 only and speaks CUPS -> hidden by default */
    uint8_t scan_protocols; /* KP_SCAN_*, 0 when the device has no scanner */
    char    mdns_rp[128];   /* rp= from mDNS TXT (IPP resource path) */
    char    mdns_note[128]; /* note= from mDNS TXT */
    char    mdns_product[128]; /* product= from mDNS TXT */
    char    mdns_adminurl[128]; /* adminurl= from mDNS TXT */
    char    lpd_queue[128];    /* _printer._tcp rp= (LPD 515 queue) */
} kp_discovered_device_t;

/* Stage 2 output. */
typedef struct {
    char        ip[46];
    char        name[128];
    char        uuid[64];
    char        model[128];
    uint8_t     open_ports;
    uint8_t     usable_protocols;
    uint8_t     preferred_protocol;
    uint32_t    supported_formats;
    kp_duplex_t duplex;
    kp_color_t  color;
    char        status[192];   /* printer-state-reasons, comma joined */
    uint8_t     accepting_jobs;
    uint8_t     color_declared; /* device claims colour support */
    uint8_t     scan_protocols; /* KP_SCAN_*, 0 when no scanner */
    int32_t     state;          /* IPP printer-state: 3 idle, 4 printing, 5 stopped */
    char        state_message[128];
    /* Extended capability model (appended for ABI-compatible growth). */
    char        media_default[64];
    char        media_sizes[8][40];
    char        media_types[8][40];
    char        media_trays[8][40];
    char        color_modes[6][24];
    char        sides[6][24];
    int32_t     resolutions[10];
    int32_t     print_qualities[4];
    int32_t     max_copies;
    uint8_t     media_size_count;
    uint8_t     media_type_count;
    uint8_t     media_tray_count;
    uint8_t     color_mode_count;
    uint8_t     sides_count;
    uint8_t     resolution_count;
    uint8_t     print_quality_count;
    uint8_t     borderless;
    uint8_t     can_print_pdf;
    uint8_t     can_print_pclm;
    uint8_t     can_print_pwg;
    uint8_t     can_print_urf;
    uint8_t     can_print_pcl5;
    uint8_t     can_print_pcl6;
    uint8_t     can_print_ps;
    char        ipp_path[128];
    char        mdns_pdl[256];
    char        fail_reason[192];
    uint8_t     format_source;
    uint8_t     color_source;
    uint8_t     duplex_source;
    uint8_t     media_source;
    uint8_t     state_source;
    uint8_t     rp_source;
    uint8_t     ipp_version_major;
    uint8_t     ipp_version_minor;
    char        lpd_queue[128];
} kp_device_profile_t;

/* Merge a device-declared format mask into a profile with source precedence.
 * Empty masks never overwrite an existing declaration. */
void kp_cap_merge_formats(kp_device_profile_t *p, uint32_t formats, uint8_t source);
const char *kp_cap_source_name(uint8_t source);

/* Remember the latest merged capability profile in-process (keyed by IP/UUID). */
void kp_cap_cache_store(const kp_device_profile_t *p);
int  kp_cap_cache_get(const char *id, kp_device_profile_t *out);

/* Pure planning layer for non-IPP transports (raw 9100, later LPD/WSD).
 * IPP 631 format selection and job flow belong to the embedded wprint engine. */
enum { KP_TRANSPORT_IPP = 0, KP_TRANSPORT_RAW = 1, KP_TRANSPORT_LPD = 2 };

typedef struct {
    uint32_t format;
    uint8_t  transport;
} kp_print_candidate_t;

typedef struct {
    kp_print_candidate_t items[10];
    int  count;
    char error[192];
} kp_print_plan_t;

void kp_plan_print(const kp_device_profile_t *caps, uint8_t protocol,
                   uint32_t formats, uint32_t learned_format,
                   kp_print_plan_t *out);

typedef void (*kp_progress_fn)(int scanned, int total, void *ud);
typedef void (*kp_found_fn)(const kp_discovered_device_t *dev, void *ud);

/* Derive the local /24 prefix as "a.b.c.0/24" into buf. Returns 0 on success. */
int kp_local_subnet(char *buf, size_t n);

/* Stage 1: discover IPP, Raw, LPD and HTTP. Never writes to 9100 or 515. */
int kp_scan_lan(const char *subnet, int timeout_ms,
                kp_discovered_device_t *out, int max,
                kp_progress_fn fn, void *ud);

/* Same scan, plus an incremental callback for each device as it is confirmed.
 * The callback runs synchronously on the scanning thread. */
int kp_scan_lan_ex(const char *subnet, int timeout_ms,
                   kp_discovered_device_t *out, int max,
                   kp_found_fn on_found, kp_progress_fn fn, void *ud);

/* Merge two discovery lists by IP and non-empty UUID, preserving saved fields. */
int kp_merge_discovered(kp_discovered_device_t *out, int max,
                        const kp_discovered_device_t *a, int na,
                        const kp_discovered_device_t *b, int nb);

/* Stage 2: probe 631 and 9100 concurrently for one device. */
int kp_probe_device(const kp_discovered_device_t *dev, int timeout_ms,
                    kp_device_profile_t *out);

/* Probe a manually entered IP: detect open ports read-only, then run the
 * normal concurrent IPP / raw probe. */
int kp_probe_address(const char *ip, int timeout_ms, kp_device_profile_t *out);
int kp_refresh_device(const kp_discovered_device_t *saved, int timeout_ms,
                      kp_device_profile_t *out);

/* Stage 2 split, so the UI can show one row per step. */
int kp_probe_ipp(const char *ip, int timeout_ms, kp_device_profile_t *out);
int kp_probe_raw(const char *ip, const char *mdns_pdl, int timeout_ms,
                 char *model, size_t model_sz, uint32_t *formats,
                 int32_t *state, char *state_msg, size_t state_sz);

/* Scanner detection. Read-only GETs, safe to call during discovery.
 * Returns a KP_SCAN_* mask, 0 when nothing answered. */
uint8_t kp_scanner_probe(const char *ip, int timeout_ms);

/* ---- 扫描取图（eSCL / AirScan）---- */

enum {
    KP_SRC_PLATEN      = 0,   /* 平板 */
    KP_SRC_ADF_SIMPLEX = 1,   /* 送稿器单面 */
    KP_SRC_ADF_DUPLEX  = 2    /* 送稿器双面 */
};

enum {
    KP_SCANCOLOR_RGB  = 0,
    KP_SCANCOLOR_GRAY = 1,
    KP_SCANCOLOR_BW   = 2
};

/* eSCL ScannerCapabilities 摘要。平板与送稿器都来自设备自述。 */
typedef struct {
    uint8_t  has_platen;
    uint8_t  has_adf_simplex;
    uint8_t  has_adf_duplex;
    uint8_t  has_rgb;
    uint8_t  has_gray;
    uint8_t  has_bw;
    int32_t  max_width;        /* 扫描区域，单位 1/300 英寸 */
    int32_t  max_height;
    uint8_t  resolution_count;
    uint16_t resolutions[8];   /* 升序，单位 dpi */
} kp_scanner_caps_t;

/* GET /eSCL/ScannerCapabilities。只读，不会走纸。 */
int kp_scanner_capabilities(const char *ip, int timeout_ms, kp_scanner_caps_t *out);

/* POST /eSCL/ScanJobs，真正开始一页扫描（平板）或整叠扫描（送稿器）。
 * job_path 回填作业路径，后续交给 kp_scan_next。返回 0 成功。 */
int kp_scan_begin(const char *ip, uint8_t source, uint8_t color, int dpi,
                  int width_300, int height_300,
                  char *job_path, size_t job_sz, char *err, size_t errsz);

/* GET <job>/NextDocument，把一页写进 <dir>/page-<index>.<ext>。
 * 返回 1 取到一页（路径写入 saved），0 作业已结束，-1 出错。 */
int kp_scan_next(const char *ip, const char *job_path, const char *dir,
                 int index, char *saved, size_t saved_sz,
                 char *err, size_t errsz);

/* Printing. rgba is width*height*4 bytes, 8 bits per channel.
 * protocol/formats come from the probed profile; the encoder is chosen from
 * what the device itself declared. color=1 只有 URF 支持（24 位 sRGB），
 * 其它格式会按黑白抖动发送。Returns 0 on success. */
int kp_print_rgba(const char *ip, uint8_t protocol, uint32_t formats,
                  const uint8_t *rgba, int width, int height, int dpi,
                  int copies, int duplex, int color,
                  char *err, size_t errsz);

/* Scaling mode for printing. */
enum {
    KP_SCALE_FIT    = 0,  /* 等比适应纸张（默认，完整显示不裁切） */
    KP_SCALE_ACTUAL = 1,  /* 按原始物理尺寸 1:1 居中 */
    KP_SCALE_FILL   = 2   /* 等比铺满整页 */
};

/* Only this failure permits retrying the entire document as raster. */
enum { KP_PRINT_CAN_FALLBACK = -4 };

/* Extended single-page RGBA print with explicit IPP media name (e.g.
 * "iso_a4_210x297mm", NULL to infer), scale_mode (KP_SCALE_*), and borderless. */
int kp_print_rgba_ex(const char *ip, uint8_t protocol, uint32_t formats,
                     const uint8_t *rgba, int width, int height, int dpi,
                     int copies, int duplex, int color,
                     const char *media, int scale_mode, int borderless,
                     char *err, size_t errsz);

/* Multi-page RGBA print in a single job so hardware auto-duplex flips sheets
 * properly. All pages share width x height x dpi. */
int kp_print_pages_ex(const char *ip, uint8_t protocol, uint32_t formats,
                      const uint8_t *const *pages, int page_count,
                      int width, int height, int dpi,
                      int copies, int duplex, int color,
                      const char *media, int scale_mode, int borderless,
                      char *err, size_t errsz);

/* Original PDF passthrough. */
int kp_print_document(const char *ip, const char *mime,
                      const uint8_t *data, size_t len,
                      int copies, int duplex, char *err, size_t errsz);

/* Extended passthrough with explicit IPP media name, scale_mode, and borderless. */
int kp_print_document_ex(const char *ip, const char *mime,
                         const uint8_t *data, size_t len,
                         int copies, int duplex,
                         const char *media, int scale_mode, int borderless,
                         char *err, size_t errsz);

/* LPD 515（RFC 1179）最小可靠子集：队列 → 控制文件 → 数据文件。 */
int kp_lpd_port(void);
int kp_lpd_send_file(const char *ip, const char *queue,
                     const uint8_t *data, size_t len, int timeout_ms,
                     char *err, size_t errsz);
void kp_lpd_register(const char *ip, const char *queue);
int kp_mdns_lpd_queue(const char *ip, char *queue, size_t n, int listen_ms);

/* 631 健康熔断：失败后在冷却期内跳过 IPP，成功一次即清零。 */
void kp_ipp_health_ok(const char *ip);
void kp_ipp_health_fail(const char *ip);
int  kp_ipp_circuit_open(const char *ip);

/* ---- PDF 渲染（内嵌 MuPDF）---- */

enum {
    KP_PDF_ERR_ARGS      = -1,  /* 参数为空或越界 */
    KP_PDF_ERR_OPEN      = -2,  /* 文件打不开 */
    KP_PDF_ERR_FORMAT    = -3,  /* 不是 PDF / 损坏 / 没有页面 */
    KP_PDF_ERR_ENCRYPTED = -4,  /* 加密且需要口令 */
    KP_PDF_ERR_PAGE      = -5,  /* 页号越界 */
    KP_PDF_ERR_RENDER    = -6   /* 渲染失败，含尺寸过大或内存不足 */
};

typedef struct kp_pdf kp_pdf_t;

/* 成功返回文档句柄；失败返回 NULL 并在 err 写原因。
 * kp_pdf_open_memory 会复制一份数据，调用方随后可释放原缓冲。 */
kp_pdf_t *kp_pdf_open_file(const char *path, char *err, size_t errsz);
kp_pdf_t *kp_pdf_open_memory(const void *data, size_t len,
                             char *err, size_t errsz);
void kp_pdf_close(kp_pdf_t *doc);

int kp_pdf_page_count(const kp_pdf_t *doc);

/* 第 index 页（0 起）显示尺寸，单位 pt（1/72 英寸），已计入页面旋转。 */
int kp_pdf_page_size(kp_pdf_t *doc, int index, double *w_pt, double *h_pt);

/* 第 index 页按 dpi 渲染为 8 位 sRGB，3 字节/像素，*out_rgb 由调用方 free()。 */
int kp_pdf_render_rgb(kp_pdf_t *doc, int index, int dpi,
                      uint8_t **out_rgb, int *width, int *height,
                      char *err, size_t errsz);

/* 同上去等比缩放，使输出不超过 max_w x max_h 像素。 */
int kp_pdf_render_rgb_fit(kp_pdf_t *doc, int index, int max_w, int max_h,
                          uint8_t **out_rgb, int *width, int *height,
                          char *err, size_t errsz);

/* 排障日志：传入路径即打开（追加写），传 NULL 关闭。打开后每个 HTTP /
 * 9100 请求与回复都会记进去，正文只保留头 512 / 尾 128 字节。 */
int  kp_log_enable(const char *path);
void kp_log_disable(void);

/* Human readable helpers. */
const char *kp_format_name(uint32_t bit);
void kp_formats_to_string(uint32_t mask, char *buf, size_t n);
const char *kp_protocol_name(uint8_t port_bit);

#ifdef __cplusplus
}
#endif
#endif
