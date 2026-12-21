// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Engine hieu ung nhac. Xem musicfx.h.
//
// - lv_timer: rang 500 ms (chi kiem tra co can chay khong), chay 30 ms khi co listener hoac
//   (LED bat trong Settings va player dang PLAYING). Chuyen sang rang: tat audio_tap, tat LED.
// - Phan tich: Hann + FFT 1024 -> 32 dai log 50 Hz..16 kHz (max cac bin), dB, canh muc tu dong (dinh troi
//   0.08 dB/khung), bu nghieng +12 dB ve treble, x^1.5. Bass = TB 4 dai dau; nhip = bass vot qua TB truot
//   (cach nhau >= 220 ms).
// - LED: mau = hue hien tai, do sang 6% + bass + chop theo nhip (toi da ~60%). Nhuong khi den pin bat
//   hoac bao thuc dang reo (ho tu dieu khien LED).
// Bo dem lon trong PSRAM (cap lan dau can, giu lai); khong dung RAM noi ngoai vai bien tinh.
#include "ui/musicfx.h"

#include <math.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "board.h"
#include "apps/apps.h"
#include "apps/music_viz.h"
#include "sys/audio.h"
#include "sys/player.h"
#include "sys/settings.h"
#include "ui/alerts.h"

static const char *TAG = "musicfx";

#define N            MUSICFX_PCM_N
#define NB           MUSICFX_NB
#define MAX_CB       4
#define FAST_MS      30
#define IDLE_MS      500
#define LED_MAX      150.0f        // /255: WS2812 rat sang

typedef struct {
    float re[N], im[N], win[N], cosv[N / 2], sinv[N / 2];
    int16_t pcm[N];
    uint16_t blo[NB], bhi[NB];
    uint32_t brate;
    float val[NB], peak_v[NB];
    float bass_avg;
    uint32_t last_w;
    int stale;
    int64_t last_beat;
    musicfx_t fx;
} eng_t;

static eng_t *s_e;
static lv_timer_t *s_timer;
static musicfx_cb_t s_cb[MAX_CB];
static int s_ncb;
static bool s_fast;
static uint32_t s_led_rgb;          // mau LED dang dat (0 = tat / khong dieu khien)
static float s_led_k;

uint32_t musicfx_hue_rgb(float hue)
{
    float h = fmodf(hue, 256.0f) * (360.0f / 256.0f);
    if (h < 0) {
        h += 360.0f;
    }
    const float s = 0.85f, v = 1.0f;
    float c = v * s, x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f)), m = v - c;
    float r, g, b;
    switch ((int)(h / 60.0f)) {
    case 0: r = c; g = x; b = 0; break;
    case 1: r = x; g = c; b = 0; break;
    case 2: r = 0; g = c; b = x; break;
    case 3: r = 0; g = x; b = c; break;
    case 4: r = x; g = 0; b = c; break;
    default: r = c; g = 0; b = x; break;
    }
    return ((uint32_t)((r + m) * 255.0f) << 16) | ((uint32_t)((g + m) * 255.0f) << 8) | (uint32_t)((b + m) * 255.0f);
}

static bool eng_alloc(void)
{
    if (s_e) {
        return true;
    }
    s_e = heap_caps_calloc(1, sizeof(eng_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_e) {
        ESP_LOGW(TAG, "no PSRAM");
        return false;
    }
    for (int i = 0; i < N; i++) {
        s_e->win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (N - 1));
    }
    music_viz_twiddle(s_e->cosv, s_e->sinv, N);
    s_e->fx.top_db = -30.0f;
    s_e->fx.hue = (float)(esp_timer_get_time() % 256);
    s_e->fx.pcm = s_e->pcm;
    s_e->stale = 99;
    return true;
}

