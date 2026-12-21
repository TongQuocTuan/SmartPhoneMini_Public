// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Xem ui/i18n.h.
#include "ui/i18n.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sys/settings.h"

static const char *TAG = "i18n";

typedef struct {
    const char *en;
    const char *vi;
} tr_t;

static const tr_t k_vi[] = {
#include "ui/i18n_vi.inc"
};
#define NTR  (sizeof(k_vi) / sizeof(k_vi[0]))
#define HSZ  1024u                 // bang bam mo (>= 2 x NTR)
#define TBUF 384                   // chuoi dich ghep (SYMBOL + text) tren stack

_Static_assert(NTR * 2 <= HSZ, "i18n: tang HSZ");

static uint16_t *s_hash;           // chi so + 1 vao k_vi; NULL = English (khong dich)
static lang_t s_lang = LANG_EN;
static bool s_tr_on;               // dich hay khong (= s_lang == VI va co bang bam)

static uint32_t fnv(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

void i18n_init(void)
{
    s_lang = settings_get_lang() == 0 ? LANG_VI : LANG_EN;
    if (s_hash) {
        return;
    }
    s_hash = heap_caps_calloc(HSZ, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_hash) {
        s_lang = LANG_EN;
        return;
    }
    s_tr_on = s_lang == LANG_VI;
    for (size_t i = 0; i < NTR; i++) {
        uint32_t h = fnv(k_vi[i].en) & (HSZ - 1);
        while (s_hash[h]) {
            h = (h + 1) & (HSZ - 1);
        }
        s_hash[h] = (uint16_t)(i + 1);
    }
    ESP_LOGI(TAG, "tieng Viet: %u chuoi", (unsigned)NTR);
}

lang_t i18n_lang(void)
{
    return s_lang;
}

static const char *lookup(const char *s)
{
    if (!s_tr_on || !s || !*s) {
        return NULL;
    }
    uint32_t h = fnv(s) & (HSZ - 1);
    while (s_hash[h]) {
        const tr_t *t = &k_vi[s_hash[h] - 1];
        if (strcmp(t->en, s) == 0) {
            return t->vi;
        }
        h = (h + 1) & (HSZ - 1);
    }
    return NULL;
}

const char *TR(const char *en)
{
    const char *r = lookup(en);
    return r ? r : en;
}

// LV_SYMBOL_* = U+F000..U+F8FF: 3 byte EF 80..A3 xx
static bool sym_prefix(const char *s)
{
    const uint8_t *u = (const uint8_t *)s;
    return u[0] == 0xEF && u[1] >= 0x80 && u[1] <= 0xA3 && u[2] && u[3] == ' ';
}

// Dich ca chuoi; khong co thi "SYMBOL text" -> SYMBOL + dich(text) (ghi vao buf).
static const char *tr_buf(const char *s, char *buf, size_t n)
{
    if (!s_tr_on || !s) {
        return s;
    }
    const char *r = lookup(s);
    if (r) {
        return r;
    }
    if (sym_prefix(s) && (r = lookup(s + 4)) != NULL) {
        snprintf(buf, n, "%.4s%s", s, r);
        return buf;
    }
    return s;
}

// Option nhieu dong: dich tung dong. NULL neu khong doi gi (hoac het bo nho).
static char *tr_lines(const char *opts)
{
    if (!s_tr_on || !opts) {
        return NULL;
    }
    size_t cap = strlen(opts) * 3 + 64;
    char *out = lv_malloc(cap);
    if (!out) {
        return NULL;
    }
    size_t o = 0;
    bool changed = false;
    char line[128], b[TBUF];
    const char *p = opts;
    for (;;) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len >= sizeof(line)) {
            len = sizeof(line) - 1;
        }
        memcpy(line, p, len);
        line[len] = 0;
        const char *t = tr_buf(line, b, sizeof(b));
        changed |= t != line;
        size_t tl = strlen(t);
        if (o + tl + 2 > cap) {
            lv_free(out);
            return NULL;
        }
        memcpy(out + o, t, tl);
        o += tl;
        if (!e) {
            break;
        }
        out[o++] = '\n';
        p = e + 1;
    }
    out[o] = 0;
    if (!changed) {
        lv_free(out);
        return NULL;
    }
    return out;
}

// ---------------------------------------------------------------- ngay thang

static const char *const k_wd_vi[7] = {"Chủ Nhật", "Thứ Hai", "Thứ Ba", "Thứ Tư", "Thứ Năm", "Thứ Sáu", "Thứ Bảy"};
static const char *k_wd_short_vi[7] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};
static const char *k_wd_short_en[7] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};

