// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Settings: trang gốc (Wi-Fi ›, Display ›, About ›) + 4 trang con (Wi-Fi, Password, Display, About).
//
// Luồng dữ liệu Wi-Fi → UI (Review Focus 1):
//   callback wifi_mgr chạy trên task event loop → wifi_cb() chỉ lấy lvgl_port_lock(0), gọi
//   lv_async_call(async_refresh) (lv_async_call tạo lv_timer → KHÔNG an toàn luồng nếu không khoá),
//   rồi nhả khoá. Mọi cập nhật UI chạy trong task LVGL ở async_refresh().
//   - Một khe callback duy nhất: đặt trong create(), xoá (NULL) trong destroy().
//   - Thế hệ s_gen tăng ở create() và destroy(); user của callback = thế hệ lúc đăng ký.
//     async_refresh bỏ qua nếu thế hệ không khớp (app đã đóng / mở lại).
//   - Gộp: cờ s_async_pending (chỉ đọc/ghi khi giữ khoá LVGL) → tối đa 1 async đang chờ.
//
// Vòng đời object: app_mgr xoá trang khi pop/đóng (đóng: ~300 ms SAU destroy()). Con trỏ trang
// con nằm trong struct riêng; handler LV_EVENT_DELETE của content chỉ xoá struct khi con trỏ
// còn trỏ đúng object bị xoá (an toàn khi mở lại app trong lúc hiệu ứng đóng). destroy() xoá
// mọi con trỏ + timer và bỏ callback, nên không có gì chạm object cũ sau destroy().
#include "apps/apps.h"
#include "ui/i18n.h"
#include "ui/font_vi.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_chip_info.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_app_desc.h"
#include "esp_lvgl_port.h"
#include "board.h"
#include "sys/j2me_vm.h"
#include "sys/settings.h"
#include "ui/notify.h"
#include "ui/screenshot.h"
#include "sys/wifi_mgr.h"
#include "ui/kit.h"
#include "ui/vi_ime.h"
#include "ui/statusbar.h"
#include "ui/theme.h"

// LVGL 9.3 đổi tên enum long mode (9.2: LV_LABEL_LONG_DOT/WRAP)
#if (LVGL_VERSION_MAJOR > 9) || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 3)
#define LBL_DOTS  LV_LABEL_LONG_MODE_DOTS
#define LBL_WRAP  LV_LABEL_LONG_MODE_WRAP
#else
#define LBL_DOTS  LV_LABEL_LONG_DOT
#define LBL_WRAP  LV_LABEL_LONG_WRAP
#endif

#define ROW_H           44
#define ICON_SZ         28
#define KB_H            144         // ~45 % của 320 px
#define PW_MIN_LEN      8
#define SCAN_RETRY_MS   500
#define SCAN_RETRY_MAX  10

#define COL_INDIGO      lv_color_hex(0x5E5CE6)
#define COL_GRAY        lv_color_hex(0x8E8E93)

static const char *const MSG_FAILED = "Incorrect password or network unavailable";

// ---------- Trạng thái chung ----------
static uint32_t s_gen;                 // thế hệ phiên UI (xem đầu file)
static bool s_async_pending;
static char s_attempt_ssid[33];        // SSID đã thử gần nhất (get_ssid() trả "" khi FAILED)
static lv_timer_t *s_scan_timer;       // thử scan lại khi Wi-Fi vừa bật (STA chưa start)
static int s_scan_tries;

static struct {
    lv_obj_t *wifi_val;
} s_root;

static struct {
    lv_obj_t *content;
    lv_obj_t *sw;
    lv_obj_t *cur_card;
    lv_obj_t *cur_icon;
    lv_obj_t *cur_name;
    lv_obj_t *cur_bars;
    lv_obj_t *cur_status;
    lv_obj_t *forget;
    lv_obj_t *net_hdr;
    lv_obj_t *scan_btn;
    lv_obj_t *spinner;
    lv_obj_t *list_card;
    lv_obj_t *empty_lbl;
    wifi_mgr_ap_t aps[WIFI_MGR_SCAN_MAX];  // danh sách đang hiển thị (đã bỏ mạng hiện tại)
    int n;
    bool list_valid;
} s_wifi;

static struct {
    lv_obj_t *content;
    lv_obj_t *ta;
    lv_obj_t *eye_lbl;
    lv_obj_t *status;
    char ssid[33];
} s_pw;

static struct {
    lv_obj_t *content;
    lv_obj_t *pct;
    lv_obj_t *checks[5];
    lv_obj_t *wp_checks[THEME_WALLPAPER_COUNT];
} s_disp;

static struct {
    lv_obj_t *content;
    lv_obj_t *ip;
} s_about;

static const uint16_t k_lock_s[5] = {15, 30, 60, 300, 0};
static const char *const k_lock_txt[5] = {"15 s", "30 s", "1 min", "5 min", "Never"};

static void refresh_all(void);

// ---------- Tiện ích UI ----------

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (!obj) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_text_if_changed(lv_obj_t *lbl, const char *txt)
{
    if (lbl && strcmp(lv_label_get_text(lbl), TR(txt)) != 0) {   // so voi ban da dich
        lv_label_set_text(lbl, txt);
    }
}

static void set_raw_if_changed(lv_obj_t *lbl, const char *txt)   // ten mang: khong dich
{
    if (lbl && strcmp(lv_label_get_text(lbl), txt) != 0) {
        i18n_label_raw(lbl, txt);
    }
}

static void setup_content(lv_obj_t *content)
{
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(content, 10, 0);
    lv_obj_set_style_pad_top(content, 4, 0);
    lv_obj_set_style_pad_bottom(content, 14, 0);
    lv_obj_set_style_pad_row(content, 8, 0);
}

static lv_obj_t *make_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    theme_apply_glass(c);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static lv_obj_t *make_section(lv_obj_t *parent, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_opa(l, LV_OPA_70, 0);
    lv_obj_set_style_pad_left(l, 6, 0);
    lv_obj_set_style_pad_top(l, 4, 0);
    return l;
}

