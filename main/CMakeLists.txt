# DOT OS (based on SMARTPHONEMINI, GPL-3.0)
# Tu danh thuc (app Tro ly): "Hi ESP", "Alexa", "Jarvis" - dong goi 3 model WakeNet9 vao srmodels.bin
# va nhung vao anh app. Nap bang srmodel_load().
set(XZ_WN_MODELS wn9_hiesp wn9_alexa wn9_jarvis_tts)
set(XZ_SRMODELS "")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    set(XZ_SR_DIR "${CMAKE_SOURCE_DIR}/managed_components/espressif__esp-sr")
    set(XZ_SR_OUT "${CMAKE_BINARY_DIR}/xz_srmodels3")
    if(EXISTS "${XZ_SR_DIR}/model/pack_model.py")
        if(NOT EXISTS "${XZ_SR_OUT}/srmodels.bin")
            file(REMOVE_RECURSE "${XZ_SR_OUT}")
            foreach(m ${XZ_WN_MODELS})
                file(COPY "${XZ_SR_DIR}/model/wakenet_model/${m}" DESTINATION "${XZ_SR_OUT}")
            endforeach()
            idf_build_get_property(XZ_PY PYTHON)
            execute_process(COMMAND ${XZ_PY} "${XZ_SR_DIR}/model/pack_model.py" -m "${XZ_SR_OUT}" -o srmodels.bin
                            RESULT_VARIABLE XZ_PACK_RES)
            if(NOT XZ_PACK_RES EQUAL 0)
                message(FATAL_ERROR "pack_model.py failed: ${XZ_PACK_RES}")
            endif()
        endif()
        set(XZ_SRMODELS "${XZ_SR_OUT}/srmodels.bin")
    endif()
endif()

set(MAIN_SRCS
    "main.c"
    "sys/settings.c"
    "sys/wifi_mgr.c"
    "sys/timesync.c"
    "sys/audio.c"
    "sys/xiaozhi.c"
    "sys/wakeword.c"
    "ui/theme.c"
    "ui/dot_gfx.c"
    "ui/kit.c"
    "ui/font_dot.c"
    "ui/font_vi.c"
    "ui/i18n.c"
    "ui/vi_ime.c"
    "ui/touch_fx.c"
    "ui/statusbar.c"
    "ui/lockweather.c"
    "ui/lockscreen.c"
    "ui/home.c"
    "ui/ctrlcenter.c"
    "ui/notify.c"
    "ui/alerts.c"
    "ui/app_mgr.c"
    "ui/idle.c"
    "apps/apps.c"
    "apps/app_clock.c"
    "apps/app_weather.c"
    "apps/app_assistant.c"
    "apps/assistant_ui.c"
    "apps/app_settings.c"
    "apps/app_flashlight.c"
)

idf_component_register(SRCS ${MAIN_SRCS}
                       INCLUDE_DIRS "."
                       EMBED_FILES ${XZ_SRMODELS}
                       EMBED_TXTFILES "licenses.txt"
                       LDFRAGMENTS "linker.lf"
                       REQUIRES board esp_wifi esp_netif esp_event nvs_flash esp_timer
                                esp_http_client json mbedtls esp_rom
                                espressif__esp_codec_dev espressif__esp_audio_codec
                                esp_driver_i2s esp_driver_gpio esp_ringbuf tcp_transport
                                espressif__esp-sr esp_app_format spi_flash)

# Giao dien tieng Viet: dich o tang LVGL (ui/i18n.c boc cac ham dat chu)
foreach(fn lv_label_set_text lv_label_set_text_static lv_label_set_text_fmt lv_dropdown_set_options
        lv_roller_set_options lv_textarea_set_placeholder_text lv_checkbox_set_text)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
endforeach()
