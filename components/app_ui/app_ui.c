#include "app_ui.h"
#include "ui_layout.h"
#include "board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cloud.h"
#include "controller_runtime.h"
#include "controller_resources.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "misc/lv_text_private.h"
#include "workspace.h"

static const char *TAG = "app_ui";
#define APP_TASK_STACK_BYTES 16384
extern esp_err_t resource_install_missing(void);

enum {
    ACTION_OPEN_PANEL = 60,
    ACTION_OPEN_OUTPUT,
    ACTION_OPEN_SYSTEM,
    ACTION_NAV_RUN,
    ACTION_NAV_PROJECTS,
    ACTION_NAV_SYSTEM,
    ACTION_OPEN_INTERPRETER,
    ACTION_OPEN_SD,
    ACTION_OPEN_CLOUD,
    ACTION_RESET_RUNTIME,
    ACTION_OPEN_PROJECT_HOME,
    ACTION_PROJECT_SETTINGS,
    ACTION_PROJECT_FILES,
    ACTION_PROJECT_SNAPSHOTS,
    ACTION_PROJECT_SESSIONS,
    ACTION_RESTORE_AGENT,
    ACTION_OPEN_COMPOSER,
    ACTION_TOGGLE_KEYBOARD,
    ACTION_CLEAR_DRAFT,
    ACTION_MODE,
    ACTION_CONTEXT,
    ACTION_CURSOR_LEFT,
    ACTION_CURSOR_RIGHT,
    ACTION_OPEN_ATTACHMENTS,
    ACTION_OPEN_HARDWARE,
    ACTION_OPEN_WIFI,
    ACTION_OPEN_CAPABILITIES,
    ACTION_WIFI_SCAN,
    ACTION_WIFI_CONNECT,
    ACTION_PROJECT_SETTINGS_FROM_HARDWARE,
    ACTION_RETURN_HARDWARE,
    ACTION_OPEN_PROGRAM_AI,
    ACTION_OPEN_APP_INFO,
    ACTION_PROJECT_NEW,
    ACTION_PROJECT_IMPORT,
    ACTION_PROJECT_COPY,
    ACTION_PROJECT_RENAME,
    ACTION_PROJECT_DELETE,
    ACTION_PROJECT_FORM_SUBMIT,
    ACTION_PROJECT_FORM_CANCEL,
    ACTION_COMPOSER_BACK,
    ACTION_EDITOR_SHOW,
    ACTION_EDITOR_TOOLS,
    ACTION_EDITOR_TOGGLE_KEYBOARD,
    ACTION_SNAPSHOT_RESTORE_BASELINE,
    ACTION_SNAPSHOT_RESTORE_AGENT,
    ACTION_SNAPSHOT_CONFIRM,
    ACTION_OPEN_REPL,
    ACTION_REPL_EXECUTE,
    ACTION_REPL_KEYBOARD,
    ACTION_PROJECT_SWITCH,
    ACTION_SWITCH_CONFIRM,
    ACTION_OPEN_SELECTED,
    ACTION_LAUNCH_SELECTOR,
    ACTION_SORT_MODIFIED,
    ACTION_SORT_CREATED,
    ACTION_SORT_NAME,
    ACTION_WIFI_FORGET,
    ACTION_WIFI_SAVE,
    ACTION_CLOUD_SAVE,
    ACTION_CLOUD_TEST,
    ACTION_SD_REPAIR,
    ACTION_SD_SPACE,
    ACTION_SD_FORMAT_START,
    ACTION_SD_FORMAT_FINAL,
    ACTION_CLOUD_TAB_BASE = 496,
    ACTION_PROJECT_ROW_BASE = 128,
    ACTION_FILE_ROW_BASE = 192,
    ACTION_SESSION_ROW_BASE = 256,
    ACTION_PROJECT_SESSION_ROW_BASE = 320,
    ACTION_LAUNCH_ROW_BASE = 384,
    ACTION_WIFI_ROW_BASE = 448,
    ACTION_RESOURCE_TOGGLE_BASE = 512,
};

typedef enum {
    BUTTON_NORMAL,
    BUTTON_PRIMARY,
    BUTTON_DANGER,
    BUTTON_SELECTED,
    BUTTON_ROW,
} button_role_t;

typedef struct {
    lv_obj_t *title;
    lv_obj_t *back_button;
    lv_obj_t *program_state;
    lv_obj_t *task_state;
    lv_obj_t *network_state;
    lv_obj_t *stop_button;
    lv_obj_t *keyboard_textarea;
    int keyboard_x;
    int keyboard_y;
    int keyboard_height;
    bool keyboard_hidden;
} app_chrome_t;

static lv_obj_t *s_shared_keyboard;

extern const lv_font_t controller_font_noto_16;
extern const lv_font_t controller_font_mono_16;
static lv_obj_t *s_home;
static lv_obj_t *s_terminal;
#define OUTPUT_RECENT_CAPACITY 4096
static EXT_RAM_BSS_ATTR char s_recent_output[OUTPUT_RECENT_CAPACITY + 1];
static portMUX_TYPE s_recent_output_lock = portMUX_INITIALIZER_UNLOCKED;
static lv_obj_t *s_status;
static lv_obj_t *s_run_button;
static lv_obj_t *s_stop_button;
static lv_obj_t *s_stop_test_origin;
static lv_obj_t *s_program_state;
static lv_obj_t *s_task_state;
static lv_obj_t *s_network_state;
static lv_obj_t *s_selected_workspace;
static lv_obj_t *s_running_workspace;
static lv_obj_t *s_output_page;
static lv_obj_t *s_system_page;
static lv_obj_t *s_interpreter_page;
static lv_obj_t *s_repl_page;
static lv_obj_t *s_repl_history;
static lv_obj_t *s_repl_input;
static lv_obj_t *s_repl_keyboard;
static lv_obj_t *s_capabilities_page;
static lv_obj_t *s_hardware_page;
static lv_obj_t *s_hardware_entry;
static lv_obj_t *s_wifi_page;
static lv_obj_t *s_sd_page;
static lv_obj_t *s_cloud_page;
static lv_obj_t *s_program_ai_page;
static lv_obj_t *s_app_info_page;
static lv_obj_t *s_snapshot_page;
static lv_obj_t *s_snapshot_status;
static lv_obj_t *s_snapshot_confirm_page;
static lv_obj_t *s_snapshot_confirm_label;
static lv_obj_t *s_snapshot_confirm_button;
static char s_snapshot_target[32];
static volatile int s_snapshot_job_state;
static esp_err_t s_snapshot_job_result;
static bool s_snapshot_job_create;
static lv_obj_t *s_project_settings_page;
static lv_obj_t *s_project_settings_return;
static lv_obj_t *s_project_settings_context;
static lv_obj_t *s_attachment_page;
static lv_obj_t *s_attachment_label;
static lv_obj_t *s_sd_status;
static lv_obj_t *s_sd_detail;
static lv_obj_t *s_sd_space_button;
static lv_obj_t *s_sd_format_page;
static lv_obj_t *s_sd_format_label;
static lv_obj_t *s_sd_format_confirm_button;
static bool s_sd_format_final;
static lv_obj_t *s_cloud_url;
static lv_obj_t *s_cloud_key;
static lv_obj_t *s_cloud_model;
static lv_obj_t *s_cloud_context;
static lv_obj_t *s_cloud_context_label;
static lv_obj_t *s_cloud_tabs[4];
static lv_obj_t *s_cloud_status;
static lv_obj_t *s_cloud_url_label;
static lv_obj_t *s_cloud_model_label;
static lv_obj_t *s_cloud_test_button;
static lv_obj_t *s_cloud_save_button;
static int s_cloud_service;
static int s_cloud_test_service;
static cloud_config_t s_cloud_test_config;
static StaticTask_t s_cloud_test_task_tcb;
static TaskHandle_t s_cloud_test_task_handle;
static EXT_RAM_BSS_ATTR StackType_t s_cloud_test_task_stack[APP_TASK_STACK_BYTES / sizeof(StackType_t)];
static volatile int s_cloud_test_state;
static volatile esp_err_t s_cloud_test_result;
static char s_cloud_test_message[96];
static lv_obj_t *s_hardware_status;
static lv_obj_t *s_hardware_resources;
static lv_obj_t *s_hardware_link;
static lv_obj_t *s_wifi_status;
static lv_obj_t *s_wifi_detail;
static lv_obj_t *s_wifi_list;
static lv_obj_t *s_wifi_credentials_page;
static lv_obj_t *s_wifi_password;
static lv_obj_t *s_wifi_credentials_status;
static lv_obj_t *s_wifi_forget_button;
static char s_wifi_selected[64];
#define WIFI_ROW_LIMIT 12
static EXT_RAM_BSS_ATTR char s_wifi_names[WIFI_ROW_LIMIT][33];
static int s_wifi_name_count;
static bool s_wifi_forget_confirm;
static EXT_RAM_BSS_ATTR char s_wifi_scan_buffer[512];
static StaticTask_t s_wifi_task_tcb;
static TaskHandle_t s_wifi_task_handle;
static EXT_RAM_BSS_ATTR StackType_t s_wifi_task_stack[APP_TASK_STACK_BYTES / sizeof(StackType_t)];
static volatile int s_wifi_job_state;
static volatile esp_err_t s_wifi_job_result;
static lv_obj_t *s_capabilities_status;
static lv_obj_t *s_program_ai_status;
static lv_obj_t *s_editor;
static lv_obj_t *s_editor_keyboard;
static lv_obj_t *s_editor_tools_page;
static lv_obj_t *s_editor_status;
static char s_editor_path[128];
static bool s_editor_dirty;
static bool s_editor_back_confirm;
static lv_obj_t *s_files_page;
static lv_obj_t *s_files_context;
static lv_obj_t *s_file_list;
#define FILE_ROW_LIMIT 24
static EXT_RAM_BSS_ATTR char s_file_names[FILE_ROW_LIMIT][128];
static int s_file_name_count;
static uint64_t s_editor_revision;
static char *s_edit_undo;
static char *s_edit_redo;
static char *s_edit_last;
static char *s_clipboard;
static char *s_chat_attachment;
static int s_select_anchor = -1;
static bool s_edit_applying;
static lv_obj_t *s_chat;
static lv_obj_t *s_composer;
static lv_obj_t *s_composer_keyboard;
static lv_obj_t *s_voice_button;
static lv_obj_t *s_voice_status;
static bool s_composer_new;
static lv_obj_t *s_mode_button;
static lv_obj_t *s_context_button;
static uint32_t s_chat_context_updated_ms;
static lv_obj_t *s_chat_continue;
static lv_obj_t *s_chat_history;
static lv_obj_t *s_chat_return_button;
static bool s_chat_from_home;
static lv_obj_t *s_chat_context;
static lv_obj_t *s_chat_input;
static lv_obj_t *s_chat_send_button;
static lv_obj_t *s_projects;
static lv_obj_t *s_launch_selector;
static lv_obj_t *s_launch_list;
static char s_launch_workspace[64];
static workspace_sort_t s_project_sort = WORKSPACE_SORT_MODIFIED;
static lv_obj_t *s_project_sort_modified;
static lv_obj_t *s_project_sort_created;
static lv_obj_t *s_project_sort_name;
static lv_obj_t *s_project_home;
static lv_obj_t *s_project_home_panel_button;
static lv_obj_t *s_project_home_switch_button;
static lv_obj_t *s_project_home_running_hint;
static lv_obj_t *s_switch_page;
static lv_obj_t *s_switch_summary;
static lv_obj_t *s_switch_confirm_button;
static char s_switch_target[64];
static char s_switch_source[64];
static volatile int s_switch_job_state;
static lv_obj_t *s_project_home_sessions;
static lv_obj_t *s_project_home_session_count;
#define PROJECT_SESSION_ROW_LIMIT 64
static EXT_RAM_BSS_ATTR char s_project_home_session_names[PROJECT_SESSION_ROW_LIMIT][41];
static int s_project_home_session_name_count;
static lv_obj_t *s_project_list;
static lv_obj_t *s_project_count_label;
static lv_obj_t *s_project_form;
static lv_obj_t *s_project_form_status;
static lv_obj_t *s_project_name;
static uintptr_t s_project_form_action;
static uintptr_t s_project_form_back;
#define PROJECT_ROW_LIMIT 24
static char s_project_names[PROJECT_ROW_LIMIT][64];
static int s_project_name_count;
static lv_obj_t *s_resources_page;
static lv_obj_t *s_resources_list;
static lv_obj_t **s_resource_status_labels;
static lv_obj_t **s_resource_buttons;
static size_t s_resource_row_count;
static lv_obj_t *s_sessions;
static lv_obj_t *s_session_list;
static lv_obj_t *s_session_context;
static lv_obj_t *s_session_name;
static lv_obj_t *s_session_keyboard;
#define SESSION_ROW_LIMIT 64
static EXT_RAM_BSS_ATTR char s_session_names[SESSION_ROW_LIMIT][41];
static EXT_RAM_BSS_ATTR char s_session_list_buffer[4096];
static int s_session_name_count;
static char s_session_selected[41];
static bool s_session_delete_confirm;
static bool s_project_delete_confirm;
static bool s_project_settings_from_hardware;
static bool s_ready;
static uint32_t s_last_terminal_ms;
static int s_agent_last_state;
static uint32_t s_chat_stream_revision;
static bool s_chat_stream_open;
static size_t s_chat_stream_len;
static bool s_chat_agent_started;
#define CHAT_STREAM_BUFFER_SIZE (256 * 1024 + 1)
static EXT_RAM_BSS_ATTR char s_chat_stream_buffer[CHAT_STREAM_BUFFER_SIZE];
static volatile int s_asr_state;
static StaticTask_t s_asr_task_tcb;
static TaskHandle_t s_asr_task_handle;
static EXT_RAM_BSS_ATTR StackType_t s_asr_task_stack[APP_TASK_STACK_BYTES / sizeof(StackType_t)];
static StaticTask_t s_snapshot_task_tcb;
static TaskHandle_t s_snapshot_task_handle;
static EXT_RAM_BSS_ATTR StackType_t s_snapshot_task_stack[APP_TASK_STACK_BYTES / sizeof(StackType_t)];
static volatile bool s_asr_stop;
static volatile bool s_asr_cancel;
static char s_asr_result[1024];
#define DRAFT_SLOT_COUNT 8
typedef struct {
    char id[41];
    char *text;
    char *attachment;
    uint32_t cursor;
} draft_slot_t;
static draft_slot_t s_drafts[DRAFT_SLOT_COUNT];
static char s_draft_session[41];
static char s_asr_owner[41];
static lv_obj_t *s_asr_target;
static lv_obj_t *s_asr_button;
static lv_obj_t *s_asr_status_label;
static bool s_asr_for_rename;
static lv_obj_t *s_session_voice_button;
static lv_obj_t *s_session_voice_status;
static lv_obj_t *s_session_cursor_left;
static lv_obj_t *s_session_cursor_right;
static lv_obj_t *s_session_rename_button;
static lv_obj_t *s_session_compact_button;
static lv_obj_t *s_session_history_button;
static lv_obj_t *s_session_delete_button;
static lv_obj_t *s_session_hint;
static char *s_asr_before;
static uint32_t s_asr_cursor;
static int s_voice_start_y;
static bool s_voice_cancelled;

static void asr_task(void *arg)
{
    (void)arg;
    cloud_config_t config;
    uint8_t *wav = NULL;
    size_t wav_len = 0;
    char *transcript = NULL;
    s_asr_stop = false;
    s_asr_cancel = false;
    esp_err_t ret = cloud_config_load(&config);
    if (ret != ESP_OK || !cloud_config_has_asr(&config)) {
        ret = ESP_ERR_NOT_FOUND;
        snprintf(s_asr_result, sizeof(s_asr_result), "ASR_CONFIG_MISSING");
        goto done;
    }
    if (cloud_config_has_wifi(&config)) {
        ret = board_wifi_connect(config.ssid, config.password);
        if (ret != ESP_OK) {
            snprintf(s_asr_result, sizeof(s_asr_result), "ASR_WIFI_FAILED");
            goto done;
        }
    }
    ret = board_audio_record_wav_cancellable(30000, &s_asr_stop, &wav, &wav_len);
    if (ret != ESP_OK) {
        snprintf(s_asr_result, sizeof(s_asr_result), "ASR_RECORD_FAILED");
        goto done;
    }
    if (s_asr_cancel) {
        ret = ESP_ERR_INVALID_STATE;
        goto done;
    }
    s_asr_state = 3;
    ret = cloud_asr(&config, wav, wav_len, &transcript);
    if (ret != ESP_OK) {
        snprintf(s_asr_result, sizeof(s_asr_result), "ASR_REQUEST_FAILED: %s", cloud_last_error());
        goto done;
    }
    snprintf(s_asr_result, sizeof(s_asr_result), "ASR: %s", transcript);

done:
    free(wav);
    free(transcript);
    cloud_config_clear(&config);
    s_asr_state = s_asr_cancel ? 4 : (ret == ESP_OK ? 2 : -1);
    vTaskDelete(NULL);
}

static void output_recent_append(const char *text)
{
    portENTER_CRITICAL(&s_recent_output_lock);
    size_t len = strlen(text);
    if (!len) {
        portEXIT_CRITICAL(&s_recent_output_lock);
        return;
    }
    if (len >= OUTPUT_RECENT_CAPACITY) {
        text += len - OUTPUT_RECENT_CAPACITY;
        len = OUTPUT_RECENT_CAPACITY;
        s_recent_output[0] = '\0';
    }
    size_t used = strlen(s_recent_output);
    if (used + len > OUTPUT_RECENT_CAPACITY) {
        size_t drop = used + len - OUTPUT_RECENT_CAPACITY;
        memmove(s_recent_output, s_recent_output + drop, used - drop + 1);
        used -= drop;
    }
    memcpy(s_recent_output + used, text, len + 1);
    size_t start = 0;
    while (s_recent_output[start] && ((uint8_t)s_recent_output[start] & 0xc0) == 0x80) {
        ++start;
    }
    if (start) {
        memmove(s_recent_output, s_recent_output + start, strlen(s_recent_output + start) + 1);
    }
    portEXIT_CRITICAL(&s_recent_output_lock);
}

static void output_recent_set(lv_obj_t *target)
{
    char *recent = heap_caps_malloc(OUTPUT_RECENT_CAPACITY + 1, MALLOC_CAP_SPIRAM);
    if (!recent) {
        return;
    }
    portENTER_CRITICAL(&s_recent_output_lock);
    memcpy(recent, s_recent_output, OUTPUT_RECENT_CAPACITY + 1);
    portEXIT_CRITICAL(&s_recent_output_lock);
    lv_textarea_set_text(target, recent);
    free(recent);
}

static void app_log(const char *text)
{
    ESP_LOGI(TAG, "%s", text);
    output_recent_append(text);
    output_recent_append("\n");
    if (s_terminal && lv_screen_active() == s_output_page) {
        lv_textarea_add_text(s_terminal, text);
        lv_textarea_add_text(s_terminal, "\n");
    }
}

static lv_obj_t *app_button(lv_obj_t *parent, const char *text, int x, int y, uintptr_t action);

static lv_obj_t *app_label(lv_obj_t *parent, const char *text, int x, int y)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    ui_obj_set_pos(label, x, y);
    return label;
}

static void app_refresh_chrome(void);
static void project_home_update_actions(void);

static void app_button_set_role(lv_obj_t *button, button_role_t role)
{
    uint32_t background = 0x233747;
    uint32_t pressed = 0x335267;
    uint32_t text = 0xf0f6fa;
    int radius = 8;
    if (role == BUTTON_PRIMARY) {
        background = 0x64e5ca;
        pressed = 0x3abda7;
        text = 0x0d161f;
    } else if (role == BUTTON_DANGER) {
        background = 0x512631;
        pressed = 0x6a3140;
        text = 0xffb8ba;
    } else if (role == BUTTON_SELECTED) {
        background = 0x153f40;
        pressed = 0x153f40;
        text = 0x64e5ca;
    } else if (role == BUTTON_ROW) {
        background = 0x152431;
        pressed = 0x233747;
        radius = 10;
    }
    lv_obj_set_style_bg_color(button, lv_color_hex(background), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(pressed), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(button, lv_color_hex(text), 0);
    lv_obj_set_style_radius(button, radius, 0);
    lv_obj_set_style_border_width(button, role == BUTTON_SELECTED ? 2 : 0, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(0x64e5ca), 0);
    lv_obj_set_style_border_side(button, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x1a2834), LV_STATE_DISABLED);
    lv_obj_set_style_text_color(button, lv_color_hex(0x899daa), LV_STATE_DISABLED);
}

static void app_navigation(lv_obj_t *page, const char *title)
{
    lv_obj_t *run = app_button(page, "运行", 16, 744, ACTION_NAV_RUN);
    lv_obj_t *projects = app_button(page, "工程", 168, 744, ACTION_NAV_PROJECTS);
    lv_obj_t *system = app_button(page, "系统", 320, 744, ACTION_NAV_SYSTEM);
    ui_obj_set_size(run, 144, 48);
    ui_obj_set_size(projects, 144, 48);
    ui_obj_set_size(system, 144, 48);
    app_button_set_role(!strcmp(title, "运行") ? run : !strcmp(title, "工程") ? projects : system,
                        BUTTON_SELECTED);
}

static void app_keyboard_event(lv_event_t *event)
{
    lv_obj_t *keyboard = lv_event_get_target(event);
    lv_obj_t *page = lv_obj_get_parent(keyboard);
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    if (chrome) {
        chrome->keyboard_hidden = true;
    }
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}