// Hàng trong thẻ: [icon màu] Tiêu đề ......... ; dòng sau dòng đầu có vạch ngăn mảnh phía trên.
static lv_obj_t *make_row(lv_obj_t *card, bool clickable)
{
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), ROW_H);
    lv_obj_set_style_pad_hor(row, 12, 0);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_obj_get_child_count(card) > 1) {
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_white(), 0);
        lv_obj_set_style_border_opa(row, LV_OPA_20, 0);
    }
    if (clickable) {
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_STATE_PRESSED);
    } else {
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    }
    return row;
}

static void make_icon(lv_obj_t *row, const char *sym, lv_color_t color)
{
    lv_obj_t *b = lv_obj_create(row);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, ICON_SZ, ICON_SZ);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *txt, bool grow)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    if (grow) {
        lv_obj_set_flex_grow(l, 1);
        lv_label_set_long_mode(l, LBL_DOTS);
        // DOTS chi cat khi chieu cao co dinh: khong thi chu dai xuong 2 dong va chen vao hang
        const lv_font_t *f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
        lv_obj_set_height(l, lv_font_get_line_height(f) + 2);
    }
    return l;
}

static lv_obj_t *make_value(lv_obj_t *row, const char *txt)
{
    lv_obj_t *l = lv_label_create(row);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_opa(l, LV_OPA_70, 0);
    lv_obj_set_style_max_width(l, 110, 0);
    lv_label_set_long_mode(l, LBL_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(lv_obj_get_style_text_font(l, LV_PART_MAIN)) + 2);
    return l;
}

static void make_chevron(lv_obj_t *row)
{
    lv_obj_t *l = lv_label_create(row);
    lv_label_set_text(l, LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_opa(l, LV_OPA_50, 0);
}

static lv_obj_t *make_small_button(lv_obj_t *parent, const char *txt, lv_color_t text_color)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    theme_apply_glass_button(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 28);
    lv_obj_set_style_pad_hor(b, 12, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_set_style_opa(b, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, text_color, 0);
    lv_obj_center(l);
    return b;
}

// Biểu tượng mạng vẽ tay (1 object): ổ khoá (nếu secure) + 3 vạch sóng.
// user_data = mức (0..3) | (secure << 4). Montserrat không có glyph ổ khoá.
#define NET_ICON_W  30
#define NET_ICON_H  14

static void net_icon_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = (lv_obj_t *)lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    uintptr_t v = (uintptr_t)lv_obj_get_user_data(obj);
    int level = (int)(v & 0x0F);
    bool secure = (v >> 4) & 1;

    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    int32_t bottom = a.y2;

    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_white();
    d.radius = 1;

    static const int32_t hs[3] = {4, 7, 10};
    for (int i = 0; i < 3; i++) {
        lv_area_t r;
        r.x1 = a.x2 - 12 + i * 5;
        r.x2 = r.x1 + 2;
        r.y2 = bottom;
        r.y1 = bottom - hs[i] + 1;
        d.bg_opa = i < level ? LV_OPA_COVER : LV_OPA_30;
        lv_draw_rect(layer, &d, &r);
    }

    if (secure) {
        int32_t x = a.x2 - 27;
        // quai khoá: hình chữ nhật bo góc chỉ có viền, thân khoá đè lên nửa dưới
        lv_draw_rect_dsc_t sh;
        lv_draw_rect_dsc_init(&sh);
        sh.bg_opa = LV_OPA_TRANSP;
        sh.border_color = lv_color_white();
        sh.border_opa = LV_OPA_COVER;
        sh.border_width = 2;
        sh.radius = 3;
        lv_area_t q = {x + 1, bottom - 11, x + 7, bottom - 3};
        lv_draw_rect(layer, &sh, &q);

        d.bg_opa = LV_OPA_COVER;
        d.radius = 1;
        lv_area_t body = {x, bottom - 6, x + 8, bottom};
        lv_draw_rect(layer, &d, &body);
    }
}

static lv_obj_t *make_net_icon(lv_obj_t *parent, int level, bool secure)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, NET_ICON_W, NET_ICON_H);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(o, (void *)(uintptr_t)((level & 0x0F) | (secure ? 0x10 : 0)));
    lv_obj_add_event_cb(o, net_icon_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static void net_icon_set(lv_obj_t *o, int level, bool secure)
{
    void *v = (void *)(uintptr_t)((level & 0x0F) | (secure ? 0x10 : 0));
    if (lv_obj_get_user_data(o) != v) {
        lv_obj_set_user_data(o, v);
        lv_obj_invalidate(o);
    }
}

static int rssi_level(int rssi)
{
    if (rssi >= -55) return 3;
    if (rssi >= -67) return 2;
    if (rssi >= -80) return 1;
    return 0;
}

// ---------- Kết nối / scan ----------

static void scan_timer_stop(void)
{
    if (s_scan_timer) {
        lv_timer_delete(s_scan_timer);
        s_scan_timer = NULL;
    }
}

static void scan_timer_cb(lv_timer_t *t)
{
    (void)t;
    s_scan_tries++;
    if (!wifi_mgr_is_enabled() || wifi_mgr_scan_start() == ESP_OK || s_scan_tries >= SCAN_RETRY_MAX) {
        scan_timer_stop();
    }
    refresh_all();
}

// Thử scan ngay; nếu STA chưa sẵn sàng (vừa bật Wi-Fi) thì thử lại mỗi 500 ms (tối đa 10 lần).
static void request_scan(void)
{
    if (!wifi_mgr_is_enabled() || wifi_mgr_is_scanning()) {
        return;
    }
    if (wifi_mgr_scan_start() == ESP_OK) {
        scan_timer_stop();
        return;
    }
    s_scan_tries = 0;
    if (!s_scan_timer) {
        s_scan_timer = lv_timer_create(scan_timer_cb, SCAN_RETRY_MS, NULL);
    }
}

static void start_connect(const char *ssid, const char *pass)
{
    snprintf(s_attempt_ssid, sizeof(s_attempt_ssid), "%s", ssid);
    wifi_mgr_connect(ssid, pass);   // lỗi → wifi_mgr chuyển FAILED và báo callback
    refresh_all();
}

// ---------- Trang Password ----------

static void pw_deleted_cb(lv_event_t *e)
{
    if (s_pw.content == lv_event_get_target(e)) {
        memset(&s_pw, 0, sizeof(s_pw));
    }
}

// Trang mật khẩu đang nằm trên cùng và không trong hiệu ứng (không bị pop dở)?
static bool pw_page_active(void)
{
    if (!s_pw.content) {
        return false;
    }
    lv_obj_t *page = lv_obj_get_parent(s_pw.content);
    return page && lv_anim_get(page, NULL) == NULL && !lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN);
}

