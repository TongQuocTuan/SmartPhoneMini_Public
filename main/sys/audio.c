// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Dich vu am thanh: esp_codec_dev (ES8311) + driver i2s_std. Ghi chu RAM: DMA I2S nho
// (4 x 240 khung) de tiet kiem RAM noi; khong cap phat bo dem lon.
#include "sys/audio.h"

#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "board.h"
#include "board_pins.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es8311_codec.h"
#include "sys/settings.h"

static const char *TAG = "audio";

#define AMP_ON_LEVEL    0
#define AMP_OFF_LEVEL   1
#define AMP_SETTLE_MS   20
#define DMA_DESC_NUM    4
#define DMA_FRAME_NUM   240
#define OWNER_LEN       16
#define TONE_RATE       16000
#define DUPLEX_MIC_GAIN_DB 36.0f   // ES8311 PGA (mic tren bo; 30 dB: dinh ~ -30 dBFS khi noi)
#define TONE_CHUNK      256          // mau/lan (512 byte tren stack)

static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;        // chi co trong che do duplex (mic)
static volatile bool s_duplex;
static esp_codec_dev_handle_t s_dev;
static bool s_ready;
static volatile bool s_opened;
static uint32_t s_rate;
static uint8_t s_ch;
static volatile uint8_t s_vol = 60;
static SemaphoreHandle_t s_io;       // open/write/close
static SemaphoreHandle_t s_own;      // owner (giu rat ngan)
static SemaphoreHandle_t s_cod;      // lenh codec ngan (open/close/volume), khong giu khi ghi I2S
static SemaphoreHandle_t s_acq;      // tuan tu hoa audio_acquire (giu qua cb)
static SemaphoreHandle_t s_rd;       // doc mic duplex (song song voi ghi loa); huy duong am thanh phai giu
static char s_owner[OWNER_LEN];
static audio_preempt_cb_t s_owner_cb;
static void *s_owner_ctx;
static int16_t *s_tap;               // vong mono AUDIO_TAP_LEN mau (PSRAM), cap lan bat dau tien, giu mai
static volatile bool s_tap_on;
static volatile uint32_t s_tap_w;    // tong so mau da ghi (chi so vong = s_tap_w % AUDIO_TAP_LEN)
static void tap_push(const int16_t *pcm, size_t bytes, uint8_t ch);

static void amp_set(bool on)
{
    gpio_set_level(BOARD_AMP_EN, on ? AMP_ON_LEVEL : AMP_OFF_LEVEL);
}

static void audio_free_mutexes(void)
{
    SemaphoreHandle_t *m[] = {&s_io, &s_own, &s_cod, &s_acq, &s_rd};
    for (size_t i = 0; i < sizeof(m) / sizeof(m[0]); i++) {
        if (*m[i]) {
            vSemaphoreDelete(*m[i]);
            *m[i] = NULL;
        }
    }
}

static const audio_codec_data_if_t *s_data_if;
static const audio_codec_ctrl_if_t *s_ctrl_if;
static const audio_codec_gpio_if_t *s_gpio_if;
static const audio_codec_if_t *s_codec_if;

// Don dep khi audio_init that bai sau khi da tao tai nguyen
static void init_cleanup(void)
{
    if (s_codec_if) {
        audio_codec_delete_codec_if(s_codec_if);
        s_codec_if = NULL;
    }
    if (s_data_if) {
        audio_codec_delete_data_if(s_data_if);
        s_data_if = NULL;
    }
    if (s_ctrl_if) {
        audio_codec_delete_ctrl_if(s_ctrl_if);
        s_ctrl_if = NULL;
    }
    if (s_gpio_if) {
        audio_codec_delete_gpio_if(s_gpio_if);
        s_gpio_if = NULL;
    }
    if (s_tx) {
        i2s_del_channel(s_tx);
        s_tx = NULL;
    }
    if (s_rx) {
        i2s_del_channel(s_rx);
        s_rx = NULL;
    }
}

