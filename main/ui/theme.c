// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Theme "Liquid Glass".
// - Hình nền: gradient chéo 3 màu + 3 đốm màu mềm (falloff bậc hai), tính bằng số nguyên
//   một lần lúc boot vào buffer RGB565 240x320 (153 600 B) trong PSRAM, dither Bayer 4x4
//   để tránh banding khi lượng tử hoá xuống 565. LVGL vẽ nó như ảnh RGB565 thường
//   (esp_lvgl_port tự swap byte khi gửi SPI → KHÔNG pre-swap ở đây).
// - Kính: nền trắng opa 25 %, viền 1 px trắng opa 50 %, bo 20, không shadow, không blur.
//   Vì nền phía dưới là gradient mượt nên tấm kính mờ trông như đã blur (rẻ).
#include "ui/theme.h"
#include "ui/font_vi.h"

#include <stdint.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "theme";

#define WP_W  THEME_SCREEN_W
#define WP_H  THEME_SCREEN_H

// Đốm màu mềm: tâm, bán kính², màu, cường độ (0..256)
typedef struct {
    int16_t cx, cy;
    int32_t r2;
    uint8_t r, g, b;
    uint16_t strength;
} blob_t;

// Bảng hình nền: gradient chéo 3 màu (trên-trái → dưới-phải) + 3 đốm màu.
typedef struct {
    const char *name;
    uint8_t grad[3][3];
    blob_t blobs[3];
} palette_t;

static const palette_t k_palettes[THEME_WALLPAPER_COUNT] = {
    {"Aurora", {{0x1B, 0x2A, 0x6B}, {0x6A, 0x3F, 0xB5}, {0xC2, 0x50, 0x7A}}, {
        { 18, 205, 165 * 165, 0x38, 0xD0, 0xF0, 150},
        {222,  48, 150 * 150, 0xFF, 0x6E, 0xC7, 140},
        {196, 300, 135 * 135, 0xFF, 0x9F, 0x45, 150},
    }},
    {"Ocean", {{0x08, 0x1A, 0x3A}, {0x0E, 0x4F, 0x86}, {0x14, 0x8F, 0x9A}}, {
        { 30,  70, 160 * 160, 0x3A, 0x7B, 0xFF, 140},
        {220, 190, 150 * 150, 0x4F, 0xE3, 0xF0, 130},
        { 60, 300, 140 * 140, 0x30, 0xD1, 0xA0, 120},
    }},
    {"Sunset", {{0x34, 0x1A, 0x48}, {0xB0, 0x3E, 0x6A}, {0xF0, 0x8A, 0x4B}}, {
        {210,  40, 150 * 150, 0x8E, 0x5B, 0xFF, 130},
        { 20, 180, 160 * 160, 0xFF, 0x5E, 0x7E, 130},
        {200, 300, 150 * 150, 0xFF, 0xC1, 0x5E, 150},
    }},
    {"Graphite", {{0x12, 0x14, 0x17}, {0x26, 0x2A, 0x31}, {0x3A, 0x40, 0x49}}, {
        { 30,  60, 160 * 160, 0x5A, 0x63, 0x72, 110},
        {220, 200, 150 * 150, 0x48, 0x55, 0x6A, 100},
        { 80, 310, 140 * 140, 0x6A, 0x74, 0x84,  90},
    }},
};

// Ma trận Bayer 4x4 (0..15)
static const uint8_t k_bayer4[16] = {
    0,  8,  2, 10,
    12, 4, 14,  6,
    3, 11,  1,  9,
    15, 7, 13,  5,
};

static uint16_t *s_wp_buf;
static lv_image_dsc_t s_wp_dsc;
static bool s_wp_ok;
static uint16_t *s_dim_buf;       // hinh nen + phu den (Control Center), tinh san
static lv_image_dsc_t s_dim_dsc;
static uint8_t s_dim_opa;         // 0 = chua tinh / phai tinh lai
static uint8_t s_wp_idx;

static lv_style_t s_style_screen;
static lv_style_t s_style_glass;
static lv_style_t s_style_glass_pressed;
static bool s_inited;

static inline int lerp8(int a, int b, int t256)
{
    return a + (((b - a) * t256) >> 8);
}

