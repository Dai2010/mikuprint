#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* IPP 1.1 最小子集：Get-Printer-Attributes + Digest 认证。
 * 只读，不会产生打印作业。 */

#define IPP_OP_GET_ATTRS 0x000B
#define TAG_OP_ATTRS     0x01
#define TAG_JOB_ATTRS    0x02
#define TAG_END          0x03

static size_t put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
    return 2;
}

static size_t put_attr(uint8_t *buf, uint8_t tag, const char *name,
                       const char *val, size_t vlen)
{
    size_t nl = strlen(name);
    size_t o = 0;
    buf[o++] = tag;
    o += put_u16(buf + o, (uint16_t)nl);
    memcpy(buf + o, name, nl);
    o += nl;
    o += put_u16(buf + o, (uint16_t)vlen);
    if (vlen)
        memcpy(buf + o, val, vlen);
    return o + vlen;
}

static size_t build_get_attrs(uint8_t *buf, const char *uri)
{
    size_t o = 0;
    buf[o++] = 0x01; /* version 1.1 */
    buf[o++] = 0x01;
    o += put_u16(buf + o, IPP_OP_GET_ATTRS);
    o += put_u16(buf + o, 0);
    o += put_u16(buf + o, 1); /* request-id 1 */

    buf[o++] = TAG_OP_ATTRS;
    o += put_attr(buf + o, 0x47, "attributes-charset", "utf-8", 5);
    o += put_attr(buf + o, 0x48, "attributes-natural-language", "en", 2);
    o += put_attr(buf + o, 0x45, "printer-uri", uri, strlen(uri));
    o += put_attr(buf + o, 0x42, "requesting-user-name", "mikuprint", 9);
    buf[o++] = TAG_END;
    return o;
}

typedef struct {
    int      status;
    char     www_auth[512];
    kp_buf_t body;
} http_resp_t;

static int http_post(const char *ip, int port, const char *path,
                     const uint8_t *body, size_t blen, const char *auth,
                     int timeout_ms, http_resp_t *out)
{
    int fd = kp_tcp_connect(ip, port, timeout_ms);
    if (fd < 0)
        return -1;

    char hdr[1024];
    int n = snprintf(hdr, sizeof hdr,
                     "POST %s HTTP/1.1\r\n"
                     "Host: %s:%d\r\n"
                     "Content-Type: application/ipp\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "%s%s"
                     "\r\n",
                     path, ip, port, blen,
                     auth ? "Authorization: " : "",
                     auth ? auth : "");
    if (n <= 0) {
        close(fd);
        return -1;
    }
    if (kp_tcp_send_all(fd, hdr, (size_t)n) != 0 ||
        kp_tcp_send_all(fd, body, blen) != 0) {
        close(fd);
        return -2;   /* 请求没写干净，对端可能已经收到一部分 */
    }

    kp_buf_t raw = {0};
    kp_tcp_read_http(fd, &raw, timeout_ms);
    close(fd);

    if (!raw.p) {
        kp_buf_free(&raw);
        return -3;   /* 发出去了却没回执，作业可能已被收下 */
    }

    out->status = 0;
    sscanf(raw.p, "HTTP/%*d.%*d %d", &out->status);
    out->www_auth[0] = '\0';

    const char *p = raw.p;
    const char *hdr_end = strstr(raw.p, "\r\n\r\n");
    const char *limit = hdr_end ? hdr_end : raw.p + raw.len;

    while (p < limit) {
        const char *eol = strstr(p, "\r\n");
        if (!eol || eol > limit)
            break;
        if (strncasecmp(p, "WWW-Authenticate:", 17) == 0) {
            const char *v = p + 17;
            while (*v == ' ')
                v++;
            size_t l = (size_t)(eol - v);
            if (l >= sizeof out->www_auth)
                l = sizeof out->www_auth - 1;
            memcpy(out->www_auth, v, l);
            out->www_auth[l] = '\0';
        }
        p = eol + 2;
    }

    int chunked = 0;
    if (hdr_end) {
        size_t hl = (size_t)(hdr_end - raw.p);
        char *hcopy = malloc(hl + 1);
        if (hcopy) {
            memcpy(hcopy, raw.p, hl);
            hcopy[hl] = '\0';
            if (strcasestr(hcopy, "transfer-encoding:") && strcasestr(hcopy, "chunked"))
                chunked = 1;
            free(hcopy);
        }
    }

    if (hdr_end)
        kp_buf_add(&out->body, hdr_end + 4, raw.len - (size_t)(hdr_end + 4 - raw.p));
    if (chunked)
        kp_dechunk(&out->body);
    if (kp_log_active()) {
        kp_log_line("IPP %s:%d%s -> %d req=%zu resp=%zu",
                    ip, port, path, out->status, blen, raw.len);
        kp_log_blob("  >", body, blen);
        kp_log_blob("  <", raw.p, raw.len);
    }
    if (getenv("KP_DEBUG")) {
        size_t show = raw.len < 320 ? raw.len : 320;
        fprintf(stderr, "[http] raw[%zu]: ", raw.len);
        for (size_t i = 0; i < show; i++)
            fputc(raw.p[i] >= 32 && raw.p[i] < 127 ? raw.p[i] : '.', stderr);
        fprintf(stderr, "\n");
    }
    kp_buf_free(&raw);
    return 0;
}

