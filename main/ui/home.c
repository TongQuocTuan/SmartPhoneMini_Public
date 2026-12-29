// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Màn hình chính phong cách Nothing OS:
//   Trang 0: Widget Hub (Clock Dot Widget + Weather Dot Widget + XiaoZhi AI Widget)
//   Trang 1: Lưới icon Pixel Dot (Clock, Weather, XiaoZhi, Settings, Torch)
//   Đáy màn: Chỉ báo trang chấm tròn + Dot Dock 4 nút chạm nhanh.
#include "ui/home.h"
#include "apps/apps.h"
#include "apps/weather.h"
#include "sys/settings.h"
#include "sys/timesync.h"
#include "sys/wifi_mgr.h"
#include "sys/xiaozhi.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/lockscreen.h"
#include "ui/theme.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define SCR_W      THEME_SCREEN_W
#define SCR_H      THEME_SCREEN_H
#define TV_Y       (THEME_STATUSBAR_H + 4)
#define DOCK_H     50
#define DOTS_H     10
#define TV_H       (SCR_H - TV_Y - DOCK_H - DOTS_H - 12)
#define PAGES_CNT  2

static lv_obj_t *s_scr;
static lv_obj_t *s_tv;
static lv_obj_t *s_pages[PAGES_CNT];
static lv_obj_t *s_dots[PAGES_CNT];
static int s_cur_page;
static lv_timer_t *s_timer;

// Widget refs (Trang 0)
static lv_obj_t *s_w_time;
static lv_obj_t *s_w_date;
static lv_obj_t *s_w_alarm;
static lv_obj_t *s_w_wicon;
static lv_obj_t *s_w_wtemp;
static lv_obj_t *s_w_wdesc;
static lv_obj_t *s_w_ai_dot;
static lv_obj_t *s_w_ai_st;
static uint32_t s_w_ver;

// Torch tile ref (Trang 1)
static lv_obj_t *s_torch_card;
static lv_obj_t *s_torch_icon;
static lv_obj_t *s_torch_lbl;

static void update_page_dots(void)
{
    for (int i = 0; i < PAGES_CNT; i++) {
        if (!s_dots[i]) continue;
        bool act = (i == s_cur_page);
        lv_obj_set_size(s_dots[i], act ? 14 : 5, 5);
        lv_obj_set_style_bg_color(s_dots[i], act ? theme_c_accent() : theme_c_border(), 0);
    }
}

static void tv_changed_cb(lv_event_t *e)
{
    (void)e;
    lv_obj_t *act = lv_tileview_get_tile_active(s_tv);
    for (int i = 0; i < PAGES_CNT; i++) {
        if (s_pages[i] == act) {
            s_cur_page = i;
            break;
        }
    }
    update_page_dots();
}

static void open_app_cb(lv_event_t *e)
{
    const app_desc_t *app = lv_event_get_user_data(e);
    if (app) app_mgr_open(app);
}

static void sync_torch_tile(void)
{
    if (!s_torch_card) return;
    bool on = torch_is_on();
    const dot_palette_t *p = theme_pal();
    lv_obj_set_style_bg_color(s_torch_card, lv_color_hex(on ? p->accent_hex : p->surface_hex), 0);
    lv_obj_set_style_border_color(s_torch_card, lv_color_hex(on ? p->accent_hex : p->border_hex), 0);
    dot_icon_set_inverted(s_torch_icon, on);
    lv_obj_set_style_text_color(s_torch_lbl, lv_color_hex(on ? p->on_accent_hex : p->ink_hex), 0);
}

static void torch_tile_cb(lv_event_t *e)
{
    (void)e;
    torch_set(!torch_is_on());
    sync_torch_tile();
}

