#ifndef KP_WPRINT_BRIDGE_H
#define KP_WPRINT_BRIDGE_H

#include "kp_internal.h"
#include "printer_capabilities_types.h"

void kp_wprint_caps_store(const char *ip, const printer_capabilities_t *caps);
int kp_wprint_caps_load(const char *ip, printer_capabilities_t *caps);
void kp_wprint_caps_from_formats(uint8_t protocol, uint32_t formats,
                                 printer_capabilities_t *caps);
void kp_wprint_caps_from_profile(const kp_device_profile_t *p,
                                 printer_capabilities_t *caps);
media_size_t kp_wprint_media_for_pixels(int w, int h, int dpi);

#endif
