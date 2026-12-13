#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <string.h>
#include <strings.h>

/* 只读探测：GET 状态端点不会走纸。
 * 千万不能 POST /eSCL/ScanJobs —— 那是真正开始扫描的调用。
 *
 * 判定依据：
 *   /eSCL/ScannerStatus       -> AirScan / eSCL (HP, Canon, Epson, Brother 新固件)
 *   /eSCL/ScannerCapabilities -> 同上，附带分辨率与格式
 *   /Scan/Status              -> Brother 旧口径
 * 401 也算存在：端点被认证挡住，但服务确实在那儿。
 */
typedef struct {
    const char *path;
    uint8_t     bit;
    const char *marker;  /* 200 时正文里应出现的关键字，NULL 表示不检查 */
} scan_endpoint;

static const scan_endpoint kEndpoints[] = {
    {"/eSCL/ScannerStatus",       KP_SCAN_ESCL,    "ScannerStatus"},
    {"/eSCL/ScannerCapabilities", KP_SCAN_ESCL,    "ScannerCapabilities"},
    {"/Scan/Status",              KP_SCAN_BROTHER, "ScanStatus"},
};

uint8_t kp_scanner_probe(const char *ip, int timeout_ms)
{
    if (!ip || !*ip)
        return KP_SCAN_NONE;
    if (timeout_ms <= 0)
        timeout_ms = 1200;

    uint8_t found = KP_SCAN_NONE;

    for (size_t i = 0; i < sizeof kEndpoints / sizeof kEndpoints[0]; i++) {
        if (found & kEndpoints[i].bit)
            continue;

        /* 80 足够：这些机型同时开 443，但 80 上就有 eSCL。
         * TODO: 443 需要 TLS，暂不做。 */
        int status = 0;
        kp_buf_t body = {0};
        if (kp_http_get(ip, 80, kEndpoints[i].path, timeout_ms, &status, &body) != 0) {
            kp_buf_free(&body);
            continue;
        }

        int ok = 0;
        if (status == 200) {
            /* 正文必须命中关键字：有的固件对任意路径回 200 的 HTML 页面。 */
            if (body.p && strcasestr(body.p, kEndpoints[i].marker))
                ok = 1;
        } else if (status == 401 || status == 403) {
            ok = 1; /* 端点存在，只是要认证 */
        }
        kp_buf_free(&body);

        if (ok)
            found |= kEndpoints[i].bit;
    }

    return found;
}
