// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Visualizer toan man cho Music. Xem music_viz.h.
//
// Moi khung (listener ui/musicfx 30 ms trong task LVGL, ve thang vao canvas RGB565 240x320 PSRAM):
//   1-2. ui/musicfx: audio_tap + FFT 1024 -> 32 dai, bass, nhip, mau (chung voi LED va man khoa).
//   3. Mot luot LUT theo ban kinh (bang khoang cach 224x224 tinh san): nen + qua cau + vien + quang + song
//      xung kich -> moi diem trong hop chi la 1 lan tra bang (khong sqrt, khong blend).
//   4. 64 tia (32 dai doi xung) cong mau bao hoa, dinh roi cham, hat, dang song o day, thanh tien do.
// Khong dung RAM noi: moi bo dem trong PSRAM, cap khi mo, giai phong khi dong (fb khi canvas bi xoa).
#include "apps/music_viz.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "sys/audio.h"
#include "sys/player.h"
#include "ui/app_mgr.h"
#include "ui/ctrlcenter.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/miniplayer.h"
#include "ui/musicfx.h"
#include "ui/notify.h"

static const char *TAG = "viz";

#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define W          240
#define H          320
#define CX         120
#define CY         138
#define BOX        224                 // hop LUT ban kinh quanh tam
#define BX0        (CX - BOX / 2)
#define BY0        (CY - BOX / 2)
#define NB         32                  // dai tan
#define NSPOKE     (NB * 2)            // doi xung trai/phai
#define MAXP       80                  // hat
#define FFT_N      MUSIC_VIZ_FFT_N
#define R_MIN      34.0f
#define R_BASS     16.0f
#define SPOKE_MAX  52.0f
#define RING_MAX   108.0f
#define WAVE_Y     304
#define WAVE_AMP   8
#define PROG_Y     316
#define EDGE_PX    30                  // vuot phai bat dau o mep trai = back cua app_mgr
#define BG_R       5
#define BG_G       5
#define BG_B       16

typedef struct {
    float x, y, vx, vy;
    int16_t life;
    uint8_t hue;
} part_t;

typedef struct {
    uint8_t dmap[BOX * BOX];
    uint16_t lut[256];
    uint32_t hue[256];                 // 0xRRGGBB bao hoa (musicfx_hue_rgb)
    float ring_r, ring_a, rot;
    part_t p[MAXP];
    // UI
    lv_obj_t *page, *canvas, *title, *artist, *center, *hint;
    uint16_t *fb;
    int64_t flash_until;               // hien icon Play/Pause/Next giua qua cau
    int64_t hint_until;
    int press_x;
    uint32_t ui_div;
    char cur_title[64];
    // do dac
    uint32_t frames, beats, beats_total, beats0;
    bool started;
    int64_t stat_t0, draw_us;
    float last_fps;
    unsigned last_draw;
} viz_t;

static viz_t *s_v;

// ---------------------------------------------------------------- thuan

void music_viz_twiddle(float *cosv, float *sinv, int n)
{
    for (int k = 0; k < n / 2; k++) {
        float a = 2.0f * (float)M_PI * (float)k / (float)n;
        cosv[k] = cosf(a);
        sinv[k] = -sinf(a);
    }
}

void music_viz_fft(float *re, float *im, int n, const float *cosv, const float *sinv)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int half = len >> 1, step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = cosv[k * step], wi = sinv[k * step];
                int a = i + k, b = a + half;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}

// ---------------------------------------------------------------- mau

static inline uint16_t pack565(float r, float g, float b)
{
    int ir = (int)r, ig = (int)g, ib = (int)b;
    ir = ir > 255 ? 255 : (ir < 0 ? 0 : ir);
    ig = ig > 255 ? 255 : (ig < 0 ? 0 : ig);
    ib = ib > 255 ? 255 : (ib < 0 ? 0 : ib);
    return (uint16_t)(((ir >> 3) << 11) | ((ig >> 2) << 5) | (ib >> 3));
}

