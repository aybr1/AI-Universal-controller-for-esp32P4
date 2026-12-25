#include "board.h"
#include "app_ui.h"
#include "controller_runtime.h"
#include "workspace.h"
#include "controller_resources.h"

#include <stdlib.h>
#include <string.h>

#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "extmod/vfs.h"
#include "extmod/vfs_posix.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "py/cstack.h"
#include "py/gc.h"
#include "py/mphal.h"
#include "py/mpstate.h"
#include "py/mpthread.h"
#include "py/runtime.h"
#include "shared/runtime/pyexec.h"

#define OUTPUT_CAPACITY (16 * 1024)
#define COMMAND_QUEUE_LEN 4

static const char *TAG = "mp_runtime";
static QueueHandle_t s_commands;
static TaskHandle_t s_task;
static StaticTask_t s_runtime_task_tcb;
static EXT_RAM_BSS_ATTR StackType_t s_runtime_task_stack[MICROPY_TASK_STACK_SIZE / sizeof(StackType_t)];
static volatile controller_runtime_state_t s_state = CONTROLLER_RUNTIME_IDLE;
static char s_runtime_workspace[64] = "selftest";
static volatile bool s_stop_requested;
static char s_output[OUTPUT_CAPACITY];
static size_t s_output_head;
static size_t s_output_used;
static uint32_t s_output_dropped;
static char s_agent_output[OUTPUT_CAPACITY];
static size_t s_agent_output_head;
static size_t s_agent_output_used;
static portMUX_TYPE s_output_lock = portMUX_INITIALIZER_UNLOCKED;

void *esp_native_code_commit(void *buf, size_t len, void *reloc)
{
    (void)buf;
    (void)len;
    (void)reloc;
    return NULL;
}

void nlr_jump_fail(void *val)
{
    ESP_LOGE(TAG, "unrecoverable interpreter jump: %p", val);
    s_state = CONTROLLER_RUNTIME_ERROR;
    esp_restart();
}

void controller_runtime_output_write(const char *data, size_t len)
{
    portENTER_CRITICAL(&s_output_lock);
    for (size_t i = 0; i < len; ++i) {
        if (s_output_used == OUTPUT_CAPACITY) {
            s_output_head = (s_output_head + 1) % OUTPUT_CAPACITY;
            --s_output_used;
            ++s_output_dropped;
        }
        size_t tail = (s_output_head + s_output_used) % OUTPUT_CAPACITY;
        s_output[tail] = data[i];
        ++s_output_used;
        if (s_agent_output_used == OUTPUT_CAPACITY) {
            s_agent_output_head = (s_agent_output_head + 1) % OUTPUT_CAPACITY;
            --s_agent_output_used;
        }
        size_t agent_tail = (s_agent_output_head + s_agent_output_used) % OUTPUT_CAPACITY;
        s_agent_output[agent_tail] = data[i];
        ++s_agent_output_used;
    }
    portEXIT_CRITICAL(&s_output_lock);
}

size_t controller_runtime_read_output(char *buffer, size_t size)
{
    if (size == 0) {
        return 0;
    }
    portENTER_CRITICAL(&s_output_lock);
    size_t count = s_output_used < size - 1 ? s_output_used : size - 1;
    for (size_t i = 0; i < count; ++i) {
        buffer[i] = s_output[s_output_head];
        s_output_head = (s_output_head + 1) % OUTPUT_CAPACITY;
    }
    s_output_used -= count;
    buffer[count] = '\0';
    portEXIT_CRITICAL(&s_output_lock);
    return count;
}

size_t controller_runtime_read_agent_output(char *buffer, size_t size)
{
    if (size == 0) {
        return 0;
    }
    portENTER_CRITICAL(&s_output_lock);
    size_t count = s_agent_output_used < size - 1 ? s_agent_output_used : size - 1;
    for (size_t i = 0; i < count; ++i) {
        buffer[i] = s_agent_output[s_agent_output_head];
        s_agent_output_head = (s_agent_output_head + 1) % OUTPUT_CAPACITY;
    }
    s_agent_output_used -= count;
    buffer[count] = '\0';
    portEXIT_CRITICAL(&s_output_lock);
    return count;
}

uint32_t controller_runtime_dropped_bytes(void)
{
    return s_output_dropped;
}

controller_runtime_state_t controller_runtime_get_state(void)
{
    return s_state;
}

const char *controller_runtime_workspace(void)
{
    return s_runtime_workspace;
}

static void runtime_cleanup(void)
{
    extern void modai_reap(void);
    modai_reap();
    app_ui_panel_reset();
    controller_resources_cleanup();
    mp_thread_deinit();
    gc_sweep_all();
    mp_deinit();
}

static void runtime_mount_workspace(void)
{
    const char *root = workspace_root();
    mp_obj_t vfs = mp_call_function_1(MP_OBJ_FROM_PTR(&mp_type_vfs_posix), mp_obj_new_str(root, strlen(root)));
    mp_vfs_mount_and_chdir_protected(vfs, MP_OBJ_NEW_QSTR(MP_QSTR__slash_));
    mp_obj_list_append(mp_sys_path, MP_OBJ_NEW_QSTR(MP_QSTR__slash_));
}

