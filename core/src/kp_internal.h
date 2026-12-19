#ifndef KP_INTERNAL_H
#define KP_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include "../include/mikuprint.h"

#define KP_MAX_DEV 128
#define KP_IO_TIMEOUT 3000

long long kp_now_ms(void);
int kp_str_eqi(const char *a, const char *b);
void kp_trim(char *s);
int kp_ip4_parse(const char *s, uint32_t *out);
void kp_ip4_format(uint32_t ip, char *buf, size_t n);

/* Growable byte buffer. */
typedef struct {
    char  *p;
    size_t len, cap;
} kp_buf_t;

void kp_buf_free(kp_buf_t *b);
int  kp_buf_add(kp_buf_t *b, const void *data, size_t n);
int  kp_buf_adds(kp_buf_t *b, const char *s);
int  kp_buf_addf(kp_buf_t *b, const char *fmt, ...);

/* Decode a Transfer-Encoding: chunked body in place. Returns 0 on success. */
int  kp_dechunk(kp_buf_t *b);

/* TCP helpers. */
int  kp_tcp_connect(const char *ip, int port, int timeout_ms);
int  kp_tcp_send_all(int fd, const void *data, size_t n);
/* Reads until EOF or timeout; returns bytes read or -1. */
long kp_tcp_read_all(int fd, kp_buf_t *out, int timeout_ms);
/* 同上，但收到 Content-Length / chunked 结尾就返回，不等 keep-alive 断开。 */
long kp_tcp_read_http(int fd, kp_buf_t *out, int timeout_ms);

/* MD5 (RFC 1321). */
void kp_md5(const void *data, size_t n, unsigned char out[16]);
void kp_md5_hex(const char *s, char out[33]);

/* IPP 端口：默认 631；测试可用 KP_IPP_PORT 覆盖。 */
int kp_ipp_port(void);
/* Raw 9100 端口：默认 9100；测试可用 KP_RAW_PORT 覆盖。 */
int kp_raw_port(void);

/* 构造 mDNS PTR 查询报文，问题项始终带 QU（单播回复）位。 */
int kp_mdns_build_query(uint8_t *buf, size_t cap);

/* mDNS: collect devices from answers without requiring a prior port scan. */
int kp_mdns_discover(kp_discovered_device_t *out, int max, int listen_ms);
/* Legacy helper kept for callers that already have a slot array. */
void kp_mdns_collect(kp_discovered_device_t *list, int n, int listen_ms);

/* 排障日志：开关在 log.c，未打开时是空操作。 */
int  kp_log_active(void);
void kp_log_line(const char *fmt, ...);
void kp_wprint_log(const char *tag, const char *fmt, ...);
void kp_log_blob(const char *tag, const void *data, size_t n);

/* 能力合并（caps.c）。 */
void kp_cap_profile_merge(kp_device_profile_t *dst,
                          const kp_device_profile_t *src, uint8_t source);
void kp_cap_derive_flags(kp_device_profile_t *p);
void kp_cap_cache_set_lpd(const char *ip, const char *queue);

/* IPP. */
int kp_ipp_get_attributes(const char *ip, int timeout_ms,
                          kp_device_profile_t *out);
int kp_ipp_get_attributes_path(const char *ip, const char *path, int timeout_ms,
                               kp_device_profile_t *out);
int kp_ipp_state_only(const char *ip, int timeout_ms,
                      char *status, size_t status_sz,
                      uint8_t *accepting);

/* 调试：把 RGBA 页编码成 PWG 落盘（kpcli pwgdump 用）。 */
int kp_pwg_dump(const char *path, const uint8_t *rgba, int width, int height, int dpi);

/* 调试：把 RGBA 页编码成 URF 落盘（kpcli urfdump 用）。 */
int kp_urf_dump(const char *path, const uint8_t *rgba, int width, int height,
                int dpi, int color);

/* 调试：用 wprint 的 PWG / PCLm 编码器把 RGBA 落盘。 */
int kp_wprint_encode_rgba(uint32_t fmt, const uint8_t *rgba, int width, int height,
                          int dpi, int copies, int duplex, int color, kp_buf_t *out);
int kp_wprint_encode_pages(uint32_t fmt, const uint8_t *const *pages, int page_count,
                           int width, int height, int dpi, int copies, int duplex,
                           int color, const char *media, kp_buf_t *out);
int kp_wprint_dump(const char *path, const char *fmt, const uint8_t *rgba,
                   int width, int height, int dpi, int color);

/* 调试：把文件原样从 9100 发送，PJL 指定语言（PDF/PCL/...）。 */
int kp_raw9100_send_file(const char *ip, const char *lang,
                         const uint8_t *data, size_t len);

/* Raw 9100 PJL probe. */
uint32_t kp_parse_pdl_formats(const char *pdl);
int kp_raw9100_probe_ex(const char *ip, const char *mdns_pdl, int timeout_ms,
                        char *model, size_t model_sz, uint32_t *formats,
                        uint8_t *format_source,
                        int32_t *state, char *state_msg, size_t state_sz);
int kp_raw9100_probe(const char *ip, const char *mdns_pdl, int timeout_ms,
                     char *model, size_t model_sz,
                     uint32_t *formats,
                     int32_t *state, char *state_msg, size_t state_sz);

/* 二进制安全的 HTTP/1.1 请求。headers/out_body 可为 NULL。
 * 自动解 Transfer-Encoding: chunked（eSCL 取图是 chunked）。
 * 返回 0 成功；-1 连不上（一个字节都没发出去）；-2 连上了但请求没写干净；
 * -3 请求发出去了却没收到任何回执。后两种情况下对端可能已经收下这份作业，
 * 调用方据此决定能不能换通道重发。 */
int kp_http_request(const char *ip, int port, const char *method, const char *path,
                    const char *ctype, const void *body, size_t body_len,
                    int timeout_ms, int *status_out,
                    kp_buf_t *headers, kp_buf_t *out_body);

/* 只读 GET，探测阶段用；绝不 POST。 */
int kp_http_get(const char *ip, int port, const char *path, int timeout_ms,
                int *status_out, kp_buf_t *body);

/* Same over TLS (443). Returns -1 when built without OpenSSL. */
int kp_http_get_tls(const char *ip, int port, const char *path, int timeout_ms,
                    int *status_out, kp_buf_t *body);
int kp_tls_available(void);

/* 运行时格式负缓存（quirk.c）。 */
void     kp_quirk_reject_format(const char *ip, const char *uuid, uint32_t fmt_bit);
uint32_t kp_quirk_rejected_mask(const char *ip, const char *uuid);
void     kp_quirk_clear(const char *ip, const char *uuid);

/* 文档准备与 MuPDF Raw 编码器（docprep.c）。 */
int kp_docprep_pages_to_pdf(const uint8_t *const *pages, int page_count,
                            int width, int height, int dpi, int color,
                            const char *media, const char *out_path,
                            char *err, size_t errsz);
int kp_docprep_pages_to_pdf_buf(const uint8_t *const *pages, int page_count,
                                int width, int height, int dpi, int color,
                                const char *media, kp_buf_t *out,
                                char *err, size_t errsz);
int kp_encode_pcl_mupdf(const uint8_t *const *pages, int page_count,
                        int width, int height, int dpi, int copies,
                        int duplex, int color, const char *media,
                        kp_buf_t *out);
int kp_encode_ps_mupdf(const uint8_t *const *pages, int page_count,
                       int width, int height, int dpi, int copies,
                       int color, kp_buf_t *out);

#endif
