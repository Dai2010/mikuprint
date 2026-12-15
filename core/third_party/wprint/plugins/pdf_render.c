/*
 * Copyright (C) 2016 The Android Open Source Project
 * Copyright (C) 2016 Mopria Alliance, Inc.
 * Copyright (C) 2013 Hewlett-Packard Development Company, L.P.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * Modified for mikuprint: replaced the JNI/remote-renderer bridge with the
 * in-process MuPDF adapter (kp_pdf_* API).
 */
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "mikuprint.h"
#include "wprint_mupdf.h"
#include "wprint_debug.h"

#define TAG "pdf_render"

typedef struct pdf_render_st {
    /* Public interface. Must be first. */
    pdf_render_ifc_t ifc;
    kp_pdf_t *doc;
} pdf_render_st_t;

static int openDocument(pdf_render_ifc_t *obj, const char *fileName) {
    pdf_render_st_t *self = (pdf_render_st_t *) obj;
    if (self == NULL || fileName == NULL) return 0;

    if (self->doc != NULL) {
        kp_pdf_close(self->doc);
        self->doc = NULL;
    }

    char err[128] = "";
    self->doc = kp_pdf_open_file(fileName, err, sizeof(err));
    if (self->doc == NULL) {
        LOGE("openDocument failed: %s (%s)", fileName, err);
        return 0;
    }
    int pages = kp_pdf_page_count(self->doc);
    return pages > 0 ? pages : 0;
}

static int getPageAttributes(pdf_render_ifc_t *obj, int page, double *width, double *height) {
    pdf_render_st_t *self = (pdf_render_st_t *) obj;
    if (self == NULL || self->doc == NULL || width == NULL || height == NULL) return ERROR;
    return kp_pdf_page_size(self->doc, page - 1, width, height) == 0 ? OK : ERROR;
}

static int renderPageStripe(pdf_render_ifc_t *obj, int page, int width, int height, float zoom,
        char *buffer) {
    pdf_render_st_t *self = (pdf_render_st_t *) obj;
    (void) zoom;
    if (self == NULL || self->doc == NULL || buffer == NULL) return ERROR;
    if (page < 1 || width <= 0 || height <= 0) return ERROR;

    uint8_t *rgb = NULL;
    int rw = 0, rh = 0;
    char err[128] = "";
    if (kp_pdf_render_rgb_fit(self->doc, page - 1, width, height, &rgb, &rw, &rh,
            err, sizeof(err)) != 0) {
        LOGE("renderPageStripe failed: %s", err);
        return ERROR;
    }

    /* 调用方按 width x height x 3 准备缓冲，按实际渲染尺寸拷入，余处留白。 */
    size_t stride = (size_t) width * 3;
    memset(buffer, 0xFF, stride * (size_t) height);
    int copy_w = rw < width ? rw : width;
    int copy_h = rh < height ? rh : height;
    for (int y = 0; y < copy_h; y++) {
        memcpy(buffer + (size_t) y * stride, rgb + (size_t) y * rw * 3, (size_t) copy_w * 3);
    }
    free(rgb);
    return OK;
}

static void destroy(pdf_render_ifc_t *obj) {
    pdf_render_st_t *self = (pdf_render_st_t *) obj;
    if (self == NULL) return;
    if (self->doc != NULL) {
        kp_pdf_close(self->doc);
        self->doc = NULL;
    }
    free(self);
}

pdf_render_ifc_t *create_pdf_render_ifc() {
    pdf_render_st_t *self = (pdf_render_st_t *) calloc(1, sizeof(pdf_render_st_t));
    if (!self) return NULL;

    self->ifc.openDocument = openDocument;
    self->ifc.getPageAttributes = getPageAttributes;
    self->ifc.renderPageStripe = renderPageStripe;
    self->ifc.destroy = destroy;
    self->doc = NULL;
    return &self->ifc;
}
