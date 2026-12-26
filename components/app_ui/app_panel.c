#include "app_ui.h"
#include "ui_layout.h"

#include <stdio.h>
#include <string.h>

#include "controller_runtime.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "lvgl.h"

#define PANEL_WIDGET_LIMIT 24
#define PANEL_EVENT_LIMIT 16

typedef struct {
    int id;
    int value;
} panel_event_t;

static lv_obj_t *s_screen;
static lv_obj_t *s_return_screen;
static lv_obj_t *s_content;
static lv_obj_t *s_keyboard;
static lv_obj_t *s_widgets[PANEL_WIDGET_LIMIT];
static app_panel_type_t s_types[PANEL_WIDGET_LIMIT];
static panel_event_t s_events[PANEL_EVENT_LIMIT];
static uint8_t s_event_head;
static uint8_t s_event_used;
static uint32_t s_events_dropped;
static volatile bool s_reset_pending;
static portMUX_TYPE s_event_lock = portMUX_INITIALIZER_UNLOCKED;

static void panel_delete_screen(void);

static void queue_event(int id, int value)
{
    portENTER_CRITICAL(&s_event_lock);
    if (s_event_used == PANEL_EVENT_LIMIT) {
        s_event_head = (s_event_head + 1) % PANEL_EVENT_LIMIT;
        --s_event_used;
        ++s_events_dropped;
    }
    uint8_t tail = (s_event_head + s_event_used) % PANEL_EVENT_LIMIT;
    s_events[tail].id = id;
    s_events[tail].value = value;
    ++s_event_used;
    portEXIT_CRITICAL(&s_event_lock);
}

static void panel_system_event(lv_event_t *event)
{
    uintptr_t action = (uintptr_t)lv_event_get_user_data(event);
    if (action == 1) {
        controller_runtime_request_stop();
    } else if (action == 2) {
        app_ui_show_output();
    } else {
        app_ui_panel_back();
    }
}

void app_ui_panel_back(void)
{
    app_ui_show_page(s_return_screen);
}

