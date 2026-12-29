// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// Giao diện Trợ lý AI XiaoZhi theo ngôn ngữ Dot-Matrix:
//   - Sân khấu ma trận chấm 15x7 phản ứng theo trạng thái (Ngủ / Nghe sóng âm / Suy nghĩ vòng chấm / Nói equalizer)
//   - Khung hội thoại terminal STT/TTS hỗ trợ đầy đủ Tiếng Việt
//   - Nút giữ nói (PTT) viên thuốc màu accent + màn hình mã kích hoạt 6 số Ndot
#include "apps/assistant_ui.h"
#include "sys/audio.h"
#include "ui/dot_gfx.h"
#include "ui/font_dot.h"
#include "ui/font_vi.h"
#include "ui/i18n.h"
#include "ui/kit.h"
#include "ui/theme.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_lvgl_port.h"

#define MAT_COLS   15
#define MAT_ROWS   7
#define MAT_CELLS  (MAT_COLS * MAT_ROWS)
#define ANIM_MS    45
#define MAX_LOG    6

static struct {
    lv_obj_t *root;
    lv_obj_t *stage;
    lv_obj_t *st_dot;
    lv_obj_t *st_lbl;
    lv_obj_t *chat_card;
    lv_obj_t *chat_box;
    lv_obj_t *last_user_lbl;
    lv_obj_t *act_card;
    lv_obj_t *act_code;
    lv_obj_t *ptt_btn;
    lv_obj_t *ptt_lbl;
    lv_timer_t *anim_tmr;

    aui_cb_t cb;
    aui_state_t state;
    uint32_t tick;
    uint8_t cells[MAT_CELLS];
    uint8_t acc[MAT_CELLS];
    float eq_smooth[MAT_COLS];
    bool ptt_down;
    int msg_cnt;
    char emotion[24];
} s_ui;

