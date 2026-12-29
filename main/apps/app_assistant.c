// DOT OS (based on SMARTPHONEMINI, Copyright (c) 2026 Xuan.NHT, GPL-3.0)
// App "Assistant": trợ lý giọng nói XiaoZhi với giao diện Ma trận Chấm phản ứng (assistant_ui.c).
#include "apps/apps.h"

#include "esp_log.h"
#include "apps/assistant_ui.h"
#include "sys/audio.h"
#include "sys/xiaozhi.h"
#include "ui/app_mgr.h"
#include "ui/lockscreen.h"
#include "ui/statusbar.h"

static const char *TAG = "assistant";

static lv_timer_t *s_keepalive;

static void keepalive_cb(lv_timer_t *t)
{
    (void)t;
    if (!lockscreen_is_active()) {
        lv_display_trigger_activity(NULL);
    }
}

static void ev_state(xz_state_t s)
{
    static const aui_state_t map[] = {
        [XZ_ST_IDLE]       = AUI_IDLE,
        [XZ_ST_CONNECTING] = AUI_CONNECTING,
        [XZ_ST_ACTIVATION] = AUI_ACTIVATION,
        [XZ_ST_LISTENING]  = AUI_LISTENING,
        [XZ_ST_THINKING]   = AUI_THINKING,
        [XZ_ST_SPEAKING]   = AUI_SPEAKING,
        [XZ_ST_ERROR]      = AUI_ERROR,
    };
    aui_set_state(map[s]);
}

static const xz_cbs_t k_cbs = {
    .state      = ev_state,
    .activation = aui_set_activation_code,
    .stt        = aui_set_user_text,
    .tts        = aui_add_bot_text,
    .emotion    = aui_set_emotion,
    .status     = aui_set_status,
};

static void on_ptt_down(void) { xz_ptt(true); }
static void on_ptt_up(void)   { xz_ptt(false); }
static void on_close(void)    { app_mgr_close(); }

static void assistant_create(lv_obj_t *content)
{
    static const aui_cb_t cb = {
        .on_ptt_down = on_ptt_down,
        .on_ptt_up   = on_ptt_up,
        .on_close    = on_close,
    };
    audio_tap_enable(true);
    statusbar_set_ai_active(true);
    aui_create(content, &cb);
    s_keepalive = lv_timer_create(keepalive_cb, 1000, NULL);
    esp_err_t err = xz_start(&k_cbs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "start: %s", esp_err_to_name(err));
        aui_set_state(AUI_ERROR);
        aui_set_status("Could not start assistant");
    }
}

static void assistant_destroy(void)
{
    xz_stop();
    audio_tap_enable(false);
    statusbar_set_ai_active(false);
    if (s_keepalive) {
        lv_timer_delete(s_keepalive);
        s_keepalive = NULL;
    }
    aui_destroy();
}

const app_desc_t app_assistant = {
    .name     = "Assistant",
    .icon     = LV_SYMBOL_AUDIO,
    .color    = LV_COLOR_MAKE(0xD7, 0x19, 0x21),
    .create   = assistant_create,
    .destroy  = assistant_destroy,
};