static void app_keyboard_apply(lv_obj_t *page, app_chrome_t *chrome)
{
    if (!chrome->keyboard_textarea) {
        return;
    }
    if (!s_shared_keyboard) {
        s_shared_keyboard = lv_keyboard_create(page);
        if (s_shared_keyboard) {
            lv_obj_add_event_cb(s_shared_keyboard, app_keyboard_event, LV_EVENT_READY, NULL);
            lv_obj_add_event_cb(s_shared_keyboard, app_keyboard_event, LV_EVENT_CANCEL, NULL);
        }
    } else {
        lv_obj_set_parent(s_shared_keyboard, page);
    }
    if (!s_shared_keyboard) {
        return;
    }
    lv_obj_set_align(s_shared_keyboard, LV_ALIGN_TOP_LEFT);
    ui_obj_set_size(s_shared_keyboard, 480, chrome->keyboard_height);
    ui_obj_set_pos(s_shared_keyboard, chrome->keyboard_x, chrome->keyboard_y);
    lv_keyboard_set_textarea(s_shared_keyboard, chrome->keyboard_textarea);
    if (chrome->keyboard_hidden) {
        lv_obj_add_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN);
    }
    s_composer_keyboard = s_shared_keyboard;
    s_editor_keyboard = s_shared_keyboard;
    s_repl_keyboard = s_shared_keyboard;
    s_session_keyboard = s_shared_keyboard;
}

static void app_keyboard_configure(lv_obj_t *page, lv_obj_t *textarea, int x, int y, int height, bool hidden)
{
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    chrome->keyboard_textarea = textarea;
    chrome->keyboard_x = x;
    chrome->keyboard_y = y;
    chrome->keyboard_height = height;
    chrome->keyboard_hidden = hidden;
    app_keyboard_apply(page, chrome);
}

