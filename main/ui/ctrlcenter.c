// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Control Center.
// - Dải bắt chạm 240x20 (trong suốt, clickable) ở y=0 trên lv_layer_top, nằm trên thanh trạng thái.
//   Kéo: panel theo ngón tay (translate_y = y - 320); thả > 107 px hoặc vector y >= 6 → mở, ngược lại đóng.
// - Panel 240x320 con của lv_layer_top: ĐỤC (hình nền + phủ đen 55 %) thay vì đen opa 60 % trên màn
//   bên dưới — đục thì LVGL không phải vẽ lại màn dưới mỗi khung khi trượt (vẽ một trang đầy đủ 25–30 ms).
//   Kéo nền panel lên (hoặc vuốt nhanh lên) → đóng.
// - SPI 80 MHz: ~16 ms gửi một khung 240x320 (trần ~60 fps).
// - Khi kéo / trượt: chụp panel một lần thành ảnh RGB565 (PSRAM, 150 KB) đặt lên trên, ẩn phần còn lại
//   → mỗi khung chỉ chép ảnh thay vì vẽ lại hình nền + phủ tối + nút + chữ (28 ms → vài ms).
//   Panel dừng (mở hẳn / đóng hẳn) thì bỏ ảnh, hiện lại panel thật.
// - LVGL luôn vẽ lại màn hình dưới lv_layer_top dù panel đục che kín (không kiểm tra che phủ qua lớp top)
//   → cũng chụp màn dưới một lần và đặt ảnh đó làm con trên cùng của màn: LVGL thấy ảnh đục che kín nên
//   không vẽ app / màn chính bên dưới mỗi khung nữa.
#include "ui/ctrlcenter.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "apps/apps.h"
#include "board.h"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sys/player.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"
#include "ui/alerts.h"
#include "ui/kit.h"
#include "ui/miniplayer.h"
#include "ui/notify.h"
#include "ui/theme.h"

#define SCR_W         THEME_SCREEN_W
#define SCR_H         THEME_SCREEN_H
#define OPEN_PX       (SCR_H / 4)     // 80: keo qua 1/4 man la mo
#define FLICK_V       4
#define CLOSE_DRAG_PX 50
#define ANIM_MS       220
// Bo cuc doc (y, man 320 px): gio 28 pt 14..46, ngay 14 pt 46..62, o 66..106 (nhan 12 pt 108..122),
// do sang 128..158, am luong 164..194, the nhac (khi phat) 200..254 (nut cao 28), tieu de thong bao 200
// (256 khi co the nhac), danh sach thong bao toi y=311 (>= 2 hang 18 px), tay nam o 312..316.
#define TILE_D        40
#define TILE_GAP      16
#define TILE_Y        66
#define N_TILES       4
#define BRIGHT_Y      128
#define VOL_Y         164
#define CARD_Y        200
#define CARD_H        54
#define HDR_Y         200
#define HDR_Y_CARD    (CARD_Y + CARD_H + 2)
#define LIST_BOTTOM   311
#define ROW_H         19

enum { T_WIFI, T_TORCH, T_LOCK, T_DND };

static lv_obj_t *s_panel;
static lv_obj_t *s_time;
static lv_obj_t *s_date;
static lv_obj_t *s_tiles[N_TILES];
static lv_obj_t *s_slider;
static lv_obj_t *s_vslider;
static lv_obj_t *s_mbox;
static lv_obj_t *s_hdr;
static lv_obj_t *s_clr;
static miniplayer_card_t s_mcard;
static bool s_card_shown;
static lv_obj_t *s_list;
static lv_obj_t *s_empty;
static lv_timer_t *s_timer;
static bool s_open;          // panel hiện (mở / đang kéo / đang trượt)
static int32_t s_press_y;
static uint16_t s_prev_lock = 30;

// ---------- Ảnh chụp khi chuyển động ----------

#define PANEL_TINT 140   // phu den ~55 % len hinh nen

static lv_draw_buf_t *s_snap;
static lv_obj_t *s_snap_img;
static uint64_t s_snap_hid;   // con cua panel da bi an vi anh chup (truoc do dang hien)
static lv_draw_buf_t *s_under;
static lv_obj_t *s_under_img; // anh man duoi, con cuoi cua man hinh dang hien

