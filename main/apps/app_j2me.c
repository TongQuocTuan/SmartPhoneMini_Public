// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Bo chay game J2ME da cai: trang toan man doc 240x320 - vung game o tren (thu/phong giu ti le,
// nen den; cham vao = con tro cua game), ban phim ao o duoi (2 phim mem, Exit, D-pad + Fire, 0-9, *, #; giu phim duoc).
// Game cam ung (manifest, hoac lop co pointerPressed that): toan man 1:1, an ban phim; game man
// ngang (manifest 320x240) thi xoay man hinh ngang. Ca hai bo cuc co nut X va nut ban phim o goc
// tren phai: nut ban phim doi toan man <-> ban phim ngay khi dang choi, nho cho game nay.
// May ao chay trong task rieng (sys/j2me_vm). Thoat: Exit, BOOT, vuot mep trai, game tu ket thuc,
// bao thuc reo, rut the -> dung VM, ve home. Loi -> "This game can't run" + nut Home.
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <ctype.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sys/j2me_keys.h"
#include "sys/j2me_vm.h"
#include "sys/sdcard.h"
#include "ui/alerts.h"
#include "ui/app_mgr.h"
#include "ui/ctrlcenter.h"
#include "ui/kit.h"
#include "ui/notify.h"
#include "ui/theme.h"

static const char *TAG = "app_j2me";

#define KEYPAD_H   116
#define GAME_AREA_H (THEME_SCREEN_H - KEYPAD_H)   // 204
#define ROW_H      29
#define KEY_EXIT   0x100
#define TICK_MS    33
#define START_WAIT_MS 6000                          // cho VM truoc giai phong xong

typedef enum { ST_IDLE, ST_WAIT_PREV, ST_RUNNING, ST_ERROR, ST_CLOSING } run_state_t;

typedef struct {
    run_state_t state;
    const j2me_game_t *game;
    char jar_path[160];
    uint32_t game_id;
    bool on_sd;
    uint32_t wait_ms;
    lv_obj_t *page;
    lv_obj_t *canvas;
    lv_obj_t *status;          // "Loading..." tren vung game
    lv_obj_t *keypad;
    lv_obj_t *area;            // vung game (cham = con tro)
    lv_obj_t *xbtn, *kbtn;     // nut X / ban phim (bo cuc toan man)
    lv_timer_t *tick;
    bool layout_done;          // da ap bo cuc VM chon (j2me_vm_layout)
    bool land;                 // dang xoay man ngang
    bool canvas_sized;
    int16_t ptr_x, ptr_y;      // toa do game cua lan cham gan nhat
    int16_t frame_w, frame_h;  // kich thuoc khung dang hien
    // Nhap chu goc: game focus TextBox/TextField -> o nhap + ban phim ao (ca ban phim may tinh)
    lv_obj_t *ime_panel, *ime_ta, *ime_kb, *ime_btn;
    uint32_t ime_gen, ime_session, ime_seq;
    bool ime_dismissed;        // nguoi dung bam OK/an: chi hien nut mo lai cho toi o nhap khac
    bool ime_setting;          // dang dat chu tu VM: khong gui nguoc
} runner_t;

static EXT_RAM_BSS_ATTR runner_t s_run;
static EXT_RAM_BSS_ATTR app_desc_t s_desc[J2ME_MAX_GAMES];
static EXT_RAM_BSS_ATTR char s_glyph[J2ME_MAX_GAMES][2];

typedef struct {
    int16_t code;
    const char *label;
    uint8_t x, y, w;    // o luoi: x px, hang y (0..3), rong px
} key_def_t;