static void matrix_step(void)
{
    memset(s_ui.cells, 0, sizeof(s_ui.cells));
    memset(s_ui.acc, 0, sizeof(s_ui.acc));
    s_ui.tick++;
    float ph = (float)s_ui.tick * 0.18f;

    switch (s_ui.state) {
    case AUI_IDLE:
    case AUI_CONNECTING: {
        // Nhịp thở nhẹ ở tâm ma trận
        float pulse = 0.55f + 0.45f * sinf(ph * 0.7f);
        for (int r = 0; r < MAT_ROWS; r++) {
            for (int c = 0; c < MAT_COLS; c++) {
                float dx = (float)(c - 7) * 0.65f;
                float dy = (float)(r - 3);
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist <= 2.3f) {
                    int v = (int)((1.0f - dist / 2.6f) * 255.0f * pulse);
                    if (v > 255) v = 255;
                    s_ui.cells[r * MAT_COLS + c] = (uint8_t)v;
                    if (dist < 1.1f) s_ui.acc[r * MAT_COLS + c] = (s_ui.state == AUI_CONNECTING) ? 1 : 0;
                }
            }
        }
        break;
    }

    case AUI_LISTENING: {
        // Sóng âm chấm đối xứng với lõi màu accent
        for (int c = 0; c < MAT_COLS; c++) {
            float env = 1.0f - fabsf((float)(c - 7)) / 7.8f;
            float w = 0.35f + 0.65f * fabsf(sinf(ph * 1.4f + (float)c * 0.55f));
            int h = 1 + (int)(env * w * 3.4f);
            if (h > 3) h = 3;
            for (int dy = -h; dy <= h; dy++) {
                int r = 3 + dy;
                if (r < 0 || r >= MAT_ROWS) continue;
                int v = 255 - abs(dy) * 35;
                s_ui.cells[r * MAT_COLS + c] = (uint8_t)v;
                if (abs(c - 7) <= 2 || abs(dy) == h) {
                    s_ui.acc[r * MAT_COLS + c] = 1;
                }
            }
        }
        break;
    }

    case AUI_THINKING: {
        // Vòng chấm xoay kiểu Nothing OS
        static const int8_t ring[][2] = {
            {7, 1}, {9, 1}, {10, 2}, {10, 4}, {9, 5}, {7, 5}, {5, 5}, {4, 4}, {4, 2}, {5, 1}
        };
        const int n = (int)(sizeof(ring) / sizeof(ring[0]));
        int head = (int)(s_ui.tick / 2) % n;
        for (int i = 0; i < n; i++) {
            int d = (head - i + n) % n;
            int v = d == 0 ? 255 : d == 1 ? 200 : d == 2 ? 130 : d == 3 ? 70 : 28;
            int idx = ring[i][1] * MAT_COLS + ring[i][0];
            s_ui.cells[idx] = (uint8_t)v;
            if (d <= 1) s_ui.acc[idx] = 1;
        }
        // Chấm tâm mờ
        s_ui.cells[3 * MAT_COLS + 7] = 120;
        break;
    }

    case AUI_SPEAKING: {
        // Equalizer 15 cột phản ứng theo PCM thực tế từ audio_tap_read()
        int16_t pcm[256];
        uint32_t rate = 0;
        uint32_t got = audio_tap_read(pcm, 256, &rate);
        float energy = 0.0f;
        if (got > 0) {
            int64_t sum = 0;
            for (int i = 0; i < 256; i++) sum += abs(pcm[i]);
            energy = (float)(sum / 256) / 6000.0f;
            if (energy > 1.0f) energy = 1.0f;
        }
        // Nếu PCM quá yên tĩnh giữa câu, giữ dao động nền nhẹ
        float base = energy > 0.08f ? energy : (0.25f + 0.25f * fabsf(sinf(ph * 1.1f)));

        for (int c = 0; c < MAT_COLS; c++) {
            float shape = 0.55f + 0.45f * sinf(ph * 1.8f + (float)c * 0.9f);
            float center = 1.0f - fabsf((float)(c - 7)) * 0.06f;
            float target = base * shape * center * (float)MAT_ROWS;
            s_ui.eq_smooth[c] = s_ui.eq_smooth[c] * 0.55f + target * 0.45f;
            int bars = (int)(s_ui.eq_smooth[c] + 0.5f);
            if (bars < 1) bars = 1;
            if (bars > MAT_ROWS) bars = MAT_ROWS;
            for (int b = 0; b < bars; b++) {
                int r = MAT_ROWS - 1 - b;
                s_ui.cells[r * MAT_COLS + c] = (uint8_t)(160 + (b * 95) / MAT_ROWS);
                if (b == bars - 1 && bars >= 4) {
                    s_ui.acc[r * MAT_COLS + c] = 1; // đỉnh equalizer màu accent
                }
            }
        }
        break;
    }

    case AUI_ACTIVATION: {
        // Khung chấm nhấp nháy chờ ghép nối
        uint8_t v = (s_ui.tick & 8) ? 240 : 90;
        for (int c = 4; c <= 10; c++) {
            s_ui.cells[1 * MAT_COLS + c] = v;
            s_ui.cells[5 * MAT_COLS + c] = v;
        }
        for (int r = 1; r <= 5; r++) {
            s_ui.cells[r * MAT_COLS + 4]  = v;
            s_ui.cells[r * MAT_COLS + 10] = v;
        }
        s_ui.cells[3 * MAT_COLS + 7] = 255;
        s_ui.acc[3 * MAT_COLS + 7] = 1;
        break;
    }

    case AUI_ERROR:
    default: {
        // Dấu X chấm màu accent
        for (int i = -2; i <= 2; i++) {
            int idx1 = (3 + i) * MAT_COLS + (7 + i);
            int idx2 = (3 + i) * MAT_COLS + (7 - i);
            s_ui.cells[idx1] = 255;
            s_ui.cells[idx2] = 255;
            s_ui.acc[idx1] = 1;
            s_ui.acc[idx2] = 1;
        }
        break;
    }
    }
}

static void stage_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    lv_area_t inner = {coords.x1 + 8, coords.y1 + 6, coords.x2 - 8, coords.y2 - 6};
    dot_matrix_draw(layer, &inner, MAT_COLS, MAT_ROWS, s_ui.cells, s_ui.acc);
}

static void anim_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_ui.stage) return;
    matrix_step();
    lv_obj_invalidate(s_ui.stage);
}

static const char *state_label(aui_state_t s)
{
    switch (s) {
    case AUI_CONNECTING: return "CONNECTING...";
    case AUI_ACTIVATION: return "ACTIVATION REQUIRED";
    case AUI_LISTENING:  return "LISTENING...";
    case AUI_THINKING:   return "THINKING...";
    case AUI_SPEAKING:   return "SPEAKING";
    case AUI_ERROR:      return "ERROR";
    default:             return "READY · HI ESP";
    }
}

static void update_ptt_style(void)
{
    if (!s_ui.ptt_btn) return;
    bool active = s_ui.ptt_down || s_ui.state == AUI_LISTENING;
    const dot_palette_t *p = theme_pal();
    lv_obj_set_style_bg_color(s_ui.ptt_btn, lv_color_hex(active ? p->accent_hex : p->surface_hi_hex), 0);
    lv_obj_set_style_border_color(s_ui.ptt_btn, lv_color_hex(active ? p->accent_hex : p->border_hex), 0);
    lv_obj_set_style_text_color(s_ui.ptt_lbl, lv_color_hex(active ? p->on_accent_hex : p->ink_hex), 0);
    lv_label_set_text(s_ui.ptt_lbl, active ? "●  Listening..." : "●  Hold to talk");
}

