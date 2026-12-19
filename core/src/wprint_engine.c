#define _POSIX_C_SOURCE 200809L
#include "wprint_engine.h"
#include "wprint_bridge.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cups.h"
#include "ipp_print.h"
#include "ipphelper.h"
#include "lib_wprint.h"
#include "media.h"

static pthread_once_t g_init_once = PTHREAD_ONCE_INIT;
static int g_init_ok = 0;

static const char *pw_cb(const char *prompt)
{
    (void)prompt;
    return "";
}

static void init_once_fn(void)
{
    setenv("CUPS_USER", "guest", 1);
    cupsSetUser("guest");
    cupsSetPasswordCB(pw_cb);
    if (wprintInit() != ERROR) {
        wprintSetSourceInfo("mikuprint", "1.0", "Linux");
        g_init_ok = 1;
    }
}

int kp_wprint_engine_init(void)
{
    pthread_once(&g_init_once, init_once_fn);
    return g_init_ok ? 0 : -1;
}

int kp_wprint_probe_caps(const char *ip, const char *path, int timeout_ms,
                         printer_capabilities_t *out)
{
    if (!ip || !*ip || !out)
        return -1;
    if (kp_wprint_engine_init() != 0)
        return -1;
    if (kp_ipp_circuit_open(ip))
        return -1;
    if (!path || !*path)
        path = "/ipp/print";

    wprint_connect_info_t ci;
    memset(&ci, 0, sizeof ci);
    ci.printer_addr = ip;
    ci.uri_path = path;
    ci.uri_scheme = "ipp";
    ci.port_num = kp_ipp_port();
    ci.timeout = timeout_ms > 0 ? timeout_ms : 4000;
    ci.requesting_user_name = "mikuprint";

    memset(out, 0, sizeof *out);
    status_t result = wprintGetCapabilities(&ci, out);
    if (result != OK) {
        if (result == WPRINT_CAPS_TRANSPORT_ERROR)
            kp_ipp_health_fail(ip);
        return result;
    }
    kp_ipp_health_ok(ip);
    if (out->ippVersionMajor == 0) {
        out->ippVersionMajor = 1;
        out->ippVersionMinor = 1;
    }
    if (!out->httpResource[0])
        snprintf(out->httpResource, sizeof out->httpResource, "%s", path);
    if (!out->stripHeight)
        out->stripHeight = 64;
    return 0;
}

/* ---- job wait ---------------------------------------------------------- */

static pthread_mutex_t g_job_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_wait_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_wait_cond = PTHREAD_COND_INITIALIZER;
static int g_wait_done = 0;
static wJob_t g_pending_job = WPRINT_BAD_JOB_HANDLE;

static void job_cb(wJob_t handle, void *parm)
{
    (void)handle;
    const wprint_job_callback_params_t *p =
        (const wprint_job_callback_params_t *)parm;
    if (!p || p->id != WPRINT_CB_PARAM_JOB_STATE)
        return;
    if (p->param.state == JOB_DONE) {
        pthread_mutex_lock(&g_wait_lock);
        g_wait_done = 1;
        pthread_cond_broadcast(&g_wait_cond);
        pthread_mutex_unlock(&g_wait_lock);
    }
}

static int wait_job_done(int timeout_sec)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_sec;
    pthread_mutex_lock(&g_wait_lock);
    while (!g_wait_done) {
        int rc = pthread_cond_timedwait(&g_wait_cond, &g_wait_lock, &ts);
        if (rc == ETIMEDOUT)
            break;
    }
    int done = g_wait_done;
    pthread_mutex_unlock(&g_wait_lock);
    return done;
}

