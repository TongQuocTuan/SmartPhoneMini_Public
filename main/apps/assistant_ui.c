// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Giao dien app "Tro ly" (xem assistant_ui.h).
// Bo cuc (vung noi dung 240 x H, H = 256 khi nam duoi thanh tieu de cua app_mgr):
//   - nen toi tim than phu len hinh nen (lop ngay tren hinh nen cua screen) cho chu de doc;
//   - khung chat cuon doc o tren: nguoi dung canh phai (gradient hong -> tim), tro ly canh trai
//     (kinh mo), toi da MAX_BUBBLES bong; khi chua co bong: loi chao mo o giua;
//   - "qua cau" o giua phia duoi (anh RGB565A8 assistant_orb, co quang sang) kiem nut giu-de-noi,
//     co hinh micro ve bang lv_obj; hoat hinh theo trang thai: nghe = vong sang xanh lan ra +
//     cau to len, ket noi / dang nghi = cung tron xoay, dang tra loi = cau dap nhip;
//     loi = cau xam; luc cho khong chay hoat hinh (khong ve lai lien tuc);
//   - dong trang thai duoi qua cau (toi da 2 dong);
//   - trang kich hoat (ma 6 so) thay cho chat + qua cau khi o AUI_ACTIVATION.
// Hieu ung dung lv_anim gan vao object (lv_obj_delete tu xoa anim cua object do); khong timer.
// Bo nho: chi 1 struct con tro tinh; chu chat cat o TEXT_MAX byte (bo dem tam trong PSRAM, chi khi
// can cat). Chu dat bang i18n_label_raw (khong qua bang dich).
#include "apps/assistant_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "ui/app_mgr.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/theme.h"

extern const lv_image_dsc_t assistant_orb;   // apps/assistant_icon.c (tools/gen_assistant_icon.py)

#define TITLE_BAR_H     44
#define ORB_BOX         96      // kich thuoc anh qua cau (gom quang sang)
#define ORB_D           64      // duong kinh qua cau that trong anh
#define ORB_BOTTOM      24      // day anh qua cau cach day vung noi dung
#define RING_GROW       14      // vong sang xung lon them toi da (px)
#define SCALE_1         256     // lv_image scale 100 %
#define MAX_BUBBLES     20
#define BUBBLE_MAXW     184     // rong toi da 1 bong (ca dem)
#define BUBBLE_PAD_H    10
#define BUBBLE_PAD_V    6
#define BUBBLE_RADIUS   14
#define TEXT_MAX        480     // byte toi da / bong (cat dung bien UTF-8)
#define CODE_MAX        16

#define C_BG_TOP        0x1E1036
#define C_BG_BOT        0x06050C
#define C_USER_A        0xFF4F9A
#define C_USER_B        0x8E5BFF
#define C_LISTEN        0x64D2FF
#define C_THINK         0xFFB340
#define C_ERROR         0xFF6961

static const char *const k_state_text[] = {
    [AUI_IDLE]       = "Giữ để nói, hoặc gọi \"Alexa\"",
    [AUI_CONNECTING] = "Đang kết nối...",
    [AUI_ACTIVATION] = "Chờ kích hoạt thiết bị",
    [AUI_LISTENING]  = "Đang nghe...",
    [AUI_THINKING]   = "Đang suy nghĩ...",
    [AUI_SPEAKING]   = "Đang trả lời...",
    [AUI_ERROR]      = "Có lỗi xảy ra",
};

// ------------------------------------------------------------------ trang thai

static aui_cb_t s_cb;