static void pw_set_status(const char *txt, bool error)
{
    lv_label_set_text(s_pw.status, txt);
    lv_obj_set_style_text_color(s_pw.status, error ? THEME_RED : lv_color_white(), 0);
}

static void pw_submit(void)
{
    if (!pw_page_active()) {
        return;
    }
    const char *pass = lv_textarea_get_text(s_pw.ta);
    if (strlen(pass) < PW_MIN_LEN) {
        pw_set_status("At least 8 characters", true);
        return;
    }
    char ssid[33];
    char pwd[65];
    snprintf(ssid, sizeof(ssid), "%s", s_pw.ssid);
    snprintf(pwd, sizeof(pwd), "%s", pass);
    app_mgr_pop_page();          // về trang Wi-Fi, ở đó hiện "Connecting..." / lỗi
    start_connect(ssid, pwd);
}

static void pw_ready_cb(lv_event_t *e)
{
    (void)e;
    pw_submit();                 // phím OK (bàn phím gửi READY cho textarea) hoặc Enter
}

static void pw_connect_cb(lv_event_t *e)
{
    (void)e;
    pw_submit();
}

static void pw_cancel_cb(lv_event_t *e)
{
    (void)e;
    if (pw_page_active()) {
        app_mgr_pop_page();      // phím bàn phím (ẩn) = quay lại
    }
}

static void pw_eye_cb(lv_event_t *e)
{
    (void)e;
    if (!s_pw.ta) {
        return;
    }
    bool hidden = !lv_textarea_get_password_mode(s_pw.ta);
    lv_textarea_set_password_mode(s_pw.ta, hidden);
    lv_label_set_text(s_pw.eye_lbl, hidden ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_EYE_CLOSE);
}

static void style_keyboard(lv_obj_t *kb)
{
    lv_obj_set_style_bg_color(kb, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_40, 0);
    lv_obj_set_style_border_side(kb, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(kb, 1, 0);
    lv_obj_set_style_border_color(kb, lv_color_white(), 0);
    lv_obj_set_style_border_opa(kb, LV_OPA_40, 0);
    lv_obj_set_style_radius(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 4, 0);
    lv_obj_set_style_pad_row(kb, 5, 0);
    lv_obj_set_style_pad_column(kb, 3, 0);

    static const lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
        lv_style_selector_t sel = LV_PART_ITEMS | states[i];
        lv_obj_set_style_radius(kb, 6, sel);
        lv_obj_set_style_border_width(kb, 0, sel);
        lv_obj_set_style_shadow_width(kb, 0, sel);
        lv_obj_set_style_bg_color(kb, lv_color_white(), sel);
        lv_obj_set_style_text_color(kb, lv_color_white(), sel);
        lv_obj_set_style_text_font(kb, &font_vi_14, sel);
    }
    lv_obj_set_style_bg_opa(kb, 70, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, 35, LV_PART_ITEMS | LV_STATE_CHECKED);   // phím chức năng
    lv_obj_set_style_bg_opa(kb, 150, LV_PART_ITEMS | LV_STATE_PRESSED);
}

