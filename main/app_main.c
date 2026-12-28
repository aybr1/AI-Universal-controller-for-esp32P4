#include "app_ui.h"
#include "board.h"
#include "controller_runtime.h"
#include "controller_resources.h"
#include "c6_update.h"
#include "cloud.h"
#include "workspace.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_lvgl_port.h"
#include "nvs_flash.h"
#include "provisioning.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "controller";

static const char DEMO_SCRIPT[] =
    "print('MPY_READY')\n"
    "import _thread,time\n"
    "def worker():\n"
    "    time.sleep_ms(100)\n"
    "for i in range(5):\n"
    "    try:\n"
    "        _thread.start_new_thread(worker, ())\n"
    "        print('THREAD_START',i)\n"
    "    except RuntimeError:\n"
    "        print('THREAD_LIMIT',i)\n"
    "time.sleep_ms(200)\n"
    "print('MPY_DEMO_DONE')\n";

static const char SECURITY_SCRIPT[] =
    "import controller\n"
    "print('SECURITY_START')\n"
    "try:\n"
    "    controller.Pin(7, controller.OUT)\n"
    "except OSError:\n"
    "    print('RESERVED_PIN_BLOCKED')\n"
    "p = controller.Pin(20, controller.OUT)\n"
    "try:\n"
    "    controller.Pin(20, controller.OUT)\n"
    "except RuntimeError:\n"
    "    print('GPIO_CONFLICT_BLOCKED')\n"
    "p.on()\n"
    "p.off()\n"
    "p.close()\n"
    "print('GPIO_AUTHORIZED_OK')\n"
    "for path in ('../system/config/credentials.json', '/../system/config/credentials.json'):\n"
    "    try:\n"
    "        open(path, 'r')\n"
    "    except (ValueError, OSError):\n"
    "        print('PATH_ESCAPE_BLOCKED')\n"
    "try:\n"
    "    import machine\n"
    "except ImportError:\n"
    "    print('RAW_MACHINE_BLOCKED')\n"
    "try:\n"
    "    import uctypes\n"
    "except ImportError:\n"
    "    print('UCTYPES_BLOCKED')\n"
    "import traceback\n"
    "try:\n"
    "    int('bad')\n"
    "except Exception as e:\n"
    "    traceback.print_exception(e)\n"
    "print('TRACEBACK_OK')\n"
    "print(controller.memory())\n"
    "print('SECURITY_DONE')\n";

static const char PANEL_SCRIPT[] =
    "import panel\n"
    "p = panel.add(panel.LABEL, 'old')\n"
    "p.set_text('new')\n"
    "assert p.get_text() == 'new'\n"
    "s = panel.add(panel.SLIDER)\n"
    "s.set_value(37)\n"
    "assert s.get_value() == 37\n"
    "b = panel.add(panel.SWITCH)\n"
    "b.set_value(1)\n"
    "assert b.get_value() == 1\n"
    "i = panel.add(panel.INPUT, 'abc')\n"
    "assert i.get_text() == 'abc'\n"
    "d = panel.add(panel.DROPDOWN, 'one\\ntwo')\n"
    "d.set_value(1)\n"
    "assert d.get_value() == 1\n"
    "g = panel.add(panel.PROGRESS)\n"
    "g.set_value(60)\n"
    "assert g.get_value() == 60\n"
    "b = panel.add(panel.BUTTON, 'test')\n"
    "b.set_text('test2')\n"
    "assert b.get_text() == 'test2'\n"
    "panel.add(panel.LOG, 'log')\n"
    "panel.clear()\n"
    "print('PANEL_API_OK')\n";

static const char MEMORY_SCRIPT[] =
    "import gc\n"
    "try:\n"
    "    blocks = []\n"
    "    while True:\n"
    "        blocks.append(bytearray(512 * 1024))\n"
    "except MemoryError:\n"
    "    print('MEMORY_LIMIT_OK')\n"
    "del blocks\n"
    "gc.collect()\n"
    "print('NORMAL_AFTER_MEMORY')\n";

static void drain_python_output(void)
{
    app_ui_poll();
}

static void wait_for_idle(uint32_t max_iterations)
{
    for (uint32_t i = 0; i < max_iterations; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
        drain_python_output();
        if (i > 5 && controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
            return;
        }
    }
}

