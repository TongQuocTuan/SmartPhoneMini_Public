// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Calculator kiểu iOS.
// - Màn hiển thị: 1 label căn phải, Montserrat 48 (tự hạ xuống 28 khi > 7 ký tự), tối đa 12 ký tự.
// - Bàn phím: MỘT lv_buttonmatrix 4x5 (rẻ hơn 19 nút), phím bo tròn (pill).
//   Màu: số = xám đậm (style LV_PART_ITEMS), toán tử = cam (ctrl CHECKED → style ITEMS|CHECKED),
//   hàng trên (AC +/- %) = xám nhạt chữ đen, toán tử đang chờ = nền trắng chữ cam (kiểu iOS):
//   hai trường hợp sau chỉnh mô tả vẽ qua LV_EVENT_DRAW_TASK_ADDED (lv_draw_task_get_fill_dsc /
//   lv_draw_task_get_label_dsc — có trong LVGL 9.2 và 9.3).
// - Nhãn chỉ dùng ASCII + LV_SYMBOL_* (Montserrat mặc định không có × ÷ − ±):
//   "/" chia, LV_SYMBOL_CLOSE nhân, LV_SYMBOL_MINUS trừ, LV_SYMBOL_PLUS cộng, "+/-" đổi dấu.
// - Tính bằng double, định dạng "%.10g" (giảm độ chính xác tới khi ≤ 12 ký tự);
//   chia 0 hoặc kết quả không hữu hạn → "Error" (không bao giờ hiện nan/inf).
//   Bấm "=" liên tiếp lặp lại phép tính cuối (như iOS).
// Không có timer / tài nguyên ngoài LVGL → destroy = NULL. Không giữ con trỏ object tĩnh:
// label hiển thị được truyền qua user_data của sự kiện.
#include "apps/apps.h"
#include "ui/font_vi.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/theme.h"

#define DISP_MAX        12      // ký tự hiển thị tối đa
#define DISP_BIG_MAX    7       // > 7 ký tự → font 28
#define INPUT_DIGITS    9       // số chữ số nhập tối đa (như iOS)
#define DISP_H          56
#define CONTENT_H       256     // vùng nội dung app_mgr: 240 x 256

#define COL_DIGIT       0x333333
#define COL_DIGIT_PR    0x737373
#define COL_TOP         0xA5A5A5
#define COL_TOP_PR      0xD9D9D9
#define COL_OP_PR       0xFFC870

// Chỉ số phím trong map (không tính "\n")
enum {
    K_AC = 0, K_SIGN, K_PCT, K_DIV,
    K_7, K_8, K_9, K_MUL,
    K_4, K_5, K_6, K_SUB,
    K_1, K_2, K_3, K_ADD,
    K_0, K_DOT, K_EQ,
    K_COUNT
};

static const char *const k_map[] = {
    "AC", "+/-", "%", "/", "\n",
    "7", "8", "9", LV_SYMBOL_CLOSE, "\n",
    "4", "5", "6", LV_SYMBOL_MINUS, "\n",
    "1", "2", "3", LV_SYMBOL_PLUS, "\n",
    "0", ".", "=", "",
};

#define C_STD   (LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG)
#define C_OP    (C_STD | LV_BUTTONMATRIX_CTRL_CHECKED)

static const lv_buttonmatrix_ctrl_t k_ctrl[K_COUNT] = {
    C_STD, C_STD, C_STD, C_OP,
    C_STD, C_STD, C_STD, C_OP,
    C_STD, C_STD, C_STD, C_OP,
    C_STD, C_STD, C_STD, C_OP,
    (lv_buttonmatrix_ctrl_t)(C_STD | 2), C_STD, C_OP,   // "0" rộng gấp đôi
};

// ---------- Trạng thái máy tính ----------
static struct {
    char disp[24];      // chuỗi đang hiển thị
    double acc;         // toán hạng trái
    char op;            // phép đang chờ: 0, '+', '-', '*', '/'
    char last_op;       // cho "=" lặp lại
    double last_rhs;
    bool entering;      // đang gõ số mới
    bool error;
} s;

static void fmt_value(double v, char *out, size_t cap)
{
    if (v == 0.0) {
        v = 0.0;   // bỏ "-0"
    }
    for (int prec = 10; prec >= 1; prec--) {
        snprintf(out, cap, "%.*g", prec, v);
        if (strlen(out) <= DISP_MAX) {
            return;
        }
    }
}

static void set_error(void)
{
    strcpy(s.disp, "Error");
    s.error = true;
    s.op = 0;
    s.last_op = 0;
    s.entering = false;
    s.acc = 0;
}

static void show_value(double v)
{
    if (!isfinite(v)) {
        set_error();
        return;
    }
    fmt_value(v, s.disp, sizeof(s.disp));
}

// false nếu lỗi (chia 0 / không hữu hạn)
static bool apply(double a, char op, double b, double *res)
{
    double r;
    switch (op) {
    case '+': r = a + b; break;
    case '-': r = a - b; break;
    case '*': r = a * b; break;
    case '/':
        if (b == 0.0) {
            return false;
        }
        r = a / b;
        break;
    default: r = b; break;
    }
    if (!isfinite(r)) {
        return false;
    }
    *res = r;
    return true;
}

