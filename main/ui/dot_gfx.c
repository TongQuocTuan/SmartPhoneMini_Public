// DOT OS - Procedural Circular Dot-Matrix Graphics Primitives
#include "ui/dot_gfx.h"
#include "ui/theme.h"

#include <string.h>

// Mỗi icon gồm 2 mặt nạ 9x9 bit: `ink` (màu chữ chính) và `acc` (chấm nhấn màu accent)
typedef struct {
    uint16_t ink[9];
    uint16_t acc[9];
} dot_glyph9_t;

// Macro helper: chuyển chuỗi 9 ký tự ('#' = ink, '@' = accent, '.' = off) sang bitmask ở compile-time?
// Dùng số nhị phân 9-bit trực quan (bit 8 = trái, bit 0 = phải).
#define B9(a,b,c,d,e,f,g,h,i) \
    (((a)<<8)|((b)<<7)|((c)<<6)|((d)<<5)|((e)<<4)|((f)<<3)|((g)<<2)|((h)<<1)|(i))

static const dot_glyph9_t k_icons[DOT_ICON_COUNT] = {
    [DOT_ICON_CLOCK] = {
        .ink = {
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(1,0,0,0,1,0,0,0,1),
            B9(1,0,0,0,1,0,0,0,1),
            B9(1,0,0,0,0,1,1,0,1),
            B9(1,0,0,0,0,0,0,0,1),
            B9(1,0,0,0,0,0,0,0,1),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,1,1,1,1,1,0,0),
        },
        .acc = {
            0, 0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0, 0,
        },
    },
    [DOT_ICON_WEATHER] = {
        .ink = {
            0, 0, 0,
            B9(0,0,1,1,1,0,0,0,0),
            B9(0,1,1,1,1,1,0,0,0),
            B9(1,1,1,1,1,1,1,0,0),
            B9(1,1,1,1,1,1,1,0,0),
            B9(0,1,1,1,1,1,0,0,0),
            0,
        },
        .acc = {
            B9(0,0,0,0,0,0,1,0,0),
            B9(0,0,0,0,0,1,1,1,0),
            B9(0,0,0,0,1,1,1,1,1),
            B9(0,0,0,0,0,1,1,1,0),
            0, 0, 0, 0, 0,
        },
    },
    [DOT_ICON_AI] = {
        .ink = {
            B9(0,0,1,0,1,0,1,0,0),
            B9(0,1,0,1,0,1,0,1,0),
            B9(1,0,1,0,0,0,1,0,1),
            B9(0,1,0,0,0,0,0,1,0),
            B9(1,0,0,0,0,0,0,0,1),
            B9(0,1,0,0,0,0,0,1,0),
            B9(1,0,1,0,0,0,1,0,1),
            B9(0,1,0,1,0,1,0,1,0),
            B9(0,0,1,0,1,0,1,0,0),
        },
        .acc = {
            0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0,
        },
    },
    [DOT_ICON_SETTINGS] = {
        .ink = {
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,1,0,1,1,1,0,1,0),
            B9(0,0,1,1,0,1,1,0,0),
            B9(0,1,1,0,0,0,1,1,0),
            B9(1,1,0,0,0,0,0,1,1),
            B9(0,1,1,0,0,0,1,1,0),
            B9(0,0,1,1,0,1,1,0,0),
            B9(0,1,0,1,1,1,0,1,0),
            B9(0,0,0,0,1,0,0,0,0),
        },
        .acc = {
            0, 0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0, 0,
        },
    },
    [DOT_ICON_TORCH] = {
        .ink = {
            0, 0, 0,
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,0,1,0,1,0,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,0,0,1,0,0,0,0),
        },
        .acc = {
            B9(0,1,0,0,1,0,0,1,0),
            B9(0,0,1,0,1,0,1,0,0),
            0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0,
        },
    },
    [DOT_ICON_SUN] = {
        .ink = {
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,1,0,1,1,0,0),
            B9(1,0,1,0,0,0,1,0,1),
            B9(0,0,1,1,0,1,1,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,0,0,1,0,0,0,0),
        },
        .acc = {
            0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0,
        },
    },
    [DOT_ICON_PARTLY] = {
        .ink = {
            0, 0, 0,
            B9(0,0,1,1,1,0,0,0,0),
            B9(0,1,1,1,1,1,0,0,0),
            B9(1,1,1,1,1,1,1,0,0),
            B9(1,1,1,1,1,1,1,0,0),
            B9(0,1,1,1,1,1,0,0,0),
            0,
        },
        .acc = {
            B9(0,0,0,0,0,0,1,0,0),
            B9(0,0,0,0,0,1,1,1,0),
            B9(0,0,0,0,1,1,1,1,1),
            B9(0,0,0,0,0,1,1,1,0),
            0, 0, 0, 0, 0,
        },
    },
    [DOT_ICON_CLOUD] = {
        .ink = {
            0, 0,
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,1,1,1,1,1,1,0),
            B9(1,1,1,1,1,1,1,1,1),
            B9(1,1,1,1,1,1,1,1,1),
            B9(0,1,1,1,1,1,1,1,0),
            0,
        },
        .acc = {0},
    },
    [DOT_ICON_RAIN] = {
        .ink = {
            0,
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,1,1,1,1,1,1,0),
            B9(1,1,1,1,1,1,1,1,1),
            B9(0,1,1,1,1,1,1,1,0),
            0, 0, 0,
        },
        .acc = {
            0, 0, 0, 0, 0, 0,
            B9(0,0,1,0,1,0,1,0,0),
            B9(0,1,0,1,0,1,0,0,0),
            B9(0,0,1,0,1,0,1,0,0),
        },
    },
    [DOT_ICON_STORM] = {
        .ink = {
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,1,1,1,1,1,1,0),
            B9(1,1,1,1,1,1,1,1,1),
            B9(0,1,1,1,1,1,1,1,0),
            0, 0, 0, 0,
        },
        .acc = {
            0, 0, 0, 0, 0,
            B9(0,0,0,0,1,1,0,0,0),
            B9(0,0,0,1,1,0,0,0,0),
            B9(0,0,0,0,1,1,0,0,0),
            B9(0,0,0,1,0,0,0,0,0),
        },
    },
    [DOT_ICON_FOG] = {
        .ink = {
            0,
            B9(0,1,1,1,1,1,1,1,0),
            0,
            B9(1,1,1,1,1,1,1,0,0),
            0,
            B9(0,0,1,1,1,1,1,1,1),
            0,
            B9(0,1,1,1,1,1,1,0,0),
            0,
        },
        .acc = {0},
    },
    [DOT_ICON_SNOW] = {
        .ink = {
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,1,0,0,1,0,0,1,0),
            B9(0,0,1,0,1,0,1,0,0),
            B9(0,0,0,1,1,1,0,0,0),
            B9(1,1,1,1,0,1,1,1,1),
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,0,1,0,1,0,0),
            B9(0,1,0,0,1,0,0,1,0),
            B9(0,0,0,0,1,0,0,0,0),
        },
        .acc = {
            0, 0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0, 0,
        },
    },
    [DOT_ICON_WIFI] = {
        .ink = {
            0,
            B9(0,1,1,1,1,1,1,1,0),
            B9(1,0,0,0,0,0,0,0,1),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,0,1,1,1,0,0,0),
            0, 0, 0,
        },
        .acc = {
            0, 0, 0, 0, 0, 0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,0,0,0,1,0,0,0,0),
        },
    },
    [DOT_ICON_ALARM] = {
        .ink = {
            B9(0,1,1,0,0,0,1,1,0),
            B9(1,0,0,1,1,1,0,0,1),
            B9(0,0,1,0,0,0,1,0,0),
            B9(0,1,0,0,1,0,0,1,0),
            B9(0,1,0,0,1,1,0,1,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,1,0,0,0,1,0,0),
            B9(0,1,0,1,1,1,0,1,0),
            0,
        },
        .acc = {
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0, 0, 0, 0, 0, 0,
        },
    },
    [DOT_ICON_MIC] = {
        .ink = {
            B9(0,0,0,1,1,1,0,0,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,0,1,1,0,1,1,0,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,1,0,1,1,1,0,1,0),
            B9(0,1,0,0,0,0,0,1,0),
            B9(0,0,1,1,1,1,1,0,0),
            B9(0,0,0,0,1,0,0,0,0),
            B9(0,0,1,1,1,1,1,0,0),
        },
        .acc = {
            0, 0,
            B9(0,0,0,0,1,0,0,0,0),
            0, 0, 0, 0, 0, 0,
        },
    },
};

