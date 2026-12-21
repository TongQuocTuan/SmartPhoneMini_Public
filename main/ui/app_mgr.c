// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Quản lý app.
// Một app = một screen (theme_create_screen) chứa ngăn xếp "trang" toàn màn 240x320:
//   trang gốc trong suốt (nằm trên hình nền của screen) + các trang con đục (tự có hình nền).
// Mỗi trang: thanh tiêu đề (nút kính tròn "<" + tên, y = 20..64) và vùng content (y = 64..320).
//
// Chuyển cảnh bằng ẢNH CHỤP (v2, đo trên bo): vẽ một trang/app đầy đủ mất 25–29 ms (kính bo góc,
// icon, chữ) → trượt trực tiếp chỉ ~27–33 fps. Thay vào đó vẽ màn đích MỘT lần vào ảnh RGB565
// (lv_snapshot_take, PSRAM qua bộ cấp phát LVGL) rồi trượt ảnh: mỗi khung chỉ còn chép ảnh.
//   - Mở app: chụp screen app → ảnh (con trên cùng của màn đang hiện, nền đục) trượt 240 → 0 phủ
//     lên màn chính đứng yên → nạp screen app, xoá ảnh.
//   - Đóng app: destroy() → chụp screen app → nạp màn chính ngay (bị ảnh che) → ảnh trượt 0 → 240
//     lộ màn chính → xoá ảnh; screen app xoá trễ (lv_obj_delete_async).
//   - Push: app điền nội dung SAU khi push trả về → trang mới ẩn, chụp ở vòng timer kế tiếp
//     (lv_async_call), ảnh (con của screen app, trên cùng) trượt 240 → 0; trang dưới đứng yên
//     (không parallax: parallax buộc vẽ lại cả trang dưới mỗi khung).
//   - Pop: chụp trang trên → ẩn + xoá trễ trang đó → hiện trang dưới → ảnh trượt 0 → 240.
//   Chụp thất bại (hết bộ nhớ) → chuyển cảnh không hiệu ứng.
// Vuốt từ mép trái (x bắt đầu < 20 px, hướng phải) = back; bắt qua sự kiện của lv_indev.
// Vuốt từ đáy lên (bắt đầu trong HOME_ZONE px cuối, kéo lên HOME_DY px) = ĐÓNG HẲN app, ảnh app trượt lên.
//   LVGL không gửi PRESSING cho sự kiện của indev → nhấn trong vùng đáy thì bật timer dò điểm chạm.
//   Không áp dụng khi màn xoay ngang (game) hoặc đang chuyển cảnh; object có cờ APP_MGR_NO_BACK_GESTURE
//   (bàn phím J2ME, bản đồ, khung vẽ) chỉ nhận cử chỉ trong dải sát mép HOME_ZONE_STRICT px.
#include "ui/app_mgr.h"
#include "ui/font_vi.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "ui/ctrlcenter.h"
#include "ui/home.h"
#include "ui/theme.h"

static const char *TAG = "app_mgr";

// Có trong LVGL (src/misc/cache/instance/lv_image_cache.h) nhưng không nằm ở header công khai.
void lv_image_cache_drop(const void *src);

#define TITLE_Y          THEME_STATUSBAR_H
#define TITLE_H          44
#define CONTENT_Y        (TITLE_Y + TITLE_H)
#define CONTENT_H        (THEME_SCREEN_H - CONTENT_Y)
#define BACK_BTN_SZ      34
#define PAGE_ANIM_MS     260
#define APP_ANIM_MS      280
#define EDGE_SWIPE_PX    30
#define HOME_ZONE        26
#define HOME_ZONE_STRICT 10
#define HOME_DY          36

typedef enum { TR_NONE, TR_OPEN, TR_CLOSE, TR_PUSH, TR_POP } tr_kind_t;

static const app_desc_t *s_app;
static lv_obj_t *s_scr;
static lv_obj_t *s_pages[APP_MGR_MAX_PAGES];
static void (*s_on_pop[APP_MGR_MAX_PAGES])(void);   // dọn dẹp riêng của trang (vd. game), gọi TRƯỚC khi xoá
static bool s_full[APP_MGR_MAX_PAGES];               // trang toàn màn (không tiêu đề, không hiệu ứng)
static int s_depth;
static bool s_indev_hooked;
static int32_t s_press_x = -1;
static lv_obj_t *s_pill;          // thanh "home" nhỏ ở đáy màn app
static bool s_slide_up;           // chuyển cảnh đóng app bằng vuốt đáy: ảnh trượt lên
static struct {
    lv_timer_t *timer;
    lv_indev_t *indev;
    lv_point_t p0;
} s_home;

