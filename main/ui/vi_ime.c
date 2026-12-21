// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Xem ui/vi_ime.h.
#include "ui/vi_ime.h"

#include <string.h>
#include "ui/i18n.h"

// ---------------------------------------------------------------- bang nguyen am
// 12 nguyen am goc x 6 dau (khong, sac, huyen, hoi, nga, nang); chu thuong roi chu hoa.
enum { V_A, V_AW, V_AA, V_E, V_EE, V_I, V_O, V_OO, V_OW, V_U, V_UW, V_Y, NV };
static const char *const k_vowel_utf8[2][NV] = {
    {"aáàảãạ", "ăắằẳẵặ", "âấầẩẫậ", "eéèẻẽẹ", "êếềểễệ", "iíìỉĩị", "oóòỏõọ", "ôốồổỗộ", "ơớờởỡợ", "uúùủũụ",
     "ưứừửữự", "yýỳỷỹỵ"},
    {"AÁÀẢÃẠ", "ĂẮẰẲẴẶ", "ÂẤẦẨẪẬ", "EÉÈẺẼẸ", "ÊẾỀỂỄỆ", "IÍÌỈĨỊ", "OÓÒỎÕỌ", "ÔỐỒỔỖỘ", "ƠỚỜỞỠỢ", "UÚÙỦŨỤ",
     "ƯỨỪỬỮỰ", "YÝỲỶỸỴ"},
};
static uint32_t s_vtab[2][NV][6];
static bool s_vtab_ready;

#define CP_DD   0x0111u   // đ
#define CP_DDU  0x0110u   // Đ
#define MAXW    24        // ky tu toi da trong mot tu

