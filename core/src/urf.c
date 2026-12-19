#include "urf.h"

#include <stdlib.h>
#include <string.h>

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void rgba_to_gray(const uint8_t *rgba, int w, int h, uint8_t *gray)
{
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = rgba + i * 4;
        gray[i] = (uint8_t)((p[0] * 299 + p[1] * 587 + p[2] * 114) / 1000);
    }
}

static size_t urf_row(const uint8_t *row, int w, int px, uint8_t *out)
{
    static const uint8_t white[3] = {0xFF, 0xFF, 0xFF};

    int all_white = 1;
    for (int x = 0; x < w; x++) {
        if (memcmp(row + (size_t)x * px, white, (size_t)px) != 0) {
            all_white = 0;
            break;
        }
    }
    if (all_white) {
        out[0] = 0x80;
        return 1;
    }

    size_t o = 0;
    int x = 0;
    while (x < w) {
        const uint8_t *cur = row + (size_t)x * px;
        int run = 0;
        while (x + run < w &&
               memcmp(row + (size_t)(x + run) * px, cur, (size_t)px) == 0)
            run++;

        if (memcmp(cur, white, (size_t)px) == 0 && x + run == w) {
            out[o++] = 0x80;
            break;
        }

        while (run > 0) {
            int chunk = run > 128 ? 128 : run;
            out[o++] = (uint8_t)(chunk - 1);
            memcpy(out + o, cur, (size_t)px);
            o += (size_t)px;
            run -= chunk;
            x += chunk;
        }
    }
    return o;
}

int kp_urf_scale(int dpi)
{
    if (dpi <= 0 || dpi >= 600)
        return 1;
    int s = 600 / dpi;
    return s < 1 ? 1 : s;
}

static size_t urf_encode_scaled(const uint8_t *plane, int w, int h, int dpi,
                                int px, uint8_t bpp, uint8_t colorspace,
                                int scale, int duplex, kp_buf_t *out)
{
    if (scale < 1)
        scale = 1;

    int ow = w * scale;
    int oh = h * scale;

    uint8_t fh[12];
    memcpy(fh, "UNIRAST", 7);
    fh[7] = 0;
    put_be32(fh + 8, 1);
    kp_buf_add(out, fh, sizeof fh);

    uint8_t ph[32];
    memset(ph, 0, sizeof ph);
    ph[0] = bpp;
    ph[1] = colorspace;
    ph[2] = duplex ? 1 : 0;
    ph[3] = 3;
    put_be32(ph + 12, (uint32_t)ow);
    put_be32(ph + 16, (uint32_t)oh);
    put_be32(ph + 20, (uint32_t)(dpi * scale));
    kp_buf_add(out, ph, sizeof ph);

    size_t cap = (size_t)ow * (size_t)(px + 1) + 4;
    uint8_t *row = malloc(cap);
    uint8_t *prev = malloc(cap);
    uint8_t *wide = malloc((size_t)ow * (size_t)px);
    if (!row || !prev || !wide) {
        free(row);
        free(prev);
        free(wide);
        return 0;
    }

    size_t prev_len = 0;
    int repeat = 0;
    int last_sy = -1;
    size_t len = 0;

    for (int vy = 0; vy < oh; vy++) {
        int sy = vy / scale;
        if (sy != last_sy) {
            const uint8_t *src = plane + (size_t)sy * w * px;
            if (scale == 1) {
                memcpy(wide, src, (size_t)w * px);
            } else {
                for (int x = 0; x < w; x++) {
                    for (int k = 0; k < scale; k++) {
                        memcpy(wide + (size_t)(x * scale + k) * px,
                               src + (size_t)x * px, (size_t)px);
                    }
                }
            }
            len = urf_row(wide, ow, px, row);
            last_sy = sy;
        }

        if (prev_len && len == prev_len && memcmp(row, prev, len) == 0) {
            if (repeat < 255) {
                repeat++;
                continue;
            }
            uint8_t rc = (uint8_t)repeat;
            kp_buf_add(out, &rc, 1);
            kp_buf_add(out, prev, prev_len);
            memcpy(prev, row, len);
            repeat = 0;
            continue;
        }

        if (prev_len) {
            uint8_t rc = (uint8_t)repeat;
            kp_buf_add(out, &rc, 1);
            kp_buf_add(out, prev, prev_len);
        }
        memcpy(prev, row, len);
        prev_len = len;
        repeat = 0;
    }

    if (prev_len) {
        uint8_t rc = (uint8_t)repeat;
        kp_buf_add(out, &rc, 1);
        kp_buf_add(out, prev, prev_len);
    }

    free(row);
    free(prev);
    free(wide);
    return out->len;
}