static void app_keyboard_set_hidden(lv_obj_t *page, bool hidden)
{
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    if (chrome) {
        chrome->keyboard_hidden = hidden;
    }
    if (s_shared_keyboard) {
        if (hidden) {
            lv_obj_add_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void app_page_deleted(lv_event_t *event)
{
    lv_obj_t *page = lv_event_get_target(event);
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    if (!chrome) {
        return;
    }
    if (s_stop_button == chrome->stop_button) {
        s_stop_button = NULL;
    }
    if (s_program_state == chrome->program_state) {
        s_program_state = NULL;
    }
    if (s_task_state == chrome->task_state) {
        s_task_state = NULL;
    }
    if (s_network_state == chrome->network_state) {
        s_network_state = NULL;
    }
    if (s_shared_keyboard && lv_obj_get_parent(s_shared_keyboard) == page) {
        s_shared_keyboard = NULL;
        s_composer_keyboard = NULL;
        s_editor_keyboard = NULL;
        s_repl_keyboard = NULL;
        s_session_keyboard = NULL;
    }
    free(chrome);
    lv_obj_set_user_data(page, NULL);
}

static void app_screen_load(lv_obj_t *page)
{
    if (!page) {
        return;
    }
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    if (chrome) {
        s_program_state = chrome->program_state;
        s_task_state = chrome->task_state;
        s_network_state = chrome->network_state;
        s_stop_button = chrome->stop_button;
    }
    lv_screen_load(page);
    if (chrome) {
        app_keyboard_apply(page, chrome);
    }
    app_refresh_chrome();
}

static void app_page_set_title(lv_obj_t *page, const char *title)
{
    app_chrome_t *chrome = lv_obj_get_user_data(page);
    if (chrome && chrome->title) {
        lv_label_set_text(chrome->title, title);
    }
}

static lv_obj_t *app_background(lv_obj_t *page, int y, int height, uint32_t color)
{
    lv_obj_t *background = lv_obj_create(page);
    lv_obj_set_style_bg_color(background, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(background, 0, 0);
    lv_obj_set_style_radius(background, 0, 0);
    lv_obj_set_style_pad_all(background, 0, 0);
    lv_obj_remove_flag(background, LV_OBJ_FLAG_SCROLLABLE);
    ui_obj_set_size(background, 480, height);
    ui_obj_set_pos(background, 0, y);
    return background;
}

static lv_obj_t *app_page(const char *title, bool root, uintptr_t back_action)
{
    lv_obj_t *page = lv_obj_create(NULL);
    app_chrome_t *chrome = calloc(1, sizeof(*chrome));
    if (!chrome) {
        lv_obj_delete(page);
        return NULL;
    }
    lv_obj_set_user_data(page, chrome);
    lv_obj_add_event_cb(page, app_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_style_bg_color(page, lv_color_hex(0x0d161f), 0);
    lv_obj_set_style_text_color(page, lv_color_hex(0xf0f6fa), 0);
    app_background(page, 0, 96, 0x152431);
    if (root) {
        lv_obj_t *brand = app_label(page, "P4", 16, 4);
        lv_obj_set_style_text_color(brand, lv_color_hex(0x64e5ca), 0);
        ui_obj_set_size(brand, 48, 48);
        lv_obj_set_style_text_align(brand, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(brand, 12, 0);
        chrome->title = app_label(page, title, 76, 4);
    } else {
        if (back_action) {
            lv_obj_t *button = app_button(page, "上级", 16, 4, back_action);
            chrome->back_button = button;
            ui_obj_set_size(button, 48, 48);
        }
        chrome->title = app_label(page, title, 76, 4);
    }
    ui_obj_set_size(chrome->title, 272, 48);
    lv_obj_set_style_pad_top(chrome->title, 12, 0);
    lv_label_set_long_mode(chrome->title, LV_LABEL_LONG_DOT);
    chrome->stop_button = app_button(page, "停止程序", 360, 4, 3);
    ui_obj_set_size(chrome->stop_button, 104, 48);
    chrome->program_state = app_label(page, "程序 未运行", 16, 56);
    chrome->task_state = app_label(page, "任务 空闲", 192, 56);
    chrome->network_state = app_label(page, "离线", 408, 56);
    ui_obj_set_size(chrome->program_state, 176, 40);
    ui_obj_set_size(chrome->task_state, 216, 40);
    ui_obj_set_size(chrome->network_state, 56, 40);
    lv_obj_set_style_pad_top(chrome->program_state, 10, 0);
    lv_obj_set_style_pad_top(chrome->task_state, 10, 0);
    lv_obj_set_style_pad_top(chrome->network_state, 10, 0);
    lv_obj_set_style_text_color(chrome->program_state, lv_color_hex(0x64e5ca), 0);
    lv_obj_set_style_text_color(chrome->task_state, lv_color_hex(0xffd080), 0);
    lv_obj_set_style_text_color(chrome->network_state, lv_color_hex(0xb2c6d4), 0);
    app_background(page, 95, 1, 0x385061);
    if (root) {
        app_background(page, 736, 64, 0x152431);
        app_background(page, 736, 1, 0x385061);
        app_navigation(page, title);
    }
    return page;
}

static lv_obj_t *app_row(lv_obj_t *parent, const char *title, const char *subtitle,
                         int y, uintptr_t action)
{
    lv_obj_t *button = app_button(parent, title, 16, y, action);
    ui_obj_set_size(button, 448, 72);
    app_button_set_role(button, BUTTON_ROW);
    lv_obj_t *label = lv_obj_get_child(button, 0);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 12, -9);
    lv_obj_t *detail = lv_label_create(button);
    lv_label_set_text(detail, subtitle);
    lv_obj_set_style_text_color(detail, lv_color_hex(0xb2c6d4), 0);
    lv_obj_align(detail, LV_ALIGN_LEFT_MID, 12, 13);
    lv_obj_t *arrow = lv_label_create(button);
    lv_label_set_text(arrow, ">");
    lv_obj_set_style_text_color(arrow, lv_color_hex(0x64e5ca), 0);
    lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -12, 0);
    return button;
}

static void app_refresh_chrome(void)
{
    controller_runtime_state_t state = controller_runtime_get_state();
    bool running = state != CONTROLLER_RUNTIME_IDLE;
    if (s_program_state) {
        lv_label_set_text(s_program_state, running ? "程序 运行中" : "程序 未运行");
    }
    if (s_task_state) {
        int agent = agent_state();
        lv_label_set_text(s_task_state, agent == 1 ? "任务 开发中" : agent == 4 ? "任务 已中止" : "任务 空闲");
    }
    if (s_network_state) {
        lv_label_set_text(s_network_state, board_wifi_connected() ? "在线" : "离线");
    }
    if (s_selected_workspace) {
        lv_label_set_text(s_selected_workspace, s_launch_workspace);
    }
    if (s_running_workspace) {
        if (running) {
            lv_label_set_text_fmt(s_running_workspace, "正在运行 · %s", controller_runtime_workspace());
        } else {
            lv_label_set_text(s_running_workspace, "尚未运行 · 点击右上角启动程序");
        }
    }
    if (s_chat_continue) {
        lv_label_set_text(lv_obj_get_child(s_chat_continue, 0), agent_state() == 1 ? "追加说明" : "继续对话");
    }
    if (s_project_home && lv_screen_active() == s_project_home) {
        project_home_update_actions();
    }
    if (s_run_button) {
        if (running || lv_screen_active() != s_home) {
            lv_obj_add_flag(s_run_button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_run_button, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (s_stop_button) {
        if (running) {
            lv_obj_remove_flag(s_stop_button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_stop_button, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static char *edit_strdup(const char *text);

static draft_slot_t *draft_slot(const char *id, bool create)
{
    draft_slot_t *empty = NULL;
    for (int i = 0; i < DRAFT_SLOT_COUNT; ++i) {
        if (!strcmp(s_drafts[i].id, id)) {
            return &s_drafts[i];
        }
        if (!s_drafts[i].id[0] && !empty) {
            empty = &s_drafts[i];
        }
    }
    if (create && empty) {
        snprintf(empty->id, sizeof(empty->id), "%s", id);
        return empty;
    }
    return NULL;
}

static void draft_save_current(void)
{
    if (!s_draft_session[0] || !s_chat_input) {
        return;
    }
    draft_slot_t *slot = draft_slot(s_draft_session, true);
    if (!slot) {
        return;
    }
    free(slot->text);
    slot->text = edit_strdup(lv_textarea_get_text(s_chat_input));
    slot->cursor = lv_textarea_get_cursor_pos(s_chat_input);
    slot->attachment = s_chat_attachment;
}

static void draft_load_current(void)
{
    const char *id = agent_session_id();
    if (!strcmp(s_draft_session, id)) {
        return;
    }
    draft_save_current();
    draft_slot_t *slot = draft_slot(id, true);
    if (!slot) {
        return;
    }
    s_chat_attachment = slot->attachment;
    lv_textarea_set_text(s_chat_input, slot->text ? slot->text : "");
    lv_textarea_set_cursor_pos(s_chat_input, slot->cursor);
    snprintf(s_draft_session, sizeof(s_draft_session), "%s", id);
}

static void open_composer(bool new_session)
{
    if (!s_composer) {
        s_composer = app_page("输入需求", false, ACTION_COMPOSER_BACK);
        s_chat_input = lv_textarea_create(s_composer);
        ui_obj_set_size(s_chat_input, 448, 88);
        ui_obj_set_pos(s_chat_input, 16, 144);
        lv_textarea_set_max_length(s_chat_input, 4096);
        lv_textarea_set_placeholder_text(s_chat_input, "输入需求，识别内容不会自动发送");
        ui_obj_set_size(app_button(s_composer, "左移", 16, 244, ACTION_CURSOR_LEFT), 106, 48);
        ui_obj_set_size(app_button(s_composer, "右移", 130, 244, ACTION_CURSOR_RIGHT), 106, 48);
        ui_obj_set_size(app_button(s_composer, "编辑", 244, 244, ACTION_TOGGLE_KEYBOARD), 106, 48);
        ui_obj_set_size(app_button(s_composer, "附件", 358, 244, ACTION_OPEN_ATTACHMENTS), 106, 48);
        s_voice_button = app_button(s_composer, "按住说话", 16, 304, 11);
        ui_obj_set_size(s_voice_button, 448, 68);
        s_voice_status = app_label(s_composer, "按住录音 · 松手识别 · 上滑取消", 16, 384);
        ui_obj_set_size(s_voice_status, 448, 20);
        ui_obj_set_size(app_button(s_composer, "清空", 16, 416, ACTION_CLEAR_DRAFT), 220, 48);
        s_chat_send_button = app_button(s_composer, "发送", 244, 416, 20);
        ui_obj_set_size(s_chat_send_button, 220, 48);
        app_keyboard_configure(s_composer, s_chat_input, 0, 500, 300, true);
    }
    s_composer_new = new_session;
    app_page_set_title(s_composer, new_session ? "输入需求" : agent_state() == 1 ? "追加说明" : "继续对话");
    lv_label_set_text(lv_obj_get_child(s_voice_button, 0),
                      s_asr_state == 1 ? "录音中 · 松开识别" : s_asr_state == 3 ? "识别中" : "按住说话");
    draft_load_current();
    app_screen_load(s_composer);
}

static void open_attachments(void)
{
    if (!s_attachment_page) {
        s_attachment_page = app_page("待发送附件", false, ACTION_OPEN_COMPOSER);
        s_attachment_label = app_label(s_attachment_page, "", 16, 112);
        lv_obj_set_width(s_attachment_label, 448);
        lv_label_set_long_mode(s_attachment_label, LV_LABEL_LONG_WRAP);
        ui_obj_set_size(app_button(s_attachment_page, "移除附件", 16, 252, 21), 220, 48);
        ui_obj_set_size(app_button(s_attachment_page, "完成", 244, 252, ACTION_OPEN_COMPOSER), 220, 48);
    }
    lv_label_set_text(s_attachment_label, s_chat_attachment ? s_chat_attachment : "暂无附件");
    app_screen_load(s_attachment_page);
}

static void chat_append_role(const char *role)
{
    lv_textarea_add_text(s_chat_history, "\n\n");
    lv_textarea_add_text(s_chat_history, role);
    lv_textarea_add_text(s_chat_history, "\n────────────────\n");
}

static void chat_context_update(void)
{
    if (!s_context_button) {
        return;
    }
    int usage = agent_context_usage_percent();
    lv_label_set_text_fmt(lv_obj_get_child(s_context_button, 0), "上下文 %d%%", usage);
    s_chat_context_updated_ms = lv_tick_get();
    ESP_LOGI(TAG, "Chat context updated=%d%%", usage);
}

static void open_chat(void)
{
    ESP_LOGI(TAG, "Chat open");
    lv_obj_t *active = lv_screen_active();
    if (active == s_home) {
        s_chat_from_home = true;
    } else if (active == s_project_home || active == s_sessions) {
        s_chat_from_home = false;
    }
    if (!s_chat) {
        s_chat = app_page(agent_session_id(), false, ACTION_OPEN_PROJECT_HOME);
        s_chat_return_button = app_button(s_chat, "返回", 72, 4, ACTION_NAV_RUN);
        ui_obj_set_size(s_chat_return_button, 48, 48);
        s_chat_context = app_label(s_chat, "", 16, 112);
        ui_obj_set_size(app_button(s_chat, "前往程序界面", 16, 144, ACTION_OPEN_PANEL), 448, 48);
        s_mode_button = app_button(s_chat, "开发", 16, 204, ACTION_MODE);
        ui_obj_set_size(s_mode_button, 144, 48);
        s_context_button = app_button(s_chat, "上下文", 168, 204, ACTION_CONTEXT);
        ui_obj_set_size(s_context_button, 144, 48);
        ui_obj_set_size(app_button(s_chat, "中止任务", 320, 204, 21), 144, 48);
        s_chat_history = lv_textarea_create(s_chat);
        ui_obj_set_size(s_chat_history, 448, 484);
        ui_obj_set_pos(s_chat_history, 16, 252);
        lv_textarea_set_max_length(s_chat_history, 0);
        lv_obj_set_style_bg_color(s_chat_history, lv_color_hex(0x080f16), 0);
        s_chat_continue = app_button(s_chat, "继续对话", 16, 744, ACTION_OPEN_COMPOSER);
        ui_obj_set_size(s_chat_continue, 448, 48);
    }
    ESP_LOGI(TAG, "Chat page created");
    app_page_set_title(s_chat, agent_session_id());
    lv_label_set_text_fmt(s_chat_context, "%s / %s", workspace_name(), agent_session_id());
    static const char *modes[] = {"对话", "开发", "调试"};
    int mode = agent_mode();
    lv_label_set_text(lv_obj_get_child(s_mode_button, 0), mode >= 0 && mode < 3 ? modes[mode] : "开发");
    chat_context_update();
    char *history = agent_history_text();
    ESP_LOGI(TAG, "Chat history bytes=%u", history ? (unsigned)strlen(history) : 0);
    if (history) {
        const char *recent = history;
        size_t history_len = strlen(history);
        if (history_len > 2048) {
            recent += history_len - 2048;
            while (*recent && ((uint8_t)*recent & 0xc0) == 0x80) {
                ++recent;
            }
            lv_textarea_set_text(s_chat_history, "[仅显示近期历史]\n");
            lv_textarea_add_text(s_chat_history, recent);
        } else {
            lv_textarea_set_text(s_chat_history, recent);
        }
        free(history);
    }
    ESP_LOGI(TAG, "Chat history assigned");
    if (agent_state() != 1) {
        s_chat_stream_open = false;
        s_chat_stream_revision = agent_stream_revision();
        s_chat_stream_len = 0;
        s_chat_agent_started = false;
    } else if (!s_chat_stream_open) {
        s_chat_stream_open = true;
        s_chat_stream_revision = 0;
        s_chat_stream_len = 0;
        s_chat_agent_started = false;
    }
    if (s_chat_from_home) {
        lv_obj_remove_flag(s_chat_return_button, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_chat_return_button, LV_OBJ_FLAG_HIDDEN);
    }
    app_screen_load(s_chat);
    ESP_LOGI(TAG, "Chat page loaded");
}

static void refresh_projects(void)
{
    static char list[2048];
    int32_t scroll_y = s_project_list ? lv_obj_get_scroll_y(s_project_list) : 0;
    esp_err_t ret = workspace_list_ordered(list, sizeof(list), s_project_sort);
    if (s_project_list) {
        lv_obj_clean(s_project_list);
    }
    s_project_name_count = 0;
    int total = 0;
    if (ret == ESP_OK) {
        char *cursor = list;
        while (*cursor) {
            char *end = strchr(cursor, '\n');
            if (end) {
                *end = '\0';
            }
            char *current = strstr(cursor, " [current]");
            if (current) {
                *current = '\0';
            }
            if (*cursor) {
                ++total;
                if (s_project_name_count < PROJECT_ROW_LIMIT) {
                    snprintf(s_project_names[s_project_name_count++], 64, "%.*s", 63, cursor);
                }
            }
            if (!end) {
                break;
            }
            cursor = end + 1;
        }
    }
    if (s_project_list) {
        if (ret != ESP_OK) {
            app_label(s_project_list, esp_err_to_name(ret), 16, 12);
        } else if (!total) {
            app_label(s_project_list, "尚无工程，可新建或导入", 16, 12);
        }
        for (int i = 0; i < s_project_name_count; ++i) {
            app_row(s_project_list, s_project_names[i],
                    !strcmp(s_project_names[i], s_launch_workspace) ? "启动目标 · 点击浏览" : "本地工程 · 点击浏览",
                    i * 84, ACTION_PROJECT_ROW_BASE + i);
        }
    }
    static const char *sort_names[] = {"修改序号降序", "创建序号降序", "名称升序"};
    if (s_project_count_label && total > PROJECT_ROW_LIMIT) {
        lv_label_set_text_fmt(s_project_count_label, "共 %d 个工程 · 显示前 %d 个 · %s",
                              total, PROJECT_ROW_LIMIT, sort_names[s_project_sort]);
    } else if (s_project_count_label) {
        lv_label_set_text_fmt(s_project_count_label, "共 %d 个工程 · %s", total, sort_names[s_project_sort]);
    }
    if (s_launch_list) {
        lv_obj_clean(s_launch_list);
        for (int i = 0; i < s_project_name_count; ++i) {
            app_row(s_launch_list, s_project_names[i],
                    !strcmp(s_project_names[i], s_launch_workspace) ? "当前启动目标" : "点击设为下次启动目标",
                    i * 84, ACTION_LAUNCH_ROW_BASE + i);
        }
    }
    if (s_project_list) {
        lv_obj_scroll_to_y(s_project_list, scroll_y, LV_ANIM_OFF);
    }
}

static void open_projects(void);
static void open_project_settings(bool from_hardware);

static void open_project_form(uintptr_t action)
{
    if (!s_project_form) {
        s_project_form = app_page("工程操作", false, ACTION_PROJECT_FORM_CANCEL);
        s_project_name = lv_textarea_create(s_project_form);
        ui_obj_set_size(s_project_name, 448, 88);
        ui_obj_set_pos(s_project_name, 16, 144);
        lv_textarea_set_one_line(s_project_name, true);
        lv_textarea_set_max_length(s_project_name, 63);
        ui_obj_set_size(app_button(s_project_form, "取消", 16, 364, ACTION_PROJECT_FORM_CANCEL), 220, 48);
        ui_obj_set_size(app_button(s_project_form, "确认", 244, 364, ACTION_PROJECT_FORM_SUBMIT), 220, 48);
        s_project_form_status = app_label(s_project_form, "", 16, 424);
        ui_obj_set_size(s_project_form_status, 448, 48);
        lv_label_set_long_mode(s_project_form_status, LV_LABEL_LONG_WRAP);
        app_keyboard_configure(s_project_form, s_project_name, 0, 500, 300, false);
    }
    s_project_form_action = action;
    s_project_form_back = action == ACTION_PROJECT_NEW || action == ACTION_PROJECT_IMPORT ?
                          ACTION_NAV_PROJECTS : ACTION_PROJECT_SETTINGS;
    const char *title = "新建工程";
    const char *placeholder = "工程名称";
    if (action == ACTION_PROJECT_IMPORT) {
        title = "导入工程";
        placeholder = "SD 卡 exports 中的目录名";
    } else if (action == ACTION_PROJECT_COPY) {
        title = "复制工程";
        placeholder = "新工程名称";
    } else if (action == ACTION_PROJECT_RENAME) {
        title = "重命名工程";
        placeholder = "新工程名称";
    } else if (action == ACTION_PROJECT_DELETE) {
        title = "删除工程";
        placeholder = "确认要删除的工程名";
    }
    app_page_set_title(s_project_form, title);
    lv_textarea_set_text(s_project_name, "");
    lv_textarea_set_placeholder_text(s_project_name, placeholder);
    lv_label_set_text(s_project_form_status, action == ACTION_PROJECT_DELETE ?
                      "删除只作用于输入名称对应的工程，需要再次确认" : "名称仅使用本地工程允许的字符");
    s_project_delete_confirm = false;
    app_screen_load(s_project_form);
}

static void open_files(void)
{
    if (!s_files_page) {
        s_files_page = app_page("文件", false, ACTION_OPEN_PROJECT_HOME);
        s_files_context = app_label(s_files_page, "", 16, 112);
        const char *buttons[] = {"新文件", "搜索", "管理"};
        for (int i = 0; i < 3; ++i) {
            lv_obj_t *button = app_button(s_files_page, buttons[i], 16 + i * 152, 144, 0);
            ui_obj_set_size(button, 144, 48);
            lv_obj_add_state(button, LV_STATE_DISABLED);
        }
        s_file_list = lv_obj_create(s_files_page);
        ui_obj_set_size(s_file_list, 480, 532);
        ui_obj_set_pos(s_file_list, 0, 204);
        lv_obj_set_style_bg_color(s_file_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_file_list, 0, 0);
        lv_obj_set_style_radius(s_file_list, 0, 0);
        lv_obj_set_style_pad_all(s_file_list, 0, 0);
        lv_obj_set_scroll_dir(s_file_list, LV_DIR_VER);
    }
    lv_label_set_text_fmt(s_files_context, "%s / 根目录", workspace_name());
    static char files[4096];
    int32_t scroll_y = lv_obj_get_scroll_y(s_file_list);
    esp_err_t ret = workspace_list_files(files, sizeof(files));
    lv_obj_clean(s_file_list);
    s_file_name_count = 0;
    if (ret == ESP_OK) {
        char *cursor = files;
        while (*cursor && s_file_name_count < FILE_ROW_LIMIT) {
            char *end = strchr(cursor, '\n');
            if (end) {
                *end = '\0';
            }
            if (*cursor) {
                snprintf(s_file_names[s_file_name_count++], 128, "%.*s", 127, cursor);
            }
            if (!end) {
                break;
            }
            cursor = end + 1;
        }
    }
    if (ret != ESP_OK) {
        app_label(s_file_list, esp_err_to_name(ret), 16, 12);
    } else if (!s_file_name_count) {
        app_label(s_file_list, "工程目录为空", 16, 12);
    }
    for (int i = 0; i < s_file_name_count; ++i) {
        bool directory = s_file_names[i][strlen(s_file_names[i]) - 1] == '/';
        lv_obj_t *row = app_row(s_file_list, s_file_names[i], directory ? "目录 · 内容已在清单展开" : "文本文件 · 点击编辑",
                                i * 84, ACTION_FILE_ROW_BASE + i);
        if (directory) {
            lv_obj_add_state(row, LV_STATE_DISABLED);
        }
    }
    lv_obj_scroll_to_y(s_file_list, scroll_y, LV_ANIM_OFF);
    app_screen_load(s_files_page);
}

static void open_project_home(void);

static void open_project_settings(bool from_hardware)
{
    s_project_settings_from_hardware = from_hardware;
    if (!s_project_settings_page) {
        s_project_settings_page = app_page("工程设置", false, ACTION_OPEN_PROJECT_HOME);
        s_project_settings_return = app_button(s_project_settings_page, "返回", 72, 4, ACTION_RETURN_HARDWARE);
        ui_obj_set_size(s_project_settings_return, 48, 48);
        s_project_settings_context = app_label(s_project_settings_page, "", 16, 112);
        lv_obj_set_width(s_project_settings_context, 448);
        app_row(s_project_settings_page, "硬件授权", "授权等级、待处理请求与撤销", 144, 6);
        app_row(s_project_settings_page, "应用信息", "默认入口与工程说明", 228, ACTION_OPEN_APP_INFO);
        app_row(s_project_settings_page, "开机自启动", "更改所选工程的启动设置", 312, 33);
        app_row(s_project_settings_page, "程序调用 AI", "授权范围与每次运行调用上限", 396, ACTION_OPEN_PROGRAM_AI);
        app_row(s_project_settings_page, "导出工程", "导出当前所选工程", 480, 31);
        ui_obj_set_size(app_button(s_project_settings_page, "复制", 16, 564, ACTION_PROJECT_COPY), 220, 48);
        ui_obj_set_size(app_button(s_project_settings_page, "重命名", 244, 564, ACTION_PROJECT_RENAME), 220, 48);
        ui_obj_set_size(app_button(s_project_settings_page, "删除工程", 16, 624, ACTION_PROJECT_DELETE), 448, 48);
    }
    lv_label_set_text_fmt(s_project_settings_context, from_hardware ? "来自硬件状态 · %s / 仅本工程" : "%s / 仅本工程",
                          workspace_name());
    if (from_hardware) {
        lv_obj_remove_flag(s_project_settings_return, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_project_settings_return, LV_OBJ_FLAG_HIDDEN);
    }
    app_chrome_t *chrome = lv_obj_get_user_data(s_project_settings_page);
    ui_obj_set_pos(chrome->title, from_hardware ? 132 : 76, 4);
    ui_obj_set_size(chrome->title, from_hardware ? 216 : 272, 48);
    app_screen_load(s_project_settings_page);
}

static void refresh_project_home_sessions(void)
{
    if (!s_project_home_sessions) {
        return;
    }
    char *list = s_session_list_buffer;
    esp_err_t ret = agent_list_sessions(list, sizeof(s_session_list_buffer));
    lv_obj_clean(s_project_home_sessions);
    s_project_home_session_name_count = 0;
    char default_session[41] = "";
    if (ret == ESP_OK) {
        char *cursor = list;
        while (*cursor) {
            char *end = strchr(cursor, '\n');
            if (end) {
                *end = '\0';
            }
            if (!strcmp(cursor, "default")) {
                snprintf(default_session, sizeof(default_session), "default");
            } else if (*cursor && s_project_home_session_name_count < PROJECT_SESSION_ROW_LIMIT - 1) {
                snprintf(s_project_home_session_names[s_project_home_session_name_count++], 41, "%.*s", 40, cursor);
            }
            if (!end) {
                break;
            }
            cursor = end + 1;
        }
    }
    for (int i = 0; i < s_project_home_session_name_count; ++i) {
        for (int j = i + 1; j < s_project_home_session_name_count; ++j) {
            const char *left_name = s_project_home_session_names[i];
            const char *right_name = s_project_home_session_names[j];
            int left = !strncmp(left_name, "session-", 8) ? atoi(left_name + 8) : -1;
            int right = !strncmp(right_name, "session-", 8) ? atoi(right_name + 8) : -1;
            bool current_on_right = !strcmp(right_name, agent_session_id());
            bool current_on_left = !strcmp(left_name, agent_session_id());
            bool reorder = !current_on_left && (current_on_right || right > left ||
                           (right == -1 && left == -1 && strcmp(right_name, left_name) < 0));
            if (reorder) {
                char temporary[41];
                snprintf(temporary, sizeof(temporary), "%.*s", 40, left_name);
                snprintf(s_project_home_session_names[i], 41, "%.*s", 40, right_name);
                snprintf(s_project_home_session_names[j], 41, "%.*s", 40, temporary);
            }
        }
    }
    if (default_session[0]) {
        snprintf(s_project_home_session_names[s_project_home_session_name_count++], 41, "%s", default_session);
    }
    if (ret != ESP_OK) {
        app_label(s_project_home_sessions, "会话清单读取失败", 16, 12);
    } else if (!s_project_home_session_name_count) {
        app_label(s_project_home_sessions, "暂无会话，点击上方新建", 16, 12);
    }
    for (int i = 0; i < s_project_home_session_name_count; ++i) {
        app_row(s_project_home_sessions, s_project_home_session_names[i],
                !strcmp(s_project_home_session_names[i], agent_session_id()) ? "当前会话 · 点击打开" : "点击打开对话历史",
                i * 84, ACTION_PROJECT_SESSION_ROW_BASE + i);
    }
    lv_label_set_text_fmt(s_project_home_session_count, "共 %d 个会话 · 新会话优先", s_project_home_session_name_count);
}

static void project_home_update_actions(void)
{
    bool selected = !strcmp(workspace_name(), s_launch_workspace);
    bool running = controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE;
    lv_label_set_text(s_project_home_running_hint, running ? controller_runtime_workspace() : "");
    if (running) {
        lv_obj_add_flag(s_project_home_session_count, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_project_home_session_count, LV_OBJ_FLAG_HIDDEN);
    }
    if (running) {
        lv_label_set_text_fmt(s_project_home_running_hint, "正在运行 · %s / main.py", controller_runtime_workspace());
    }
    if (selected) {
        lv_obj_add_flag(s_project_home_switch_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_project_home_panel_button, LV_OBJ_FLAG_HIDDEN);
        if (running && app_ui_panel_available()) {
            lv_obj_remove_state(s_project_home_panel_button, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(s_project_home_panel_button, LV_STATE_DISABLED);
        }
    } else {
        lv_obj_add_flag(s_project_home_panel_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_project_home_switch_button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_state(s_project_home_switch_button, LV_STATE_DISABLED);
    }
}

static void open_project_home(void)
{
    s_project_settings_from_hardware = false;
    if (!s_project_home) {
        s_project_home = app_page(workspace_name(), false, ACTION_NAV_PROJECTS);
        ui_obj_set_size(app_button(s_project_home, "文件", 16, 112, ACTION_PROJECT_FILES), 144, 48);
        ui_obj_set_size(app_button(s_project_home, "快照", 168, 112, ACTION_PROJECT_SNAPSHOTS), 144, 48);
        ui_obj_set_size(app_button(s_project_home, "工程设置", 320, 112, ACTION_PROJECT_SETTINGS), 144, 48);
        s_project_home_panel_button = app_button(s_project_home, "前往程序界面", 16, 172, ACTION_OPEN_PANEL);
        ui_obj_set_size(s_project_home_panel_button, 448, 48);
        s_project_home_switch_button = app_button(s_project_home, "切换至该工程", 16, 172, ACTION_PROJECT_SWITCH);
        ui_obj_set_size(s_project_home_switch_button, 448, 48);
        app_label(s_project_home, "工程会话", 16, 232);
        ui_obj_set_size(app_button(s_project_home, "新建会话", 16, 264, 43), 220, 48);
        ui_obj_set_size(app_button(s_project_home, "管理会话", 244, 264, ACTION_PROJECT_SESSIONS), 220, 48);
        s_project_home_running_hint = app_label(s_project_home, "", 16, 324);
        s_project_home_session_count = app_label(s_project_home, "", 16, 324);
        s_project_home_sessions = lv_obj_create(s_project_home);
        ui_obj_set_size(s_project_home_sessions, 480, 380);
        ui_obj_set_pos(s_project_home_sessions, 0, 356);
        lv_obj_set_style_bg_color(s_project_home_sessions, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_project_home_sessions, 0, 0);
        lv_obj_set_style_radius(s_project_home_sessions, 0, 0);
        lv_obj_set_style_pad_all(s_project_home_sessions, 0, 0);
        lv_obj_set_scroll_dir(s_project_home_sessions, LV_DIR_VER);
    }
    app_page_set_title(s_project_home, workspace_name());
    refresh_project_home_sessions();
    project_home_update_actions();
    app_screen_load(s_project_home);
}

static void open_switch_confirm(void)
{
    snprintf(s_switch_target, sizeof(s_switch_target), "%s", workspace_name());
    snprintf(s_switch_source, sizeof(s_switch_source), "%s", controller_runtime_workspace());
    if (!s_switch_page) {
        s_switch_page = app_page("切换运行工程", false, ACTION_OPEN_PROJECT_HOME);
        app_label(s_switch_page, "当前程序将被停止", 16, 112);
        s_switch_summary = app_label(s_switch_page, "", 16, 172);
        ui_obj_set_size(s_switch_summary, 448, 180);
        lv_label_set_long_mode(s_switch_summary, LV_LABEL_LONG_WRAP);
        ui_obj_set_size(app_button(s_switch_page, "取消", 16, 376, ACTION_OPEN_PROJECT_HOME), 220, 48);
        s_switch_confirm_button = app_button(s_switch_page, "停止并运行", 244, 376, ACTION_SWITCH_CONFIRM);
        ui_obj_set_size(s_switch_confirm_button, 220, 48);
    }
    lv_label_set_text_fmt(s_switch_summary, "正在运行 / %s · main.py\n即将运行 / %s · main.py\n停止会释放占用，已发生的硬件动作无法撤销。停止失败时不启动新工程。",
                          s_switch_source, s_switch_target);
    lv_obj_remove_state(s_switch_confirm_button, LV_STATE_DISABLED);
    app_screen_load(s_switch_page);
}

static void open_projects(void)
{
    if (!s_projects) {
        s_projects = app_page("工程", true, false);
        ui_obj_set_size(app_button(s_projects, "新建工程", 16, 112, ACTION_PROJECT_NEW), 144, 48);
        ui_obj_set_size(app_button(s_projects, "导入", 168, 112, ACTION_PROJECT_IMPORT), 144, 48);
        lv_obj_t *temporary = app_button(s_projects, "临时工程", 320, 112, 0);
        ui_obj_set_size(temporary, 144, 48);
        lv_obj_add_state(temporary, LV_STATE_DISABLED);
        s_project_sort_modified = app_button(s_projects, "修改顺序", 16, 172, ACTION_SORT_MODIFIED);
        s_project_sort_created = app_button(s_projects, "创建顺序", 168, 172, ACTION_SORT_CREATED);
        s_project_sort_name = app_button(s_projects, "名称", 320, 172, ACTION_SORT_NAME);
        ui_obj_set_size(s_project_sort_modified, 144, 48);
        ui_obj_set_size(s_project_sort_created, 144, 48);
        ui_obj_set_size(s_project_sort_name, 144, 48);
        s_project_count_label = app_label(s_projects, "", 16, 232);
        s_project_list = lv_obj_create(s_projects);
        ui_obj_set_size(s_project_list, 480, 472);
        ui_obj_set_pos(s_project_list, 0, 264);
        lv_obj_set_style_bg_color(s_project_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_project_list, 0, 0);
        lv_obj_set_style_radius(s_project_list, 0, 0);
        lv_obj_set_style_pad_all(s_project_list, 0, 0);
        lv_obj_set_scroll_dir(s_project_list, LV_DIR_VER);
    }
    app_button_set_role(s_project_sort_modified, s_project_sort == WORKSPACE_SORT_MODIFIED ? BUTTON_SELECTED : BUTTON_NORMAL);
    app_button_set_role(s_project_sort_created, s_project_sort == WORKSPACE_SORT_CREATED ? BUTTON_SELECTED : BUTTON_NORMAL);
    app_button_set_role(s_project_sort_name, s_project_sort == WORKSPACE_SORT_NAME ? BUTTON_SELECTED : BUTTON_NORMAL);
    refresh_projects();
    app_screen_load(s_projects);
}

static void open_launch_selector(void)
{
    if (!s_launch_selector) {
        s_launch_selector = app_page("选择启动工程", false, ACTION_NAV_RUN);
        app_label(s_launch_selector, "选择只改变下次启动目标，不影响运行中的程序", 16, 112);
        s_launch_list = lv_obj_create(s_launch_selector);
        ui_obj_set_size(s_launch_list, 480, 492);
        ui_obj_set_pos(s_launch_list, 0, 144);
        lv_obj_set_style_bg_color(s_launch_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_launch_list, 0, 0);
        lv_obj_set_style_radius(s_launch_list, 0, 0);
        lv_obj_set_style_pad_all(s_launch_list, 0, 0);
        lv_obj_set_scroll_dir(s_launch_list, LV_DIR_VER);
        ui_obj_set_size(app_button(s_launch_selector, "取消", 16, 648, ACTION_NAV_RUN), 448, 48);
    }
    refresh_projects();
    app_screen_load(s_launch_selector);
}

static void refresh_sessions(void)
{
    char *list = s_session_list_buffer;
    int32_t scroll_y = lv_obj_get_scroll_y(s_session_list);
    esp_err_t ret = agent_list_sessions(list, sizeof(s_session_list_buffer));
    lv_obj_clean(s_session_list);
    s_session_name_count = 0;
    if (!s_session_selected[0]) {
        snprintf(s_session_selected, sizeof(s_session_selected), "%s", agent_session_id());
    }
    char default_session[41] = "";
    if (ret == ESP_OK) {
        char *cursor = list;
        while (*cursor) {
            char *end = strchr(cursor, '\n');
            if (end) {
                *end = '\0';
            }
            if (!strcmp(cursor, "default")) {
                snprintf(default_session, sizeof(default_session), "default");
            } else if (*cursor && s_session_name_count < SESSION_ROW_LIMIT - 1) {
                snprintf(s_session_names[s_session_name_count++], 41, "%.*s", 40, cursor);
            }
            if (!end) {
                break;
            }
            cursor = end + 1;
        }
    }
    for (int i = 0; i < s_session_name_count; ++i) {
        for (int j = i + 1; j < s_session_name_count; ++j) {
            int left = !strncmp(s_session_names[i], "session-", 8) ? atoi(s_session_names[i] + 8) : 0;
            int right = !strncmp(s_session_names[j], "session-", 8) ? atoi(s_session_names[j] + 8) : 0;
            if (right > left || (right == left && strcmp(s_session_names[j], s_session_names[i]) < 0)) {
                char temporary[41];
                snprintf(temporary, sizeof(temporary), "%.*s", 40, s_session_names[i]);
                snprintf(s_session_names[i], 41, "%.*s", 40, s_session_names[j]);
                snprintf(s_session_names[j], 41, "%.*s", 40, temporary);
            }
        }
    }
    if (default_session[0] && s_session_name_count < SESSION_ROW_LIMIT) {
        snprintf(s_session_names[s_session_name_count++], 41, "%s", default_session);
    }
    if (ret != ESP_OK) {
        app_label(s_session_list, "会话清单读取失败", 16, 12);
    } else if (!s_session_name_count) {
        app_label(s_session_list, "暂无已保存会话", 16, 12);
    }
    for (int i = 0; i < s_session_name_count; ++i) {
        app_row(s_session_list, s_session_names[i],
                !strcmp(s_session_names[i], s_session_selected) ? "当前管理对象" : "点击选择会话",
                i * 84, ACTION_SESSION_ROW_BASE + i);
    }
    lv_label_set_text_fmt(s_session_context, "%s\n上下文估算 %d%%", s_session_selected, agent_context_usage_percent());
    lv_obj_scroll_to_y(s_session_list, scroll_y, LV_ANIM_OFF);
}

static void show_session_history(void)
{
    open_chat();
}

static void session_set_rename(bool visible)
{
    lv_obj_t *controls[] = {
        s_session_name,
        s_session_cursor_left,
        s_session_cursor_right,
        s_session_voice_button,
        s_session_voice_status,
    };
    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        if (visible) {
            lv_obj_remove_flag(controls[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(controls[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_t *management[] = {
        s_session_list,
        s_session_context,
        s_session_compact_button,
        s_session_history_button,
        s_session_delete_button,
        s_session_hint,
    };
    for (size_t i = 0; i < sizeof(management) / sizeof(management[0]); ++i) {
        if (visible) {
            lv_obj_add_flag(management[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(management[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    app_keyboard_set_hidden(s_sessions, !visible);
    ui_obj_set_pos(s_session_rename_button, 16, visible ? 424 : 472);
    ui_obj_set_size(s_session_rename_button, visible ? 448 : 144, visible ? 52 : 48);
    app_button_set_role(s_session_rename_button, visible ? BUTTON_PRIMARY : BUTTON_NORMAL);
    app_page_set_title(s_sessions, visible ? "重命名会话" : "管理会话");
    lv_label_set_text(lv_obj_get_child(s_session_rename_button, 0), visible ? "保存名称" : "重命名");
    if (visible) {
        lv_label_set_text(s_session_voice_status, "语音仅插入输入；点击保存名称提交");
        lv_obj_set_style_text_color(s_session_voice_status, lv_color_hex(0xb2c6d4), 0);
    }
}

static bool session_rename_is_hidden(void)
{
    const lv_obj_t *controls[] = {
        s_session_name,
        s_session_cursor_left,
        s_session_cursor_right,
        s_session_voice_button,
        s_session_voice_status,
    };
    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
        if (!lv_obj_has_flag(controls[i], LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    const app_chrome_t *chrome = lv_obj_get_user_data(s_sessions);
    return chrome && chrome->keyboard_hidden && !lv_obj_has_flag(s_session_list, LV_OBJ_FLAG_HIDDEN);
}

static void open_sessions(void)
{
    if (!s_sessions) {
        s_sessions = app_page("管理会话", false, ACTION_OPEN_PROJECT_HOME);
        s_session_list = lv_obj_create(s_sessions);
        ui_obj_set_size(s_session_list, 480, 288);
        ui_obj_set_pos(s_session_list, 0, 112);
        lv_obj_set_style_bg_color(s_session_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_session_list, 0, 0);
        lv_obj_set_style_radius(s_session_list, 0, 0);
        lv_obj_set_style_pad_all(s_session_list, 0, 0);
        lv_obj_set_scroll_dir(s_session_list, LV_DIR_VER);
        s_session_context = app_label(s_sessions, "", 16, 412);
        ui_obj_set_size(s_session_context, 448, 48);
        s_session_rename_button = app_button(s_sessions, "重命名", 16, 472, 45);
        ui_obj_set_size(s_session_rename_button, 144, 48);
        s_session_compact_button = app_button(s_sessions, "压缩", 168, 472, 47);
        ui_obj_set_size(s_session_compact_button, 144, 48);
        s_session_history_button = app_button(s_sessions, "原文", 320, 472, 48);
        ui_obj_set_size(s_session_history_button, 144, 48);
        s_session_delete_button = app_button(s_sessions, "删除会话", 16, 532, 46);
        ui_obj_set_size(s_session_delete_button, 448, 48);
        s_session_hint = app_label(s_sessions, "压缩保留原文，进行中的任务需先中止", 16, 592);
        s_session_name = lv_textarea_create(s_sessions);
        ui_obj_set_size(s_session_name, 448, 88);
        ui_obj_set_pos(s_session_name, 16, 144);
        lv_textarea_set_one_line(s_session_name, true);
        lv_textarea_set_max_length(s_session_name, 40);
        lv_textarea_set_placeholder_text(s_session_name, "新的会话名称");
        s_session_cursor_left = app_button(s_sessions, "左移", 16, 244, ACTION_CURSOR_LEFT);
        ui_obj_set_size(s_session_cursor_left, 220, 48);
        s_session_cursor_right = app_button(s_sessions, "右移", 244, 244, ACTION_CURSOR_RIGHT);
        ui_obj_set_size(s_session_cursor_right, 220, 48);
        s_session_voice_button = app_button(s_sessions, "按住说话", 16, 304, 11);
        ui_obj_set_size(s_session_voice_button, 448, 68);
        s_session_voice_status = app_label(s_sessions, "语音识别仅插入重命名输入，不会发送", 16, 384);
        app_keyboard_configure(s_sessions, s_session_name, 0, 500, 300, true);
    }
    session_set_rename(false);
    refresh_sessions();
    app_screen_load(s_sessions);
}

static void refresh_resources(void)
{
    size_t count;
    const board_pin_resource_t *resources = board_pin_resources(&count);
    for (size_t i = 0; i < count && i < s_resource_row_count; ++i) {
        int access = 0;
        bool revoked = false;
        const char *owner = "idle";
        esp_err_t ret = controller_authorization_pin_state(resources[i].pin, &access, &revoked, &owner);
        if (ret != ESP_OK) {
            lv_label_set_text(s_resource_status_labels[i], "状态读取失败");
            continue;
        }
        const char *authorization = revoked ? "已撤销" : !access ? "未授权" :
            access == (CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE) ? "已授权读写" :
            access == CONTROLLER_ACCESS_READ ? "已授权读取" : "已授权写入";
        lv_label_set_text_fmt(s_resource_status_labels[i], "%s · %s", authorization,
                              !strcmp(owner, "idle") ? "空闲" : owner);
        lv_obj_set_style_text_color(s_resource_status_labels[i],
                                    lv_color_hex(revoked ? 0xffb8ba : access ? 0x9fe8c1 : 0xb2c6d4), 0);
        lv_label_set_text(lv_obj_get_child(s_resource_buttons[i], 0), access ? "撤销" : "授权");
        app_button_set_role(s_resource_buttons[i], access ? BUTTON_DANGER : BUTTON_NORMAL);
    }
}

static void open_resources(void)
{
    if (!s_resources_page) {
        s_resources_page = app_page("硬件授权", false, ACTION_PROJECT_SETTINGS);
        ui_obj_set_size(app_button(s_resources_page, "谨慎", 16, 112, 35), 144, 48);
        ui_obj_set_size(app_button(s_resources_page, "普通", 168, 112, 36), 144, 48);
        ui_obj_set_size(app_button(s_resources_page, "自主", 320, 112, 37), 144, 48);
        s_resources_list = lv_obj_create(s_resources_page);
        ui_obj_set_size(s_resources_list, 480, 560);
        ui_obj_set_pos(s_resources_list, 0, 172);
        lv_obj_set_style_bg_color(s_resources_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_resources_list, 0, 0);
        lv_obj_set_style_radius(s_resources_list, 0, 0);
        lv_obj_set_style_pad_all(s_resources_list, 0, 0);
        lv_obj_set_scroll_dir(s_resources_list, LV_DIR_VER);
        s_resource_row_count = 0;
        const board_pin_resource_t *resources = board_pin_resources(&s_resource_row_count);
        s_resource_status_labels = heap_caps_calloc(s_resource_row_count, sizeof(*s_resource_status_labels), MALLOC_CAP_SPIRAM);
        s_resource_buttons = heap_caps_calloc(s_resource_row_count, sizeof(*s_resource_buttons), MALLOC_CAP_SPIRAM);
        if (!s_resource_status_labels || !s_resource_buttons) {
            app_label(s_resources_list, "内存不足，无法显示授权列表", 16, 12);
            s_resource_row_count = 0;
        }
        for (size_t i = 0; i < s_resource_row_count; ++i) {
            char label[64];
            snprintf(label, sizeof(label), "GPIO%d · %s", resources[i].pin, resources[i].connector);
            lv_obj_t *title = app_label(s_resources_list, label, 8, i * 64);
            ui_obj_set_size(title, 320, 24);
            s_resource_status_labels[i] = app_label(s_resources_list, "", 8, i * 64 + 28);
            ui_obj_set_size(s_resource_status_labels[i], 320, 28);
            s_resource_buttons[i] = app_button(s_resources_list, "授权", 348, i * 64 + 4,
                                                ACTION_RESOURCE_TOGGLE_BASE + i);
            ui_obj_set_size(s_resource_buttons[i], 108, 48);
        }
    }
    refresh_resources();
    app_screen_load(s_resources_page);
}

static void asr_start(void)
{
    s_asr_for_rename = lv_screen_active() == s_sessions && s_session_name &&
                       !lv_obj_has_flag(s_session_name, LV_OBJ_FLAG_HIDDEN);
    if (s_asr_for_rename) {
        s_asr_target = s_session_name;
        s_asr_button = s_session_voice_button;
        s_asr_status_label = s_session_voice_status;
    } else {
        if (lv_screen_active() != s_composer) {
            open_composer(false);
        }
        s_asr_target = s_chat_input;
        s_asr_button = s_voice_button;
        s_asr_status_label = s_voice_status;
    }
    if (s_asr_state == 1 || s_asr_state == 3) {
        return;
    }
    if (s_asr_task_handle) {
        if (eTaskGetState(s_asr_task_handle) != eDeleted) {
            return;
        }
        s_asr_task_handle = NULL;
    }
    snprintf(s_asr_owner, sizeof(s_asr_owner), "%s", s_draft_session);
    free(s_asr_before);
    s_asr_before = s_asr_target ? edit_strdup(lv_textarea_get_text(s_asr_target)) : NULL;
    s_asr_cursor = s_asr_target ? lv_textarea_get_cursor_pos(s_asr_target) : 0;
    s_asr_state = 1;
    s_asr_task_handle = xTaskCreateStaticPinnedToCore(asr_task, "asr", APP_TASK_STACK_BYTES, NULL, 4,
                                                      s_asr_task_stack, &s_asr_task_tcb, 0);
    if (!s_asr_task_handle) {
        s_asr_state = -1;
        app_log(esp_err_to_name(ESP_ERR_NO_MEM));
    } else {
        app_log("ASR: recording; release to upload");
    }
}

static void asr_finish(void)
{
    if (s_asr_state == 1) {
        s_asr_stop = true;
        app_log("ASR: finishing recording");
    }
}

static void asr_toggle(void)
{
    if (s_asr_state == 1) {
        asr_finish();
    } else if (s_asr_state == 3) {
        s_asr_cancel = true;
        app_log("ASR: cancelling; draft preserved");
    } else {
        asr_start();
    }
}

void app_ui_asr_toggle(void)
{
    if (lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        asr_toggle();
        lvgl_port_unlock();
    }
}

static void asr_cancel_request(void)
{
    s_asr_cancel = true;
    s_asr_stop = true;
    app_log("ASR: cancelled by swipe; draft preserved");
}

static void voice_event(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        lv_point_t point;
        lv_indev_get_point(lv_indev_get_act(), &point);
        s_voice_start_y = point.y;
        s_voice_cancelled = false;
        asr_start();
    } else if (code == LV_EVENT_PRESSING && !s_voice_cancelled) {
        lv_point_t point;
        lv_indev_get_point(lv_indev_get_act(), &point);
        if (s_voice_start_y - point.y > 60) {
            s_voice_cancelled = true;
            asr_cancel_request();
        }
    } else if (code == LV_EVENT_RELEASED && !s_voice_cancelled) {
        asr_finish();
    }
}

static void open_output(void)
{
    if (!s_output_page) {
        s_output_page = app_page("程序输出", false, ACTION_NAV_RUN);
        s_terminal = lv_textarea_create(s_output_page);
        ui_obj_set_size(s_terminal, 460, 600);
        ui_obj_set_pos(s_terminal, 10, 104);
        lv_textarea_set_max_length(s_terminal, OUTPUT_RECENT_CAPACITY);
        s_status = app_label(s_output_page, "", 10, 716);
        lv_obj_set_style_text_color(s_status, lv_color_hex(0xb2c6d4), 0);
    }
    output_recent_set(s_terminal);
    app_screen_load(s_output_page);
}

static void open_interpreter(void)
{
    if (!s_interpreter_page) {
        s_interpreter_page = app_page("解释器", false, ACTION_NAV_RUN);
        app_label(s_interpreter_page, "MicroPython  ·  4 MiB 用户堆", 16, 112);
        app_label(s_interpreter_page, "可用模块以当前开发板清单为准", 16, 156);
        app_button(s_interpreter_page, "交互调试", 16, 216, ACTION_OPEN_REPL);
        app_button(s_interpreter_page, "重置解释器", 16, 288, ACTION_RESET_RUNTIME);
    }
    app_screen_load(s_interpreter_page);
}

static void open_repl(void)
{
    if (!s_repl_page) {
        s_repl_page = app_page("交互调试", false, ACTION_OPEN_INTERPRETER);
        app_label(s_repl_page, "交互环境 / MicroPython REPL", 16, 112);
        s_repl_history = lv_textarea_create(s_repl_page);
        ui_obj_set_size(s_repl_history, 448, 216);
        ui_obj_set_pos(s_repl_history, 16, 144);
        lv_textarea_set_max_length(s_repl_history, 0);
        lv_obj_set_style_bg_color(s_repl_history, lv_color_hex(0x080f16), 0);
        s_repl_input = lv_textarea_create(s_repl_page);
        ui_obj_set_size(s_repl_input, 448, 88);
        ui_obj_set_pos(s_repl_input, 16, 372);
        lv_textarea_set_max_length(s_repl_input, 4096);
        lv_textarea_set_placeholder_text(s_repl_input, ">>> 输入 Python 代码");
        ui_obj_set_size(app_button(s_repl_page, "键盘", 16, 472, ACTION_REPL_KEYBOARD), 220, 48);
        ui_obj_set_size(app_button(s_repl_page, "执行", 244, 472, ACTION_REPL_EXECUTE), 220, 48);
        app_label(s_repl_page, "调试变量只在本次解释器环境中保留", 16, 532);
        app_keyboard_configure(s_repl_page, s_repl_input, 0, 570, 230, true);
    }
    output_recent_set(s_repl_history);
    app_screen_load(s_repl_page);
}

static void open_sd_format(bool final)
{
    s_sd_format_final = final;
    if (!s_sd_format_page) {
        s_sd_format_page = app_page("格式化存储卡", false, ACTION_OPEN_SD);
        s_sd_format_label = app_label(s_sd_format_page, "", 16, 112);
        ui_obj_set_size(s_sd_format_label, 448, 216);
        lv_label_set_long_mode(s_sd_format_label, LV_LABEL_LONG_WRAP);
        ui_obj_set_size(app_button(s_sd_format_page, "取消", 16, 376, ACTION_OPEN_SD), 220, 48);
        s_sd_format_confirm_button = app_button(s_sd_format_page, "", 244, 376, ACTION_SD_FORMAT_FINAL);
        ui_obj_set_size(s_sd_format_confirm_button, 220, 48);
    }
    lv_label_set_text(s_sd_format_label, final ?
                      "最终确认：存储卡中的工程、会话和配置将全部删除。此操作不可撤销。请确认已备份需要保留的内容。" :
                      "格式化会删除存储卡中的全部内容，包括工程、会话和凭据。运行中的程序必须先停止。继续仅进入最终确认，不会立即格式化。");
    lv_label_set_text(lv_obj_get_child(s_sd_format_confirm_button, 0), final ? "确认清空" : "继续");
    if (!final && controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
        lv_obj_add_state(s_sd_format_confirm_button, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_sd_format_confirm_button, LV_STATE_DISABLED);
    }
    app_screen_load(s_sd_format_page);
}

static void open_sd(void)
{
    if (!s_sd_page) {
        s_sd_page = app_page("SD 卡与维护", false, ACTION_NAV_SYSTEM);
        s_sd_status = app_label(s_sd_page, "", 16, 112);
        ui_obj_set_size(s_sd_status, 448, 72);
        lv_label_set_long_mode(s_sd_status, LV_LABEL_LONG_WRAP);
        s_sd_detail = app_label(s_sd_page, "标准资源只补缺，不覆盖用户工程", 16, 196);
        ui_obj_set_size(s_sd_detail, 448, 64);
        lv_label_set_long_mode(s_sd_detail, LV_LABEL_LONG_WRAP);
        ui_obj_set_size(app_button(s_sd_page, "重新检测", 16, 272, ACTION_OPEN_SD), 220, 48);
        ui_obj_set_size(app_button(s_sd_page, "检查与修复", 244, 272, ACTION_SD_REPAIR), 220, 48);
        s_sd_space_button = app_button(s_sd_page, "空间明细", 16, 332, ACTION_SD_SPACE);
        ui_obj_set_size(s_sd_space_button, 448, 48);
        ui_obj_set_size(app_button(s_sd_page, "格式化存储卡", 16, 424, ACTION_SD_FORMAT_START), 448, 48);
    }
    board_sdcard_prepare();
    uint64_t total = 0;
    uint64_t free = 0;
    if (board_sdcard_info(&total, &free) == ESP_OK && total) {
        lv_label_set_text_fmt(s_sd_status, "已挂载 · 可读写\n已用 %u%% · 总容量 %llu MiB",
                              (unsigned)((total - free) * 100 / total), (unsigned long long)(total / 1048576));
    } else {
        lv_label_set_text(s_sd_status, "未检测到存储卡\n工程和配置当前使用内部存储");
    }
    app_screen_load(s_sd_page);
}

static void cloud_input_event(lv_event_t *event)
{
    lv_keyboard_set_textarea(s_shared_keyboard, lv_event_get_target(event));
    app_keyboard_set_hidden(s_cloud_page, false);
}

static void cloud_select_service(int service)
{
    s_cloud_service = service;
    static const char *names[] = {"模型", "语音", "搜索", "抓取"};
    for (int i = 0; i < 4; ++i) {
        app_button_set_role(s_cloud_tabs[i], i == service ? BUTTON_SELECTED : BUTTON_NORMAL);
    }
    cloud_config_t config;
    cloud_config_load(&config);
    const char *url = service == 0 ? config.base_url : service == 1 ? config.asr_url :
                      service == 2 ? config.search_url : config.fetch_url;
    const char *key = service == 0 ? config.api_key : service == 1 ? config.asr_api_key :
                      service == 2 ? config.search_api_key : config.fetch_api_key;
    if (service != 0) {
        if (!url[0]) {
            url = config.base_url;
        }
        if (!key[0]) {
            key = config.api_key;
        }
    }
    lv_label_set_text_fmt(s_cloud_url_label, "服务地址 / %s", names[service]);
    lv_label_set_text(s_cloud_model_label, "模型");
    if (service == 0) {
        lv_obj_remove_flag(s_cloud_model_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_cloud_model, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_cloud_context_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_cloud_context, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_cloud_model_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_cloud_model, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_cloud_context_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_cloud_context, LV_OBJ_FLAG_HIDDEN);
    }
    lv_textarea_set_text(s_cloud_url, url);
    lv_textarea_set_text(s_cloud_model, service == 0 ? config.model : "");
    char context_limit[8];
    snprintf(context_limit, sizeof(context_limit), "%d", config.context_limit > 0 ? config.context_limit / 1024 : 64);
    lv_textarea_set_text(s_cloud_context, context_limit);
    if (service == 0) {
        ESP_LOGI(TAG, "Cloud context limit=%d KiB", config.context_limit / 1024);
    }
    lv_textarea_set_text(s_cloud_key, "");
    lv_textarea_set_placeholder_text(s_cloud_key, *key ? "已配置，留空保持不变" : "输入 API Key");
    app_keyboard_set_hidden(s_cloud_page, true);
    lv_obj_set_style_text_color(s_cloud_status, lv_color_hex(0xb2c6d4), 0);
    cloud_config_clear(&config);
}

static esp_err_t cloud_collect_config(cloud_config_t *config)
{
    esp_err_t ret = cloud_config_load(config);
    if (ret == ESP_ERR_NOT_FOUND) {
        memset(config, 0, sizeof(*config));
        ret = ESP_OK;
    }
    if (ret != ESP_OK) {
        return ret;
    }
    const char *old_url = s_cloud_service == 0 ? config->base_url : s_cloud_service == 1 ? config->asr_url :
                          s_cloud_service == 2 ? config->search_url : config->fetch_url;
    const char *old_key = s_cloud_service == 0 ? config->api_key : s_cloud_service == 1 ? config->asr_api_key :
                          s_cloud_service == 2 ? config->search_api_key : config->fetch_api_key;
    if (s_cloud_service != 0) {
        if (!old_url[0]) {
            old_url = config->base_url;
        }
        if (!old_key[0]) {
            old_key = config->api_key;
        }
    }
    const char *url = lv_textarea_get_text(s_cloud_url);
    const char *key = lv_textarea_get_text(s_cloud_key);
    if (!*key && strcmp(old_url, url) != 0) {
        lv_label_set_text(s_cloud_status, "更换服务地址后，请重新输入 API Key");
        return ESP_ERR_INVALID_ARG;
    }
    if (!*key) {
        key = old_key;
    }
    if (s_cloud_service == 0) {
        snprintf(config->base_url, sizeof(config->base_url), "%s", url);
        snprintf(config->api_key, sizeof(config->api_key), "%s", key);
        snprintf(config->model, sizeof(config->model), "%s", lv_textarea_get_text(s_cloud_model));
        const char *context_text = lv_textarea_get_text(s_cloud_context);
        char *end = NULL;
        long context_kib = strtol(context_text, &end, 10);
        if (!context_text[0] || !end || *end || context_kib < 16 || context_kib > 256) {
            lv_label_set_text(s_cloud_status, "上下文长度请输入 16 至 256 KiB 的整数");
            return ESP_ERR_INVALID_ARG;
        }
        config->context_limit = (int)context_kib * 1024;
    } else if (s_cloud_service == 1) {
        snprintf(config->asr_url, sizeof(config->asr_url), "%s", url);
        snprintf(config->asr_api_key, sizeof(config->asr_api_key), "%s", key);
    } else if (s_cloud_service == 2) {
        snprintf(config->search_url, sizeof(config->search_url), "%s", url);
        snprintf(config->search_api_key, sizeof(config->search_api_key), "%s", key);
    } else {
        snprintf(config->fetch_url, sizeof(config->fetch_url), "%s", url);
        snprintf(config->fetch_api_key, sizeof(config->fetch_api_key), "%s", key);
    }
    return ESP_OK;
}

static void cloud_test_task(void *arg)
{
    (void)arg;
    esp_err_t ret = ESP_OK;
    if (cloud_config_has_wifi(&s_cloud_test_config)) {
        ret = board_wifi_connect(s_cloud_test_config.ssid, s_cloud_test_config.password);
    }
    if (ret == ESP_OK && s_cloud_test_service == 0) {
        char *answer = NULL;
        ret = cloud_chat(&s_cloud_test_config, "Reply with exactly CLOUD_TEST_OK", &answer);
        free(answer);
    } else if (ret == ESP_OK && s_cloud_test_service == 1) {
        uint8_t *wav = NULL;
        size_t wav_len = 0;
        char *transcript = NULL;
        ret = board_audio_record_wav(100, &wav, &wav_len);
        if (ret == ESP_OK) {
            ret = cloud_asr(&s_cloud_test_config, wav, wav_len, &transcript);
        }
        free(wav);
        free(transcript);
    } else if (ret == ESP_OK && s_cloud_test_service == 2) {
        char *result = NULL;
        ret = cloud_search(&s_cloud_test_config, "ESP32-P4", &result);
        free(result);
    } else if (ret == ESP_OK) {
        char *result = NULL;
        ret = cloud_fetch(&s_cloud_test_config, "https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/index.html", &result);
        free(result);
    }
    snprintf(s_cloud_test_message, sizeof(s_cloud_test_message), "%s",
             ret == ESP_OK ? "连接正常" : cloud_last_error());
    s_cloud_test_result = ret;
    s_cloud_test_state = ret == ESP_OK ? 2 : -1;
    cloud_config_clear(&s_cloud_test_config);
    vTaskDelete(NULL);
}

static esp_err_t cloud_test_start(void)
{
    if (s_cloud_test_task_handle && eTaskGetState(s_cloud_test_task_handle) != eDeleted) {
        return ESP_ERR_INVALID_STATE;
    }
    s_cloud_test_task_handle = NULL;
    s_cloud_test_service = s_cloud_service;
    esp_err_t ret = cloud_collect_config(&s_cloud_test_config);
    if (ret != ESP_OK) {
        return ret;
    }
    s_cloud_test_state = 1;
    s_cloud_test_task_handle = xTaskCreateStaticPinnedToCore(cloud_test_task, "cloud_test", APP_TASK_STACK_BYTES,
                                                             NULL, 4, s_cloud_test_task_stack, &s_cloud_test_task_tcb, 0);
    if (!s_cloud_test_task_handle) {
        cloud_config_clear(&s_cloud_test_config);
        s_cloud_test_state = -1;
        return ESP_ERR_NO_MEM;
    }
    lv_obj_add_state(s_cloud_test_button, LV_STATE_DISABLED);
    lv_label_set_text(s_cloud_status, "正在测试当前服务…");
    return ESP_OK;
}

static void open_cloud(void)
{
    if (!s_cloud_page) {
        s_cloud_page = app_page("云服务", false, ACTION_NAV_SYSTEM);
        static const char *names[] = {"模型", "语音", "搜索", "抓取"};
        static const int x[] = {16, 130, 244, 358};
        for (int i = 0; i < 4; ++i) {
            s_cloud_tabs[i] = app_button(s_cloud_page, names[i], x[i], 112, ACTION_CLOUD_TAB_BASE + i);
            ui_obj_set_size(s_cloud_tabs[i], 106, 48);
        }
        s_cloud_url_label = app_label(s_cloud_page, "服务地址", 16, 172);
        s_cloud_url = lv_textarea_create(s_cloud_page);
        ui_obj_set_size(s_cloud_url, 448, 72);
        ui_obj_set_pos(s_cloud_url, 16, 204);
        lv_textarea_set_one_line(s_cloud_url, true);
        lv_textarea_set_max_length(s_cloud_url, 159);
        lv_obj_add_event_cb(s_cloud_url, cloud_input_event, LV_EVENT_CLICKED, NULL);
        s_cloud_model_label = app_label(s_cloud_page, "模型", 16, 288);
        s_cloud_model = lv_textarea_create(s_cloud_page);
        ui_obj_set_size(s_cloud_model, 280, 56);
        ui_obj_set_pos(s_cloud_model, 16, 320);
        lv_textarea_set_one_line(s_cloud_model, true);
        lv_textarea_set_max_length(s_cloud_model, 63);
        lv_obj_add_event_cb(s_cloud_model, cloud_input_event, LV_EVENT_CLICKED, NULL);
        s_cloud_context_label = app_label(s_cloud_page, "上下文 / KiB", 312, 288);
        s_cloud_context = lv_textarea_create(s_cloud_page);
        ui_obj_set_size(s_cloud_context, 152, 56);
        ui_obj_set_pos(s_cloud_context, 312, 320);
        lv_textarea_set_one_line(s_cloud_context, true);
        lv_textarea_set_max_length(s_cloud_context, 3);
        lv_obj_add_event_cb(s_cloud_context, cloud_input_event, LV_EVENT_CLICKED, NULL);
        s_cloud_key = lv_textarea_create(s_cloud_page);
        ui_obj_set_size(s_cloud_key, 448, 64);
        ui_obj_set_pos(s_cloud_key, 16, 388);
        lv_textarea_set_one_line(s_cloud_key, true);
        lv_textarea_set_max_length(s_cloud_key, 191);
        lv_textarea_set_password_mode(s_cloud_key, true);
        lv_obj_add_event_cb(s_cloud_key, cloud_input_event, LV_EVENT_CLICKED, NULL);
        s_cloud_test_button = app_button(s_cloud_page, "测试连接", 16, 472, ACTION_CLOUD_TEST);
        ui_obj_set_size(s_cloud_test_button, 220, 48);
        s_cloud_save_button = app_button(s_cloud_page, "保存", 244, 472, ACTION_CLOUD_SAVE);
        ui_obj_set_size(s_cloud_save_button, 220, 48);
        s_cloud_status = app_label(s_cloud_page, "更换地址后，请重新确认凭据。测试仅验证当前服务。", 16, 532);
        ui_obj_set_size(s_cloud_status, 448, 48);
        lv_label_set_long_mode(s_cloud_status, LV_LABEL_LONG_WRAP);
        app_keyboard_configure(s_cloud_page, s_cloud_url, 0, 500, 300, true);
    }
    if (s_cloud_test_state == 1) {
        lv_obj_add_state(s_cloud_test_button, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_cloud_test_button, LV_STATE_DISABLED);
    }
    cloud_select_service(s_cloud_service);
    app_screen_load(s_cloud_page);
}

static void open_hardware(void)
{
    ESP_LOGI(TAG, "Hardware page open, internal free=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (!s_hardware_page) {
        s_hardware_page = app_page("硬件状态", false, ACTION_NAV_SYSTEM);
        app_label(s_hardware_page, "当前运行实例 / 只读", 16, 112);
        s_hardware_status = app_label(s_hardware_page, "", 16, 144);
        ui_obj_set_size(s_hardware_status, 448, 116);
        lv_label_set_long_mode(s_hardware_status, LV_LABEL_LONG_WRAP);
        s_hardware_resources = app_label(s_hardware_page, "", 16, 272);
        ui_obj_set_size(s_hardware_resources, 448, 72);
        lv_label_set_long_mode(s_hardware_resources, LV_LABEL_LONG_WRAP);
        app_label(s_hardware_page, "系统保留", 16, 356);
        app_label(s_hardware_page, "显示、触摸、麦克风、SD、C6、I2C", 16, 396);
        app_label(s_hardware_page, "未验收外部执行器，请勿直接驱动负载", 16, 468);
        s_hardware_link = app_button(s_hardware_page, "", 16, 540, ACTION_PROJECT_SETTINGS_FROM_HARDWARE);
        ui_obj_set_size(s_hardware_link, 448, 72);
        app_label(s_hardware_page, "运行中才可前往对应工程设置", 16, 624);
    }
    ESP_LOGI(TAG, "Hardware page created");
    bool running = controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE;
    if (running) {
        lv_label_set_text_fmt(s_hardware_status, "正在运行 · %s\nmain.py · 用户程序\n实际接口占用由运行实例持有",
                              controller_runtime_workspace());
        char resources[512];
        controller_runtime_resource_status(resources, sizeof(resources));
        lv_label_set_text(s_hardware_resources, resources);
        lv_label_set_text_fmt(lv_obj_get_child(s_hardware_link, 0), "前往「%s」工程设置",
                              controller_runtime_workspace());
        lv_obj_remove_flag(s_hardware_link, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(s_hardware_status, "没有运行中的程序\n无工程占用\n已清除上一实例的资源信息");
        lv_label_set_text(s_hardware_resources, "用户外设全部空闲\n系统资源保持占用\n扩展引脚未配置");
        lv_obj_add_flag(s_hardware_link, LV_OBJ_FLAG_HIDDEN);
    }
    ESP_LOGI(TAG, "Hardware page status refreshed");
    app_screen_load(s_hardware_page);
    ESP_LOGI(TAG, "Hardware page loaded");
}

static void open_wifi(void);

static void wifi_task(void *arg)
{
    (void)arg;
    if (s_wifi_job_state == 1) {
        s_wifi_job_result = board_wifi_scan_list(s_wifi_scan_buffer, sizeof(s_wifi_scan_buffer));
        s_wifi_job_state = s_wifi_job_result == ESP_OK ? 2 : -1;
    } else {
        cloud_config_t config;
        esp_err_t ret = cloud_config_load(&config);
        if (ret == ESP_OK && cloud_config_has_wifi(&config)) {
            ret = board_wifi_connect(config.ssid, config.password);
        } else if (ret == ESP_OK) {
            ret = ESP_ERR_NOT_FOUND;
        }
        cloud_config_clear(&config);
        s_wifi_job_result = ret;
        s_wifi_job_state = ret == ESP_OK ? 4 : -1;
    }
    vTaskDelete(NULL);
}

static esp_err_t wifi_job_start(int state)
{
    if (s_wifi_task_handle && eTaskGetState(s_wifi_task_handle) != eDeleted) {
        return ESP_ERR_INVALID_STATE;
    }
    s_wifi_task_handle = NULL;
    s_wifi_job_state = state;
    s_wifi_job_result = ESP_OK;
    s_wifi_task_handle = xTaskCreateStaticPinnedToCore(wifi_task, "wifi", APP_TASK_STACK_BYTES, NULL, 4,
                                                       s_wifi_task_stack, &s_wifi_task_tcb, 0);
    return s_wifi_task_handle ? ESP_OK : ESP_ERR_NO_MEM;
}

static void wifi_refresh_list(void)
{
    if (!s_wifi_list) {
        return;
    }
    lv_obj_clean(s_wifi_list);
    s_wifi_name_count = 0;
    char *cursor = s_wifi_scan_buffer;
    while (*cursor && s_wifi_name_count < WIFI_ROW_LIMIT) {
        char *end = strchr(cursor, '\n');
        size_t len = end ? (size_t)(end - cursor) : strlen(cursor);
        if (len) {
            snprintf(s_wifi_names[s_wifi_name_count], sizeof(s_wifi_names[0]), "%.*s", (int)len, cursor);
            app_row(s_wifi_list, s_wifi_names[s_wifi_name_count], "点击配置并连接",
                    s_wifi_name_count * 84, ACTION_WIFI_ROW_BASE + s_wifi_name_count);
            ++s_wifi_name_count;
        }
        if (!end) {
            break;
        }
        cursor = end + 1;
    }
    if (!s_wifi_name_count) {
        app_label(s_wifi_list, "没有找到网络，点击重新扫描", 16, 12);
    }
    ESP_LOGI(TAG, "WiFi UI rows=%d", s_wifi_name_count);
}

static void open_wifi_credentials(const char *ssid)
{
    snprintf(s_wifi_selected, sizeof(s_wifi_selected), "%s", ssid);
    s_wifi_forget_confirm = false;
    if (!s_wifi_credentials_page) {
        s_wifi_credentials_page = app_page("连接网络", false, ACTION_OPEN_WIFI);
        s_wifi_credentials_status = app_label(s_wifi_credentials_page, "", 16, 112);
        ui_obj_set_size(s_wifi_credentials_status, 448, 48);
        lv_label_set_long_mode(s_wifi_credentials_status, LV_LABEL_LONG_WRAP);
        s_wifi_password = lv_textarea_create(s_wifi_credentials_page);
        ui_obj_set_size(s_wifi_password, 448, 88);
        ui_obj_set_pos(s_wifi_password, 16, 172);
        lv_textarea_set_one_line(s_wifi_password, true);
        lv_textarea_set_max_length(s_wifi_password, 95);
        lv_textarea_set_password_mode(s_wifi_password, true);
        lv_textarea_set_placeholder_text(s_wifi_password, "Wi-Fi 密码，开放网络可留空");
        ui_obj_set_size(app_button(s_wifi_credentials_page, "保存并连接", 16, 280, ACTION_WIFI_SAVE), 448, 48);
        s_wifi_forget_button = app_button(s_wifi_credentials_page, "忘记网络", 16, 340, ACTION_WIFI_FORGET);
        ui_obj_set_size(s_wifi_forget_button, 448, 48);
        app_keyboard_configure(s_wifi_credentials_page, s_wifi_password, 0, 500, 300, false);
    }
    cloud_config_t config;
    cloud_config_load(&config);
    lv_label_set_text_fmt(s_wifi_credentials_status, "%s\n密码仅保存在本机 SD 卡", s_wifi_selected);
    lv_textarea_set_text(s_wifi_password, !strcmp(config.ssid, s_wifi_selected) ? config.password : "");
    cloud_config_clear(&config);
    app_screen_load(s_wifi_credentials_page);
}

static void open_wifi(void)
{
    if (!s_wifi_page) {
        s_wifi_page = app_page("无线网络", false, ACTION_NAV_SYSTEM);
        s_wifi_status = app_label(s_wifi_page, "", 16, 112);
        s_wifi_detail = app_label(s_wifi_page, "", 16, 156);
        lv_obj_set_width(s_wifi_detail, 448);
        lv_label_set_long_mode(s_wifi_detail, LV_LABEL_LONG_WRAP);
        ui_obj_set_size(app_button(s_wifi_page, "重新扫描", 16, 220, ACTION_WIFI_SCAN), 220, 48);
        ui_obj_set_size(app_button(s_wifi_page, "离线使用", 244, 220, ACTION_NAV_SYSTEM), 220, 48);
        s_wifi_list = lv_obj_create(s_wifi_page);
        ui_obj_set_size(s_wifi_list, 480, 240);
        ui_obj_set_pos(s_wifi_list, 0, 280);
        lv_obj_set_style_bg_color(s_wifi_list, lv_color_hex(0x0d161f), 0);
        lv_obj_set_style_border_width(s_wifi_list, 0, 0);
        lv_obj_set_style_radius(s_wifi_list, 0, 0);
        lv_obj_set_style_pad_all(s_wifi_list, 0, 0);
        lv_obj_set_scroll_dir(s_wifi_list, LV_DIR_VER);
        ui_obj_set_size(app_button(s_wifi_page, "重试连接", 16, 528, ACTION_WIFI_CONNECT), 220, 48);
        ui_obj_set_size(app_button(s_wifi_page, "忘记网络", 244, 528, ACTION_WIFI_FORGET), 220, 48);
    }
    cloud_config_t config;
    cloud_config_load(&config);
    lv_label_set_text(s_wifi_status, board_wifi_connected() ? "已连接 · 网络可用" : "当前离线，仍可编辑和运行本地工程");
    lv_label_set_text_fmt(s_wifi_detail, config.ssid[0] ? "已配置网络 · %s\n/sdcard/system/config/wifi.json" :
                          "尚未配置网络\n/sdcard/system/config/wifi.json", config.ssid);
    cloud_config_clear(&config);
    wifi_refresh_list();
    app_screen_load(s_wifi_page);
}

static void open_capabilities(void)
{
    if (!s_capabilities_page) {
        s_capabilities_page = app_page("解释器能力", false, ACTION_NAV_SYSTEM);
        app_label(s_capabilities_page, "MicroPython", 16, 112);
        s_capabilities_status = app_label(s_capabilities_page, "", 16, 156);
        app_label(s_capabilities_page, "用户堆 · 4 MiB", 16, 240);
        app_label(s_capabilities_page, "可用模块以板级清单为准", 16, 316);
        app_label(s_capabilities_page, "禁止接管系统外设或访问底层存储", 16, 356);
        ui_obj_set_size(app_button(s_capabilities_page, "重置解释器", 16, 424, ACTION_RESET_RUNTIME), 448, 48);
    }
    controller_runtime_state_t state = controller_runtime_get_state();
    lv_label_set_text(s_capabilities_status, state == CONTROLLER_RUNTIME_IDLE ? "已就绪 · 当前空闲" : "已就绪 · 用户程序运行中");
    app_screen_load(s_capabilities_page);
}

static void open_program_ai(void)
{
    if (!s_program_ai_page) {
        s_program_ai_page = app_page("程序调用 AI", false, ACTION_PROJECT_SETTINGS);
        s_program_ai_status = app_label(s_program_ai_page, "", 16, 112);
        lv_obj_set_width(s_program_ai_status, 448);
        lv_label_set_long_mode(s_program_ai_status, LV_LABEL_LONG_WRAP);
        app_label(s_program_ai_page, "调用会将程序文本发送到模型服务，可能产生费用", 16, 260);
        app_label(s_program_ai_page, "当前版本通过 SD 卡配置授权与调用上限", 16, 340);
    }
    cloud_config_t config;
    cloud_config_load(&config);
    lv_label_set_text_fmt(s_program_ai_status, "%s · %s\n每次运行上限 · %d 次",
                          workspace_name(), config.allow_program_ai ? "已授权" : "已关闭",
                          config.max_program_ai_calls);
    cloud_config_clear(&config);
    app_screen_load(s_program_ai_page);
}

static void open_app_info(void)
{
    if (!s_app_info_page) {
        s_app_info_page = app_page("应用信息", false, ACTION_PROJECT_SETTINGS);
        app_label(s_app_info_page, "默认入口 · main.py", 16, 144);
        app_label(s_app_info_page, "本地 MicroPython 工程", 16, 196);
        app_label(s_app_info_page, "源码与资源均保存在所属工程目录", 16, 248);
    }
    app_page_set_title(s_app_info_page, "应用信息");
    app_screen_load(s_app_info_page);
}

static void snapshot_task(void *arg)
{
    (void)arg;
    s_snapshot_job_result = s_snapshot_job_create ? workspace_snapshot_create(s_snapshot_target) :
                            workspace_snapshot_restore(s_snapshot_target);
    s_snapshot_job_state = s_snapshot_job_result == ESP_OK ? 2 : -1;
    vTaskDelete(NULL);
}

static esp_err_t snapshot_start(bool create)
{
    if (s_snapshot_job_state == 1) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_snapshot_task_handle) {
        if (eTaskGetState(s_snapshot_task_handle) != eDeleted) {
            return ESP_ERR_INVALID_STATE;
        }
        s_snapshot_task_handle = NULL;
    }
    if (!create && controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    if (create) {
        snprintf(s_snapshot_target, sizeof(s_snapshot_target), "manual");
    }
    s_snapshot_job_create = create;
    s_snapshot_job_result = ESP_OK;
    s_snapshot_job_state = 1;
    s_snapshot_task_handle = xTaskCreateStaticPinnedToCore(snapshot_task, "snapshot", APP_TASK_STACK_BYTES,
                                                           NULL, 4, s_snapshot_task_stack, &s_snapshot_task_tcb, 0);
    if (!s_snapshot_task_handle) {
        s_snapshot_job_state = -1;
        s_snapshot_job_result = ESP_ERR_NO_MEM;
        return ESP_ERR_NO_MEM;
    }
    if (s_snapshot_status) {
        lv_label_set_text(s_snapshot_status, create ? "正在创建快照" : "正在恢复快照，请稍候");
    }
    return ESP_OK;
}

static void open_snapshot_confirm(const char *name)
{
    snprintf(s_snapshot_target, sizeof(s_snapshot_target), "%s", name);
    if (!s_snapshot_confirm_page) {
        s_snapshot_confirm_page = app_page("确认恢复", false, ACTION_PROJECT_SNAPSHOTS);
        s_snapshot_confirm_label = app_label(s_snapshot_confirm_page, "", 16, 112);
        ui_obj_set_size(s_snapshot_confirm_label, 448, 144);
        lv_label_set_long_mode(s_snapshot_confirm_label, LV_LABEL_LONG_WRAP);
        app_label(s_snapshot_confirm_page, "源码回退无法撤销已发生的物理动作", 16, 280);
        ui_obj_set_size(app_button(s_snapshot_confirm_page, "取消", 16, 340, ACTION_PROJECT_SNAPSHOTS), 220, 48);
        s_snapshot_confirm_button = app_button(s_snapshot_confirm_page, "确认恢复", 244, 340, ACTION_SNAPSHOT_CONFIRM);
        ui_obj_set_size(s_snapshot_confirm_button, 220, 48);
        app_label(s_snapshot_confirm_page, "运行中的程序需先停止，采集数据会保留", 16, 412);
    }
    lv_label_set_text_fmt(s_snapshot_confirm_label, "%s / %s\n恢复该快照中的源码与工程文件？", workspace_name(), name);
    app_screen_load(s_snapshot_confirm_page);
}

static void open_snapshots(void)
{
    if (!s_snapshot_page) {
        s_snapshot_page = app_page("快照", false, ACTION_OPEN_PROJECT_HOME);
        app_label(s_snapshot_page, "源码可回退，采集数据保留", 16, 112);
        ui_obj_set_size(app_button(s_snapshot_page, "创建快照", 16, 144, 4), 448, 48);
        app_row(s_snapshot_page, "稳定版", "baseline · 点击查看恢复确认", 204, ACTION_SNAPSHOT_RESTORE_BASELINE);
        app_row(s_snapshot_page, "Agent 修改前", "agent-auto · 点击查看恢复确认", 288, ACTION_SNAPSHOT_RESTORE_AGENT);
        app_label(s_snapshot_page, "恢复不会撤销已发生的物理动作", 16, 384);
        s_snapshot_status = app_label(s_snapshot_page, "", 16, 432);
        ui_obj_set_size(s_snapshot_status, 448, 48);
        lv_label_set_long_mode(s_snapshot_status, LV_LABEL_LONG_WRAP);
    }
    app_screen_load(s_snapshot_page);
}

static void open_system(void)
{
    if (!s_system_page) {
        s_system_page = app_page("系统", true, false);
        s_hardware_entry = app_row(s_system_page, "硬件状态", "只读 · 跟随当前运行实例", 112, ACTION_OPEN_HARDWARE);
        app_row(s_system_page, "无线网络", "连接状态与已保存网络", 196, ACTION_OPEN_WIFI);
        app_row(s_system_page, "云服务", "模型、语音、搜索、抓取", 280, ACTION_OPEN_CLOUD);
        app_row(s_system_page, "SD 卡与维护", "挂载状态、资源与格式化", 364, ACTION_OPEN_SD);
        app_row(s_system_page, "解释器能力", "模块限制、内存与重置", 448, ACTION_OPEN_CAPABILITIES);
    }
    app_screen_load(s_system_page);
}

static void app_action(lv_event_t *event);

static char *edit_strdup(const char *text)
{
    size_t size = strlen(text) + 1;
    char *copy = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (copy) {
        memcpy(copy, text, size);
    }
    return copy;
}

static lv_obj_t *editor_text(void)
{
    return lv_keyboard_get_textarea(s_editor_keyboard);
}

static void editor_record(const char *current)
{
    if (s_edit_applying) {
        return;
    }
    if (s_edit_last && strcmp(s_edit_last, current)) {
        free(s_edit_undo);
        s_edit_undo = s_edit_last;
        s_edit_last = edit_strdup(current);
        free(s_edit_redo);
        s_edit_redo = NULL;
    } else if (!s_edit_last) {
        s_edit_last = edit_strdup(current);
    }
}

static void editor_show_status(const char *text, bool error)
{
    if (s_editor_status) {
        lv_label_set_text(s_editor_status, text);
        lv_obj_set_style_text_color(s_editor_status, lv_color_hex(error ? 0xff8080 : 0x9fe8c1), 0);
    }
}

static void editor_mark_dirty(void)
{
    s_editor_dirty = true;
    s_editor_back_confirm = false;
    char title[144];
    snprintf(title, sizeof(title), "%s · 已修改", s_editor_path);
    app_page_set_title(s_editor, title);
    editor_show_status("有未保存修改", false);
}

static void editor_changed(lv_event_t *event)
{
    editor_record(lv_textarea_get_text(lv_event_get_target(event)));
    if (!s_edit_applying) {
        editor_mark_dirty();
    }
}

static void editor_set(const char *text)
{
    editor_record(lv_textarea_get_text(editor_text()));
    s_edit_applying = true;
    uint32_t limit = lv_textarea_get_max_length(editor_text());
    lv_textarea_set_max_length(editor_text(), 0);
    lv_textarea_set_text(editor_text(), text);
    lv_textarea_set_max_length(editor_text(), limit);
    s_edit_applying = false;
    free(s_edit_last);
    s_edit_last = edit_strdup(text);
}

static size_t editor_byte_offset(const char *text, uint32_t characters)
{
    return lv_text_encoded_get_byte_id(text, characters);
}

static char *editor_selection(void)
{
    if (s_select_anchor < 0) {
        return NULL;
    }
    uint32_t current = lv_textarea_get_cursor_pos(editor_text());
    uint32_t start = s_select_anchor < (int)current ? (uint32_t)s_select_anchor : current;
    uint32_t end = s_select_anchor < (int)current ? current : (uint32_t)s_select_anchor;
    if (start == end) {
        return NULL;
    }
    const char *text = lv_textarea_get_text(editor_text());
    size_t first = editor_byte_offset(text, start);
    size_t last = editor_byte_offset(text, end);
    char *selection = heap_caps_malloc(last - first + 1, MALLOC_CAP_SPIRAM);
    if (selection) {
        memcpy(selection, text + first, last - first);
        selection[last - first] = '\0';
    }
    return selection;
}

static void editor_undo(void)
{
    if (!s_edit_undo) {
        return;
    }
    char *current = edit_strdup(lv_textarea_get_text(editor_text()));
    char *target = s_edit_undo;
    s_edit_undo = NULL;
    editor_set(target);
    free(s_edit_undo);
    s_edit_undo = NULL;
    free(s_edit_redo);
    s_edit_redo = current;
    free(target);
    editor_mark_dirty();
}

static void editor_redo(void)
{
    if (!s_edit_redo) {
        return;
    }
    char *target = s_edit_redo;
    s_edit_redo = NULL;
    editor_set(target);
    free(target);
    editor_mark_dirty();
}

static void editor_cleanup(void)
{
    free(s_edit_undo);
    free(s_edit_redo);
    free(s_edit_last);
    s_edit_undo = NULL;
    s_edit_redo = NULL;
    s_edit_last = NULL;
    s_editor_status = NULL;
    s_editor_keyboard = NULL;
    s_editor_dirty = false;
    s_editor_back_confirm = false;
    s_select_anchor = -1;
}

static void open_editor_tools(void)
{
    if (!s_editor_tools_page) {
        s_editor_tools_page = app_page("编辑工具", false, ACTION_EDITOR_SHOW);
        const char *labels[] = {"撤销", "重做", "复制", "剪切", "粘贴", "删除", "附加"};
        const uintptr_t actions[] = {50, 51, 52, 53, 54, 58, 59};
        for (int i = 0; i < 7; ++i) {
            ui_obj_set_size(app_button(s_editor_tools_page, labels[i], 16 + (i % 3) * 152,
                                       112 + (i / 3) * 60, actions[i]), 144, 48);
        }
        app_label(s_editor_tools_page, "编辑内容保留在原文件中，完成可返回继续编辑", 16, 316);
    }
    app_screen_load(s_editor_tools_page);
}

static esp_err_t open_editor(const char *path)
{
    ESP_LOGI(TAG, "Editor open %s, internal=%u block=%u", path,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    char *source = workspace_read_relative(path);
    uint64_t revision;
    if (!source || workspace_revision(path, &revision) != ESP_OK) {
        free(source);
        return ESP_ERR_NOT_FOUND;
    }
    if (s_editor) {
        lv_obj_delete(s_editor);
        s_editor = NULL;
    }
    editor_cleanup();
    snprintf(s_editor_path, sizeof(s_editor_path), "%s", path);
    s_editor_revision = revision;
    ESP_LOGI(TAG, "Editor source loaded");
    s_editor = app_page(path, false, 9);
    if (!s_editor) {
        free(source);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Editor page created");
    lv_obj_t *search = app_button(s_editor, "搜索", 16, 112, 0);
    lv_obj_t *save_as = app_button(s_editor, "另存", 168, 112, 0);
    ui_obj_set_size(search, 144, 48);
    ui_obj_set_size(save_as, 144, 48);
    lv_obj_add_state(search, LV_STATE_DISABLED);
    lv_obj_add_state(save_as, LV_STATE_DISABLED);
    ui_obj_set_size(app_button(s_editor, "保存", 320, 112, 8), 144, 48);
    s_editor_status = app_label(s_editor, "", 16, 172);
    ui_obj_set_size(s_editor_status, 448, 20);
    ESP_LOGI(TAG, "Editor toolbar created");
    lv_obj_t *text = lv_textarea_create(s_editor);
    ui_obj_set_size(text, 448, 216);
    ui_obj_set_pos(text, 16, 204);
    lv_textarea_set_max_length(text, 64 * 1024);
    lv_obj_add_event_cb(text, editor_changed, LV_EVENT_VALUE_CHANGED, NULL);
    ui_obj_set_size(app_button(s_editor, "键盘", 16, 432, ACTION_EDITOR_TOGGLE_KEYBOARD), 144, 48);
    ui_obj_set_size(app_button(s_editor, "选择文本", 168, 432, 55), 144, 48);
    ui_obj_set_size(app_button(s_editor, "编辑工具", 320, 432, ACTION_EDITOR_TOOLS), 144, 48);
    ui_obj_set_size(app_button(s_editor, "附加选区", 16, 492, 59), 220, 48);
    ui_obj_set_size(app_button(s_editor, "左移", 244, 492, 56), 106, 48);
    ui_obj_set_size(app_button(s_editor, "右移", 358, 492, 57), 106, 48);
    ESP_LOGI(TAG, "Editor text created");
    app_keyboard_configure(s_editor, text, 0, 540, 260, false);
    ESP_LOGI(TAG, "Editor keyboard created");
    editor_set(source);
    ESP_LOGI(TAG, "Editor text assigned");
    free(source);
    s_editor_dirty = false;
    s_editor_back_confirm = false;
    editor_show_status("文件已加载 · 保存后重新运行生效", false);
    app_screen_load(s_editor);
    return ESP_OK;
}

static void app_action(lv_event_t *event)
{
    uintptr_t action = (uintptr_t)lv_event_get_user_data(event);
    esp_err_t ret = ESP_OK;
    if (action != 29 && !(action == ACTION_PROJECT_FORM_SUBMIT && s_project_form_action == ACTION_PROJECT_DELETE)) {
        s_project_delete_confirm = false;
    }
    if (action != 46) {
        s_session_delete_confirm = false;
    }
    bool form_changes_project = action == ACTION_PROJECT_FORM_SUBMIT &&
                                (s_project_form_action == ACTION_PROJECT_NEW ||
                                 s_project_form_action == ACTION_PROJECT_IMPORT ||
                                 s_project_form_action == ACTION_PROJECT_COPY ||
                                 s_project_form_action == ACTION_PROJECT_RENAME ||
                                 s_project_form_action == ACTION_PROJECT_DELETE);
    if ((action >= 25 && action <= 31) || form_changes_project) {
        if (agent_state() == 1 || agent_state() == 4) {
            app_log("Cancel the Agent before changing projects");
            return;
        }
    }
    if (action >= ACTION_PROJECT_ROW_BASE && action < ACTION_PROJECT_ROW_BASE + s_project_name_count) {
        ret = workspace_browse(s_project_names[action - ACTION_PROJECT_ROW_BASE]);
        if (ret == ESP_OK) {
            open_project_home();
        } else {
            app_log(esp_err_to_name(ret));
        }
        return;
    }
    if (action >= ACTION_LAUNCH_ROW_BASE && action < ACTION_LAUNCH_ROW_BASE + s_project_name_count) {
        const char *name = s_project_names[action - ACTION_LAUNCH_ROW_BASE];
        ret = workspace_activate(name);
        if (ret == ESP_OK) {
            snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", name);
            app_screen_load(s_home);
        } else {
            app_log(esp_err_to_name(ret));
        }
        return;
    }
    if (action >= ACTION_CLOUD_TAB_BASE && action < ACTION_CLOUD_TAB_BASE + 4) {
        cloud_select_service(action - ACTION_CLOUD_TAB_BASE);
        return;
    }
    if (action >= ACTION_WIFI_ROW_BASE && action < ACTION_WIFI_ROW_BASE + s_wifi_name_count) {
        open_wifi_credentials(s_wifi_names[action - ACTION_WIFI_ROW_BASE]);
        return;
    }
    size_t resource_count;
    const board_pin_resource_t *resource_list = board_pin_resources(&resource_count);
    if (action >= ACTION_RESOURCE_TOGGLE_BASE && action < ACTION_RESOURCE_TOGGLE_BASE + resource_count) {
        int pin = resource_list[action - ACTION_RESOURCE_TOGGLE_BASE].pin;
        int access = 0;
        bool revoked = false;
        const char *owner = NULL;
        ret = controller_authorization_pin_state(pin, &access, &revoked, &owner);
        if (ret == ESP_OK) {
            ret = access ? controller_authorization_revoke(pin) : controller_authorization_grant(pin);
        }
        if (ret != ESP_OK) {
            app_log(esp_err_to_name(ret));
        }
        refresh_resources();
        return;
    }
    if (action >= ACTION_FILE_ROW_BASE && action < ACTION_FILE_ROW_BASE + s_file_name_count) {
        const char *path = s_file_names[action - ACTION_FILE_ROW_BASE];
        if (path[strlen(path) - 1] != '/') {
            ret = open_editor(path);
            if (ret != ESP_OK) {
                app_log(esp_err_to_name(ret));
            }
        }
        return;
    }
    if (action >= ACTION_SESSION_ROW_BASE && action < ACTION_SESSION_ROW_BASE + s_session_name_count) {
        snprintf(s_session_selected, sizeof(s_session_selected), "%s", s_session_names[action - ACTION_SESSION_ROW_BASE]);
        session_set_rename(false);
        refresh_sessions();
        return;
    }
    if (action >= ACTION_PROJECT_SESSION_ROW_BASE &&
        action < ACTION_PROJECT_SESSION_ROW_BASE + s_project_home_session_name_count) {
        ret = agent_switch_session(s_project_home_session_names[action - ACTION_PROJECT_SESSION_ROW_BASE]);
        if (ret == ESP_OK) {
            open_chat();
        } else {
            app_log(esp_err_to_name(ret));
        }
        return;
    }
    switch (action) {
        case ACTION_EDITOR_SHOW:
            if (s_editor) {
                app_screen_load(s_editor);
            } else {
                open_files();
            }
            break;
        case ACTION_EDITOR_TOOLS:
            open_editor_tools();
            break;
        case ACTION_EDITOR_TOGGLE_KEYBOARD:
            if (s_editor_keyboard) {
                app_keyboard_set_hidden(s_editor, !lv_obj_has_flag(s_editor_keyboard, LV_OBJ_FLAG_HIDDEN));
            }
            break;
        case ACTION_COMPOSER_BACK:
            draft_save_current();
            if (s_composer_new) {
                open_project_home();
            } else {
                open_chat();
            }
            break;
        case ACTION_PROJECT_NEW:
        case ACTION_PROJECT_IMPORT:
        case ACTION_PROJECT_COPY:
        case ACTION_PROJECT_RENAME:
        case ACTION_PROJECT_DELETE:
            open_project_form(action);
            break;
        case ACTION_PROJECT_FORM_CANCEL:
            if (s_project_form_back == ACTION_PROJECT_SETTINGS) {
                open_project_settings(s_project_settings_from_hardware);
            } else {
                open_projects();
            }
            break;
        case ACTION_PROJECT_FORM_SUBMIT: {
            const char *name = lv_textarea_get_text(s_project_name);
            if (!name[0]) {
                ret = ESP_ERR_INVALID_ARG;
                break;
            }
            if (s_project_form_action == ACTION_PROJECT_DELETE && !s_project_delete_confirm) {
                s_project_delete_confirm = true;
                lv_label_set_text(s_project_form_status, "再次点击确认将永久删除该工程");
                break;
            }
            switch (s_project_form_action) {
                case ACTION_PROJECT_NEW:
                    ret = workspace_create(name);
                    break;
                case ACTION_PROJECT_IMPORT:
                    ret = workspace_import(name);
                    break;
                case ACTION_PROJECT_COPY:
                    ret = workspace_copy(name);
                    break;
                case ACTION_PROJECT_RENAME:
                    ret = workspace_rename(name);
                    break;
                case ACTION_PROJECT_DELETE:
                    ret = workspace_delete(name);
                    s_project_delete_confirm = false;
                    break;
                default:
                    ret = ESP_ERR_INVALID_ARG;
                    break;
            }
            if (ret == ESP_OK) {
                app_log("Project operation completed");
                if (s_project_form_back == ACTION_PROJECT_SETTINGS) {
                    open_project_settings(s_project_settings_from_hardware);
                } else {
                    open_projects();
                }
            } else {
                lv_label_set_text_fmt(s_project_form_status, "操作失败：%s", esp_err_to_name(ret));
                lv_obj_set_style_text_color(s_project_form_status, lv_color_hex(0xffb8ba), 0);
            }
            break;
        }
        case ACTION_OPEN_COMPOSER:
            open_composer(false);
            break;
        case ACTION_TOGGLE_KEYBOARD:
            if (s_composer_keyboard) {
                app_keyboard_set_hidden(s_composer, !lv_obj_has_flag(s_composer_keyboard, LV_OBJ_FLAG_HIDDEN));
            }
            break;
        case ACTION_CLEAR_DRAFT:
            if (s_chat_input) {
                lv_textarea_set_text(s_chat_input, "");
            }
            free(s_chat_attachment);
            s_chat_attachment = NULL;
            draft_save_current();
            break;
        case ACTION_MODE: {
            static const char *names[] = {"对话", "开发", "调试"};
            int mode = (agent_mode() + 1) % 3;
            ret = agent_set_mode(mode);
            if (ret == ESP_OK && s_mode_button) {
                lv_label_set_text(lv_obj_get_child(s_mode_button, 0), names[mode]);
            }
            break;
        }
        case ACTION_CONTEXT:
            chat_context_update();
            break;
        case ACTION_CURSOR_LEFT:
        case ACTION_CURSOR_RIGHT: {
            lv_obj_t *input = lv_screen_active() == s_sessions ? s_session_name : s_chat_input;
            if (input) {
                uint32_t pos = lv_textarea_get_cursor_pos(input);
                if (action == ACTION_CURSOR_LEFT && pos > 0) {
                    --pos;
                } else if (action == ACTION_CURSOR_RIGHT && pos < lv_text_get_encoded_length(lv_textarea_get_text(input))) {
                    ++pos;
                }
                lv_textarea_set_cursor_pos(input, pos);
            }
            break;
        }
        case ACTION_OPEN_ATTACHMENTS:
            open_attachments();
            break;
        case ACTION_OPEN_PANEL:
            ret = app_ui_panel_show();
            break;
        case ACTION_OPEN_OUTPUT:
            open_output();
            break;
        case ACTION_OPEN_SYSTEM:
            open_system();
            break;
        case ACTION_NAV_RUN:
            app_screen_load(s_home);
            break;
        case ACTION_NAV_PROJECTS:
            open_projects();
            break;
        case ACTION_NAV_SYSTEM:
            open_system();
            break;
        case ACTION_OPEN_INTERPRETER:
            open_interpreter();
            break;
        case ACTION_OPEN_REPL:
            open_repl();
            break;
        case ACTION_REPL_KEYBOARD:
            app_keyboard_set_hidden(s_repl_page, !lv_obj_has_flag(s_repl_keyboard, LV_OBJ_FLAG_HIDDEN));
            break;
        case ACTION_REPL_EXECUTE: {
            const char *source = lv_textarea_get_text(s_repl_input);
            if (!source[0]) {
                ret = ESP_ERR_INVALID_ARG;
                break;
            }
            ret = controller_runtime_submit(source);
            if (ret == ESP_OK) {
                lv_textarea_set_text(s_repl_input, "");
            }
            break;
        }
        case ACTION_OPEN_HARDWARE:
            open_hardware();
            break;
        case ACTION_OPEN_WIFI:
            open_wifi();
            break;
        case ACTION_OPEN_CAPABILITIES:
            open_capabilities();
            break;
        case ACTION_OPEN_SD:
            open_sd();
            break;
        case ACTION_SD_REPAIR:
            ret = resource_install_missing();
            lv_label_set_text(s_sd_status, ret == ESP_OK ? "检查完成，缺失资源已补齐，已有文件均保留" : "检查失败，请检查存储卡后重试");
            break;
        case ACTION_SD_SPACE: {
            uint64_t total = 0;
            uint64_t free = 0;
            ret = board_sdcard_info(&total, &free);
            if (ret == ESP_OK) {
                lv_label_set_text_fmt(s_sd_detail, "总容量 %llu MiB\n可用 %llu MiB\n工程位于 /sdcard/workspaces",
                                      (unsigned long long)(total / 1048576), (unsigned long long)(free / 1048576));
            } else {
                lv_label_set_text(s_sd_detail, "空间信息不可用，请重新检测存储卡");
            }
            break;
        }
        case ACTION_SD_FORMAT_START:
            open_sd_format(false);
            break;
        case ACTION_SD_FORMAT_FINAL:
            if (!s_sd_format_final) {
                open_sd_format(true);
                break;
            }
            if (controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
                ret = ESP_ERR_INVALID_STATE;
                break;
            }
            ret = board_sdcard_format();
            if (ret == ESP_OK) {
                ret = workspace_init();
            }
            open_sd();
            lv_label_set_text(s_sd_status, ret == ESP_OK ? "格式化完成，请重新部署所需资源" : "格式化失败，请检查存储卡");
            break;
        case ACTION_OPEN_CLOUD:
            open_cloud();
            break;
        case ACTION_CLOUD_SAVE: {
            cloud_config_t config;
            ret = cloud_collect_config(&config);
            if (ret == ESP_OK) {
                ret = cloud_config_save_profile(&config);
            }
            cloud_config_clear(&config);
            lv_label_set_text(s_cloud_status, ret == ESP_OK ? "配置已保存，可执行连接测试" : "保存失败，请检查输入和 SD 卡");
            break;
        }
        case ACTION_CLOUD_TEST:
            ret = cloud_test_start();
            break;
        case ACTION_OPEN_PROGRAM_AI:
            open_program_ai();
            break;
        case ACTION_OPEN_APP_INFO:
            open_app_info();
            break;
        case ACTION_WIFI_SCAN:
            ret = wifi_job_start(1);
            if (ret == ESP_OK) {
                lv_label_set_text(s_wifi_status, "正在扫描附近网络…");
            }
            break;
        case ACTION_WIFI_CONNECT:
            ret = wifi_job_start(3);
            if (ret == ESP_OK) {
                lv_label_set_text(s_wifi_status, "正在连接已保存网络…");
            }
            break;
        case ACTION_WIFI_SAVE:
            ret = cloud_config_save_wifi(s_wifi_selected, lv_textarea_get_text(s_wifi_password));
            if (ret == ESP_OK) {
                ret = wifi_job_start(3);
            }
            if (ret == ESP_OK) {
                lv_label_set_text(s_wifi_credentials_status, "配置已保存，正在连接…");
                app_keyboard_set_hidden(s_wifi_credentials_page, true);
            } else {
                lv_label_set_text(s_wifi_credentials_status, "保存失败，请检查 SD 卡后重试");
            }
            break;
        case ACTION_WIFI_FORGET:
            if (lv_screen_active() != s_wifi_credentials_page) {
                cloud_config_t config;
                if (cloud_config_load(&config) == ESP_OK && config.ssid[0]) {
                    open_wifi_credentials(config.ssid);
                }
                cloud_config_clear(&config);
                break;
            }
            if (!s_wifi_forget_confirm) {
                s_wifi_forget_confirm = true;
                lv_label_set_text(s_wifi_credentials_status, "再次点击将删除该网络及已保存密码");
                lv_label_set_text(lv_obj_get_child(s_wifi_forget_button, 0), "确认忘记");
            } else {
                s_wifi_forget_confirm = false;
                ret = cloud_config_save_wifi("", "");
                if (ret == ESP_OK) {
                    ret = board_wifi_disconnect();
                }
                open_wifi();
            }
            break;
        case ACTION_RESET_RUNTIME:
            ret = controller_runtime_request_reset();
            if (ret == ESP_OK && s_repl_history) {
                lv_textarea_set_text(s_repl_history, "");
            }
            break;
        case ACTION_OPEN_PROJECT_HOME:
            open_project_home();
            break;
        case ACTION_OPEN_SELECTED:
            ret = workspace_browse(s_launch_workspace);
            if (ret == ESP_OK) {
                open_project_home();
            }
            break;
        case ACTION_LAUNCH_SELECTOR:
            open_launch_selector();
            break;
        case ACTION_SORT_MODIFIED:
        case ACTION_SORT_CREATED:
        case ACTION_SORT_NAME:
            s_project_sort = action == ACTION_SORT_MODIFIED ? WORKSPACE_SORT_MODIFIED :
                             action == ACTION_SORT_CREATED ? WORKSPACE_SORT_CREATED : WORKSPACE_SORT_NAME;
            open_projects();
            break;
        case ACTION_PROJECT_SWITCH:
            if (!strcmp(workspace_name(), s_launch_workspace)) {
                project_home_update_actions();
                break;
            }
            if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE ||
                !strcmp(controller_runtime_workspace(), workspace_name())) {
                ret = workspace_activate(workspace_name());
                if (ret == ESP_OK) {
                    snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", workspace_name());
                    open_project_home();
                }
            } else {
                open_switch_confirm();
            }
            break;
        case ACTION_SWITCH_CONFIRM:
            if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE ||
                strcmp(controller_runtime_workspace(), s_switch_source)) {
                lv_label_set_text(s_switch_summary, "运行实例已改变，本次确认已失效。请返回后重新核对。");
                lv_obj_add_state(s_switch_confirm_button, LV_STATE_DISABLED);
                ret = ESP_ERR_INVALID_STATE;
                break;
            }
            ret = controller_runtime_request_stop();
            if (ret == ESP_OK) {
                s_switch_job_state = 1;
                lv_obj_add_state(s_switch_confirm_button, LV_STATE_DISABLED);
                lv_label_set_text(s_switch_summary, "正在停止当前程序，完成后将启动目标工程。");
            }
            break;
        case ACTION_PROJECT_SETTINGS:
            open_project_settings(s_project_settings_from_hardware);
            break;
        case ACTION_PROJECT_SETTINGS_FROM_HARDWARE:
            if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
                open_hardware();
                ret = ESP_ERR_INVALID_STATE;
                break;
            }
            ret = workspace_browse(controller_runtime_workspace());
            if (ret == ESP_OK) {
                open_project_settings(true);
            }
            break;
        case ACTION_RETURN_HARDWARE:
            s_project_settings_from_hardware = false;
            open_hardware();
            break;
        case ACTION_PROJECT_SNAPSHOTS:
            open_snapshots();
            break;
        case ACTION_SNAPSHOT_RESTORE_BASELINE:
            open_snapshot_confirm("baseline");
            break;
        case ACTION_SNAPSHOT_RESTORE_AGENT:
            open_snapshot_confirm("agent-auto");
            break;
        case ACTION_SNAPSHOT_CONFIRM:
            ret = snapshot_start(false);
            break;
        case ACTION_PROJECT_SESSIONS:
            open_sessions();
            break;
        case ACTION_RESTORE_AGENT:
            open_snapshot_confirm("agent-auto");
            break;
        case 1:
            ret = workspace_activate(s_launch_workspace);
            if (ret == ESP_OK) {
                ret = controller_runtime_run_file("/main.py");
            }
            break;
        case 2:
            ret = controller_runtime_submit("while True:\n    pass\n");
            break;
        case 3:
            ret = controller_runtime_request_stop();
            break;
        case 4:
            ret = snapshot_start(true);
            break;
        case 5:
            ret = workspace_snapshot_restore("baseline");
            break;
        case 6:
            open_resources();
            break;
        case ACTION_PROJECT_FILES:
            open_files();
            break;
        case 7:
            ret = open_editor("main.py");
            break;
        case 8: {
            if (!s_editor) {
                return;
            }
            uint64_t current_revision;
            ret = workspace_revision(s_editor_path, &current_revision);
            if (ret == ESP_OK && current_revision != s_editor_revision) {
                app_log("Edit conflict: file changed externally; save rejected");
                editor_show_status("文件已被外部修改，保存已拒绝", true);
                return;
            }
            if (ret == ESP_OK) {
                ret = workspace_write_relative(s_editor_path, lv_textarea_get_text(editor_text()));
            }
            if (ret == ESP_OK) {
                ret = workspace_revision(s_editor_path, &s_editor_revision);
            }
            if (ret == ESP_OK) {
                app_log("File saved; restart the program to apply");
                s_editor_dirty = false;
                s_editor_back_confirm = false;
                app_page_set_title(s_editor, s_editor_path);
                editor_show_status("保存成功，重新运行后生效", false);
            } else {
                lv_label_set_text_fmt(s_editor_status, "保存失败：%s", esp_err_to_name(ret));
                lv_obj_set_style_text_color(s_editor_status, lv_color_hex(0xff8080), 0);
            }
            break;
        }
        case 9:
            if (!s_editor) {
                open_files();
                break;
            }
            if (s_editor_dirty && !s_editor_back_confirm) {
                s_editor_back_confirm = true;
                editor_show_status("有未保存修改，再次点击上级将放弃修改", true);
                break;
            }
            open_files();
            lv_obj_delete(s_editor);
            s_editor = NULL;
            editor_cleanup();
            break;
        case 10:
            open_chat();
            break;
        case 11:
            asr_toggle();
            break;
        case 23:
            open_sessions();
            break;
        case 24:
            open_projects();
            break;
        case 25:
            ret = workspace_activate(lv_textarea_get_text(s_project_name));
            if (ret == ESP_OK) {
                app_screen_load(s_home);
            }
            break;
        case 26:
            ret = workspace_create(lv_textarea_get_text(s_project_name));
            if (ret == ESP_OK) {
                ret = workspace_activate(lv_textarea_get_text(s_project_name));
            }
            break;
        case 27:
            ret = workspace_copy(lv_textarea_get_text(s_project_name));
            break;
        case 28: {
            char previous[64];
            snprintf(previous, sizeof(previous), "%s", workspace_name());
            ret = workspace_rename(lv_textarea_get_text(s_project_name));
            if (ret == ESP_OK && !strcmp(previous, s_launch_workspace)) {
                snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", workspace_name());
            }
            break;
        }
        case 29:
            if (!s_project_delete_confirm) {
                s_project_delete_confirm = true;
                app_log("Delete removes the named project. Press Delete again to confirm.");
            } else {
                s_project_delete_confirm = false;
                ret = workspace_delete(lv_textarea_get_text(s_project_name));
            }
            break;
        case 30:
            ret = workspace_import(lv_textarea_get_text(s_project_name));
            break;
        case 31:
            ret = workspace_export(workspace_name());
            break;
        case 32:
            app_screen_load(s_home);
            break;
        case 33:
            ret = workspace_set_autostart(strcmp(workspace_autostart_name(), workspace_name()) != 0);
            break;
        case 34:
            app_screen_load(s_home);
            break;
        case 35:
        case 36:
        case 37:
            ret = controller_authorization_set_level(action - 35);
            break;
        case 42:
            app_screen_load(s_home);
            break;
        case 43:
            ret = agent_new_session();
            if (ret == ESP_OK) {
                open_composer(true);
            }
            break;
        case 44:
            ret = agent_switch_session(s_session_selected);
            if (ret == ESP_OK) {
                show_session_history();
            }
            break;
        case 45:
            if (lv_obj_has_flag(s_session_name, LV_OBJ_FLAG_HIDDEN)) {
                lv_textarea_set_text(s_session_name, s_session_selected);
                session_set_rename(true);
                break;
            }
            if (!strcmp(lv_textarea_get_text(s_session_name), s_session_selected)) {
                session_set_rename(false);
                break;
            }
            if (strcmp(s_session_selected, agent_session_id()) != 0) {
                ret = agent_switch_session(s_session_selected);
            }
            if (ret == ESP_OK) {
                ret = agent_rename_session(lv_textarea_get_text(s_session_name));
            }
            if (ret == ESP_OK) {
                snprintf(s_session_selected, sizeof(s_session_selected), "%s", agent_session_id());
                session_set_rename(false);
            } else {
                snprintf(s_session_selected, sizeof(s_session_selected), "%s", agent_session_id());
                lv_label_set_text(s_session_voice_status, "保存失败：名称重复、无效或存储不可用");
                lv_obj_set_style_text_color(s_session_voice_status, lv_color_hex(0xffb8ba), 0);
            }
            break;
        case 46:
            if (!s_session_delete_confirm) {
                s_session_delete_confirm = true;
                app_log("Press Delete again to remove the selected session");
            } else {
                s_session_delete_confirm = false;
                ret = agent_delete_session(s_session_selected);
                if (ret == ESP_OK) {
                    s_session_selected[0] = '\0';
                }
            }
            break;
        case 47:
            if (strcmp(s_session_selected, agent_session_id()) != 0) {
                ret = agent_switch_session(s_session_selected);
            }
            if (ret == ESP_OK) {
                ret = agent_compact_start();
            }
            break;
        case 48:
            ret = agent_switch_session(s_session_selected);
            if (ret == ESP_OK) {
                show_session_history();
            }
            break;
        case 50:
            editor_undo();
            break;
        case 51:
            editor_redo();
            break;
        case 52:
        case 53: {
            char *selection = editor_selection();
            if (!selection) {
                app_log("No selection");
                break;
            }
            free(s_clipboard);
            s_clipboard = selection;
            if (action == 52) {
                break;
            }
            const char *text = lv_textarea_get_text(editor_text());
            uint32_t cursor = lv_textarea_get_cursor_pos(editor_text());
            uint32_t start = s_select_anchor < (int)cursor ? (uint32_t)s_select_anchor : cursor;
            uint32_t end = s_select_anchor < (int)cursor ? cursor : (uint32_t)s_select_anchor;
            size_t first = editor_byte_offset(text, start);
            size_t last = editor_byte_offset(text, end);
            char *updated = edit_strdup(text);
            if (updated) {
                memmove(updated + first, updated + last, strlen(updated + last) + 1);
                editor_set(updated);
                lv_textarea_set_cursor_pos(editor_text(), start);
                free(updated);
            }
            s_select_anchor = -1;
            lv_textarea_clear_selection(editor_text());
            editor_mark_dirty();
            break;
        }
        case 54:
            if (s_clipboard) {
                lv_textarea_add_text(editor_text(), s_clipboard);
                editor_record(lv_textarea_get_text(editor_text()));
                editor_mark_dirty();
            }
            break;
        case 55:
            if (s_select_anchor < 0) {
                s_select_anchor = lv_textarea_get_cursor_pos(editor_text());
                lv_textarea_set_text_selection(editor_text(), true);
            } else {
                s_select_anchor = -1;
                lv_textarea_clear_selection(editor_text());
            }
            break;
        case 56:
        case 57: {
            int position = lv_textarea_get_cursor_pos(editor_text());
            position += action == 56 ? -1 : 1;
            if (position < 0) {
                position = 0;
            }
            lv_textarea_set_cursor_pos(editor_text(), position);
            break;
        }
        case 58:
            lv_textarea_delete_char_forward(editor_text());
            editor_record(lv_textarea_get_text(editor_text()));
            editor_mark_dirty();
            break;
        case 59: {
            char *selection = editor_selection();
            if (selection) {
                free(s_chat_attachment);
                s_chat_attachment = selection;
                app_log("Selection attached to the next chat prompt");
            } else {
                app_log("No selection to attach");
            }
            break;
        }
        case 20: {
            const char *prompt = lv_textarea_get_text(s_chat_input);
            if (!prompt || !*prompt) {
                ret = ESP_ERR_INVALID_ARG;
                break;
            }
            const char *outgoing = prompt;
            char *with_attachment = NULL;
            if (s_chat_attachment) {
                size_t size = strlen(prompt) + strlen(s_chat_attachment) + 32;
                with_attachment = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
                if (with_attachment) {
                    snprintf(with_attachment, size, "%s\n\nAttachment:\n%s", prompt, s_chat_attachment);
                    outgoing = with_attachment;
                } else {
                    ret = ESP_ERR_NO_MEM;
                }
            }
            if (ret == ESP_OK) {
                ret = agent_start(outgoing);
            }
            free(with_attachment);
            if (ret == ESP_OK) {
                free(s_chat_attachment);
                s_chat_attachment = NULL;
                s_composer_new = false;
                open_chat();
                lv_textarea_set_text(s_chat_input, "");
                draft_save_current();
            }
            break;
        }
        case 21:
            if (s_chat_attachment && agent_state() != 1 && agent_state() != 4) {
                free(s_chat_attachment);
                s_chat_attachment = NULL;
                app_log("Attachment removed");
            } else {
                ret = agent_cancel();
            }
            break;
        case 22:
            app_screen_load(s_home);
            break;
    }
    if (ret != ESP_OK) {
        app_log(esp_err_to_name(ret));
    }
    if (s_projects && action >= 26 && action <= 33) {
        refresh_projects();
    }
    if (s_resources_page && action >= 35 && action <= 37) {
        refresh_resources();
    }
    if (s_sessions && action >= 43 && action <= 47) {
        refresh_sessions();
    }
}

static lv_obj_t *app_button(lv_obj_t *parent, const char *text, int x, int y, uintptr_t action)
{
    lv_obj_t *button = lv_button_create(parent);
    button_role_t role = BUTTON_NORMAL;
    if (action == 1 || action == 4 || action == 8 || action == 20 || action == 26 ||
        action == 43 || action == ACTION_PROJECT_FORM_SUBMIT || action == ACTION_REPL_EXECUTE) {
        role = BUTTON_PRIMARY;
    } else if (action == 3 || action == 12 || action == 21 || action == 29 || action == 46 ||
               action == ACTION_PROJECT_DELETE || action == ACTION_SNAPSHOT_CONFIRM) {
        role = BUTTON_DANGER;
    }
    app_button_set_role(button, role);
    ui_obj_set_size(button, parent == s_chat || parent == s_projects || parent == s_resources_page || parent == s_sessions ? 110 : 145, 48);
    ui_obj_set_pos(button, x, y);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    if (action == 11) {
        lv_obj_add_event_cb(button, voice_event, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(button, voice_event, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(button, voice_event, LV_EVENT_RELEASED, NULL);
    } else {
        lv_obj_add_event_cb(button, app_action, LV_EVENT_CLICKED, (void *)action);
    }
    return button;
}

static int chat_text_count(const char *needle)
{
    const char *text = lv_textarea_get_text(s_chat_history);
    size_t len = strlen(needle);
    int count = 0;
    while ((text = strstr(text, needle))) {
        ++count;
        text += len;
    }
    return count;
}

static void chat_stream_update(void)
{
    uint32_t stream_revision = agent_stream_revision();
    if (!s_chat_history || lv_screen_active() != s_chat || stream_revision == s_chat_stream_revision) {
        return;
    }
    uint32_t new_revision = agent_stream_snapshot(s_chat_stream_buffer, sizeof(s_chat_stream_buffer));
    if (!s_chat_agent_started) {
        chat_append_role("Agent");
        s_chat_agent_started = true;
    }
    size_t len = strlen(s_chat_stream_buffer);
    if (len > s_chat_stream_len) {
        lv_textarea_add_text(s_chat_history, s_chat_stream_buffer + s_chat_stream_len);
    }
    s_chat_stream_len = len;
    s_chat_stream_revision = new_revision;
    ESP_LOGI(TAG, "Chat stream revision=%u bytes=%u", (unsigned)new_revision, (unsigned)len);
    lv_textarea_set_cursor_pos(s_chat_history, LV_TEXTAREA_CURSOR_LAST);
}

static void chat_stream_timer(lv_timer_t *timer)
{
    (void)timer;
    chat_stream_update();
    if (s_chat && lv_screen_active() == s_chat && lv_tick_get() - s_chat_context_updated_ms >= 5000) {
        chat_context_update();
    }
}

void app_ui_init(void)
{
    if (s_ready || !lvgl_port_lock(0)) {
        return;
    }
    ui_layout_init(board_lvgl_display());
    lv_theme_t *theme = lv_theme_default_init(board_lvgl_display(), lv_color_hex(0x64e5ca),
                                              lv_color_hex(0x385061), true,
                                              &controller_font_mono_16);
    lv_display_set_theme(board_lvgl_display(), theme);
    s_home = app_page("运行", true, false);
    snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", workspace_name());
    s_selected_workspace = app_label(s_home, s_launch_workspace, 16, 112);
    s_running_workspace = app_label(s_home, "尚未运行", 16, 156);
    s_run_button = app_button(s_home, "启动程序", 360, 4, 1);
    ui_obj_set_size(s_run_button, 104, 48);
    ui_obj_set_size(app_button(s_home, "选择工程", 16, 240, ACTION_LAUNCH_SELECTOR), 220, 48);
    ui_obj_set_size(app_button(s_home, "打开所选工程", 244, 240, ACTION_OPEN_SELECTED), 220, 48);
    ui_obj_set_size(app_button(s_home, "打开程序界面", 16, 360, ACTION_OPEN_PANEL), 448, 48);
    ui_obj_set_size(app_button(s_home, "程序输出", 16, 420, ACTION_OPEN_OUTPUT), 220, 48);
    ui_obj_set_size(app_button(s_home, "运行详情", 244, 420, ACTION_OPEN_INTERPRETER), 220, 48);
    ui_obj_set_size(app_button(s_home, "解释器", 16, 492, ACTION_OPEN_INTERPRETER), 220, 72);
    ui_obj_set_size(app_button(s_home, "对话", 244, 492, 10), 220, 72);
    open_output();
    lv_textarea_set_text(s_terminal, "离线工作区已就绪\n");
    output_recent_append("离线工作区已就绪\n");
    app_screen_load(s_home);
    s_ready = true;
    app_refresh_chrome();
    lv_timer_create(chat_stream_timer, 200, NULL);
    lvgl_port_unlock();
}

void app_ui_show_home(void)
{
    if (s_home) {
        app_screen_load(s_home);
    }
}

void app_ui_show_page(lv_obj_t *page)
{
    if (page) {
        app_screen_load(page);
    } else {
        app_ui_show_home();
    }
}

void app_ui_show_output(void)
{
    open_output();
}

void app_ui_set_launch_workspace(const char *name)
{
    if (!name || !*name) {
        return;
    }
    snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", name);
    if (s_selected_workspace) {
        lv_label_set_text(s_selected_workspace, s_launch_workspace);
    }
}

esp_err_t app_ui_test_open_page(const char *page)
{
    if (!page || !s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!lvgl_port_lock(pdMS_TO_TICKS(1000))) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = ESP_OK;
    if (!strcmp(page, "SYSTEM")) {
        open_system();
    } else if (!strcmp(page, "HARDWARE")) {
        open_hardware();
    } else if (!strcmp(page, "HARDWARE_CLICK")) {
        open_system();
        lv_obj_send_event(s_hardware_entry, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "HARDWARE_SETTINGS_CLICK")) {
        open_hardware();
        if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
            ret = ESP_ERR_INVALID_STATE;
        } else {
            lv_obj_send_event(s_hardware_link, LV_EVENT_CLICKED, NULL);
        }
    } else if (!strcmp(page, "PROJECT_SETTINGS_RETURN")) {
        open_project_settings(true);
        lv_obj_send_event(s_project_settings_return, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "RESOURCES")) {
        open_resources();
    } else if (!strcmp(page, "RESOURCE_TOGGLE_TEST")) {
        open_resources();
        if (!s_resource_row_count) {
            ret = ESP_ERR_INVALID_STATE;
        } else {
            size_t resource_count = 0;
            int pin = board_pin_resources(&resource_count)[0].pin;
            int before = 0;
            int after = 0;
            bool revoked = false;
            const char *owner = NULL;
            ret = controller_authorization_pin_state(pin, &before, &revoked, &owner);
            lv_obj_send_event(s_resource_buttons[0], LV_EVENT_CLICKED, NULL);
            if (ret == ESP_OK) {
                ret = controller_authorization_pin_state(pin, &after, &revoked, &owner);
            }
            if (ret == ESP_OK && ((before && after) || (!before && !after))) {
                ret = ESP_FAIL;
            }
            lv_obj_send_event(s_resource_buttons[0], LV_EVENT_CLICKED, NULL);
            int restored = 0;
            if (controller_authorization_pin_state(pin, &restored, &revoked, &owner) != ESP_OK || restored != before) {
                ret = ESP_FAIL;
            }
            ESP_LOGI(TAG, "Resource toggle before=%d after=%d restored=%d", before, after, restored);
        }
    } else if (!strcmp(page, "SESSION_OPEN_ALL_TEST")) {
        char original[41];
        snprintf(original, sizeof(original), "%s", agent_session_id());
        open_sessions();
        int count = s_session_name_count;
        for (int i = 0; ret == ESP_OK && i < count; ++i) {
            open_sessions();
            lv_obj_t *row = lv_obj_get_child(s_session_list, i);
            if (!row) {
                ret = ESP_FAIL;
                break;
            }
            lv_obj_send_event(row, LV_EVENT_CLICKED, NULL);
            lv_obj_send_event(s_session_history_button, LV_EVENT_CLICKED, NULL);
            if (lv_screen_active() != s_chat) {
                ESP_LOGW(TAG, "Session open failed index=%d id=%s agent_state=%d", i, s_session_selected, agent_state());
                ret = ESP_FAIL;
            }
        }
        if (agent_switch_session(original) == ESP_OK) {
            snprintf(s_session_selected, sizeof(s_session_selected), "%s", original);
            open_sessions();
        } else {
            ESP_LOGI(TAG, "Original session is not in this workspace; keeping the restored current session");
            open_sessions();
        }
        ESP_LOGI(TAG, "Session open all count=%d result=%s", count, esp_err_to_name(ret));
    } else if (!strcmp(page, "PANEL_SHOW")) {
        ret = app_ui_panel_show();
    } else if (!strcmp(page, "PANEL_RETURN_CLICK")) {
        open_chat();
        if (app_ui_panel_show() != ESP_OK) {
            ret = ESP_ERR_INVALID_STATE;
        } else {
            app_ui_panel_back();
            if (lv_screen_active() != s_chat) {
                ret = ESP_FAIL;
            }
        }
    } else if (!strcmp(page, "STOP_CLICK")) {
        if (!s_stop_button) {
            ret = ESP_ERR_INVALID_STATE;
        } else {
            s_stop_test_origin = lv_screen_active();
            lv_obj_send_event(s_stop_button, LV_EVENT_CLICKED, NULL);
        }
    } else if (!strcmp(page, "STOP_STAY_CHECK")) {
        if (!s_stop_test_origin || lv_screen_active() != s_stop_test_origin) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "CHAT_HOME_DUAL_CHECK")) {
        app_ui_show_home();
        open_chat();
        if (!s_chat_from_home || lv_obj_has_flag(s_chat_return_button, LV_OBJ_FLAG_HIDDEN)) {
            ret = ESP_FAIL;
        } else {
            lv_obj_send_event(s_chat_return_button, LV_EVENT_CLICKED, NULL);
            if (lv_screen_active() != s_home) {
                ret = ESP_FAIL;
            }
        }
    } else if (!strcmp(page, "CLOUD")) {
        open_cloud();
    } else if (!strcmp(page, "CLOUD_TEST_CLICK")) {
        open_cloud();
        ret = cloud_test_start();
    } else if (!strcmp(page, "CLOUD_SAVE_CLICK")) {
        open_cloud();
        lv_obj_send_event(s_cloud_save_button, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "CLOUD_KEYBOARD_CYCLE")) {
        open_cloud();
        app_chrome_t *chrome = lv_obj_get_user_data(s_cloud_page);
        lv_obj_send_event(s_cloud_context, LV_EVENT_CLICKED, NULL);
        if (!s_shared_keyboard || lv_obj_has_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN) || chrome->keyboard_hidden) {
            ret = ESP_FAIL;
        } else {
            lv_obj_send_event(s_shared_keyboard, LV_EVENT_READY, NULL);
            if (!lv_obj_has_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN) || !chrome->keyboard_hidden) {
                ret = ESP_FAIL;
            } else {
                lv_obj_send_event(s_cloud_context, LV_EVENT_CLICKED, NULL);
                lv_obj_send_event(s_shared_keyboard, LV_EVENT_CANCEL, NULL);
                if (!lv_obj_has_flag(s_shared_keyboard, LV_OBJ_FLAG_HIDDEN) || !chrome->keyboard_hidden) {
                    ret = ESP_FAIL;
                }
            }
        }
    } else if (!strcmp(page, "CLOUD_VOICE")) {
        open_cloud();
        cloud_select_service(1);
        if (!lv_textarea_get_text(s_cloud_url)[0]) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "CLOUD_SEARCH")) {
        open_cloud();
        cloud_select_service(2);
        if (!lv_textarea_get_text(s_cloud_url)[0]) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "CLOUD_FETCH")) {
        open_cloud();
        cloud_select_service(3);
        if (!lv_textarea_get_text(s_cloud_url)[0]) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "WIFI")) {
        open_wifi();
    } else if (!strcmp(page, "WIFI_SCAN_CLICK")) {
        open_wifi();
        ret = wifi_job_start(1);
    } else if (!strcmp(page, "WIFI_CONNECT_CLICK")) {
        open_wifi();
        ret = wifi_job_start(3);
    } else if (!strcmp(page, "SD_SPACE_CLICK")) {
        open_sd();
        lv_obj_send_event(s_sd_space_button, LV_EVENT_CLICKED, NULL);
        if (!strstr(lv_label_get_text(s_sd_detail), "总容量")) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "SD_FORMAT")) {
        open_sd_format(false);
    } else if (!strcmp(page, "SD_FORMAT_FINAL")) {
        open_sd_format(true);
    } else if (!strcmp(page, "CAPABILITIES")) {
        open_capabilities();
    } else if (!strcmp(page, "SD")) {
        open_sd();
    } else if (!strcmp(page, "PROJECTS")) {
        open_projects();
    } else if (!strcmp(page, "PROJECT_ROW_CLICK")) {
        open_projects();
        if (!s_project_name_count) {
            ret = ESP_ERR_NOT_FOUND;
        } else {
            lv_obj_send_event(lv_obj_get_child(s_project_list, 0), LV_EVENT_CLICKED, NULL);
        }
    } else if (!strcmp(page, "LAUNCH_SELECTOR")) {
        open_launch_selector();
    } else if (!strcmp(page, "LAUNCH_ROW_CLICK")) {
        open_launch_selector();
        if (!s_project_name_count) {
            ret = ESP_ERR_NOT_FOUND;
        } else {
            lv_obj_send_event(lv_obj_get_child(s_launch_list, 0), LV_EVENT_CLICKED, NULL);
        }
    } else if (!strcmp(page, "PROJECT_SWITCH_CLICK")) {
        open_project_home();
        lv_obj_send_event(s_project_home_switch_button, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "SWITCH_CONFIRM_CLICK")) {
        open_switch_confirm();
        lv_obj_send_event(s_switch_confirm_button, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "PROJECT_HOME")) {
        open_project_home();
        bool current_found = false;
        for (int i = 0; i < s_project_home_session_name_count; ++i) {
            if (!strcmp(s_project_home_session_names[i], agent_session_id())) {
                current_found = true;
                break;
            }
        }
        if (!current_found) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "PROJECT_SORT_MODIFIED")) {
        open_projects();
        lv_obj_send_event(s_project_sort_modified, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "PROJECT_SORT_CREATED")) {
        open_projects();
        lv_obj_send_event(s_project_sort_created, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "PROJECT_SORT_NAME")) {
        open_projects();
        lv_obj_send_event(s_project_sort_name, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "PROJECT_NEW")) {
        open_project_form(ACTION_PROJECT_NEW);
    } else if (!strcmp(page, "FILES")) {
        open_files();
    } else if (!strcmp(page, "FILES_SCROLL_TEST")) {
        open_files();
        if (s_file_name_count < 7) {
            ret = ESP_ERR_NOT_FOUND;
        } else {
            lv_obj_scroll_to_y(s_file_list, 84, LV_ANIM_OFF);
            if (lv_obj_get_scroll_y(s_file_list) != 84) {
                ret = ESP_FAIL;
            }
        }
    } else if (!strcmp(page, "EDITOR")) {
        ret = open_editor("main.py");
    } else if (!strcmp(page, "EDITOR_BACK_CLICK")) {
        ret = open_editor("main.py");
        if (ret == ESP_OK) {
            app_chrome_t *chrome = lv_obj_get_user_data(s_editor);
            lv_obj_send_event(chrome->back_button, LV_EVENT_CLICKED, NULL);
            if (lv_screen_active() != s_files_page) {
                ret = ESP_FAIL;
            }
        }
    } else if (!strcmp(page, "EDITOR_TOOLS")) {
        open_editor_tools();
    } else if (!strcmp(page, "EDITOR_SHOW")) {
        if (s_editor) {
            app_screen_load(s_editor);
        } else {
            ret = ESP_ERR_INVALID_STATE;
        }
    } else if (!strcmp(page, "CHAT")) {
        open_chat();
    } else if (!strcmp(page, "COMPOSER")) {
        open_composer(false);
    } else if (!strcmp(page, "COMPOSER_SEND_TEST")) {
        open_composer(false);
        lv_textarea_set_text(s_chat_input, "Reply with exactly UI_SEND_OK and do not use tools");
        lv_obj_send_event(s_chat_send_button, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "CHAT_DUPLICATE_CHECK")) {
        open_chat();
        open_chat();
        if (chat_text_count("\nAgent\n────────────────\nUI_SEND_OK") != 1 ||
            chat_text_count("Reply with exactly UI_SEND_OK") != 1) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "SNAPSHOTS")) {
        open_snapshots();
    } else if (!strcmp(page, "SNAPSHOT_CONFIRM_CLICK")) {
        open_snapshot_confirm("agent-auto");
        lv_obj_send_event(s_snapshot_confirm_button, LV_EVENT_CLICKED, NULL);
    } else if (!strcmp(page, "REPL")) {
        open_repl();
    } else if (!strcmp(page, "SESSIONS")) {
        open_sessions();
        if (!session_rename_is_hidden()) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "SESSION_RENAME_CLICK")) {
        open_sessions();
        lv_obj_send_event(s_session_rename_button, LV_EVENT_CLICKED, NULL);
        if (session_rename_is_hidden() || !lv_obj_has_flag(s_session_list, LV_OBJ_FLAG_HIDDEN) ||
            strcmp(lv_label_get_text(lv_obj_get_child(s_session_rename_button, 0)), "保存名称")) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "SESSION_RENAME_SAVE_TEST")) {
        snprintf(s_session_selected, sizeof(s_session_selected), "%s", agent_session_id());
        open_sessions();
        lv_obj_send_event(s_session_rename_button, LV_EVENT_CLICKED, NULL);
        lv_textarea_set_text(s_session_name, "版式验收");
        lv_obj_send_event(s_session_rename_button, LV_EVENT_CLICKED, NULL);
        if (strcmp(agent_session_id(), "版式验收") || !session_rename_is_hidden()) {
            ret = ESP_FAIL;
        }
    } else if (!strcmp(page, "SESSION_SELECT_CLICK")) {
        open_sessions();
        if (!s_session_name_count) {
            ret = ESP_ERR_NOT_FOUND;
        } else {
            lv_obj_send_event(lv_obj_get_child(s_session_list, 0), LV_EVENT_CLICKED, NULL);
            if (!session_rename_is_hidden()) {
                ret = ESP_FAIL;
            }
        }
    } else if (!strcmp(page, "SESSION_SCROLL_SELECT_CLICK")) {
        open_sessions();
        if (s_session_name_count < 3) {
            ret = ESP_ERR_NOT_FOUND;
        } else {
            lv_obj_scroll_to_y(s_session_list, 84, LV_ANIM_OFF);
            int32_t scroll_y = lv_obj_get_scroll_y(s_session_list);
            lv_obj_send_event(lv_obj_get_child(s_session_list, 2), LV_EVENT_CLICKED, NULL);
            if (!session_rename_is_hidden() || lv_obj_get_scroll_y(s_session_list) != scroll_y) {
                ret = ESP_FAIL;
            }
        }
    } else {
        ret = ESP_ERR_INVALID_ARG;
    }
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "UI_PAGE %s OPENED", page);
    }
    lvgl_port_unlock();
    return ret;
}

void app_ui_poll(void)
{
    if (!s_ready) {
        return;
    }
    app_ui_panel_poll();
    if (s_switch_job_state == 1 && controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
        esp_err_t ret = workspace_activate(s_switch_target);
        if (ret == ESP_OK) {
            snprintf(s_launch_workspace, sizeof(s_launch_workspace), "%s", s_switch_target);
            ret = controller_runtime_run_file("/main.py");
        }
        s_switch_job_state = ret == ESP_OK ? 2 : -1;
        if (s_switch_page && lv_screen_active() == s_switch_page) {
            if (ret == ESP_OK) {
                open_project_home();
            } else if (s_switch_summary) {
                lv_label_set_text_fmt(s_switch_summary, "目标工程启动失败：%s。当前未启动第二个实例。", esp_err_to_name(ret));
                lv_obj_remove_state(s_switch_confirm_button, LV_STATE_DISABLED);
            }
        }
    }
    static int last_wifi_job_state;
    if (s_wifi_job_state != last_wifi_job_state) {
        last_wifi_job_state = s_wifi_job_state;
        if (last_wifi_job_state && last_wifi_job_state != 1 && last_wifi_job_state != 3 && lvgl_port_lock(0)) {
            if (last_wifi_job_state == 2) {
                wifi_refresh_list();
            }
            if (lv_screen_active() == s_wifi_page) {
                open_wifi();
                if (last_wifi_job_state == 2) {
                    lv_label_set_text_fmt(s_wifi_status, "扫描完成 · 显示 %u 个网络", s_wifi_name_count);
                } else {
                    lv_label_set_text(s_wifi_status, last_wifi_job_state == 4 ? "连接成功" : esp_err_to_name(s_wifi_job_result));
                }
            } else if (lv_screen_active() == s_wifi_credentials_page) {
                if (last_wifi_job_state == 4) {
                    open_wifi();
                } else {
                    lv_label_set_text_fmt(s_wifi_credentials_status, "连接失败：%s。配置已保留，可重试。",
                                          esp_err_to_name(s_wifi_job_result));
                }
            }
            lvgl_port_unlock();
        }
    }
    static int last_cloud_test_state;
    if (s_cloud_test_state != last_cloud_test_state) {
        last_cloud_test_state = s_cloud_test_state;
        if (last_cloud_test_state && last_cloud_test_state != 1) {
            ESP_LOGI(TAG, "Cloud test result: %s", s_cloud_test_message);
        }
        if (last_cloud_test_state && last_cloud_test_state != 1 && lvgl_port_lock(0)) {
            if (s_cloud_test_button) {
                lv_obj_remove_state(s_cloud_test_button, LV_STATE_DISABLED);
            }
            if (s_cloud_status) {
                lv_label_set_text(s_cloud_status, s_cloud_test_message);
                lv_obj_set_style_text_color(s_cloud_status, lv_color_hex(last_cloud_test_state == 2 ? 0x64e5ca : 0xffb8ba), 0);
            }
            lvgl_port_unlock();
        }
    }
    char output[512];
    size_t len = controller_runtime_read_output(output, sizeof(output));
    bool flood = len && strstr(output, "FLOOD") != NULL;
    if (len && !flood) {
        ESP_LOGI(TAG, "Python output:\n%s", output);
    }
    if (len) {
        output_recent_append(flood ? "[output throttled]\n" : output);
    }
    uint32_t now_ms = esp_timer_get_time() / 1000;
    if (lvgl_port_lock(0)) {
        if (len && now_ms - s_last_terminal_ms >= 200) {
            if (lv_screen_active() == s_output_page) {
                lv_textarea_add_text(s_terminal, flood ? "[output throttled]\n" : output);
            }
            if (s_repl_history && lv_screen_active() == s_repl_page) {
                lv_textarea_add_text(s_repl_history, flood ? "[output throttled]\n" : output);
                const char *history = lv_textarea_get_text(s_repl_history);
                size_t history_len = strlen(history);
                if (history_len > OUTPUT_RECENT_CAPACITY) {
                    const char *recent = history + history_len - OUTPUT_RECENT_CAPACITY;
                    while (*recent && ((uint8_t)*recent & 0xc0) == 0x80) {
                        ++recent;
                    }
                    lv_textarea_set_text(s_repl_history, recent);
                }
            }
            s_last_terminal_ms = now_ms;
        }
        if (s_status) {
            lv_label_set_text_fmt(s_status, "State: %d\nInt: %u KiB\nDrop: %lu",
                                  controller_runtime_get_state(),
                                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                                  (unsigned long)controller_runtime_dropped_bytes());
        }
        app_refresh_chrome();
        lvgl_port_unlock();
    }
    static int last_asr_state;
    if (s_asr_state != last_asr_state) {
        last_asr_state = s_asr_state;
        if (last_asr_state != 1 && last_asr_state != 3) {
            ESP_LOGI(TAG, "%s", last_asr_state == 4 ? "ASR cancelled" : s_asr_result);
        }
        if (lvgl_port_lock(0)) {
            if (s_asr_button) {
                lv_label_set_text(lv_obj_get_child(s_asr_button, 0),
                                  last_asr_state == 1 ? "录音中 · 松开识别" : last_asr_state == 3 ? "识别中" : "按住说话");
            }
            if (s_asr_status_label) {
                lv_label_set_text(s_asr_status_label,
                                  last_asr_state == 1 ? "录音中 · 松手识别，上滑取消" :
                                  last_asr_state == 3 ? "正在识别 · 上滑取消" :
                                  last_asr_state == 4 ? "已取消 · 草稿保留" :
                                  last_asr_state == 2 ? "识别完成 · 尚未发送" :
                                  last_asr_state == -1 ? "识别失败 · 草稿保留，可重试" :
                                  "按住录音 · 松手识别 · 上滑取消");
            }
            if (last_asr_state == 2 && s_asr_target) {
                bool unchanged = s_asr_before && !strcmp(lv_textarea_get_text(s_asr_target), s_asr_before);
                if (unchanged && (s_asr_for_rename || !strcmp(s_asr_owner, s_draft_session))) {
                    uint32_t length = lv_text_get_encoded_length(lv_textarea_get_text(s_asr_target));
                    lv_textarea_set_cursor_pos(s_asr_target, s_asr_cursor > length ? length : s_asr_cursor);
                    lv_textarea_add_text(s_asr_target, s_asr_result + 5);
                    if (!s_asr_for_rename) {
                        draft_save_current();
                    }
                    lv_label_set_text(s_asr_status_label, s_asr_for_rename ? "识别完成 · 已插入重命名输入" :
                                      "识别完成 · 已插入原草稿，尚未发送");
                    app_log("ASR inserted into original input; not sent");
                } else {
                    lv_label_set_text(s_asr_status_label, "识别完成 · 原内容已变化，未自动插入");
                    app_log("ASR result belongs to another input or modified text; not inserted");
                }
            } else if (last_asr_state == 4) {
                app_log("ASR cancelled; draft preserved");
            } else if (last_asr_state != 1 && last_asr_state != 3) {
                app_log(s_asr_result);
            }
            lvgl_port_unlock();
        }
    }
    static int last_snapshot_state;
    if (s_snapshot_job_state != last_snapshot_state) {
        last_snapshot_state = s_snapshot_job_state;
        if (last_snapshot_state != 1) {
            ESP_LOGI(TAG, "Snapshot job %s: %s", s_snapshot_job_create ? "create" : "restore",
                     esp_err_to_name(s_snapshot_job_result));
        }
        if (last_snapshot_state != 1 && lvgl_port_lock(0)) {
            if (s_snapshot_status) {
                lv_label_set_text_fmt(s_snapshot_status,
                                      last_snapshot_state == 2 ? "%s完成" : "操作失败：%s",
                                      last_snapshot_state == 2 ? (s_snapshot_job_create ? "快照创建" : "快照恢复") :
                                      esp_err_to_name(s_snapshot_job_result));
                lv_obj_set_style_text_color(s_snapshot_status,
                                            lv_color_hex(last_snapshot_state == 2 ? 0x64e5ca : 0xffb8ba), 0);
            }
            if (lv_screen_active() == s_snapshot_confirm_page || lv_screen_active() == s_snapshot_page) {
                open_snapshots();
            }
            lvgl_port_unlock();
        }
    }
    if (agent_stream_revision() != s_chat_stream_revision && lvgl_port_lock(0)) {
        chat_stream_update();
        lvgl_port_unlock();
    }
    int current_agent_state = agent_state();
    if (current_agent_state != s_agent_last_state) {
        s_agent_last_state = current_agent_state;
        if (current_agent_state != 1) {
            s_chat_stream_open = false;
            ESP_LOGI(TAG, "Agent state %d: %s", current_agent_state, agent_result());
            if (s_chat && lv_screen_active() == s_chat && lvgl_port_lock(0)) {
                app_page_set_title(s_chat, agent_session_id());
                lv_label_set_text_fmt(s_chat_context, "%s / %s", workspace_name(), agent_session_id());
                if (s_chat_history) {
                    if (!s_chat_agent_started) {
                        chat_append_role("Agent");
                        lv_textarea_add_text(s_chat_history, agent_result());
                        s_chat_agent_started = true;
                    } else if (current_agent_state != 2) {
                        lv_textarea_add_text(s_chat_history, "\n\n");
                        lv_textarea_add_text(s_chat_history, agent_result());
                    }
                    lv_textarea_add_text(s_chat_history, "\n");
                }
                lvgl_port_unlock();
            }
        }
    }
}
