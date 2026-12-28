#include "provisioning.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_ui.h"
#include "board.h"
#include "cJSON.h"
#include "cloud.h"
#include "controller_runtime.h"
#include "controller_resources.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "resource_installer.h"
#include "workspace.h"

#define COMMAND_LIMIT 2048
#define PROVISION_TASK_STACK_BYTES 16384
static const char *TAG = "provision";
static StaticTask_t s_provisioning_task_tcb;
static EXT_RAM_BSS_ATTR StackType_t s_provisioning_task_stack[PROVISION_TASK_STACK_BYTES / sizeof(StackType_t)];

static esp_err_t write_config(const char *path, const char *data)
{
    cJSON *root = cJSON_Parse(data);
    if (!root) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON_Delete(root);
    char parent[128];
    snprintf(parent, sizeof(parent), "%s", path);
    char *slash = strrchr(parent, '/');
    if (!slash) {
        return ESP_ERR_INVALID_ARG;
    }
    *slash = '\0';
    mkdir("/sdcard/system", 0775);
    mkdir(parent, 0775);
    char temp[160];
    char backup[160];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    FILE *file = fopen(temp, "wb");
    if (!file) {
        return ESP_FAIL;
    }
    size_t len = strlen(data);
    esp_err_t ret = fwrite(data, 1, len, file) == len && fflush(file) == 0 && fsync(fileno(file)) == 0 ? ESP_OK : ESP_FAIL;
    if (fclose(file) != 0) {
        ret = ESP_FAIL;
    }
    if (ret != ESP_OK) {
        remove(temp);
        return ret;
    }
    bool original = access(path, F_OK) == 0;
    if (original) {
        remove(backup);
        if (rename(path, backup) != 0) {
            remove(temp);
            return ESP_FAIL;
        }
    }
    if (rename(temp, path) != 0) {
        remove(temp);
        if (original) {
            rename(backup, path);
        }
        return ESP_FAIL;
    }
    if (original) {
        remove(backup);
    }
    return ESP_OK;
}

static void respond(const char *operation, esp_err_t ret)
{
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "%s OK", operation);
    } else {
        ESP_LOGW(TAG, "%s FAILED %s", operation, esp_err_to_name(ret));
    }
}