// Chuyển cảnh đang chạy (tối đa 1)
static struct {
    tr_kind_t kind;
    lv_obj_t *img;          // ảnh đang trượt
    lv_draw_buf_t *buf;     // ảnh chụp
    lv_obj_t *page;         // TR_PUSH: trang mới (hiện khi xong)
    lv_obj_t *under;        // TR_PUSH: trang dưới (ẩn khi xong)
    lv_obj_t *scr;          // TR_OPEN: screen app cần nạp khi xong
    bool pending_push;      // TR_PUSH: đang chờ lv_async_call để chụp
} s_tr;

static void app_mgr_back(void);
static void home_press(lv_indev_t *indev, lv_point_t p);

// ---------- Ảnh chụp + animation ----------

static void anim_x_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_x((lv_obj_t *)obj, v, 0);
}

static void anim_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static lv_draw_buf_t *take_snapshot(lv_obj_t *obj)
{
    lv_obj_update_layout(obj);
    lv_draw_buf_t *buf = lv_snapshot_take(obj, LV_COLOR_FORMAT_RGB565);
    if (!buf) {
        ESP_LOGW(TAG, "snapshot thất bại → chuyển cảnh không hiệu ứng");
    }
    return buf;
}

static void free_snapshot(void)
{
    if (s_tr.img) {
        lv_anim_delete(s_tr.img, anim_x_cb);
        lv_anim_delete(s_tr.img, anim_y_cb);
        lv_obj_delete(s_tr.img);
        s_tr.img = NULL;
    }
    if (s_tr.buf) {
        lv_image_cache_drop(s_tr.buf);
        lv_draw_buf_destroy(s_tr.buf);
        s_tr.buf = NULL;
    }
}

// Kết thúc chuyển cảnh hiện tại ngay lập tức (đưa mọi thứ về trạng thái cuối).
static void tr_finish(void)
{
    tr_kind_t kind = s_tr.kind;
    s_tr.kind = TR_NONE;
    switch (kind) {
    case TR_OPEN:
        if (s_tr.scr && s_tr.scr == s_scr) {
            lv_screen_load(s_tr.scr);
        }
        break;
    case TR_PUSH:
        if (s_tr.page) {
            lv_obj_remove_flag(s_tr.page, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_tr.under) {
            lv_obj_add_flag(s_tr.under, LV_OBJ_FLAG_HIDDEN);   // bị che hoàn toàn → không vẽ
        }
        break;
    default:
        break;
    }
    free_snapshot();
    s_tr.page = s_tr.under = s_tr.scr = NULL;
    s_tr.pending_push = false;
}

static void tr_done_cb(lv_anim_t *a)
{
    (void)a;
    // animation đã gỡ khỏi danh sách trước khi gọi callback → xoá ảnh an toàn
    tr_finish();
}

// Ảnh chụp làm object con của parent, trượt from → to.
static bool start_slide(lv_obj_t *parent, int32_t from, int32_t to, uint32_t ms)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, s_tr.buf);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_add_flag(img, LV_OBJ_FLAG_CLICKABLE);         // chặn chạm trong lúc trượt
    lv_obj_add_flag(img, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_SCROLLABLE);
    // Nen duc: LVGL chi bo qua (khong ve) cac object bi anh che khi anh "che kin" theo cover check, ma
    // lop lv_obj coi nen trong suot la khong che. Anh RGB565 duc nen nen khong bao gio lo ra.
    lv_obj_set_style_bg_color(img, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(img, LV_OPA_COVER, 0);
    bool up = s_slide_up;
    s_slide_up = false;
    if (up) {
        lv_obj_set_style_translate_y(img, from, 0);
    } else {
        lv_obj_set_style_translate_x(img, from, 0);
    }
    s_tr.img = img;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_exec_cb(&a, up ? anim_y_cb : anim_x_cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, tr_done_cb);
    lv_anim_start(&a);
    return true;
}