static void under_begin(void)
{
    lv_obj_t *scr = lv_screen_active();
    if (s_under || !scr) {
        return;
    }
    s_under = lv_snapshot_take(scr, LV_COLOR_FORMAT_RGB565);
    if (!s_under) {
        return;
    }
    s_under_img = lv_image_create(scr);
    lv_obj_remove_style_all(s_under_img);
    lv_obj_add_flag(s_under_img, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_remove_flag(s_under_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_under_img, 0, 0);
    // nen duc: lop lv_obj coi nen trong suot la "khong che" va lv_image khong nang lai -> phai co nen
    // thi LVGL moi bo qua (khong ve) cac object cua man ben duoi
    lv_obj_set_style_bg_color(s_under_img, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_under_img, LV_OPA_COVER, 0);
    lv_image_set_src(s_under_img, s_under);
}

static void under_end(void)
{
    if (s_under_img && lv_obj_is_valid(s_under_img)) {
        lv_obj_delete(s_under_img);
    }
    s_under_img = NULL;
    if (s_under) {
        lv_draw_buf_destroy(s_under);
        s_under = NULL;
    }
}

static void snap_begin(void)
{
    if (s_snap || !s_panel) {
        return;
    }
    int64_t t0 = esp_timer_get_time();
    bool hidden = lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);   // snapshot bo qua object an
    s_snap = lv_snapshot_take(s_panel, LV_COLOR_FORMAT_RGB565);
    if (hidden) {
        lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    }
    if (!s_snap) {
        return;   // thieu PSRAM: van ve panel that
    }
    under_begin();
    uint32_t n = lv_obj_get_child_count(s_panel);
    s_snap_hid = 0;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        lv_obj_t *c = lv_obj_get_child(s_panel, (int32_t)i);
        if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) {
            s_snap_hid |= 1ULL << i;
            lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_snap_img = lv_image_create(s_panel);
    lv_obj_remove_style_all(s_snap_img);
    lv_obj_set_pos(s_snap_img, 0, 0);
    lv_obj_remove_flag(s_snap_img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_snap_img, s_snap);
    ESP_LOGD("cc", "snap %dx%d cf %d, under %s, %d us", (int)s_snap->header.w, (int)s_snap->header.h,
             (int)s_snap->header.cf, s_under ? "ok" : "none", (int)(esp_timer_get_time() - t0));
}

