// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Ngon ngu giao dien: tieng Viet (mac dinh) / English, chon trong Cai dat (ap dung sau khi khoi dong lai).
//
// Dich o tang LVGL: lv_label_set_text / _static / _fmt, lv_dropdown_set_options, lv_roller_set_options,
// lv_textarea_set_placeholder_text, lv_checkbox_set_text duoc boc bang -Wl,--wrap (main/CMakeLists.txt).
// Chuoi trung khoa trong ui/i18n_vi.inc thi hien ban tieng Viet; "SYMBOL text" dich phan text; option
// nhieu dong dich tung dong. Noi dung cua nguoi dung (ten tep, SSID, ghi chu...) dat bang i18n_label_raw().
// Nhan ben trong lv_textarea (noi dung go vao, lv_textarea_set_text) khong bao gio duoc dich.
// Chuoi tu snprintf: boc dinh dang bang TR().
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { LANG_VI = 0, LANG_EN = 1 } lang_t;

void i18n_init(void);                       // sau settings_init, truoc khi tao giao dien
lang_t i18n_lang(void);                     // ngon ngu dang chay (khong doi toi lan khoi dong sau)
const char *TR(const char *en);             // ban dich hoac chinh `en`
void i18n_label_raw(lv_obj_t *label, const char *text);   // dat chu KHONG dich

struct tm;
typedef enum {
    I18N_DATE_SHORT,   // "Tue, 15 Dec"            | "T3, 15/12"
    I18N_DATE_LONG,    // "Tuesday, 15 December"   | "Thứ Ba, 15 tháng 12"
    I18N_DATE_FULL,    // "Tuesday, 15 Dec 2026"   | "Thứ Ba, 15/12/2026"
} i18n_date_t;
size_t i18n_date(char *buf, size_t n, const struct tm *tm, i18n_date_t kind);
// Ten thu ngan cho lv_calendar ("CN".."T7" / "Su".."Sa"), 7 phan tu tu Chu nhat.
const char **i18n_day_names(void);

#ifdef __cplusplus
}
#endif