size_t i18n_date(char *buf, size_t n, const struct tm *tm, i18n_date_t kind)
{
    if (s_lang != LANG_VI) {
        static const char *const f[3] = {"%a, %d %b", "%A, %d %B", "%A, %d %b %Y"};
        return strftime(buf, n, f[kind], tm);
    }
    int wd = tm->tm_wday >= 0 && tm->tm_wday < 7 ? tm->tm_wday : 0;
    int r;
    if (kind == I18N_DATE_SHORT) {
        r = snprintf(buf, n, "%s, %d/%d", k_wd_short_vi[wd], tm->tm_mday, tm->tm_mon + 1);
    } else if (kind == I18N_DATE_LONG) {
        r = snprintf(buf, n, "%s, %d tháng %d", k_wd_vi[wd], tm->tm_mday, tm->tm_mon + 1);
    } else {
        r = snprintf(buf, n, "%s, %d/%d/%d", k_wd_vi[wd], tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900);
    }
    return r < 0 ? 0 : ((size_t)r >= n ? n - 1 : (size_t)r);
}

const char **i18n_day_names(void)
{
    return s_lang == LANG_VI ? k_wd_short_vi : k_wd_short_en;
}

// ---------------------------------------------------------------- ham boc (-Wl,--wrap)

void __real_lv_label_set_text(lv_obj_t *obj, const char *text);
void __real_lv_label_set_text_static(lv_obj_t *obj, const char *text);
void __real_lv_dropdown_set_options(lv_obj_t *obj, const char *options);
void __real_lv_roller_set_options(lv_obj_t *obj, const char *options, lv_roller_mode_t mode);
void __real_lv_textarea_set_placeholder_text(lv_obj_t *obj, const char *txt);
void __real_lv_checkbox_set_text(lv_obj_t *obj, const char *txt);

void i18n_label_raw(lv_obj_t *label, const char *text)
{
    __real_lv_label_set_text(label, text);
}

// Nhan ben trong o nhap (lv_textarea, ke ca lop con nhu spinbox) giu noi dung nguoi dung go:
// lv_textarea_set_text / lv_textarea_get_text di qua nhan nay, nen khong bao gio dich o day.
static bool user_label(const lv_obj_t *obj)
{
    if (!s_tr_on || !obj) {
        return false;
    }
    const lv_obj_t *par = lv_obj_get_parent(obj);
    return par && lv_obj_has_class(par, &lv_textarea_class);
}

void __wrap_lv_label_set_text(lv_obj_t *obj, const char *text)
{
    if (user_label(obj)) {
        __real_lv_label_set_text(obj, text);
        return;
    }
    char b[TBUF];
    __real_lv_label_set_text(obj, tr_buf(text, b, sizeof(b)));
}

void __wrap_lv_label_set_text_static(lv_obj_t *obj, const char *text)
{
    const char *r = user_label(obj) ? NULL : lookup(text);   // chi dich trung khop (ban dich trong bang tinh)
    __real_lv_label_set_text_static(obj, r ? r : text);
}

void __wrap_lv_label_set_text_fmt(lv_obj_t *obj, const char *fmt, ...)
{
    char b[TBUF];
    va_list ap;
    va_start(ap, fmt);
    lv_label_set_text_vfmt(obj, user_label(obj) ? fmt : tr_buf(fmt, b, sizeof(b)), ap);
    va_end(ap);
}

void __wrap_lv_dropdown_set_options(lv_obj_t *obj, const char *options)
{
    char *t = tr_lines(options);
    __real_lv_dropdown_set_options(obj, t ? t : options);
    if (t) {
        lv_free(t);
    }
}

void __wrap_lv_roller_set_options(lv_obj_t *obj, const char *options, lv_roller_mode_t mode)
{
    char *t = tr_lines(options);
    __real_lv_roller_set_options(obj, t ? t : options, mode);
    if (t) {
        lv_free(t);
    }
}

void __wrap_lv_textarea_set_placeholder_text(lv_obj_t *obj, const char *txt)
{
    char b[TBUF];
    __real_lv_textarea_set_placeholder_text(obj, tr_buf(txt, b, sizeof(b)));
}

void __wrap_lv_checkbox_set_text(lv_obj_t *obj, const char *txt)
{
    char b[TBUF];
    __real_lv_checkbox_set_text(obj, tr_buf(txt, b, sizeof(b)));
}
