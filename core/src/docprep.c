#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mupdf/fitz.h"
#include "mupdf/pdf.h"

/*
 * 文档准备与 MuPDF Raw 编码器（W5 / W6）：
 * - kp_docprep_pages_to_pdf / _buf：把已排版的 RGBA 页面打包成标准多页 PDF
 *   （供 PDF-only IPP 设备通过 wprint plugin_pdf 打印，以及 Raw 9100/LPD PDF 通道）。
 * - kp_encode_pcl_mupdf：用 MuPDF PCL5 / PCL5c band writer 编码，显式设置纸型与双面。
 * - kp_encode_ps_mupdf：用 MuPDF PostScript band writer 编码多页 DSC PostScript。
 */

static int pcl5_paper_code(const char *media, int w, int h, int dpi)
{
    if (media && *media) {
        if (strstr(media, "letter")) return 2;
        if (strstr(media, "legal"))  return 3;
        if (strstr(media, "a5"))     return 25;
        if (strstr(media, "a6"))     return 24;
        if (strstr(media, "b5"))     return 45;
        if (strstr(media, "a4"))     return 26;
        if (strstr(media, "a3"))     return 27;
    }
    if (dpi > 0) {
        double wm = (double)w * 25.4 / (double)dpi;
        double hm = (double)h * 25.4 / (double)dpi;
        if (wm > 213.0 && wm < 219.0 && hm > 276.0 && hm < 283.0) return 2;
        if (wm > 213.0 && wm < 219.0 && hm > 352.0 && hm < 359.0) return 3;
        if (wm > 145.0 && wm < 151.0 && hm > 207.0 && hm < 213.0) return 25;
        if (wm > 102.0 && wm < 108.0 && hm > 145.0 && hm < 151.0) return 24;
        if (wm > 179.0 && wm < 185.0 && hm > 254.0 && hm < 260.0) return 45;
    }
    return 26; /* ISO A4 */
}

static void rgba_to_rgb_or_gray(const uint8_t *rgba, int w, int h, int color,
                                unsigned char *dst)
{
    size_t n = (size_t)w * (size_t)h;
    if (color) {
        for (size_t i = 0; i < n; i++) {
            dst[i * 3 + 0] = rgba[i * 4 + 0];
            dst[i * 3 + 1] = rgba[i * 4 + 1];
            dst[i * 3 + 2] = rgba[i * 4 + 2];
        }
    } else {
        for (size_t i = 0; i < n; i++) {
            dst[i] = (unsigned char)((rgba[i * 4 + 0] * 77 +
                                      rgba[i * 4 + 1] * 150 +
                                      rgba[i * 4 + 2] * 29) >> 8);
        }
    }
}

static void media_size_pt(const char *media, int w, int h, int dpi,
                          float *w_pt, float *h_pt)
{
    if (media && *media) {
        if (strstr(media, "iso_a4"))     { *w_pt = 595.276f; *h_pt = 841.890f; return; }
        if (strstr(media, "iso_a5"))     { *w_pt = 419.528f; *h_pt = 595.276f; return; }
        if (strstr(media, "iso_a6"))     { *w_pt = 297.638f; *h_pt = 419.528f; return; }
        if (strstr(media, "jis_b5"))     { *w_pt = 515.906f; *h_pt = 728.504f; return; }
        if (strstr(media, "na_letter"))  { *w_pt = 612.0f;   *h_pt = 792.0f;   return; }
        if (strstr(media, "na_legal"))   { *w_pt = 612.0f;   *h_pt = 1008.0f;  return; }
    }
    if (dpi <= 0) dpi = 300;
    *w_pt = (float)w * 72.0f / (float)dpi;
    *h_pt = (float)h * 72.0f / (float)dpi;
}

