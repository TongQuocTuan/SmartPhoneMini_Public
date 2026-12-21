// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Trinh phat YouTube toan man ngang: luong MJPEG + PCM tu YouTubeServer tren may tinh (sys/ytclient).
//
// Moi lan phat / tua / doi video = 1 phien (ys_t) moi, mo bang yt_play_open(id, t):
//   - Task doc "yt_rd" (core 0, uu tien 5): yt_play_open roi doc ban ghi; khung JPEG doc THANG vao
//     muc ring buffer (khong chep), PCM vao stream buffer. May tinh gui het toc do TCP nen task doc
//     chan khi hang doi day (do la cach dieu toc).
//   - Task giai ma "yt_dec" (DEC_CORE, uu tien 3): khung tre hon 1 khung bi bo truoc khi giai ma,
//     con lai giai ma vao 1 trong NSLOT bo dem RGB565, doi toi thoi diem cua khung roi dua sang "ready".
//   - Task tieng "yt_au" (core 0, uu tien 6): ghi PCM s16 4 KB moi lan; dong ho bam theo so mau da ghi.
//   - Task LVGL: lv_timer 5 ms dua bo dem "ready" len canvas, cap nhat lop dieu khien.
// Phien cu dung bat dong bo (co stop + shutdown socket): bo nho cua phien duoc giai phong khi tham
// chieu cuoi cung (cac task / task LVGL) nha ra -> task LVGL khong bao gio phai cho mang.
// Quyen loa (audio_acquire) giu cho ca trang phat, khong theo phien.
#include "apps/yt_player.h"
#include "apps/yt_stream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sys/audio.h"
#include "sys/ytclient.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/ctrlcenter.h"
#include "ui/font_vi.h"
#include "ui/notify.h"

static const char *TAG = "ytplay";

#define LIST_MAX       50
#define FB_W           320               // luong 320x180
#define FB_H           180
#define TICK_MS        5
#define UI_MS          200
#define HIDE_MS        3000
#define DBL_MS         300               // cham dup
#define CHAIN_MS       700               // cham tiep cung ben trong khoang nay: tua them
#define BUB_MS         600
#define SKIP_S         10
#define SEEK_DELAY_MS  250               // gom nhieu lan tua lien tiep thanh 1 phien
#define ITEM_DELAY_MS  150               // gom nhieu lan bam truoc/sau
#define MAX_LIVE       3                 // so phien con bo nho toi da (phien cu dang thoat)
#define END_WAIT_MS    2000
#define OWNER          "youtube"
#define SCR_W          320
#define SCR_H          240

// ---------------------------------------------------------------- phien

static ys_t *s_cur;                       // phien dang phat (LVGL giu 1 tham chieu)
static ys_t *s_shown;                     // phien co khung tren canvas (LVGL giu 1 tham chieu)

static void sess_detach(ys_t *v)
{
    if (v) {
        ys_detach(v);
    }
    if (v == s_cur) {
        s_cur = NULL;
    }
}

// ---------------------------------------------------------------- trang phat (LVGL)

EXT_RAM_BSS_ATTR static yt_item_t s_list[LIST_MAX];
static int s_n;
static int s_idx = -1;
static yt_played_cb_t s_played_cb;

static struct {
    lv_obj_t *page, *area, *canvas, *ov, *title;
    lv_obj_t *btn_prev, *btn_play, *btn_next, *play_lbl;
    lv_obj_t *slider, *time_lbl, *spinner, *bubble;
    lv_timer_t *tick, *tap_tm;
    uint32_t last_touch, last_ui, bub_t, chain_t, end_t;
    int tap_side, chain_side, bub_side, bub_acc;
    int title_idx;
    int32_t sl_max;
    const char *play_sym;
    bool ov_on, dragging, end_wait, end_handled, at_end;
    // yeu cau mo phien moi (gom cac lan bam lien tiep)
    bool pend, pend_new;
    int pend_idx;
    uint32_t pend_s, pend_t0, pend_delay;
    char tbuf[40];
} s_p;