// Cong bao hoa mau 0xRRGGBB * k/256 vao diem (x, y)
static inline void add_px(uint16_t *fb, int x, int y, uint32_t rgb, int k)
{
    if ((unsigned)x >= W || (unsigned)y >= H || k <= 0) {
        return;
    }
    uint16_t *p = &fb[y * W + x];
    uint16_t d = *p;
    int r = (d >> 11) + (int)((((rgb >> 16) & 0xFF) * (uint32_t)k) >> 11);
    int g = ((d >> 5) & 0x3F) + (int)((((rgb >> 8) & 0xFF) * (uint32_t)k) >> 10);
    int b = (d & 0x1F) + (int)(((rgb & 0xFF) * (uint32_t)k) >> 11);
    *p = (uint16_t)(((r > 31 ? 31 : r) << 11) | ((g > 63 ? 63 : g) << 5) | (b > 31 ? 31 : b));
}

static inline uint32_t hue_at(const viz_t *v, float h)
{
    return v->hue[((int)h) & 0xFF];
}

// ---------------------------------------------------------------- hat

static void spawn(viz_t *v, const musicfx_t *fx, int n, float r0)
{
    for (int i = 0; i < MAXP && n > 0; i++) {
        part_t *p = &v->p[i];
        if (p->life > 0) {
            continue;
        }
        float a = (float)(esp_random() % 6283) / 1000.0f;
        float sp = 1.6f + (float)(esp_random() % 1000) / 380.0f;
        p->x = CX + cosf(a) * r0;
        p->y = CY + sinf(a) * r0;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp;
        p->life = (int16_t)(34 + esp_random() % 18);
        p->hue = (uint8_t)(fx->hue + (float)(esp_random() % 60));
        n--;
    }
}

static void step(viz_t *v, const musicfx_t *fx)
{
    if (fx->beat) {
        v->ring_r = R_MIN + R_BASS * fx->bass;
        v->ring_a = 1.0f;
        spawn(v, fx, 10 + (int)(fx->bass * 10), v->ring_r);
    }
    if (v->ring_a > 0.01f) {
        v->ring_r += 4.2f;
        v->ring_a *= 0.9f;
        if (v->ring_r > RING_MAX) {
            v->ring_a = 0;
        }
    }
    v->rot += 0.004f + fx->bass * 0.028f;
}

// ---------------------------------------------------------------- ve

static void build_lut(viz_t *v, const musicfx_t *fx, float R)
{
    uint32_t hc = hue_at(v, fx->hue);
    uint32_t hr = hue_at(v, fx->hue + 70.0f);
    float cr = (float)((hc >> 16) & 0xFF), cg = (float)((hc >> 8) & 0xFF), cb = (float)(hc & 0xFF);
    float rr = (float)((hr >> 16) & 0xFF), rg = (float)((hr >> 8) & 0xFF), rb = (float)(hr & 0xFF);
    float gain = 0.16f + 0.55f * fx->pulse + 0.30f * fx->bass;
    float spread = 12.0f + 22.0f * fx->bass;
    for (int d = 0; d < 256; d++) {
        float fd = (float)d, r, g, b;
        if (fd < R - 2.0f) {
            float t = fd / R;
            float k = 0.10f + 0.42f * t * t * t + 0.25f * fx->pulse;
            r = cr * k + 6;
            g = cg * k + 4;
            b = cb * k + 14;
        } else if (fd <= R + 1.0f) {
            r = cr * 0.85f + 90;
            g = cg * 0.85f + 90;
            b = cb * 0.85f + 90;
        } else {
            float fade = 1.0f - fd / (BOX / 2 - 2);
            float k = fade > 0 ? gain * expf(-(fd - R) / spread) * fade : 0;
            r = BG_R + cr * k;
            g = BG_G + cg * k;
            b = BG_B + cb * k;
        }
        if (v->ring_a > 0.01f) {
            float dd = fabsf(fd - v->ring_r);
            if (dd < 3.0f) {
                float k = v->ring_a * (1.0f - dd / 3.0f) * 0.9f;
                r += (rr + 60) * k;
                g += (rg + 60) * k;
                b += (rb + 60) * k;
            }
        }
        v->lut[d] = pack565(r, g, b);
    }
}

static void fill565(uint16_t *p, int n, uint16_t c)
{
    if (((uintptr_t)p & 2) && n > 0) {
        *p++ = c;
        n--;
    }
    uint32_t c2 = ((uint32_t)c << 16) | c, *q = (uint32_t *)p;
    for (int i = 0; i < n / 2; i++) {
        q[i] = c2;
    }
    if (n & 1) {
        p[n - 1] = c;
    }
}

