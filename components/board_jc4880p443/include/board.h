#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_LCD_H_RES 480
#define BOARD_LCD_V_RES 800
#define BOARD_SD_MOUNT_POINT "/sdcard"

#define BOARD_PIN_DIGITAL (1U << 0)
#define BOARD_PIN_PWM (1U << 1)
#define BOARD_PIN_ADC (1U << 2)
#define BOARD_PIN_UART (1U << 3)

typedef struct {
    int pin;
    const char *connector;
    uint32_t capabilities;
    int adc_unit;
    int adc_channel;
    int pwm_channel;
} board_pin_resource_t;

typedef struct {
    int i2c_sda;
    int i2c_scl;
    int spi_sck;
    int spi_mosi;
    int spi_miso;
} board_peripheral_pins_t;

typedef struct {
    uart_port_t port;
    int tx;
    int rx;
    uart_mode_t mode;
} board_uart_config_t;

const board_pin_resource_t *board_pin_resources(size_t *count);
const board_pin_resource_t *board_pin_resource(int pin);
const board_peripheral_pins_t *board_peripheral_pins(void);
const board_uart_config_t *board_uart_config(void);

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