static void authorization_selftest(void)
{
    ESP_ERROR_CHECK(controller_authorization_set_level(CONTROLLER_AUTH_CAUTIOUS));
    ESP_ERROR_CHECK(controller_authorization_grant(20));
    ESP_ERROR_CHECK(controller_runtime_submit(
        "import controller\n"
        "p=controller.Pin(20,controller.OUT)\n"
        "p.on()\n"
        "print('CAUTIOUS_ONCE_OK')\n"
        "try:\n"
        "    p.off()\n"
        "except OSError:\n"
        "    print('CAUTIOUS_SECOND_BLOCKED')\n"
        "p.close()\n"));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_authorization_set_level(CONTROLLER_AUTH_NORMAL));
    ESP_ERROR_CHECK(controller_authorization_grant_mode(20, CONTROLLER_ACCESS_READ));
    ESP_ERROR_CHECK(controller_runtime_submit(
        "import controller\n"
        "try:\n"
        "    controller.Pin(20,controller.OUT)\n"
        "except OSError:\n"
        "    print('MODE_ESCALATION_BLOCKED')\n"));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_authorization_grant(20));
    ESP_ERROR_CHECK(controller_runtime_submit(
        "import controller\n"
        "p=controller.Pin(20,controller.OUT)\n"
        "p.on()\n"
        "p.off()\n"
        "print('NORMAL_REPEAT_OK')\n"));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_authorization_revoke(20));
    ESP_ERROR_CHECK(controller_runtime_submit(
        "import controller\n"
        "try:\n"
        "    p.on()\n"
        "except (OSError, RuntimeError):\n"
        "    print('REVOKE_ACTIVE_BLOCKED')\n"
        "try:\n"
        "    controller.Pin(20,controller.OUT)\n"
        "except OSError:\n"
        "    print('REVOKE_BLOCKED')\n"));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_authorization_set_level(CONTROLLER_AUTH_AUTONOMOUS));
    ESP_ERROR_CHECK(controller_runtime_submit(
        "import controller\n"
        "p=controller.Pin(28,controller.OUT)\n"
        "p.on()\n"
        "p.off()\n"
        "p.close()\n"
        "print('AUTONOMOUS_OK')\n"));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_authorization_revoke(28));
    ESP_ERROR_CHECK(controller_authorization_set_level(CONTROLLER_AUTH_NORMAL));
    ESP_ERROR_CHECK(controller_runtime_submit("print('AUTHORIZATION_DONE')\n"));
    wait_for_idle(20);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    cloud_config_init();
    ESP_LOGI(TAG, "AI universal controller hardware baseline");
    ESP_LOGI(TAG, "PSRAM size: %u bytes", (unsigned)esp_psram_get_size());
    ESP_LOGI(TAG, "Reset reason: %d", (int)esp_reset_reason());
    ESP_ERROR_CHECK(board_display_init());
    ret = board_touch_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Touch unavailable: %s; continuing without touch input", esp_err_to_name(ret));
    }

    ret = board_audio_init();
    if (ret == ESP_OK) {
        board_audio_record_probe();
    } else {
        ESP_LOGW(TAG, "Audio unavailable: %s", esp_err_to_name(ret));
    }

    ret = board_sdcard_mount();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SD card unavailable: %s; maintenance UI remains active", esp_err_to_name(ret));
    }
    ret = board_internal_mount();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Internal storage unavailable: %s", esp_err_to_name(ret));
    }

    ESP_ERROR_CHECK(board_lvgl_init());

    ret = board_wifi_scan();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "C6 WiFi scan unavailable: %s", esp_err_to_name(ret));
    } else {
        ret = c6_update_if_needed();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "C6 update not completed: %s", esp_err_to_name(ret));
        }
    }

    app_ui_init();

    ESP_LOGI(TAG, "Internal free: %u, PSRAM free: %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    ESP_ERROR_CHECK(controller_runtime_start());
    controller_resources_init();
    controller_runtime_grant_test_resource();
    ESP_ERROR_CHECK(controller_runtime_submit(DEMO_SCRIPT));
    wait_for_idle(100);

    ESP_ERROR_CHECK(controller_runtime_submit("while True:\n    pass\n"));
    vTaskDelay(pdMS_TO_TICKS(250));
    esp_err_t stop_result = controller_runtime_stop(1000);
    ESP_LOGI(TAG, "Infinite-loop stop result: %s", esp_err_to_name(stop_result));
    ESP_ERROR_CHECK(stop_result);
    ESP_ERROR_CHECK(controller_runtime_submit("print('MPY_RESTART_OK')\n"));
    wait_for_idle(10);

    ESP_ERROR_CHECK(controller_runtime_submit(SECURITY_SCRIPT));
    wait_for_idle(100);
    authorization_selftest();

    ESP_ERROR_CHECK(controller_runtime_submit("while True:\n        print('FLOOD')\n"));
    vTaskDelay(pdMS_TO_TICKS(250));
    stop_result = controller_runtime_stop(1000);
    ESP_LOGI(TAG, "Print-flood stop result: %s, dropped=%lu", esp_err_to_name(stop_result),
             (unsigned long)controller_runtime_dropped_bytes());
    ESP_ERROR_CHECK(stop_result);

    ESP_ERROR_CHECK(controller_runtime_submit(MEMORY_SCRIPT));
    wait_for_idle(100);
    ESP_ERROR_CHECK(controller_runtime_submit("print('M1_SELFTEST_DONE')\n"));
    wait_for_idle(10);

    ESP_ERROR_CHECK(workspace_run_selftest());
    ESP_ERROR_CHECK(controller_runtime_submit("import os,sys\nprint('VFS_DEBUG', os.getcwd(), os.listdir(), sys.path)\nprint('DRIVER_TEXT', open('driver.py').read())\n"));
    wait_for_idle(10);
    ESP_ERROR_CHECK(controller_runtime_run_file("/main.py"));
    wait_for_idle(20);
    ESP_ERROR_CHECK(controller_runtime_submit(PANEL_SCRIPT));
    wait_for_idle(30);
    provisioning_start();
    esp_err_t autostart_result = workspace_try_autostart();
    if (autostart_result != ESP_OK) {
        ESP_LOGW(TAG, "Autostart not completed: %s", esp_err_to_name(autostart_result));
    }

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        drain_python_output();
    }
}
