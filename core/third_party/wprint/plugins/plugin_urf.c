/*
 * URF output plugin for mikuprint.
 *
 * The AOSP native print layer has no URF plugin, but devices that only
 * advertise image/urf still need it.  PDF pages are rendered with the
 * embedded MuPDF bridge and encoded by core/src/urf.c (which keeps the
 * 600 dpi output rule).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ifc_print_job.h"
#include "mime_types.h"
#include "wprint_debug.h"
#include "wprint_image.h"
#include "mikuprint.h"
#include "urf.h"

#define TAG "plugin_urf"

extern int g_API_version;

typedef struct {
    const ifc_print_job_t *print_ifc;
    int color;
    int duplex;
    int page_count;
    kp_buf_t pages;  /* 每页 32 字节页头 + RLE，不含 UNIRAST 文件头 */
} plugin_data_t;

static const char *_mime_types[] = {
        MIME_TYPE_PDF,
        MIME_TYPE_KP_PIXMAP,
        NULL};

static const char *_print_formats[] = {
        PRINT_FORMAT_URF,
        NULL};

static const char **_get_mime_types(void) {
    return _mime_types;
}

static const char **_get_print_formats(void) {
    return _print_formats;
}

static int _start_job(wJob_t job_handle, const ifc_wprint_t *wprint_ifc_p,
        const ifc_print_job_t *print_job_ifc_p, wprint_job_params_t *job_params) {
    plugin_data_t *priv;
    (void) job_handle;
    (void) wprint_ifc_p;
    if (job_params == NULL || print_job_ifc_p == NULL) return ERROR;
    priv = (plugin_data_t *) calloc(1, sizeof(plugin_data_t));
    if (priv == NULL) return ERROR;
    priv->print_ifc = print_job_ifc_p;
    priv->color = job_params->color_space != COLOR_SPACE_MONO;
    priv->duplex = job_params->duplex != DUPLEX_MODE_NONE;
    job_params->plugin_data = priv;
    return OK;
}

static int _queue_page(plugin_data_t *priv, const kp_buf_t *out) {
    if (out->len <= 12) return ERROR;
    if (kp_buf_add(&priv->pages, out->p + 12, out->len - 12) != 0) return ERROR;
    priv->page_count++;
    return OK;
}

static int _print_pixmap(plugin_data_t *priv, const char *pathname) {
    FILE *f = fopen(pathname, "rb");
    if (!f) return ERROR;
    unsigned w = 0, h = 0;
    int dpi = 0;
    long off = 0;
    if (wprint_ppm_parse(f, &w, &h, &dpi, &off) != 0) {
        fclose(f);
        return ERROR;
    }
    size_t n = (size_t) w * h;
    if (n == 0 || n > (size_t) 64 * 1024 * 1024) {
        fclose(f);
        return ERROR;
    }
    uint8_t *rgb = (uint8_t *) malloc(n * 3);
    if (!rgb) {
        fclose(f);
        return ERROR;
    }
    if (fseek(f, off, SEEK_SET) != 0 || fread(rgb, 1, n * 3, f) != n * 3) {
        free(rgb);
        fclose(f);
        return ERROR;
    }
    fclose(f);
    kp_buf_t out = {0};
    int result = ERROR;
    if (kp_urf_encode_rgb_ex(rgb, (int) w, (int) h, dpi, priv->color,
                             priv->duplex, &out) == 0)
        result = _queue_page(priv, &out);
    kp_buf_free(&out);
    free(rgb);
    return result;
}

static int _print_page(wprint_job_params_t *job_params, const char *mime_type,
        const char *pathname) {
    if (job_params == NULL || pathname == NULL) return ERROR;
    plugin_data_t *priv = (plugin_data_t *) job_params->plugin_data;
    if (priv == NULL || priv->print_ifc == NULL) return ERROR;
    if (mime_type != NULL && strcmp(mime_type, MIME_TYPE_KP_PIXMAP) == 0)
        return _print_pixmap(priv, pathname);

    char err[128] = "";
    kp_pdf_t *doc = kp_pdf_open_file(pathname, err, sizeof err);
    if (doc == NULL) {
        LOGE("open pdf failed: %s", err);
        return ERROR;
    }

    int page = job_params->page_num > 0 ? job_params->page_num - 1 : 0;
    int count = kp_pdf_page_count(doc);
    if (page >= count) page = 0;

    int dpi = job_params->pixel_units > 0 ? (int) job_params->pixel_units : 300;
    int color = job_params->color_space != COLOR_SPACE_MONO;
    uint8_t *rgb = NULL;
    int w = 0, h = 0;
    int result = ERROR;
    kp_buf_t out = {0};

    if (kp_pdf_render_rgb(doc, page, dpi, &rgb, &w, &h, err, sizeof err) != 0) {
        LOGE("render pdf page failed: %s", err);
        goto done;
    }
    if (kp_urf_encode_rgb_ex(rgb, w, h, dpi, color, priv->duplex, &out) != 0) {
        LOGE("encode urf failed");
        goto done;
    }
    if (_queue_page(priv, &out) != OK) {
        LOGE("queue urf page failed");
        goto done;
    }
    result = OK;

done:
    kp_buf_free(&out);
    free(rgb);
    kp_pdf_close(doc);
    return result;
}

static int _end_job(wprint_job_params_t *job_params) {
    if (job_params == NULL || job_params->plugin_data == NULL) return OK;
    plugin_data_t *priv = (plugin_data_t *) job_params->plugin_data;
    job_params->plugin_data = NULL;
    int result = OK;
    if (priv->page_count > 0 && priv->print_ifc != NULL) {
        uint8_t fh[12];
        uint32_t pages = (uint32_t) priv->page_count;
        memcpy(fh, "UNIRAST", 7);
        fh[7] = 0;
        fh[8] = (uint8_t) (pages >> 24);
        fh[9] = (uint8_t) (pages >> 16);
        fh[10] = (uint8_t) (pages >> 8);
        fh[11] = (uint8_t) pages;
        if (priv->print_ifc->send_data(priv->print_ifc, (const char *) fh, sizeof fh) !=
                        (int) sizeof fh ||
                (priv->pages.len > 0 &&
                        priv->print_ifc->send_data(priv->print_ifc, priv->pages.p,
                                priv->pages.len) != (int) priv->pages.len)) {
            LOGE("send urf job failed");
            result = ERROR;
        }
    }
    kp_buf_free(&priv->pages);
    free(priv);
    return result;
}

wprint_plugin_t *libwprintplugin_urf_reg(void) {
    static const wprint_plugin_t _urf_plugin = {
            .version = WPRINT_PLUGIN_VERSION(0),
            .priority = PRIORITY_LOCAL,
            .get_mime_types = _get_mime_types,
            .get_print_formats = _get_print_formats,
            .start_job = _start_job,
            .print_page = _print_page,
            .print_blank_page = NULL,
            .end_job = _end_job,};
    return ((wprint_plugin_t *) &_urf_plugin);
}
