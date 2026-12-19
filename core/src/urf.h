#ifndef KP_URF_H
#define KP_URF_H

#include "kp_internal.h"

/* URF 固定按 600 dpi 解释；低分辨率输入用像素复制放大。 */
int kp_urf_scale(int dpi);

/* 编码一整页灰度（px=1, bpp=8, cs=0）或 sRGB（px=3, bpp=24, cs=1）平面。 */
size_t kp_urf_encode_plane(const uint8_t *plane, int w, int h, int dpi,
                           int px, uint8_t bpp, uint8_t colorspace,
                           kp_buf_t *out);

/* 从 RGBA 或 RGB 输入编码一页 URF；color=1 走 24 位 sRGB，duplex=1 写双面页头。 */
int kp_urf_encode_rgba_ex(const uint8_t *rgba, int w, int h, int dpi, int color,
                          int duplex, kp_buf_t *out);
int kp_urf_encode_rgb_ex(const uint8_t *rgb, int w, int h, int dpi, int color,
                         int duplex, kp_buf_t *out);
int kp_urf_encode_rgba(const uint8_t *rgba, int w, int h, int dpi, int color,
                       kp_buf_t *out);
int kp_urf_encode_rgb(const uint8_t *rgb, int w, int h, int dpi, int color,
                      kp_buf_t *out);

#endif