static void wallpaper_generate(uint16_t *dst, const palette_t *p)
{
    const uint8_t (*k_grad)[3] = p->grad;
    // t = hình chiếu của (x,y) lên đường chéo (W,H), chuẩn hoá về 0..512
    const int32_t denom = (int32_t)WP_W * WP_W + (int32_t)WP_H * WP_H;

    for (int y = 0; y < WP_H; y++) {
        uint16_t *row = dst + y * WP_W;
        for (int x = 0; x < WP_W; x++) {
            int32_t t = ((int32_t)x * WP_W + (int32_t)y * WP_H) * 512 / denom;
            if (t > 512) {
                t = 512;
            }
            int r, g, b;
            if (t < 256) {
                r = lerp8(k_grad[0][0], k_grad[1][0], t);
                g = lerp8(k_grad[0][1], k_grad[1][1], t);
                b = lerp8(k_grad[0][2], k_grad[1][2], t);
            } else {
                int t2 = t - 256;
                r = lerp8(k_grad[1][0], k_grad[2][0], t2);
                g = lerp8(k_grad[1][1], k_grad[2][1], t2);
                b = lerp8(k_grad[1][2], k_grad[2][2], t2);
            }

            for (int i = 0; i < 3; i++) {
                const blob_t *bl = &p->blobs[i];
                int32_t dx = x - bl->cx;
                int32_t dy = y - bl->cy;
                int32_t d2 = dx * dx + dy * dy;
                if (d2 >= bl->r2) {
                    continue;
                }
                // q = 1 - d²/r² (0..256), w = q² (0..256) → falloff bậc hai mềm
                int32_t q = 256 - (d2 * 256) / bl->r2;
                int32_t w = (q * q) >> 8;
                int32_t a = (w * bl->strength) >> 8;
                r += ((bl->r - r) * a) >> 8;
                g += ((bl->g - g) * a) >> 8;
                b += ((bl->b - b) * a) >> 8;
            }

            // Dither có thứ tự trước khi cắt xuống 5/6/5 bit
            int d = k_bayer4[((y & 3) << 2) | (x & 3)];
            r += d >> 1;          // 0..7 (bước 5 bit = 8)
            g += d >> 2;          // 0..3 (bước 6 bit = 4)
            b += d >> 1;
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            if (r < 0) r = 0;
            if (g < 0) g = 0;
            if (b < 0) b = 0;

            row[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
}

static void styles_init(void)
{
    lv_style_init(&s_style_screen);
    lv_style_set_bg_color(&s_style_screen, lv_color_hex(0x1B2A6B));
    lv_style_set_bg_opa(&s_style_screen, LV_OPA_COVER);
    lv_style_set_text_color(&s_style_screen, lv_color_white());
    lv_style_set_text_font(&s_style_screen, &font_vi_14);

    lv_style_init(&s_style_glass);
    lv_style_set_bg_color(&s_style_glass, lv_color_white());
    lv_style_set_bg_opa(&s_style_glass, 64);              // ~25 %
    lv_style_set_border_color(&s_style_glass, lv_color_white());
    lv_style_set_border_width(&s_style_glass, 1);
    lv_style_set_border_opa(&s_style_glass, 128);         // ~50 %
    lv_style_set_radius(&s_style_glass, 20);
    lv_style_set_shadow_width(&s_style_glass, 0);
    lv_style_set_outline_width(&s_style_glass, 0);
    lv_style_set_text_color(&s_style_glass, lv_color_white());

    lv_style_init(&s_style_glass_pressed);
    lv_style_set_bg_opa(&s_style_glass_pressed, 115);     // ~45 %
    lv_style_set_border_opa(&s_style_glass_pressed, 190); // ~75 %
}

void theme_init(void)
{
    if (s_inited) {
        return;
    }
    s_inited = true;
    styles_init();

    // Phong co dau tieng Viet cho moi thu ngoai screen cua theme: popup/hop thoai/panel o layer_top,
    // layer_sys va widget dung font cua theme mac dinh LVGL (truoc la Montserrat 14 khong dau).
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_theme_t *th = lv_theme_default_init(disp, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_RED),
                                               false, &font_vi_14);
        lv_display_set_theme(disp, th);
        lv_obj_set_style_text_font(lv_display_get_layer_top(disp), &font_vi_14, 0);
        lv_obj_set_style_text_font(lv_display_get_layer_sys(disp), &font_vi_14, 0);
    }

    const size_t sz = (size_t)WP_W * WP_H * sizeof(uint16_t);
    s_wp_buf = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_wp_buf) {
        ESP_LOGE(TAG, "Không cấp phát được %u B PSRAM cho hình nền — dùng gradient dự phòng", (unsigned)sz);
        return;
    }
    wallpaper_generate(s_wp_buf, &k_palettes[0]);

    s_wp_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_wp_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_wp_dsc.header.flags = 0;
    s_wp_dsc.header.w = WP_W;
    s_wp_dsc.header.h = WP_H;
    s_wp_dsc.header.stride = WP_W * sizeof(uint16_t);
    s_wp_dsc.data_size = sz;
    s_wp_dsc.data = (const uint8_t *)s_wp_buf;
    s_wp_ok = true;
    ESP_LOGI(TAG, "Hình nền %dx%d RGB565 trong PSRAM", WP_W, WP_H);
}