static void sync_widgets(void)
{
    if (!s_scr || lv_screen_active() != s_scr || lockscreen_is_active()) return;

    // 1. Clock Widget
    char tb[16], db[40];
    if (timesync_is_valid()) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        kit_format_time(tb, sizeof(tb), &tm, false);
        i18n_date(db, sizeof(db), &tm, I18N_DATE_SHORT);
    } else {
        strcpy(tb, "--:--");
        strcpy(db, TR("No sync"));
    }
    if (strcmp(lv_label_get_text(s_w_time), tb) != 0) lv_label_set_text(s_w_time, tb);
    if (strcmp(lv_label_get_text(s_w_date), db) != 0) lv_label_set_text(s_w_date, db);

    // Next active alarm badge
    int cnt = alarm_count();
    char ab[24] = "";
    for (int i = 0; i < cnt; i++) {
        alarm_t a = alarm_get(i);
        if (a.enabled) {
            snprintf(ab, sizeof(ab), "● %02u:%02u", a.hour, a.min);
            break;
        }
    }
    if (!ab[0]) {
        char tz[12];
        timesync_format_tz(settings_get_tz_offset_min(), tz, sizeof(tz));
        snprintf(ab, sizeof(ab), "%s", tz);
    }
    if (strcmp(lv_label_get_text(s_w_alarm), ab) != 0) lv_label_set_text(s_w_alarm, ab);

    // 2. Weather Widget
    weather_refresh(30u * 60u * 1000u);
    weather_now_t w;
    if (weather_get_now(&w, NULL)) {
        uint32_t v = weather_version();
        if (v != s_w_ver) {
            s_w_ver = v;
            dot_icon_set_id(s_w_wicon, dot_icon_for_wmo(w.code));
            char wb[12];
            snprintf(wb, sizeof(wb), "%d°", w.temp);
            lv_label_set_text(s_w_wtemp, wb);
            lv_label_set_text(s_w_wdesc, TR(weather_text(w.code)));
        }
    }

    // 3. XiaoZhi Widget
    xz_state_t st = xz_get_state();
    bool wifi_ok = (wifi_mgr_get_state() == WIFI_MGR_CONNECTED);
    const char *st_txt = !wifi_ok ? "Offline"
                       : st == XZ_ST_LISTENING ? "Listening"
                       : st == XZ_ST_SPEAKING  ? "Speaking"
                       : st == XZ_ST_THINKING  ? "Thinking"
                       : "Ready";
    if (strcmp(lv_label_get_text(s_w_ai_st), TR(st_txt)) != 0) {
        lv_label_set_text(s_w_ai_st, st_txt);
    }
    lv_obj_set_style_bg_color(s_w_ai_dot, wifi_ok ? (st != XZ_ST_IDLE ? theme_c_accent() : theme_c_good())
                                                  : theme_c_muted(), 0);
    sync_torch_tile();
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    sync_widgets();
}

static void on_theme_change(void)
{
    update_page_dots();
    sync_torch_tile();
    sync_widgets();
}

