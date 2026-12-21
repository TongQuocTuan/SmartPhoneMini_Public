// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Chup man hinh. Xem screenshot.h.
//
// - lv_timer mot lan (khong gan voi app nao) -> lv_snapshot_take(screen, RGB565) roi lv_layer_top /
//   lv_layer_sys (ARGB8888) tron len, dung ngay file BMP (header + hang tu duoi len) trong bo dem PSRAM
//   va huy anh chup LVGL ngay (dinh ~530 KB PSRAM trong vai chuc ms).
// - Task ghi (stack PSRAM, chi ghi the nho) tao /sdcard/Screenshots, khong de len file co san
//   (them " (1)"), giai phong bo dem ngay sau khi ghi, bao ket qua bang notify_post_async.
#include "ui/screenshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "lvgl.h"
#include "apps/photo_util.h"
#include "sys/sdcard.h"
#include "sys/xfer_util.h"
#include "ui/notify.h"

#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char *TAG = "screenshot";

static lv_timer_t *s_timer;
static uint32_t s_due;            // lv_tick luc chup
static volatile bool s_busy;

typedef struct {
    uint8_t *bmp;                 // header + du lieu (PSRAM)
    size_t len;
    char name[40];
} job_t;

// ---------------------------------------------------------------- thuan

void screenshot_file_name(const struct tm *tm, char *out, size_t n)
{
    snprintf(out, n, "scr-%04d%02d%02d-%02d%02d%02d.bmp", (tm->tm_year + 1900) % 10000, (tm->tm_mon + 1) % 100,
             tm->tm_mday % 100, tm->tm_hour % 100, tm->tm_min % 100, tm->tm_sec % 100);
}

void screenshot_565_to_bgr(const uint16_t *src, uint8_t *dst, int n)
{
    for (int i = 0; i < n; i++) {
        uint16_t v = src[i];
        uint8_t r = (uint8_t)((v >> 11) & 0x1F), g = (uint8_t)((v >> 5) & 0x3F), b = (uint8_t)(v & 0x1F);
        *dst++ = (uint8_t)((b << 3) | (b >> 2));
        *dst++ = (uint8_t)((g << 2) | (g >> 4));
        *dst++ = (uint8_t)((r << 3) | (r >> 2));
    }
}

void screenshot_blend_bgra(uint8_t *dst, const uint8_t *bgra, int n)
{
    for (int i = 0; i < n; i++, dst += 3, bgra += 4) {
        uint32_t a = bgra[3];
        if (a == 0) {
            continue;
        }
        if (a == 255) {
            dst[0] = bgra[0];
            dst[1] = bgra[1];
            dst[2] = bgra[2];
            continue;
        }
        for (int c = 0; c < 3; c++) {
            dst[c] = (uint8_t)((bgra[c] * a + dst[c] * (255 - a) + 127) / 255);
        }
    }
}

// ---------------------------------------------------------------- ghi file

static bool sd_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static void writer(void *arg)
{
    job_t *j = (job_t *)arg;
    bool ok = false;
    const char *why = "No SD card";
    char path[XFER_PATH_MAX];
    if (sdcard_io_begin()) {
        struct stat st;
        if (stat(SCREENSHOT_DIR, &st) != 0) {
            mkdir(SCREENSHOT_DIR, 0775);
        }
        why = "Cannot save screenshot";
        if (xfer_unique_path(SCREENSHOT_DIR, j->name, sd_exists, path, sizeof(path))) {
            FILE *f = fopen(path, "wb");
            if (f) {
                ok = fwrite(j->bmp, 1, j->len, f) == j->len;
                if (fclose(f) != 0) {
                    ok = false;
                }
                if (!ok) {
                    remove(path);   // file do dang cua ta
                    why = "Screenshot not saved (card full?)";
                }
            }
        }
        sdcard_io_end();
    }
    heap_caps_free(j->bmp);
    if (ok) {
        ESP_LOGI(TAG, "saved %s", path);
        notify_post_async(LV_SYMBOL_IMAGE, "Screenshot saved");
    } else {
        notify_post_async(LV_SYMBOL_WARNING, why);
    }
    heap_caps_free(j);
    s_busy = false;
    vTaskDeleteWithCaps(NULL);
}

// ---------------------------------------------------------------- chup (task LVGL)