static void render(viz_t *v, const musicfx_t *fx)
{
    uint16_t *fb = v->fb;
    const uint16_t bg = pack565(BG_R, BG_G, BG_B);
    float R = R_MIN + R_BASS * fx->bass;
    build_lut(v, fx, R);

    // 1. Nen + qua cau + quang + song xung kich
    fill565(fb, BY0 * W, bg);
    for (int y = 0; y < BOX; y++) {
        uint16_t *row = fb + (BY0 + y) * W;
        fill565(row, BX0, bg);
        const uint8_t *dm = v->dmap + y * BOX;
        uint16_t *dst = row + BX0;
        const uint16_t *lut = v->lut;
        for (int x = 0; x < BOX; x++) {
            dst[x] = lut[dm[x]];
        }
        fill565(row + BX0 + BOX, W - BX0 - BOX, bg);
    }
    fill565(fb + (BY0 + BOX) * W, (H - BY0 - BOX) * W, bg);

    // 2. Tia pho (doi xung qua truc xoay)
    for (int i = 0; i < NSPOKE; i++) {
        int b = i < NB ? i : NSPOKE - 1 - i;
        float a = v->rot + ((float)i + 0.5f) * (2.0f * (float)M_PI / NSPOKE) - (float)M_PI / 2;
        float c = cosf(a), s = sinf(a);
        float r0 = R + 4.0f, len = 3.0f + fx->band[b] * SPOKE_MAX;
        float hb = fx->hue + (float)b * 5.0f;
        for (float t = 0; t < len; t += 1.0f) {
            float r = r0 + t;
            int x = (int)(CX + c * r), y = (int)(CY + s * r);
            uint32_t col = hue_at(v, hb + t * 1.6f);
            int k = 150 + (int)(106.0f * t / SPOKE_MAX);
            add_px(fb, x, y, col, k);
            add_px(fb, x + (int)lroundf(-s), y + (int)lroundf(c), col, k >> 1);
            add_px(fb, x - (int)lroundf(-s), y - (int)lroundf(c), col, k >> 1);
        }
        float pr = r0 + 3.0f + fx->peak[b] * SPOKE_MAX + 2.0f;
        int px = (int)(CX + c * pr), py = (int)(CY + s * pr);
        add_px(fb, px, py, 0xFFFFFF, 200);
        add_px(fb, px + 1, py, 0xFFFFFF, 120);
        add_px(fb, px, py + 1, 0xFFFFFF, 120);
    }

    // 3. Hat
    for (int i = 0; i < MAXP; i++) {
        part_t *p = &v->p[i];
        if (p->life <= 0) {
            continue;
        }
        p->x += p->vx;
        p->y += p->vy;
        p->vx *= 0.985f;
        p->vy *= 0.985f;
        p->life--;
        int k = p->life * 6;
        uint32_t col = v->hue[p->hue];
        int x = (int)p->x, y = (int)p->y;
        add_px(fb, x, y, col, k);
        add_px(fb, x + 1, y, col, k);
        add_px(fb, x, y + 1, col, k);
        add_px(fb, x + 1, y + 1, col, k >> 1);
    }

    // 4. Dang song (240 mau moi nhat, tu canh bien do)
    const int16_t *pc = fx->pcm + MUSICFX_PCM_N - W;
    int amax = 3000;
    for (int x = 0; x < W; x++) {
        int a = pc[x] < 0 ? -pc[x] : pc[x];
        amax = a > amax ? a : amax;
    }
    bool live = fx->live;
    int prev = WAVE_Y;
    for (int x = 0; x < W; x++) {
        int y = live ? WAVE_Y + pc[x] * WAVE_AMP / amax : WAVE_Y;
        int y0 = prev < y ? prev : y, y1 = prev < y ? y : prev;
        uint32_t col = hue_at(v, fx->hue + (float)x * 0.6f);
        for (int yy = y0; yy <= y1; yy++) {
            add_px(fb, x, yy, col, live ? 190 : 70);
        }
        prev = y;
    }

    // 5. Tien do
    uint32_t dur = player_dur_ms(), pos = player_pos_ms();
    int filled = dur ? (int)((uint64_t)(pos > dur ? dur : pos) * 200 / dur) : 0;
    for (int x = 0; x < 200; x++) {
        uint32_t col = x < filled ? hue_at(v, fx->hue + (float)x) : 0x404858;
        int k = x < filled ? 230 : 160;
        add_px(fb, 20 + x, PROG_Y, col, k);
        add_px(fb, 20 + x, PROG_Y + 1, col, k);
    }
}