static void fmt_time(char *buf, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s >= 3600) {
        snprintf(buf, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    } else {
        snprintf(buf, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    }
}

static void set_hidden(lv_obj_t *o, bool h)
{
    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == h) {
        return;
    }
    if (h) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_disabled(lv_obj_t *o, bool d)
{
    if (!o || lv_obj_has_state(o, LV_STATE_DISABLED) == d) {
        return;
    }
    if (d) {
        lv_obj_add_state(o, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(o, LV_STATE_DISABLED);
    }
}

static void set_landscape(bool on)
{
    lv_display_set_rotation(NULL, on ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    if (on) {
        lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    }
}

static uint32_t cur_dur_ms(void)
{
    ys_t *v = s_cur;
    if (v && v->hdr_ok && v->dur_ms) {
        return v->dur_ms;
    }
    return (s_idx >= 0 && s_idx < s_n) ? s_list[s_idx].dur_s * 1000u : 0;
}

static uint32_t cur_pos_ms(void)
{
    if (s_p.pend) {
        return s_p.pend_s * 1000u;
    }
    ys_t *v = s_cur;
    if (!v) {
        return 0;
    }
    if (v->pos_valid) {
        return v->pos_ms;
    }
    return v->hdr_ok ? v->start_ms : v->req_s * 1000u;
}

// Bo khung dang hien (video khac): canvas an cho toi khung dau cua phien moi.
static void drop_shown(void)
{
    if (!s_shown) {
        return;
    }
    set_hidden(s_p.canvas, true);
    ys_t *v = s_shown;
    s_shown = NULL;
    ys_unref(v);
}

static void set_time_lbl(uint32_t pos, uint32_t dur)
{
    char a[16], b[16], t[40];
    fmt_time(a, sizeof(a), pos);
    fmt_time(b, sizeof(b), dur);
    snprintf(t, sizeof(t), "%s / %s", a, b);
    if (strcmp(t, s_p.tbuf) != 0) {
        memcpy(s_p.tbuf, t, sizeof(t));
        lv_label_set_text(s_p.time_lbl, t);
    }
}

static void update_ui(void)
{
    if (!s_p.page) {
        return;
    }
    ys_t *v = s_cur;
    if (s_p.title_idx != s_idx && s_idx >= 0 && s_idx < s_n) {
        lv_label_set_text(s_p.title, s_list[s_idx].title);
        s_p.title_idx = s_idx;
    }
    set_disabled(s_p.btn_prev, s_idx <= 0);
    set_disabled(s_p.btn_next, s_idx + 1 >= s_n);
    const char *sym = s_p.at_end ? LV_SYMBOL_REFRESH : ((v && v->paused) ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    if (sym != s_p.play_sym) {
        lv_label_set_text(s_p.play_lbl, sym);
        s_p.play_sym = sym;
    }
    uint32_t dur = cur_dur_ms(), pos = cur_pos_ms();
    if (dur && pos > dur) {
        pos = dur;
    }
    int32_t mx = dur >= 1000 ? (int32_t)(dur / 1000) : 1;
    if (mx != s_p.sl_max) {
        lv_slider_set_range(s_p.slider, 0, mx);
        s_p.sl_max = mx;
    }
    if (!s_p.dragging) {
        lv_slider_set_value(s_p.slider, (int32_t)(pos / 1000), LV_ANIM_OFF);
        set_time_lbl(pos, dur);
    }
}

static void show_ov(bool on)
{
    s_p.ov_on = on;
    set_hidden(s_p.ov, !on);
    if (on) {
        s_p.last_touch = lv_tick_get();
        update_ui();
    }
}

// Yeu cau phat list[idx] tu start_s (sau delay_ms; lan bam moi dat lai hen). Phien hien tai dung ngay.
static void request_play(int idx, uint32_t start_s, uint32_t delay_ms, bool new_item)
{
    if (idx < 0 || idx >= s_n) {
        return;
    }
    sess_detach(s_cur);
    if (new_item || idx != s_idx) {
        drop_shown();
        new_item = true;
    }
    s_p.pend_new = (s_p.pend && s_p.pend_new) || new_item;
    s_p.pend = true;
    s_p.pend_idx = idx;
    s_p.pend_s = start_s;
    s_p.pend_t0 = lv_tick_get();
    s_p.pend_delay = delay_ms;
    s_idx = idx;
    s_p.end_wait = false;
    s_p.end_handled = false;
    s_p.at_end = false;
    if (s_p.ov_on) {
        update_ui();
    }
}

static void start_pending(void)
{
    if (ys_live() >= MAX_LIVE) {
        return;   // cho phien cu thoat het
    }
    char path[40];
    snprintf(path, sizeof(path), "/play/%s", s_list[s_p.pend_idx].id);
    ys_t *v = ys_new(path, s_p.pend_s, FB_W, FB_H);
    if (!v) {
        if (ys_live() > 0) {
            s_p.pend_t0 = lv_tick_get();   // phien cu chua giai phong: thu lai sau
            s_p.pend_delay = 100;
            return;
        }
        s_p.pend = false;
        notify_post(LV_SYMBOL_VIDEO, "YouTube: hết bộ nhớ");
        app_mgr_back_page();
        return;
    }
    bool new_item = s_p.pend_new;
    s_p.pend = false;
    s_p.pend_new = false;
    s_cur = v;
    if (!ys_start(v)) {
        notify_post(LV_SYMBOL_VIDEO, "YouTube: không chạy được trình phát");
        app_mgr_back_page();   // on_pop dung phien
        return;
    }
    if (new_item && s_played_cb) {
        s_played_cb(&s_list[s_idx]);
    }
}

static void seek_to(int32_t s, uint32_t delay_ms)
{
    if (s_idx < 0 || s_idx >= s_n) {
        return;
    }
    int32_t dur_s = (int32_t)(cur_dur_ms() / 1000);
    if (dur_s > 0 && s > dur_s - 1) {
        s = dur_s - 1;
    }
    if (s < 0) {
        s = 0;
    }
    request_play(s_idx, (uint32_t)s, delay_ms, false);
}

static void seek_rel(int32_t ds)
{
    seek_to((int32_t)(cur_pos_ms() / 1000) + ds, SEEK_DELAY_MS);
}

static void go_item(int d)
{
    int ni = s_idx + d;
    if (ni >= 0 && ni < s_n) {
        request_play(ni, 0, ITEM_DELAY_MS, true);
    }
}

static void bubble_show(int side)
{
    if (!s_p.bubble) {
        return;
    }
    bool vis = !lv_obj_has_flag(s_p.bubble, LV_OBJ_FLAG_HIDDEN);
    s_p.bub_acc = (vis && s_p.bub_side == side) ? s_p.bub_acc + SKIP_S : SKIP_S;
    s_p.bub_side = side;
    lv_label_set_text_fmt(s_p.bubble, "%c%ds", side > 0 ? '+' : '-', s_p.bub_acc);
    lv_obj_align(s_p.bubble, side > 0 ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, side > 0 ? -36 : 36, 0);
    set_hidden(s_p.bubble, false);
    s_p.bub_t = lv_tick_get();
}

static void do_skip(int side)
{
    s_p.chain_side = side;
    s_p.chain_t = lv_tick_get();
    bubble_show(side);
    seek_rel(side * SKIP_S);
}

static void tap_tm_cb(lv_timer_t *t)
{
    (void)t;
    s_p.tap_tm = NULL;   // lv_timer tu xoa sau khi het repeat_count
    show_ov(!s_p.ov_on);
}

// Cham man hinh: don = an/hien lop dieu khien (sau DBL_MS), dup = tua +-10 s theo nua man hinh.
static void area_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in || !s_p.page) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int side = p.x >= lv_obj_get_width(s_p.area) / 2 ? 1 : -1;
    if (s_p.chain_side == side && lv_tick_elaps(s_p.chain_t) < CHAIN_MS) {
        do_skip(side);   // cham tiep trong chuoi: tua them
        return;
    }
    if (s_p.tap_tm) {
        lv_timer_delete(s_p.tap_tm);
        s_p.tap_tm = NULL;
        if (s_p.tap_side == side) {
            do_skip(side);
            return;
        }
        show_ov(!s_p.ov_on);   // cham truoc o nua kia: coi la cham don
    }
    s_p.tap_side = side;
    s_p.tap_tm = lv_timer_create(tap_tm_cb, DBL_MS, NULL);
    lv_timer_set_repeat_count(s_p.tap_tm, 1);
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    app_mgr_back_page();   // -> on_pop
}

static void prev_cb(lv_event_t *e)
{
    (void)e;
    s_p.last_touch = lv_tick_get();
    go_item(-1);
}

static void next_cb(lv_event_t *e)
{
    (void)e;
    s_p.last_touch = lv_tick_get();
    go_item(1);
}

static void play_cb(lv_event_t *e)
{
    (void)e;
    s_p.last_touch = lv_tick_get();
    if (s_p.at_end) {
        request_play(s_idx, 0, 0, false);   // xem lai tu dau
    } else if (s_cur) {
        ys_set_paused(s_cur, !s_cur->paused);
    }
    update_ui();
}

static void slider_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_p.dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED && s_p.dragging) {
        set_time_lbl((uint32_t)lv_slider_get_value(s_p.slider) * 1000u, cur_dur_ms());
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_p.dragging) {
            s_p.dragging = false;
            seek_to(lv_slider_get_value(s_p.slider), 0);
        }
    } else {
        return;
    }
    s_p.last_touch = lv_tick_get();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_p.page) {
        return;
    }
    if (alerts_ringing()) {
        app_mgr_back_page();   // -> on_pop: xoay lai doc, lop bao thuc hien ra
        return;
    }
    if (s_p.pend && lv_tick_elaps(s_p.pend_t0) >= s_p.pend_delay) {
        start_pending();
        if (!s_p.page) {
            return;   // da dong trang
        }
    }
    ys_t *v = s_cur;
    if (v && v->err) {
        if (v->bad_video) {
            notify_post(LV_SYMBOL_WARNING, "YouTube: không phát được video này");
        } else {
            yt_forget_server();   // lan sau tim lai may tinh
            notify_post(LV_SYMBOL_WIFI, "YouTube: mất kết nối tới máy tính");
        }
        app_mgr_back_page();
        return;
    }
    if (v) {
        // dua khung moi len canvas
        bool same = s_shown == v;
        int r = ys_flip(v, same);
        if (r >= 0 && s_p.canvas) {
            lv_canvas_set_buffer(s_p.canvas, v->fb[r], v->w, v->h, LV_COLOR_FORMAT_RGB565);
            lv_obj_invalidate(s_p.canvas);
            if (!same) {
                ys_t *old = s_shown;
                ys_ref(v);
                s_shown = v;
                set_hidden(s_p.canvas, false);
                ys_unref(old);   // canvas da tro sang bo dem moi
            }
        }
        if (!v->paused && !s_p.at_end) {
            lv_display_trigger_activity(NULL);   // khong tu khoa/giam sang khi dang xem
        }
        // het video: doi tieng phat het roi sang video sau / hien nut xem lai
        if (v->ended && !s_p.end_handled) {
            if (!s_p.end_wait) {
                s_p.end_wait = true;
                s_p.end_t = lv_tick_get();
            }
            if (!v->a_on || xStreamBufferIsEmpty(v->sb) || lv_tick_elaps(s_p.end_t) > END_WAIT_MS) {
                s_p.end_handled = true;
                if (s_idx + 1 < s_n) {
                    request_play(s_idx + 1, 0, 0, true);
                } else {
                    s_p.at_end = true;
                    show_ov(true);
                }
            }
        }
    }
    v = s_cur;
    bool spin = s_p.pend || (v && (!v->hdr_ok || v->buffering) && !v->ended);
    set_hidden(s_p.spinner, !spin);
    set_hidden(s_p.btn_play, spin);
    if (s_p.bubble && lv_tick_elaps(s_p.bub_t) > BUB_MS) {
        set_hidden(s_p.bubble, true);
    }
    if (lv_tick_elaps(s_p.last_ui) >= UI_MS) {
        s_p.last_ui = lv_tick_get();
        if (s_p.ov_on) {
            bool hold = s_p.at_end || s_p.dragging || (v && v->paused);
            if (!hold && lv_tick_elaps(s_p.last_touch) > HIDE_MS) {
                show_ov(false);
            } else {
                update_ui();
            }
        }
    }
}