// ---------- Dựng trang ----------

static void back_btn_cb(lv_event_t *e)
{
    lv_obj_t *page = (lv_obj_t *)lv_event_get_user_data(e);
    // Chỉ nút của trang trên cùng mới có hiệu lực
    if (s_depth > 0 && s_pages[s_depth - 1] == page && s_tr.kind == TR_NONE) {
        app_mgr_back();
    }
}

static lv_obj_t *make_page(bool root, const char *title, lv_obj_t **content_out)
{
    lv_obj_t *page = lv_obj_create(s_scr);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_pos(page, 0, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);   // vẫn clickable: chặn chạm xuống trang dưới
    if (!root) {
        theme_add_wallpaper(page);                     // trang con đục
    }

    lv_obj_t *back = lv_obj_create(page);
    lv_obj_remove_style_all(back);
    theme_apply_glass_button(back);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(back, BACK_BTN_SZ, BACK_BTN_SZ);
    lv_obj_set_pos(back, 8, TITLE_Y + (TITLE_H - BACK_BTN_SZ) / 2);
    lv_obj_remove_flag(back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(back, 8);
    lv_obj_add_event_cb(back, back_btn_cb, LV_EVENT_CLICKED, page);

    lv_obj_t *sym = lv_label_create(back);
    lv_label_set_text(sym, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(sym, &font_vi_20, 0);
    lv_obj_set_style_text_color(sym, lv_color_white(), 0);
    lv_obj_align(sym, LV_ALIGN_CENTER, -1, 0);

    lv_obj_t *lbl = lv_label_create(page);
    lv_label_set_text(lbl, title ? title : "");
    lv_obj_set_style_text_font(lbl, &font_vi_20, 0);
    lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
    lv_obj_align(lbl, LV_ALIGN_TOP_MID, 0, TITLE_Y + (TITLE_H - 22) / 2);

    lv_obj_t *content = lv_obj_create(page);
    lv_obj_remove_style_all(content);
    lv_obj_set_pos(content, 0, CONTENT_Y);
    lv_obj_set_size(content, THEME_SCREEN_W, CONTENT_H);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_style_text_color(content, lv_color_white(), 0);

    *content_out = content;
    return page;
}

// ---------- Cử chỉ back (sự kiện của indev) ----------

static void indev_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        s_press_x = p.x;
        home_press(indev, p);
    } else if (code == LV_EVENT_GESTURE) {
        if (!s_scr || lv_screen_active() != s_scr || s_tr.kind != TR_NONE || ctrlcenter_is_open()) {
            return;
        }
        lv_obj_t *act = lv_indev_get_active_obj();
        if (act && lv_obj_has_flag(act, APP_MGR_NO_BACK_GESTURE)) {
            return;   // vd. canvas vẽ: kéo từ mép trái là nét vẽ, không phải back
        }
        if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT && s_press_x >= 0 && s_press_x < EDGE_SWIPE_PX) {
            s_press_x = -1;
            lv_indev_wait_release(indev);   // không phát CLICKED khi nhả tay
            app_mgr_back();
        }
    }
}

// ---------- Vuốt đáy → đóng app ----------

static void pill_sync(void)
{
    if (!s_pill) {
        return;
    }
    bool full = s_depth > 0 && s_full[s_depth - 1];
    if (full) {
        lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_pill);
    }
}

static void make_pill(void)
{
    s_pill = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_pill);
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pill, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(s_pill, 72, 4);
    lv_obj_set_style_radius(s_pill, 2, 0);
    lv_obj_set_style_bg_color(s_pill, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_pill, LV_OPA_50, 0);
    lv_obj_align(s_pill, LV_ALIGN_BOTTOM_MID, 0, -4);
}

static void app_mgr_close_up(void);