// Có trong LVGL nhưng không nằm ở header công khai.
void lv_image_cache_drop(const void *src);
static void dim_refresh(void);

const char *theme_wallpaper_name(uint8_t idx)
{
    return idx < THEME_WALLPAPER_COUNT ? k_palettes[idx].name : "";
}

uint8_t theme_wallpaper_index(void)
{
    return s_wp_idx;
}

void theme_set_wallpaper(uint8_t idx)
{
    if (idx >= THEME_WALLPAPER_COUNT || !s_wp_ok || idx == s_wp_idx) {
        return;
    }
    s_wp_idx = idx;
    wallpaper_generate(s_wp_buf, &k_palettes[idx]);
    lv_image_cache_drop(&s_wp_dsc);
    dim_refresh();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

bool theme_set_wallpaper_pixels(const uint16_t *px)
{
    if (!s_wp_ok || !px) {
        return false;
    }
    memcpy(s_wp_buf, px, (size_t)WP_W * WP_H * sizeof(uint16_t));
    s_wp_idx = THEME_WALLPAPER_PHOTO;   // chon lai hinh sinh bang code se ve lai
    lv_image_cache_drop(&s_wp_dsc);
    dim_refresh();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    return true;
}

const lv_image_dsc_t *theme_wallpaper(void)
{
    return s_wp_ok ? &s_wp_dsc : NULL;
}

// Hinh nen phu den `opa`, dung cong thuc tron cua LVGL (mix5 = (opa + 4) >> 3, 5 bit) -> trong y het
// mot lop den opa tren hinh nen, nhung ve chi la chep anh (mot lop phu toan man ~11 ms moi lan ve).
const lv_image_dsc_t *theme_wallpaper_dim(uint8_t opa)
{
    if (!s_wp_ok) {
        return NULL;
    }
    const size_t n = (size_t)WP_W * WP_H;
    if (!s_dim_buf) {
        s_dim_buf = heap_caps_malloc(n * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_dim_buf) {
            return NULL;
        }
        s_dim_dsc = s_wp_dsc;
        s_dim_dsc.data = (const uint8_t *)s_dim_buf;
    }
    if (s_dim_opa != opa) {
        uint32_t keep = 32 - (((uint32_t)opa + 4) >> 3);
        for (size_t i = 0; i < n; i++) {
            uint32_t c = s_wp_buf[i];
            uint32_t p = (c | (c << 16)) & 0x07E0F81Fu;
            p = ((p * keep) >> 5) & 0x07E0F81Fu;
            s_dim_buf[i] = (uint16_t)((p >> 16) | p);
        }
        s_dim_opa = opa;
        lv_image_cache_drop(&s_dim_dsc);
    }
    return &s_dim_dsc;
}

static void dim_refresh(void)
{
    if (s_dim_opa) {
        uint8_t o = s_dim_opa;
        s_dim_opa = 0;
        theme_wallpaper_dim(o);
    }
}

void theme_apply_glass(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_glass, 0);
}

void theme_apply_glass_button(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_style_glass, 0);
    lv_obj_add_style(obj, &s_style_glass_pressed, LV_STATE_PRESSED);
}

lv_obj_t *theme_add_wallpaper(lv_obj_t *parent)
{
    if (!s_wp_ok) {
        // Dự phòng: gradient dọc đục (rẻ, không cần PSRAM)
        lv_obj_set_style_bg_color(parent, lv_color_hex(0x1B2A6B), 0);
        lv_obj_set_style_bg_grad_color(parent, lv_color_hex(0xC2507A), 0);
        lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
        return NULL;
    }
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, &s_wp_dsc);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(img, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_move_to_index(img, 0);   // luôn ở lớp dưới cùng
    return img;
}

lv_obj_t *theme_create_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(scr);
    lv_obj_add_style(scr, &s_style_screen, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    theme_add_wallpaper(scr);
    return scr;
}