// Trai (132 px): hang 0 = LSK / Exit / RSK, hang 1..3 = D-pad. Phai (108 px): luoi 3x4 so.
static const key_def_t k_keys[] = {
    {J2ME_KEY_LSK, "LSK", 0, 0, 44},
    {KEY_EXIT, LV_SYMBOL_CLOSE, 44, 0, 44},
    {J2ME_KEY_RSK, "RSK", 88, 0, 44},
    {J2ME_KEY_UP, LV_SYMBOL_UP, 44, 1, 44},
    {J2ME_KEY_LEFT, LV_SYMBOL_LEFT, 0, 2, 44},
    {J2ME_KEY_FIRE, "OK", 44, 2, 44},
    {J2ME_KEY_RIGHT, LV_SYMBOL_RIGHT, 88, 2, 44},
    {J2ME_KEY_DOWN, LV_SYMBOL_DOWN, 44, 3, 44},
    {'1', "1", 132, 0, 36}, {'2', "2", 168, 0, 36}, {'3', "3", 204, 0, 36},
    {'4', "4", 132, 1, 36}, {'5', "5", 168, 1, 36}, {'6', "6", 204, 1, 36},
    {'7', "7", 132, 2, 36}, {'8', "8", 168, 2, 36}, {'9', "9", 204, 2, 36},
    {'*', "*", 132, 3, 36}, {'0', "0", 168, 3, 36}, {'#', "#", 204, 3, 36},
};

// ---------------------------------------------------------------- dong / dung