static void home_poll_cb(lv_timer_t *t)
{
    lv_indev_t *indev = s_home.indev;
    if (!indev || !s_scr || lv_screen_active() != s_scr || s_tr.kind != TR_NONE ||
        lv_indev_get_state(indev) != LV_INDEV_STATE_PRESSED) {
        lv_timer_pause(t);
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int32_t dy = s_home.p0.y - p.y;
    int32_t dx = LV_ABS(p.x - s_home.p0.x);
    if (dy >= HOME_DY && dy > dx) {
        lv_timer_pause(t);
        lv_indev_wait_release(indev);   // không CLICKED / RELEASED cho object dưới ngón tay
        app_mgr_close_up();
    }
}

static void home_press(lv_indev_t *indev, lv_point_t p)
{
    if (!s_scr || lv_screen_active() != s_scr || s_tr.kind != TR_NONE || ctrlcenter_is_open() ||
        lv_display_get_rotation(NULL) != LV_DISPLAY_ROTATION_0) {
        return;
    }
    lv_obj_t *act = lv_indev_get_active_obj();
    int32_t zone = (act && lv_obj_has_flag(act, APP_MGR_NO_BACK_GESTURE)) ? HOME_ZONE_STRICT : HOME_ZONE;
    if (p.y < THEME_SCREEN_H - zone) {
        return;
    }
    s_home.indev = indev;
    s_home.p0 = p;
    if (!s_home.timer) {
        s_home.timer = lv_timer_create(home_poll_cb, 15, NULL);
    } else {
        lv_timer_resume(s_home.timer);
        lv_timer_reset(s_home.timer);
    }
}

static void hook_indevs(void)
{
    if (s_indev_hooked) {
        return;
    }
    s_indev_hooked = true;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(i, indev_event_cb, LV_EVENT_PRESSED, NULL);
            lv_indev_add_event_cb(i, indev_event_cb, LV_EVENT_GESTURE, NULL);
        }
    }
}

static void app_mgr_back(void)
{
    if (s_depth > 1) {
        app_mgr_pop_page();
    } else {
        app_mgr_close();
    }
}

// ---------- API ----------

void app_mgr_open(const app_desc_t *app)
{
    if (!app || s_scr) {
        return;   // đã có app mở (vd. chạm hai lần khi đang chạy hiệu ứng)
    }
    tr_finish();   // vd. đang trượt đóng app trước
    hook_indevs();

    s_app = app;
    s_scr = theme_create_screen();
    s_depth = 0;

    lv_obj_t *content;
    lv_obj_t *root = make_page(true, app->name, &content);
    s_pages[s_depth++] = root;
    make_pill();

    if (app->create) {
        app->create(content);
    }
    pill_sync();

    s_tr.buf = take_snapshot(s_scr);
    if (!s_tr.buf) {
        lv_screen_load(s_scr);
        return;
    }
    s_tr.kind = TR_OPEN;
    s_tr.scr = s_scr;
    // Con cua man dang hien (khong phai lv_layer_top): man duoi lv_layer_top luon bi ve lai toan bo moi
    // khung, con anh la con tren cung cua man thi phan man chinh bi che khong phai ve.
    start_slide(lv_screen_active(), THEME_SCREEN_W, 0, APP_ANIM_MS);
}

bool app_mgr_is_open(void)
{
    return s_scr != NULL;
}

void app_mgr_close(void)
{
    if (!s_scr) {
        return;
    }
    tr_finish();
    for (int i = s_depth - 1; i >= 0; i--) {   // vd. game ngang: xoay màn về dọc trước khi chụp
        void (*hook)(void) = s_on_pop[i];
        s_on_pop[i] = NULL;
        s_full[i] = false;
        if (hook) {
            hook();
        }
    }
    const app_desc_t *app = s_app;
    s_app = NULL;
    if (app && app->destroy) {
        app->destroy();
    }
    lv_obj_t *old = s_scr;
    if (s_pill) {
        lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);   // không lọt vào ảnh chụp
        s_pill = NULL;                                  // bị xoá cùng screen
    }
    s_tr.buf = take_snapshot(old);

    s_scr = NULL;
    for (int i = 0; i < APP_MGR_MAX_PAGES; i++) {
        s_pages[i] = NULL;
    }
    s_depth = 0;

    if (lv_screen_active() == old) {
        lv_screen_load(home_screen());
    }
    // Xoá trễ: có thể đang ở trong sự kiện của chính một object con của screen này.
    lv_obj_delete_async(old);

    if (s_tr.buf) {
        s_tr.kind = TR_CLOSE;
        bool up = s_slide_up;
        start_slide(lv_screen_active(), 0, up ? -THEME_SCREEN_H : THEME_SCREEN_W, APP_ANIM_MS);
    }
    s_slide_up = false;
}

