// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Widget thoi tiet tren man khoa: vien kinh mo duoi dong gio  [icon] 24°  May rai rac  31°/24°
// Du lieu: cache cua app Weather (apps/weather.h); man khoa hien -> tai lai neu cu hon 30 phut.
// Icon 28x24 ARGB8888 ve bang code (SDF khu rang cua): mat troi / trang (18h-6h), may, mua, tuyet,
// set, suong mu. Chi ve lai icon khi doi loai; bo dem icon nam trong PSRAM.
#include "ui/lockweather.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "apps/weather.h"
#include "sys/timesync.h"

#define IC_W         28
#define IC_H         24
#define MAX_AGE_MS   (30u * 60u * 1000u)          // man khoa: tai lai khi cu hon 30 phut
#define HIDE_AGE_MS  (6u * 60u * 60u * 1000u)     // cu hon 6 gio: an
#define DEG          "\xC2\xB0"

typedef enum { IC_NONE = -1, IC_SUN, IC_MOON, IC_PARTLY, IC_PARTLY_N, IC_CLOUD, IC_FOG, IC_DRIZZLE, IC_RAIN,
               IC_SNOW, IC_THUNDER } icon_t;

static lv_obj_t *s_box, *s_icon, *s_temp, *s_desc, *s_hilo;
static uint8_t *s_buf;
static uint32_t s_ver = UINT32_MAX;
static icon_t s_kind = IC_NONE;

// ---------------------------------------------------------------- ve icon (khong dung LVGL)

typedef struct {
    float r, g, b, a;   // da nhan alpha
} px_t;

static px_t *s_px;   // PSRAM, chi ton tai trong luc ve icon

static inline float clampf(float v)
{
    return v < 0 ? 0 : (v > 1 ? 1 : v);
}

// Phu mau (rgb hex) voi do phu cov (0..1) len diem anh i ("over").
static inline void put(int i, uint32_t rgb, float cov)
{
    if (cov <= 0) {
        return;
    }
    float r = (float)((rgb >> 16) & 255) / 255.f, g = (float)((rgb >> 8) & 255) / 255.f, b = (float)(rgb & 255) / 255.f;
    px_t *p = &s_px[i];
    p->r = r * cov + p->r * (1 - cov);
    p->g = g * cov + p->g * (1 - cov);
    p->b = b * cov + p->b * (1 - cov);
    p->a = cov + p->a * (1 - cov);
}

static float d_disc(float x, float y, float cx, float cy, float r)
{
    return sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r;
}

// Khoang cach toi doan thang ab tru nua do day w
static float d_seg(float x, float y, float ax, float ay, float bx, float by, float w)
{
    float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    float t = (px * dx + py * dy) / (dx * dx + dy * dy);
    t = clampf(t);
    float ex = px - dx * t, ey = py - dy * t;
    return sqrtf(ex * ex + ey * ey) - w;
}

static float d_cloud(float x, float y, float ox, float oy, float s)
{
    x = (x - ox) / s;
    y = (y - oy) / s;
    float d = d_disc(x, y, 0, 3, 4.5f);
    float d2 = d_disc(x, y, 6, 0, 6);
    float d3 = d_disc(x, y, 12, 3.5f, 4);
    float d4 = d_seg(x, y, 0, 4, 12, 4, 3.5f);
    d = fminf(fminf(d, d2), fminf(d3, d4));
    return d * s;
}

static void draw_sun(float cx, float cy, float r, bool rays)
{
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f;
            float d = d_disc(fx, fy, cx, cy, r);
            put(y * IC_W + x, 0xFFB52E, clampf(.5f - d * 0.25f) * 0.35f);   // quang
            if (rays) {
                float best = 99;
                for (int k = 0; k < 8; k++) {
                    float a = (float)k * 0.7854f, c = cosf(a), s = sinf(a);
                    float dd = d_seg(fx, fy, cx + c * (r + 2.2f), cy + s * (r + 2.2f), cx + c * (r + 4.2f),
                                     cy + s * (r + 4.2f), 0.75f);
                    best = fminf(best, dd);
                }
                put(y * IC_W + x, 0xFFC83D, clampf(.5f - best));
            }
            uint32_t col = fy < cy ? 0xFFD95A : 0xFFB830;
            put(y * IC_W + x, col, clampf(.5f - d));
        }
    }
}

