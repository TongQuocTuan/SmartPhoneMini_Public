// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Khởi tạo phần cứng bo ES3C28P: LCD ILI9341V, touch FT6336G, LVGL, ngoại vi nhỏ.
#include "board.h"

#include "esp_log.h"
#include "esp_check.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_dev.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_ili9341.h"
#include "esp_lcd_touch_ft5x06.h"
#include "esp_lvgl_port.h"
#include "led_strip.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"

static const char *TAG = "board";

#define LCD_BUF_LINES       BOARD_LVGL_BUF_LINES
#define LCD_BUF_PIXELS      (BOARD_LCD_H_RES * LCD_BUF_LINES)

#define BL_LEDC_MODE        LEDC_LOW_SPEED_MODE
#define BL_LEDC_TIMER       LEDC_TIMER_0
#define BL_LEDC_CHANNEL     LEDC_CHANNEL_0
#define BL_LEDC_FREQ_HZ     5000
#define BL_LEDC_RES         LEDC_TIMER_10_BIT
#define BL_LEDC_MAX_DUTY    ((1 << 10) - 1)

static i2c_master_bus_handle_t s_i2c_bus;
static esp_lcd_panel_io_handle_t s_lcd_io;
static esp_lcd_panel_handle_t s_lcd_panel;
static esp_lcd_panel_io_handle_t s_touch_io;
static esp_lcd_touch_handle_t s_touch;

// Da diem: driver goi trong moi lan doc (task LVGL) voi moi diem tho; LVGL chi dung diem dau.
static uint16_t s_mt_x[2], s_mt_y[2];
static uint8_t s_mt_n;
static int64_t s_mt_us;

static void touch_mt_cb(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y, uint16_t *strength, uint8_t *point_num,
                        uint8_t max_point_num)
{
    (void)tp;
    (void)strength;
    (void)max_point_num;
    uint8_t n = *point_num > 2 ? 2 : *point_num;
    for (uint8_t i = 0; i < n; i++) {
        s_mt_x[i] = x[i];
        s_mt_y[i] = y[i];
    }
    s_mt_n = n;
    s_mt_us = esp_timer_get_time();
}

int board_touch_points(int16_t *x, int16_t *y, int max)
{
    // Khong cham thi driver khong goi cb: diem cu > 40 ms = da nha
    if (esp_timer_get_time() - s_mt_us > 40000) {
        return 0;
    }
    int n = s_mt_n < max ? s_mt_n : max;
    for (int i = 0; i < n; i++) {
        x[i] = (int16_t)s_mt_x[i];
        y[i] = (int16_t)s_mt_y[i];
    }
    return n;
}
static lv_display_t *s_disp;
static lv_indev_t *s_touch_indev;
static led_strip_handle_t s_led;
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_adc_cali;
static bool s_bl_ready;

static esp_err_t i2c_init(void)
{
    const i2c_master_bus_config_t cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

static esp_err_t lcd_init(void)
{
    const spi_bus_config_t bus_cfg = {
        .sclk_io_num = BOARD_LCD_SCK,
        .mosi_io_num = BOARD_LCD_MOSI,
        .miso_io_num = BOARD_LCD_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_BUF_PIXELS * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BOARD_LCD_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO),
                        TAG, "spi bus");

    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = BOARD_LCD_CS,
        .dc_gpio_num = BOARD_LCD_DC,
        .spi_mode = 0,
        .pclk_hz = BOARD_LCD_PIXEL_CLK_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_LCD_SPI_HOST,
                                                 &io_cfg, &s_lcd_io), TAG, "lcd io");

    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_LCD_RST,    // -1: reset bằng lệnh SWRESET
        .rgb_ele_order = BOARD_LCD_BGR ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ili9341(s_lcd_io, &panel_cfg, &s_lcd_panel), TAG, "ili9341");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_lcd_panel), TAG, "lcd reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_lcd_panel), TAG, "lcd init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(s_lcd_panel, BOARD_LCD_INVERT), TAG, "lcd invert");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(s_lcd_panel, true), TAG, "lcd on");
    return ESP_OK;
}

static esp_err_t touch_init(void)
{
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_FT5x06_CONFIG();
    io_cfg.dev_addr = BOARD_TOUCH_ADDR;
    io_cfg.scl_speed_hz = BOARD_I2C_FREQ_HZ;   // bắt buộc với driver I2C mới
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_bus, &io_cfg, &s_touch_io), TAG, "touch io");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_TOUCH_RST,
        // INT (BOARD_TOUCH_INT) chưa dùng: LVGL đọc touch theo chu kỳ (polling)
        .int_gpio_num = GPIO_NUM_NC,
        .process_coordinates = touch_mt_cb,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    return esp_lcd_touch_new_i2c_ft5x06(s_touch_io, &tp_cfg, &s_touch);
}

static esp_err_t lvgl_init(void)
{
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 4;
    port_cfg.task_affinity = 1;         // LVGL trên core 1, WiFi/system trên core 0
    // 8 KB chỉ còn dư ~500 B (chụp snapshot chuyển cảnh + vẽ kính); chạm thật → tràn stack.
    // Phải ở RAM nội: callback LVGL có ghi NVS/flash (stack PSRAM sẽ abort khi cache tắt).
    port_cfg.task_stack = 12288;
    port_cfg.timer_period_ms = 5;
    port_cfg.task_max_sleep_ms = 500;
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl port");

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = s_lcd_io,
        .panel_handle = s_lcd_panel,
        .buffer_size = LCD_BUF_PIXELS,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .monochrome = false,
        .rotation = {
            .swap_xy = false,
            .mirror_x = BOARD_LCD_MIRROR_X,
            .mirror_y = BOARD_LCD_MIRROR_Y,
        },
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = true,       // SPI DMA cần RAM nội DMA-capable
            .buff_spiram = false,
            .swap_bytes = true,     // RGB565 qua SPI cần đảo byte
        },
    };
    s_disp = lvgl_port_add_disp(&disp_cfg);
    ESP_RETURN_ON_FALSE(s_disp, ESP_FAIL, TAG, "add disp");

    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = s_disp,
        .handle = s_touch,
    };
    s_touch_indev = lvgl_port_add_touch(&touch_cfg);
    ESP_RETURN_ON_FALSE(s_touch_indev, ESP_FAIL, TAG, "add touch");
    return ESP_OK;
}