// Dung duong am thanh. duplex = false: chi TX (I2S0 TX, ES8311 DAC). duplex = true: TX + RX (mic, DIN),
// ES8311 DAC + ADC, mot thiet bi IN_OUT (app Tro ly). Loi: don sach, tra loi.
static esp_err_t path_build(bool duplex, uint32_t rate)
{
    i2c_master_bus_handle_t bus = board_i2c_bus();
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = DMA_DESC_NUM;
    cc.dma_frame_num = DMA_FRAME_NUM;
    cc.auto_clear = true;
    esp_err_t err = i2s_new_channel(&cc, &s_tx, duplex ? &s_rx : NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s_new_channel: %s", esp_err_to_name(err));
        return err;
    }
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = BOARD_I2S_DOUT,
            .din = duplex ? BOARD_I2S_DIN : I2S_GPIO_UNUSED,
        },
    };
    sc.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    err = i2s_channel_init_std_mode(s_tx, &sc);
    if (err == ESP_OK && duplex) {
        err = i2s_channel_init_std_mode(s_rx, &sc);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s std init: %s", esp_err_to_name(err));
        init_cleanup();
        return err;
    }

    audio_codec_i2s_cfg_t i2s_cfg = {.port = I2S_NUM_0, .tx_handle = s_tx, .rx_handle = duplex ? s_rx : NULL};
    const audio_codec_data_if_t *data_if = s_data_if = audio_codec_new_i2s_data(&i2s_cfg);
    // addr: dang 8 bit (0x18 << 1); thu vien tu dich phai khi dung bus handle moi
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = BOARD_I2C_PORT,
        .addr = BOARD_CODEC_ADDR << 1,
        .bus_handle = bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = s_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    const audio_codec_gpio_if_t *gpio_if = s_gpio_if = audio_codec_new_gpio();
    es8311_codec_cfg_t ec = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = duplex ? ESP_CODEC_DEV_WORK_MODE_BOTH : ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = -1,                // ampli dieu khien rieng qua BOARD_AMP_EN
        .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0f, .codec_dac_voltage = 3.3f},
    };
    const audio_codec_if_t *codec_if = s_codec_if = es8311_codec_new(&ec);
    if (!data_if || !ctrl_if || !gpio_if || !codec_if) {
        ESP_LOGW(TAG, "codec interfaces failed (data=%p ctrl=%p codec=%p)", data_if, ctrl_if, codec_if);
        init_cleanup();
        return ESP_FAIL;
    }
    esp_codec_dev_cfg_t dc = {
        .dev_type = duplex ? ESP_CODEC_DEV_TYPE_IN_OUT : ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    s_dev = esp_codec_dev_new(&dc);
    if (!s_dev) {
        ESP_LOGW(TAG, "esp_codec_dev_new failed");
        init_cleanup();
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Nguoc lai path_build (luong da dong: close_locked).
static void path_free(void)
{
    if (s_dev) {
        esp_codec_dev_delete(s_dev);
        s_dev = NULL;
    }
    esp_log_level_t lv = esp_log_level_get("i2s_common");
    esp_log_level_set("i2s_common", ESP_LOG_NONE);   // kenh co the da tat
    if (s_tx) {
        i2s_channel_disable(s_tx);
    }
    if (s_rx) {
        i2s_channel_disable(s_rx);
    }
    esp_log_level_set("i2s_common", lv);
    init_cleanup();
}

esp_err_t audio_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    // Ampli tat truoc het (cao = tat)
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOARD_AMP_EN,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_set_level(BOARD_AMP_EN, AMP_OFF_LEVEL);
    gpio_config(&io);
    gpio_set_level(BOARD_AMP_EN, AMP_OFF_LEVEL);

    if (!s_io) {
        s_io = xSemaphoreCreateMutex();
        s_own = xSemaphoreCreateMutex();
        s_cod = xSemaphoreCreateMutex();
        s_acq = xSemaphoreCreateMutex();
        s_rd = xSemaphoreCreateMutex();
        if (!s_io || !s_own || !s_cod || !s_acq || !s_rd) {
            audio_free_mutexes();
            return ESP_ERR_NO_MEM;
        }
    }
    s_vol = settings_get_volume();

    i2c_master_bus_handle_t bus = board_i2c_bus();
    if (!bus || i2c_master_probe(bus, BOARD_CODEC_ADDR, 100) != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 not found at 0x%02x - audio disabled", BOARD_CODEC_ADDR);
        audio_free_mutexes();
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = path_build(false, TONE_RATE);
    if (err != ESP_OK) {
        return err;
    }
    s_ready = true;
    ESP_LOGI(TAG, "ES8311 ready, volume=%u", s_vol);
    return ESP_OK;
}

bool audio_ready(void)
{
    return s_ready;
}

static bool is_owner(const char *owner)
{
    bool ok = false;
    if (owner && owner[0] && s_own) {
        xSemaphoreTake(s_own, portMAX_DELAY);
        ok = strncmp(s_owner, owner, OWNER_LEN - 1) == 0;
        xSemaphoreGive(s_own);
    }
    return ok;
}

// Am luong vao codec (0 = tat tieng). Goi voi s_cod.
static void codec_apply_volume(uint8_t v)
{
    esp_codec_dev_set_out_mute(s_dev, v == 0);
    if (v) {
        esp_codec_dev_set_out_vol(s_dev, v);
    }
}

static void close_locked(void)   // giu s_io
{
    if (s_opened) {
        int16_t z[DMA_FRAME_NUM * 2];
        memset(z, 0, sizeof(z));
        uint32_t n = DMA_FRAME_NUM * 2u * s_ch;
        for (int i = 0; i < DMA_DESC_NUM + 1; i++) {
            esp_codec_dev_write(s_dev, z, (int)n);   // xa DMA bang im lang
        }
    }
    amp_set(false);
    if (s_opened) {
        xSemaphoreTake(s_cod, portMAX_DELAY);
        esp_codec_dev_close(s_dev);
        s_opened = false;
        xSemaphoreGive(s_cod);
    }
}

// Ket thuc duplex (giu s_io): dong luong, dung lai duong chi TX nhu luc boot.
static void duplex_end_locked(void)
{
    if (!s_duplex) {
        close_locked();
        return;
    }
    xSemaphoreTake(s_rd, portMAX_DELAY);   // khong con ai dang doc mic (truoc khi dong codec)
    close_locked();
    xSemaphoreTake(s_cod, portMAX_DELAY);
    path_free();
    if (path_build(false, TONE_RATE) != ESP_OK) {
        ESP_LOGE(TAG, "cannot restore the TX-only path");
        s_ready = false;
    }
    s_duplex = false;
    xSemaphoreGive(s_cod);
    xSemaphoreGive(s_rd);
    ESP_LOGI(TAG, "duplex off");
}

esp_err_t audio_open(const char *owner, uint32_t rate, uint8_t channels)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (rate < 8000 || rate > 48000 || channels < 1 || channels > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!is_owner(owner)) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_io, portMAX_DELAY);
    if (!is_owner(owner)) {   // quyen co the bi nhuong giua luc kiem tra va luc lay s_io
        xSemaphoreGive(s_io);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = ESP_OK;
    if (s_opened && (s_rate != rate || s_ch != channels)) {
        close_locked();   // tat ampli truoc khi doi dinh dang (tranh tiếng bup)
    }
    if (!s_opened) {
        esp_codec_dev_sample_info_t fs = {
            .bits_per_sample = 16,
            .channel = channels,
            .sample_rate = rate,
        };
        xSemaphoreTake(s_cod, portMAX_DELAY);
        // esp_codec_dev tat kenh I2S truoc khi doi dinh dang; kenh phai dang bat de khong bao loi
        i2s_channel_enable(s_tx);
        int r = esp_codec_dev_open(s_dev, &fs);
        if (r != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "codec open %u Hz x%u failed (%d)", (unsigned)rate, channels, r);
            esp_codec_dev_close(s_dev);          // dua ve trang thai "chua mo" (tat kenh neu da bat)
            // Kenh co the da bi thu vien tat (loi sau set_fmt) hoac chua (loi som): tat nhung nuot log neu da tat
            esp_log_level_t lv = esp_log_level_get("i2s_common");
            esp_log_level_set("i2s_common", ESP_LOG_NONE);
            i2s_channel_disable(s_tx);
            esp_log_level_set("i2s_common", lv);
            ret = ESP_FAIL;
        } else {
            s_opened = true;
            s_rate = rate;
            s_ch = channels;
            codec_apply_volume(s_vol);
        }
        xSemaphoreGive(s_cod);
    }
    if (ret == ESP_OK) {
        amp_set(true);
        vTaskDelay(pdMS_TO_TICKS(AMP_SETTLE_MS));
    }
    xSemaphoreGive(s_io);
    return ret;
}

