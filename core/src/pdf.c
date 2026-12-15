#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#define KP_PDF_MAX_PIXELS (64ull * 1024ull * 1024ull)
#define KP_PDF_MAX_SIDE   30000
#define KP_PDF_MAX_DPI    2400

struct kp_pdf {
    fz_context *ctx;
    pdf_document *doc;
    int page_count;
    int needs_pw;
    unsigned char *mem;
    size_t mem_len;
};

static void set_err(char *err, size_t errsz, const char *fmt, ...)
{
    if (!err || errsz == 0)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errsz, fmt, ap);
    va_end(ap);
}

static void copy_mupdf_error(fz_context *ctx, char *msg, size_t msgsz)
{
    const char *s = fz_caught_message(ctx);
    snprintf(msg, msgsz, "%s", s && *s ? s : "未知错误");
}

static int map_exception(int code, int fallback)
{
    switch (code) {
    case FZ_ERROR_FORMAT:
    case FZ_ERROR_SYNTAX:
    case FZ_ERROR_UNSUPPORTED:
        return KP_PDF_ERR_FORMAT;
    case FZ_ERROR_SYSTEM:
    case FZ_ERROR_LIMIT:
        return KP_PDF_ERR_RENDER;
    default:
        return fallback;
    }
}

static int validate_open(kp_pdf_t *d, char *err, size_t errsz)
{
    int rc = 0;
    char msg[160] = "";

    fz_try(d->ctx) {
        if (fz_needs_password(d->ctx, (fz_document *)d->doc))
            d->needs_pw = 1;
        else
            d->page_count = fz_count_pages(d->ctx, (fz_document *)d->doc);
    }
    fz_catch(d->ctx) {
        rc = map_exception(fz_caught(d->ctx), KP_PDF_ERR_FORMAT);
        copy_mupdf_error(d->ctx, msg, sizeof msg);
    }
    if (rc) {
        set_err(err, errsz, "PDF 无法解析: %s", msg);
        return rc;
    }
    if (d->needs_pw) {
        set_err(err, errsz, "PDF 已加密，需要口令");
        return KP_PDF_ERR_ENCRYPTED;
    }
    if (d->page_count <= 0) {
        set_err(err, errsz, "PDF 没有可渲染的页面");
        return KP_PDF_ERR_FORMAT;
    }
    return 0;
}

static void pdf_log_cb(void *user, const char *message)
{
    (void)user;
    if (kp_log_active())
        kp_log_line("mupdf: %s", message);
}

static kp_pdf_t *alloc_doc(void)
{
    kp_pdf_t *d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    d->ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
    if (!d->ctx) {
        free(d);
        return NULL;
    }
    fz_set_error_callback(d->ctx, pdf_log_cb, NULL);
    fz_set_warning_callback(d->ctx, pdf_log_cb, NULL);
    return d;
}

kp_pdf_t *kp_pdf_open_file(const char *path, char *err, size_t errsz)
{
    if (!path || !*path) {
        set_err(err, errsz, "文件路径为空");
        return NULL;
    }

    struct stat st;
    if (stat(path, &st) != 0) {
        set_err(err, errsz, "打不开文件: %s", strerror(errno));
        return NULL;
    }
    if (S_ISDIR(st.st_mode)) {
        set_err(err, errsz, "不是文件: %s", path);
        return NULL;
    }

    kp_pdf_t *d = alloc_doc();
    if (!d) {
        set_err(err, errsz, "内存不足");
        return NULL;
    }

    int rc = 0;
    char msg[160] = "";
    fz_try(d->ctx) {
        d->doc = pdf_open_document(d->ctx, path);
    }
    fz_catch(d->ctx) {
        rc = map_exception(fz_caught(d->ctx), KP_PDF_ERR_FORMAT);
        copy_mupdf_error(d->ctx, msg, sizeof msg);
    }
    if (rc || !d->doc) {
        set_err(err, errsz, "PDF 无法解析: %s", msg[0] ? msg : "未知错误");
        kp_pdf_close(d);
        return NULL;
    }
    if (validate_open(d, err, errsz) != 0) {
        kp_pdf_close(d);
        return NULL;
    }
    return d;
}

