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
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "wprint_image.h"
#include "wprint_mupdf.h"

typedef struct {
    FILE *f;
    long offset;
    int dpi;
    unsigned w, h;
    unsigned char *row;
} ppm_state_t;

static int ppm_token(FILE *f, char *buf, size_t n) {
    int c;
    for (;;) {
        c = fgetc(f);
        if (c == EOF) return -1;
        if (c == '#') {
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        break;
    }
    size_t i = 0;
    while (c != EOF && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
        if (i + 1 < n) buf[i++] = (char) c;
        c = fgetc(f);
    }
    buf[i] = '\0';
    return (int) i;
}

int wprint_ppm_parse(FILE *f, unsigned *w, unsigned *h, int *dpi, long *data_off) {
    char tok[64];
    if (ppm_token(f, tok, sizeof tok) < 0 || strcmp(tok, "P6") != 0) return -1;
    if (ppm_token(f, tok, sizeof tok) < 0) return -1;
    int d = atoi(tok);
    if (ppm_token(f, tok, sizeof tok) < 0) return -1;
    unsigned ww = (unsigned) strtoul(tok, NULL, 10);
    if (ppm_token(f, tok, sizeof tok) < 0) return -1;
    unsigned hh = (unsigned) strtoul(tok, NULL, 10);
    if (ppm_token(f, tok, sizeof tok) < 0) return -1;
    if (strtoul(tok, NULL, 10) != 255) return -1;
    if (d <= 0 || d > 2400 || ww == 0 || hh == 0 || ww > 30000 || hh > 30000) return -1;
    *w = ww;
    *h = hh;
    *dpi = d;
    *data_off = ftell(f);
    return 0;
}

static void _ppm_state_free(wprint_image_info_t *image_info) {
    if (!image_info) return;
    ppm_state_t *st = (ppm_state_t *) image_info->decoder_data.pdf_info.bitmap_ptr;
    if (st) {
        if (st->f) fclose(st->f);
        free(st->row);
        free(st);
        image_info->decoder_data.pdf_info.bitmap_ptr = NULL;
    }
}

static void _ppm_init(wprint_image_info_t *image_info) {
    (void) image_info;
}

static status_t _ppm_get_hdr(wprint_image_info_t *image_info) {
    if (!image_info || !image_info->decoder_data.urlPath) return ERROR;
    _ppm_state_free(image_info);
    FILE *f = fopen(image_info->decoder_data.urlPath, "rb");
    if (!f) return ERROR;
    unsigned w = 0, h = 0;
    int dpi = 0;
    long off = 0;
    if (wprint_ppm_parse(f, &w, &h, &dpi, &off) != 0) {
        fclose(f);
        return ERROR;
    }
    ppm_state_t *st = (ppm_state_t *) calloc(1, sizeof *st);
    if (!st) {
        fclose(f);
        return ERROR;
    }
    st->f = f;
    st->offset = off;
    st->dpi = dpi;
    st->w = w;
    st->h = h;
    st->row = (unsigned char *) malloc((size_t) w * 3);
    if (!st->row) {
        fclose(f);
        free(st);
        return ERROR;
    }
    image_info->decoder_data.pdf_info.bitmap_ptr = st;
    image_info->width = w;
    image_info->height = h;
    image_info->num_components = 3;
    return OK;
}

static unsigned char *_ppm_decode_row(wprint_image_info_t *image_info, int row) {
    if (!image_info) return NULL;
    ppm_state_t *st = (ppm_state_t *) image_info->decoder_data.pdf_info.bitmap_ptr;
    if (!st || !st->row) return NULL;
    if (row < 0 || (unsigned) row >= st->h) {
        memset(st->row, 0xFF, (size_t) st->w * 3);
        return st->row;
    }
    if (fseek(st->f, st->offset + (long) row * (long) (st->w * 3), SEEK_SET) != 0)
        return NULL;
    if (fread(st->row, 1, (size_t) st->w * 3, st->f) != (size_t) st->w * 3)
        return NULL;
    return st->row;
}

static status_t _ppm_cleanup(wprint_image_info_t *image_info) {
    _ppm_state_free(image_info);
    return OK;
}

static status_t _ppm_supports_subsampling(wprint_image_info_t *image_info) {
    (void) image_info;
    return ERROR;
}

static int _ppm_native_units(wprint_image_info_t *image_info) {
    ppm_state_t *st = image_info
            ? (ppm_state_t *) image_info->decoder_data.pdf_info.bitmap_ptr : NULL;
    return st && st->dpi > 0 ? st->dpi : 300;
}

static const image_decode_ifc_t _ppm_decode_ifc = {
        &_ppm_init, &_ppm_get_hdr, &_ppm_decode_row, &_ppm_cleanup,
        &_ppm_supports_subsampling, &_ppm_native_units,
};

const image_decode_ifc_t *wprint_image_get_decode_ifc(wprint_image_info_t *image_info) {
    if ((image_info != NULL) && (image_info->mime_type != NULL)) {
        if (strcasecmp(image_info->mime_type, MIME_TYPE_KP_PIXMAP) == 0) {
            return &_ppm_decode_ifc;
        }
        // Only PDF will be provided by upper layer
        if (strcasecmp(image_info->mime_type, MIME_TYPE_PDF) == 0) {
            return wprint_mupdf_decode_ifc;
        }
    }
    return NULL;
}

int wprint_image_init(wprint_image_info_t *image_info, const char *image_url, const int page_num) {
    if (image_info == NULL) return ERROR;

    image_info->decoder_data.urlPath = image_url;
    image_info->decoder_data.page = page_num;

    const image_decode_ifc_t *decode_ifc = wprint_image_get_decode_ifc(image_info);
    if ((decode_ifc != NULL) && (decode_ifc->init != NULL)) {
        decode_ifc->init(image_info);
        image_info->decode_ifc = decode_ifc;
        return OK;
    }
    return ERROR;
}