static void draw_moon(float cx, float cy, float r)
{
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f;
            float a = clampf(.5f - d_disc(fx, fy, cx, cy, r));
            float b = clampf(.5f - d_disc(fx, fy, cx + r * 0.62f, cy - r * 0.45f, r * 0.82f));
            put(y * IC_W + x, 0xBFD4FF, clampf(.5f - d_disc(fx, fy, cx, cy, r) * 0.3f) * 0.18f);
            put(y * IC_W + x, 0xF6EBC0, a * (1 - b));
        }
    }
}

static void draw_cloud(float ox, float oy, float s, uint32_t top, uint32_t bot)
{
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f;
            float d = d_cloud(fx, fy, ox, oy, s);
            put(y * IC_W + x, 0x000000, clampf(.5f - (d - 1.0f)) * 0.25f);   // vien toi mo tach khoi nen
            put(y * IC_W + x, fy < oy + 3 * s ? top : bot, clampf(.5f - d));
        }
    }
}

static void draw_drops(float y0, float len, uint32_t col, bool dots)
{
    static const float xs[3] = {9, 14.5f, 20};
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f, best = 99;
            for (int k = 0; k < 3; k++) {
                float yy = y0 + (k == 1 ? 1.5f : 0);
                float d = dots ? d_disc(fx, fy, xs[k], yy + 1.5f, 1.4f)
                               : d_seg(fx, fy, xs[k] + 1, yy, xs[k] - 0.5f, yy + len, 0.8f);
                best = fminf(best, d);
            }
            put(y * IC_W + x, col, clampf(.5f - best));
        }
    }
}

static void draw_bolt(void)
{
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f;
            float d = fminf(d_seg(fx, fy, 16, 15, 12.5f, 19.5f, 1.1f),
                            fminf(d_seg(fx, fy, 12.5f, 19.5f, 16.5f, 19.5f, 1.1f),
                                  d_seg(fx, fy, 16.5f, 19.5f, 13, 23.5f, 1.1f)));
            put(y * IC_W + x, 0xFFD23C, clampf(.5f - d));
        }
    }
}

static void draw_fog(void)
{
    for (int y = 0; y < IC_H; y++) {
        for (int x = 0; x < IC_W; x++) {
            float fx = x + .5f, fy = y + .5f;
            float d = fminf(d_seg(fx, fy, 6, 7, 22, 7, 1.4f),
                            fminf(d_seg(fx, fy, 4, 12, 24, 12, 1.4f), d_seg(fx, fy, 7, 17, 21, 17, 1.4f)));
            put(y * IC_W + x, 0xD4DCE6, clampf(.5f - d));
        }
    }
}

static void render_icon(icon_t k)
{
    s_px = heap_caps_calloc(IC_W * IC_H, sizeof(px_t), MALLOC_CAP_SPIRAM);
    if (!s_px) {
        return;
    }
    const uint32_t W = 0xF4F7FB, G = 0xC9D2DD, D = 0x9AA6B4;   // may trang / bong / may u
    switch (k) {
    case IC_SUN:
        draw_sun(14, 12, 5.5f, true);
        break;
    case IC_MOON:
        draw_moon(13, 12, 7.5f);
        break;
    case IC_PARTLY:
        draw_sun(10, 8, 4.5f, true);
        draw_cloud(7.5f, 11, 1.0f, W, G);
        break;
    case IC_PARTLY_N:
        draw_moon(10, 8, 5.5f);
        draw_cloud(7.5f, 11, 1.0f, W, G);
        break;
    case IC_CLOUD:
        draw_cloud(6, 9, 1.15f, W, G);
        break;
    case IC_FOG:
        draw_fog();
        break;
    case IC_DRIZZLE:
        draw_cloud(6, 4, 1.15f, G, D);
        draw_drops(16.5f, 2.2f, 0x6EC3FF, false);
        break;
    case IC_RAIN:
        draw_cloud(6, 4, 1.15f, G, D);
        draw_drops(16, 4.5f, 0x4AA8FF, false);
        break;
    case IC_SNOW:
        draw_cloud(6, 4, 1.15f, W, G);
        draw_drops(16, 0, 0xFFFFFF, true);
        break;
    case IC_THUNDER:
        draw_cloud(6, 3, 1.15f, D, 0x7C8796);
        draw_bolt();
        break;
    default:
        break;
    }
    // ARGB8888 (B G R A), mau da nhan alpha -> bo nhan
    for (int i = 0; i < IC_W * IC_H; i++) {
        px_t *p = &s_px[i];
        uint8_t *o = s_buf + i * 4;
        float a = p->a;
        float inv = a > 0.001f ? 1.f / a : 0;
        o[0] = (uint8_t)(clampf(p->b * inv) * 255.f + .5f);
        o[1] = (uint8_t)(clampf(p->g * inv) * 255.f + .5f);
        o[2] = (uint8_t)(clampf(p->r * inv) * 255.f + .5f);
        o[3] = (uint8_t)(clampf(a) * 255.f + .5f);
    }
    heap_caps_free(s_px);
    s_px = NULL;
}

