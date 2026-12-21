// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Màn hình chính.
// Bố cục (240x320): thanh trạng thái 0..20 (lớp top) | lưới 2 hàng tại y=30 (cao 186)
// | chấm chỉ trang y≈222 | dock kính 224x72 tại y=240.
// Icon: ô 56x56 bo 16, gradient dọc nhẹ của màu app (đục → rẻ), viền 1 px trắng mờ,
// ký hiệu trắng Montserrat 28, nhãn Montserrat 14 bên dưới (dock không có nhãn như iOS).
// Không có object nào được tạo trong timer; mọi thứ dựng một lần trong home_init().
#include "ui/home.h"
#include "ui/font_vi.h"

#include <string.h>

#include <stdint.h>
#include "apps/apps.h"
#include "ui/app_mgr.h"
#include "ui/kit.h"
#include "sys/j2me_reg.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#define COLS            3
#define ROWS            2
#define PER_PAGE        (COLS * ROWS)
#define CELL_W          80
#define ICON_SZ         56
#define ICON_RADIUS     16
#define ROW_PITCH       90
#define GRID_Y          30
#define GRID_H          186
#define GRID_TOP_PAD    6
#define DOTS_Y          222
#define DOCK_X          8
#define DOCK_Y          240
#define DOCK_W          224
#define DOCK_H          72
#define ENTER_ANIM_MS   320

static lv_obj_t *s_scr;
static lv_obj_t *s_grid;          // container (1 trang) hoặc tileview (nhiều trang); có thể NULL
static lv_obj_t *s_dock;
static lv_obj_t *s_dots[8];
static int s_page_count;
static int s_page_shown;
static lv_style_t s_style_icon_pressed;
static bool s_swallow_click;       // LONG_PRESSED đã xử lý → bỏ CLICKED theo sau
static lv_obj_t *s_confirm;        // hộp xác nhận gỡ game (lớp top) hoặc NULL
static uint32_t s_confirm_id;
#define MAX_PAGES  ((int)(sizeof(s_dots) / sizeof(s_dots[0])))

