#ifndef KP_WPRINT_ENGINE_H
#define KP_WPRINT_ENGINE_H

#include "kp_internal.h"
#include "printer_capabilities_types.h"

int kp_wprint_engine_init(void);
int kp_wprint_probe_caps(const char *ip, const char *path, int timeout_ms,
                         printer_capabilities_t *out);
int kp_wprint_print_files(const char *ip, const printer_capabilities_t *caps,
                          const char *mime, const char *const *filepaths,
                          int file_count, int pdf_dir_mode,
                          int width, int height, int dpi,
                          int duplex, int color,
                          const char *media, int scale_mode, int borderless,
                          int *ipp_status_out, int *http_status_out,
                          char *err, size_t errsz);
int kp_wprint_print_file(const char *ip, const printer_capabilities_t *caps,
                         const char *mime, const char *filepath, int pdf_dir_mode,
                         int width, int height, int dpi,
                         int duplex, int color,
                         const char *media, int scale_mode, int borderless,
                         int *ipp_status_out, int *http_status_out,
                         char *err, size_t errsz);

#endif
