#include <stdio.h>
#include <string.h>

#include "controller_resources.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "py/mperrno.h"
#include "py/obj.h"
#include "py/runtime.h"

#define CONTROLLER_PIN_COUNT 54

typedef struct {
    mp_obj_base_t base;
    gpio_num_t pin;
    bool output;
    bool open;
} controller_pin_obj_t;

static void *s_pin_owners[CONTROLLER_PIN_COUNT];
static bool s_grants[CONTROLLER_PIN_COUNT];
static bool s_denied[CONTROLLER_PIN_COUNT];
static uint8_t s_confirmations[CONTROLLER_PIN_COUNT];
static controller_auth_level_t s_auth_level = CONTROLLER_AUTH_NORMAL;

static bool controller_pin_allowed(gpio_num_t pin)
{
    return pin == GPIO_NUM_2 || pin == GPIO_NUM_3;
}

static bool resource_access(int pin, bool output)
{
    if (pin < 0 || pin >= CONTROLLER_PIN_COUNT || !controller_pin_allowed(pin) || s_denied[pin]) {
        return false;
    }
    if (s_auth_level == CONTROLLER_AUTH_AUTONOMOUS) {
        return true;
    }
    if (!s_grants[pin]) {
        return false;
    }
    if (output && s_auth_level == CONTROLLER_AUTH_CAUTIOUS) {
        if (!s_confirmations[pin]) {
            return false;
        }
        --s_confirmations[pin];
    }
    return true;
}

void controller_runtime_grant_test_resource(void)
{
    s_grants[GPIO_NUM_2] = true;
    s_denied[GPIO_NUM_2] = false;
    s_confirmations[GPIO_NUM_2] = 1;
}

void controller_resources_workspace_changed(void)
{
    memset(s_grants, 0, sizeof(s_grants));
    memset(s_denied, 0, sizeof(s_denied));
    memset(s_confirmations, 0, sizeof(s_confirmations));
}

esp_err_t controller_authorization_set_level(int level)
{
    if (level < CONTROLLER_AUTH_CAUTIOUS || level > CONTROLLER_AUTH_AUTONOMOUS) {
        return ESP_ERR_INVALID_ARG;
    }
    s_auth_level = level;
    memset(s_grants, 0, sizeof(s_grants));
    memset(s_confirmations, 0, sizeof(s_confirmations));
    return ESP_OK;
}

int controller_authorization_level(void)
{
    return s_auth_level;
}

esp_err_t controller_authorization_grant(int pin)
{
    if (pin < 0 || pin >= CONTROLLER_PIN_COUNT || !controller_pin_allowed(pin)) {
        return ESP_ERR_INVALID_ARG;
    }
    s_denied[pin] = false;
    s_grants[pin] = true;
    s_confirmations[pin] = 1;
    return ESP_OK;
}

esp_err_t controller_authorization_revoke(int pin)
{
    if (pin < 0 || pin >= CONTROLLER_PIN_COUNT || !controller_pin_allowed(pin)) {
        return ESP_ERR_INVALID_ARG;
    }
    s_grants[pin] = false;
    s_denied[pin] = true;
    s_confirmations[pin] = 0;
    if (s_pin_owners[pin]) {
        gpio_set_direction(pin, GPIO_MODE_INPUT);
    }
    return ESP_OK;
}

void controller_authorization_status(char *buffer, size_t size)
{
    static const char *levels[] = {"cautious", "normal", "autonomous"};
    snprintf(buffer, size,
             "Level: %s\nGPIO2: %s confirmations=%u\nGPIO3: %s confirmations=%u\nOther GPIO: reserved\nStop state: input\n",
             levels[s_auth_level],
             s_denied[2] ? "revoked" : (s_auth_level == CONTROLLER_AUTH_AUTONOMOUS || s_grants[2]) ? "authorized" : "unauthorized",
             s_confirmations[2],
             s_denied[3] ? "revoked" : (s_auth_level == CONTROLLER_AUTH_AUTONOMOUS || s_grants[3]) ? "authorized" : "unauthorized",
             s_confirmations[3]);
}

void controller_runtime_resource_status(char *buffer, size_t size)
{
    const controller_pin_obj_t *pin2 = s_pin_owners[2];
    const controller_pin_obj_t *pin3 = s_pin_owners[3];
    snprintf(buffer, size, "GPIO2  %s · %s\nGPIO3  %s · %s\n其他 GPIO · 系统保留",
             pin2 ? (pin2->output ? "输出" : "输入读取") : "空闲", pin2 ? "已占用" : "未占用",
             pin3 ? (pin3->output ? "输出" : "输入读取") : "空闲", pin3 ? "已占用" : "未占用");
}

esp_err_t controller_gpio_set(int pin, int value)
{
    if (!resource_access(pin, true)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_pin_owners[pin] && s_pin_owners[pin] != (void *)1) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_pin_owners[pin]) {
        esp_err_t ret = gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        if (ret != ESP_OK) {
            return ret;
        }
        s_pin_owners[pin] = (void *)1;
    }
    return gpio_set_level(pin, value != 0);
}

