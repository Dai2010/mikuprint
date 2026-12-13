#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

/* Raw 9100 / PJL skeleton.
 *
 * TODO(阶段2 专用, 只有用户主动点选设备后才允许写入 9100):
 *   send "\x1b%-12345X@PJL INFO ID\r\n@PJL INFO VARIABLES\r\n\x1b%-12345X"
 *   read ~1500ms -> 形如 "@PJL INFO ID\r\n"Brother DCP-T426W:8CH-742-004:Ver.1.31""
 *   拿不到型号也不要判死: 连得上就算 raw 可用, 格式交给 mdns_pdl 或默认。
 * 型号 -> 格式的经验映射 (本机实测):
 *   HP LaserJet / Pro     -> PCL6
 *   Brother DCP-*         -> PWG + HBP, 不认 PCL/PDF
 *   HP Smart Tank / Office -> URF 优先, PWG/PCLm 会 document-format-error
 * mdns_pdl 里出现 image/pwg-raster 时优先级高于型号猜测。
 */
int kp_raw9100_probe(const char *ip, const char *mdns_pdl, int timeout_ms,
                     char *model, size_t model_sz,
                     uint32_t *formats)
{
    (void)ip;
    (void)mdns_pdl;
    (void)timeout_ms;
    if (model && model_sz)
        model[0] = '\0';
    if (formats)
        *formats = KP_FMT_NONE;
    return -1;
}