static void runtime_task(void *arg)
{
    (void)arg;
    mp_main_task_handle = xTaskGetCurrentTaskHandle();
    void *heap = heap_caps_malloc(MICROPY_GC_INITIAL_HEAP_SIZE, MALLOC_CAP_SPIRAM);
    if (!heap) {
        ESP_LOGE(TAG, "unable to allocate Python heap");
        s_state = CONTROLLER_RUNTIME_ERROR;
        vTaskDelete(NULL);
    }

    uint32_t sp = (uint32_t)esp_cpu_get_sp();
    mp_thread_init((void *)sp, MICROPY_TASK_STACK_SIZE / sizeof(uintptr_t));
    mp_cstack_init_with_top((void *)sp, MICROPY_TASK_STACK_SIZE);
    gc_init(heap, (uint8_t *)heap + MICROPY_GC_INITIAL_HEAP_SIZE);
    mp_init();
    runtime_mount_workspace();
    s_state = CONTROLLER_RUNTIME_IDLE;

    char *source;
    while (xQueueReceive(s_commands, &source, portMAX_DELAY)) {
        s_stop_requested = false;
        s_state = CONTROLLER_RUNTIME_RUNNING;
        int result;
        bool file_run = strncmp(source, "@file:", 6) == 0;
        if (file_run) {
            result = pyexec_file(source + 6);
        } else {
            vstr_t code = {strlen(source) + 1, strlen(source), source, true};
            result = pyexec_vstr(&code, true);
        }
        free(source);
        if (s_stop_requested) {
            ESP_LOGW(TAG, "execution interrupted; resetting interpreter");
        } else if (result != PYEXEC_NORMAL_EXIT) {
            ESP_LOGW(TAG, "execution result: %d", result);
        }
        if (s_stop_requested || result != PYEXEC_NORMAL_EXIT || file_run) {
            runtime_cleanup();
            gc_init(heap, (uint8_t *)heap + MICROPY_GC_INITIAL_HEAP_SIZE);
            mp_init();
            runtime_mount_workspace();
        }
        s_state = CONTROLLER_RUNTIME_IDLE;
        xTaskNotifyGive(mp_main_task_handle);
    }
}

esp_err_t controller_runtime_start(void)
{
    if (s_task) {
        return ESP_OK;
    }
    s_commands = xQueueCreate(COMMAND_QUEUE_LEN, sizeof(char *));
    if (!s_commands) {
        return ESP_ERR_NO_MEM;
    }
    s_state = CONTROLLER_RUNTIME_STARTING;
    s_task = xTaskCreateStaticPinnedToCore(runtime_task, "mp_runtime", MICROPY_TASK_STACK_SIZE, NULL, 3,
                                           s_runtime_task_stack, &s_runtime_task_tcb, 1);
    if (!s_task) {
        vQueueDelete(s_commands);
        s_commands = NULL;
        s_state = CONTROLLER_RUNTIME_ERROR;
        return ESP_ERR_NO_MEM;
    }
    for (uint32_t i = 0; i < 200 && s_state == CONTROLLER_RUNTIME_STARTING; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return s_state == CONTROLLER_RUNTIME_ERROR ? ESP_FAIL : ESP_OK;
}

esp_err_t controller_runtime_submit(const char *source)
{
    if (!s_commands || !source || s_state == CONTROLLER_RUNTIME_ERROR) {
        return ESP_ERR_INVALID_STATE;
    }
    char *copy = strdup(source);
    if (!copy) {
        return ESP_ERR_NO_MEM;
    }
    controller_runtime_state_t previous = s_state;
    if (previous == CONTROLLER_RUNTIME_IDLE) {
        s_state = CONTROLLER_RUNTIME_STARTING;
    }
    if (xQueueSend(s_commands, &copy, 0) != pdTRUE) {
        s_state = previous;
        free(copy);
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

esp_err_t controller_runtime_run_file(const char *path)
{
    if (!path) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strncmp(workspace_root(), BOARD_SD_MOUNT_POINT "/", sizeof(BOARD_SD_MOUNT_POINT)) == 0) {
        esp_err_t ret = board_sdcard_prepare();
        if (ret != ESP_OK) {
            return ret;
        }
    }
    if (s_state != CONTROLLER_RUNTIME_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(s_runtime_workspace, sizeof(s_runtime_workspace), "%s", workspace_name());
    size_t len = strlen(path) + 7;
    char *command = malloc(len);
    if (!command) {
        return ESP_ERR_NO_MEM;
    }
    snprintf(command, len, "@file:%s", path);
    esp_err_t ret = controller_runtime_submit(command);
    free(command);
    return ret;
}

esp_err_t controller_runtime_request_stop(void)
{
    if (!s_task || s_state == CONTROLLER_RUNTIME_IDLE) {
        return ESP_OK;
    }
    s_state = CONTROLLER_RUNTIME_STOPPING;
    s_stop_requested = true;
    mp_sched_keyboard_interrupt();
    mp_hal_wake_main_task();
    return ESP_OK;
}

esp_err_t controller_runtime_stop(uint32_t timeout_ms)
{
    esp_err_t ret = controller_runtime_request_stop();
    if (ret != ESP_OK) {
        return ret;
    }
    uint32_t elapsed = 0;
    while (s_state != CONTROLLER_RUNTIME_IDLE && elapsed < timeout_ms) {
        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }
    return s_state == CONTROLLER_RUNTIME_IDLE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t controller_runtime_request_reset(void)
{
    if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
        return controller_runtime_submit("raise SystemExit\n");
    }
    return controller_runtime_request_stop();
}

esp_err_t controller_runtime_reset(uint32_t timeout_ms)
{
    if (controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
        esp_err_t ret = controller_runtime_submit("raise SystemExit\n");
        if (ret != ESP_OK) {
            return ret;
        }
    } else {
        esp_err_t ret = controller_runtime_stop(timeout_ms);
        if (ret != ESP_OK) {
            return ret;
        }
    }
    uint32_t elapsed = 0;
    while (controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE && elapsed < timeout_ms) {
        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }
    return controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE ? ESP_OK : ESP_ERR_TIMEOUT;
}