static void build_widgets_page(lv_obj_t *pg)
{
    // --- 1. CLOCK WIDGET (full-width 216 x 96) ---
    lv_obj_t *clk = lv_obj_create(pg);
    lv_obj_remove_style_all(clk);
    theme_apply_button(clk);
    lv_obj_set_style_radius(clk, 12, 0);
    lv_obj_set_size(clk, 216, 96);
    lv_obj_set_pos(clk, 12, 6);
    lv_obj_set_style_pad_all(clk, 12, 0);
    lv_obj_remove_flag(clk, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(clk, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(clk, open_app_cb, LV_EVENT_CLICKED, (void *)&app_clock);

    // Top row inside clock widget: Date (left) + Alarm/TZ badge (right)
    s_w_date = lv_label_create(clk);
    lv_obj_set_style_text_font(s_w_date, &font_vi_12, 0);
    theme_apply_muted(s_w_date);
    lv_obj_align(s_w_date, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_w_date, "--");

    s_w_alarm = lv_label_create(clk);
    lv_obj_set_style_text_font(s_w_alarm, &font_vi_12, 0);
    theme_apply_accent_text(s_w_alarm);
    lv_obj_align(s_w_alarm, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_label_set_text(s_w_alarm, "UTC+7");

    s_w_time = lv_label_create(clk);
    lv_obj_set_style_text_font(s_w_time, &font_dot_48, 0);
    theme_apply_ink(s_w_time);
    lv_obj_align(s_w_time, LV_ALIGN_BOTTOM_LEFT, 0, 4);
    lv_label_set_text(s_w_time, "--:--");

    // --- 2. WEATHER WIDGET (left 104 x 114) ---
    lv_obj_t *wcard = lv_obj_create(pg);
    lv_obj_remove_style_all(wcard);
    theme_apply_button(wcard);
    lv_obj_set_style_radius(wcard, 12, 0);
    lv_obj_set_size(wcard, 104, 114);
    lv_obj_set_pos(wcard, 12, 110);
    lv_obj_set_style_pad_all(wcard, 10, 0);
    lv_obj_remove_flag(wcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(wcard, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(wcard, open_app_cb, LV_EVENT_CLICKED, (void *)&app_weather);

    lv_obj_t *wt = lv_label_create(wcard);
    lv_obj_set_style_text_font(wt, &font_vi_12, 0);
    theme_apply_muted(wt);
    lv_label_set_text(wt, "Weather");
    lv_obj_align(wt, LV_ALIGN_TOP_LEFT, 0, 0);

    s_w_wicon = dot_icon_create(wcard, DOT_ICON_PARTLY, 28);
    lv_obj_align(s_w_wicon, LV_ALIGN_TOP_RIGHT, 0, 14);

    s_w_wtemp = lv_label_create(wcard);
    lv_obj_set_style_text_font(s_w_wtemp, &font_dot_24, 0);
    theme_apply_ink(s_w_wtemp);
    lv_label_set_text(s_w_wtemp, "--°");
    lv_obj_align(s_w_wtemp, LV_ALIGN_BOTTOM_LEFT, 0, -16);

    s_w_wdesc = lv_label_create(wcard);
    lv_obj_set_style_text_font(s_w_wdesc, &font_vi_12, 0);
    theme_apply_muted(s_w_wdesc);
    lv_label_set_long_mode(s_w_wdesc, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(s_w_wdesc, 84);
    lv_label_set_text(s_w_wdesc, "Tap to sync");
    lv_obj_align(s_w_wdesc, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    // --- 3. XIAOZHI AI WIDGET (right 104 x 114) ---
    lv_obj_t *acard = lv_obj_create(pg);
    lv_obj_remove_style_all(acard);
    theme_apply_button(acard);
    lv_obj_set_style_radius(acard, 12, 0);
    lv_obj_set_size(acard, 104, 114);
    lv_obj_set_pos(acard, 124, 110);
    lv_obj_set_style_pad_all(acard, 10, 0);
    lv_obj_remove_flag(acard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(acard, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(acard, open_app_cb, LV_EVENT_CLICKED, (void *)&app_assistant);

    lv_obj_t *at = lv_label_create(acard);
    lv_obj_set_style_text_font(at, &font_vi_12, 0);
    theme_apply_muted(at);
    lv_label_set_text(at, "XiaoZhi");
    lv_obj_align(at, LV_ALIGN_TOP_LEFT, 0, 0);

    s_w_ai_dot = lv_obj_create(acard);
    lv_obj_remove_style_all(s_w_ai_dot);
    lv_obj_set_size(s_w_ai_dot, 7, 7);
    lv_obj_set_style_radius(s_w_ai_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_w_ai_dot, LV_OPA_COVER, 0);
    lv_obj_align(s_w_ai_dot, LV_ALIGN_TOP_RIGHT, 0, 3);

    lv_obj_t *ai_ic = dot_icon_create(acard, DOT_ICON_AI, 40);
    lv_obj_align(ai_ic, LV_ALIGN_CENTER, 0, 2);

    s_w_ai_st = lv_label_create(acard);
    lv_obj_set_style_text_font(s_w_ai_st, &font_vi_12, 0);
    theme_apply_ink(s_w_ai_st);
    lv_label_set_text(s_w_ai_st, "Ready");
    lv_obj_align(s_w_ai_st, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static lv_obj_t *make_grid_tile(lv_obj_t *pg, int col, int row, dot_icon_id_t icon_id,
                                const char *title, lv_event_cb_t cb, void *user,
                                lv_obj_t **icon_out, lv_obj_t **lbl_out)
{
    // 2 cột x 3 hàng: 104 x 68, gap 8
    int x = 12 + col * 112;
    int y = 6 + row * 74;
    lv_obj_t *c = lv_obj_create(pg);
    lv_obj_remove_style_all(c);
    theme_apply_button(c);
    lv_obj_set_style_radius(c, 12, 0);
    lv_obj_set_size(c, 104, 68);
    lv_obj_set_pos(c, x, y);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, user);

    lv_obj_t *ic = dot_icon_create(c, icon_id, 28);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *l = lv_label_create(c);
    lv_obj_set_style_text_font(l, &font_vi_12, 0);
    theme_apply_ink(l);
    lv_label_set_text(l, title);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -8);

    if (icon_out) *icon_out = ic;
    if (lbl_out)  *lbl_out = l;
    return c;
}

static void build_grid_page(lv_obj_t *pg)
{
    make_grid_tile(pg, 0, 0, DOT_ICON_CLOCK,    "Clock",     open_app_cb, (void *)&app_clock,     NULL, NULL);
    make_grid_tile(pg, 1, 0, DOT_ICON_WEATHER,  "Weather",   open_app_cb, (void *)&app_weather,   NULL, NULL);
    make_grid_tile(pg, 0, 1, DOT_ICON_AI,       "Assistant", open_app_cb, (void *)&app_assistant, NULL, NULL);
    make_grid_tile(pg, 1, 1, DOT_ICON_SETTINGS, "Settings",  open_app_cb, (void *)&app_settings,  NULL, NULL);
    s_torch_card = make_grid_tile(pg, 0, 2, DOT_ICON_TORCH, "Torch", torch_tile_cb, NULL,
                                  &s_torch_icon, &s_torch_lbl);

    // Ô thông tin thương hiệu DOT OS góc phải dưới (không clickable — thẩm mỹ TE/Nothing)
    lv_obj_t *badge = lv_obj_create(pg);
    lv_obj_remove_style_all(badge);
    theme_apply_card(badge);
    lv_obj_set_style_radius(badge, 12, 0);
    lv_obj_set_size(badge, 104, 68);
    lv_obj_set_pos(badge, 124, 6 + 2 * 74);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *brand = lv_label_create(badge);
    lv_obj_set_style_text_font(brand, &font_dot_16, 0);
    theme_apply_ink(brand);
    lv_label_set_text(brand, "DOT OS");
    lv_obj_align(brand, LV_ALIGN_CENTER, 0, -8);

    lv_obj_t *ver = lv_label_create(badge);
    lv_obj_set_style_text_font(ver, &font_vi_12, 0);
    theme_apply_accent_text(ver);
    lv_label_set_text(ver, "v1.0.0");
    lv_obj_align(ver, LV_ALIGN_CENTER, 0, 12);
}

static void build_dock(void)
{
    lv_obj_t *dock = lv_obj_create(s_scr);
    lv_obj_remove_style_all(dock);
    theme_apply_card(dock);
    lv_obj_set_style_radius(dock, 16, 0);
    lv_obj_set_size(dock, 216, DOCK_H);
    lv_obj_align(dock, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_set_flex_flow(dock, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(dock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    static const dot_icon_id_t k_dock_icons[4] = {
        DOT_ICON_CLOCK, DOT_ICON_WEATHER, DOT_ICON_AI, DOT_ICON_SETTINGS
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *btn = lv_obj_create(dock);
        lv_obj_remove_style_all(btn);
        lv_obj_set_size(btn, 42, 42);
        lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(btn, theme_c_surface_hi(), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn, open_app_cb, LV_EVENT_CLICKED, (void *)app_core[i]);

        lv_obj_t *ic = dot_icon_create(btn, k_dock_icons[i], 24);
        lv_obj_center(ic);
    }
}

void home_init(void)
{
    if (s_scr) return;

    s_scr = theme_create_screen();

    s_tv = lv_tileview_create(s_scr);
    lv_obj_remove_style_all(s_tv);
    lv_obj_set_pos(s_tv, 0, TV_Y);
    lv_obj_set_size(s_tv, SCR_W, TV_H);
    lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_tv, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_event_cb(s_tv, tv_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    for (int i = 0; i < PAGES_CNT; i++) {
        s_pages[i] = lv_tileview_add_tile(s_tv, (uint8_t)i, 0, LV_DIR_HOR);
        lv_obj_remove_style_all(s_pages[i]);
        lv_obj_remove_flag(s_pages[i], LV_OBJ_FLAG_SCROLLABLE);
    }

    build_widgets_page(s_pages[0]);
    build_grid_page(s_pages[1]);

    // Chấm chỉ báo trang
    lv_obj_t *dots_row = lv_obj_create(s_scr);
    lv_obj_remove_style_all(dots_row);
    lv_obj_set_size(dots_row, LV_SIZE_CONTENT, DOTS_H);
    lv_obj_set_flex_flow(dots_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dots_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dots_row, 6, 0);
    lv_obj_align(dots_row, LV_ALIGN_BOTTOM_MID, 0, -(DOCK_H + 12));
    for (int i = 0; i < PAGES_CNT; i++) {
        s_dots[i] = lv_obj_create(dots_row);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
    }
    update_page_dots();

    build_dock();
    theme_add_listener(on_theme_change);
    s_timer = lv_timer_create(timer_cb, 1000, NULL);
    sync_widgets();
}

lv_obj_t *home_screen(void)
{
    return s_scr;
}

void home_rebuild(void)
{
    sync_widgets();
}

int home_page_count(void)
{
    return PAGES_CNT;
}

void home_set_page(int page, bool animate)
{
    if (!s_tv || page < 0 || page >= PAGES_CNT) return;
    s_cur_page = page;
    lv_tileview_set_tile_by_index(s_tv, (uint32_t)page, 0, animate ? LV_ANIM_ON : LV_ANIM_OFF);
    update_page_dots();
}