static void bands_for_rate(eng_t *e, uint32_t rate)
{
    e->brate = rate;
    float f0 = 50.0f, f1 = fminf(16000.0f, (float)rate * 0.47f);
    int prev = 1;
    for (int i = 0; i < NB; i++) {
        float fa = f0 * powf(f1 / f0, (float)i / NB), fb = f0 * powf(f1 / f0, (float)(i + 1) / NB);
        int lo = (int)lroundf(fa * N / (float)rate), hi = (int)lroundf(fb * N / (float)rate);
        if (lo < prev) {
            lo = prev;
        }
        if (hi <= lo) {
            hi = lo + 1;
        }
        if (hi > N / 2) {
            hi = N / 2;
        }
        if (lo >= hi) {
            lo = hi - 1;
        }
        e->blo[i] = (uint16_t)lo;
        e->bhi[i] = (uint16_t)hi;
        prev = hi;
    }
}

static void analyze(eng_t *e)
{
    musicfx_t *fx = &e->fx;
    uint32_t rate = 44100;
    uint32_t w = audio_tap_read(e->pcm, N, &rate);
    bool playing = player_state() == PLAYER_PLAYING;
    e->stale = (w != e->last_w && playing) ? 0 : e->stale + 1;
    e->last_w = w;
    if (rate != e->brate) {
        bands_for_rate(e, rate);
    }
    fx->live = e->stale <= 3;
    fx->beat = false;

    float raw_bass = 0;
    if (fx->live) {
        for (int i = 0; i < N; i++) {
            e->re[i] = (float)e->pcm[i] * e->win[i];
            e->im[i] = 0;
        }
        music_viz_fft(e->re, e->im, N, e->cosv, e->sinv);
        const float ref = 1.0f / ((32767.0f * N / 4) * (32767.0f * N / 4));   // sin toan thang qua Hann
        float fmax = -200.0f;
        for (int b = 0; b < NB; b++) {
            float m = 0;
            for (int k = e->blo[b]; k < e->bhi[b]; k++) {
                float p = e->re[k] * e->re[k] + e->im[k] * e->im[k];
                m = p > m ? p : m;
            }
            float db = 10.0f * log10f(m * ref + 1e-12f) + 12.0f * (float)b / NB;
            e->val[b] = db;
            fmax = db > fmax ? db : fmax;
        }
        fx->top_db = fmaxf(fx->top_db - 0.08f, fmax);
        if (fx->top_db < -48.0f) {
            fx->top_db = -48.0f;
        }
        const float range = 40.0f;
        for (int b = 0; b < NB; b++) {
            float x = (e->val[b] - (fx->top_db - range)) / range;
            x = x < 0 ? 0 : (x > 1 ? 1 : x);
            e->val[b] = x * sqrtf(x);
        }
        raw_bass = (e->val[0] + e->val[1] + e->val[2] + e->val[3]) * 0.25f;
    } else {
        memset(e->val, 0, sizeof(e->val));
        memset(e->pcm, 0, sizeof(e->pcm));
    }

    for (int b = 0; b < NB; b++) {
        float x = e->val[b];
        fx->band[b] = x > fx->band[b] ? fx->band[b] + (x - fx->band[b]) * 0.7f : fx->band[b] * 0.84f + x * 0.16f;
        if (fx->band[b] >= fx->peak[b]) {
            fx->peak[b] = fx->band[b];
            e->peak_v[b] = 0;
        } else {
            e->peak_v[b] += 0.0035f;
            fx->peak[b] = fmaxf(fx->band[b], fx->peak[b] - e->peak_v[b]);
        }
    }

    fx->bass = raw_bass > fx->bass ? fx->bass + (raw_bass - fx->bass) * 0.6f : fx->bass * 0.88f + raw_bass * 0.12f;
    int64_t now = esp_timer_get_time();
    if (fx->live && raw_bass > 0.30f && raw_bass > e->bass_avg * 1.28f + 0.05f && now - e->last_beat > 220000) {
        e->last_beat = now;
        fx->beat = true;
        fx->beats++;
        fx->pulse = 1.0f;
        fx->hue += 22.0f;
    }
    e->bass_avg = e->bass_avg * 0.95f + raw_bass * 0.05f;
    fx->pulse *= 0.87f;
    fx->hue += 0.35f;
    if (fx->hue >= 256.0f) {
        fx->hue -= 256.0f;
    }
}