dot_icon_id_t dot_icon_for_wmo(int c)
{
    if (c == 0) return DOT_ICON_SUN;
    if (c <= 2) return DOT_ICON_PARTLY;
    if (c == 3) return DOT_ICON_CLOUD;
    if (c == 45 || c == 48) return DOT_ICON_FOG;
    if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82)) return DOT_ICON_RAIN;
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return DOT_ICON_SNOW;
    if (c >= 95) return DOT_ICON_STORM;
    return DOT_ICON_PARTLY;
}

typedef struct {
    dot_icon_id_t id;
    bool on_accent;
} icon_state_t;

static void icon_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    icon_state_t *st = lv_event_get_user_data(e);
    if (!st || st->id >= DOT_ICON_COUNT) return;

    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    int32_t w = lv_area_get_width(&coords);
    int32_t h = lv_area_get_height(&coords);
    int32_t side = w < h ? w : h;
    if (side < 9) return;

    const dot_glyph9_t *g = &k_icons[st->id];
    const dot_palette_t *p = theme_pal();
    lv_color_t c_ink = st->on_accent ? lv_color_hex(p->on_accent_hex) : lv_color_hex(p->ink_hex);
    lv_color_t c_acc = st->on_accent ? lv_color_hex(p->on_accent_hex) : lv_color_hex(p->accent_hex);

    int32_t pitch = side / 9;
    if (pitch < 2) pitch = 2;
    int32_t d = pitch >= 4 ? pitch - 1 : (pitch == 3 ? 2 : 2);
    int32_t grid_px = pitch * 9;
    int32_t ox = coords.x1 + (w - grid_px) / 2 + (pitch - d) / 2;
    int32_t oy = coords.y1 + (h - grid_px) / 2 + (pitch - d) / 2;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    for (int r = 0; r < 9; r++) {
        uint16_t ri = g->ink[r];
        uint16_t ra = g->acc[r];
        if (!ri && !ra) continue;
        int32_t y1 = oy + r * pitch;
        for (int c = 0; c < 9; c++) {
            uint16_t bit = (uint16_t)(1u << (8 - c));
            if (!(ri & bit) && !(ra & bit)) continue;
            dsc.bg_color = (ra & bit) ? c_acc : c_ink;
            lv_area_t a = {ox + c * pitch, y1, ox + c * pitch + d - 1, y1 + d - 1};
            lv_draw_rect(layer, &dsc, &a);
        }
    }
}

