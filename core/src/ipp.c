#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

/* IPP skeleton.
 *
 * TODO(阶段2): implement
 *   1. build Get-Printer-Attributes (0x000B) body:
 *        version 1.1, request-id 1
 *        op attrs: attributes-charset=utf-8, attributes-natural-language=en,
 *                  printer-uri=ipp://<ip>:631/ipp/print
 *   2. POST /ipp/print, Content-Type: application/ipp, Connection: close
 *   3. on 401 + WWW-Authenticate: Digest -> parse realm/nonce/qop/opaque,
 *      HA1=md5(user:realm:pass), HA2=md5(POST:/ipp/print),
 *      response=md5(HA1:nonce:nc:cnonce:qop:HA2), retry once.
 *      HP Smart Tank in this house: user "guest", empty password.
 *   4. parse the IPP value stream (tag/name/value triples):
 *        printer-make-and-model (0x41), printer-name, printer-uuid,
 *        document-format-supported (0x49,可能多值),
 *        sides-supported, color-supported (0x22), printer-state-reasons (0x44)
 *   5. map mime -> KP_FMT_* (image/urf, image/pwg-raster, application/PCLm,
 *      application/pdf, application/vnd.hp-PCLXL).
 *   不要用 document-format-supported 直接当"能打"结论，实测有虚报。
 */
int kp_ipp_get_attributes(const char *ip, int timeout_ms,
                          kp_device_profile_t *out)
{
    (void)ip;
    (void)timeout_ms;
    (void)out;
    return -1;
}

int kp_ipp_state_only(const char *ip, int timeout_ms,
                      char *status, size_t status_sz,
                      uint8_t *accepting)
{
    (void)ip;
    (void)timeout_ms;
    (void)status;
    (void)status_sz;
    (void)accepting;
    return -1;
}