static void ptt_ev_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_ui.ptt_down = true;
        update_ptt_style();
        if (s_ui.cb.on_ptt_down) s_ui.cb.on_ptt_down();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_ui.ptt_down) {
            s_ui.ptt_down = false;
            update_ptt_style();
            if (s_ui.cb.on_ptt_up) s_ui.cb.on_ptt_up();
        }
    }
}

static void append_chat_line(const char *prefix, const char *text, bool is_user)
{
    if (!s_ui.chat_box || !text || !*text) return;

    if (is_user && s_ui.last_user_lbl && lv_obj_is_valid(s_ui.last_user_lbl)) {
        char buf[300];
        snprintf(buf, sizeof(buf), "%s %s", prefix, text);
        i18n_label_raw(s_ui.last_user_lbl, buf);
        lv_obj_scroll_to_y(s_ui.chat_box, LV_COORD_MAX, LV_ANIM_OFF);
        return;
    }

    if (s_ui.msg_cnt >= MAX_LOG) {
        lv_obj_t *first = lv_obj_get_child(s_ui.chat_box, 0);
        if (first) {
            if (first == s_ui.last_user_lbl) s_ui.last_user_lbl = NULL;
            lv_obj_delete(first);
            s_ui.msg_cnt--;
        }
    }

    lv_obj_t *lbl = lv_label_create(s_ui.chat_box);
    lv_obj_set_width(lbl, LV_PCT(100));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(lbl, &font_vi_12, 0);
    if (is_user) theme_apply_muted(lbl);
    else         theme_apply_ink(lbl);

    char buf[300];
    snprintf(buf, sizeof(buf), "%s %s", prefix, text);
    i18n_label_raw(lbl, buf);
    s_ui.msg_cnt++;
    s_ui.last_user_lbl = is_user ? lbl : NULL;
    lv_obj_scroll_to_y(s_ui.chat_box, LV_COORD_MAX, LV_ANIM_OFF);
}