kp_pdf_t *kp_pdf_open_memory(const void *data, size_t len,
                             char *err, size_t errsz)
{
    if (!data || len == 0) {
        set_err(err, errsz, "数据为空");
        return NULL;
    }

    kp_pdf_t *d = alloc_doc();
    if (!d) {
        set_err(err, errsz, "内存不足");
        return NULL;
    }
    d->mem = malloc(len);
    if (!d->mem) {
        set_err(err, errsz, "内存不足");
        kp_pdf_close(d);
        return NULL;
    }
    memcpy(d->mem, data, len);
    d->mem_len = len;

    int rc = 0;
    char msg[160] = "";
    fz_stream *stm = NULL;
    fz_var(stm);

    fz_try(d->ctx) {
        stm = fz_open_memory(d->ctx, d->mem, d->mem_len);
        d->doc = pdf_open_document_with_stream(d->ctx, stm);
    }
    fz_always(d->ctx) {
        fz_drop_stream(d->ctx, stm);
    }
    fz_catch(d->ctx) {
        rc = map_exception(fz_caught(d->ctx), KP_PDF_ERR_FORMAT);
        copy_mupdf_error(d->ctx, msg, sizeof msg);
    }
    if (rc || !d->doc) {
        set_err(err, errsz, "PDF 无法解析: %s", msg[0] ? msg : "未知错误");
        kp_pdf_close(d);
        return NULL;
    }
    if (validate_open(d, err, errsz) != 0) {
        kp_pdf_close(d);
        return NULL;
    }
    return d;
}

void kp_pdf_close(kp_pdf_t *doc)
{
    if (!doc)
        return;
    if (doc->ctx && doc->doc)
        pdf_drop_document(doc->ctx, doc->doc);
    if (doc->ctx)
        fz_drop_context(doc->ctx);
    free(doc->mem);
    free(doc);
}

int kp_pdf_page_count(const kp_pdf_t *doc)
{
    return doc ? doc->page_count : KP_PDF_ERR_ARGS;
}

int kp_pdf_page_size(kp_pdf_t *doc, int index, double *w_pt, double *h_pt)
{
    if (!doc || !w_pt || !h_pt)
        return KP_PDF_ERR_ARGS;
    if (index < 0 || index >= doc->page_count)
        return KP_PDF_ERR_PAGE;

    int rc = 0;
    double w = 0, h = 0;
    fz_page *page = NULL;
    fz_var(page);
    fz_var(w);
    fz_var(h);

    fz_try(doc->ctx) {
        page = fz_load_page(doc->ctx, (fz_document *)doc->doc, index);
        fz_rect r = fz_bound_page(doc->ctx, page);
        w = (double)r.x1 - (double)r.x0;
        h = (double)r.y1 - (double)r.y0;
    }
    fz_always(doc->ctx) {
        fz_drop_page(doc->ctx, page);
    }
    fz_catch(doc->ctx) {
        rc = map_exception(fz_caught(doc->ctx), KP_PDF_ERR_RENDER);
    }
    if (rc)
        return rc;
    *w_pt = w;
    *h_pt = h;
    return 0;
}