static void set_error(char *err, size_t n, const char *fmt, ...)
{
    if (!err || !n)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

int kp_wprint_print_files(const char *ip, const printer_capabilities_t *caps_in,
                          const char *mime, const char *const *filepaths,
                          int file_count, int pdf_dir_mode,
                          int width, int height, int dpi,
                          int duplex, int color,
                          const char *media, int scale_mode, int borderless,
                          int *ipp_status_out, int *http_status_out,
                          char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = '\0';
    if (ipp_status_out) *ipp_status_out = -1;
    if (http_status_out) *http_status_out = -1;
    if (!ip || !caps_in || !mime || !filepaths || file_count <= 0 || !filepaths[0])
        return -1;
    if (kp_wprint_engine_init() != 0) {
        set_error(err, errsz, "wprint 引擎初始化失败");
        return -1;
    }
    if (kp_ipp_circuit_open(ip)) {
        set_error(err, errsz, "无法连接 631（IP 服务暂不可用）");
        return KP_PRINT_CAN_FALLBACK;
    }
    int probe_fd = kp_tcp_connect(ip, kp_ipp_port(), 1500);
    if (probe_fd < 0) {
        kp_ipp_health_fail(ip);
        set_error(err, errsz, "无法连接 631");
        return KP_PRINT_CAN_FALLBACK;
    }
    close(probe_fd);

    pthread_mutex_lock(&g_job_lock);
    if (g_pending_job != WPRINT_BAD_JOB_HANDLE) {
        if (!wait_job_done(0)) {
            pthread_mutex_unlock(&g_job_lock);
            set_error(err, errsz, "上一个打印任务尚未结束");
            return -1;
        }
        wprintEndJob(g_pending_job);
        g_pending_job = WPRINT_BAD_JOB_HANDLE;
    }

    printer_capabilities_t caps = *caps_in;
    if (!caps.httpResource[0])
        snprintf(caps.httpResource, sizeof caps.httpResource, "/ipp/print");
    if (!caps.stripHeight)
        caps.stripHeight = 64;

    wprint_job_params_t jp;
    if (wprintGetDefaultJobParams(&jp) != OK) {
        pthread_mutex_unlock(&g_job_lock);
        set_error(err, errsz, "任务参数初始化失败");
        return -1;
    }
    snprintf(jp.job_name, sizeof jp.job_name, "mikuprint");
    snprintf(jp.job_originating_user_name, sizeof jp.job_originating_user_name, "guest");
    jp.num_copies = 1;
    jp.duplex = duplex ? DUPLEX_MODE_BOOK : DUPLEX_MODE_NONE;
    jp.color_space = color ? COLOR_SPACE_COLOR : COLOR_SPACE_MONO;
    jp.borderless = (borderless && caps.borderless && !duplex) ? true : false;

    /* 优先使用调用方明确传入的 IPP 纸型名，其次按光栅像素反推，最后用设备默认/A4。 */
    media_size_t ms;
    int has_media = 0;
    if (media && *media && ipp_find_media_size(media, &ms) >= 0) {
        jp.media_size = ms;
        has_media = 1;
    }

    int is_raster = (width > 0 && height > 0 && dpi > 0);
    if (is_raster) {
        if (!has_media)
            jp.media_size = kp_wprint_media_for_pixels(width, height, dpi);
        jp.source_width = (float)width / (float)dpi;
        jp.source_height = (float)height / (float)dpi;
        if (caps.numSupportedResolutions == 0) {
            caps.supportedResolutions[0] = dpi;
            caps.numSupportedResolutions = 1;
        }
        /* 上层已完成纸面排版（含缩放/边距/拼版），这里必须开启 AUTO_FIT + PORTRAIT，
         * 保证当打印机只支持 600 dpi 而源图是 300 dpi（或可打印区有边距差异）时，
         * wprint_image.c 按纸张物理尺寸等比缩放并居中，而不是 1:1 像素贴左上角或硬裁。 */
        jp.render_flags = RENDER_FLAG_AUTO_FIT |
                          RENDER_FLAG_PORTRAIT_MODE |
                          RENDER_FLAG_CENTER_HORIZONTAL |
                          RENDER_FLAG_CENTER_VERTICAL;
    } else {
        if (!has_media) {
            if (caps.mediaDefault[0] && ipp_find_media_size(caps.mediaDefault, &ms) >= 0)
                jp.media_size = ms;
            else if (caps.numSupportedMediaSizes)
                jp.media_size = caps.supportedMediaSizes[0];
        }
        if (scale_mode == KP_SCALE_ACTUAL) {
            if (caps.ippVersionMajor >= 2)
                snprintf(jp.print_scaling, sizeof jp.print_scaling, "none");
        } else if (scale_mode == KP_SCALE_FILL) {
            jp.render_flags = RENDER_FLAG_AUTO_SCALE |
                              RENDER_FLAG_CENTER_HORIZONTAL |
                              RENDER_FLAG_CENTER_VERTICAL;
            if (caps.ippVersionMajor >= 2)
                snprintf(jp.print_scaling, sizeof jp.print_scaling, "fill");
        } else {
            jp.render_flags = RENDER_FLAG_AUTO_FIT |
                              RENDER_FLAG_AUTO_SCALE |
                              RENDER_FLAG_CENTER_HORIZONTAL |
                              RENDER_FLAG_CENTER_VERTICAL;
            if (caps.ippVersionMajor >= 2)
                snprintf(jp.print_scaling, sizeof jp.print_scaling, "fit");
        }
    }

    if (wprintGetFinalJobParams(&jp, &caps) != OK) {
        pthread_mutex_unlock(&g_job_lock);
        set_error(err, errsz, "任务参数无可用格式");
        return -1;
    }
    if (is_raster) {
        /* wprintGetFinalJobParams 会追加 AUTO_FIT_RENDER_FLAGS 里的 CENTER_ON_ORIENTATION，
         * 导致竖版时清掉垂直居中；这里显式还原双轴居中。 */
        jp.render_flags &= ~RENDER_FLAG_CENTER_ON_ORIENTATION;
        jp.render_flags |= RENDER_FLAG_PORTRAIT_MODE |
                           RENDER_FLAG_CENTER_HORIZONTAL |
                           RENDER_FLAG_CENTER_VERTICAL;
    }
    jp.pdf_render_resolution = jp.pixel_units > 0 ? (int)jp.pixel_units : 300;

    pthread_mutex_lock(&g_wait_lock);
    g_wait_done = 0;
    pthread_mutex_unlock(&g_wait_lock);
    ipp_print_reset_status();

    int use_dir_mode = pdf_dir_mode || (file_count > 1);
    char dirbuf[256] = "";
    const char *start_path = filepaths[0];
    if (use_dir_mode) {
        const char *td = getenv("TMPDIR");
        if (!td || !*td) td = "/tmp";
        snprintf(dirbuf, sizeof dirbuf, "%s/kpjob-XXXXXX", td);
        if (!mkdtemp(dirbuf)) {
            pthread_mutex_unlock(&g_job_lock);
            set_error(err, errsz, "临时目录创建失败");
            return -1;
        }
        start_path = dirbuf;
    }

    wJob_t job = wprintStartJob(ip, kp_ipp_port(), &jp, &caps, mime, start_path,
                                job_cb, NULL, "ipp");
    if (job == WPRINT_BAD_JOB_HANDLE) {
        int e = errno;
        if (dirbuf[0]) rmdir(dirbuf);
        pthread_mutex_unlock(&g_job_lock);
        if (e == EBADRQC) {
            set_error(err, errsz, "设备不支持可用打印格式");
            return -1;
        }
        set_error(err, errsz, "无法创建打印任务: %s", strerror(e));
        return -1;
    }

    int page_failed = 0;
    if (use_dir_mode) {
        for (int i = 0; i < file_count; i++) {
            bool is_last = (i == file_count - 1);
            if (wprintPage(job, i + 1, filepaths[i], is_last,
                           pdf_dir_mode ? true : false, 0, 0, 0, 0) != OK) {
                page_failed = 1;
                break;
            }
        }
    }
    const char *value = getenv("KP_JOB_TIMEOUT_SEC");
    char *end = NULL;
    long seconds = value ? strtol(value, &end, 10) : 0;
    if (seconds <= 0 || seconds > 3600 || *end) {
        seconds = 60 + (file_count > 1 ? file_count * 15 : 0);
        if (seconds > 300) seconds = 300;
    }
    int finished = !page_failed && wait_job_done((int)seconds);
    if (!finished) {
        wprintCancelJob(job);
        if (!wait_job_done(2)) g_pending_job = job;
    }
    if (g_pending_job == WPRINT_BAD_JOB_HANDLE)
        wprintEndJob(job);
    /* wprintPage references the caller's absolute file; the directory is only a job marker. */
    if (dirbuf[0]) rmdir(dirbuf);

    int ipp_st = -1, http_st = -1, data_started = 0, got_response = 0;
    ipp_print_last_status(&ipp_st, &http_st, &data_started, &got_response);
    pthread_mutex_unlock(&g_job_lock);

    if (!finished) {
        set_error(err, errsz, page_failed ? "添加页面失败" : "打印超时，请检查队列");
        return -3;
    }
    if (http_status_out) *http_status_out = http_st;
    if (http_st >= 400) {
        set_error(err, errsz, "HTTP %d", http_st);
        if (!data_started &&
            (http_st == 404 || http_st == 405 || http_st == 415 || http_st == 501))
            return KP_PRINT_CAN_FALLBACK;
        return -1;
    }
    if (!got_response) {
        if (data_started) {
            kp_ipp_health_fail(ip);
            set_error(err, errsz, "631 已发出，没有回执");
            return -2;
        }
        set_error(err, errsz, "未收到 IPP 作业响应");
        return -1;
    }
    kp_ipp_health_ok(ip);
    if (ipp_status_out) *ipp_status_out = ipp_st;
    if (ipp_st >= 0 && ipp_st < 0x0100 && data_started)
        return 0;
    if (ipp_st == 0x0411 || ipp_st == 0x040A) {
        set_error(err, errsz, "设备不接受 %s", mime);
        return KP_PRINT_CAN_FALLBACK;
    }
    if (ipp_st == 0x0405) {
        set_error(err, errsz, "IPP 超时 (0x0405)，请检查队列");
        return -3;
    }
    if (ipp_st == 0x0507)
        set_error(err, errsz, "设备忙，稍后重试");
    else
        set_error(err, errsz, "设备未确认任务 (0x%04x)", ipp_st);
    return -1;
}

int kp_wprint_print_file(const char *ip, const printer_capabilities_t *caps,
                         const char *mime, const char *filepath, int pdf_dir_mode,
                         int width, int height, int dpi,
                         int duplex, int color,
                         const char *media, int scale_mode, int borderless,
                         int *ipp_status_out, int *http_status_out,
                         char *err, size_t errsz)
{
    const char *files[1] = { filepath };
    return kp_wprint_print_files(ip, caps, mime, files, 1, pdf_dir_mode,
                                 width, height, dpi, duplex, color,
                                 media, scale_mode, borderless,
                                 ipp_status_out, http_status_out,
                                 err, errsz);
}
