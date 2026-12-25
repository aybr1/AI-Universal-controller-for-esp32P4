idf_component_register(
    SRCS "board.c" "board_audio.c" "board_wifi.c"
    INCLUDE_DIRS "include"
    EMBED_TXTFILES "AGENT_BOARD.md" "resource_manifest.json"
    REQUIRES driver esp_driver_i2s esp_driver_ledc esp_codec_dev esp_event esp_lcd esp_hw_support esp_netif esp_wifi fatfs sdmmc esp_lvgl_port lvgl wear_levelling
)