static uint32_t utf8_next(const char **p)
{
    const uint8_t *s = (const uint8_t *)*p;
    uint32_t c = s[0];
    int n = 1;
    if (c >= 0xF0) {
        c = ((c & 7u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
        n = 4;
    } else if (c >= 0xE0) {
        c = ((c & 0xFu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
        n = 3;
    } else if (c >= 0xC0) {
        c = ((c & 0x1Fu) << 6) | (s[1] & 0x3Fu);
        n = 2;
    }
    *p += n;
    return c;
}

static size_t utf8_put(char *o, uint32_t c)
{
    if (c < 0x80) {
        o[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        o[0] = (char)(0xC0 | (c >> 6));
        o[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    o[0] = (char)(0xE0 | (c >> 12));
    o[1] = (char)(0x80 | ((c >> 6) & 0x3F));
    o[2] = (char)(0x80 | (c & 0x3F));
    return 3;
}

static void vtab_init(void)
{
    if (s_vtab_ready) {
        return;
    }
    for (int u = 0; u < 2; u++) {
        for (int v = 0; v < NV; v++) {
            const char *p = k_vowel_utf8[u][v];
            for (int t = 0; t < 6; t++) {
                s_vtab[u][v][t] = utf8_next(&p);
            }
        }
    }
    s_vtab_ready = true;
}

typedef struct {
    int8_t v;      // V_* hoac -1 (khong phai nguyen am)
    int8_t tone;   // 0..5
    bool up;
} vinfo_t;

static vinfo_t vinfo(uint32_t c)
{
    vinfo_t r = {-1, 0, false};
    for (int u = 0; u < 2; u++) {
        for (int v = 0; v < NV; v++) {
            for (int t = 0; t < 6; t++) {
                if (s_vtab[u][v][t] == c) {
                    r.v = (int8_t)v;
                    r.tone = (int8_t)t;
                    r.up = u != 0;
                    return r;
                }
            }
        }
    }
    return r;
}

static uint32_t vmake(int v, int tone, bool up)
{
    return s_vtab[up ? 1 : 0][v][tone];
}

static bool is_letter(uint32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == CP_DD || c == CP_DDU || vinfo(c).v >= 0;
}

static uint32_t lower_ascii(uint32_t c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

// Cum nguyen am cua am tiet: [*b, *e). "qu" va "gi" (khi con nguyen am phia sau) tinh la phu am.
static bool cluster(const uint32_t *w, int n, int *b, int *e)
{
    int i = 0;
    while (i < n && vinfo(w[i]).v < 0) {
        i++;
    }
    if (i == n) {
        return false;
    }
    if (i > 0 && i + 1 < n && vinfo(w[i + 1]).v >= 0) {
        uint32_t prev = lower_ascii(w[i - 1]);
        vinfo_t vi = vinfo(w[i]);
        if ((prev == 'q' && vi.v == V_U) || (prev == 'g' && vi.v == V_I && i == 1)) {
            i++;
        }
    }
    int j = i;
    while (j < n && vinfo(w[j]).v >= 0) {
        j++;
    }
    // Sau cum nguyen am chi duoc la phu am cuoi hop le
    char fin[4] = {0};
    int fl = n - j;
    if (fl > 2) {
        return false;
    }
    for (int k = 0; k < fl; k++) {
        uint32_t c = lower_ascii(w[j + k]);
        if (c > 'z' || c < 'a') {
            return false;
        }
        fin[k] = (char)c;
    }
    static const char *const ok[] = {"", "c", "ch", "m", "n", "ng", "nh", "p", "t"};
    bool good = false;
    for (size_t k = 0; k < sizeof(ok) / sizeof(ok[0]); k++) {
        if (strcmp(fin, ok[k]) == 0) {
            good = true;
        }
    }
    if (!good) {
        return false;
    }
    *b = i;
    *e = j;
    return true;
}

static int strip_tone(uint32_t *w, int n)
{
    int tone = 0;
    for (int i = 0; i < n; i++) {
        vinfo_t vi = vinfo(w[i]);
        if (vi.v >= 0 && vi.tone) {
            tone = vi.tone;
            w[i] = vmake(vi.v, 0, vi.up);
        }
    }
    return tone;
}

// Dat dau `tone` vao dung nguyen am (kieu cu: hòa, thủy).
static void place_tone(uint32_t *w, int n, int tone)
{
    int b, e;
    if (!tone || !cluster(w, n, &b, &e)) {
        return;
    }
    int pos = -1;
    for (int i = b; i < e; i++) {
        int v = vinfo(w[i]).v;
        if (v == V_OW) {
            pos = i;   // ươ: dau tren ơ
            break;
        }
        if (pos < 0 && (v == V_AW || v == V_AA || v == V_EE || v == V_OO || v == V_UW)) {
            pos = i;
        }
    }
    int len = e - b;
    if (pos < 0) {
        if (len == 1) {
            pos = b;
        } else if (e < n) {
            pos = e - 1;          // co phu am cuoi: toán, hoàng
        } else if (len == 2) {
            pos = b;              // hòa, mùa, tài
        } else {
            pos = b + 1;          // ngoài, khuỷu
        }
    }
    vinfo_t vi = vinfo(w[pos]);
    w[pos] = vmake(vi.v, tone, vi.up);
}

static int tone_of_key(char k)
{
    switch (k) {
    case 's': return 1;
    case 'f': return 2;
    case 'r': return 3;
    case 'x': return 4;
    case 'j': return 5;
    default: return 0;
    }
}

bool vi_telex(const char *word, char key, char *out, size_t n)
{
    vtab_init();
    uint32_t w[MAXW + 2];
    int len = 0;
    for (const char *p = word; *p;) {
        if (len >= MAXW) {
            return false;
        }
        w[len++] = utf8_next(&p);
    }
    if (len == 0 && !(key == 'w' || key == 'W')) {
        return false;
    }
    char k = (char)lower_ascii((uint8_t)key);
    bool kup = key >= 'A' && key <= 'Z';
    bool done = false;
    int b, e;
    bool has_cl = len > 0 && cluster(w, len, &b, &e);

    int t = tone_of_key(k);
    if (t) {
        if (!has_cl) {
            return false;
        }
        int cur = strip_tone(w, len);
        if (cur == t) {
            w[len++] = (uint32_t)(uint8_t)key;   // go lai: bo dau, giu chu
        } else {
            place_tone(w, len, t);
        }
        done = true;
    } else if (k == 'z') {
        if (!has_cl || strip_tone(w, len) == 0) {
            return false;
        }
        done = true;
    } else if (k == 'd') {
        if (len >= 1 && (w[0] == 'd' || w[0] == 'D') && (len == 1 || has_cl)) {
            w[0] = w[0] == 'd' ? CP_DD : CP_DDU;
            done = true;
        } else if (len >= 1 && (w[0] == CP_DD || w[0] == CP_DDU) && len == 1) {
            w[0] = w[0] == CP_DD ? 'd' : 'D';
            w[len++] = (uint32_t)(uint8_t)key;
            done = true;
        }
        if (!done) {
            return false;
        }
    } else if (k == 'a' || k == 'e' || k == 'o') {
        if (!has_cl) {
            return false;
        }
        int plain = k == 'a' ? V_A : (k == 'e' ? V_E : V_O);
        int hat = k == 'a' ? V_AA : (k == 'e' ? V_EE : V_OO);
        int other = k == 'a' ? V_AW : (k == 'o' ? V_OW : -1);
        for (int i = e - 1; i >= b && !done; i--) {
            vinfo_t vi = vinfo(w[i]);
            if (vi.v == plain || vi.v == other) {
                int tone = strip_tone(w, len);
                w[i] = vmake(hat, 0, vi.up);
                place_tone(w, len, tone);
                done = true;
            } else if (vi.v == hat) {
                int tone = strip_tone(w, len);
                w[i] = vmake(plain, 0, vi.up);
                w[len++] = (uint32_t)(uint8_t)key;
                place_tone(w, len, tone);
                done = true;
            }
        }
        if (!done) {
            return false;
        }
    } else if (k == 'w') {
        if (len == 0 || !has_cl) {
            // "w" dung rieng (dau tu, hoac sau phu am dau) -> ư
            for (int i = 0; i < len; i++) {
                if (vinfo(w[i]).v >= 0) {
                    return false;
                }
            }
            if (len > 0 && (w[len - 1] == 'w' || w[len - 1] == 'W')) {
                return false;
            }
            w[len++] = vmake(V_UW, 0, kup);
            done = true;
        } else {
            int tone = strip_tone(w, len);
            // uo -> ươ ; ươ + w -> uow
            for (int i = b; i + 1 < e && !done; i++) {
                vinfo_t a = vinfo(w[i]), c = vinfo(w[i + 1]);
                if ((a.v == V_U || a.v == V_UW) && (c.v == V_O || c.v == V_OW || c.v == V_OO)) {
                    if (a.v == V_UW && c.v == V_OW) {
                        w[i] = vmake(V_U, 0, a.up);
                        w[i + 1] = vmake(V_O, 0, c.up);
                        w[len++] = (uint32_t)(uint8_t)key;
                    } else {
                        w[i] = vmake(V_UW, 0, a.up);
                        w[i + 1] = vmake(V_OW, 0, c.up);
                    }
                    done = true;
                }
            }
            for (int i = e - 1; i >= b && !done; i--) {
                vinfo_t vi = vinfo(w[i]);
                int to = vi.v == V_A || vi.v == V_AA ? V_AW : (vi.v == V_O || vi.v == V_OO ? V_OW : (vi.v == V_U ? V_UW : -1));
                if (to >= 0) {
                    w[i] = vmake(to, 0, vi.up);
                    done = true;
                } else if (vi.v == V_AW || vi.v == V_OW || vi.v == V_UW) {
                    w[i] = vmake(vi.v == V_AW ? V_A : (vi.v == V_OW ? V_O : V_U), 0, vi.up);
                    w[len++] = (uint32_t)(uint8_t)key;
                    done = true;
                }
            }
            if (!done) {
                if (tone) {
                    place_tone(w, len, tone);
                }
                return false;
            }
            place_tone(w, len, tone);
        }
    } else {
        return false;
    }

    size_t o = 0;
    for (int i = 0; i < len; i++) {
        if (o + 4 >= n) {
            return false;
        }
        o += utf8_put(out + o, w[i]);
    }
    out[o] = 0;
    return true;
}

// ---------------------------------------------------------------- ban phim

#define BTN(w) (LV_BUTTONMATRIX_CTRL_POPOVER | (w))
#define FLG    LV_KEYBOARD_CTRL_BUTTON_FLAGS
#define K_VI   "VI"
#define K_EN   "EN"

#define MAP_LC(LANG)                                                                                     \
    {"1#", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", LV_SYMBOL_BACKSPACE, "\n",                \
     "ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_NEW_LINE, "\n",                      \
     "_", "-", "z", "x", "c", "v", "b", "n", "m", ".", ",", ":", "\n",                                  \
     LV_SYMBOL_KEYBOARD, LANG, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""}
#define MAP_UC(LANG)                                                                                     \
    {"1#", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",                \
     "abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_NEW_LINE, "\n",                      \
     "_", "-", "Z", "X", "C", "V", "B", "N", "M", ".", ",", ":", "\n",                                  \
     LV_SYMBOL_CLOSE, LANG, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""}

static const char *const k_lc_vi[] = MAP_LC(K_VI);
static const char *const k_lc_en[] = MAP_LC(K_EN);
static const char *const k_uc_vi[] = MAP_UC(K_VI);
static const char *const k_uc_en[] = MAP_UC(K_EN);

static const lv_buttonmatrix_ctrl_t k_ctrl[] = {
    FLG | 5, BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), BTN(4), LV_BUTTONMATRIX_CTRL_CHECKED | 7,
    FLG | 6, BTN(3), BTN(3), BTN(3), BTN(3), BTN(3), BTN(3), BTN(3), BTN(3), BTN(3), LV_BUTTONMATRIX_CTRL_CHECKED | 7,
    LV_BUTTONMATRIX_CTRL_CHECKED | BTN(1), LV_BUTTONMATRIX_CTRL_CHECKED | BTN(1), BTN(1), BTN(1), BTN(1), BTN(1), BTN(1),
    BTN(1), BTN(1), LV_BUTTONMATRIX_CTRL_CHECKED | BTN(1), LV_BUTTONMATRIX_CTRL_CHECKED | BTN(1),
    LV_BUTTONMATRIX_CTRL_CHECKED | BTN(1),
    FLG | 2, FLG | 2, LV_BUTTONMATRIX_CTRL_CHECKED | 2, 6, LV_BUTTONMATRIX_CTRL_CHECKED | 2, FLG | 2,
};

static int8_t s_on = -1;   // -1: chua dat -> theo ngon ngu giao dien

bool vi_ime_enabled(void)
{
    if (s_on < 0) {
        s_on = i18n_lang() == LANG_VI;
    }
    return s_on != 0;
}

static void apply_maps(lv_obj_t *kb)
{
    bool vi = vi_ime_enabled();
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, vi ? k_lc_vi : k_lc_en, k_ctrl);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, vi ? k_uc_vi : k_uc_en, k_ctrl);
}

void vi_ime_set_enabled(bool on)
{
    s_on = on;
}

// Tu dang go (cac chu cai ngay truoc con tro): tra ve so ky tu, ghi UTF-8 vao buf.
static int word_before_cursor(lv_obj_t *ta, char *buf, size_t n)
{
    const char *txt = lv_textarea_get_text(ta);
    uint32_t cur = lv_textarea_get_cursor_pos(ta);
    const char *p = txt;
    const char *ws = txt;   // dau tu hien tai
    int wn = 0;
    for (uint32_t i = 0; i < cur && *p; i++) {
        const char *q = p;
        uint32_t c = utf8_next(&p);
        if (is_letter(c)) {
            if (wn == 0) {
                ws = q;
            }
            wn++;
        } else {
            wn = 0;
        }
    }
    if (wn == 0 || wn > MAXW || (size_t)(p - ws) >= n) {
        return 0;
    }
    memcpy(buf, ws, (size_t)(p - ws));
    buf[p - ws] = 0;
    return wn;
}

static void kb_event_cb(lv_event_t *e)
{
    lv_obj_t *kb = lv_event_get_current_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) {
        return;
    }
    const char *txt = lv_buttonmatrix_get_button_text(kb, id);
    if (!txt) {
        return;
    }
    if (strcmp(txt, K_VI) == 0 || strcmp(txt, K_EN) == 0) {
        vi_ime_set_enabled(!vi_ime_enabled());
        apply_maps(kb);
        return;
    }
    lv_obj_t *ta = lv_keyboard_get_textarea(kb);
    char key = (txt[0] && !txt[1] && ((txt[0] >= 'a' && txt[0] <= 'z') || (txt[0] >= 'A' && txt[0] <= 'Z'))) ? txt[0] : 0;
    if (!key || !ta || !vi_ime_enabled() || lv_textarea_get_password_mode(ta) || lv_textarea_get_accepted_chars(ta)) {
        lv_keyboard_def_event_cb(e);
        return;
    }
    char word[MAXW * 3 + 4], out[MAXW * 3 + 8];
    int wn = word_before_cursor(ta, word, sizeof(word));
    if (!vi_telex(wn ? word : "", key, out, sizeof(out))) {
        lv_keyboard_def_event_cb(e);
        return;
    }
    for (int i = 0; i < wn; i++) {
        lv_textarea_delete_char(ta);
    }
    lv_textarea_add_text(ta, out);
}

void vi_ime_attach(lv_obj_t *kb)
{
    vtab_init();
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    lv_obj_remove_event_cb(kb, kb_event_cb);   // goi lai lan 2: khong gan trung (moi phim go 2 lan)
    lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    apply_maps(kb);
}