static struct {
    lv_obj_t *root;
    lv_obj_t *bg;               // nen toi tren screen (ngoai root), xoa trong aui_destroy
    lv_obj_t *xbtn;             // nut X (tren thanh tieu de app_mgr hoac thanh tieu de rieng)
    lv_obj_t *orb_box;          // nut giu-de-noi: chua vong xung + cung xoay + anh qua cau + micro
    lv_obj_t *ring;
    lv_obj_t *spin;
    lv_obj_t *orb;
    lv_obj_t *mic;
    lv_obj_t *status;
    lv_obj_t *hint;             // loi chao khi chat trong
    lv_obj_t *chat;
    lv_obj_t *act;              // trang kich hoat
    lv_obj_t *act_code;
    lv_obj_t *last_user;        // bong nguoi dung cua luot noi hien tai (NULL = luot moi)
    aui_state_t state;
    bool ptt_down;
} s_ui;

static bool ui_lock(void)
{
    if (!lvgl_port_lock(0)) {
        return false;
    }
    if (!s_ui.root) {
        lvgl_port_unlock();
        return false;
    }
    return true;
}

static void set_hidden(lv_obj_t *o, bool hide)
{
    if (hide) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *plain_obj(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *round_obj(lv_obj_t *parent, int32_t w, int32_t h, int32_t r, lv_color_t c)
{
    lv_obj_t *o = plain_obj(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

// ------------------------------------------------------------------ hoat hinh

static void ring_exec(void *var, int32_t v)
{
    int32_t d = ORB_D + 4 + RING_GROW * v / 100;
    lv_obj_set_size((lv_obj_t *)var, d, d);
    lv_obj_set_style_border_opa((lv_obj_t *)var, (lv_opa_t)(220 - v * 2), 0);
}

static void spin_exec(void *var, int32_t v)
{
    lv_arc_set_rotation((lv_obj_t *)var, v);
}

static void scale_exec(void *var, int32_t v)
{
    lv_image_set_scale((lv_obj_t *)var, (uint32_t)v);
}

static void anim_run(void *var, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t dur, uint32_t rev,
                     lv_anim_path_cb_t path)
{
    lv_anim_delete(var, cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, dur);
    if (rev) {
        lv_anim_set_reverse_duration(&a, rev);
    }
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

// Mot lan (khong lap): cau to / nho mem toi kich thuoc dich
static void scale_to(int32_t to)
{
    lv_anim_delete(s_ui.orb, scale_exec);
    int32_t from = (int32_t)lv_image_get_scale(s_ui.orb);
    if (from == to) {
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ui.orb);
    lv_anim_set_exec_cb(&a, scale_exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ qua cau

static void build_mic(lv_obj_t *parent)
{
    // Micro trang: than bo tron + cung do + chan
    lv_obj_t *m = plain_obj(parent);
    s_ui.mic = m;
    lv_obj_set_size(m, 24, 30);
    lv_obj_center(m);

    lv_color_t w = lv_color_white();
    lv_obj_t *body = round_obj(m, 12, 18, LV_RADIUS_CIRCLE, w);
    lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_shadow_width(body, 8, 0);
    lv_obj_set_style_shadow_color(body, lv_color_hex(0x3A1460), 0);
    lv_obj_set_style_shadow_opa(body, 140, 0);

    lv_obj_t *arc = lv_arc_create(m);
    lv_obj_remove_style_all(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(arc, 20, 20);
    lv_obj_align(arc, LV_ALIGN_TOP_MID, 0, 3);
    lv_arc_set_bg_angles(arc, 0, 180);   // nua duoi
    lv_obj_set_style_arc_width(arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, w, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_arc_set_value(arc, 0);

    lv_obj_t *stem = round_obj(m, 2, 5, 1, w);
    lv_obj_align(stem, LV_ALIGN_TOP_MID, 0, 23);
    lv_obj_t *base = round_obj(m, 10, 2, 1, w);
    lv_obj_align(base, LV_ALIGN_TOP_MID, 0, 28);
}

static void ptt_cb(lv_event_t *e);

static void build_orb(lv_obj_t *root, int32_t y)
{
    lv_obj_t *box = plain_obj(root);
    s_ui.orb_box = box;
    lv_obj_set_size(box, ORB_BOX, ORB_BOX);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE | APP_MGR_NO_BACK_GESTURE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_event_cb(box, ptt_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(box, ptt_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(box, ptt_cb, LV_EVENT_PRESS_LOST, NULL);

    // Vong sang xung khi dang nghe (sau qua cau)
    lv_obj_t *ring = plain_obj(box);
    s_ui.ring = ring;
    lv_obj_set_size(ring, ORB_D + 4, ORB_D + 4);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(C_LISTEN), 0);
    lv_obj_align(ring, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(ring, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *img = lv_image_create(box);
    s_ui.orb = img;
    lv_image_set_src(img, &assistant_orb);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(img);

    // Cung tron xoay quanh qua cau (ket noi / dang nghi)
    lv_obj_t *spin = lv_arc_create(box);
    s_ui.spin = spin;
    lv_obj_remove_style_all(spin);
    lv_obj_remove_flag(spin, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(spin, ORB_D + 12, ORB_D + 12);
    lv_obj_center(spin);
    lv_arc_set_bg_angles(spin, 0, 100);
    lv_obj_set_style_arc_width(spin, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(spin, lv_color_hex(C_THINK), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(spin, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(spin, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(spin, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_arc_set_value(spin, 0);
    lv_obj_add_flag(spin, LV_OBJ_FLAG_HIDDEN);

    build_mic(box);
}

// ------------------------------------------------------------------ chat

static size_t cut_len(const char *t)
{
    size_t n = strlen(t);
    if (n <= TEXT_MAX) {
        return n;
    }
    n = TEXT_MAX;
    while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80) {
        n--;   // khong cat giua ky tu UTF-8
    }
    return n;
}

static void bubble_text(lv_obj_t *lbl, const char *t)
{
    size_t n = cut_len(t);
    if (t[n] == '\0') {
        i18n_label_raw(lbl, t);
    } else {
        char *b = heap_caps_malloc(n + 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (b) {
            memcpy(b, t, n);
            memcpy(b + n, "...", 4);
            i18n_label_raw(lbl, b);
            heap_caps_free(b);
        } else {
            i18n_label_raw(lbl, "...");
        }
    }
    // Rong vua chu (toi da BUBBLE_MAXW): do truoc roi dat rong co dinh, tranh label SIZE_CONTENT +
    // max_width (LVGL tinh ngat dong theo max_width chua tru padding).
    lv_point_t sz;
    const lv_font_t *font = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    int32_t maxw = BUBBLE_MAXW - 2 * BUBBLE_PAD_H;
    lv_text_get_size(&sz, lv_label_get_text(lbl), font, 0, 0, maxw, LV_TEXT_FLAG_NONE);
    int32_t w = sz.x + 1;
    lv_obj_set_width(lbl, (w > maxw ? maxw : w) + 2 * BUBBLE_PAD_H);
}

static void chat_scroll_end(lv_obj_t *row)
{
    lv_obj_update_layout(s_ui.chat);
    lv_obj_scroll_to_view(row, LV_ANIM_ON);
}

static lv_obj_t *add_bubble(bool user, const char *t)
{
    set_hidden(s_ui.hint, true);
    while (lv_obj_get_child_count(s_ui.chat) >= MAX_BUBBLES) {
        lv_obj_t *old = lv_obj_get_child(s_ui.chat, 0);
        if (old && s_ui.last_user && lv_obj_get_parent(s_ui.last_user) == old) {
            s_ui.last_user = NULL;
        }
        lv_obj_delete(old);
    }
    lv_obj_t *row = plain_obj(s_ui.chat);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, user ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);

    lv_obj_t *lbl = lv_label_create(row);
    lv_obj_remove_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_hor(lbl, BUBBLE_PAD_H, 0);
    lv_obj_set_style_pad_ver(lbl, BUBBLE_PAD_V, 0);
    lv_obj_set_style_radius(lbl, BUBBLE_RADIUS, 0);
    if (user) {
        lv_obj_set_style_bg_opa(lbl, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(lbl, lv_color_hex(C_USER_A), 0);
        lv_obj_set_style_bg_grad_color(lbl, lv_color_hex(C_USER_B), 0);
        lv_obj_set_style_bg_grad_dir(lbl, LV_GRAD_DIR_HOR, 0);
    } else {
        lv_obj_set_style_bg_opa(lbl, 30, 0);
        lv_obj_set_style_bg_color(lbl, lv_color_white(), 0);
        lv_obj_set_style_border_width(lbl, 1, 0);
        lv_obj_set_style_border_color(lbl, lv_color_white(), 0);
        lv_obj_set_style_border_opa(lbl, 40, 0);
    }
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
    bubble_text(lbl, t);
    chat_scroll_end(row);
    return lbl;
}

// ------------------------------------------------------------------ trang thai giao dien

static void apply_state(aui_state_t st)
{
    s_ui.state = st;
    lv_anim_delete(s_ui.ring, ring_exec);
    lv_anim_delete(s_ui.spin, spin_exec);
    lv_anim_delete(s_ui.orb, scale_exec);
    set_hidden(s_ui.ring, true);
    set_hidden(s_ui.spin, true);

    bool act = st == AUI_ACTIVATION;
    set_hidden(s_ui.act, !act);
    set_hidden(s_ui.chat, act);
    set_hidden(s_ui.orb_box, act);
    set_hidden(s_ui.hint, act || lv_obj_get_child_count(s_ui.chat) > 0);

    bool err = st == AUI_ERROR;
    lv_obj_set_style_image_recolor(s_ui.orb, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_image_recolor_opa(s_ui.orb, err ? 200 : LV_OPA_TRANSP, 0);

    uint32_t status_c = 0xFFFFFF;
    switch (st) {
    case AUI_LISTENING:
        s_ui.last_user = NULL;   // luot noi moi -> bong nguoi dung moi
        set_hidden(s_ui.ring, false);
        anim_run(s_ui.ring, ring_exec, 0, 100, 1000, 0, lv_anim_path_ease_out);
        scale_to(SCALE_1 * 112 / 100);
        status_c = C_LISTEN;
        break;
    case AUI_CONNECTING:
    case AUI_THINKING:
        set_hidden(s_ui.spin, false);
        anim_run(s_ui.spin, spin_exec, 0, 359, 900, 0, lv_anim_path_linear);
        scale_to(SCALE_1);
        status_c = C_THINK;
        break;
    case AUI_SPEAKING:
        lv_image_set_scale(s_ui.orb, SCALE_1);
        anim_run(s_ui.orb, scale_exec, SCALE_1, SCALE_1 * 110 / 100, 240, 220, lv_anim_path_ease_in_out);
        break;
    case AUI_ERROR:
        scale_to(SCALE_1);
        status_c = C_ERROR;
        break;
    default:
        scale_to(SCALE_1);
        break;
    }
    lv_obj_set_style_text_color(s_ui.status, lv_color_hex(status_c), 0);
    lv_obj_set_style_text_opa(s_ui.status, status_c == 0xFFFFFF ? 180 : LV_OPA_COVER, 0);
    i18n_label_raw(s_ui.status, k_state_text[st]);
}

// ------------------------------------------------------------------ su kien

static void ptt_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        if (!s_ui.ptt_down) {
            s_ui.ptt_down = true;
            lv_obj_set_style_opa(s_ui.mic, 160, 0);   // phan hoi cham ngay, truoc khi engine doi trang thai
            if (s_cb.on_ptt_down) {
                s_cb.on_ptt_down();
            }
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_ui.ptt_down) {
            s_ui.ptt_down = false;
            lv_obj_set_style_opa(s_ui.mic, LV_OPA_COVER, 0);
            if (s_cb.on_ptt_up) {
                s_cb.on_ptt_up();
            }
        }
    }
}

// on_close thuong dong app (xoa ca nut X): goi sau, ngoai su kien cua chinh nut do.
static void close_async(void *p)
{
    (void)p;
    if (s_ui.root && s_cb.on_close) {
        s_cb.on_close();
    }
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    lv_async_call_cancel(close_async, NULL);
    lv_async_call(close_async, NULL);
}

static void xbtn_deleted_cb(lv_event_t *e)
{
    if (s_ui.xbtn == lv_event_get_target(e)) {
        s_ui.xbtn = NULL;
    }
}

static void bg_deleted_cb(lv_event_t *e)
{
    if (s_ui.bg == lv_event_get_target(e)) {
        s_ui.bg = NULL;
    }
}

static void root_deleted_cb(lv_event_t *e)
{
    if (s_ui.root != lv_event_get_target(e)) {
        return;
    }
    // Bi xoa tu ngoai (vd. dong app truoc aui_destroy): anim cua cac object con tu bi xoa theo.
    // Nut X tren thanh tieu de app_mgr va nen toi thuoc trang / screen cha -> xoa cung no; bam vao
    // luc nay khong lam gi (close_async thay s_ui.root == NULL).
    lv_async_call_cancel(close_async, NULL);
    if (s_ui.bg) {
        lv_obj_remove_event_cb(s_ui.bg, bg_deleted_cb);
    }
    if (s_ui.xbtn) {
        lv_obj_remove_event_cb(s_ui.xbtn, xbtn_deleted_cb);
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

// ------------------------------------------------------------------ dung giao dien

static lv_obj_t *build_xbtn(lv_obj_t *parent)
{
    lv_obj_t *x = plain_obj(parent);
    theme_apply_glass_button(x);
    lv_obj_set_style_radius(x, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_size(x, 34, 34);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(x, 8);
    lv_obj_add_event_cb(x, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(x);
    lv_label_set_text(l, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_font(l, &font_vi_20, 0);
    lv_obj_center(l);
    return x;
}

// Nen toi phu toan screen, ngay tren hinh nen (lop 0) va duoi trang app
static void build_bg(lv_obj_t *parent)
{
    lv_obj_t *scr = lv_obj_get_screen(parent);
    if (!scr || scr == parent) {
        return;
    }
    lv_obj_t *bg = plain_obj(scr);
    s_ui.bg = bg;
    lv_obj_set_size(bg, THEME_SCREEN_W, THEME_SCREEN_H);
    lv_obj_set_pos(bg, 0, 0);
    lv_obj_set_style_bg_color(bg, lv_color_hex(C_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(bg, lv_color_hex(C_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(bg, 240, 0);
    lv_obj_add_flag(bg, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_move_to_index(bg, lv_obj_get_child_count(scr) > 1 ? 1 : 0);
    lv_obj_add_event_cb(bg, bg_deleted_cb, LV_EVENT_DELETE, NULL);
}

static void build_activation(lv_obj_t *root, int32_t y, int32_t h)
{
    lv_obj_t *p = plain_obj(root);
    s_ui.act = p;
    lv_obj_set_size(p, THEME_SCREEN_W - 24, h);
    lv_obj_align(p, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(p, 8, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *t = lv_label_create(p);
    i18n_label_raw(t, "Mã kích hoạt");
    lv_obj_set_style_text_opa(t, 170, 0);

    // Ma trong the kinh mo
    lv_obj_t *card = plain_obj(p);
    lv_obj_set_size(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(card, 16, 0);
    lv_obj_set_style_pad_ver(card, 6, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(card, 26, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(C_USER_A), 0);
    lv_obj_set_style_border_opa(card, 150, 0);
    s_ui.act_code = lv_label_create(card);
    i18n_label_raw(s_ui.act_code, "------");
    lv_obj_set_style_text_font(s_ui.act_code, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_letter_space(s_ui.act_code, 3, 0);

    lv_obj_t *m = lv_label_create(p);
    lv_obj_set_width(m, lv_pct(100));
    lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_opa(m, 200, 0);
    i18n_label_raw(m, "Vào xiaozhi.me, thêm thiết bị và nhập mã này");
}

lv_obj_t *aui_create(lv_obj_t *parent, const aui_cb_t *cb)
{
    if (s_ui.root) {
        aui_destroy();
    }
    memset(&s_ui, 0, sizeof(s_ui));
    if (cb) {
        s_cb = *cb;
    } else {
        memset(&s_cb, 0, sizeof(s_cb));
    }

    lv_obj_update_layout(parent);
    int32_t h = lv_obj_get_content_height(parent);
    if (h < 200) {
        h = 256;
    }

    build_bg(parent);

    lv_obj_t *root = plain_obj(parent);
    s_ui.root = root;
    lv_obj_set_size(root, lv_pct(100), h);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(root, &font_vi_14, 0);
    lv_obj_set_style_text_color(root, lv_color_white(), 0);
    lv_obj_add_event_cb(root, root_deleted_cb, LV_EVENT_DELETE, NULL);
    if (!s_ui.bg) {
        // parent la chinh screen (khong dat nen rieng duoc): ve nen toi tren root
        lv_obj_set_style_bg_color(root, lv_color_hex(C_BG_TOP), 0);
        lv_obj_set_style_bg_grad_color(root, lv_color_hex(C_BG_BOT), 0);
        lv_obj_set_style_bg_grad_dir(root, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(root, 240, 0);
    }

    int32_t y0 = 0;
    if (h >= 300) {
        // Vung toan man: tu ve thanh tieu de (duoi thanh trang thai) + nut X goc phai
        y0 = THEME_STATUSBAR_H + TITLE_BAR_H;
        lv_obj_t *t = lv_label_create(root);
        i18n_label_raw(t, "Trợ lý");
        lv_obj_set_style_text_font(t, &font_vi_20, 0);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, THEME_STATUSBAR_H + (TITLE_BAR_H - 22) / 2);
        s_ui.xbtn = build_xbtn(root);
        lv_obj_align(s_ui.xbtn, LV_ALIGN_TOP_RIGHT, -8, THEME_STATUSBAR_H + (TITLE_BAR_H - 34) / 2);
    } else {
        // Vung noi dung cua app_mgr: nut X tren thanh tieu de san co (goc phai, nhu nut cua app khac)
        s_ui.xbtn = kit_title_button(parent, LV_SYMBOL_CLOSE, lv_color_white(), close_cb, NULL);
        lv_obj_set_style_text_font(lv_obj_get_child(s_ui.xbtn, 0), &font_vi_20, 0);
        lv_obj_add_event_cb(s_ui.xbtn, xbtn_deleted_cb, LV_EVENT_DELETE, NULL);
    }

    int32_t orb_y = h - ORB_BOTTOM - ORB_BOX;
    int32_t chat_y = y0 + 4;
    int32_t chat_h = orb_y + 4 - chat_y;    // day chat cham mep quang mo cua qua cau

    lv_obj_t *chat = lv_obj_create(root);
    s_ui.chat = chat;
    lv_obj_remove_style_all(chat);
    lv_obj_remove_flag(chat, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_size(chat, THEME_SCREEN_W, chat_h);
    lv_obj_align(chat, LV_ALIGN_TOP_MID, 0, chat_y);
    lv_obj_set_style_pad_hor(chat, 10, 0);
    lv_obj_set_style_pad_ver(chat, 4, 0);
    lv_obj_set_style_pad_row(chat, 6, 0);
    lv_obj_set_flex_flow(chat, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(chat, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(chat, LV_SCROLLBAR_MODE_OFF);

    // Loi chao khi chua co tin nhan
    lv_obj_t *hint = lv_label_create(root);
    s_ui.hint = hint;
    lv_obj_set_width(hint, THEME_SCREEN_W - 40);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(hint, 4, 0);
    i18n_label_raw(hint, "Xin chào!\nMình có thể giúp gì cho bạn?");
    lv_obj_set_style_text_font(hint, &font_vi_20, 0);
    lv_obj_set_style_text_opa(hint, 200, 0);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, chat_y + chat_h / 2 - 30);

    build_activation(root, chat_y, h - chat_y - 30);
    build_orb(root, orb_y);

    s_ui.status = lv_label_create(root);
    lv_obj_set_width(s_ui.status, THEME_SCREEN_W - 16);
    lv_label_set_long_mode(s_ui.status, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_max_lines(s_ui.status, 2);
    lv_obj_set_style_text_align(s_ui.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_ui.status, &font_vi_14, 0);
    lv_obj_align(s_ui.status, LV_ALIGN_BOTTOM_MID, 0, -4);

    apply_state(AUI_IDLE);
    return root;
}

void aui_destroy(void)
{
    if (!lvgl_port_lock(0)) {
        return;
    }
    lv_async_call_cancel(close_async, NULL);
    lv_obj_t *root = s_ui.root;
    lv_obj_t *x = s_ui.xbtn;
    lv_obj_t *bg = s_ui.bg;
    if (x) {
        lv_obj_remove_event_cb(x, xbtn_deleted_cb);
    }
    if (bg) {
        lv_obj_remove_event_cb(bg, bg_deleted_cb);
    }
    memset(&s_ui, 0, sizeof(s_ui));   // truoc khi xoa: root_deleted_cb thay root != s_ui.root -> bo qua
    memset(&s_cb, 0, sizeof(s_cb));
    if (x && lv_obj_is_valid(x)) {
        lv_obj_delete(x);
    }
    if (bg && lv_obj_is_valid(bg)) {
        lv_obj_delete(bg);
    }
    if (root) {
        lv_obj_delete(root);   // xoa ca anim cua cac object con
    }
    lvgl_port_unlock();
}

// ------------------------------------------------------------------ API (bat ky task)

void aui_set_state(aui_state_t s)
{
    if ((unsigned)s > AUI_ERROR || !ui_lock()) {
        return;
    }
    apply_state(s);
    lvgl_port_unlock();
}

void aui_set_activation_code(const char *code, const char *msg)
{
    (void)msg;   // msg cua server (tieng Trung) -> hien huong dan co dinh
    if (!ui_lock()) {
        return;
    }
    char buf[CODE_MAX + 1];
    size_t n = 0;
    for (const char *p = code ? code : ""; *p && n < CODE_MAX; p++) {
        if ((uint8_t)*p > ' ' && (uint8_t)*p < 0x7F) {
            buf[n++] = *p;
        }
    }
    buf[n] = '\0';
    i18n_label_raw(s_ui.act_code, n ? buf : "------");
    if (s_ui.state != AUI_ACTIVATION) {
        apply_state(AUI_ACTIVATION);
    }
    lvgl_port_unlock();
}

void aui_set_user_text(const char *t)
{
    if (!t || !*t || !ui_lock()) {
        return;
    }
    if (s_ui.last_user) {
        bubble_text(s_ui.last_user, t);
        chat_scroll_end(lv_obj_get_parent(s_ui.last_user));
    } else {
        s_ui.last_user = add_bubble(true, t);
    }
    lvgl_port_unlock();
}

void aui_add_bot_text(const char *t)
{
    if (!t || !*t || !ui_lock()) {
        return;
    }
    s_ui.last_user = NULL;
    add_bubble(false, t);
    lvgl_port_unlock();
}

void aui_set_emotion(const char *emotion)
{
    // Giao dien qua cau khong ve bieu cam (mat cuoi cu da bo); giu API cho engine.
    (void)emotion;
}

void aui_set_status(const char *t)
{
    if (!ui_lock()) {
        return;
    }
    i18n_label_raw(s_ui.status, t ? t : "");
    lvgl_port_unlock();
}
