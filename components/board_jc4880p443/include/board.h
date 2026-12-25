#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_LCD_H_RES 480
#define BOARD_LCD_V_RES 800
#define BOARD_SD_MOUNT_POINT "/sdcard"

esp_err_t board_display_init(void);
esp_err_t board_touch_init(void);
esp_err_t board_lvgl_init(void);
esp_err_t board_sdcard_mount(void);
esp_err_t board_sdcard_prepare(void);
esp_err_t board_sdcard_recover(void);
esp_err_t board_sdcard_format(void);
esp_err_t board_internal_mount(void);
const char *board_workspace_root(void);
esp_err_t board_audio_init(void);
esp_err_t board_audio_record_probe(void);
esp_err_t board_audio_record_wav(uint32_t duration_ms, uint8_t **data, size_t *len);
esp_err_t board_audio_record_wav_cancellable(uint32_t duration_ms, volatile bool *stop, uint8_t **data, size_t *len);
esp_err_t board_wifi_scan(void);
esp_err_t board_wifi_scan_list(char *buffer, size_t size);
esp_err_t board_wifi_connect(const char *ssid, const char *password);
esp_err_t board_wifi_disconnect(void);
esp_err_t board_sdcard_info(uint64_t *total_bytes, uint64_t *free_bytes);
bool board_wifi_connected(void);
i2c_master_bus_handle_t board_i2c_handle(void);
bool board_sdcard_mounted(void);
bool board_maintenance_button_pressed(void);
lv_display_t *board_lvgl_display(void);
const char *board_agent_instructions(void);
const char *board_resource_manifest(void);

#ifdef __cplusplus
}
#endif