static void app_mgr_close_up(void)
{
    s_slide_up = true;   // start_slide đọc và xoá cờ
    app_mgr_close();
}

static void push_start_async(void *arg)
{
    lv_obj_t *page = (lv_obj_t *)arg;
    if (!s_tr.pending_push || s_tr.page != page) {
        return;   // đã bị tr_finish() (đóng app / pop / push khác)
    }
    s_tr.pending_push = false;
    // Chụp khi trang đang hiện (ẩn thì không vẽ) — chưa có khung nào được vẽ ở giữa.
    lv_obj_remove_flag(page, LV_OBJ_FLAG_HIDDEN);
    s_tr.buf = take_snapshot(page);
    if (!s_tr.buf) {
        tr_finish();
        return;
    }
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    start_slide(s_scr, THEME_SCREEN_W, 0, PAGE_ANIM_MS);
}

lv_obj_t *app_mgr_push_page_ex(const char *title, void (*on_pop)(void))
{
    lv_obj_t *content = app_mgr_push_page(title);
    if (content) {
        s_on_pop[s_depth - 1] = on_pop;
    }
    return content;
}

lv_obj_t *app_mgr_push_fullscreen(void (*on_pop)(void))
{
    if (!s_scr || s_depth == 0 || s_depth >= APP_MGR_MAX_PAGES) {
        return NULL;
    }
    tr_finish();
    lv_obj_t *under = s_pages[s_depth - 1];
    lv_obj_t *page = lv_obj_create(s_scr);
    lv_obj_remove_style_all(page);
    lv_obj_set_pos(page, 0, 0);
    lv_obj_set_size(page, lv_display_get_horizontal_resolution(NULL), lv_display_get_vertical_resolution(NULL));
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(page, lv_color_white(), 0);
    lv_obj_add_flag(under, LV_OBJ_FLAG_HIDDEN);
    s_on_pop[s_depth] = on_pop;
    s_full[s_depth] = true;
    s_pages[s_depth++] = page;
    pill_sync();
    return page;
}

void app_mgr_back_page(void)
{
    app_mgr_back();
}

lv_obj_t *app_mgr_push_page(const char *title)
{
    if (!s_scr || s_depth == 0) {
        ESP_LOGW(TAG, "push_page: không có app đang mở");
        return NULL;
    }
    if (s_depth >= APP_MGR_MAX_PAGES) {
        ESP_LOGE(TAG, "push_page: vượt quá %d trang", APP_MGR_MAX_PAGES);
        return NULL;
    }
    tr_finish();

    lv_obj_t *under = s_pages[s_depth - 1];
    lv_obj_t *content;
    lv_obj_t *page = make_page(false, title, &content);
    s_pages[s_depth++] = page;
    pill_sync();

    // App điền nội dung sau khi hàm này trả về → chụp ở vòng timer kế tiếp.
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    s_tr.kind = TR_PUSH;
    s_tr.page = page;
    s_tr.under = under;
    s_tr.pending_push = true;
    if (lv_async_call(push_start_async, page) != LV_RESULT_OK) {
        tr_finish();
    }
    return content;
}

void app_mgr_pop_page(void)
{
    if (!s_scr || s_depth <= 1) {
        return;   // trang gốc: dùng app_mgr_close()
    }
    tr_finish();

    lv_obj_t *page = s_pages[--s_depth];
    s_pages[s_depth] = NULL;
    lv_obj_t *under = s_pages[s_depth - 1];
    void (*hook)(void) = s_on_pop[s_depth];
    bool full = s_full[s_depth];
    s_on_pop[s_depth] = NULL;
    s_full[s_depth] = false;
    if (hook) {
        hook();
    }
    pill_sync();
    if (full) {   // trang toàn màn: không hiệu ứng
        lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(page);
        lv_obj_remove_flag(under, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_x(under, 0, 0);
        return;
    }

    s_tr.buf = take_snapshot(page);
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(page);   // có thể đang ở trong sự kiện của object thuộc trang này
    lv_obj_remove_flag(under, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_x(under, 0, 0);

    if (s_tr.buf) {
        s_tr.kind = TR_POP;
        start_slide(s_scr, 0, THEME_SCREEN_W, PAGE_ANIM_MS);
    }
}
