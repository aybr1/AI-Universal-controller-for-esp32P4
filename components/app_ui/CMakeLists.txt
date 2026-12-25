idf_component_register(
    SRCS "app_ui.c" "app_panel.c" "ui_layout.c" "lv_mem_psram.c" "controller_font_noto_16.c" "controller_font_mono_16.c"
    INCLUDE_DIRS "include"
    REQUIRES cloud micropython workspace esp_lvgl_port lvgl heap
    WHOLE_ARCHIVE
)
