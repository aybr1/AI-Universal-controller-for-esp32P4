#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "lvgl.h"

typedef enum {
    APP_PANEL_LABEL = 1,
    APP_PANEL_BUTTON,
    APP_PANEL_SWITCH,
    APP_PANEL_SLIDER,
    APP_PANEL_INPUT,
    APP_PANEL_DROPDOWN,
    APP_PANEL_PROGRESS,
    APP_PANEL_LOG,
} app_panel_type_t;

void app_ui_init(void);
void app_ui_poll(void);
void app_ui_show_home(void);
void app_ui_show_page(lv_obj_t *page);
void app_ui_show_output(void);
void app_ui_set_launch_workspace(const char *name);
void app_ui_asr_toggle(void);
esp_err_t app_ui_test_open_page(const char *page);
esp_err_t app_ui_panel_show(void);
void app_ui_panel_back(void);
bool app_ui_panel_available(void);
esp_err_t app_ui_panel_add(app_panel_type_t type, const char *text, int *id);
esp_err_t app_ui_panel_set_text(int id, const char *text);
esp_err_t app_ui_panel_set_value(int id, int value);
esp_err_t app_ui_panel_get_value(int id, int *value);
esp_err_t app_ui_panel_get_text(int id, char *buffer, size_t size);
esp_err_t app_ui_panel_read_event(int *id, int *value);
void app_ui_panel_reset(void);
void app_ui_panel_poll(void);