lv_obj_t *aui_create(lv_obj_t *parent, const aui_cb_t *cb)
{
    memset(&s_ui, 0, sizeof(s_ui));
    if (cb) s_ui.cb = *cb;
    s_ui.root = parent;
    s_ui.state = AUI_CONNECTING;

    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(parent, 12, 0);
    lv_obj_set_style_pad_top(parent, 4, 0);
    lv_obj_set_style_pad_bottom(parent, 8, 0);
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(parent, 6, 0);

    // 1. Sân khấu ma trận chấm 15x7
    s_ui.stage = lv_obj_create(parent);
    lv_obj_remove_style_all(s_ui.stage);
    theme_apply_card(s_ui.stage);
    lv_obj_set_style_radius(s_ui.stage, 12, 0);
    lv_obj_set_size(s_ui.stage, LV_PCT(100), 82);
    lv_obj_remove_flag(s_ui.stage, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.stage, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.stage, stage_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    // Chạm trực tiếp vào ma trận chấm cũng giữ để nói (PTT)
    lv_obj_add_event_cb(s_ui.stage, ptt_ev_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_ui.stage, ptt_ev_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.stage, ptt_ev_cb, LV_EVENT_PRESS_LOST, NULL);

    // 2. Dòng trạng thái + chấm màu
    lv_obj_t *st_row = lv_obj_create(parent);
    lv_obj_remove_style_all(st_row);
    lv_obj_set_size(st_row, LV_PCT(100), 16);
    lv_obj_set_flex_flow(st_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(st_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(st_row, 6, 0);
    lv_obj_remove_flag(st_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    s_ui.st_dot = lv_obj_create(st_row);
    lv_obj_remove_style_all(s_ui.st_dot);
    lv_obj_set_size(s_ui.st_dot, 6, 6);
    lv_obj_set_style_radius(s_ui.st_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ui.st_dot, theme_c_accent(), 0);
    lv_obj_set_style_bg_opa(s_ui.st_dot, LV_OPA_COVER, 0);

    s_ui.st_lbl = lv_label_create(st_row);
    lv_obj_set_style_text_font(s_ui.st_lbl, &font_vi_12, 0);
    theme_apply_muted(s_ui.st_lbl);
    lv_label_set_text(s_ui.st_lbl, state_label(AUI_CONNECTING));

    // 3. Khung hội thoại terminal (cuộn dọc)
    s_ui.chat_card = lv_obj_create(parent);
    lv_obj_remove_style_all(s_ui.chat_card);
    theme_apply_card(s_ui.chat_card);
    lv_obj_set_style_radius(s_ui.chat_card, 10, 0);
    lv_obj_set_style_pad_all(s_ui.chat_card, 8, 0);
    lv_obj_set_width(s_ui.chat_card, LV_PCT(100));
    lv_obj_set_flex_grow(s_ui.chat_card, 1);
    lv_obj_set_scroll_dir(s_ui.chat_card, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_ui.chat_card, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(s_ui.chat_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_ui.chat_card, 6, 0);
    s_ui.chat_box = s_ui.chat_card;

    // 3b. Thẻ mã kích hoạt (ẩn mặc định)
    s_ui.act_card = lv_obj_create(parent);
    lv_obj_remove_style_all(s_ui.act_card);
    theme_apply_card_hi(s_ui.act_card);
    lv_obj_set_style_radius(s_ui.act_card, 10, 0);
    lv_obj_set_style_pad_all(s_ui.act_card, 10, 0);
    lv_obj_set_width(s_ui.act_card, LV_PCT(100));
    lv_obj_set_flex_grow(s_ui.act_card, 1);
    lv_obj_set_flex_flow(s_ui.act_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_ui.act_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_ui.act_card, 6, 0);
    lv_obj_add_flag(s_ui.act_card, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *ah = lv_label_create(s_ui.act_card);
    lv_obj_set_style_text_font(ah, &font_vi_12, 0);
    theme_apply_muted(ah);
    lv_label_set_text(ah, "xiaozhi.me activation code");

    s_ui.act_code = lv_label_create(s_ui.act_card);
    lv_obj_set_style_text_font(s_ui.act_code, &font_dot_24, 0);
    theme_apply_accent_text(s_ui.act_code);
    lv_label_set_text(s_ui.act_code, "------");

    // 4. Nút PTT đáy màn
    s_ui.ptt_btn = lv_obj_create(parent);
    lv_obj_remove_style_all(s_ui.ptt_btn);
    lv_obj_set_size(s_ui.ptt_btn, LV_PCT(100), 38);
    lv_obj_set_style_radius(s_ui.ptt_btn, 19, 0);
    lv_obj_set_style_bg_opa(s_ui.ptt_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_ui.ptt_btn, 1, 0);
    lv_obj_remove_flag(s_ui.ptt_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_ui.ptt_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_ui.ptt_btn, ptt_ev_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_ui.ptt_btn, ptt_ev_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_ui.ptt_btn, ptt_ev_cb, LV_EVENT_PRESS_LOST, NULL);

    s_ui.ptt_lbl = lv_label_create(s_ui.ptt_btn);
    lv_obj_set_style_text_font(s_ui.ptt_lbl, &font_vi_14, 0);
    lv_obj_center(s_ui.ptt_lbl);
    update_ptt_style();

    matrix_step();
    s_ui.anim_tmr = lv_timer_create(anim_cb, ANIM_MS, NULL);
    return parent;
}

void aui_destroy(void)
{
    if (s_ui.anim_tmr) {
        lv_timer_delete(s_ui.anim_tmr);
    }
    memset(&s_ui, 0, sizeof(s_ui));
}

void aui_set_state(aui_state_t s)
{
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root) {
        s_ui.state = s;
        if (s != AUI_ACTIVATION) {
            lv_obj_remove_flag(s_ui.chat_card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_ui.act_card, LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(s_ui.st_lbl, state_label(s));
        lv_color_t dc = (s == AUI_LISTENING || s == AUI_ERROR) ? theme_c_accent()
                      : (s == AUI_SPEAKING || s == AUI_IDLE)   ? theme_c_good()
                      : theme_c_warn();
        lv_obj_set_style_bg_color(s_ui.st_dot, dc, 0);
        update_ptt_style();
    }
    lvgl_port_unlock();
}

void aui_set_activation_code(const char *code, const char *msg)
{
    (void)msg;
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root && s_ui.act_card) {
        s_ui.state = AUI_ACTIVATION;
        lv_obj_add_flag(s_ui.chat_card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_ui.act_card, LV_OBJ_FLAG_HIDDEN);
        i18n_label_raw(s_ui.act_code, (code && *code) ? code : "------");
        lv_label_set_text(s_ui.st_lbl, state_label(AUI_ACTIVATION));
    }
    lvgl_port_unlock();
}

void aui_set_user_text(const char *t)
{
    if (!t || !*t) return;
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root) append_chat_line(">", t, true);
    lvgl_port_unlock();
}

void aui_add_bot_text(const char *t)
{
    if (!t || !*t) return;
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root) append_chat_line("●", t, false);
    lvgl_port_unlock();
}

void aui_set_emotion(const char *emotion)
{
    if (!emotion || !*emotion) return;
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root) {
        strncpy(s_ui.emotion, emotion, sizeof(s_ui.emotion) - 1);
        s_ui.emotion[sizeof(s_ui.emotion) - 1] = '\0';
    }
    lvgl_port_unlock();
}

void aui_set_status(const char *t)
{
    if (!t || !*t) return;
    if (!lvgl_port_lock(0)) return;
    if (s_ui.root && s_ui.st_lbl) {
        lv_label_set_text(s_ui.st_lbl, t);
    }
    lvgl_port_unlock();
}