static int build_pdf_doc(const uint8_t *const *pages, int page_count,
                         int width, int height, int dpi, int color,
                         const char *media,
                         const char *out_path, kp_buf_t *out_buf,
                         char *err, size_t errsz)
{
    if (!pages || page_count <= 0 || width <= 0 || height <= 0) {
        if (err && errsz) snprintf(err, errsz, "PDF 打包参数无效");
        return -1;
    }
    if (dpi <= 0) dpi = 300;

    fz_context *ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!ctx) {
        if (err && errsz) snprintf(err, errsz, "MuPDF 上下文初始化失败");
        return -1;
    }

    float w_pt = 595.276f, h_pt = 841.890f;
    media_size_pt(media, width, height, dpi, &w_pt, &h_pt);

    pdf_document *doc = NULL;
    fz_buffer *fbuf = NULL;
    fz_output *fout = NULL;
    int rc = 0;

    fz_var(doc);
    fz_var(fbuf);
    fz_var(fout);

    fz_try(ctx) {
        doc = pdf_create_document(ctx);
        fz_colorspace *cs = color ? fz_device_rgb(ctx) : fz_device_gray(ctx);

        for (int p = 0; p < page_count; p++) {
            fz_pixmap *pix = NULL;
            fz_image *img = NULL;
            pdf_obj *img_ref = NULL;
            pdf_obj *resources = NULL;
            pdf_obj *xobj = NULL;
            pdf_obj *page_obj = NULL;
            fz_buffer *contents = NULL;

            fz_var(pix);
            fz_var(img);
            fz_var(img_ref);
            fz_var(resources);
            fz_var(xobj);
            fz_var(page_obj);
            fz_var(contents);

            fz_try(ctx) {
                pix = fz_new_pixmap(ctx, cs, width, height, NULL, 0);
                pix->xres = dpi;
                pix->yres = dpi;
                rgba_to_rgb_or_gray(pages[p], width, height, color, pix->samples);

                img = fz_new_image_from_pixmap(ctx, pix, NULL);
                img_ref = pdf_add_image(ctx, doc, img);

                resources = pdf_new_dict(ctx, doc, 1);
                xobj = pdf_new_dict(ctx, doc, 1);
                pdf_dict_puts(ctx, xobj, "Im0", img_ref);
                pdf_dict_puts(ctx, resources, "XObject", xobj);

                char cmd[128];
                int n = snprintf(cmd, sizeof cmd,
                                 "q %.3f 0 0 %.3f 0 0 cm /Im0 Do Q\n",
                                 (double)w_pt, (double)h_pt);
                contents = fz_new_buffer_from_copied_data(
                    ctx, (const unsigned char *)cmd, (size_t)n);

                fz_rect mediabox = fz_make_rect(0, 0, w_pt, h_pt);
                page_obj = pdf_add_page(ctx, doc, mediabox, 0, resources, contents);
                pdf_insert_page(ctx, doc, -1, page_obj);
            }
            fz_always(ctx) {
                fz_drop_buffer(ctx, contents);
                pdf_drop_obj(ctx, page_obj);
                pdf_drop_obj(ctx, xobj);
                pdf_drop_obj(ctx, resources);
                pdf_drop_obj(ctx, img_ref);
                fz_drop_image(ctx, img);
                fz_drop_pixmap(ctx, pix);
            }
            fz_catch(ctx) {
                fz_rethrow(ctx);
            }
        }

        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_compress = 1;
        wopts.do_compress_images = 1;

        if (out_path && *out_path) {
            pdf_save_document(ctx, doc, out_path, &wopts);
        } else if (out_buf) {
            fbuf = fz_new_buffer(ctx, 16384);
            fout = fz_new_output_with_buffer(ctx, fbuf);
            pdf_write_document(ctx, doc, fout, &wopts);
            fz_close_output(ctx, fout);
            unsigned char *data = NULL;
            size_t len = fz_buffer_storage(ctx, fbuf, &data);
            if (!data || len == 0 || kp_buf_add(out_buf, data, len) != 0)
                rc = -1;
        } else {
            rc = -1;
        }
    }
    fz_always(ctx) {
        fz_drop_output(ctx, fout);
        fz_drop_buffer(ctx, fbuf);
        pdf_drop_document(ctx, doc);
    }
    fz_catch(ctx) {
        rc = -1;
        if (err && errsz)
            snprintf(err, errsz, "PDF 打包失败: %s", fz_caught_message(ctx));
    }

    fz_drop_context(ctx);
    return rc;
}