// Bàn phím tạo trên CONTENT của trang (không phải lv_layer_top): nó trượt cùng trang khi
// push/pop, bị cắt trong trang và bị app_mgr xoá cùng trang — không cần dọn riêng.
// Content 240x256 không cuộn: phần trên 112 px cho nhãn + ô mật khẩu + trạng thái,
// bàn phím 144 px (~45 % màn) ở đáy.
static void open_password_page(const char *ssid)
{
    lv_obj_t *content = app_mgr_push_page("Password");
    if (!content) {
        return;
    }
    memset(&s_pw, 0, sizeof(s_pw));
    s_pw.content = content;
    snprintf(s_pw.ssid, sizeof(s_pw.ssid), "%s", ssid);
    lv_obj_add_event_cb(content, pw_deleted_cb, LV_EVENT_DELETE, NULL);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *hint = lv_label_create(content);
    lv_label_set_text_fmt(hint, "Enter password for \"%s\"", ssid);
    lv_label_set_long_mode(hint, LBL_DOTS);
    lv_obj_set_width(hint, 224);
    lv_obj_set_style_text_opa(hint, LV_OPA_80, 0);
    lv_obj_set_pos(hint, 8, 2);

    lv_obj_t *ta = lv_textarea_create(content);
    s_pw.ta = ta;
    lv_obj_remove_style_all(ta);
    theme_apply_glass(ta);
    lv_obj_set_style_radius(ta, 14, 0);
    lv_obj_set_style_pad_hor(ta, 12, 0);
    lv_obj_set_style_pad_ver(ta, 10, 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_text_opa(ta, LV_OPA_50, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_color(ta, lv_color_white(), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(ta, 2, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(ta, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_password_mode(ta, true);
    lv_textarea_set_max_length(ta, 63);
    lv_textarea_set_placeholder_text(ta, "Password");
    lv_obj_set_size(ta, 176, 40);
    lv_obj_set_pos(ta, 8, 24);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);   // hiện con trỏ
    lv_obj_add_event_cb(ta, pw_ready_cb, LV_EVENT_READY, NULL);

    lv_obj_t *eye = lv_obj_create(content);
    lv_obj_remove_style_all(eye);
    theme_apply_glass_button(eye);
    lv_obj_set_style_radius(eye, 14, 0);
    lv_obj_set_size(eye, 40, 40);
    lv_obj_set_pos(eye, 192, 24);
    lv_obj_remove_flag(eye, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(eye, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(eye, pw_eye_cb, LV_EVENT_CLICKED, NULL);
    s_pw.eye_lbl = lv_label_create(eye);
    lv_label_set_text(s_pw.eye_lbl, LV_SYMBOL_EYE_OPEN);
    lv_obj_set_style_text_color(s_pw.eye_lbl, lv_color_white(), 0);
    lv_obj_center(s_pw.eye_lbl);

    s_pw.status = lv_label_create(content);
    lv_label_set_text(s_pw.status, "");
    lv_label_set_long_mode(s_pw.status, LBL_DOTS);
    lv_obj_set_width(s_pw.status, 130);
    lv_obj_set_pos(s_pw.status, 10, 80);

    lv_obj_t *btn = make_small_button(content, "Connect", lv_color_white());
    lv_obj_set_style_bg_color(btn, THEME_ACCENT, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -8, 74);
    lv_obj_add_event_cb(btn, pw_connect_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *kb = lv_keyboard_create(content);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);   // QWERTY mặc định của LVGL
    lv_keyboard_set_popovers(kb, true);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_set_size(kb, THEME_SCREEN_W, KB_H);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    style_keyboard(kb);
    vi_ime_attach(kb);   // nut VI/EN (mat khau: khong bo dau)
    lv_obj_add_event_cb(kb, pw_cancel_cb, LV_EVENT_CANCEL, NULL);
}

// ---------- Trang Wi-Fi ----------

static void wifi_deleted_cb(lv_event_t *e)
{
    if (s_wifi.content == lv_event_get_target(e)) {
        memset(&s_wifi, 0, sizeof(s_wifi));
    }
}

static void wifi_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    wifi_mgr_set_enabled(on);
    if (on) {
        request_scan();
    } else {
        scan_timer_stop();
    }
    refresh_all();
}

static void forget_cb(lv_event_t *e)
{
    (void)e;
    wifi_mgr_forget();
    s_attempt_ssid[0] = '\0';
    refresh_all();
}

static void scan_cb(lv_event_t *e)
{
    (void)e;
    request_scan();
    refresh_all();
}

static void net_row_cb(lv_event_t *e)
{
    uintptr_t idx = (uintptr_t)lv_event_get_user_data(e);
    if (!s_wifi.content || (int)idx >= s_wifi.n) {
        return;
    }
    wifi_mgr_ap_t ap = s_wifi.aps[idx];
    if (wifi_mgr_is_saved(ap.ssid)) {
        snprintf(s_attempt_ssid, sizeof(s_attempt_ssid), "%s", ap.ssid);
        wifi_mgr_connect(ap.ssid, NULL);   // mật khẩu đã lưu
        refresh_all();
    } else if (ap.secure) {
        open_password_page(ap.ssid);
    } else {
        start_connect(ap.ssid, "");
    }
}

static void spinner_set(bool on)
{
    if (on && !s_wifi.spinner) {
        lv_obj_t *sp = lv_spinner_create(s_wifi.net_hdr);
        lv_spinner_set_anim_params(sp, 1000, 270);
        lv_obj_set_size(sp, 18, 18);
        lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, lv_color_white(), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(sp, LV_OPA_20, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_white(), LV_PART_INDICATOR);
        lv_obj_move_to_index(sp, 1);   // giữa nhãn và nút Scan
        s_wifi.spinner = sp;
    } else if (!on && s_wifi.spinner) {
        lv_obj_delete(s_wifi.spinner);   // xoá hẳn: không còn animation chạy ngầm
        s_wifi.spinner = NULL;
    }
}

static void rebuild_list(const wifi_mgr_ap_t *aps, int n)
{
    memcpy(s_wifi.aps, aps, (size_t)n * sizeof(aps[0]));
    s_wifi.n = n;
    s_wifi.list_valid = true;

    lv_obj_clean(s_wifi.list_card);
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = make_row(s_wifi.list_card, true);
        i18n_label_raw(make_label(row, "", true), aps[i].ssid);   // SSID: khong dich
        make_net_icon(row, rssi_level(aps[i].rssi), aps[i].secure);
        lv_obj_add_event_cb(row, net_row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
}

static void refresh_wifi_page(void)
{
    bool on = wifi_mgr_is_enabled();
    wifi_mgr_state_t st = wifi_mgr_get_state();
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", wifi_mgr_get_ssid());
    if ((st == WIFI_MGR_CONNECTING || st == WIFI_MGR_CONNECTED) && ssid[0]) {
        snprintf(s_attempt_ssid, sizeof(s_attempt_ssid), "%s", ssid);
    }

    if (lv_obj_has_state(s_wifi.sw, LV_STATE_CHECKED) != on) {
        if (on) {
            lv_obj_add_state(s_wifi.sw, LV_STATE_CHECKED);
        } else {
            lv_obj_remove_state(s_wifi.sw, LV_STATE_CHECKED);
        }
    }

    // Mạng hiện tại
    bool show_cur = on && (st == WIFI_MGR_CONNECTED || st == WIFI_MGR_CONNECTING || st == WIFI_MGR_FAILED);
    set_hidden(s_wifi.cur_card, !show_cur);
    if (show_cur) {
        const char *name = (st == WIFI_MGR_FAILED) ? (s_attempt_ssid[0] ? s_attempt_ssid : "Wi-Fi") : ssid;
        set_raw_if_changed(s_wifi.cur_name, name);
        if (st == WIFI_MGR_CONNECTED) {
            char ip[16];
            char buf[48];
            wifi_mgr_get_ip(ip, sizeof(ip));
            snprintf(buf, sizeof(buf), TR("Connected  %s"), ip);
            set_text_if_changed(s_wifi.cur_icon, LV_SYMBOL_OK);
            lv_obj_set_style_text_color(s_wifi.cur_icon, THEME_ACCENT, 0);
            set_text_if_changed(s_wifi.cur_status, buf);
            lv_obj_set_style_text_color(s_wifi.cur_status, lv_color_white(), 0);
            lv_obj_set_style_text_opa(s_wifi.cur_status, LV_OPA_70, 0);
            net_icon_set(s_wifi.cur_bars, wifi_mgr_signal_bars(), false);
            set_hidden(s_wifi.cur_bars, false);
        } else if (st == WIFI_MGR_CONNECTING) {
            set_text_if_changed(s_wifi.cur_icon, LV_SYMBOL_REFRESH);
            lv_obj_set_style_text_color(s_wifi.cur_icon, lv_color_white(), 0);
            set_text_if_changed(s_wifi.cur_status, "Connecting...");
            lv_obj_set_style_text_color(s_wifi.cur_status, lv_color_white(), 0);
            lv_obj_set_style_text_opa(s_wifi.cur_status, LV_OPA_70, 0);
            set_hidden(s_wifi.cur_bars, true);
        } else {
            set_text_if_changed(s_wifi.cur_icon, LV_SYMBOL_WARNING);
            lv_obj_set_style_text_color(s_wifi.cur_icon, THEME_RED, 0);
            set_text_if_changed(s_wifi.cur_status, MSG_FAILED);
            lv_obj_set_style_text_color(s_wifi.cur_status, THEME_RED, 0);
            lv_obj_set_style_text_opa(s_wifi.cur_status, LV_OPA_COVER, 0);
            set_hidden(s_wifi.cur_bars, true);
        }
        set_hidden(s_wifi.forget, st == WIFI_MGR_FAILED);
    }

    // Danh sách mạng
    set_hidden(s_wifi.net_hdr, !on);
    set_hidden(s_wifi.list_card, !on);
    bool scanning = on && wifi_mgr_is_scanning();
    spinner_set(scanning);
    if (scanning) {
        lv_obj_add_state(s_wifi.scan_btn, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_wifi.scan_btn, LV_STATE_DISABLED);
    }

    wifi_mgr_ap_t all[WIFI_MGR_SCAN_MAX];
    wifi_mgr_ap_t shown[WIFI_MGR_SCAN_MAX];
    int n_all = on ? wifi_mgr_scan_results(all, WIFI_MGR_SCAN_MAX) : 0;
    bool exclude = st == WIFI_MGR_CONNECTED || st == WIFI_MGR_CONNECTING;
    int n = 0;
    for (int i = 0; i < n_all; i++) {
        if (exclude && strcmp(all[i].ssid, ssid) == 0) {
            continue;   // mạng hiện tại đã nằm ở thẻ trên
        }
        shown[n++] = all[i];
    }
    // Chỉ dựng lại khi danh sách thật sự đổi (tránh vẽ lại thừa)
    if (!s_wifi.list_valid || n != s_wifi.n ||
        (n > 0 && memcmp(shown, s_wifi.aps, (size_t)n * sizeof(shown[0])) != 0)) {
        rebuild_list(shown, n);
    }
    set_hidden(s_wifi.list_card, !on || n == 0);
    set_hidden(s_wifi.empty_lbl, !on || n > 0);
    if (on && n == 0) {
        set_text_if_changed(s_wifi.empty_lbl, scanning ? "Searching..." : "No networks found");
    }
}

static void open_wifi_page(void)
{
    lv_obj_t *content = app_mgr_push_page("Wi-Fi");
    if (!content) {
        return;
    }
    memset(&s_wifi, 0, sizeof(s_wifi));
    s_wifi.content = content;
    lv_obj_add_event_cb(content, wifi_deleted_cb, LV_EVENT_DELETE, NULL);
    setup_content(content);

    // Công tắc
    lv_obj_t *card = make_card(content);
    lv_obj_t *row = make_row(card, false);
    make_icon(row, LV_SYMBOL_WIFI, THEME_ACCENT);
    make_label(row, "Wi-Fi", true);
    lv_obj_t *sw = lv_switch_create(row);
    s_wifi.sw = sw;
    lv_obj_set_size(sw, 46, 26);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sw, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, THEME_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
    if (wifi_mgr_is_enabled()) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw, wifi_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Mạng hiện tại: hàng 1 = tick/ trạng thái + tên + vạch sóng + Forget; hàng 2 = trạng thái
    s_wifi.cur_card = make_card(content);
    lv_obj_set_style_pad_bottom(s_wifi.cur_card, 8, 0);
    row = make_row(s_wifi.cur_card, false);
    lv_obj_set_height(row, 38);
    s_wifi.cur_icon = make_label(row, LV_SYMBOL_OK, false);
    s_wifi.cur_name = make_label(row, "", true);
    s_wifi.cur_bars = make_net_icon(row, 0, false);
    s_wifi.forget = make_small_button(row, "Forget", THEME_RED);
    lv_obj_add_event_cb(s_wifi.forget, forget_cb, LV_EVENT_CLICKED, NULL);
    s_wifi.cur_status = lv_label_create(s_wifi.cur_card);
    lv_label_set_text(s_wifi.cur_status, "");
    lv_label_set_long_mode(s_wifi.cur_status, LBL_WRAP);
    lv_obj_set_width(s_wifi.cur_status, LV_PCT(100));
    lv_obj_set_style_pad_hor(s_wifi.cur_status, 12, 0);

    // Tiêu đề danh sách + spinner + nút Scan
    s_wifi.net_hdr = lv_obj_create(content);
    lv_obj_remove_style_all(s_wifi.net_hdr);
    lv_obj_set_size(s_wifi.net_hdr, LV_PCT(100), 30);
    lv_obj_set_flex_flow(s_wifi.net_hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_wifi.net_hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_wifi.net_hdr, 8, 0);
    lv_obj_remove_flag(s_wifi.net_hdr, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *hdr = make_section(s_wifi.net_hdr, "NETWORKS");
    lv_obj_set_flex_grow(hdr, 1);
    s_wifi.scan_btn = make_small_button(s_wifi.net_hdr, LV_SYMBOL_REFRESH " Scan", lv_color_white());
    lv_obj_add_event_cb(s_wifi.scan_btn, scan_cb, LV_EVENT_CLICKED, NULL);

    s_wifi.list_card = make_card(content);
    s_wifi.empty_lbl = lv_label_create(content);
    lv_label_set_text(s_wifi.empty_lbl, "");
    lv_obj_set_style_text_opa(s_wifi.empty_lbl, LV_OPA_70, 0);
    lv_obj_set_style_pad_left(s_wifi.empty_lbl, 6, 0);

    request_scan();
    refresh_wifi_page();
}

// ---------- Trang Display ----------

static void disp_deleted_cb(lv_event_t *e)
{
    if (s_disp.content == lv_event_get_target(e)) {
        memset(&s_disp, 0, sizeof(s_disp));
    }
}

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *sl = (lv_obj_t *)lv_event_get_target(e);
    int32_t v = lv_slider_get_value(sl);
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        board_backlight_set((uint8_t)v);           // đổi trực tiếp khi kéo
        if (s_disp.pct) {
            lv_label_set_text_fmt(s_disp.pct, "%d%%", (int)v);
        }
    } else {
        settings_set_brightness((uint8_t)v);       // lưu NVS khi thả tay
    }
}

static void autolock_update_checks(void)
{
    uint16_t cur = settings_get_autolock_s();
    for (int i = 0; i < 5; i++) {
        set_hidden(s_disp.checks[i], k_lock_s[i] != cur);
    }
}

static void autolock_cb(lv_event_t *e)
{
    uintptr_t i = (uintptr_t)lv_event_get_user_data(e);
    if (i < 5) {
        settings_set_autolock_s(k_lock_s[i]);   // idle.c đọc settings mỗi 50 ms → áp dụng ngay
        autolock_update_checks();
    }
}

static void wallpaper_update_checks(void)
{
    uint8_t cur = settings_get_wallpaper();
    for (int i = 0; i < THEME_WALLPAPER_COUNT; i++) {
        set_hidden(s_disp.wp_checks[i], i != cur);
    }
}

static void wallpaper_cb(lv_event_t *e)
{
    uintptr_t i = (uintptr_t)lv_event_get_user_data(e);
    if (i < THEME_WALLPAPER_COUNT) {
        theme_set_wallpaper((uint8_t)i);
        settings_set_wallpaper((uint8_t)i);
        wallpaper_update_checks();
    }
}

static void h24_cb(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    settings_set_24h(lv_obj_has_state(sw, LV_STATE_CHECKED));   // thanh trạng thái cập nhật ở lần tick kế
}

static void music_led_cb(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    settings_set_music_led(lv_obj_has_state(sw, LV_STATE_CHECKED));   // ui/musicfx doc moi khung
}

static void lock_viz_cb(lv_event_t *e)
{
    lv_obj_t *sw = (lv_obj_t *)lv_event_get_target(e);
    settings_set_lock_viz(lv_obj_has_state(sw, LV_STATE_CHECKED));    // ui/lockviz ap dung khi khoa
}

static void switch_row(lv_obj_t *card, const char *txt, bool on, lv_event_cb_t cb)
{
    lv_obj_t *row = make_row(card, false);
    make_label(row, txt, true);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 46, 26);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sw, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, THEME_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
    if (on) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static void open_display_page(void)
{
    lv_obj_t *content = app_mgr_push_page("Display");
    if (!content) {
        return;
    }
    memset(&s_disp, 0, sizeof(s_disp));
    s_disp.content = content;
    lv_obj_add_event_cb(content, disp_deleted_cb, LV_EVENT_DELETE, NULL);
    setup_content(content);

    make_section(content, "BRIGHTNESS");
    lv_obj_t *card = make_card(content);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_style_pad_row(card, 12, 0);

    lv_obj_t *top = lv_obj_create(card);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *t = lv_label_create(top);
    lv_label_set_text(t, "Brightness");
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 0, 0);
    uint8_t br = settings_get_brightness();
    s_disp.pct = lv_label_create(top);
    lv_label_set_text_fmt(s_disp.pct, "%d%%", (int)br);
    lv_obj_set_style_text_opa(s_disp.pct, LV_OPA_70, 0);
    lv_obj_align(s_disp.pct, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t *sl = lv_slider_create(card);
    lv_obj_set_width(sl, LV_PCT(100));
    lv_obj_set_height(sl, 6);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, br, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 7, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sl, 0, LV_PART_KNOB);
    lv_obj_set_ext_click_area(sl, 12);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_PRESS_LOST, NULL);

    make_section(content, "AUTO-LOCK");
    card = make_card(content);
    for (int i = 0; i < 5; i++) {
        lv_obj_t *row = make_row(card, true);
        lv_obj_set_height(row, 38);
        make_label(row, k_lock_txt[i], true);
        lv_obj_t *chk = lv_label_create(row);
        lv_label_set_text(chk, LV_SYMBOL_OK);
        lv_obj_set_style_text_color(chk, THEME_ACCENT, 0);
        s_disp.checks[i] = chk;
        lv_obj_add_event_cb(row, autolock_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    autolock_update_checks();

    make_section(content, "WALLPAPER");
    card = make_card(content);
    for (int i = 0; i < THEME_WALLPAPER_COUNT; i++) {
        lv_obj_t *row = make_row(card, true);
        lv_obj_set_height(row, 38);
        make_label(row, theme_wallpaper_name((uint8_t)i), true);
        lv_obj_t *chk = lv_label_create(row);
        lv_label_set_text(chk, LV_SYMBOL_OK);
        lv_obj_set_style_text_color(chk, THEME_ACCENT, 0);
        s_disp.wp_checks[i] = chk;
        lv_obj_add_event_cb(row, wallpaper_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    wallpaper_update_checks();

    make_section(content, "TIME");
    card = make_card(content);
    lv_obj_t *row = make_row(card, false);
    make_label(row, "24-Hour Time", true);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 46, 26);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sw, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, THEME_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
    if (settings_get_24h()) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw, h24_cb, LV_EVENT_VALUE_CHANGED, NULL);

    make_section(content, "MUSIC EFFECTS");
    card = make_card(content);
    switch_row(card, "LED beat sync", settings_get_music_led(), music_led_cb);
    switch_row(card, "Lock screen visualizer", settings_get_lock_viz(), lock_viz_cb);
}

// ---------- Trang About ----------

static void about_deleted_cb(lv_event_t *e)
{
    if (s_about.content == lv_event_get_target(e)) {
        memset(&s_about, 0, sizeof(s_about));
    }
}

static lv_obj_t *about_row(lv_obj_t *card, const char *key, const char *val)
{
    lv_obj_t *row = make_row(card, false);
    lv_obj_set_height(row, 36);
    make_label(row, key, true);
    return make_value(row, val);
}

static void refresh_about(void)
{
    char ip[16];
    wifi_mgr_get_ip(ip, sizeof(ip));
    set_text_if_changed(s_about.ip, ip[0] ? ip : "Not connected");
}

// Giay phep phan mem ben thu ba: main/licenses.txt nhung vao firmware (EMBED_TXTFILES, ket thuc 0)
extern const char licenses_txt_start[] asm("_binary_licenses_txt_start");

static void open_licenses_page(void)
{
    lv_obj_t *content = app_mgr_push_page("Licenses");
    if (!content) {
        return;
    }
    setup_content(content);
    lv_obj_t *card = make_card(content);
    lv_obj_set_style_pad_all(card, 10, 0);
    lv_obj_t *l = lv_label_create(card);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LBL_WRAP);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    i18n_label_raw(l, licenses_txt_start);
}

static void about_licenses_cb(lv_event_t *e) { (void)e; open_licenses_page(); }

static void open_about_page(void)
{
    lv_obj_t *content = app_mgr_push_page("About");
    if (!content) {
        return;
    }
    memset(&s_about, 0, sizeof(s_about));
    s_about.content = content;
    lv_obj_add_event_cb(content, about_deleted_cb, LV_EVENT_DELETE, NULL);
    setup_content(content);

    esp_chip_info_t info;
    esp_chip_info(&info);
    char chip[48];
    snprintf(chip, sizeof(chip), "%s rev %d.%d",
             info.model == CHIP_ESP32S3 ? "ESP32-S3" : "ESP32",
             info.revision / 100, info.revision % 100);
    char cores[16];
    snprintf(cores, sizeof(cores), "%d", info.cores);
    char heap[24];
    snprintf(heap, sizeof(heap), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    char psram[24];
    snprintf(psram, sizeof(psram), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    const esp_app_desc_t *app = esp_app_get_description();
    char built[32];
    snprintf(built, sizeof(built), "%s %.5s", app->date, app->time);

    lv_obj_t *card = make_card(content);
    lv_obj_t *nrow = make_row(card, false);
    lv_obj_set_height(nrow, 36);
    lv_obj_t *nl = make_label(nrow, "", true);
    i18n_label_raw(nl, "SMARTPHONEMINI");
    about_row(card, "Version", app->version);
    about_row(card, "Build date", built);
    about_row(card, "Author", "Xuan.NHT");
    lv_obj_t *lrow = make_row(card, true);
    make_label(lrow, "Licenses", true);
    make_chevron(lrow);
    lv_obj_add_event_cb(lrow, about_licenses_cb, LV_EVENT_CLICKED, NULL);

    card = make_card(content);
    about_row(card, "Model", "ES3C28P");
    about_row(card, "Chip", chip);
    about_row(card, "Cores", cores);
    about_row(card, "Free RAM", heap);
    about_row(card, "Free PSRAM", psram);
    about_row(card, "IDF", esp_get_idf_version());
    s_about.ip = about_row(card, "IP address", "");
    refresh_about();
}


// ---------- Trang gốc ----------

static void refresh_root(void)
{
    if (!s_root.wifi_val) {
        return;
    }
    const char *txt;
    if (!wifi_mgr_is_enabled()) {
        txt = "Off";
    } else {
        switch (wifi_mgr_get_state()) {
        case WIFI_MGR_CONNECTED:  txt = wifi_mgr_get_ssid(); break;
        case WIFI_MGR_CONNECTING: txt = "Connecting..."; break;
        default:                  txt = "Not connected"; break;
        }
    }
    set_text_if_changed(s_root.wifi_val, txt);
}

static void refresh_all(void)
{
    refresh_root();
    if (s_wifi.content) {
        refresh_wifi_page();
    }
    if (s_about.content) {
        refresh_about();
    }
    statusbar_refresh();
}

static void async_refresh(void *user)
{
    s_async_pending = false;
    if ((uint32_t)(uintptr_t)user != s_gen) {
        return;   // app đã đóng hoặc đã mở phiên mới
    }
    refresh_all();
}

// Chạy trên task event loop: KHÔNG gọi LVGL ngoài khoá. Chỉ xếp lịch async_refresh.
static void wifi_cb(void *user)
{
    if (lvgl_port_lock(0)) {
        if ((uint32_t)(uintptr_t)user == s_gen && !s_async_pending) {
            if (lv_async_call(async_refresh, user) == LV_RESULT_OK) {
                s_async_pending = true;
            }
        }
        lvgl_port_unlock();
    }
}

static void root_wifi_cb(lv_event_t *e)    { (void)e; open_wifi_page(); }
static void root_display_cb(lv_event_t *e) { (void)e; open_display_page(); }
static void root_about_cb(lv_event_t *e)   { (void)e; open_about_page(); }

// ---------- Trang Ung ho tac gia: ma VietQR (chuyen khoan tuy tam), ve bang lv_qrcode ----------
// Chuoi EMVCo/VietQR giai tu ma QR cua tac gia (CRC 1E81 da kiem). Khong nhac nho o dau ca, chi la 1 muc trong Cai dat.
static const char DONATE_QR[] =
    "00020101021115313970070400520446000003329545801385500"
    "10A000000727012500069704230111033295458010208QRIBFTTA"
    "5204513753037045802VN5921NGUYEN HUU THANH XUAN6006Ha Noi"
    "8707PREMIUM63041E81";

static void open_donate_page(void)
{
    lv_obj_t *content = app_mgr_push_page("Support the author");
    if (!content) {
        return;
    }
    setup_content(content);
    lv_obj_t *card = make_card(content);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 10, 0);

    lv_obj_t *l = lv_label_create(card);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LBL_WRAP);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "If you find SMARTPHONEMINI useful, you can support the author with any amount "
                         "by scanning this code in your banking app. Thank you!");

    // Vien trang quanh ma: app ngan hang can le sang de quet
    lv_obj_t *box = lv_obj_create(card);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 176, 176);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 10, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *qr = lv_qrcode_create(box);
    lv_qrcode_set_size(qr, 156);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, DONATE_QR, sizeof(DONATE_QR) - 1);
    lv_obj_center(qr);

    lv_obj_t *who = lv_label_create(card);
    lv_obj_set_style_text_font(who, &font_vi_12, 0);
    lv_obj_set_style_text_color(who, COL_GRAY, 0);
    lv_obj_set_style_text_align(who, LV_TEXT_ALIGN_CENTER, 0);
    i18n_label_raw(who, "NGUYEN HUU THANH XUAN\nTPBank - VietQR");
}

static void root_donate_cb(lv_event_t *e) { (void)e; open_donate_page(); }


// ---------- Trang Language (ap dung sau khi khoi dong lai) ----------
static const char *const k_lang_name[2] = {"Tiếng Việt", "English"};
static lv_obj_t *s_lang_chk[2];
static lv_obj_t *s_lang_btn;

static void lang_update(void)
{
    uint8_t cur = settings_get_lang();
    for (int i = 0; i < 2; i++) {
        if (s_lang_chk[i]) {
            lv_obj_set_style_opa(s_lang_chk[i], i == cur ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
    if (s_lang_btn) {
        if (cur != (uint8_t)i18n_lang()) {
            lv_obj_remove_flag(s_lang_btn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_lang_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void lang_pick_cb(lv_event_t *e)
{
    settings_set_lang((uint8_t)(uintptr_t)lv_event_get_user_data(e));
    lang_update();
}

// Khoi dong lai khi khong con ghi the nho: dung cac viec dang ghi (game J2ME RMS...) va cho chung xong
// (toi da ~5 s) de khong cat ngang mot lan ghi FAT (anh chup...).
static lv_timer_t *s_restart_tmr;

static void restart_poll_cb(lv_timer_t *t)
{
    uint32_t *n = (uint32_t *)lv_timer_get_user_data(t);
    bool idle = !j2me_vm_busy() && !screenshot_busy();
    if (idle || ++*n > 50) {
        esp_restart();
    }
}

static void lang_restart_cb(lv_event_t *e)
{
    (void)e;
    if (s_restart_tmr) {
        return;
    }
    j2me_vm_stop();
    static uint32_t polls;
    polls = 0;
    s_restart_tmr = lv_timer_create(restart_poll_cb, 100, &polls);
}

static void lang_page_delete_cb(lv_event_t *e)
{
    (void)e;
    s_lang_chk[0] = s_lang_chk[1] = NULL;
    s_lang_btn = NULL;
}

static void open_lang_page(void)
{
    lv_obj_t *content = app_mgr_push_page("Language");
    setup_content(content);
    lv_obj_add_event_cb(content, lang_page_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_t *card = make_card(content);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *row = make_row(card, true);
        lv_obj_set_height(row, 42);
        lv_obj_t *l = make_label(row, "", true);
        i18n_label_raw(l, k_lang_name[i]);
        lv_obj_t *chk = lv_label_create(row);
        lv_label_set_text(chk, LV_SYMBOL_OK);
        lv_obj_set_style_text_color(chk, THEME_ACCENT, 0);
        s_lang_chk[i] = chk;
        lv_obj_add_event_cb(row, lang_pick_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    s_lang_btn = kit_button(content, LV_SYMBOL_REFRESH " Restart now", THEME_ACCENT);
    lv_obj_set_width(s_lang_btn, LV_PCT(100));
    lv_obj_add_event_cb(s_lang_btn, lang_restart_cb, LV_EVENT_CLICKED, NULL);
    lang_update();
}

static void root_lang_cb(lv_event_t *e)    { (void)e; open_lang_page(); }

static void settings_create(lv_obj_t *content)
{
    s_gen++;
    s_async_pending = false;
    memset(&s_root, 0, sizeof(s_root));
    memset(&s_wifi, 0, sizeof(s_wifi));
    memset(&s_pw, 0, sizeof(s_pw));
    memset(&s_disp, 0, sizeof(s_disp));
    memset(&s_about, 0, sizeof(s_about));
    setup_content(content);

    lv_obj_set_style_pad_top(content, 10, 0);
    lv_obj_t *card = make_card(content);

    lv_obj_t *row = make_row(card, true);
    make_icon(row, LV_SYMBOL_WIFI, THEME_ACCENT);
    make_label(row, "Wi-Fi", true);
    s_root.wifi_val = make_value(row, "");
    make_chevron(row);
    lv_obj_add_event_cb(row, root_wifi_cb, LV_EVENT_CLICKED, NULL);

    row = make_row(card, true);
    make_icon(row, LV_SYMBOL_IMAGE, COL_INDIGO);
    make_label(row, "Display", true);
    make_chevron(row);
    lv_obj_add_event_cb(row, root_display_cb, LV_EVENT_CLICKED, NULL);


    row = make_row(card, true);
    make_icon(row, LV_SYMBOL_KEYBOARD, THEME_GREEN);
    make_label(row, "Language", true);
    lv_obj_t *lv = make_value(row, "");
    i18n_label_raw(lv, i18n_lang() == LANG_VI ? "VI" : "EN");
    make_chevron(row);
    lv_obj_add_event_cb(row, root_lang_cb, LV_EVENT_CLICKED, NULL);

    row = make_row(card, true);
    make_icon(row, LV_SYMBOL_LIST, COL_GRAY);
    make_label(row, "About", true);
    make_chevron(row);
    lv_obj_add_event_cb(row, root_about_cb, LV_EVENT_CLICKED, NULL);

    row = make_row(card, true);
    make_icon(row, LV_SYMBOL_CHARGE, lv_color_hex(0xFF375F));
    make_label(row, "Support the author", true);
    make_chevron(row);
    lv_obj_add_event_cb(row, root_donate_cb, LV_EVENT_CLICKED, NULL);

    refresh_root();
    wifi_mgr_set_callback(wifi_cb, (void *)(uintptr_t)s_gen);
}

static void settings_destroy(void)
{
    wifi_mgr_set_callback(NULL, NULL);
    s_gen++;                  // async_refresh đang chờ (nếu có) sẽ tự bỏ qua
    scan_timer_stop();
    memset(&s_root, 0, sizeof(s_root));
    memset(&s_wifi, 0, sizeof(s_wifi));
    memset(&s_pw, 0, sizeof(s_pw));
    memset(&s_disp, 0, sizeof(s_disp));
    memset(&s_about, 0, sizeof(s_about));
}

// lv_color_hex() là hàm → không dùng được trong khởi tạo tĩnh; dùng LV_COLOR_MAKE.
const app_desc_t app_settings = {
    .name = "Settings",
    .icon = LV_SYMBOL_SETTINGS,
    .color = LV_COLOR_MAKE(0x8E, 0x8E, 0x93),
    .create = settings_create,
    .destroy = settings_destroy,
};