static void handle_command(char *line)
{
    char *space = strchr(line, ' ');
    char *argument = "";
    if (space) {
        *space = '\0';
        argument = space + 1;
    }
    esp_err_t ret = ESP_ERR_NOT_SUPPORTED;
    if (!strcmp(line, "PING")) {
        ret = ESP_OK;
    } else if (!strcmp(line, "PROVISION_CREDENTIALS") && board_sdcard_mounted()) {
        ret = write_config("/sdcard/system/config/credentials.json", argument);
    } else if (!strcmp(line, "PROVISION_WIFI") && board_sdcard_mounted()) {
        ret = write_config("/sdcard/system/config/wifi.json", argument);
    } else if (!strcmp(line, "INSTALL_RESOURCES")) {
        ret = resource_install_missing();
    } else if (!strcmp(line, "FORMAT_SD")) {
        ret = board_sdcard_format();
    } else if (!strcmp(line, "WORKSPACE")) {
        ret = workspace_activate(argument);
    } else if (!strcmp(line, "CREATE_PROJECT")) {
        ret = workspace_create(argument);
    } else if (!strcmp(line, "COPY_WORKSPACE")) {
        ret = workspace_copy(argument);
    } else if (!strcmp(line, "DELETE_PROJECT")) {
        ret = workspace_delete(argument);
    } else if (!strcmp(line, "WRITE_FILE")) {
        char *content = strchr(argument, ' ');
        if (!content) {
            ret = ESP_ERR_INVALID_ARG;
        } else {
            *content = '\0';
            ++content;
            ret = workspace_write_relative(argument, content);
        }
    } else if (!strcmp(line, "DELETE_FILE")) {
        ret = workspace_remove_relative(argument);
    } else if (!strcmp(line, "RUN")) {
        if (!argument[0] || strstr(argument, "..") || strchr(argument, '\\')) {
            ret = ESP_ERR_INVALID_ARG;
        } else {
            char path[128];
            snprintf(path, sizeof(path), "/%s", argument[0] == '/' ? argument + 1 : argument);
            ret = controller_runtime_run_file(path);
        }
    } else if (!strcmp(line, "STOP")) {
        ret = controller_runtime_stop(2000);
    } else if (!strcmp(line, "RESET")) {
        ret = controller_runtime_reset(2000);
    } else if (!strcmp(line, "UI_PAGE")) {
        ret = app_ui_test_open_page(argument);
    } else if (!strcmp(line, "AGENT")) {
        ret = agent_start(argument);
    } else if (!strcmp(line, "NEW_SESSION")) {
        ret = agent_new_session();
    } else if (!strcmp(line, "OPEN_SESSION")) {
        ret = agent_switch_session(argument);
    } else if (!strcmp(line, "RENAME_SESSION")) {
        ret = agent_rename_session(argument);
    } else if (!strcmp(line, "DELETE_SESSION")) {
        ret = agent_delete_session(argument);
    } else if (!strcmp(line, "COMPACT_SESSION")) {
        ret = agent_compact_start();
    } else if (!strcmp(line, "SESSIONS")) {
        char sessions[4096];
        ret = agent_list_sessions(sessions, sizeof(sessions));
        if (ret == ESP_OK) {
            char *history = agent_history_text();
            ESP_LOGI(TAG, "SESSIONS_CURRENT %s AGENT_STATE %d HISTORY_BYTES %u\n%s", agent_session_id(), agent_state(),
                     history ? (unsigned)strlen(history) : 0, sessions);
            free(history);
        }
    } else if (!strcmp(line, "SESSION_HISTORY")) {
        char *history = agent_history_text();
        if (!history) {
            ret = ESP_ERR_NO_MEM;
        } else {
            ESP_LOGI(TAG, "SESSION_HISTORY_BEGIN\n%s\nSESSION_HISTORY_END", history);
            free(history);
            ret = ESP_OK;
        }
    } else if (!strcmp(line, "AGENT_MODE")) {
        ret = agent_set_mode(atoi(argument));
    } else if (!strcmp(line, "AGENT_CANCEL")) {
        ret = agent_cancel();
    } else if (!strcmp(line, "STREAM_SELFTEST")) {
        ret = cloud_stream_selftest();
    } else if (!strcmp(line, "WIFI_TEST")) {
        cloud_config_t config;
        ret = cloud_config_load(&config);
        if (ret == ESP_OK) {
            ret = board_wifi_connect(config.ssid, config.password);
        }
        cloud_config_clear(&config);
    } else if (!strcmp(line, "SEARCH_TEST")) {
        cloud_config_t config;
        char *raw = NULL;
        ret = cloud_config_load(&config);
        if (ret == ESP_OK && cloud_config_has_wifi(&config)) {
            ret = board_wifi_connect(config.ssid, config.password);
        }
        if (ret == ESP_OK) {
            ret = cloud_search(&config, "ESP32-P4 ESP-IDF documentation", &raw);
        }
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "SEARCH_RESULT %s", raw);
        } else {
            ESP_LOGW(TAG, "SEARCH_ERROR %s", cloud_last_error());
        }
        free(raw);
        cloud_config_clear(&config);
    } else if (!strcmp(line, "FETCH_TEST")) {
        cloud_config_t config;
        char *raw = NULL;
        ret = cloud_config_load(&config);
        if (ret == ESP_OK && cloud_config_has_wifi(&config)) {
            ret = board_wifi_connect(config.ssid, config.password);
        }
        if (ret == ESP_OK) {
            ret = cloud_fetch(&config, "https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/index.html", &raw);
        }
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "FETCH_RESULT_LENGTH %u", (unsigned)strlen(raw));
        } else {
            ESP_LOGW(TAG, "FETCH_ERROR %s", cloud_last_error());
        }
        free(raw);
        cloud_config_clear(&config);
    } else if (!strcmp(line, "ASR")) {
        app_ui_asr_toggle();
        ret = ESP_OK;
    } else if (!strcmp(line, "AI_TEST")) {
        ret = controller_runtime_submit(
            "import ai\n"
            "try:\n"
            "    print('PROGRAM_AI_ANSWER', ai.ask('Reply with exactly DEVICE_AI_OK'))\n"
            "except Exception as e:\n"
            "    print('PROGRAM_AI_ERROR', type(e).__name__)\n");
    } else if (!strcmp(line, "HARDWARE_TEST")) {
        ret = controller_runtime_submit(
            "import controller,time\n"
            "p=controller.Pin(20,controller.OUT)\n"
            "p.on()\n"
            "p.off()\n"
            "assert p.value() == 0\n"
            "try:\n"
            "    controller.PWM(20)\n"
            "except RuntimeError:\n"
            "    print('PWM_CONFLICT_BLOCKED')\n"
            "p.close()\n"
            "pwm=controller.PWM(20,1000,0)\n"
            "assert 900 <= pwm.freq() <= 1100\n"
            "assert pwm.duty() == 0\n"
            "pwm.duty(512)\n"
            "time.sleep_ms(5)\n"
            "assert pwm.duty() == 512\n"
            "pwm.duty_u16(0)\n"
            "pwm.close()\n"
            "adc=controller.ADC(49)\n"
            "print('ADC_SAMPLE',adc.read(4))\n"
            "adc.close()\n"
            "bus=controller.I2C(timeout=5)\n"
            "print('I2C_SCAN',bus.scan())\n"
            "try:\n"
            "    bus.readfrom(0x08,1)\n"
            "except (OSError,RuntimeError):\n"
            "    print('I2C_NACK_HANDLED')\n"
            "bus.close()\n"
            "spi=controller.SPI()\n"
            "assert len(spi.transfer(b'\\x00')) == 1\n"
            "spi.close()\n"
            "serial=controller.UART(1)\n"
            "assert serial.any() >= 0\n"
            "assert serial.read(0) == b''\n"
            "assert serial.write(b'') == 0\n"
            "serial.close()\n"
            "try:\n"
            "    controller.ADC(28)\n"
            "except ValueError:\n"
            "    print('ADC_CAPABILITY_BLOCKED')\n"
            "peripheral=controller.PWM(20,1000,0)\n"
            "print('HARDWARE_API_OK')\n");
    } else if (!strcmp(line, "HARDWARE_REVOKE_TEST")) {
        ret = controller_runtime_submit(
            "import controller\n"
            "try:\n"
            "    peripheral.duty(512)\n"
            "except (OSError,RuntimeError):\n"
            "    print('REVOKE_PWM_BLOCKED')\n");
    } else if (!strcmp(line, "COMBO_LOAD_START")) {
        ret = controller_runtime_submit(
            "import panel,time\n"
            "label=panel.add(panel.LABEL, 'starting')\n"
            "count=0\n"
            "print('COMBO_PANEL_READY')\n"
            "while True:\n"
            "    count += 1\n"
            "    label.set_text('Sample ' + str(count))\n"
            "    print('COMBO_TICK', count)\n"
            "    time.sleep_ms(100)\n");
    } else if (!strcmp(line, "AI_CANCEL_TEST")) {
        ret = controller_runtime_submit(
            "import ai,_thread,time\n"
            "def cancel_request():\n"
            "    time.sleep_ms(500)\n"
            "    ai.cancel_all()\n"
            "_thread.start_new_thread(cancel_request, ())\n"
            "try:\n"
            "    print('AI_CANCEL_RESULT', ai.ask('Write a detailed technical explanation'))\n"
            "except RuntimeError as e:\n"
            "    print('AI_CANCELLED', str(e))\n");
    } else if (!strcmp(line, "AUTH_LEVEL")) {
        ret = controller_authorization_set_level(atoi(argument));
    } else if (!strcmp(line, "GRANT")) {
        ret = controller_authorization_grant(atoi(argument));
    } else if (!strcmp(line, "REVOKE")) {
        ret = controller_authorization_revoke(atoi(argument));
    } else if (!strcmp(line, "AUTOSTART_ON")) {
        ret = workspace_set_autostart(true);
    } else if (!strcmp(line, "AUTOSTART_OFF")) {
        ret = workspace_set_autostart(false);
    } else if (!strcmp(line, "CONFIG_STATUS")) {
        cloud_config_t config;
        ret = cloud_config_load(&config);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "CONFIG_STATUS allow=%d max=%d model=%s", config.allow_program_ai,
                     config.max_program_ai_calls, config.model);
        }
        cloud_config_clear(&config);
    } else if (!strcmp(line, "AI_SESSION_TEST")) {
        ret = controller_runtime_submit(
            "import ai\n"
            "try:\n"
            "    s=ai.Session('Remember the number 42 and answer briefly')\n"
            "    print('AI_SESSION_1', s.ask('What number should you remember?'))\n"
            "    print('AI_SESSION_2', s.ask('Repeat the number'))\n"
            "    print('AI_SINGLE', ai.ask('Reply with exactly SINGLE_OK'))\n"
            "    print('AI_FOURTH', ai.ask('Reply with exactly FOURTH_OK'))\n"
            "    print('AI_CALLS_BEFORE_LIMIT', ai.calls())\n"
            "    try:\n"
            "        s.ask('This must exceed the configured limit')\n"
            "    except RuntimeError:\n"
            "        print('PROGRAM_AI_LIMIT_OK')\n"
            "    s.close()\n"
            "except Exception as e:\n"
            "    print('AI_SESSION_ERROR', type(e).__name__)\n");
    } else if (!strcmp(line, "SNAPSHOT")) {
        ret = workspace_snapshot_create("usb-test");
    } else if (!strcmp(line, "RESTORE")) {
        ret = workspace_snapshot_restore(argument[0] ? argument : "usb-test");
    } else if (!strcmp(line, "WORKSPACE_ORDER")) {
        char list[4096];
        ret = workspace_list_ordered(list, sizeof(list), atoi(argument));
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "WORKSPACE_ORDER\n%sWORKSPACE_ORDER OK", list);
        }
        return;
    } else if (!strcmp(line, "ORDER_STATUS")) {
        uint64_t created = 0;
        uint64_t modified = 0;
        const char *name = argument[0] ? argument : workspace_name();
        ret = workspace_order_status(name, &created, &modified);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "ORDER_STATUS %s created=%llu modified=%llu ORDER_STATUS OK", name,
                     (unsigned long long)created, (unsigned long long)modified);
        }
        return;
    } else if (!strcmp(line, "MEM")) {
        ESP_LOGI(TAG, "MEM internal=%u internal_min=%u internal_largest=%u integrity=%d psram=%u psram_min=%u MEM OK",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                 heap_caps_check_integrity(MALLOC_CAP_INTERNAL, true),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
        return;
    }
    respond(line, ret);
}