static double cur_value(void)
{
    return strtod(s.disp, NULL);
}

static void reset_all(void)
{
    strcpy(s.disp, "0");
    s.acc = 0;
    s.op = 0;
    s.last_op = 0;
    s.last_rhs = 0;
    s.entering = false;
    s.error = false;
}

static int digit_count(const char *t)
{
    int n = 0;
    for (; *t; t++) {
        if (*t >= '0' && *t <= '9') {
            n++;
        }
    }
    return n;
}

static void press_digit(char d)
{
    if (s.error) {
        reset_all();
    }
    if (!s.entering) {
        strcpy(s.disp, "0");
        s.entering = true;
    }
    if (digit_count(s.disp) >= INPUT_DIGITS) {
        return;
    }
    if (strcmp(s.disp, "0") == 0) {
        s.disp[0] = d;
        s.disp[1] = '\0';
    } else if (strcmp(s.disp, "-0") == 0) {
        s.disp[1] = d;
    } else {
        size_t n = strlen(s.disp);
        s.disp[n] = d;
        s.disp[n + 1] = '\0';
    }
}

static void press_dot(void)
{
    if (s.error) {
        reset_all();
    }
    if (!s.entering) {
        strcpy(s.disp, "0");
        s.entering = true;
    }
    if (!strchr(s.disp, '.')) {
        strcat(s.disp, ".");
    }
}

static void press_sign(void)
{
    if (s.error) {
        return;
    }
    if (s.op && !s.entering) {
        strcpy(s.disp, "-0");          // bắt đầu toán hạng mới âm (như iOS)
        s.entering = true;
    } else if (s.entering) {
        if (s.disp[0] == '-') {
            memmove(s.disp, s.disp + 1, strlen(s.disp));
        } else {
            memmove(s.disp + 1, s.disp, strlen(s.disp) + 1);
            s.disp[0] = '-';
        }
    } else {
        show_value(-cur_value());
    }
}

static void press_percent(void)
{
    if (s.error) {
        return;
    }
    show_value(cur_value() / 100.0);
    s.entering = false;
}

static void press_op(char op)
{
    if (s.error) {
        return;
    }
    double v = cur_value();
    if (s.op && s.entering) {
        double r;
        if (!apply(s.acc, s.op, v, &r)) {
            set_error();
            return;
        }
        s.acc = r;
        show_value(r);
    } else if (!s.op) {
        s.acc = v;
    }
    s.op = op;              // đang chờ toán hạng phải (bấm toán tử khác = đổi phép)
    s.entering = false;
}

static void press_equals(void)
{
    if (s.error) {
        return;
    }
    double r;
    if (s.op) {
        double rhs = cur_value();
        if (!apply(s.acc, s.op, rhs, &r)) {
            set_error();
            return;
        }
        s.last_op = s.op;
        s.last_rhs = rhs;
        s.op = 0;
    } else if (s.last_op) {
        if (!apply(cur_value(), s.last_op, s.last_rhs, &r)) {
            set_error();
            return;
        }
    } else {
        s.entering = false;
        return;
    }
    s.acc = r;
    show_value(r);
    s.entering = false;
}

static uint32_t pending_op_key(void)
{
    if (!s.op || s.entering || s.error) {
        return LV_BUTTONMATRIX_BUTTON_NONE;
    }
    switch (s.op) {
    case '/': return K_DIV;
    case '*': return K_MUL;
    case '-': return K_SUB;
    case '+': return K_ADD;
    default:  return LV_BUTTONMATRIX_BUTTON_NONE;
    }
}

// ---------- UI ----------

static void update_display(lv_obj_t *lbl)
{
    size_t n = strlen(s.disp);
    lv_obj_set_style_text_font(lbl, n > DISP_BIG_MAX ? &font_vi_28 : &lv_font_montserrat_48, 0);
    lv_label_set_text(lbl, s.disp);
}