// ---------------------------------------------------------------- LED

static bool led_blocked(void)
{
    return torch_is_on() || alerts_ringing();
}

static void led_set(uint32_t rgb)
{
    if (rgb != s_led_rgb) {
        s_led_rgb = rgb;
        board_rgb_set((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
    }
}

static void led_off(void)
{
    if (s_led_rgb && !led_blocked()) {
        board_rgb_set(0, 0, 0);
    }
    s_led_rgb = 0;
    s_led_k = 0;
}

static void led_update(const musicfx_t *fx)
{
    if (led_blocked()) {
        s_led_rgb = 0;   // nguoi khac dang dieu khien: khong ghi, lan sau ghi lai tu dau
        return;
    }
    s_led_k = fmaxf(s_led_k * 0.80f, fx->pulse);
    float k = fx->live ? 0.06f + 0.45f * fx->bass + 0.55f * s_led_k : 0.0f;
    k = k > 1.0f ? 1.0f : k;
    uint32_t c = musicfx_hue_rgb(fx->hue);
    float s = k * LED_MAX / 255.0f;
    uint32_t r = (uint32_t)(((c >> 16) & 0xFF) * s), g = (uint32_t)(((c >> 8) & 0xFF) * s),
             b = (uint32_t)((c & 0xFF) * s);
    uint32_t rgb = (r << 16) | (g << 8) | b;
    if (rgb == 0 && s_led_rgb != 0) {
        board_rgb_set(0, 0, 0);
        s_led_rgb = 0;
        return;
    }
    led_set(rgb);
}

// ---------------------------------------------------------------- timer

static void tick(lv_timer_t *t)
{
    (void)t;
    bool playing = player_state() == PLAYER_PLAYING;
    bool led = settings_get_music_led() && playing;
    bool need = s_ncb > 0 || led;
    if (need && !eng_alloc()) {
        need = false;
    }
    if (need != s_fast) {
        s_fast = need;
        lv_timer_set_period(s_timer, need ? FAST_MS : IDLE_MS);
        audio_tap_enable(need);
        if (!need) {
            led_off();
        }
        ESP_LOGI(TAG, "%s", need ? "run" : "idle");
    }
    if (!need) {
        return;
    }
    analyze(s_e);
    if (led) {
        led_update(&s_e->fx);
    } else if (s_led_rgb) {
        led_off();
    }
    musicfx_cb_t cbs[MAX_CB];
    int n = s_ncb;
    memcpy(cbs, s_cb, sizeof(cbs));   // listener co the tu huy dang ky trong cb
    for (int i = 0; i < n; i++) {
        cbs[i](&s_e->fx);
    }
}

void musicfx_init(void)
{
    if (!s_timer) {
        s_timer = lv_timer_create(tick, IDLE_MS, NULL);
    }
}

bool musicfx_add(musicfx_cb_t cb)
{
    for (int i = 0; i < s_ncb; i++) {
        if (s_cb[i] == cb) {
            return true;
        }
    }
    if (s_ncb >= MAX_CB || !eng_alloc()) {
        return false;
    }
    s_cb[s_ncb++] = cb;
    if (s_timer) {
        lv_timer_ready(s_timer);   // khung dau ngay
    }
    return true;
}

void musicfx_remove(musicfx_cb_t cb)
{
    for (int i = 0; i < s_ncb; i++) {
        if (s_cb[i] == cb) {
            s_cb[i] = s_cb[--s_ncb];
            s_cb[s_ncb] = NULL;
            return;
        }
    }
}