void controller_resources_cleanup(void)
{
    for (int pin = 0; pin < CONTROLLER_PIN_COUNT; ++pin) {
        if (s_pin_owners[pin]) {
            gpio_set_direction(pin, GPIO_MODE_INPUT);
            s_pin_owners[pin] = NULL;
        }
    }
}

static mp_obj_t controller_pin_close(mp_obj_t self_in)
{
    controller_pin_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->open) {
        gpio_set_direction(self->pin, GPIO_MODE_INPUT);
        s_pin_owners[self->pin] = NULL;
        self->open = false;
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(controller_pin_close_obj, controller_pin_close);

static mp_obj_t controller_pin_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args)
{
    (void)n_kw;
    mp_arg_check_num(n_args, 0, 1, 2, false);
    int pin = mp_obj_get_int(args[0]);
    int mode = n_args == 2 ? mp_obj_get_int(args[1]) : 0;
    if (!resource_access(pin, false)) {
        mp_raise_OSError(MP_EACCES);
    }
    if (mode != 0 && mode != 1) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported GPIO mode"));
    }
    if (s_pin_owners[pin]) {
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("GPIO is already in use"));
    }
    controller_pin_obj_t *self = mp_obj_malloc_with_finaliser(controller_pin_obj_t, type);
    self->pin = pin;
    self->output = mode == 1;
    self->open = true;
    s_pin_owners[pin] = self;
    gpio_set_direction(pin, self->output ? GPIO_MODE_OUTPUT : GPIO_MODE_INPUT);
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t controller_pin_value(size_t n_args, const mp_obj_t *args)
{
    controller_pin_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    if (!self->open) {
        mp_raise_ValueError(MP_ERROR_TEXT("GPIO is closed"));
    }
    if (n_args == 1) {
        if (!resource_access(self->pin, false)) {
            mp_raise_OSError(MP_EACCES);
        }
        return MP_OBJ_NEW_SMALL_INT(gpio_get_level(self->pin));
    }
    if (!self->output) {
        mp_raise_ValueError(MP_ERROR_TEXT("GPIO is not an output"));
    }
    if (!resource_access(self->pin, true)) {
        mp_raise_OSError(MP_EACCES);
    }
    gpio_set_level(self->pin, mp_obj_get_int(args[1]) != 0);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(controller_pin_value_obj, 1, 2, controller_pin_value);

static mp_obj_t controller_pin_on(mp_obj_t self_in)
{
    const mp_obj_t args[] = {self_in, MP_OBJ_NEW_SMALL_INT(1)};
    return controller_pin_value(2, args);
}
static MP_DEFINE_CONST_FUN_OBJ_1(controller_pin_on_obj, controller_pin_on);

static mp_obj_t controller_pin_off(mp_obj_t self_in)
{
    const mp_obj_t args[] = {self_in, MP_OBJ_NEW_SMALL_INT(0)};
    return controller_pin_value(2, args);
}
static MP_DEFINE_CONST_FUN_OBJ_1(controller_pin_off_obj, controller_pin_off);

static const mp_rom_map_elem_t controller_pin_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_value), MP_ROM_PTR(&controller_pin_value_obj) },
    { MP_ROM_QSTR(MP_QSTR_on), MP_ROM_PTR(&controller_pin_on_obj) },
    { MP_ROM_QSTR(MP_QSTR_off), MP_ROM_PTR(&controller_pin_off_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&controller_pin_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&controller_pin_close_obj) },
};
static MP_DEFINE_CONST_DICT(controller_pin_locals, controller_pin_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(
    controller_pin_type,
    MP_QSTR_Pin,
    MP_TYPE_FLAG_NONE,
    make_new, controller_pin_make_new,
    locals_dict, &controller_pin_locals
);

static mp_obj_t controller_resources(void)
{
    static const char json[] = "{\"open_gpio\":[2,3],\"reserved\":\"all other pins\",\"stop_state\":\"input\"}";
    return mp_obj_new_str(json, sizeof(json) - 1);
}
static MP_DEFINE_CONST_FUN_OBJ_0(controller_resources_obj, controller_resources);

static mp_obj_t controller_memory(void)
{
    mp_obj_t dict = mp_obj_new_dict(2);
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_internal),
                      MP_OBJ_NEW_SMALL_INT(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_psram),
                      MP_OBJ_NEW_SMALL_INT(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    return dict;
}
static MP_DEFINE_CONST_FUN_OBJ_0(controller_memory_obj, controller_memory);

static const mp_rom_map_elem_t controller_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_controller) },
    { MP_ROM_QSTR(MP_QSTR_Pin), MP_ROM_PTR(&controller_pin_type) },
    { MP_ROM_QSTR(MP_QSTR_IN), MP_OBJ_NEW_SMALL_INT(0) },
    { MP_ROM_QSTR(MP_QSTR_OUT), MP_OBJ_NEW_SMALL_INT(1) },
    { MP_ROM_QSTR(MP_QSTR_resources), MP_ROM_PTR(&controller_resources_obj) },
    { MP_ROM_QSTR(MP_QSTR_memory), MP_ROM_PTR(&controller_memory_obj) },
};
static MP_DEFINE_CONST_DICT(controller_module_globals, controller_module_globals_table);

const mp_obj_module_t controller_module = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&controller_module_globals,
};
MP_REGISTER_MODULE(MP_QSTR_controller, controller_module);
