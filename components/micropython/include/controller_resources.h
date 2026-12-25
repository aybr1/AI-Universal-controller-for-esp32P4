#pragma once

#include <stddef.h>

#include "esp_err.h"

typedef enum {
    CONTROLLER_AUTH_CAUTIOUS,
    CONTROLLER_AUTH_NORMAL,
    CONTROLLER_AUTH_AUTONOMOUS,
} controller_auth_level_t;

void controller_runtime_grant_test_resource(void);
void controller_resources_cleanup(void);
void controller_resources_workspace_changed(void);
esp_err_t controller_gpio_set(int pin, int value);
esp_err_t controller_authorization_set_level(int level);
int controller_authorization_level(void);
esp_err_t controller_authorization_grant(int pin);
esp_err_t controller_authorization_revoke(int pin);
void controller_authorization_status(char *buffer, size_t size);
void controller_runtime_resource_status(char *buffer, size_t size);