// ---------------------------------------------------------------- LVGL

static bool is_night(void)
{
    if (!timesync_is_valid()) {
        return false;
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return tm.tm_hour < 6 || tm.tm_hour >= 18;
}

static icon_t icon_for(int code, bool night)
{
    if (code == 0) return night ? IC_MOON : IC_SUN;
    if (code >= 1 && code <= 2) return night ? IC_PARTLY_N : IC_PARTLY;
    if (code == 3) return IC_CLOUD;
    if (code == 45 || code == 48) return IC_FOG;
    if (code >= 51 && code <= 57) return IC_DRIZZLE;
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return IC_RAIN;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return IC_SNOW;
    if (code >= 95 && code <= 99) return IC_THUNDER;
    return IC_CLOUD;
}

static lv_obj_t *mk_label(lv_obj_t *p, const lv_font_t *f, lv_opa_t opa)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    lv_label_set_text(l, "");
    return l;
}

void lockweather_attach(lv_obj_t *content, int32_t y)
{
    if (s_box) {
        return;
    }
    s_buf = heap_caps_calloc(1, IC_W * IC_H * 4, MALLOC_CAP_SPIRAM);
    s_box = lv_obj_create(content);
    lv_obj_remove_style_all(s_box);
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_box, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_max_width(s_box, 232, 0);
    lv_obj_set_style_radius(s_box, 15, 0);
    lv_obj_set_style_bg_color(s_box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_box, LV_OPA_30, 0);
    lv_obj_set_style_border_color(s_box, lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_box, LV_OPA_20, 0);
    lv_obj_set_style_border_width(s_box, 1, 0);
    lv_obj_set_style_pad_left(s_box, 7, 0);
    lv_obj_set_style_pad_right(s_box, 12, 0);
    lv_obj_set_style_pad_column(s_box, 6, 0);
    lv_obj_set_flex_flow(s_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(s_box, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);

    if (s_buf) {
        s_icon = lv_canvas_create(s_box);
        lv_canvas_set_buffer(s_icon, s_buf, IC_W, IC_H, LV_COLOR_FORMAT_ARGB8888);
    }
    s_temp = mk_label(s_box, &font_vi_20, LV_OPA_COVER);
    s_desc = mk_label(s_box, &font_vi_14, 235);
    lv_label_set_long_mode(s_desc, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(s_desc, 96, 0);
    lv_obj_set_height(s_desc, 17);
    s_hilo = mk_label(s_box, &font_vi_14, 170);
}

void lockweather_sync(void)
{
    if (!s_box) {
        return;
    }
    weather_refresh(MAX_AGE_MS);
    weather_now_t w;
    uint32_t age = 0;
    bool ok = weather_get_now(&w, &age) && age < HIDE_AGE_MS;
    if (!ok) {
        lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    icon_t k = icon_for(w.code, is_night());
    if (k != s_kind && s_icon) {
        s_kind = k;
        render_icon(k);
        lv_obj_invalidate(s_icon);
    }
    uint32_t ver = weather_version();
    if (ver != s_ver) {
        s_ver = ver;
        char b[24];
        snprintf(b, sizeof(b), "%d" DEG, w.temp);
        lv_label_set_text(s_temp, b);
        lv_label_set_text(s_desc, weather_text(w.code));
        if (w.has_hilo) {
            snprintf(b, sizeof(b), "%d" DEG "/%d" DEG, w.tmax, w.tmin);
            lv_label_set_text(s_hilo, b);
        }
        lv_obj_set_flag(s_hilo, LV_OBJ_FLAG_HIDDEN, !w.has_hilo);
    }
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_HIDDEN);
}