esp_err_t audio_write(const char *owner, const int16_t *pcm, size_t bytes, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!pcm || bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!is_owner(owner)) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_io, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (s_opened && is_owner(owner)) {
        ret = esp_codec_dev_write(s_dev, (void *)pcm, (int)bytes) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
        if (s_tap_on && ret == ESP_OK) {
            tap_push(pcm, bytes, s_ch);
        }
    }
    xSemaphoreGive(s_io);
    return ret;
}

// Goi trong task ghi (sau khi I2S nhan mau: mau sap phat trong ~20 ms DMA)
static void tap_push(const int16_t *pcm, size_t bytes, uint8_t ch)
{
    int16_t *ring = s_tap;
    if (!ring) {
        return;
    }
    uint32_t w = s_tap_w;
    size_t frames = bytes / 2u / (ch ? ch : 1);
    if (ch == 2) {
        for (size_t i = 0; i < frames; i++, pcm += 2) {
            ring[w++ % AUDIO_TAP_LEN] = (int16_t)(((int32_t)pcm[0] + pcm[1]) >> 1);
        }
    } else {
        for (size_t i = 0; i < frames; i++) {
            ring[w++ % AUDIO_TAP_LEN] = pcm[i];
        }
    }
    s_tap_w = w;
}

void audio_tap_enable(bool on)
{
    if (on && !s_tap) {
        s_tap = heap_caps_calloc(AUDIO_TAP_LEN, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    s_tap_on = on && s_tap;
}

uint32_t audio_tap_read(int16_t *out, int n, uint32_t *rate)
{
    if (rate) {
        *rate = s_rate ? s_rate : 44100;
    }
    if (n > AUDIO_TAP_LEN) {
        n = AUDIO_TAP_LEN;
    }
    if (!s_tap_on || !s_tap) {
        memset(out, 0, (size_t)n * sizeof(int16_t));
        return 0;
    }
    uint32_t w = s_tap_w;
    for (int i = 0; i < n; i++) {
        out[i] = s_tap[(w - (uint32_t)n + (uint32_t)i) % AUDIO_TAP_LEN];
    }
    return w;
}

void audio_close(const char *owner)
{
    if (!s_ready || !is_owner(owner)) {
        return;   // chu cu bi nhuong quyen khong duoc dong luong cua chu moi
    }
    xSemaphoreTake(s_io, portMAX_DELAY);
    if (is_owner(owner)) {
        duplex_end_locked();
    }
    xSemaphoreGive(s_io);
}

void audio_set_volume(uint8_t pct)
{
    if (pct > 100) {
        pct = 100;
    }
    s_vol = pct;
    if (s_ready && s_cod) {
        xSemaphoreTake(s_cod, portMAX_DELAY);   // chi lenh I2C ngan, khong cho ghi I2S
        if (s_opened) {
            codec_apply_volume(pct);
        }
        xSemaphoreGive(s_cod);
    }
}

uint8_t audio_get_volume(void)
{
    return s_vol;
}

bool audio_acquire(const char *owner, audio_preempt_cb_t cb, void *ctx)
{
    if (!owner || !owner[0] || !s_acq) {
        return false;
    }
    xSemaphoreTake(s_acq, portMAX_DELAY);   // mot acquire mot luc; cb khong duoc goi audio_acquire
    xSemaphoreTake(s_own, portMAX_DELAY);
    audio_preempt_cb_t old_cb = NULL;
    void *old_ctx = NULL;
    bool changed = false;   // quyet dinh tu anh chup dau: cb tuan thu hop dong se tu release
    if (s_owner[0] && strncmp(s_owner, owner, OWNER_LEN - 1) != 0) {
        changed = true;
        old_cb = s_owner_cb;
        old_ctx = s_owner_ctx;
    }
    xSemaphoreGive(s_own);
    if (old_cb) {
        old_cb(old_ctx);   // chu cu dung writer, audio_release, roi moi tra ve
    }
    xSemaphoreTake(s_own, portMAX_DELAY);
    strncpy(s_owner, owner, OWNER_LEN - 1);
    s_owner[OWNER_LEN - 1] = '\0';
    s_owner_cb = cb;
    s_owner_ctx = ctx;
    xSemaphoreGive(s_own);
    if (changed && s_ready) {
        // Chu cu co the con de luong mo (cb release truoc khi close): dong va tat ampli cho chu moi
        xSemaphoreTake(s_io, portMAX_DELAY);
        duplex_end_locked();
        xSemaphoreGive(s_io);
    }
    xSemaphoreGive(s_acq);
    return true;
}

void audio_release(const char *owner)
{
    if (!owner || !s_own) {
        return;
    }
    xSemaphoreTake(s_own, portMAX_DELAY);
    if (strncmp(s_owner, owner, OWNER_LEN - 1) == 0) {
        s_owner[0] = '\0';
        s_owner_cb = NULL;
        s_owner_ctx = NULL;
    }
    xSemaphoreGive(s_own);
}

esp_err_t audio_duplex_open(const char *owner, uint32_t rate)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_io, portMAX_DELAY);
    if (!is_owner(owner)) {
        xSemaphoreGive(s_io);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = ESP_OK;
    if (!s_duplex || s_rate != rate) {
        duplex_end_locked();
        xSemaphoreTake(s_rd, portMAX_DELAY);
        xSemaphoreTake(s_cod, portMAX_DELAY);
        path_free();
        ret = path_build(true, rate);
        if (ret == ESP_OK) {
            s_duplex = true;
            i2s_channel_enable(s_tx);
            i2s_channel_enable(s_rx);
            esp_codec_dev_sample_info_t fs = {
                .bits_per_sample = 16,
                .channel = 1,
                .sample_rate = rate,
            };
            int r = esp_codec_dev_open(s_dev, &fs);
            if (r != ESP_CODEC_DEV_OK) {
                ESP_LOGW(TAG, "duplex open %u Hz failed (%d)", (unsigned)rate, r);
                ret = ESP_FAIL;
            } else {
                s_opened = true;
                s_rate = rate;
                s_ch = 1;
                esp_codec_dev_set_in_gain(s_dev, DUPLEX_MIC_GAIN_DB);
                codec_apply_volume(s_vol);
            }
        }
        xSemaphoreGive(s_cod);
        xSemaphoreGive(s_rd);
        if (ret != ESP_OK) {
            s_duplex = true;   // de duplex_end_locked dung lai duong TX
            duplex_end_locked();
        } else {
            ESP_LOGI(TAG, "duplex on %u Hz", (unsigned)rate);
        }
    }
    if (ret == ESP_OK) {
        amp_set(true);
        vTaskDelay(pdMS_TO_TICKS(AMP_SETTLE_MS));
    }
    xSemaphoreGive(s_io);
    return ret;
}

esp_err_t audio_duplex_read(const char *owner, int16_t *pcm, size_t bytes)
{
    if (!s_ready || !pcm || bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    // Khong giu s_io: doc mic chay song song voi audio_write (kenh RX/TX rieng, esp_codec_dev khong khoa)
    xSemaphoreTake(s_rd, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (s_duplex && s_opened && is_owner(owner)) {
        ret = esp_codec_dev_read(s_dev, pcm, (int)bytes) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
    }
    xSemaphoreGive(s_rd);
    return ret;
}

void audio_tone(uint32_t freq_hz, uint32_t ms, uint8_t vol_pct)
{
    if (!s_ready || freq_hz == 0 || ms == 0) {
        return;
    }
    // Chi phat khi khong ai dang giu am thanh
    xSemaphoreTake(s_acq, portMAX_DELAY);
    xSemaphoreTake(s_own, portMAX_DELAY);
    bool free_now = s_owner[0] == '\0';
    if (free_now) {
        strcpy(s_owner, "tone");
        s_owner_cb = NULL;
        s_owner_ctx = NULL;
    }
    xSemaphoreGive(s_own);
    xSemaphoreGive(s_acq);
    if (!free_now) {
        return;
    }
    if (audio_open("tone", TONE_RATE, 1) == ESP_OK) {
        // Chi ap am luong tam khi con la chu (neu bi nhuong quyen, luong da dong; chu moi mo lai se ap s_vol)
        xSemaphoreTake(s_io, portMAX_DELAY);
        if (s_opened && is_owner("tone")) {
            xSemaphoreTake(s_cod, portMAX_DELAY);
            codec_apply_volume(vol_pct > 100 ? 100 : vol_pct);   // tam thoi, khong doi s_vol
            xSemaphoreGive(s_cod);
        }
        xSemaphoreGive(s_io);
        int16_t buf[TONE_CHUNK];
        uint32_t total = (uint32_t)((uint64_t)TONE_RATE * ms / 1000);
        uint32_t done = 0;
        float step = 2.0f * (float)M_PI * (float)freq_hz / TONE_RATE;
        float ph = 0;
        while (done < total) {
            uint32_t n = total - done < TONE_CHUNK ? total - done : TONE_CHUNK;
            for (uint32_t i = 0; i < n; i++) {
                buf[i] = (int16_t)(sinf(ph) * 12000.0f);
                ph += step;
                if (ph > 2.0f * (float)M_PI) {
                    ph -= 2.0f * (float)M_PI;
                }
            }
            if (audio_write("tone", buf, n * 2, 1000) != ESP_OK) {
                break;
            }
            done += n;
        }
        audio_close("tone");
    }
    audio_release("tone");
}