static void provisioning_task(void *arg)
{
    (void)arg;
    char line[COMMAND_LIMIT];
    size_t used = 0;
    ESP_LOGI(TAG, "PROVISION_READY");
    for (;;) {
        uint8_t data[128];
        int count = usb_serial_jtag_read_bytes(data, sizeof(data), pdMS_TO_TICKS(50));
        for (int i = 0; i < count; ++i) {
            char c = data[i];
            if (c == '\r' || c == '\n') {
                if (used) {
                    line[used] = '\0';
                    handle_command(line);
                    used = 0;
                }
            } else if ((unsigned char)c >= 32) {
                if (used + 1 < sizeof(line)) {
                    line[used++] = c;
                } else {
                    used = 0;
                    ESP_LOGW(TAG, "COMMAND_TOO_LONG");
                }
            }
        }
    }
}

void provisioning_start(void)
{
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        esp_err_t ret = usb_serial_jtag_driver_install(&config);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "USB driver install failed: %s", esp_err_to_name(ret));
            return;
        }
    }
    TaskHandle_t task = xTaskCreateStaticPinnedToCore(provisioning_task, "provision", PROVISION_TASK_STACK_BYTES,
                                                      NULL, 3, s_provisioning_task_stack, &s_provisioning_task_tcb, 0);
    if (!task) {
        ESP_LOGE(TAG, "USB provisioning task creation failed");
    }
}
