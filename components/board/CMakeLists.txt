idf_component_register(SRCS "board.c" "lv_mem_psram.c"
                       INCLUDE_DIRS "include"
                       REQUIRES driver esp_lcd esp_adc esp_timer
                       LDFRAGMENTS "lvgl_iram.lf"
                       WHOLE_ARCHIVE)   # lv_mem_psram.c: LVGL (lien ket sau) can cac ham lv_*_core