static void free_ud_cb(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

lv_obj_t *dot_icon_create(lv_obj_t *parent, dot_icon_id_t id, int32_t size_px)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, size_px, size_px);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    icon_state_t *st = lv_malloc(sizeof(*st));
    st->id = id < DOT_ICON_COUNT ? id : DOT_ICON_CLOCK;
    st->on_accent = false;
    lv_obj_set_user_data(obj, st);
    lv_obj_add_event_cb(obj, icon_draw_cb, LV_EVENT_DRAW_MAIN, st);
    lv_obj_add_event_cb(obj, free_ud_cb, LV_EVENT_DELETE, st);
    return obj;
}

void dot_icon_set_id(lv_obj_t *icon, dot_icon_id_t id)
{
    icon_state_t *st = icon ? lv_obj_get_user_data(icon) : NULL;
    if (!st || id >= DOT_ICON_COUNT || st->id == id) return;
    st->id = id;
    lv_obj_invalidate(icon);
}

void dot_icon_set_inverted(lv_obj_t *icon, bool on_accent)
{
    icon_state_t *st = icon ? lv_obj_get_user_data(icon) : NULL;
    if (!st || st->on_accent == on_accent) return;
    st->on_accent = on_accent;
    lv_obj_invalidate(icon);
}

// ---------------------------------------------------------------- divider

static void divider_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = theme_c_border();
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    int32_t cy = (coords.y1 + coords.y2) / 2;
    for (int32_t x = coords.x1; x <= coords.x2 - 2; x += 5) {
        lv_area_t a = {x, cy, x + 1, cy + 1};
        lv_draw_rect(layer, &dsc, &a);
    }
}

lv_obj_t *dot_divider_create(lv_obj_t *parent, int32_t w)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, 4);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(obj, divider_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    return obj;
}