// Tron mot lop (layer_top / layer_sys) len anh BGR (hang tu tren xuong, stride w*3 -> sap xep sau)
static void blend_layer(lv_obj_t *layer, uint8_t *bgr, int32_t w, int32_t h)
{
    if (!layer || lv_obj_get_child_count(layer) == 0) {
        return;   // lop rong: bo qua (khoi ton 300 KB)
    }
    lv_draw_buf_t *b = lv_snapshot_take(layer, LV_COLOR_FORMAT_ARGB8888);
    if (!b) {
        ESP_LOGW(TAG, "layer snapshot failed");
        return;
    }
    int32_t lw = b->header.w < w ? b->header.w : w;
    int32_t lh = b->header.h < h ? b->header.h : h;
    for (int32_t y = 0; y < lh; y++) {
        screenshot_blend_bgra(bgr + (size_t)y * w * 3, b->data + (size_t)y * b->header.stride, lw);
    }
    lv_draw_buf_destroy(b);
}

static void take_now(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_update_layout(scr);
    lv_draw_buf_t *sb = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB565);
    if (!sb) {
        s_busy = false;
        notify_post(LV_SYMBOL_WARNING, "Screenshot failed (memory)");
        return;
    }
    int32_t w = sb->header.w, h = sb->header.h;
    uint32_t row = bmp_row_bytes24((uint32_t)w);
    size_t len = BMP_HDR_SIZE + (size_t)row * h;
    uint8_t *bmp = heap_caps_malloc(len, PSRAM_CAPS);
    uint8_t *bgr = heap_caps_malloc((size_t)w * h * 3, PSRAM_CAPS);   // anh tam, hang tu tren xuong
    job_t *j = heap_caps_calloc(1, sizeof(job_t), PSRAM_CAPS);
    if (!bmp || !bgr || !j) {
        heap_caps_free(bmp);
        heap_caps_free(bgr);
        heap_caps_free(j);
        lv_draw_buf_destroy(sb);
        s_busy = false;
        notify_post(LV_SYMBOL_WARNING, "Screenshot failed (memory)");
        return;
    }
    for (int32_t y = 0; y < h; y++) {
        screenshot_565_to_bgr((const uint16_t *)(sb->data + (size_t)y * sb->header.stride), bgr + (size_t)y * w * 3, w);
    }
    lv_draw_buf_destroy(sb);
    blend_layer(lv_layer_top(), bgr, w, h);
    blend_layer(lv_layer_sys(), bgr, w, h);

    bmp_header24(bmp, (uint32_t)w, (uint32_t)h);
    for (int32_t y = 0; y < h; y++) {   // BMP: hang duoi cung truoc
        uint8_t *dst = bmp + BMP_HDR_SIZE + (size_t)(h - 1 - y) * row;
        memcpy(dst, bgr + (size_t)y * w * 3, (size_t)w * 3);
        memset(dst + w * 3, 0, row - (uint32_t)w * 3);
    }
    heap_caps_free(bgr);

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    screenshot_file_name(&tm, j->name, sizeof(j->name));
    j->bmp = bmp;
    j->len = len;
    // Stack PSRAM: task chi ghi the nho (khong flash/NVS/SPIFFS)
    if (xTaskCreatePinnedToCoreWithCaps(writer, "scr_write", 4096, j, 3, NULL, 0, PSRAM_CAPS) != pdPASS) {
        heap_caps_free(bmp);
        heap_caps_free(j);
        s_busy = false;
        notify_post(LV_SYMBOL_WARNING, "Screenshot failed (memory)");
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    s_timer = NULL;   // repeat_count = 1: LVGL tu xoa
    if (!sdcard_present()) {
        s_busy = false;
        notify_post(LV_SYMBOL_SD_CARD, "No SD card");
        return;
    }
    take_now();
}

bool screenshot_schedule(uint32_t delay_ms)
{
    if (s_busy && !s_timer) {
        return false;          // dang ghi anh truoc
    }
    if (!sdcard_present()) {
        notify_post(LV_SYMBOL_SD_CARD, "No SD card");
        return false;
    }
    screenshot_cancel();
    s_busy = true;
    s_due = lv_tick_get() + delay_ms;
    s_timer = lv_timer_create(timer_cb, delay_ms ? delay_ms : 1, NULL);
    lv_timer_set_repeat_count(s_timer, 1);
    return true;
}

void screenshot_cancel(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
        s_busy = false;
    }
}

uint32_t screenshot_pending_ms(void)
{
    if (!s_timer) {
        return 0;
    }
    int32_t left = (int32_t)(s_due - lv_tick_get());
    return left > 0 ? (uint32_t)left : 1;
}

bool screenshot_busy(void)
{
    return s_busy;
}