static size_t encode_plane(const uint8_t *plane, int w, int h, int dpi,
                           int px, uint8_t bpp, uint8_t colorspace,
                           int duplex, kp_buf_t *out)
{
    if (!plane || !out || w <= 0 || h <= 0)
        return 0;
    return urf_encode_scaled(plane, w, h, dpi, px, bpp, colorspace,
                             kp_urf_scale(dpi), duplex, out);
}

size_t kp_urf_encode_plane(const uint8_t *plane, int w, int h, int dpi,
                           int px, uint8_t bpp, uint8_t colorspace,
                           kp_buf_t *out)
{
    return encode_plane(plane, w, h, dpi, px, bpp, colorspace, 0, out);
}

int kp_urf_encode_rgb_ex(const uint8_t *rgb, int w, int h, int dpi, int color,
                         int duplex, kp_buf_t *out)
{
    if (!rgb || !out || w <= 0 || h <= 0)
        return -1;
    if (color)
        return encode_plane(rgb, w, h, dpi, 3, 24, 1, duplex, out) > 0 ? 0 : -1;

    size_t npx = (size_t)w * h;
    uint8_t *gray = malloc(npx);
    if (!gray)
        return -1;
    for (size_t i = 0; i < npx; i++) {
        const uint8_t *p = rgb + i * 3;
        gray[i] = (uint8_t)((p[0] * 299 + p[1] * 587 + p[2] * 114) / 1000);
    }
    size_t n = encode_plane(gray, w, h, dpi, 1, 8, 0, duplex, out);
    free(gray);
    return n > 0 ? 0 : -1;
}

int kp_urf_encode_rgb(const uint8_t *rgb, int w, int h, int dpi, int color,
                      kp_buf_t *out)
{
    return kp_urf_encode_rgb_ex(rgb, w, h, dpi, color, 0, out);
}

int kp_urf_encode_rgba_ex(const uint8_t *rgba, int w, int h, int dpi, int color,
                          int duplex, kp_buf_t *out)
{
    if (!rgba || !out || w <= 0 || h <= 0)
        return -1;
    if (!color) {
        uint8_t *gray = malloc((size_t)w * h);
        if (!gray)
            return -1;
        rgba_to_gray(rgba, w, h, gray);
        size_t n = encode_plane(gray, w, h, dpi, 1, 8, 0, duplex, out);
        free(gray);
        return n > 0 ? 0 : -1;
    }

    size_t npx = (size_t)w * h;
    uint8_t *rgb = malloc(npx * 3);
    if (!rgb)
        return -1;
    for (size_t i = 0; i < npx; i++) {
        rgb[i * 3 + 0] = rgba[i * 4 + 0];
        rgb[i * 3 + 1] = rgba[i * 4 + 1];
        rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }
    size_t n = encode_plane(rgb, w, h, dpi, 3, 24, 1, duplex, out);
    free(rgb);
    return n > 0 ? 0 : -1;
}

int kp_urf_encode_rgba(const uint8_t *rgba, int w, int h, int dpi, int color,
                       kp_buf_t *out)
{
    return kp_urf_encode_rgba_ex(rgba, w, h, dpi, color, 0, out);
}
