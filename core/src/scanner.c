#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <string.h>
#include <strings.h>

/* 只读探测：GET 状态端点不会走纸。
 * 绝不能用 POST /eSCL/ScanJobs —— 那是真正开始扫描的调用。
 *
 * 降级顺序（命中即停，省时间）：
 *   https 443 /eSCL/ScannerStatus     -> KP_SCAN_ESCL_TLS
 *   http   80 /eSCL/ScannerStatus     -> KP_SCAN_ESCL
 *   http   80 /eSCL/ScannerCapabilities
 *   http   80 /Scan/Status (Brother)  -> KP_SCAN_BROTHER
 *   https 443 /Scan/Status
 * 没有 OpenSSL 的构建会跳过 443，只走 80。
 */

typedef struct {
    const char *path;
    const char *marker;
} probe_path_t;

static int hit(int status, const char *body, const char *marker)
{
    if (status == 200)
        return body && strcasestr(body, marker) != NULL;
    /* 端点存在但被认证挡住，同样说明有扫描单元。 */
    return status == 401 || status == 403;
}

static int try_plain(const char *ip, const char *path, const char *marker, int timeout_ms)
{
    int status = 0;
    kp_buf_t body = {0};
    if (kp_http_get(ip, 80, path, timeout_ms, &status, &body) != 0) {
        kp_buf_free(&body);
        return 0;
    }
    int ok = hit(status, body.p, marker);
    kp_buf_free(&body);
    return ok;
}

static int try_tls(const char *ip, const char *path, const char *marker, int timeout_ms)
{
    if (!kp_tls_available())
        return 0;
    int status = 0;
    kp_buf_t body = {0};
    if (kp_http_get_tls(ip, 443, path, timeout_ms, &status, &body) != 0) {
        kp_buf_free(&body);
        return 0;
    }
    int ok = hit(status, body.p, marker);
    kp_buf_free(&body);
    return ok;
}

uint8_t kp_scanner_probe(const char *ip, int timeout_ms)
{
    if (!ip || !*ip)
        return KP_SCAN_NONE;
    if (timeout_ms <= 0)
        timeout_ms = 900;

    uint8_t found = KP_SCAN_NONE;

    if (try_tls(ip, "/eSCL/ScannerStatus", "ScannerStatus", timeout_ms))
        found |= KP_SCAN_ESCL_TLS;

    if (!(found & KP_SCAN_ESCL_TLS)) {
        if (try_plain(ip, "/eSCL/ScannerStatus", "ScannerStatus", timeout_ms))
            found |= KP_SCAN_ESCL;
        else if (try_plain(ip, "/eSCL/ScannerCapabilities", "ScannerCapabilities", timeout_ms))
            found |= KP_SCAN_ESCL;
    }

    if (!(found & (KP_SCAN_ESCL | KP_SCAN_ESCL_TLS))) {
        if (try_plain(ip, "/Scan/Status", "ScanStatus", timeout_ms))
            found |= KP_SCAN_BROTHER;
        else if (try_tls(ip, "/Scan/Status", "ScanStatus", timeout_ms))
            found |= KP_SCAN_BROTHER;
    }

    return found;
}