// ---------------------------------------------------------------- UI

static void flash_icon(const char *sym)
{
    if (!s_v || !s_v->center) {
        return;
    }
    lv_label_set_text(s_v->center, sym);
    s_v->flash_until = esp_timer_get_time() + 700000;
}

static void ui_update(viz_t *v)
{
    char t[64], a[48];
    player_title(t, sizeof(t));
    player_artist(a, sizeof(a));
    if (t[0] == '\0') {
        strcpy(t, TR("Not playing"));
    }
    if (strcmp(t, v->cur_title) != 0) {
        strcpy(v->cur_title, t);
        lv_label_set_text(v->title, t);
        lv_label_set_text(v->artist, a);
    }
    int64_t now = esp_timer_get_time();
    if (now >= v->flash_until) {
        char tm[24];
        player_state_t st = player_state();
        if (st == PLAYER_PLAYING) {
            uint32_t pos = player_pos_ms();
            snprintf(tm, sizeof(tm), "%u:%02u", (unsigned)(pos / 60000), (unsigned)(pos / 1000 % 60));
        } else {
            strcpy(tm, LV_SYMBOL_PAUSE);
        }
        if (strcmp(lv_label_get_text(v->center), tm) != 0) {
            lv_label_set_text(v->center, tm);
        }
    }
    if (v->hint && now >= v->hint_until) {
        lv_obj_delete(v->hint);
        v->hint = NULL;
    }
}

static void on_fx(const musicfx_t *fx)
{
    viz_t *v = s_v;
    if (!v || !v->fb) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    if (!v->started) {
        v->started = true;
        v->beats0 = fx->beats;
    }
    step(v, fx);
    v->beats_total = fx->beats - v->beats0;
    if (lv_obj_get_screen(v->page) == lv_screen_active()) {   // man khoa dang phu: khong ve
        render(v, fx);
        lv_obj_invalidate(v->canvas);
    }
    int64_t t1 = esp_timer_get_time();
    v->draw_us += t1 - t0;
    v->frames++;
    if ((v->ui_div++ % 8) == 0) {
        ui_update(v);
        if (player_state() == PLAYER_PLAYING) {
            lv_display_trigger_activity(NULL);   // khong tu khoa khi dang xem
        }
    }
    if (t1 - v->stat_t0 >= 5000000) {
        float sec = (float)(t1 - v->stat_t0) / 1e6f;
        ESP_LOGI(TAG, "fps %.1f, draw %u us/frame, beats %u, top %.1f dB, internal free %u", v->frames / sec,
                 (unsigned)(v->frames ? v->draw_us / v->frames : 0), (unsigned)(v->beats_total - v->beats), fx->top_db,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        v->last_fps = v->frames / sec;
        v->last_draw = (unsigned)(v->frames ? v->draw_us / v->frames : 0);
        v->frames = 0;
        v->draw_us = 0;
        v->beats = v->beats_total;
        v->stat_t0 = t1;
    }
}

static void area_cb(lv_event_t *e)
{
    if (!s_v) {
        return;
    }
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (code == LV_EVENT_PRESSED && indev) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        s_v->press_x = p.x;
    } else if (code == LV_EVENT_GESTURE && indev) {
        lv_dir_t dir = lv_indev_get_gesture_dir(indev);
        if (dir == LV_DIR_LEFT) {
            lv_indev_wait_release(indev);
            player_next();
            flash_icon(LV_SYMBOL_NEXT);
        } else if (dir == LV_DIR_RIGHT && s_v->press_x >= EDGE_PX) {
            lv_indev_wait_release(indev);
            player_prev();
            flash_icon(LV_SYMBOL_PREV);
        }
        s_v->cur_title[0] = '\0';
        miniplayer_refresh();
    } else if (code == LV_EVENT_CLICKED) {
        bool was = player_state() == PLAYER_PLAYING;
        player_toggle();
        flash_icon(was ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        miniplayer_refresh();
    }
}

static void canvas_delete_cb(lv_event_t *e)
{
    void *fb = lv_event_get_user_data(e);
    heap_caps_free(fb);
}

static void on_pop(void)
{
    viz_t *v = s_v;
    s_v = NULL;
    musicfx_remove(on_fx);
    if (v) {
        heap_caps_free(v);   // fb giai phong khi canvas bi xoa
    }
    ESP_LOGI(TAG, "closed");
}

static lv_obj_t *mk_label(lv_obj_t *parent, const lv_font_t *font, lv_opa_t opa)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    return l;
}