static void keys_event_cb(lv_event_t *e)
{
    lv_obj_t *btnm = (lv_obj_t *)lv_event_get_target(e);
    lv_obj_t *lbl = (lv_obj_t *)lv_event_get_user_data(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(btnm);
    if (id >= K_COUNT) {
        return;
    }
    uint32_t prev_pending = pending_op_key();

    switch (id) {
    case K_AC:   reset_all(); break;
    case K_SIGN: press_sign(); break;
    case K_PCT:  press_percent(); break;
    case K_DIV:  press_op('/'); break;
    case K_MUL:  press_op('*'); break;
    case K_SUB:  press_op('-'); break;
    case K_ADD:  press_op('+'); break;
    case K_EQ:   press_equals(); break;
    case K_DOT:  press_dot(); break;
    case K_0:    press_digit('0'); break;
    case K_1:    press_digit('1'); break;
    case K_2:    press_digit('2'); break;
    case K_3:    press_digit('3'); break;
    case K_4:    press_digit('4'); break;
    case K_5:    press_digit('5'); break;
    case K_6:    press_digit('6'); break;
    case K_7:    press_digit('7'); break;
    case K_8:    press_digit('8'); break;
    case K_9:    press_digit('9'); break;
    default: break;
    }

    update_display(lbl);
    if (pending_op_key() != prev_pending) {
        lv_obj_invalidate(btnm);   // vẽ lại highlight toán tử chờ
    }
}

// Tô màu riêng: hàng trên xám nhạt chữ đen; toán tử đang chờ nền trắng chữ cam.
static void keys_draw_task_cb(lv_event_t *e)
{
    lv_obj_t *btnm = (lv_obj_t *)lv_event_get_target(e);
    lv_draw_task_t *t = lv_event_get_draw_task(e);
    lv_draw_dsc_base_t *base = (lv_draw_dsc_base_t *)lv_draw_task_get_draw_dsc(t);
    if (!base || base->part != LV_PART_ITEMS) {
        return;
    }
    uint32_t id = base->id1;
    bool top = id <= K_PCT;
    bool pending = id == pending_op_key();
    if (!top && !pending) {
        return;
    }
    bool pressed = lv_buttonmatrix_get_selected_button(btnm) == id && lv_obj_has_state(btnm, LV_STATE_PRESSED);

    lv_draw_fill_dsc_t *fill = lv_draw_task_get_fill_dsc(t);
    if (fill) {
        if (top) {
            fill->color = lv_color_hex(pressed ? COL_TOP_PR : COL_TOP);
        } else {
            fill->color = pressed ? lv_color_hex(COL_OP_PR) : lv_color_white();
        }
        fill->opa = LV_OPA_COVER;
    }
    lv_draw_label_dsc_t *label = lv_draw_task_get_label_dsc(t);
    if (label) {
        label->color = top ? lv_color_black() : THEME_ORANGE;
    }
}

static void calc_create(lv_obj_t *content)
{
    reset_all();
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    // Vùng hiển thị: label căn phải, bám đáy vùng (đổi font 48 ↔ 28 vẫn giữ đường đáy)
    lv_obj_t *disp = lv_obj_create(content);
    lv_obj_remove_style_all(disp);
    lv_obj_set_size(disp, THEME_SCREEN_W, DISP_H);
    lv_obj_set_pos(disp, 0, 0);
    lv_obj_remove_flag(disp, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lbl = lv_label_create(disp);
    lv_obj_set_width(lbl, THEME_SCREEN_W - 24);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_RIGHT, -12, 0);
    update_display(lbl);

    lv_obj_t *btnm = lv_buttonmatrix_create(content);
    lv_buttonmatrix_set_map(btnm, k_map);
    lv_buttonmatrix_set_ctrl_map(btnm, k_ctrl);
    lv_obj_set_size(btnm, THEME_SCREEN_W, CONTENT_H - DISP_H);
    lv_obj_set_pos(btnm, 0, DISP_H);

    // Nền ma trận: trong suốt
    lv_obj_set_style_bg_opa(btnm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btnm, 0, 0);
    lv_obj_set_style_shadow_width(btnm, 0, 0);
    lv_obj_set_style_outline_width(btnm, 0, 0);
    lv_obj_set_style_radius(btnm, 0, 0);
    lv_obj_set_style_pad_hor(btnm, 10, 0);
    lv_obj_set_style_pad_top(btnm, 4, 0);
    lv_obj_set_style_pad_bottom(btnm, 8, 0);
    lv_obj_set_style_pad_row(btnm, 6, 0);
    lv_obj_set_style_pad_column(btnm, 8, 0);

    // Phím số (mặc định)
    lv_obj_set_style_radius(btnm, LV_RADIUS_CIRCLE, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(btnm, lv_color_hex(COL_DIGIT), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(btnm, 220, LV_PART_ITEMS);
    lv_obj_set_style_border_width(btnm, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(btnm, 0, LV_PART_ITEMS);
    lv_obj_set_style_outline_width(btnm, 0, LV_PART_ITEMS);
    lv_obj_set_style_text_color(btnm, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_text_font(btnm, &font_vi_20, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(btnm, lv_color_hex(COL_DIGIT_PR), LV_PART_ITEMS | LV_STATE_PRESSED);
    // Toán tử (CHECKED)
    lv_obj_set_style_bg_color(btnm, THEME_ORANGE, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(btnm, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(btnm, lv_color_white(), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_width(btnm, 0, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(btnm, lv_color_hex(COL_OP_PR), LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED);

    lv_obj_add_flag(btnm, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(btnm, keys_draw_task_cb, LV_EVENT_DRAW_TASK_ADDED, NULL);
    lv_obj_add_event_cb(btnm, keys_event_cb, LV_EVENT_VALUE_CHANGED, lbl);
}

// lv_color_hex() là hàm → không dùng được trong khởi tạo tĩnh; dùng LV_COLOR_MAKE.
const app_desc_t app_calc = {
    .name = "Calculator",
    .icon = LV_SYMBOL_PLUS,
    .color = LV_COLOR_MAKE(0xFF, 0x9F, 0x0A),
    .create = calc_create,
    .destroy = NULL,
};