int kp_docprep_pages_to_pdf(const uint8_t *const *pages, int page_count,
                            int width, int height, int dpi, int color,
                            const char *media, const char *out_path,
                            char *err, size_t errsz)
{
    return build_pdf_doc(pages, page_count, width, height, dpi, color, media,
                         out_path, NULL, err, errsz);
}

int kp_docprep_pages_to_pdf_buf(const uint8_t *const *pages, int page_count,
                                int width, int height, int dpi, int color,
                                const char *media, kp_buf_t *out,
                                char *err, size_t errsz)
{
    return build_pdf_doc(pages, page_count, width, height, dpi, color, media,
                         NULL, out, err, errsz);
}

int kp_encode_pcl_mupdf(const uint8_t *const *pages, int page_count,
                        int width, int height, int dpi, int copies,
                        int duplex, int color, const char *media,
                        kp_buf_t *out)
{
    if (!pages || page_count <= 0 || !out || width <= 0 || height <= 0)
        return -1;
    if (dpi <= 0) dpi = 300;
    if (copies <= 0) copies = 1;

    fz_context *ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!ctx) return -1;

    fz_buffer *fbuf = NULL;
    fz_output *fout = NULL;
    fz_band_writer *bw = NULL;
    int rc = 0;

    fz_var(fbuf);
    fz_var(fout);
    fz_var(bw);

    fz_try(ctx) {
        fz_pcl_options opts;
        fz_pcl_preset(ctx, &opts, "generic");
        /* 显式开启纸型和双面控制，并设置纸型码，避免 MuPDF guess_paper_size 把 A4 3508 误判成 A3。 */
        opts.features |= (64 | 128); /* PCL_HAS_DUPLEX | PCL_CAN_SET_PAPER_SIZE */
        opts.paper_size = pcl5_paper_code(media, width, height, dpi);
        opts.duplex_set = 1;
        opts.duplex = duplex ? 1 : 0;
        opts.tumble = 0;

        fbuf = fz_new_buffer(ctx, 65536);
        fout = fz_new_output_with_buffer(ctx, fbuf);
        bw = color ? fz_new_color_pcl_band_writer(ctx, fout, &opts)
                   : fz_new_mono_pcl_band_writer(ctx, fout, &opts);

        int pagenum = 0;
        for (int c = 0; c < copies; c++) {
            for (int p = 0; p < page_count; p++) {
                fz_pixmap *pix = NULL;
                fz_bitmap *bit = NULL;
                fz_var(pix);
                fz_var(bit);

                fz_try(ctx) {
                    if (color) {
                        pix = fz_new_pixmap(ctx, fz_device_rgb(ctx), width, height, NULL, 0);
                        pix->xres = dpi;
                        pix->yres = dpi;
                        rgba_to_rgb_or_gray(pages[p], width, height, 1, pix->samples);
                        fz_write_header(ctx, bw, pix->w, pix->h, 3, 0,
                                        dpi, dpi, pagenum++, fz_device_rgb(ctx), NULL);
                        fz_write_band(ctx, bw, pix->stride, pix->h, pix->samples);
                        /* MuPDF color_pcl_write_trailer 为空，需补发换页符确保多页彩色 PCL5c 正确出纸。 */
                        fz_write_byte(ctx, fout, '\f');
                    } else {
                        pix = fz_new_pixmap(ctx, fz_device_gray(ctx), width, height, NULL, 0);
                        pix->xres = dpi;
                        pix->yres = dpi;
                        rgba_to_rgb_or_gray(pages[p], width, height, 0, pix->samples);
                        bit = fz_new_bitmap_from_pixmap(ctx, pix, NULL);
                        fz_write_header(ctx, bw, bit->w, bit->h, 1, 0,
                                        dpi, dpi, pagenum++, NULL, NULL);
                        fz_write_band(ctx, bw, bit->stride, bit->h, bit->samples);
                    }
                }
                fz_always(ctx) {
                    fz_drop_bitmap(ctx, bit);
                    fz_drop_pixmap(ctx, pix);
                }
                fz_catch(ctx) {
                    fz_rethrow(ctx);
                }
            }
        }

        fz_close_band_writer(ctx, bw);
        fz_close_output(ctx, fout);

        unsigned char *data = NULL;
        size_t len = fz_buffer_storage(ctx, fbuf, &data);
        if (!data || len == 0 || kp_buf_add(out, data, len) != 0)
            rc = -1;
    }
    fz_always(ctx) {
        fz_drop_band_writer(ctx, bw);
        fz_drop_output(ctx, fout);
        fz_drop_buffer(ctx, fbuf);
    }
    fz_catch(ctx) {
        rc = -1;
    }

    fz_drop_context(ctx);
    return rc;
}