static void snap_end(void)
{
    under_end();
    if (!s_snap) {
        return;
    }
    lv_obj_delete(s_snap_img);
    s_snap_img = NULL;
    lv_draw_buf_destroy(s_snap);
    s_snap = NULL;
    uint32_t n = lv_obj_get_child_count(s_panel);
    for (uint32_t i = 0; i < n && i < 64; i++) {
        if (s_snap_hid & (1ULL << i)) {
            lv_obj_remove_flag(lv_obj_get_child(s_panel, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_snap_hid = 0;
}

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void set_panel_y(int32_t y)
{
    if (y > 0) y = 0;
    if (y < -SCR_H) y = -SCR_H;
    lv_obj_set_style_translate_y(s_panel, y, 0);
}

// ---------- Nội dung ----------

static void tile_set(int i, bool on)
{
    static int8_t cache[N_TILES] = {-1, -1, -1, -1};
    if (cache[i] == (int8_t)on) {
        return;
    }
    cache[i] = (int8_t)on;
    lv_obj_t *t = s_tiles[i];
    lv_obj_set_style_bg_color(t, on ? THEME_ACCENT : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(t, on ? LV_OPA_COVER : 64, 0);
}

static void refresh_tiles(void)
{
    tile_set(T_WIFI, wifi_mgr_is_enabled());
    tile_set(T_TORCH, torch_is_on());
    tile_set(T_LOCK, settings_get_autolock_s() != 0);
    tile_set(T_DND, notify_dnd());
}

static void refresh_clock(void)
{
    char t[16], d[48];
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        kit_format_time(t, sizeof(t), &tm, false);
        i18n_date(d, sizeof(d), &tm, I18N_DATE_LONG);
    } else {
        strcpy(t, "--:--");
        strcpy(d, "Not synced");
    }
    if (strcmp(lv_label_get_text(s_time), t) != 0) {   // set_text luon invalidate: chi khi doi
        lv_label_set_text(s_time, t);
    }
    if (strcmp(lv_label_get_text(s_date), d) != 0) {
        lv_label_set_text(s_date, d);
    }
}

static void list_rebuild(void)
{
    if (!s_list) {
        return;
    }
    lv_obj_clean(s_list);
    int n = notify_count();
    time_t now = time(NULL);
    for (int i = 0; i < n; i++) {
        const notify_item_t *it = notify_get(i);
        lv_obj_t *row = lv_obj_create(s_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), ROW_H);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *ic = lv_label_create(row);
        lv_label_set_text(ic, it->icon);
        lv_obj_set_style_text_color(ic, THEME_ACCENT, 0);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t *tx = lv_label_create(row);
        lv_label_set_text(tx, it->text);
        lv_label_set_long_mode(tx, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(tx, 136, ROW_H);   // 1 dong + "...": chieu cao co dinh, khong tran sang 2 dong
        lv_obj_align(tx, LV_ALIGN_LEFT_MID, 24, 0);

        char ago[24];
        long s = (long)(now - it->when);
        if (s < 60) {
            snprintf(ago, sizeof(ago), "%s", TR("now"));
        } else if (s < 3600) {
            snprintf(ago, sizeof(ago), TR("%ldm"), s / 60);
        } else {
            snprintf(ago, sizeof(ago), TR("%ldh"), s / 3600);
        }
        lv_obj_t *ag = lv_label_create(row);
        lv_label_set_text(ag, ago);
        lv_obj_set_style_text_opa(ag, LV_OPA_60, 0);
        lv_obj_set_style_text_font(ag, &font_vi_12, 0);
        lv_obj_align(ag, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (n == 0) {
        lv_obj_remove_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    }
}

static void layout_notif(void)
{
    int hy = s_card_shown ? HDR_Y_CARD : HDR_Y;
    int ly = hy + 18;
    lv_obj_set_y(s_hdr, hy);
    lv_obj_set_y(s_clr, hy);
    lv_obj_set_pos(s_list, lv_obj_get_x(s_list), ly);
    lv_obj_set_height(s_list, LIST_BOTTOM - ly);
    lv_obj_set_y(s_empty, ly + 2);
}

void ctrlcenter_music_sync(void)
{
    if (!s_panel) {
        return;
    }
    bool show = player_state() != PLAYER_STOPPED;
    if (show != s_card_shown) {
        s_card_shown = show;
        if (show) {
            lv_obj_remove_flag(s_mbox, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_mbox, LV_OBJ_FLAG_HIDDEN);
        }
        layout_notif();
    }
    if (show && s_open) {
        miniplayer_card_sync(&s_mcard);
    }
}

static void refresh_all(void)
{
    refresh_clock();
    refresh_tiles();
    lv_slider_set_value(s_slider, settings_get_brightness(), LV_ANIM_OFF);
    kit_volume_slider_sync(s_vslider);
    ctrlcenter_music_sync();
    list_rebuild();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    refresh_clock();
    refresh_tiles();
    kit_volume_slider_sync(s_vslider);
}

static void tile_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    switch (i) {
    case T_WIFI:
        wifi_mgr_set_enabled(!wifi_mgr_is_enabled());
        break;
    case T_TORCH:
        torch_set(!torch_is_on());
        if (!torch_is_on()) {
            lv_slider_set_value(s_slider, settings_get_brightness(), LV_ANIM_OFF);
        }
        break;
    case T_LOCK: {
        uint16_t cur = settings_get_autolock_s();
        if (cur != 0) {
            s_prev_lock = cur;
            settings_set_autolock_s(0);
        } else {
            settings_set_autolock_s(s_prev_lock ? s_prev_lock : 30);
        }
        break;
    }
    case T_DND:
        notify_set_dnd(!notify_dnd());
        break;
    default:
        break;
    }
    refresh_tiles();
}

static void slider_cb(lv_event_t *e)
{
    int32_t v = lv_slider_get_value(s_slider);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        board_backlight_set((uint8_t)v);
    } else {
        settings_set_brightness((uint8_t)v);
    }
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    notify_clear();
}

static void notify_changed(void)
{
    if (s_open) {
        list_rebuild();
    }
}

// ---------- Mở / đóng ----------

static void closed_cb(lv_anim_t *a)
{
    (void)a;
    snap_end();
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    s_open = false;
    lv_timer_pause(s_timer);
}

static void opened_cb(lv_anim_t *a)
{
    (void)a;
    snap_end();   // mo han: panel that (dong ho, nut, thanh truot) song lai
}

static void slide_to(int32_t target)
{
    int32_t from = lv_obj_get_style_translate_y(s_panel, 0);
    lv_anim_delete(s_panel, anim_y_cb);
    if (from == target) {
        if (target != 0) {
            closed_cb(NULL);
        } else {
            snap_end();
        }
        return;
    }
    snap_begin();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, target);
    lv_anim_set_duration(&a, ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, target != 0 ? closed_cb : opened_cb);
    lv_anim_start(&a);
}

static void show_panel(int32_t y)
{
    if (!s_open) {
        if (alerts_ringing()) {
            return;   // lớp phủ báo thức phải luôn trên cùng
        }
        miniplayer_close();
        s_open = true;
        refresh_all();
        lv_timer_resume(s_timer);
    }
    lv_anim_delete(s_panel, anim_y_cb);
    set_panel_y(y);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_panel);
}

bool ctrlcenter_is_open(void)
{
    return s_open;
}

void ctrlcenter_open(bool animate)
{
    if (!s_panel) {
        return;
    }
    if (!s_open) {
        show_panel(animate ? -SCR_H : 0);
        if (!s_open) {
            return;
        }
    }
    if (animate) {
        slide_to(0);
    } else {
        lv_anim_delete(s_panel, anim_y_cb);
        set_panel_y(0);
        snap_end();
    }
}

void ctrlcenter_close(bool animate)
{
    if (!s_panel || !s_open) {
        return;
    }
    if (animate) {
        slide_to(-SCR_H);
    } else {
        lv_anim_delete(s_panel, anim_y_cb);
        set_panel_y(-SCR_H);
        closed_cb(NULL);
    }
}

// Kéo từ dải trên cùng
// Keo tu mep tren (ui/touch_fx.c): phase 0 bat dau, 1 dang keo, 2 tha tay. vy: px / lan doc.
void ctrlcenter_pull(int phase, int32_t y, int32_t vy)
{
    if (!s_panel) {
        return;
    }
    if (phase == 0) {
        show_panel(y - SCR_H);
        if (s_open) {
            snap_begin();
        }
    } else if (!s_open) {
        return;   // khong mo duoc (dang reo bao thuc)
    } else if (phase == 1) {
        set_panel_y(y - SCR_H);
    } else if (y > OPEN_PX || vy >= FLICK_V) {
        slide_to(0);
    } else {
        slide_to(-SCR_H);
    }
}

// Day panel len de dong (vuot len o bat ky dau ngoai danh sach thong bao dang cuon duoc).
void ctrlcenter_push(int phase, int32_t dy, int32_t vy)
{
    if (!s_panel || !s_open) {
        return;
    }
    if (phase == 0) {
        lv_anim_delete(s_panel, anim_y_cb);
        snap_begin();
    }
    if (phase < 2) {
        set_panel_y(dy < 0 ? dy : 0);
    } else if (dy < -CLOSE_DRAG_PX || vy <= -FLICK_V) {
        slide_to(-SCR_H);
    } else {
        slide_to(0);
    }
}

bool ctrlcenter_push_allowed(int32_t x, int32_t y)
{
    if (!s_open || !s_list) {
        return false;
    }
    lv_area_t a;
    lv_obj_get_coords(s_list, &a);
    bool in_list = !lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN) && x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
    return !in_list || lv_obj_get_scroll_bottom(s_list) <= 0;   // danh sach ngan: vuot len van dong panel
}

// Kéo nền panel lên để đóng
static void panel_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev || lv_event_get_target(e) != s_panel) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        s_press_y = p.y;
    } else if (code == LV_EVENT_PRESSING) {
        int32_t dy = p.y - s_press_y;
        if (dy < 0) {
            snap_begin();
        }
        set_panel_y(dy < 0 ? dy : 0);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        int32_t dy = p.y - s_press_y;
        if (dy < -CLOSE_DRAG_PX || v.y <= -FLICK_V) {
            slide_to(-SCR_H);
        } else {
            slide_to(0);
        }
    }
}