bool music_viz_is_open(void)
{
    return s_v != NULL;
}

void music_viz_open(void)
{
    if (s_v || !app_mgr_is_open()) {
        return;
    }
    viz_t *v = heap_caps_calloc(1, sizeof(viz_t), PSRAM_CAPS);
    uint16_t *fb = heap_caps_aligned_alloc(64, W * H * sizeof(uint16_t), PSRAM_CAPS);
    if (!v || !fb) {
        heap_caps_free(v);
        heap_caps_free(fb);
        notify_post(LV_SYMBOL_WARNING, TR("Not enough memory"));
        return;
    }
    ctrlcenter_close(false);
    lv_obj_t *page = app_mgr_push_fullscreen(on_pop);
    if (!page) {
        heap_caps_free(v);
        heap_caps_free(fb);
        return;
    }

    // Bang tinh san
    for (int y = 0; y < BOX; y++) {
        for (int x = 0; x < BOX; x++) {
            float dx = (float)x - BOX / 2 + 0.5f, dy = (float)y - BOX / 2 + 0.5f;
            int d = (int)(sqrtf(dx * dx + dy * dy) + 0.5f);
            v->dmap[y * BOX + x] = (uint8_t)(d > 255 ? 255 : d);
        }
    }
    for (int i = 0; i < 256; i++) {
        v->hue[i] = musicfx_hue_rgb((float)i);
    }
    v->stat_t0 = esp_timer_get_time();
    v->hint_until = v->stat_t0 + 3500000;
    v->fb = fb;
    v->page = page;
    s_v = v;
    fill565(fb, W * H, pack565(BG_R, BG_G, BG_B));

    lv_obj_t *area = lv_obj_create(page);
    lv_obj_remove_style_all(area);
    lv_obj_set_size(area, lv_pct(100), lv_pct(100));
    lv_obj_add_flag(area, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(area, area_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(area, area_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(area, area_cb, LV_EVENT_CLICKED, NULL);

    v->canvas = lv_canvas_create(area);
    lv_canvas_set_buffer(v->canvas, fb, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_remove_flag(v->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(v->canvas, 0, 0);
    lv_obj_add_event_cb(v->canvas, canvas_delete_cb, LV_EVENT_DELETE, fb);

    v->center = mk_label(area, &font_vi_20, LV_OPA_COVER);
    lv_obj_align(v->center, LV_ALIGN_TOP_MID, 0, CY - 12);
    lv_obj_set_style_text_align(v->center, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(v->center, 80);

    v->title = mk_label(area, &font_vi_20, LV_OPA_COVER);
    lv_obj_set_width(v->title, W - 24);
    lv_label_set_long_mode(v->title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(v->title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(v->title, 12, 252);

    v->artist = mk_label(area, &font_vi_14, LV_OPA_70);
    lv_obj_set_size(v->artist, W - 24, 18);
    lv_label_set_long_mode(v->artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(v->artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(v->artist, 12, 276);

    v->hint = mk_label(area, &font_vi_12, LV_OPA_60);
    lv_label_set_text(v->hint, TR("Tap: play/pause | Swipe: change track"));
    lv_obj_align(v->hint, LV_ALIGN_TOP_MID, 0, 24);

    ui_update(v);
    if (!musicfx_add(on_fx)) {
        ESP_LOGW(TAG, "musicfx_add failed");
    }
    ESP_LOGI(TAG, "open (state %u, %u B PSRAM)", (unsigned)sizeof(viz_t), (unsigned)(W * H * 2));
}