static int render_page(kp_pdf_t *doc, int index, int dpi,
                       int max_w, int max_h,
                       uint8_t **out_rgb, int *width, int *height,
                       char *err, size_t errsz)
{
    if (!doc || !out_rgb || !width || !height)
        return KP_PDF_ERR_ARGS;
    if (index < 0 || index >= doc->page_count)
        return KP_PDF_ERR_PAGE;
    if (max_w > 0) {
        if (max_h <= 0)
            return KP_PDF_ERR_ARGS;
    } else if (dpi <= 0 || dpi > KP_PDF_MAX_DPI) {
        return KP_PDF_ERR_ARGS;
    }

    *out_rgb = NULL;
    *width = 0;
    *height = 0;

    int rc = 0;
    char msg[160] = "";
    unsigned char *buf = NULL;
    int pw = 0, ph = 0;
    fz_page *page = NULL;
    fz_pixmap *pix = NULL;
    fz_var(buf);
    fz_var(pw);
    fz_var(ph);
    fz_var(page);
    fz_var(pix);

    fz_try(doc->ctx) {
        page = fz_load_page(doc->ctx, (fz_document *)doc->doc, index);
        fz_rect rect = fz_bound_page(doc->ctx, page);
        double bw = (double)rect.x1 - (double)rect.x0;
        double bh = (double)rect.y1 - (double)rect.y0;
        if (bw <= 0 || bh <= 0)
            fz_throw(doc->ctx, FZ_ERROR_FORMAT, "页面尺寸无效");

        double scale;
        if (max_w > 0) {
            double sw = (double)max_w / bw;
            double sh = (double)max_h / bh;
            scale = sw < sh ? sw : sh;
        } else {
            scale = (double)dpi / 72.0;
        }

        long long ew = (long long)(bw * scale + 1.0);
        long long eh = (long long)(bh * scale + 1.0);
        if (ew > KP_PDF_MAX_SIDE || eh > KP_PDF_MAX_SIDE ||
            ew * eh > (long long)KP_PDF_MAX_PIXELS)
            fz_throw(doc->ctx, FZ_ERROR_LIMIT, "渲染尺寸过大");

        pix = fz_new_pixmap_from_page(doc->ctx, page,
                                      fz_scale((float)scale, (float)scale),
                                      fz_device_rgb(doc->ctx), 0);
        pw = fz_pixmap_width(doc->ctx, pix);
        ph = fz_pixmap_height(doc->ctx, pix);
        int comp = fz_pixmap_components(doc->ctx, pix);
        if (pw <= 0 || ph <= 0 || comp != 3)
            fz_throw(doc->ctx, FZ_ERROR_GENERIC, "像素格式异常");

        const unsigned char *s = fz_pixmap_samples(doc->ctx, pix);
        size_t stride = (size_t)fz_pixmap_stride(doc->ctx, pix);
        size_t row = (size_t)pw * 3;
        buf = malloc(row * (size_t)ph);
        if (!buf)
            fz_throw(doc->ctx, FZ_ERROR_SYSTEM, "内存不足");
        for (int y = 0; y < ph; y++)
            memcpy(buf + (size_t)y * row, s + (size_t)y * stride, row);
    }
    fz_always(doc->ctx) {
        fz_drop_pixmap(doc->ctx, pix);
        fz_drop_page(doc->ctx, page);
    }
    fz_catch(doc->ctx) {
        rc = map_exception(fz_caught(doc->ctx), KP_PDF_ERR_RENDER);
        copy_mupdf_error(doc->ctx, msg, sizeof msg);
    }
    if (rc) {
        free(buf);
        set_err(err, errsz, "PDF 渲染失败: %s", msg);
        return rc;
    }

    *out_rgb = buf;
    *width = pw;
    *height = ph;
    return 0;
}

int kp_pdf_render_rgb(kp_pdf_t *doc, int index, int dpi,
                      uint8_t **out_rgb, int *width, int *height,
                      char *err, size_t errsz)
{
    return render_page(doc, index, dpi, 0, 0,
                       out_rgb, width, height, err, errsz);
}

int kp_pdf_render_rgb_fit(kp_pdf_t *doc, int index, int max_w, int max_h,
                          uint8_t **out_rgb, int *width, int *height,
                          char *err, size_t errsz)
{
    if (max_w <= 0 || max_h <= 0)
        return KP_PDF_ERR_ARGS;
    return render_page(doc, index, 0, max_w, max_h,
                       out_rgb, width, height, err, errsz);
}
