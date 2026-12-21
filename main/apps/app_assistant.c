// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// App "Tro ly": tro ly giong noi tren may chu xiaozhi cong cong. Noi man hinh (apps/assistant_ui.c)
// voi engine (sys/xiaozhi.c). Thoat app: engine tu dung va tra het RAM, mic/loa ve trang thai cu.
#include "apps/apps.h"

#include "esp_log.h"
#include "apps/assistant_ui.h"
#include "sys/xiaozhi.h"
#include "ui/app_mgr.h"
#include "ui/lockscreen.h"

static const char *TAG = "assistant";

extern const lv_image_dsc_t assistant_icon;   // apps/assistant_icon.c (tools/gen_assistant_icon.py)

// Giu man sang suot luc app mo (nhu app Den pin): app luon nghe tu danh thuc va nguoi dung doc
// cau tra loi ma khong cham man -> Auto-lock se khoa giua chung. Nut BOOT van khoa man nhu cu.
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
        [XZ_ST_IDLE] = AUI_IDLE,           [XZ_ST_CONNECTING] = AUI_CONNECTING, [XZ_ST_ACTIVATION] = AUI_ACTIVATION,
        [XZ_ST_LISTENING] = AUI_LISTENING, [XZ_ST_THINKING] = AUI_THINKING,     [XZ_ST_SPEAKING] = AUI_SPEAKING,
        [XZ_ST_ERROR] = AUI_ERROR,
    };
    aui_set_state(map[s]);
}

static const xz_cbs_t k_cbs = {
    .state = ev_state,
    .activation = aui_set_activation_code,
    .stt = aui_set_user_text,
    .tts = aui_add_bot_text,
    .emotion = aui_set_emotion,
    .status = aui_set_status,
};

static void on_ptt_down(void)
{
    xz_ptt(true);
}

static void on_ptt_up(void)
{
    xz_ptt(false);
}

static void on_close(void)
{
    app_mgr_close();
}

static void assistant_create(lv_obj_t *content)
{
    static const aui_cb_t cb = {.on_ptt_down = on_ptt_down, .on_ptt_up = on_ptt_up, .on_close = on_close};
    aui_create(content, &cb);
    s_keepalive = lv_timer_create(keepalive_cb, 1000, NULL);
    esp_err_t err = xz_start(&k_cbs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "start: %s", esp_err_to_name(err));
        aui_set_state(AUI_ERROR);
        aui_set_status("Không khởi động được trợ lý");
    }
}

static void assistant_destroy(void)
{
    xz_stop();       // khong chan: task tu giai phong
    if (s_keepalive) {
        lv_timer_delete(s_keepalive);
        s_keepalive = NULL;
    }
    aui_destroy();
}

const app_desc_t app_assistant = {
    .name = "Trợ lý",
    .icon = LV_SYMBOL_AUDIO,
    .icon_img = &assistant_icon,   // qua cau nhieu mau (apps/assistant_icon.c)
    .color = LV_COLOR_MAKE(0x2A, 0x14, 0x4A),
    .create = assistant_create,
    .destroy = assistant_destroy,
};