// ---------------------------------------------------------------- dot bar

typedef struct {
    uint8_t segs;
    uint8_t pct;
    bool    use_accent;
} dot_bar_state_t;

static void bar_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    dot_bar_state_t *st = lv_event_get_user_data(e);
    if (!st || st->segs == 0) return;

    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    int32_t w = lv_area_get_width(&coords);
    int32_t h = lv_area_get_height(&coords);
    if (w <= 0 || h <= 0) return;

    int filled = (st->pct * st->segs + 50) / 100;
    if (st->pct > 0 && filled == 0) filled = 1;

    int32_t step = w / st->segs;
    int32_t dot_d = h;
    if (dot_d > step - 2) dot_d = step - 2;
    if (dot_d < 2) dot_d = 2;

    int32_t ox = coords.x1 + (w - step * st->segs) / 2 + (step - dot_d) / 2;
    int32_t oy = coords.y1 + (h - dot_d) / 2;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    lv_color_t c_on  = st->use_accent ? theme_c_accent() : theme_c_ink();
    lv_color_t c_off = theme_c_dot_grid();

    for (int i = 0; i < st->segs; i++) {
        dsc.bg_color = (i < filled) ? c_on : c_off;
        lv_area_t a = {ox + i * step, oy, ox + i * step + dot_d - 1, oy + dot_d - 1};
        lv_draw_rect(layer, &dsc, &a);
    }
}

lv_obj_t *dot_bar_create(lv_obj_t *parent, uint8_t segments, int32_t w, int32_t h, bool use_accent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    dot_bar_state_t *st = lv_malloc(sizeof(*st));
    st->segs = segments ? segments : 16;
    st->pct = 0;
    st->use_accent = use_accent;
    lv_obj_set_user_data(obj, st);
    lv_obj_add_event_cb(obj, bar_draw_cb, LV_EVENT_DRAW_MAIN, st);
    lv_obj_add_event_cb(obj, free_ud_cb, LV_EVENT_DELETE, st);
    return obj;
}

void dot_bar_set(lv_obj_t *bar, uint8_t pct)
{
    dot_bar_state_t *st = bar ? lv_obj_get_user_data(bar) : NULL;
    if (!st) return;
    if (pct > 100) pct = 100;
    if (st->pct == pct) return;
    st->pct = pct;
    lv_obj_invalidate(bar);
}

// ---------------------------------------------------------------- dot matrix draw

void dot_matrix_draw(lv_layer_t *layer, const lv_area_t *area,
                     int cols, int rows,
                     const uint8_t *intensities,
                     const uint8_t *accent_flags)
{
    if (!layer || !area || cols <= 0 || rows <= 0 || !intensities) return;
    int32_t w = lv_area_get_width(area);
    int32_t h = lv_area_get_height(area);
    int32_t px = w / cols;
    int32_t py = h / rows;
    int32_t pitch = px < py ? px : py;
    if (pitch < 3) pitch = 3;

    int32_t max_d = pitch - 2;
    if (max_d < 2) max_d = 2;
    int32_t ox = area->x1 + (w - cols * pitch) / 2;
    int32_t oy = area->y1 + (h - rows * pitch) / 2;

    const dot_palette_t *p = theme_pal();
    lv_color_t c_dim = lv_color_hex(p->dot_grid_hex);
    lv_color_t c_ink = lv_color_hex(p->ink_hex);
    lv_color_t c_acc = lv_color_hex(p->accent_hex);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int idx = r * cols + c;
            uint8_t v = intensities[idx];
            bool is_acc = accent_flags && accent_flags[idx];

            int32_t d;
            if (v < 24) {
                // Chấm nền tắt mờ kiểu ma trận LED Nothing
                d = max_d >= 6 ? 2 : 1;
                dsc.bg_color = c_dim;
            } else {
                d = 2 + ((max_d - 2) * v) / 255;
                if (d < 2) d = 2;
                dsc.bg_color = is_acc ? c_acc : lv_color_mix(c_ink, c_dim, v);
            }

            int32_t x1 = ox + c * pitch + (pitch - d) / 2;
            int32_t y1 = oy + r * pitch + (pitch - d) / 2;
            lv_area_t a = {x1, y1, x1 + d - 1, y1 + d - 1};
            lv_draw_rect(layer, &dsc, &a);
        }
    }
}
