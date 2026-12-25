#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CONTROLLER_RUNTIME_IDLE,
    CONTROLLER_RUNTIME_STARTING,
    CONTROLLER_RUNTIME_RUNNING,
    CONTROLLER_RUNTIME_STOPPING,
    CONTROLLER_RUNTIME_ERROR,
} controller_runtime_state_t;

esp_err_t controller_runtime_start(void);
esp_err_t controller_runtime_submit(const char *source);
esp_err_t controller_runtime_run_file(const char *path);
esp_err_t controller_runtime_request_stop(void);
esp_err_t controller_runtime_request_reset(void);
esp_err_t controller_runtime_stop(uint32_t timeout_ms);
esp_err_t controller_runtime_reset(uint32_t timeout_ms);
controller_runtime_state_t controller_runtime_get_state(void);
const char *controller_runtime_workspace(void);
size_t controller_runtime_read_output(char *buffer, size_t size);
size_t controller_runtime_read_agent_output(char *buffer, size_t size);
uint32_t controller_runtime_dropped_bytes(void);

#ifdef __cplusplus
}
#endif