static void on_pop(void)
{
    if (s_p.tick) {
        lv_timer_delete(s_p.tick);
    }
    if (s_p.tap_tm) {
        lv_timer_delete(s_p.tap_tm);
    }
    s_p.pend = false;
    sess_detach(s_cur);
    drop_shown();
    ys_deinit();
    memset(&s_p, 0, sizeof(s_p));
    s_idx = -1;
    set_landscape(false);
}

static lv_obj_t *round_btn(lv_obj_t *parent, const char *sym, lv_event_cb_t cb, lv_obj_t **lbl, int32_t size,
                           const lv_font_t *font)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, size, size);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(b, 120, 0);
    lv_obj_set_style_bg_opa(b, 200, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_center(l);
    if (lbl) {
        *lbl = l;
    }
    return b;
}

static lv_obj_t *shade(lv_obj_t *parent, int32_t h, lv_align_t al)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, lv_pct(100), h);
    lv_obj_align(o, al, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, 110, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static bool build_page(void)
{
    ctrlcenter_close(false);
    set_landscape(true);
    lv_obj_t *root = app_mgr_push_fullscreen(on_pop);
    if (!root) {
        set_landscape(false);
        return false;
    }
    memset(&s_p, 0, sizeof(s_p));
    s_p.page = root;
    s_p.title_idx = -1;
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    // Vung cham + canvas (320x180 giua man)
    s_p.area = lv_obj_create(root);
    lv_obj_remove_style_all(s_p.area);
    lv_obj_set_size(s_p.area, lv_pct(100), lv_pct(100));
    lv_obj_add_flag(s_p.area, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_p.area, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_p.area, area_cb, LV_EVENT_SHORT_CLICKED, NULL);

    s_p.canvas = lv_canvas_create(s_p.area);
    lv_obj_remove_flag(s_p.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_p.canvas, LV_OBJ_FLAG_HIDDEN);   // hien khi co khung dau
    lv_obj_center(s_p.canvas);

    // Lop dieu khien: khong nhan cham (cham roi xuong vung cham), tru cac nut
    s_p.ov = lv_obj_create(root);
    lv_obj_remove_style_all(s_p.ov);
    lv_obj_set_size(s_p.ov, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_p.ov, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    shade(s_p.ov, 44, LV_ALIGN_TOP_MID);
    lv_obj_t *bot = shade(s_p.ov, 46, LV_ALIGN_BOTTOM_MID);

    lv_obj_t *back = round_btn(s_p.ov, LV_SYMBOL_LEFT, back_cb, NULL, 34, &font_vi_14);
    lv_obj_set_pos(back, 6, 5);

    s_p.title = lv_label_create(s_p.ov);
    lv_obj_set_style_text_font(s_p.title, &font_vi_14, 0);
    lv_obj_set_style_text_color(s_p.title, lv_color_white(), 0);
    lv_label_set_long_mode(s_p.title, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_p.title, SCR_W - 54, lv_font_get_line_height(&font_vi_14));
    lv_obj_set_pos(s_p.title, 48, 13);
    lv_label_set_text(s_p.title, "");

    s_p.btn_play = round_btn(s_p.ov, LV_SYMBOL_PAUSE, play_cb, &s_p.play_lbl, 60, &font_vi_28);
    lv_obj_align(s_p.btn_play, LV_ALIGN_CENTER, 0, 0);
    s_p.play_sym = LV_SYMBOL_PAUSE;
    s_p.btn_prev = round_btn(s_p.ov, LV_SYMBOL_PREV, prev_cb, NULL, 44, &font_vi_20);
    lv_obj_align(s_p.btn_prev, LV_ALIGN_CENTER, -88, 0);
    s_p.btn_next = round_btn(s_p.ov, LV_SYMBOL_NEXT, next_cb, NULL, 44, &font_vi_20);
    lv_obj_align(s_p.btn_next, LV_ALIGN_CENTER, 88, 0);

    s_p.time_lbl = lv_label_create(bot);
    lv_obj_set_style_text_color(s_p.time_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_p.time_lbl, &font_vi_12, 0);
    lv_obj_align(s_p.time_lbl, LV_ALIGN_TOP_LEFT, 12, 4);
    lv_label_set_text(s_p.time_lbl, "0:00 / 0:00");

    s_p.slider = lv_slider_create(bot);
    lv_obj_set_size(s_p.slider, SCR_W - 28, 4);
    lv_obj_align(s_p.slider, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_slider_set_range(s_p.slider, 0, 1);
    s_p.sl_max = 1;
    lv_obj_set_style_bg_color(s_p.slider, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_p.slider, 70, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_p.slider, lv_color_hex(0xFF0033), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_p.slider, lv_color_hex(0xFF0033), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_p.slider, 5, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s_p.slider, 12);
    lv_obj_add_flag(s_p.slider, APP_MGR_NO_BACK_GESTURE);
    lv_obj_remove_flag(s_p.slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_p.slider, slider_cb, LV_EVENT_ALL, NULL);

    // Vong nap + bong "+10s"
    s_p.spinner = lv_spinner_create(root);
    lv_spinner_set_anim_params(s_p.spinner, 1000, 270);
    lv_obj_set_size(s_p.spinner, 44, 44);
    lv_obj_center(s_p.spinner);
    lv_obj_set_style_arc_width(s_p.spinner, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_p.spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_p.spinner, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_p.spinner, 60, LV_PART_MAIN);
    lv_obj_remove_flag(s_p.spinner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_p.spinner, LV_OBJ_FLAG_HIDDEN);

    s_p.bubble = lv_label_create(root);
    lv_obj_set_style_text_font(s_p.bubble, &font_vi_20, 0);
    lv_obj_set_style_text_color(s_p.bubble, lv_color_white(), 0);
    lv_obj_set_style_bg_color(s_p.bubble, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_p.bubble, 150, 0);
    lv_obj_set_style_radius(s_p.bubble, 18, 0);
    lv_obj_set_style_pad_hor(s_p.bubble, 14, 0);
    lv_obj_set_style_pad_ver(s_p.bubble, 6, 0);
    lv_obj_add_flag(s_p.bubble, LV_OBJ_FLAG_HIDDEN);

    s_p.tick = lv_timer_create(tick_cb, TICK_MS, NULL);
    return true;
}

// ---------------------------------------------------------------- API

void yt_player_open(const yt_item_t *list, int n, int idx)
{
    if (!list || n <= 0) {
        return;
    }
    if (idx < 0 || idx >= n) {
        idx = 0;
    }
    int first = idx >= LIST_MAX ? idx - LIST_MAX + 1 : 0;   // giu muc dang chon trong 50 muc
    int cnt = n - first > LIST_MAX ? LIST_MAX : n - first;
    if (!s_p.page) {
        if (!build_page()) {
            return;
        }
        ys_init(OWNER);
    }
    memcpy(s_list, list + first, (size_t)cnt * sizeof(yt_item_t));
    s_n = cnt;
    s_idx = -1;
    s_p.title_idx = -1;
    request_play(idx - first, 0, 0, true);
    show_ov(true);
}

void yt_player_set_played_cb(yt_played_cb_t cb)
{
    s_played_cb = cb;
}