static void panel_widget_event(lv_event_t *event)
{
    int id = (int)(uintptr_t)lv_event_get_user_data(event) - 1;
    if (id < 0 || id >= PANEL_WIDGET_LIMIT || !s_widgets[id]) {
        return;
    }
    if (s_types[id] == APP_PANEL_INPUT && lv_event_get_code(event) == LV_EVENT_CLICKED) {
        lv_keyboard_set_textarea(s_keyboard, s_widgets[id]);
        lv_obj_remove_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int value = 1;
    switch (s_types[id]) {
        case APP_PANEL_SWITCH:
            value = lv_obj_has_state(s_widgets[id], LV_STATE_CHECKED);
            break;
        case APP_PANEL_SLIDER:
            value = lv_slider_get_value(s_widgets[id]);
            break;
        case APP_PANEL_DROPDOWN:
            value = lv_dropdown_get_selected(s_widgets[id]);
            break;
        default:
            break;
    }
    queue_event(id, value);
}

static void keyboard_event(lv_event_t *event)
{
    (void)event;
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
}

static void button_style(lv_obj_t *button, bool danger)
{
    lv_obj_set_style_bg_color(button, lv_color_hex(danger ? 0x512631 : 0x233747), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(danger ? 0x6a3140 : 0x335267), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(button, lv_color_hex(danger ? 0xffb8ba : 0xf0f6fa), 0);
    lv_obj_set_style_radius(button, 8, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
}

static void create_system_button(lv_obj_t *parent, const char *text, int x, uintptr_t action)
{
    lv_obj_t *button = lv_button_create(parent);
    button_style(button, action == 1);
    ui_obj_set_size(button, 145, 48);
    ui_obj_set_pos(button, x, 8);
    lv_obj_add_event_cb(button, panel_system_event, LV_EVENT_CLICKED, (void *)action);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
}

static int create_screen(void)
{
    if (s_screen) {
        return 0;
    }
    s_screen = lv_obj_create(NULL);
    if (!s_screen) {
        return -1;
    }
    create_system_button(s_screen, "返回", 10, 0);
    create_system_button(s_screen, "终端", 165, 2);
    create_system_button(s_screen, "停止", 320, 1);
    s_content = lv_obj_create(s_screen);
    ui_obj_set_size(s_content, 480, 728);
    ui_obj_set_pos(s_content, 0, 64);
    lv_obj_set_flex_flow(s_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_content, 6, 0);
    lv_obj_set_style_pad_all(s_content, 10, 0);
    s_keyboard = lv_keyboard_create(s_screen);
    lv_obj_set_align(s_keyboard, LV_ALIGN_TOP_LEFT);
    ui_obj_set_size(s_keyboard, 480, 300);
    ui_obj_set_pos(s_keyboard, 0, 500);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_keyboard, keyboard_event, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_keyboard, keyboard_event, LV_EVENT_CANCEL, NULL);
    return 0;
}

esp_err_t app_ui_panel_show(void)
{
    if (!s_screen) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    if (lv_screen_active() != s_screen) {
        s_return_screen = lv_screen_active();
    }
    lv_screen_load(s_screen);
    lvgl_port_unlock();
    return ESP_OK;
}

bool app_ui_panel_available(void)
{
    if (!s_screen) {
        return false;
    }
    for (int i = 0; i < PANEL_WIDGET_LIMIT; ++i) {
        if (s_widgets[i]) {
            return true;
        }
    }
    return false;
}

esp_err_t app_ui_panel_add(app_panel_type_t type, const char *text, int *id)
{
    if (!text || !id || type < APP_PANEL_LABEL || type > APP_PANEL_LOG) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = ESP_OK;
    if (s_reset_pending) {
        panel_delete_screen();
        s_reset_pending = false;
    }
    if (!s_screen) {
        s_return_screen = lv_screen_active();
    }
    if (create_screen() != 0) {
        ret = ESP_ERR_NO_MEM;
        goto done;
    }
    int slot;
    for (slot = 0; slot < PANEL_WIDGET_LIMIT && s_widgets[slot]; ++slot) {
    }
    if (slot == PANEL_WIDGET_LIMIT) {
        ret = ESP_ERR_NO_MEM;
        goto done;
    }
    lv_obj_t *widget = NULL;
    switch (type) {
        case APP_PANEL_LABEL:
            widget = lv_label_create(s_content);
            lv_label_set_text(widget, text);
            break;
        case APP_PANEL_BUTTON: {
            widget = lv_button_create(s_content);
            button_style(widget, false);
            lv_obj_t *label = lv_label_create(widget);
            lv_label_set_text(label, text);
            lv_obj_center(label);
            break;
        }
        case APP_PANEL_SWITCH:
            widget = lv_switch_create(s_content);
            break;
        case APP_PANEL_SLIDER:
            widget = lv_slider_create(s_content);
            lv_slider_set_range(widget, 0, 100);
            break;
        case APP_PANEL_INPUT:
            widget = lv_textarea_create(s_content);
            lv_textarea_set_text(widget, text);
            lv_textarea_set_max_length(widget, 1024);
            break;
        case APP_PANEL_DROPDOWN:
            widget = lv_dropdown_create(s_content);
            lv_dropdown_set_options(widget, text);
            break;
        case APP_PANEL_PROGRESS:
            widget = lv_bar_create(s_content);
            lv_bar_set_range(widget, 0, 100);
            break;
        case APP_PANEL_LOG:
            widget = lv_textarea_create(s_content);
            lv_textarea_set_text(widget, text);
            lv_textarea_set_max_length(widget, 8192);
            break;
        default:
            break;
    }
    if (!widget) {
        ret = ESP_ERR_NO_MEM;
        goto done;
    }
    lv_obj_set_width(widget, 440);
    if (type == APP_PANEL_LOG) {
        lv_obj_set_height(widget, 220);
    } else if (type == APP_PANEL_LABEL || type == APP_PANEL_DROPDOWN) {
        lv_obj_set_height(widget, LV_SIZE_CONTENT);
    } else {
        lv_obj_set_height(widget, 52);
    }
    s_widgets[slot] = widget;
    s_types[slot] = type;
    if (type == APP_PANEL_BUTTON) {
        lv_obj_add_event_cb(widget, panel_widget_event, LV_EVENT_CLICKED, (void *)(uintptr_t)(slot + 1));
    } else if (type == APP_PANEL_SWITCH || type == APP_PANEL_SLIDER || type == APP_PANEL_DROPDOWN || type == APP_PANEL_INPUT) {
        lv_obj_add_event_cb(widget, panel_widget_event, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)(slot + 1));
        if (type == APP_PANEL_INPUT) {
            lv_obj_add_event_cb(widget, panel_widget_event, LV_EVENT_CLICKED, (void *)(uintptr_t)(slot + 1));
        }
    }
    *id = slot;
    lv_screen_load(s_screen);

done:
    lvgl_port_unlock();
    return ret;
}

esp_err_t app_ui_panel_set_text(int id, const char *text)
{
    if (id < 0 || id >= PANEL_WIDGET_LIMIT || !s_widgets[id] || !text) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    if (!s_widgets[id]) {
        lvgl_port_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    if (s_types[id] == APP_PANEL_LOG) {
        lv_textarea_add_text(s_widgets[id], text);
        lv_textarea_add_text(s_widgets[id], "\n");
    } else if (s_types[id] == APP_PANEL_INPUT) {
        lv_textarea_set_text(s_widgets[id], text);
    } else if (s_types[id] == APP_PANEL_LABEL) {
        lv_label_set_text(s_widgets[id], text);
    } else if (s_types[id] == APP_PANEL_BUTTON) {
        lv_label_set_text(lv_obj_get_child(s_widgets[id], 0), text);
    } else {
        lvgl_port_unlock();
        return ESP_ERR_NOT_SUPPORTED;
    }
    lvgl_port_unlock();
    return ESP_OK;
}

esp_err_t app_ui_panel_set_value(int id, int value)
{
    if (id < 0 || id >= PANEL_WIDGET_LIMIT || !s_widgets[id]) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    if (!s_widgets[id]) {
        lvgl_port_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    switch (s_types[id]) {
        case APP_PANEL_SWITCH:
            if (value) {
                lv_obj_add_state(s_widgets[id], LV_STATE_CHECKED);
            } else {
                lv_obj_remove_state(s_widgets[id], LV_STATE_CHECKED);
            }
            break;
        case APP_PANEL_SLIDER:
            lv_slider_set_value(s_widgets[id], value, LV_ANIM_OFF);
            break;
        case APP_PANEL_DROPDOWN:
            lv_dropdown_set_selected(s_widgets[id], value);
            break;
        case APP_PANEL_PROGRESS:
            lv_bar_set_value(s_widgets[id], value, LV_ANIM_OFF);
            break;
        default:
            lvgl_port_unlock();
            return ESP_ERR_NOT_SUPPORTED;
    }
    lvgl_port_unlock();
    return ESP_OK;
}

esp_err_t app_ui_panel_get_value(int id, int *value)
{
    if (id < 0 || id >= PANEL_WIDGET_LIMIT || !s_widgets[id] || !value) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    if (!s_widgets[id]) {
        lvgl_port_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    switch (s_types[id]) {
        case APP_PANEL_SWITCH:
            *value = lv_obj_has_state(s_widgets[id], LV_STATE_CHECKED);
            break;
        case APP_PANEL_SLIDER:
            *value = lv_slider_get_value(s_widgets[id]);
            break;
        case APP_PANEL_DROPDOWN:
            *value = lv_dropdown_get_selected(s_widgets[id]);
            break;
        case APP_PANEL_PROGRESS:
            *value = lv_bar_get_value(s_widgets[id]);
            break;
        default:
            lvgl_port_unlock();
            return ESP_ERR_NOT_SUPPORTED;
    }
    lvgl_port_unlock();
    return ESP_OK;
}

esp_err_t app_ui_panel_get_text(int id, char *buffer, size_t size)
{
    if (id < 0 || id >= PANEL_WIDGET_LIMIT || !s_widgets[id] || !buffer || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    if (!s_widgets[id]) {
        lvgl_port_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    const char *text = NULL;
    if (s_types[id] == APP_PANEL_INPUT || s_types[id] == APP_PANEL_LOG) {
        text = lv_textarea_get_text(s_widgets[id]);
    } else if (s_types[id] == APP_PANEL_LABEL) {
        text = lv_label_get_text(s_widgets[id]);
    } else if (s_types[id] == APP_PANEL_BUTTON) {
        text = lv_label_get_text(lv_obj_get_child(s_widgets[id], 0));
    }
    if (!text) {
        lvgl_port_unlock();
        return ESP_ERR_NOT_SUPPORTED;
    }
    snprintf(buffer, size, "%s", text);
    lvgl_port_unlock();
    return ESP_OK;
}

esp_err_t app_ui_panel_read_event(int *id, int *value)
{
    portENTER_CRITICAL(&s_event_lock);
    if (!s_event_used) {
        portEXIT_CRITICAL(&s_event_lock);
        return ESP_ERR_NOT_FOUND;
    }
    *id = s_events[s_event_head].id;
    *value = s_events[s_event_head].value;
    s_event_head = (s_event_head + 1) % PANEL_EVENT_LIMIT;
    --s_event_used;
    portEXIT_CRITICAL(&s_event_lock);
    return ESP_OK;
}

static void panel_delete_screen(void)
{
    if (!s_screen) {
        return;
    }
    if (lv_screen_active() == s_screen) {
        lv_obj_clean(s_content);
        lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_delete(s_screen);
    s_screen = NULL;
    s_return_screen = NULL;
    s_content = NULL;
    s_keyboard = NULL;
}

void app_ui_panel_reset(void)
{
    memset(s_widgets, 0, sizeof(s_widgets));
    memset(s_types, 0, sizeof(s_types));
    portENTER_CRITICAL(&s_event_lock);
    s_event_head = 0;
    s_event_used = 0;
    s_events_dropped = 0;
    portEXIT_CRITICAL(&s_event_lock);
    if (!s_screen) {
        return;
    }
    if (!lvgl_port_lock(0)) {
        s_reset_pending = true;
        return;
    }
    panel_delete_screen();
    s_reset_pending = false;
    lvgl_port_unlock();
}

void app_ui_panel_poll(void)
{
    if (!s_reset_pending || !lvgl_port_lock(0)) {
        return;
    }
    panel_delete_screen();
    s_reset_pending = false;
    lvgl_port_unlock();
}