int kp_encode_ps_mupdf(const uint8_t *const *pages, int page_count,
                       int width, int height, int dpi, int copies,
                       int color, kp_buf_t *out)
{
    if (!pages || page_count <= 0 || !out || width <= 0 || height <= 0)
        return -1;
    if (dpi <= 0) dpi = 300;
    if (copies <= 0) copies = 1;

    fz_context *ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!ctx) return -1;

    fz_buffer *fbuf = NULL;
    fz_output *fout = NULL;
    fz_band_writer *bw = NULL;
    int rc = 0;

    fz_var(fbuf);
    fz_var(fout);
    fz_var(bw);

    fz_try(ctx) {
        fbuf = fz_new_buffer(ctx, 65536);
        fout = fz_new_output_with_buffer(ctx, fbuf);
        fz_write_ps_file_header(ctx, fout);
        bw = fz_new_ps_band_writer(ctx, fout);

        fz_colorspace *cs = color ? fz_device_rgb(ctx) : fz_device_gray(ctx);
        int ncomp = color ? 3 : 1;
        int pagenum = 0;

        for (int c = 0; c < copies; c++) {
            for (int p = 0; p < page_count; p++) {
                fz_pixmap *pix = NULL;
                fz_var(pix);
                fz_try(ctx) {
                    pix = fz_new_pixmap(ctx, cs, width, height, NULL, 0);
                    pix->xres = dpi;
                    pix->yres = dpi;
                    rgba_to_rgb_or_gray(pages[p], width, height, color, pix->samples);
                    fz_write_header(ctx, bw, pix->w, pix->h, ncomp, 0,
                                    dpi, dpi, ++pagenum, cs, NULL);
                    fz_write_band(ctx, bw, pix->stride, pix->h, pix->samples);
                }
                fz_always(ctx) {
                    fz_drop_pixmap(ctx, pix);
                }
                fz_catch(ctx) {
                    fz_rethrow(ctx);
                }
            }
        }

        fz_close_band_writer(ctx, bw);
        fz_write_ps_file_trailer(ctx, fout, pagenum);
        fz_close_output(ctx, fout);

        unsigned char *data = NULL;
        size_t len = fz_buffer_storage(ctx, fbuf, &data);
        if (!data || len == 0 || kp_buf_add(out, data, len) != 0)
            rc = -1;
    }
    fz_always(ctx) {
        fz_drop_band_writer(ctx, bw);
        fz_drop_output(ctx, fout);
        fz_drop_buffer(ctx, fbuf);
    }
    fz_catch(ctx) {
        rc = -1;
    }

    fz_drop_context(ctx);
    return rc;
}