static void digest_field(const char *hdr, const char *key, char *out, size_t n)
{
    out[0] = '\0';
    size_t kl = strlen(key);
    const char *p = hdr;
    while (p && *p) {
        p = strcasestr(p, key);
        if (!p)
            return;
        p += kl;
        while (*p == ' ')
            p++;
        if (*p != '=')
            continue;
        p++;
        while (*p == ' ')
            p++;
        if (*p == '"') {
            p++;
            const char *e = strchr(p, '"');
            if (!e)
                return;
            size_t l = (size_t)(e - p);
            if (l >= n)
                l = n - 1;
            memcpy(out, p, l);
            out[l] = '\0';
            return;
        }
        size_t l = strcspn(p, ", \r\n");
        if (l >= n)
            l = n - 1;
        memcpy(out, p, l);
        out[l] = '\0';
        return;
    }
}

static int build_digest_auth(const char *www_auth, const char *path,
                             char *out, size_t n)
{
    char realm[128], nonce[160], qop[32], opaque[160];
    digest_field(www_auth, "realm", realm, sizeof realm);
    digest_field(www_auth, "nonce", nonce, sizeof nonce);
    digest_field(www_auth, "qop", qop, sizeof qop);
    digest_field(www_auth, "opaque", opaque, sizeof opaque);
    if (!realm[0] || !nonce[0])
        return -1;

    const char *user = "guest";
    const char *pass = "";

    char a1[320], a2[256], ha1[33], ha2[33], resp[33];
    snprintf(a1, sizeof a1, "%s:%s:%s", user, realm, pass);
    kp_md5_hex(a1, ha1);
    snprintf(a2, sizeof a2, "POST:%s", path);
    kp_md5_hex(a2, ha2);

    if (qop[0]) {
        char a3[512];
        snprintf(a3, sizeof a3, "%s:%s:00000001:mikuprint1:auth:%s", ha1, nonce, ha2);
        kp_md5_hex(a3, resp);
        snprintf(out, n,
                 "Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", "
                 "uri=\"%s\", response=\"%s\", algorithm=MD5, qop=auth, "
                 "nc=00000001, cnonce=\"mikuprint1\"%s%s%s",
                 user, realm, nonce, path, resp,
                 opaque[0] ? ", opaque=\"" : "", opaque[0] ? opaque : "",
                 opaque[0] ? "\"" : "");
    } else {
        char a3[512];
        snprintf(a3, sizeof a3, "%s:%s:%s", ha1, nonce, ha2);
        kp_md5_hex(a3, resp);
        snprintf(out, n,
                 "Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", "
                 "uri=\"%s\", response=\"%s\", algorithm=MD5%s%s%s",
                 user, realm, nonce, path, resp,
                 opaque[0] ? ", opaque=\"" : "", opaque[0] ? opaque : "",
                 opaque[0] ? "\"" : "");
    }
    return 0;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static uint32_t mime_to_fmt(const char *m)
{
    if (!strcasecmp(m, "image/urf")) return KP_FMT_URF;
    if (!strcasecmp(m, "image/pwg-raster")) return KP_FMT_PWG;
    if (!strcasecmp(m, "application/PCLm")) return KP_FMT_PCLM;
    if (!strcasecmp(m, "application/pdf")) return KP_FMT_PDF;
    if (!strcasecmp(m, "application/vnd.hp-PCLXL")) return KP_FMT_PCL6;
    if (!strcasecmp(m, "application/vnd.hp-PCL")) return KP_FMT_PCL5;
    return 0;
}

int kp_ipp_get_attributes(const char *ip, int timeout_ms,
                          kp_device_profile_t *out)
{
    if (!ip || !out)
        return -1;

    const char *path = "/ipp/print";
    char uri[128];
    snprintf(uri, sizeof uri, "ipp://%s:631%s", ip, path);

    uint8_t req[1024];
    size_t rlen = build_get_attrs(req, uri);

    http_resp_t r;
    memset(&r, 0, sizeof r);
    if (http_post(ip, 631, path, req, rlen, NULL, timeout_ms, &r) != 0)
        return -1;

    if (r.status == 401 && r.www_auth[0]) {
        char auth[768];
        if (build_digest_auth(r.www_auth, path, auth, sizeof auth) == 0) {
            kp_buf_free(&r.body);
            memset(&r, 0, sizeof r);
            /* 重发的结果不能丢：失败就当这次探测没成功，别去读空响应。 */
            if (http_post(ip, 631, path, req, rlen, auth, timeout_ms, &r) != 0)
                return -1;
        }
    }

    if (r.status != 200 || !r.body.p || r.body.len < 8) {
        if (getenv("KP_DEBUG"))
            fprintf(stderr, "[ipp] status=%d body=%zu auth=%s\n",
                    r.status, r.body.len, r.www_auth[0] ? r.www_auth : "-");
        kp_buf_free(&r.body);
        return -1;
    }

    if (getenv("KP_DEBUG"))
        fprintf(stderr, "[ipp] status=%d body=%zu\n", r.status, r.body.len);

    const uint8_t *p = (const uint8_t *)r.body.p;
    size_t len = r.body.len;
    if (getenv("KP_DEBUG"))
        fprintf(stderr, "[ipp] head=%02x%02x%02x%02x%02x%02x%02x%02x\n",
                p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
    if (rd16(p + 2) != 0x0000) {
        kp_buf_free(&r.body);
        return -1;
    }

    size_t off = 8;
    char cur[96] = "";
    char sides[1024] = "";
    char reasons[192] = "";
    char make_model[128] = "";

    while (off < len) {
        uint8_t tag = p[off++];
        if (tag == TAG_END)
            break;
        if (tag < 0x10)
            continue;
        if (off + 2 > len)
            break;
        uint16_t nl = rd16(p + off);
        off += 2;
        if (nl && off + nl > len)
            break;
        if (nl) {
            size_t cp = nl < sizeof cur - 1 ? nl : sizeof cur - 1;
            memcpy(cur, p + off, cp);
            cur[cp] = '\0';
            off += nl;
        }
        if (off + 2 > len)
            break;
        uint16_t vl = rd16(p + off);
        off += 2;
        if (off + vl > len)
            break;
        const uint8_t *v = p + off;

        if (!strcmp(cur, "printer-name") && tag == 0x42)
            snprintf(out->name, sizeof out->name, "%.*s", (int)vl, (const char *)v);
        else if (!strcmp(cur, "printer-info") && tag == 0x41 && !out->name[0])
            snprintf(out->name, sizeof out->name, "%.*s", (int)vl, (const char *)v);
        else if (!strcmp(cur, "printer-make-and-model") && tag == 0x41)
            snprintf(make_model, sizeof make_model, "%.*s", (int)vl, (const char *)v);
        else if (!strcmp(cur, "printer-uuid") && tag == 0x45)
            snprintf(out->uuid, sizeof out->uuid, "%.*s", (int)vl, (const char *)v);
        else if (!strcmp(cur, "document-format-supported") && tag == 0x49) {
            char m[96];
            snprintf(m, sizeof m, "%.*s", (int)vl, (const char *)v);
            out->supported_formats |= mime_to_fmt(m);
        } else if (!strcmp(cur, "sides-supported") && tag == 0x44) {
            if (strlen(sides) + vl + 2 < sizeof sides) {
                if (sides[0])
                    strcat(sides, ",");
                strncat(sides, (const char *)v, vl);
            }
        } else if (!strcmp(cur, "color-supported") && tag == 0x22) {
            if (vl >= 1)
                out->color = v[0] ? KP_COLOR_COLOR : KP_COLOR_MONO;
        } else if (!strcmp(cur, "printer-state-reasons") && tag == 0x44) {
            if (strlen(reasons) + vl + 2 < sizeof reasons) {
                if (reasons[0])
                    strcat(reasons, ",");
                strncat(reasons, (const char *)v, vl);
            }
        } else if (!strcmp(cur, "printer-is-accepting-jobs") && tag == 0x22) {
            if (vl >= 1)
                out->accepting_jobs = v[0] ? 1 : 0;
        } else if (!strcmp(cur, "printer-state") && tag == 0x21) {
            if (vl == 4)
                out->state = (int32_t)(((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) |
                                       ((uint32_t)v[2] << 8) | v[3]);
        } else if (!strcmp(cur, "printer-state-message") && tag == 0x41) {
            snprintf(out->state_message, sizeof out->state_message, "%.*s", (int)vl,
                     (const char *)v);
        }

        off += vl;
    }
    kp_buf_free(&r.body);

    /* 型号比 printer-name（常是主机名 HP28B3FD）更像设备名。 */
    if (make_model[0]) {
        snprintf(out->name, sizeof out->name, "%s", make_model);
        snprintf(out->model, sizeof out->model, "%s", make_model);
    }

    if (sides[0])
        out->duplex = strstr(sides, "two-sided") ? KP_DUPLEX_SUPPORTED
                                                 : KP_DUPLEX_SIMPLEX_ONLY;
    snprintf(out->status, sizeof out->status, "%s", reasons);

    out->usable_protocols |= KP_PORT_IPP_631;
    return 0;
}

int kp_ipp_state_only(const char *ip, int timeout_ms,
                      char *status, size_t status_sz,
                      uint8_t *accepting)
{
    kp_device_profile_t p;
    memset(&p, 0, sizeof p);
    if (kp_ipp_get_attributes(ip, timeout_ms, &p) != 0)
        return -1;
    if (status && status_sz)
        snprintf(status, status_sz, "%s", p.status);
    if (accepting)
        *accepting = p.accepting_jobs;
    return 0;
}

/* ---------- Print-Job ---------- */

static size_t put_int_attr(uint8_t *buf, const char *name, int32_t v)
{
    size_t nl = strlen(name), o = 0;
    buf[o++] = 0x21;
    o += put_u16(buf + o, (uint16_t)nl);
    memcpy(buf + o, name, nl);
    o += nl;
    o += put_u16(buf + o, 4);
    buf[o++] = (uint8_t)(v >> 24);
    buf[o++] = (uint8_t)(v >> 16);
    buf[o++] = (uint8_t)(v >> 8);
    buf[o++] = (uint8_t)v;
    return o;
}

static size_t build_print_job(uint8_t *buf, const char *uri, const char *fmt,
                              int copies, int duplex)
{
    size_t o = 0;
    buf[o++] = 0x01;
    buf[o++] = 0x01;
    o += put_u16(buf + o, 0x0002); /* Print-Job */
    o += put_u16(buf + o, 0);
    o += put_u16(buf + o, 2);      /* request-id */

    buf[o++] = TAG_OP_ATTRS;
    o += put_attr(buf + o, 0x47, "attributes-charset", "utf-8", 5);
    o += put_attr(buf + o, 0x48, "attributes-natural-language", "en", 2);
    o += put_attr(buf + o, 0x45, "printer-uri", uri, strlen(uri));
    o += put_attr(buf + o, 0x42, "requesting-user-name", "mikuprint", 9);
    o += put_attr(buf + o, 0x42, "job-name", "mikuprint", 9);
    o += put_attr(buf + o, 0x49, "document-format", fmt, strlen(fmt));

    buf[o++] = TAG_JOB_ATTRS;
    o += put_int_attr(buf + o, "copies", copies > 0 ? copies : 1);
    const char *sides = duplex ? "two-sided-long-edge" : "one-sided";
    o += put_attr(buf + o, 0x44, "sides", sides, strlen(sides));
    buf[o++] = TAG_END;
    return o;
}

int kp_ipp_send_document(const char *ip, const char *path, const char *fmt,
                         const uint8_t *data, size_t len, int copies, int duplex,
                         int *ipp_status, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (ipp_status)
        *ipp_status = -1;

    char uri[128];
    snprintf(uri, sizeof uri, "ipp://%s:631%s", ip, path);

    uint8_t hdr[2048];
    size_t hlen = build_print_job(hdr, uri, fmt, copies, duplex);

    uint8_t *body = malloc(hlen + len);
    if (!body) {
        if (err && errsz) snprintf(err, errsz, "内存不足");
        return -1;
    }
    memcpy(body, hdr, hlen);
    memcpy(body + hlen, data, len);

    http_resp_t r;
    memset(&r, 0, sizeof r);
    int cr = http_post(ip, 631, path, body, hlen + len, NULL, 8000, &r);
    if (cr != 0) {
        free(body);
        /* -1 连不上，一个字节都没发；其余情况作业可能已经进了设备。 */
        if (ipp_status)
            *ipp_status = (cr == -1) ? -1 : -2;
        if (err && errsz)
            snprintf(err, errsz, cr == -1 ? "无法连接 631" : "631 已发出，没有回执");
        return -1;
    }

    if (r.status == 401 && r.www_auth[0]) {
        char auth[768];
        if (build_digest_auth(r.www_auth, path, auth, sizeof auth) == 0) {
            kp_buf_free(&r.body);
            memset(&r, 0, sizeof r);
            cr = http_post(ip, 631, path, body, hlen + len, auth, 8000, &r);
            if (cr != 0) {
                free(body);
                if (ipp_status)
                    *ipp_status = (cr == -1) ? -1 : -2;
                if (err && errsz)
                    snprintf(err, errsz,
                             cr == -1 ? "无法连接 631" : "631 已发出，没有回执");
                return -1;
            }
        }
    }
    free(body);

    int rc = -1;
    if (r.status == 200 && r.body.p && r.body.len >= 8) {
        const uint8_t *p = (const uint8_t *)r.body.p;
        uint16_t st = rd16(p + 2);
        if (st == 0x0000) {
            rc = 0;
        } else {
            if (ipp_status)
                *ipp_status = (int)st;
            if (err && errsz)
                snprintf(err, errsz, "IPP 状态 0x%04x", st);
        }
    } else if (err && errsz) {
        snprintf(err, errsz, "HTTP %d", r.status);
    }
    kp_buf_free(&r.body);
    return rc;
}