static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t timer_cfg = {
        .speed_mode = BL_LEDC_MODE,
        .duty_resolution = BL_LEDC_RES,
        .timer_num = BL_LEDC_TIMER,
        .freq_hz = BL_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer_cfg), TAG, "ledc timer");

    const ledc_channel_config_t ch_cfg = {
        .gpio_num = BOARD_LCD_BL,
        .speed_mode = BL_LEDC_MODE,
        .channel = BL_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BL_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ch_cfg), TAG, "ledc channel");
    s_bl_ready = true;
    return ESP_OK;
}

static esp_err_t rgb_led_init(void)
{
    const led_strip_config_t strip_cfg = {
        .strip_gpio_num = BOARD_RGB_LED,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
    };
    const led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
    };
    ESP_RETURN_ON_ERROR(led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_led), TAG, "led strip");
    return led_strip_clear(s_led);
}

static esp_err_t button_init(void)
{
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BOARD_BOOT_BTN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cfg);
}

static esp_err_t adc_init(void)
{
    const adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = BOARD_BAT_ADC_UNIT,
    };
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit_cfg, &s_adc), TAG, "adc unit");

    const adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, BOARD_BAT_ADC_CHAN, &chan_cfg), TAG, "adc chan");

    const adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = BOARD_BAT_ADC_UNIT,
        .chan = BOARD_BAT_ADC_CHAN,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_adc_cali) != ESP_OK) {
        ESP_LOGW(TAG, "ADC calibration unavailable (eFuse?)");
        s_adc_cali = NULL;
    }
    return ESP_OK;
}

esp_err_t board_init(void)
{
    // Giữ đèn nền tắt cho tới khi panel init xong (tránh màn rác)
    gpio_set_direction(BOARD_LCD_BL, GPIO_MODE_OUTPUT);
    gpio_set_level(BOARD_LCD_BL, 0);

    ESP_RETURN_ON_ERROR(i2c_init(), TAG, "i2c");
    ESP_RETURN_ON_ERROR(lcd_init(), TAG, "lcd");
    ESP_RETURN_ON_ERROR(touch_init(), TAG, "touch");
    ESP_RETURN_ON_ERROR(lvgl_init(), TAG, "lvgl");
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    board_backlight_set(100);

    ESP_RETURN_ON_ERROR(rgb_led_init(), TAG, "rgb led");
    ESP_RETURN_ON_ERROR(button_init(), TAG, "button");
    ESP_RETURN_ON_ERROR(adc_init(), TAG, "adc");

    ESP_LOGI(TAG, "board ready");
    return ESP_OK;
}

lv_display_t *board_display(void)
{
    return s_disp;
}

lv_indev_t *board_touch_indev(void)
{
    return s_touch_indev;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_i2c_bus;
}

void board_backlight_set(uint8_t percent)
{
    if (!s_bl_ready) {
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (uint32_t)percent * BL_LEDC_MAX_DUTY / 100;
    ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
}

void board_rgb_set(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_led) {
        return;
    }
    led_strip_set_pixel(s_led, 0, r, g, b);
    led_strip_refresh(s_led);
}

bool board_boot_pressed(void)
{
    return gpio_get_level(BOARD_BOOT_BTN) == 0;
}

int board_battery_mv(void)
{
    if (!s_adc || !s_adc_cali) {
        return -1;
    }
    int raw = 0;
    int mv = 0;
    if (adc_oneshot_read(s_adc, BOARD_BAT_ADC_CHAN, &raw) != ESP_OK) {
        return -1;
    }
    if (adc_cali_raw_to_voltage(s_adc_cali, raw, &mv) != ESP_OK) {
        return -1;
    }
    return mv * BOARD_BAT_DIVIDER;
}

// Bảng điểm Li-Po (mV -> %), giảm dần theo điện áp.
static const struct { int mv; int pct; } k_bat_curve[] = {
    {4150, 100}, {4000, 85}, {3900, 70}, {3800, 50},
    {3700, 30}, {3600, 15}, {3450, 5}, {3300, 0},
};

int board_battery_percent(void)
{
    int mv = board_battery_mv();
    if (mv < 0) {
        return -1;
    }
    const int n = sizeof(k_bat_curve) / sizeof(k_bat_curve[0]);
    if (mv >= k_bat_curve[0].mv) {
        return 100;
    }
    if (mv <= k_bat_curve[n - 1].mv) {
        return 0;
    }
    for (int i = 0; i < n - 1; i++) {
        if (mv >= k_bat_curve[i + 1].mv) {
            int dmv = k_bat_curve[i].mv - k_bat_curve[i + 1].mv;
            int dpct = k_bat_curve[i].pct - k_bat_curve[i + 1].pct;
            return k_bat_curve[i + 1].pct + (mv - k_bat_curve[i + 1].mv) * dpct / dmv;
        }
    }
    return 0;
}
