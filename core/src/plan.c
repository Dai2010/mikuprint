#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <string.h>

static void add(kp_print_plan_t *out, uint32_t fmt, uint8_t transport)
{
    if (out->count >= (int)(sizeof out->items / sizeof out->items[0]))
        return;
    out->items[out->count].format = fmt;
    out->items[out->count].transport = transport;
    out->count++;
}

void kp_plan_print(const kp_device_profile_t *caps, uint8_t protocol,
                   uint32_t formats, uint32_t learned_format,
                   kp_print_plan_t *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof *out);
    snprintf(out->error, sizeof out->error, "设备未声明可用格式");

    uint32_t eff = formats;
    if (caps && caps->supported_formats)
        eff |= caps->supported_formats;
    if (!eff)
        return;

    /* IPP 631 由 wprint 引擎负责；这里只规划非 IPP 通道。 */
    if (protocol & KP_PORT_RAW_9100) {
        if (eff & KP_FMT_PCL5) add(out, KP_FMT_PCL5, KP_TRANSPORT_RAW);
        if (eff & KP_FMT_PCL6) add(out, KP_FMT_PCL6, KP_TRANSPORT_RAW);
        if (eff & KP_FMT_PS)   add(out, KP_FMT_PS, KP_TRANSPORT_RAW);
        if (eff & KP_FMT_PDF)  add(out, KP_FMT_PDF, KP_TRANSPORT_RAW);
        if (eff & KP_FMT_URF)  add(out, KP_FMT_URF, KP_TRANSPORT_RAW);
        if (eff & KP_FMT_PWG)  add(out, KP_FMT_PWG, KP_TRANSPORT_RAW);
    }
    if ((protocol & KP_PORT_LPD_515) && caps && caps->lpd_queue[0]) {
        if (eff & KP_FMT_PCL5) add(out, KP_FMT_PCL5, KP_TRANSPORT_LPD);
        if (eff & KP_FMT_PCL6) add(out, KP_FMT_PCL6, KP_TRANSPORT_LPD);
        if (eff & KP_FMT_PS)   add(out, KP_FMT_PS, KP_TRANSPORT_LPD);
        if (eff & KP_FMT_PDF)  add(out, KP_FMT_PDF, KP_TRANSPORT_LPD);
        if (eff & KP_FMT_URF)  add(out, KP_FMT_URF, KP_TRANSPORT_LPD);
        if (eff & KP_FMT_PWG)  add(out, KP_FMT_PWG, KP_TRANSPORT_LPD);
    }

    /* 历史成功格式只能提前，不能越过设备当前声明。 */
    if (learned_format && out->count > 0) {
        for (int i = 0; i < out->count; i++) {
            if (out->items[i].format == learned_format) {
                kp_print_candidate_t t = out->items[0];
                out->items[0] = out->items[i];
                out->items[i] = t;
                break;
            }
        }
    }
    if (out->count == 0)
        snprintf(out->error, sizeof out->error, "设备未声明可用格式");
    else
        out->error[0] = '\0';
}