static void hide_overlays(bool hide)
{
    // Lop top = thanh trang thai + Control Center (giong game ngang trong game_host).
    if (hide) {
        lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(lv_layer_top(), LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_land(bool on)
{
    if (s_run.land == on) {
        return;
    }
    s_run.land = on;
    lv_display_set_rotation(NULL, on ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
}

static void close_app_async(void *arg)
{
    (void)arg;
    app_mgr_close();   // khong co app mo -> khong lam gi
}

// on_pop cua trang toan man: goi khi trang bi pop (vuot mep trai) hoac app dong (BOOT, Exit...).
static void runner_on_pop(void)
{
    if (s_run.tick) {
        lv_timer_delete(s_run.tick);
        s_run.tick = NULL;
    }
    j2me_keys_release_all();
    j2me_vm_stop();
    j2me_vm_detach();   // canvas sap bi xoa: VM tu giai phong bo dem khi xong
    set_land(false);
    s_run.canvas = NULL;
    s_run.status = NULL;
    s_run.keypad = NULL;
    s_run.area = NULL;
    s_run.xbtn = s_run.kbtn = NULL;
    s_run.ime_panel = s_run.ime_ta = s_run.ime_kb = s_run.ime_btn = NULL;   // xoa cung trang
    s_run.ime_session = 0;
    s_run.page = NULL;
    bool was_closing = s_run.state == ST_CLOSING;
    s_run.state = ST_IDLE;
    hide_overlays(false);
    if (!was_closing) {
        // Vuot mep trai chi pop trang nay: ve thang home thay vi trang thong tin.
        lv_async_call(close_app_async, NULL);
    }
}

// ---------------------------------------------------------------- nhap chu (TextBox / TextField)

static void ime_close(void)
{
    if (s_run.ime_panel) {
        lv_obj_delete_async(s_run.ime_panel);   // co the dang trong su kien cua con no
        s_run.ime_panel = s_run.ime_ta = s_run.ime_kb = NULL;
    }
}

static void ime_show_btn(bool on)
{
    if (s_run.ime_btn) {
        if (on) {
            lv_obj_remove_flag(s_run.ime_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_run.ime_btn);
        } else {
            lv_obj_add_flag(s_run.ime_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void ime_ta_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        if (!s_run.ime_setting && s_run.ime_ta) {
            s_run.ime_seq = j2me_vm_ime_submit(s_run.ime_session, lv_textarea_get_text(s_run.ime_ta));
        }
    } else if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        s_run.ime_dismissed = true;
        ime_close();
        ime_show_btn(true);
    }
}

static void ime_open(const j2me_ime_t *im);

static void ime_btn_cb(lv_event_t *e)
{
    (void)e;
    j2me_ime_t *im = heap_caps_malloc(sizeof(*im), MALLOC_CAP_SPIRAM);
    if (!im) {
        return;
    }
    j2me_vm_ime_get(im);
    if (im->active) {
        s_run.ime_dismissed = false;
        ime_open(im);
    }
    heap_caps_free(im);
}

static void ime_set_text(const char *txt)
{
    s_run.ime_setting = true;
    lv_textarea_set_text(s_run.ime_ta, txt);
    s_run.ime_setting = false;
}

static void ime_open(const j2me_ime_t *im)
{
    ime_show_btn(false);
    if (s_run.ime_panel || !s_run.page) {
        return;
    }
    int32_t w = lv_display_get_horizontal_resolution(NULL);
    int32_t h = lv_display_get_vertical_resolution(NULL);
    int32_t kb_h = h >= 300 ? 150 : 116;
    int32_t ta_h = im->multiline && h >= 300 ? 58 : 36;
    lv_obj_t *p = lv_obj_create(s_run.page);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, w, kb_h + ta_h + 8);
    lv_obj_align(p, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    s_run.ime_panel = p;

    lv_obj_t *ta = lv_textarea_create(p);
    lv_obj_set_size(ta, w - 8, ta_h);
    lv_obj_set_pos(ta, 4, 4);
    lv_textarea_set_one_line(ta, !im->multiline);
    lv_obj_set_style_text_font(ta, &font_vi_14, 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_border_color(ta, THEME_ACCENT, 0);
    lv_obj_set_style_radius(ta, 8, 0);
    lv_obj_add_flag(ta, APP_MGR_NO_BACK_GESTURE);
    uint32_t kind = im->constraints & 0xFFFFu;
    bool numeric = kind == 2 || kind == 3 || kind == 5;
    if (kind == 2) {
        lv_textarea_set_accepted_chars(ta, "0123456789-");
    } else if (kind == 5) {
        lv_textarea_set_accepted_chars(ta, "0123456789.-");
    } else if (kind == 3) {
        lv_textarea_set_accepted_chars(ta, "0123456789+*#pw");
    }
    lv_textarea_set_password_mode(ta, (im->constraints & 0x10000u) != 0);
    if (im->max_len > 0 && im->max_len < J2ME_IME_TEXT) {
        lv_textarea_set_max_length(ta, (uint32_t)im->max_len);
    }
    lv_textarea_set_placeholder_text(ta, "Type here");
    s_run.ime_ta = ta;
    ime_set_text(im->text);
    lv_obj_add_state(ta, LV_STATE_FOCUSED);
    lv_obj_add_event_cb(ta, ime_ta_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(ta, ime_ta_cb, LV_EVENT_READY, NULL);

    lv_obj_t *kb = lv_keyboard_create(p);
    lv_obj_set_size(kb, w, kb_h);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_popovers(kb, true);
    lv_keyboard_set_textarea(kb, ta);
    kit_style_keyboard(kb);   // gom ca bo go VI/EN (Telex); o so: accepted_chars -> go thuong
    lv_keyboard_set_mode(kb, numeric ? LV_KEYBOARD_MODE_NUMBER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_add_flag(kb, APP_MGR_NO_BACK_GESTURE);
    lv_obj_add_event_cb(kb, ime_ta_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, ime_ta_cb, LV_EVENT_CANCEL, NULL);
    s_run.ime_kb = kb;
}

// Goi moi tick: dong bo voi o nhap cua game.
static void ime_sync(void)
{
    j2me_ime_t *im = heap_caps_malloc(sizeof(*im), MALLOC_CAP_SPIRAM);
    if (!im) {
        return;
    }
    uint32_t gen = j2me_vm_ime_get(im);
    if (gen != s_run.ime_gen) {
        s_run.ime_gen = gen;
        if (!im->active) {
            ime_close();
            ime_show_btn(false);
            s_run.ime_session = 0;
        } else if (im->session != s_run.ime_session) {
            ime_close();   // o nhap khac (hoac rang buoc doi): dung lai bang ban phim moi
            s_run.ime_session = im->session;
            s_run.ime_seq = 0;
            s_run.ime_dismissed = false;
            ESP_LOGI(TAG, "text input: %s, constraints 0x%lx, max %d", im->multiline ? "TextBox" : "TextField",
                     (unsigned long)im->constraints, im->max_len);
            ime_open(im);
        } else if (s_run.ime_ta && im->sequence >= s_run.ime_seq &&
                   strcmp(im->text, lv_textarea_get_text(s_run.ime_ta)) != 0) {
            ime_set_text(im->text);   // VM da nhan het lan sua cua ta ma khac: game doi / tu choi
        } else if (!s_run.ime_ta && !s_run.ime_dismissed) {
            ime_open(im);
        }
    }
    heap_caps_free(im);
}


static void go_home(void)
{
    s_run.state = ST_CLOSING;
    app_mgr_close();   // -> runner_on_pop
}

// ---------------------------------------------------------------- man loi

static void home_btn_cb(lv_event_t *e)
{
    (void)e;
    go_home();
}

static void show_error(const char *msg)
{
    s_run.state = ST_ERROR;
    if (s_run.tick) {
        lv_timer_delete(s_run.tick);
        s_run.tick = NULL;
    }
    j2me_vm_detach();
    lv_obj_t *page = s_run.page;
    if (!page) {
        return;
    }
    lv_obj_clean(page);
    if (s_run.land) {
        set_land(false);
        lv_obj_set_size(page, THEME_SCREEN_W, THEME_SCREEN_H);
    }
    s_run.canvas = NULL;
    s_run.status = NULL;
    s_run.keypad = NULL;
    s_run.area = NULL;
    s_run.xbtn = s_run.kbtn = NULL;
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(page, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(page, 16, 0);
    lv_obj_set_style_pad_row(page, 12, 0);

    lv_obj_t *ic = lv_label_create(page);
    lv_label_set_text(ic, LV_SYMBOL_WARNING);
    lv_obj_set_style_text_font(ic, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(ic, THEME_ORANGE, 0);

    lv_obj_t *t = lv_label_create(page);
    lv_label_set_text(t, "This game can't run");
    lv_obj_set_style_text_font(t, &font_vi_20, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);

    lv_obj_t *m = lv_label_create(page);
    lv_obj_set_width(m, LV_PCT(100));
    lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(m, &font_vi_14, 0);
    lv_obj_set_style_text_color(m, lv_color_hex(0xC0C0C8), 0);
    lv_label_set_text(m, (msg && msg[0]) ? msg : "Unknown error");

    lv_obj_t *b = kit_button(page, LV_SYMBOL_HOME " Home", THEME_ACCENT);
    lv_obj_add_event_cb(b, home_btn_cb, LV_EVENT_CLICKED, NULL);
    hide_overlays(false);
}

// ---------------------------------------------------------------- bo cuc toan man

static void close_btn_cb(lv_event_t *e)
{
    (void)e;
    go_home();
}

static void build_keypad(lv_obj_t *page);

// Nut tron 30 px goc tren phai (tao sau vung game -> nam tren).
static lv_obj_t *round_btn(const char *sym, int x_ofs, lv_color_t pressed, lv_event_cb_t cb)
{
    lv_obj_t *x = lv_obj_create(s_run.page);
    lv_obj_remove_style_all(x);
    lv_obj_set_size(x, 30, 30);
    lv_obj_align(x, LV_ALIGN_TOP_RIGHT, x_ofs, 3);
    lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(x, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(x, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(x, pressed, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(x, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(x, 3);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_remove_flag(x, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_add_event_cb(x, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(x);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_font(l, &font_vi_14, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return x;
}

// Khung dang hien sap khong con hop le (doi bo cuc co the cap lai bo dem): an canvas toi khung sau.
static void canvas_reset(void)
{
    if (s_run.canvas) {
        lv_obj_add_flag(s_run.canvas, LV_OBJ_FLAG_HIDDEN);
    }
    s_run.canvas_sized = false;
    s_run.frame_w = s_run.frame_h = 0;   // khung sau: dat lai kich thuoc + can giua canvas
}

// Vung game ca man hinh (xoay ngang neu game ngang), bo ban phim.
static void ui_full(bool land)
{
    if (s_run.keypad) {
        lv_obj_delete(s_run.keypad);
        s_run.keypad = NULL;
    }
    set_land(land);
    int32_t w = lv_display_get_horizontal_resolution(NULL);
    int32_t h = lv_display_get_vertical_resolution(NULL);
    lv_obj_set_size(s_run.page, w, h);
    lv_obj_set_size(s_run.area, w, h);
    if (s_run.status) {
        lv_obj_set_width(s_run.status, w - 20);
        lv_obj_center(s_run.status);
    }
}

// Vung game tren, ban phim ao duoi.
static void ui_keypad(void)
{
    set_land(false);
    lv_obj_set_size(s_run.page, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_size(s_run.area, THEME_SCREEN_W, GAME_AREA_H);
    lv_obj_set_pos(s_run.area, 0, 0);
    if (s_run.status) {
        lv_obj_set_width(s_run.status, THEME_SCREEN_W - 20);
        lv_obj_center(s_run.status);
    }
    if (!s_run.keypad) {
        build_keypad(s_run.page);
    }
}

// Nut ban phim (ca hai bo cuc, cung cho): toan man <-> ban phim ngay khi dang choi; VM nho lua chon
// cho game nay.
static void keypad_btn_cb(lv_event_t *e)
{
    (void)e;
    if (!s_run.page || !s_run.area || s_run.state != ST_RUNNING || !s_run.layout_done) {
        return;
    }
    bool to_full = s_run.keypad != NULL;
    bool land = false;
    canvas_reset();
    ime_close();          // dung lai o tick sau theo kich thuoc man moi
    s_run.ime_gen = 0;
    if (!j2me_vm_set_full(to_full, &land)) {
        notify_post(LV_SYMBOL_WARNING, "Not enough memory for full screen");
        return;   // khung ke tiep hien lai canvas o bo cuc cu
    }
    if (to_full) {
        ui_full(land);
    } else {
        ui_keypad();
    }
    if (s_run.xbtn) {
        lv_obj_move_foreground(s_run.xbtn);
    }
    if (s_run.kbtn) {
        lv_obj_move_foreground(s_run.kbtn);
    }
    ESP_LOGI(TAG, "switched to the %s layout", to_full ? "full-screen" : "keypad");
}


// Bo cuc VM chon (game cam ung: toan man). Ca hai bo cuc co nut X va nut ban phim o goc tren phai.
static void apply_layout(void)
{
    bool full, land;
    if (s_run.layout_done || !s_run.page || !s_run.area || !j2me_vm_layout(&full, &land)) {
        return;
    }
    s_run.layout_done = true;
    if (full) {
        ui_full(land);
    }
    s_run.xbtn = round_btn(LV_SYMBOL_CLOSE, -3, THEME_RED, close_btn_cb);
    s_run.kbtn = round_btn(LV_SYMBOL_KEYBOARD, -39, THEME_ACCENT, keypad_btn_cb);
    // Mo lai ban phim go chu (khi da an bang OK); chi hien khi game dang co o nhap
    s_run.ime_btn = round_btn(LV_SYMBOL_EDIT, -75, THEME_GREEN, ime_btn_cb);
    lv_obj_add_flag(s_run.ime_btn, LV_OBJ_FLAG_HIDDEN);
}

// ---------------------------------------------------------------- vong kiem tra (LVGL)

volatile uint32_t g_j2me_ui_frames;   // khung UI da lay ra hien (dev: so voi khung VM)

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (alerts_ringing()) {
        ESP_LOGI(TAG, "alarm: stopping the game");
        go_home();   // lop phu bao thuc hien tren home
        return;
    }
    if (s_run.on_sd && !sdcard_present() && s_run.state != ST_ERROR) {
        ESP_LOGW(TAG, "SD card removed: stopping the game");
        notify_post(LV_SYMBOL_SD_CARD, "SD card removed: game stopped");
        go_home();
        return;
    }
    if (s_run.state == ST_WAIT_PREV) {
        s_run.wait_ms += TICK_MS;
        if (!j2me_vm_busy()) {
            esp_err_t err = j2me_vm_start(s_run.jar_path, s_run.game_id, THEME_SCREEN_W, GAME_AREA_H);
            if (err != ESP_OK) {
                show_error("Cannot start the game (out of memory)");
                return;
            }
            s_run.state = ST_RUNNING;
        } else if (s_run.wait_ms > START_WAIT_MS) {
            show_error("The previous game is still closing. Try again.");
        }
        return;
    }
    if (s_run.state != ST_RUNNING) {
        return;
    }
    lv_display_trigger_activity(NULL);   // khong tu khoa man trong luc choi
    apply_layout();
    ime_sync();

    const uint16_t *px;
    int w, h;
    if (s_run.canvas && j2me_vm_frame(&px, &w, &h)) {
        g_j2me_ui_frames++;
        lv_canvas_set_buffer(s_run.canvas, (void *)px, w, h, LV_COLOR_FORMAT_RGB565);
        if (w != s_run.frame_w || h != s_run.frame_h) {   // lan dau, hoac VM vua cat/bo cat man
            s_run.frame_w = (int16_t)w;
            s_run.frame_h = (int16_t)h;
            lv_obj_set_size(s_run.canvas, w, h);
            lv_obj_align(s_run.canvas, LV_ALIGN_CENTER, 0, 0);
        }
        if (!s_run.canvas_sized) {
            s_run.canvas_sized = true;
            lv_obj_remove_flag(s_run.canvas, LV_OBJ_FLAG_HIDDEN);
            if (s_run.status) {
                lv_obj_add_flag(s_run.status, LV_OBJ_FLAG_HIDDEN);
            }
        }
        lv_obj_invalidate(s_run.canvas);
    }

    if (j2me_vm_done()) {
        char msg[96];
        j2me_end_t end = j2me_vm_end_info(msg, sizeof(msg));
        ESP_LOGI(TAG, "game ended: %d %s", (int)end, msg);
        if (end == J2ME_END_ERROR) {
            show_error(msg);
        } else {
            go_home();
        }
    }
}

// ---------------------------------------------------------------- cham vung game

// Diem cham hien tai -> toa do man hinh game (keo ra ngoai khung: kep vao canh). false neu chua
// co khung hoac VM khong nhan.
static bool touch_to_game(int *gx, int *gy)
{
    if (!s_run.canvas || !s_run.canvas_sized || s_run.state != ST_RUNNING) {
        return false;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return false;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(s_run.canvas, &a);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    int dx = p.x - a.x1, dy = p.y - a.y1;
    dx = dx < 0 ? 0 : (dx >= w ? w - 1 : dx);
    dy = dy < 0 ? 0 : (dy >= h ? h - 1 : dy);
    return j2me_vm_map_point(dx, dy, gx, gy);
}

static void area_cb(lv_event_t *e)
{
    lv_event_code_t ev = lv_event_get_code(e);
    int gx, gy;
    if (ev == LV_EVENT_PRESSED) {
        if (touch_to_game(&gx, &gy) && j2me_ptr_down(gx, gy)) {
            s_run.ptr_x = (int16_t)gx;
            s_run.ptr_y = (int16_t)gy;
        }
    } else if (ev == LV_EVENT_PRESSING) {
        if (j2me_ptr_is_down() && touch_to_game(&gx, &gy) && (gx != s_run.ptr_x || gy != s_run.ptr_y)) {
            s_run.ptr_x = (int16_t)gx;
            s_run.ptr_y = (int16_t)gy;
            j2me_ptr_move(gx, gy);
        }
    } else if (ev == LV_EVENT_RELEASED || ev == LV_EVENT_PRESS_LOST) {
        if (touch_to_game(&gx, &gy)) {
            s_run.ptr_x = (int16_t)gx;
            s_run.ptr_y = (int16_t)gy;
        }
        j2me_ptr_up(s_run.ptr_x, s_run.ptr_y);
    }
}

// ---------------------------------------------------------------- ban phim ao

static void key_cb(lv_event_t *e)
{
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t ev = lv_event_get_code(e);
    if (code == KEY_EXIT) {
        if (ev == LV_EVENT_CLICKED) {
            go_home();   // ca khi giu lau: Exit luon thoat (toan man: nut ban phim goc tren)
        }
        return;
    }
    if (ev == LV_EVENT_PRESSED) {
        j2me_key_press(code);
    } else if (ev == LV_EVENT_RELEASED || ev == LV_EVENT_PRESS_LOST) {
        j2me_key_release(code);
    }
}

static void build_keypad(lv_obj_t *page)
{
    lv_obj_t *kp = lv_obj_create(page);
    lv_obj_remove_style_all(kp);
    lv_obj_set_size(kp, THEME_SCREEN_W, KEYPAD_H);
    lv_obj_set_pos(kp, 0, GAME_AREA_H);
    lv_obj_set_style_bg_color(kp, lv_color_hex(0x111114), 0);
    lv_obj_set_style_bg_opa(kp, LV_OPA_COVER, 0);
    lv_obj_remove_flag(kp, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(kp, APP_MGR_NO_BACK_GESTURE | LV_OBJ_FLAG_CLICKABLE);
    s_run.keypad = kp;

    for (size_t i = 0; i < sizeof(k_keys) / sizeof(k_keys[0]); i++) {
        const key_def_t *k = &k_keys[i];
        lv_obj_t *b = lv_obj_create(kp);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, k->x + 2, k->y * ROW_H + 2);
        lv_obj_set_size(b, k->w - 4, ROW_H - 4);
        lv_obj_set_style_radius(b, 6, 0);
        bool exit = k->code == KEY_EXIT;
        lv_obj_set_style_bg_color(b, exit ? lv_color_hex(0x5A1D1A) : lv_color_hex(0x2C2C2E), 0);
        lv_obj_set_style_bg_color(b, exit ? THEME_RED : lv_color_hex(0x5A5A5E), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE |
                                  LV_OBJ_FLAG_SCROLL_ON_FOCUS | LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_add_event_cb(b, key_cb, LV_EVENT_ALL, (void *)(intptr_t)k->code);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, k->label);
        bool small = k->label[0] == 'L' || k->label[0] == 'R' || k->label[0] == 'O';
        lv_obj_set_style_text_font(l, small ? &font_vi_12 : &font_vi_14, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_center(l);
    }
}

// ---------------------------------------------------------------- mo game

static void launch(const j2me_game_t *g)
{
    lv_obj_t *page = app_mgr_push_fullscreen(runner_on_pop);
    if (!page) {
        return;
    }
    memset(&s_run, 0, sizeof(s_run));
    s_run.game = g;
    s_run.game_id = g->id;
    strlcpy(s_run.jar_path, g->jar_path, sizeof(s_run.jar_path));
    s_run.on_sd = strncmp(g->jar_path, SDCARD_ROOT "/", strlen(SDCARD_ROOT) + 1) == 0;
    s_run.page = page;
    lv_obj_add_flag(page, APP_MGR_NO_BACK_GESTURE);
    ctrlcenter_close(false);
    hide_overlays(true);

    lv_obj_t *area = lv_obj_create(page);
    lv_obj_remove_style_all(area);
    lv_obj_set_size(area, THEME_SCREEN_W, GAME_AREA_H);
    lv_obj_set_pos(area, 0, 0);
    lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    // Cham vao vung game = con tro cua game (pointerPressed/Dragged/Released); keo tu mep trai
    // o day cung la cua game, khong phai "back".
    lv_obj_add_flag(area, LV_OBJ_FLAG_CLICKABLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_add_event_cb(area, area_cb, LV_EVENT_ALL, NULL);
    s_run.area = area;

    s_run.status = lv_label_create(area);
    lv_label_set_text_fmt(s_run.status, "Loading %s...", g->name);
    lv_obj_set_width(s_run.status, THEME_SCREEN_W - 20);
    lv_label_set_long_mode(s_run.status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_run.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_run.status, &font_vi_14, 0);
    lv_obj_set_style_text_color(s_run.status, lv_color_hex(0xC0C0C8), 0);
    lv_obj_center(s_run.status);

    s_run.canvas = lv_canvas_create(area);
    lv_obj_add_flag(s_run.canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_run.canvas, LV_OBJ_FLAG_CLICKABLE);

    build_keypad(page);

    s_run.state = ST_WAIT_PREV;   // khoi dong o lan tick dau (cho VM cu giai phong neu can)
    s_run.tick = lv_timer_create(tick_cb, TICK_MS, NULL);
    tick_cb(s_run.tick);
}

// ---------------------------------------------------------------- trang app (home -> game)

static void build_page(int idx, lv_obj_t *content)
{
    const j2me_game_t *g = j2me_reg_get(idx);
    if (!g) {
        return;
    }
    bool on_sd = strncmp(g->jar_path, SDCARD_ROOT, strlen(SDCARD_ROOT)) == 0;
    struct stat st;
    bool missing = true;
    if (!on_sd || sdcard_io_begin()) {
        missing = stat(g->jar_path, &st) != 0;
        if (on_sd) {
            sdcard_io_end();
        }
    }
    if (!missing) {
        launch(g);   // trang toan man phu len trang nay ngay (truoc hieu ung mo app)
        return;
    }

    // Khong co the / mat file: trang thong bao, khong mo runner.
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(content, 12, 0);
    lv_obj_set_style_pad_row(content, 8, 0);

    const lv_image_dsc_t *img = j2me_reg_icon(g->id);
    if (img) {
        lv_obj_t *im = lv_image_create(content);
        lv_image_set_src(im, img);
        lv_image_set_scale(im, 384);   // 56 -> 84 px
        lv_obj_set_size(im, 84, 84);
        lv_obj_set_style_radius(im, 20, 0);
        lv_obj_set_style_clip_corner(im, true, 0);
    } else {
        lv_obj_t *tile = lv_obj_create(content);
        lv_obj_remove_style_all(tile);
        lv_obj_set_size(tile, 84, 84);
        lv_obj_set_style_radius(tile, 20, 0);
        lv_obj_set_style_bg_color(tile, THEME_ACCENT, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *l = lv_label_create(tile);
        lv_label_set_text(l, s_glyph[idx][0] ? s_glyph[idx] : "?");
        lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_center(l);
    }

    lv_obj_t *name = lv_label_create(content);
    lv_obj_set_width(name, LV_PCT(100));
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_label_set_text(name, g->name);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(name, &font_vi_20, 0);
    lv_obj_set_style_text_color(name, lv_color_white(), 0);

    lv_obj_t *msg = lv_label_create(content);
    lv_obj_set_width(msg, LV_PCT(100));
    lv_label_set_long_mode(msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(msg, &font_vi_14, 0);
    lv_label_set_text_fmt(msg, "Insert the SD card with %s", g->name);
    lv_obj_set_style_text_color(msg, THEME_RED, 0);
}

#define CREATE_FN(N) static void create_##N(lv_obj_t *c) { build_page(N, c); }
CREATE_FN(0) CREATE_FN(1) CREATE_FN(2) CREATE_FN(3) CREATE_FN(4) CREATE_FN(5)
CREATE_FN(6) CREATE_FN(7) CREATE_FN(8) CREATE_FN(9) CREATE_FN(10) CREATE_FN(11)
CREATE_FN(12) CREATE_FN(13) CREATE_FN(14) CREATE_FN(15) CREATE_FN(16) CREATE_FN(17)
CREATE_FN(18) CREATE_FN(19) CREATE_FN(20) CREATE_FN(21) CREATE_FN(22) CREATE_FN(23)

static void (*const k_create[J2ME_MAX_GAMES])(lv_obj_t *) = {
    create_0, create_1, create_2, create_3, create_4, create_5, create_6, create_7,
    create_8, create_9, create_10, create_11, create_12, create_13, create_14, create_15,
    create_16, create_17, create_18, create_19, create_20, create_21, create_22, create_23,
};

const app_desc_t *j2me_app_for(const j2me_game_t *g)
{
    for (int i = 0; i < j2me_reg_count() && i < J2ME_MAX_GAMES; i++) {
        if (j2me_reg_get(i) != g) {
            continue;
        }
        static const uint32_t pal[] = {0x0A84FF, 0x30D158, 0xFF9F0A, 0xBF5AF2, 0xFF453A, 0x64D2FF};
        unsigned char c = (unsigned char)g->name[0];
        s_glyph[i][0] = (c < 0x80 && isalnum(c)) ? (char)toupper(c) : '?';
        s_glyph[i][1] = '\0';
        app_desc_t *d = &s_desc[i];
        memset(d, 0, sizeof(*d));
        d->name = g->name;
        d->icon = s_glyph[i];
        d->color = lv_color_hex(pal[g->id % 6]);
        d->create = k_create[i];
        d->icon_img = j2me_reg_icon(g->id);
        d->user = (void *)g;
        return d;
    }
    return NULL;
}