// ---------- Dựng ----------

static const char *const k_tile_sym[N_TILES] = {LV_SYMBOL_WIFI, LV_SYMBOL_CHARGE, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_MUTE};
static const char *const k_tile_txt[N_TILES] = {"Wi-Fi", "Torch", "Auto-lock", "Silent"};

static void build_panel(void)
{
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, SCR_W, SCR_H);
    lv_obj_set_pos(s_panel, 0, 0);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(s_panel, lv_color_white(), 0);
    const lv_image_dsc_t *dim = theme_wallpaper_dim(PANEL_TINT);
    if (dim) {   // hinh nen da phu den san: ve la chep anh, khong tron ca man moi khung
        lv_obj_t *bg = lv_image_create(s_panel);
        lv_image_set_src(bg, dim);
        lv_obj_set_pos(bg, 0, 0);
        lv_obj_remove_flag(bg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(bg, LV_OBJ_FLAG_IGNORE_LAYOUT);
    } else {
        theme_add_wallpaper(s_panel);
        lv_obj_t *tint = lv_obj_create(s_panel);
        lv_obj_remove_style_all(tint);
        lv_obj_set_size(tint, SCR_W, SCR_H);
        lv_obj_set_style_bg_color(tint, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(tint, PANEL_TINT, 0);
        lv_obj_remove_flag(tint, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_panel, panel_cb, LV_EVENT_PRESS_LOST, NULL);

    s_time = lv_label_create(s_panel);
    lv_obj_set_style_text_font(s_time, &font_vi_28, 0);
    lv_obj_set_pos(s_time, 16, 14);
    s_date = lv_label_create(s_panel);
    lv_obj_set_style_text_opa(s_date, LV_OPA_80, 0);
    lv_obj_set_pos(s_date, 18, 46);

    const int x0 = (SCR_W - N_TILES * TILE_D - (N_TILES - 1) * TILE_GAP) / 2;
    for (int i = 0; i < N_TILES; i++) {
        int x = x0 + i * (TILE_D + TILE_GAP);
        lv_obj_t *t = lv_obj_create(s_panel);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, TILE_D, TILE_D);
        lv_obj_set_pos(t, x, TILE_Y);
        lv_obj_set_style_radius(t, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_transform_scale(t, 235, LV_STATE_PRESSED);   // nhún khi bấm
        lv_obj_set_style_transform_pivot_x(t, TILE_D / 2, 0);
        lv_obj_set_style_transform_pivot_y(t, TILE_D / 2, 0);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *sym = lv_label_create(t);
        lv_label_set_text(sym, k_tile_sym[i]);
        lv_obj_set_style_text_font(sym, &font_vi_20, 0);
        lv_obj_center(sym);
        s_tiles[i] = t;

        lv_obj_t *l = lv_label_create(s_panel);
        lv_label_set_text(l, k_tile_txt[i]);
        lv_obj_set_width(l, TILE_D + TILE_GAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_opa(l, LV_OPA_80, 0);
        lv_obj_set_style_text_font(l, &font_vi_12, 0);
        lv_obj_set_pos(l, x - TILE_GAP / 2, TILE_Y + TILE_D + 2);
    }

    const int sw = SCR_W - 2 * x0;
    s_slider = kit_pill_slider(s_panel, sw, LV_SYMBOL_IMAGE, 5, 100);
    lv_obj_set_pos(s_slider, x0, BRIGHT_Y);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_PRESS_LOST, NULL);

    s_vslider = kit_volume_slider(s_panel, sw);
    lv_obj_set_pos(s_vslider, x0, VOL_Y);

    // The nhac (chi hien khi player dang phat)
    s_mbox = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_mbox);
    theme_apply_glass(s_mbox);
    lv_obj_set_style_radius(s_mbox, 14, 0);
    lv_obj_set_size(s_mbox, sw, CARD_H);
    lv_obj_set_pos(s_mbox, x0, CARD_Y);
    lv_obj_remove_flag(s_mbox, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_mbox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *mc = miniplayer_card_create(s_mbox, sw - 20, CARD_H - MINIPLAYER_CARD_TITLE_H - 6, &s_mcard);
    lv_obj_set_pos(mc, 10, 3);

    s_hdr = lv_label_create(s_panel);
    lv_label_set_text(s_hdr, "Notifications");
    lv_obj_set_style_text_opa(s_hdr, LV_OPA_80, 0);
    lv_obj_set_pos(s_hdr, x0, HDR_Y);
    s_clr = lv_label_create(s_panel);
    lv_label_set_text(s_clr, "Clear all");
    lv_obj_set_style_text_color(s_clr, THEME_ACCENT, 0);
    lv_obj_add_flag(s_clr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_clr, 10);
    lv_obj_align(s_clr, LV_ALIGN_TOP_RIGHT, -x0, HDR_Y);
    lv_obj_add_event_cb(s_clr, clear_cb, LV_EVENT_CLICKED, NULL);

    s_list = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, SCR_W - 2 * x0, LIST_BOTTOM - HDR_Y - 18);
    lv_obj_set_pos(s_list, x0, HDR_Y + 18);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    s_empty = lv_label_create(s_panel);
    lv_label_set_text(s_empty, "No notifications");
    lv_obj_set_style_text_opa(s_empty, LV_OPA_50, 0);
    lv_obj_set_pos(s_empty, x0, HDR_Y + 20);

    lv_obj_t *handle = lv_obj_create(s_panel);
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, 40, 4);
    lv_obj_set_style_radius(handle, 2, 0);
    lv_obj_set_style_bg_color(handle, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_60, 0);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(handle, LV_ALIGN_BOTTOM_MID, 0, -4);
}

void ctrlcenter_init(void)
{
    if (s_panel) {
        return;
    }
    build_panel();
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
    notify_set_listener(notify_changed);
}
