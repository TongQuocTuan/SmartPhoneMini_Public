
# Tu danh thuc (app Tro ly): "Hi ESP", "Alexa", "Jarvis" - dong goi 3 model WakeNet9 vao srmodels.bin va
# nhung vao anh app (khong dung phan vung "model": khong doi partitions.csv). Nap bang srmodel_load().
# Doi danh sach model -> doi ten thu muc XZ_SR_OUT de dong goi lai.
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
    "sys/storage.c"
    "sys/sdcard.c"
    "sys/sdstore.c"
    "sys/fsutil.c"
    "sys/jar.c"
    "sys/j2me_reg.c"
    "sys/j2me_keys.c"
    "sys/j2me_vm.c"
    "sys/audio.c"
    "sys/media.c"
    "sys/player.c"
    "ui/kit.c"
    "ui/miniplayer.c"
    "ui/notify.c"
    "ui/ctrlcenter.c"
    "ui/alerts.c"
    "ui/theme.c"
    "ui/statusbar.c"
    "ui/lockscreen.c"
    "ui/musicfx.c"
    "ui/lockviz.c"
    "ui/lockweather.c"
    "ui/home.c"
    "ui/app_mgr.c"
    "ui/idle.c"
    "apps/apps.c"
    "apps/app_settings.c"
    "apps/app_calc.c"
    "apps/app_clock.c"
    "apps/app_weather.c"
    "apps/app_notes.c"
    "apps/app_calendar.c"
    "apps/app_flashlight.c"
    "apps/app_system.c"
    "apps/reminders_model.c"
    "apps/app_reminders.c"
    "apps/sketch_store.c"
    "apps/notes_store.c"
    "apps/app_sketch.c"
    "apps/units.c"
    "apps/app_converter.c"
    "apps/app_currency.c"
    "apps/game2048.c"
    "apps/snake.c"
    "apps/tictactoe.c"
    "apps/app_2048.c"
    "apps/app_snake.c"
    "apps/app_tictactoe.c"
    "apps/game_host.c"
    "apps/games/arcade.c"
    "apps/games/brick.c"
    "apps/games/game_brick.c"
    "apps/games/game_list.c"
    "apps/games/mines.c"
    "apps/games/connect4.c"
    "apps/games/memory.c"
    "apps/games/game_mines.c"
    "apps/games/game_c4.c"
    "apps/games/game_memory.c"
    "apps/games/flyer.c"
    "apps/games/runner.c"
    "apps/games/paddle.c"
    "apps/games/star.c"
    "apps/games/game_flyer.c"
    "apps/games/game_runner.c"
    "apps/games/game_paddle.c"
    "apps/games/game_star.c"
    "apps/app_games.c"
    "apps/app_j2me.c"
    "apps/app_files.c"
    "apps/app_music.c"
    "apps/music_viz.c"
    "apps/photo_util.c"
    "apps/photo_dec.c"
    "apps/photo_wall.c"
    "apps/app_photos.c"
    "apps/app_youtube.c"
    "apps/yt_player.c"
    "apps/yt_stream.c"
    "apps/assistant_ui.c"
    "sys/tjpgd/pj_tjpgd.c"
    "sys/xfer_util.c"
    "apps/app_cleaner.c"
    "ui/screenshot.c"
    "ui/i18n.c"
    "ui/vi_ime.c"
    "ui/touch_fx.c"
    "sys/j2me_net.c"
    "sys/ytclient.c"
    "sys/xiaozhi.c"
    "sys/wakeword.c"
    "apps/app_assistant.c"
    "apps/assistant_icon.c"
    "ui/font_vi.c")

idf_component_register(SRCS ${MAIN_SRCS}
                       INCLUDE_DIRS "."
                       EMBED_FILES ${XZ_EMBED} ${XZ_SRMODELS}
                       EMBED_TXTFILES "licenses.txt"
                       LDFRAGMENTS "linker.lf"
                       REQUIRES board esp_wifi esp_netif esp_event nvs_flash esp_timer
                                esp_http_server
                                esp_http_client json mbedtls spiffs fatfs sdmmc esp_rom
                                espressif__esp_codec_dev espressif__esp_audio_codec espressif__esp_new_jpeg esp_driver_i2s esp_driver_gpio esp_driver_uart esp_ringbuf tcp_transport espressif__esp-sr esp_app_format spi_flash
                                nano_j2me)

# Giao dien tieng Viet: dich o tang LVGL (ui/i18n.c boc cac ham dat chu)
foreach(fn lv_label_set_text lv_label_set_text_static lv_label_set_text_fmt lv_dropdown_set_options
        lv_roller_set_options lv_textarea_set_placeholder_text lv_checkbox_set_text)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${fn}")
endforeach()