static lv_obj_t *plain_obj(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void icon_clicked_cb(lv_event_t *e)
{
    if (s_swallow_click) {
        s_swallow_click = false;
        return;
    }
    const app_desc_t *app = (const app_desc_t *)lv_event_get_user_data(e);
    if (app) {
        app_mgr_open(app);
    }
}

static void icon_pressed_cb(lv_event_t *e)
{
    (void)e;
    s_swallow_click = false;
}

static void confirm_close(void)
{
    if (s_confirm) {
        lv_obj_delete_async(s_confirm);
        s_confirm = NULL;
    }
}

static void confirm_cancel_cb(lv_event_t *e)
{
    (void)e;
    confirm_close();
}

static void confirm_ok_cb(lv_event_t *e)
{
    (void)e;
    uint32_t id = s_confirm_id;
    confirm_close();
    j2me_reg_uninstall(id);   // gọi home_rebuild qua listener
}

static void show_uninstall_confirm(const j2me_game_t *g)
{
    if (s_confirm) {
        return;
    }
    s_confirm_id = g->id;
    s_confirm = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_confirm);
    lv_obj_set_size(s_confirm, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_style_bg_color(s_confirm, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_confirm, 140, 0);
    lv_obj_remove_flag(s_confirm, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_confirm, LV_OBJ_FLAG_CLICKABLE);   // chặn chạm xuyên xuống home

    lv_obj_t *card = kit_card(s_confirm);
    lv_obj_set_width(card, 208);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_center(card);

    lv_obj_t *t = lv_label_create(card);
    lv_obj_set_width(t, LV_PCT(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_label_set_text_fmt(t, "Uninstall %s?", g->name);
    lv_obj_set_style_text_font(t, &font_vi_14, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *b1 = kit_button(row, "Cancel", lv_color_black());
    lv_obj_set_width(b1, 84);
    lv_obj_add_event_cb(b1, confirm_cancel_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b2 = kit_button(row, "Uninstall", THEME_RED);
    lv_obj_set_width(b2, 84);
    lv_obj_add_event_cb(b2, confirm_ok_cb, LV_EVENT_CLICKED, NULL);
}

static void icon_long_pressed_cb(lv_event_t *e)
{
    const app_desc_t *app = (const app_desc_t *)lv_event_get_user_data(e);
    if (!app || !app->user) {
        return;
    }
    s_swallow_click = true;
    show_uninstall_confirm((const j2me_game_t *)app->user);
}

// Ô icon tâm ngang cx, đỉnh y; with_label: thêm tên bên dưới
static void create_icon(lv_obj_t *parent, const app_desc_t *app, int32_t cx, int32_t y, bool with_label)
{
    lv_obj_t *tile = lv_obj_create(parent);
    lv_obj_remove_style_all(tile);
    lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(tile, ICON_SZ, ICON_SZ);
    lv_obj_set_pos(tile, cx - ICON_SZ / 2, y);
    lv_obj_set_style_radius(tile, ICON_RADIUS, 0);
    lv_obj_set_style_bg_color(tile, lv_color_lighten(app->color, 70), 0);
    lv_obj_set_style_bg_grad_color(tile, app->color, 0);
    lv_obj_set_style_bg_grad_dir(tile, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(tile, lv_color_white(), 0);
    lv_obj_set_style_border_width(tile, 1, 0);
    lv_obj_set_style_border_opa(tile, 70, 0);
    lv_obj_add_style(tile, &s_style_icon_pressed, LV_STATE_PRESSED);
    lv_obj_add_event_cb(tile, icon_clicked_cb, LV_EVENT_CLICKED, (void *)app);
    lv_obj_add_event_cb(tile, icon_pressed_cb, LV_EVENT_PRESSED, NULL);
    if (app->user) {
        lv_obj_add_event_cb(tile, icon_long_pressed_cb, LV_EVENT_LONG_PRESSED, (void *)app);
    }

    if (app->icon_img) {
        lv_obj_set_style_border_width(tile, 0, 0);
        lv_obj_set_style_clip_corner(tile, true, 0);
        lv_obj_t *im = lv_image_create(tile);
        lv_image_set_src(im, app->icon_img);
        lv_obj_set_pos(im, 0, 0);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t *glyph = app->icon_img ? NULL : lv_label_create(tile);
    if (glyph) {
    lv_label_set_text(glyph, app->icon ? app->icon : "?");
    // Icon chữ ASCII dài (vd. "2048") không vừa ô với font 28
    const char *ic = app->icon ? app->icon : "";
    bool long_text = (unsigned char)ic[0] < 0x80 && strlen(ic) >= 3;
    lv_obj_set_style_text_font(glyph, long_text ? &font_vi_20 : &font_vi_28, 0);
    lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
    lv_obj_center(glyph);
    }

    if (with_label) {
        lv_obj_t *name = lv_label_create(parent);
        lv_label_set_text(name, app->name ? app->name : "");
        lv_obj_set_width(name, CELL_W);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(name, &font_vi_14, 0);
        lv_obj_set_style_text_color(name, lv_color_white(), 0);
        lv_obj_set_pos(name, cx - CELL_W / 2, y + ICON_SZ + 4);
    }
}

static int item_count(void)
{
    int n = app_grid_count + j2me_reg_count();
    return n > MAX_PAGES * PER_PAGE ? MAX_PAGES * PER_PAGE : n;
}

static const app_desc_t *item_at(int i)
{
    if (i < app_grid_count) {
        return app_grid[i];
    }
    const j2me_game_t *g = j2me_reg_get(i - app_grid_count);
    return g ? j2me_app_for(g) : NULL;
}

static void fill_page(lv_obj_t *page, int first)
{
    int total = item_count();
    for (int i = 0; i < PER_PAGE && first + i < total; i++) {
        const app_desc_t *app = item_at(first + i);
        if (!app) {
            continue;
        }
        int col = i % COLS;
        int row = i / COLS;
        create_icon(page, app, CELL_W / 2 + col * CELL_W, GRID_TOP_PAD + row * ROW_PITCH, true);
    }
}

static void set_dot(int idx)
{
    if (idx == s_page_shown || idx < 0 || idx >= s_page_count) {
        return;
    }
    if (s_page_shown >= 0) {
        lv_obj_set_style_bg_opa(s_dots[s_page_shown], 100, 0);
    }
    lv_obj_set_style_bg_opa(s_dots[idx], LV_OPA_COVER, 0);
    s_page_shown = idx;
}

static void tileview_changed_cb(lv_event_t *e)
{
    lv_obj_t *tv = lv_event_get_current_target(e);
    lv_obj_t *tile = lv_tileview_get_tile_active(tv);
    if (tile) {
        set_dot((int)lv_obj_get_index(tile));
    }
}

static void build_grid(void)
{
    s_page_count = 0;
    s_page_shown = -1;
    int total = item_count();
    if (total <= 0) {
        s_grid = NULL;   // chỉ có dock
        return;
    }
    s_page_count = (total + PER_PAGE - 1) / PER_PAGE;

    if (s_page_count == 1) {
        s_grid = plain_obj(s_scr);
        lv_obj_set_size(s_grid, THEME_SCREEN_W, GRID_H);
        lv_obj_set_pos(s_grid, 0, GRID_Y);
        fill_page(s_grid, 0);
        return;
    }

    // Nhiều trang: tileview vuốt ngang có snap
    s_grid = lv_tileview_create(s_scr);
    lv_obj_set_size(s_grid, THEME_SCREEN_W, GRID_H);
    lv_obj_set_pos(s_grid, 0, GRID_Y);
    lv_obj_set_style_bg_opa(s_grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_grid, 0, 0);
    lv_obj_set_style_pad_all(s_grid, 0, 0);
    lv_obj_set_scrollbar_mode(s_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_grid, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_event_cb(s_grid, tileview_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    for (int p = 0; p < s_page_count; p++) {
        lv_dir_t dir = LV_DIR_NONE;
        if (p > 0) dir |= LV_DIR_LEFT;
        if (p < s_page_count - 1) dir |= LV_DIR_RIGHT;
        lv_obj_t *tile = lv_tileview_add_tile(s_grid, (uint8_t)p, 0, dir);
        lv_obj_set_style_bg_opa(tile, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_all(tile, 0, 0);
        lv_obj_set_scrollbar_mode(tile, LV_SCROLLBAR_MODE_OFF);
        lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
        fill_page(tile, p * PER_PAGE);
    }

    // Chấm chỉ trang (6x6, cách 6 px)
    const int dot = 6, gap = 6;
    int total_w = s_page_count * dot + (s_page_count - 1) * gap;
    int x0 = (THEME_SCREEN_W - total_w) / 2;
    for (int p = 0; p < s_page_count; p++) {
        lv_obj_t *d = plain_obj(s_scr);
        lv_obj_set_size(d, dot, dot);
        lv_obj_set_pos(d, x0 + p * (dot + gap), DOTS_Y);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(d, 100, 0);
        s_dots[p] = d;
    }
    set_dot(0);
}

static void build_dock(void)
{
    s_dock = plain_obj(s_scr);
    theme_apply_glass(s_dock);
    lv_obj_set_style_radius(s_dock, 24, 0);
    lv_obj_set_size(s_dock, DOCK_W, DOCK_H);
    lv_obj_set_pos(s_dock, DOCK_X, DOCK_Y);

    // 3 icon cách đều: khoảng trống = (224 - 3*56) / 4 = 14
    const int32_t gap = (DOCK_W - 3 * ICON_SZ) / 4;
    const int32_t top = (DOCK_H - ICON_SZ) / 2;
    for (int i = 0; i < 3; i++) {
        if (!app_dock[i]) {
            continue;
        }
        int32_t cx = gap + ICON_SZ / 2 + i * (ICON_SZ + gap);
        // Toạ độ con tính trong vùng nội dung của dock (dock không có padding;
        // viền 1 px bù bằng -1 để icon cân giữa tuyệt đối)
        create_icon(s_dock, app_dock[i], cx - 1, top - 1, false);
    }
}

// ---- Hiệu ứng vào (sau khi mở khoá): lưới + dock "nổi lên" bằng translate_y ----
static void anim_translate_y_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
}

static void start_rise(lv_obj_t *obj, int32_t from, uint32_t delay)
{
    if (!obj) {
        return;
    }
    lv_anim_delete(obj, anim_translate_y_cb);
    lv_obj_set_style_translate_y(obj, from, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_translate_y_cb);
    lv_anim_set_values(&a, from, 0);
    lv_anim_set_duration(&a, ENTER_ANIM_MS);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void screen_load_cb(lv_event_t *e)
{
    (void)e;
    if (lockscreen_is_active()) {   // đang nạp từ màn khoá → hiệu ứng mở khoá
        start_rise(s_grid, 40, 0);
        start_rise(s_dock, 40, 40);
    }
}

int home_page_count(void)
{
    return s_page_count;
}

void home_rebuild(void)
{
    if (!s_scr) {
        return;
    }
    int keep = s_page_shown < 0 ? 0 : s_page_shown;
    if (s_grid) {
        lv_obj_delete(s_grid);
        s_grid = NULL;
    }
    for (int p = 0; p < MAX_PAGES; p++) {
        if (s_dots[p]) {
            lv_obj_delete(s_dots[p]);
            s_dots[p] = NULL;
        }
    }
    s_swallow_click = false;
    build_grid();
    if (s_page_count > 1 && keep > 0 && keep < s_page_count) {
        home_set_page(keep, false);
        set_dot(keep);
    }
}

void home_init(void)
{
    if (s_scr) {
        return;
    }
    lv_style_init(&s_style_icon_pressed);
    lv_style_set_bg_opa(&s_style_icon_pressed, 150);       // ô icon mờ đi khi bấm (như iOS)
    lv_style_set_border_opa(&s_style_icon_pressed, 160);

    s_scr = theme_create_screen();
    lv_obj_add_event_cb(s_scr, screen_load_cb, LV_EVENT_SCREEN_LOAD_START, NULL);
    build_grid();
    build_dock();
}

lv_obj_t *home_screen(void)
{
    return s_scr;
}

void home_set_page(int page, bool animate)
{
    if (s_page_count > 1 && s_grid && page >= 0 && page < s_page_count) {
        lv_tileview_set_tile_by_index(s_grid, (uint32_t)page, 0, animate ? LV_ANIM_ON : LV_ANIM_OFF);
    }
}
