#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "controller_resources.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "py/mperrno.h"
#include "py/obj.h"
#include "py/runtime.h"

#define CONTROLLER_PIN_COUNT 55
#define CONTROLLER_TRANSFER_LIMIT 1024
#define CONTROLLER_PWM_DUTY_BITS 10
#define CONTROLLER_PWM_DUTY_MAX ((1U << CONTROLLER_PWM_DUTY_BITS) - 1)

typedef enum {
    RESOURCE_AGENT,
    RESOURCE_PIN,
    RESOURCE_PWM,
    RESOURCE_ADC,
    RESOURCE_I2C,
    RESOURCE_SPI,
    RESOURCE_UART,
} resource_kind_t;

typedef struct {
    mp_obj_base_t base;
    uint8_t kind;
    bool open;
} resource_obj_t;

typedef struct {
    resource_obj_t resource;
    gpio_num_t pin;
    bool output;
} controller_pin_obj_t;

typedef struct {
    resource_obj_t resource;
    gpio_num_t pin;
    ledc_channel_t channel;
    ledc_timer_t timer;
    uint32_t frequency;
} controller_pwm_obj_t;

typedef struct {
    resource_obj_t resource;
    gpio_num_t pin;
    adc_unit_t unit;
    adc_channel_t channel;
    bool counted;
} controller_adc_obj_t;

typedef struct {
    resource_obj_t resource;
    i2c_master_bus_handle_t bus;
    uint32_t frequency;
    int timeout_ms;
} controller_i2c_obj_t;

typedef struct {
    resource_obj_t resource;
    spi_device_handle_t device;
} controller_spi_obj_t;

typedef struct {
    resource_obj_t resource;
    uart_port_t port;
} controller_uart_obj_t;

static void *s_owners[CONTROLLER_PIN_COUNT];
static uint8_t s_grants[CONTROLLER_PIN_COUNT];
static bool s_denied[CONTROLLER_PIN_COUNT];
static uint8_t s_confirmations[CONTROLLER_PIN_COUNT];
static controller_auth_level_t s_auth_level = CONTROLLER_AUTH_NORMAL;
static adc_oneshot_unit_handle_t s_adc_units[2];
static uint8_t s_adc_refs[2];
static StaticSemaphore_t s_resource_mutex_storage;
static SemaphoreHandle_t s_resource_mutex;

static bool resource_lock(void)
{
    if (!s_resource_mutex) {
        s_resource_mutex = xSemaphoreCreateMutexStatic(&s_resource_mutex_storage);
    }
    return s_resource_mutex && xSemaphoreTake(s_resource_mutex, pdMS_TO_TICKS(3000)) == pdTRUE;
}

static void resource_unlock(void)
{
    xSemaphoreGive(s_resource_mutex);
}

static void raise_resource_error(esp_err_t ret)
{
    if (ret == ESP_ERR_INVALID_ARG) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid peripheral argument"));
    }
    if (ret == ESP_ERR_INVALID_STATE) {
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("peripheral is closed or already in use"));
    }
    if (ret == ESP_ERR_NO_MEM) {
        mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("peripheral allocation failed"));
    }
    if (ret == ESP_ERR_TIMEOUT) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    mp_raise_msg_varg(&mp_type_RuntimeError, MP_ERROR_TEXT("%s"), esp_err_to_name(ret));
}

static esp_err_t authorize_pin(int pin, uint8_t access, bool consume)
{
    if (pin < 0 || pin >= CONTROLLER_PIN_COUNT || !board_pin_resource(pin) || s_denied[pin]) {
        return ESP_ERR_NOT_ALLOWED;
    }
    if (s_auth_level == CONTROLLER_AUTH_AUTONOMOUS) {
        return ESP_OK;
    }
    if ((s_grants[pin] & access) != access) {
        return ESP_ERR_NOT_ALLOWED;
    }
    if (consume && (access & CONTROLLER_ACCESS_WRITE) && s_auth_level == CONTROLLER_AUTH_CAUTIOUS) {
        if (!s_confirmations[pin]) {
            return ESP_ERR_NOT_ALLOWED;
        }
        --s_confirmations[pin];
    }
    return ESP_OK;
}

static esp_err_t acquire_pin(int pin, uint8_t access, void *owner)
{
    esp_err_t ret = authorize_pin(pin, access, false);
    if (ret != ESP_OK) {
        return ret;
    }
    if (s_owners[pin]) {
        return ESP_ERR_INVALID_STATE;
    }
    s_owners[pin] = owner;
    return ESP_OK;
}

static void release_owned_pins(void *owner)
{
    for (int pin = 0; pin < CONTROLLER_PIN_COUNT; ++pin) {
        if (s_owners[pin] == owner) {
            gpio_reset_pin(pin);
            s_owners[pin] = NULL;
        }
    }
}

static void close_resource(void *owner)
{
    if (!owner) {
        return;
    }
    if (owner == (void *)1) {
        release_owned_pins(owner);
        return;
    }
    resource_obj_t *resource = owner;
    if (!resource->open) {
        release_owned_pins(owner);
        return;
    }
    switch (resource->kind) {
        case RESOURCE_PWM: {
            controller_pwm_obj_t *pwm = owner;
            ledc_stop(LEDC_LOW_SPEED_MODE, pwm->channel, 0);
            const ledc_channel_config_t channel = {
                .speed_mode = LEDC_LOW_SPEED_MODE,
                .channel = pwm->channel,
                .deconfigure = true,
            };
            ledc_channel_config(&channel);
            ledc_timer_pause(LEDC_LOW_SPEED_MODE, pwm->timer);
            break;
        }
        case RESOURCE_ADC: {
            controller_adc_obj_t *adc = owner;
            if (adc->counted && s_adc_refs[adc->unit]) {
                --s_adc_refs[adc->unit];
            }
            if (!s_adc_refs[adc->unit] && s_adc_units[adc->unit]) {
                adc_oneshot_del_unit(s_adc_units[adc->unit]);
                s_adc_units[adc->unit] = NULL;
            }
            break;
        }
        case RESOURCE_I2C: {
            controller_i2c_obj_t *i2c = owner;
            if (i2c->bus) {
                i2c_del_master_bus(i2c->bus);
                i2c->bus = NULL;
            }
            break;
        }
        case RESOURCE_SPI: {
            controller_spi_obj_t *spi = owner;
            if (spi->device) {
                spi_bus_remove_device(spi->device);
                spi->device = NULL;
            }
            spi_bus_free(SPI2_HOST);
            break;
        }
        case RESOURCE_UART: {
            controller_uart_obj_t *uart = owner;
            if (uart_is_driver_installed(uart->port)) {
                uart_driver_delete(uart->port);
            }
            break;
        }
        default:
            break;
    }
    resource->open = false;
    release_owned_pins(owner);
}

static esp_err_t check_resource(resource_obj_t *resource, int pin, uint8_t access, bool consume)
{
    if (!resource->open || s_owners[pin] != resource) {
        return ESP_ERR_INVALID_STATE;
    }
    return authorize_pin(pin, access, consume);
}

static const char *owner_name(const void *owner)
{
    if (!owner) {
        return "idle";
    }
    if (owner == (void *)1) {
        return "agent-gpio";
    }
    static const char *names[] = {"agent", "gpio", "pwm", "adc", "i2c", "spi", "uart"};
    const resource_obj_t *resource = owner;
    return resource->kind < sizeof(names) / sizeof(names[0]) ? names[resource->kind] : "unknown";
}

void controller_resources_init(void)
{
    if (!s_resource_mutex) {
        s_resource_mutex = xSemaphoreCreateMutexStatic(&s_resource_mutex_storage);
    }
}

void controller_runtime_grant_test_resource(void)
{
    if (!resource_lock()) {
        return;
    }
    size_t count;
    const board_pin_resource_t *resources = board_pin_resources(&count);
    for (size_t i = 0; i < count; ++i) {
        int pin = resources[i].pin;
        s_denied[pin] = false;
        s_grants[pin] = CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE;
        s_confirmations[pin] = 1;
    }
    resource_unlock();
}

void controller_resources_workspace_changed(void)
{
    if (!resource_lock()) {
        return;
    }
    memset(s_grants, 0, sizeof(s_grants));
    memset(s_denied, 0, sizeof(s_denied));
    memset(s_confirmations, 0, sizeof(s_confirmations));
    resource_unlock();
}

esp_err_t controller_authorization_set_level(int level)
{
    if (level < CONTROLLER_AUTH_CAUTIOUS || level > CONTROLLER_AUTH_AUTONOMOUS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!resource_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_auth_level = level;
    memset(s_grants, 0, sizeof(s_grants));
    memset(s_confirmations, 0, sizeof(s_confirmations));
    resource_unlock();
    return ESP_OK;
}

int controller_authorization_level(void)
{
    return s_auth_level;
}

esp_err_t controller_authorization_grant_mode(int pin, int access)
{
    if (!board_pin_resource(pin) || !(access & (CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE)) ||
        (access & ~(CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!resource_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_denied[pin] = false;
    s_grants[pin] |= access;
    if (access & CONTROLLER_ACCESS_WRITE) {
        s_confirmations[pin] = 1;
    }
    resource_unlock();
    return ESP_OK;
}

esp_err_t controller_authorization_grant(int pin)
{
    return controller_authorization_grant_mode(pin, CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE);
}

esp_err_t controller_authorization_revoke(int pin)
{
    if (!board_pin_resource(pin)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!resource_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_grants[pin] = 0;
    s_denied[pin] = true;
    s_confirmations[pin] = 0;
    void *owner = s_owners[pin];
    if (owner) {
        close_resource(owner);
    }
    resource_unlock();
    return ESP_OK;
}

esp_err_t controller_authorization_pin_state(int pin, int *access, bool *revoked, const char **owner)
{
    if (!board_pin_resource(pin) || !access || !revoked || !owner) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!resource_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    *revoked = s_denied[pin];
    *access = *revoked ? 0 : s_auth_level == CONTROLLER_AUTH_AUTONOMOUS ?
        (CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE) : s_grants[pin];
    *owner = owner_name(s_owners[pin]);
    resource_unlock();
    return ESP_OK;
}

void controller_authorization_status(char *buffer, size_t size)
{
    static const char *levels[] = {"cautious", "normal", "autonomous"};
    if (!size) {
        return;
    }
    if (!resource_lock()) {
        snprintf(buffer, size, "Resource status busy");
        return;
    }
    int used = snprintf(buffer, size, "Level: %s\nStop state: input\n", levels[s_auth_level]);
    size_t count;
    const board_pin_resource_t *resources = board_pin_resources(&count);
    for (size_t i = 0; i < count && used > 0 && (size_t)used < size; ++i) {
        int pin = resources[i].pin;
        const char *state = s_denied[pin] ? "revoked" :
            (s_auth_level == CONTROLLER_AUTH_AUTONOMOUS || s_grants[pin]) ? "authorized" : "unauthorized";
        used += snprintf(buffer + used, size - used, "GPIO%d: %s access=%u confirms=%u owner=%s\n",
                         pin, state, s_grants[pin], s_confirmations[pin], owner_name(s_owners[pin]));
    }
    resource_unlock();
}

void controller_runtime_resource_status(char *buffer, size_t size)
{
    if (!size) {
        return;
    }
    if (!resource_lock()) {
        snprintf(buffer, size, "Resource status busy");
        return;
    }
    size_t count;
    const board_pin_resource_t *resources = board_pin_resources(&count);
    int used = snprintf(buffer, size, "%s", "User peripherals:\n");
    bool any = false;
    for (size_t i = 0; i < count && used > 0 && (size_t)used < size; ++i) {
        int pin = resources[i].pin;
        if (s_owners[pin]) {
            any = true;
            used += snprintf(buffer + used, size - used, "GPIO%d %s\n", pin, owner_name(s_owners[pin]));
        }
    }
    if (!any) {
        snprintf(buffer, size, "All user peripherals idle");
    }
    resource_unlock();
}

esp_err_t controller_gpio_set(int pin, int value)
{
    if (!board_pin_resource(pin) || !(board_pin_resource(pin)->capabilities & BOARD_PIN_DIGITAL)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!resource_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = authorize_pin(pin, CONTROLLER_ACCESS_WRITE, true);
    if (ret == ESP_OK && s_owners[pin] && s_owners[pin] != (void *)1) {
        ret = ESP_ERR_INVALID_STATE;
    }
    if (ret == ESP_OK && !s_owners[pin]) {
        ret = gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        if (ret == ESP_OK) {
            s_owners[pin] = (void *)1;
        }
    }
    if (ret == ESP_OK) {
        ret = gpio_set_level(pin, value != 0);
    }
    resource_unlock();
    return ret;
}

void controller_resources_cleanup(void)
{
    if (!resource_lock()) {
        return;
    }
    for (int pin = 0; pin < CONTROLLER_PIN_COUNT; ++pin) {
        if (s_owners[pin]) {
            close_resource(s_owners[pin]);
        }
    }
    resource_unlock();
}

static mp_obj_t pin_close(mp_obj_t self_in)
{
    controller_pin_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(pin_close_obj, pin_close);

static mp_obj_t pin_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args)
{
    (void)n_kw;
    mp_arg_check_num(n_args, 0, 1, 3, false);
    int pin_number = mp_obj_get_int(args[0]);
    int mode = n_args >= 2 ? mp_obj_get_int(args[1]) : 0;
    int pull = n_args == 3 ? mp_obj_get_int(args[2]) : 0;
    const board_pin_resource_t *descriptor = board_pin_resource(pin_number);
    if (mode < 0 || mode > 2 || pull < 0 || pull > 2) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported GPIO mode"));
    }
    if (!descriptor || !(descriptor->capabilities & BOARD_PIN_DIGITAL)) {
        mp_raise_OSError(MP_EACCES);
    }
    controller_pin_obj_t *self = mp_obj_malloc_with_finaliser(controller_pin_obj_t, type);
    self->resource.kind = RESOURCE_PIN;
    self->resource.open = true;
    self->pin = pin_number;
    self->output = mode != 0;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    uint8_t access = CONTROLLER_ACCESS_READ | (self->output ? CONTROLLER_ACCESS_WRITE : 0);
    esp_err_t ret = acquire_pin(pin_number, access, self);
    if (ret == ESP_OK) {
        const gpio_config_t config = {
            .pin_bit_mask = 1ULL << pin_number,
            .mode = mode == 0 ? GPIO_MODE_INPUT : mode == 1 ? GPIO_MODE_INPUT_OUTPUT : GPIO_MODE_INPUT_OUTPUT_OD,
            .pull_up_en = pull == 1,
            .pull_down_en = pull == 2,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ret = gpio_config(&config);
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t pin_value(size_t n_args, const mp_obj_t *args)
{
    controller_pin_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_READ, false);
    if (ret == ESP_OK && n_args == 2) {
        if (!self->output) {
            ret = ESP_ERR_INVALID_ARG;
        } else {
            ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_WRITE, true);
            if (ret == ESP_OK) {
                ret = gpio_set_level(self->pin, mp_obj_get_int(args[1]) != 0);
            }
        }
    }
    int value = ret == ESP_OK && n_args == 1 ? gpio_get_level(self->pin) : 0;
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return n_args == 1 ? MP_OBJ_NEW_SMALL_INT(value) : mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pin_value_obj, 1, 2, pin_value);

static mp_obj_t pin_on(mp_obj_t self_in)
{
    const mp_obj_t args[] = {self_in, MP_OBJ_NEW_SMALL_INT(1)};
    return pin_value(2, args);
}
static MP_DEFINE_CONST_FUN_OBJ_1(pin_on_obj, pin_on);

static mp_obj_t pin_off(mp_obj_t self_in)
{
    const mp_obj_t args[] = {self_in, MP_OBJ_NEW_SMALL_INT(0)};
    return pin_value(2, args);
}
static MP_DEFINE_CONST_FUN_OBJ_1(pin_off_obj, pin_off);

static const mp_rom_map_elem_t pin_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_value), MP_ROM_PTR(&pin_value_obj) },
    { MP_ROM_QSTR(MP_QSTR_on), MP_ROM_PTR(&pin_on_obj) },
    { MP_ROM_QSTR(MP_QSTR_off), MP_ROM_PTR(&pin_off_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&pin_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&pin_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&pin_close_obj) },
};
static MP_DEFINE_CONST_DICT(pin_locals, pin_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_pin_type, MP_QSTR_Pin, MP_TYPE_FLAG_NONE,
    make_new, pin_make_new, locals_dict, &pin_locals);

static mp_obj_t pwm_close(mp_obj_t self_in)
{
    controller_pwm_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(pwm_close_obj, pwm_close);

static mp_obj_t pwm_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args)
{
    (void)n_kw;
    mp_arg_check_num(n_args, 0, 1, 3, false);
    int pin_number = mp_obj_get_int(args[0]);
    int frequency = n_args >= 2 ? mp_obj_get_int(args[1]) : 1000;
    int duty = n_args == 3 ? mp_obj_get_int(args[2]) : 0;
    const board_pin_resource_t *descriptor = board_pin_resource(pin_number);
    if (!descriptor || descriptor->pwm_channel < 0 || frequency < 10 || frequency > 50000 || duty < 0 || duty > 1023) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported PWM pin, frequency or duty"));
    }
    controller_pwm_obj_t *self = mp_obj_malloc_with_finaliser(controller_pwm_obj_t, type);
    self->resource.kind = RESOURCE_PWM;
    self->resource.open = true;
    self->pin = pin_number;
    self->channel = descriptor->pwm_channel;
    self->timer = descriptor->pwm_channel - 1;
    self->frequency = frequency;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = acquire_pin(pin_number, CONTROLLER_ACCESS_WRITE, self);
    if (ret == ESP_OK && duty) {
        ret = authorize_pin(pin_number, CONTROLLER_ACCESS_WRITE, true);
    }
    if (ret == ESP_OK) {
        const ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = CONTROLLER_PWM_DUTY_BITS,
            .timer_num = self->timer,
            .freq_hz = frequency,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ret = ledc_timer_config(&timer);
    }
    if (ret == ESP_OK) {
        const ledc_channel_config_t channel = {
            .gpio_num = pin_number,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = self->channel,
            .timer_sel = self->timer,
            .duty = duty,
            .hpoint = 0,
        };
        ret = ledc_channel_config(&channel);
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t pwm_duty(size_t n_args, const mp_obj_t *args)
{
    controller_pwm_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_READ, false);
    uint32_t duty = ret == ESP_OK ? ledc_get_duty(LEDC_LOW_SPEED_MODE, self->channel) : 0;
    if (ret == ESP_OK && n_args == 2) {
        int requested = mp_obj_get_int(args[1]);
        if (requested < 0 || requested > CONTROLLER_PWM_DUTY_MAX) {
            ret = ESP_ERR_INVALID_ARG;
        } else {
            ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_WRITE, true);
            if (ret == ESP_OK) {
                ret = ledc_set_duty(LEDC_LOW_SPEED_MODE, self->channel, requested);
                if (ret == ESP_OK) {
                    ret = ledc_update_duty(LEDC_LOW_SPEED_MODE, self->channel);
                }
            }
        }
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return n_args == 1 ? MP_OBJ_NEW_SMALL_INT(duty) : mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pwm_duty_obj, 1, 2, pwm_duty);

static mp_obj_t pwm_duty_u16(size_t n_args, const mp_obj_t *args)
{
    if (n_args == 2) {
        int value = mp_obj_get_int(args[1]);
        if (value < 0 || value > 65535) {
            mp_raise_ValueError(MP_ERROR_TEXT("duty_u16 must be 0..65535"));
        }
        uint32_t duty = ((uint32_t)value * CONTROLLER_PWM_DUTY_MAX + 32767) / 65535;
        const mp_obj_t converted[] = {args[0], MP_OBJ_NEW_SMALL_INT(duty)};
        return pwm_duty(2, converted);
    }
    mp_obj_t raw = pwm_duty(1, args);
    uint32_t value = (mp_obj_get_int(raw) * 65535U + CONTROLLER_PWM_DUTY_MAX / 2) / CONTROLLER_PWM_DUTY_MAX;
    return MP_OBJ_NEW_SMALL_INT(value);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pwm_duty_u16_obj, 1, 2, pwm_duty_u16);

static mp_obj_t pwm_freq(size_t n_args, const mp_obj_t *args)
{
    controller_pwm_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_READ, false);
    if (ret == ESP_OK && n_args == 2) {
        int frequency = mp_obj_get_int(args[1]);
        if (frequency < 10 || frequency > 50000) {
            ret = ESP_ERR_INVALID_ARG;
        } else {
            ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_WRITE, true);
            if (ret == ESP_OK) {
                const ledc_timer_config_t timer = {
                    .speed_mode = LEDC_LOW_SPEED_MODE,
                    .duty_resolution = CONTROLLER_PWM_DUTY_BITS,
                    .timer_num = self->timer,
                    .freq_hz = frequency,
                    .clk_cfg = LEDC_AUTO_CLK,
                };
                ret = ledc_timer_config(&timer);
                if (ret == ESP_OK) {
                    self->frequency = frequency;
                }
            }
        }
    }
    uint32_t frequency = ret == ESP_OK ? ledc_get_freq(LEDC_LOW_SPEED_MODE, self->timer) : 0;
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return n_args == 1 ? MP_OBJ_NEW_SMALL_INT(frequency) : mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(pwm_freq_obj, 1, 2, pwm_freq);

static const mp_rom_map_elem_t pwm_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_duty), MP_ROM_PTR(&pwm_duty_obj) },
    { MP_ROM_QSTR(MP_QSTR_duty_u16), MP_ROM_PTR(&pwm_duty_u16_obj) },
    { MP_ROM_QSTR(MP_QSTR_freq), MP_ROM_PTR(&pwm_freq_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&pwm_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&pwm_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&pwm_close_obj) },
};
static MP_DEFINE_CONST_DICT(pwm_locals, pwm_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_pwm_type, MP_QSTR_PWM, MP_TYPE_FLAG_NONE,
    make_new, pwm_make_new, locals_dict, &pwm_locals);

static mp_obj_t adc_close(mp_obj_t self_in)
{
    controller_adc_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(adc_close_obj, adc_close);

static mp_obj_t adc_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args)
{
    (void)n_kw;
    mp_arg_check_num(n_args, 0, 1, 1, false);
    int pin_number = mp_obj_get_int(args[0]);
    const board_pin_resource_t *descriptor = board_pin_resource(pin_number);
    if (!descriptor || !(descriptor->capabilities & BOARD_PIN_ADC)) {
        mp_raise_ValueError(MP_ERROR_TEXT("pin has no user ADC channel"));
    }
    controller_adc_obj_t *self = mp_obj_malloc_with_finaliser(controller_adc_obj_t, type);
    self->resource.kind = RESOURCE_ADC;
    self->resource.open = true;
    self->pin = pin_number;
    self->unit = descriptor->adc_unit;
    self->channel = descriptor->adc_channel;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = acquire_pin(pin_number, CONTROLLER_ACCESS_READ, self);
    if (ret == ESP_OK && !s_adc_units[self->unit]) {
        const adc_oneshot_unit_init_cfg_t unit = {
            .unit_id = self->unit,
            .ulp_mode = ADC_ULP_MODE_DISABLE,
        };
        ret = adc_oneshot_new_unit(&unit, &s_adc_units[self->unit]);
    }
    if (ret == ESP_OK) {
        const adc_oneshot_chan_cfg_t channel = {
            .atten = ADC_ATTEN_DB_12,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        ret = adc_oneshot_config_channel(s_adc_units[self->unit], self->channel, &channel);
    }
    if (ret == ESP_OK) {
        ++s_adc_refs[self->unit];
        self->counted = true;
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t adc_read(size_t n_args, const mp_obj_t *args)
{
    controller_adc_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    int samples = n_args == 2 ? mp_obj_get_int(args[1]) : 1;
    if (samples < 1 || samples > 64) {
        mp_raise_ValueError(MP_ERROR_TEXT("ADC samples must be 1..64"));
    }
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, self->pin, CONTROLLER_ACCESS_READ, false);
    uint32_t total = 0;
    for (int i = 0; ret == ESP_OK && i < samples; ++i) {
        int value;
        ret = adc_oneshot_read(s_adc_units[self->unit], self->channel, &value);
        total += value;
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return MP_OBJ_NEW_SMALL_INT(total / samples);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(adc_read_obj, 1, 2, adc_read);

static const mp_rom_map_elem_t adc_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&adc_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&adc_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&adc_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&adc_close_obj) },
};
static MP_DEFINE_CONST_DICT(adc_locals, adc_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_adc_type, MP_QSTR_ADC, MP_TYPE_FLAG_NONE,
    make_new, adc_make_new, locals_dict, &adc_locals);

static esp_err_t i2c_device(controller_i2c_obj_t *self, int address, i2c_master_dev_handle_t *device)
{
    if (address < 0x08 || address > 0x77) {
        return ESP_ERR_INVALID_ARG;
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = self->frequency,
    };
    return i2c_master_bus_add_device(self->bus, &config, device);
}

static mp_obj_t i2c_close(mp_obj_t self_in)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(i2c_close_obj, i2c_close);

static mp_obj_t i2c_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *all_args)
{
    const board_peripheral_pins_t *pins = board_peripheral_pins();
    enum { ARG_id, ARG_sda, ARG_scl, ARG_freq, ARG_timeout };
    static const mp_arg_t allowed[] = {
        { MP_QSTR_id, MP_ARG_INT, {.u_int = 0} },
        { MP_QSTR_sda, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = -1} },
        { MP_QSTR_scl, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = -1} },
        { MP_QSTR_freq, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 100000} },
        { MP_QSTR_timeout, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 50} },
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed)];
    mp_arg_parse_all_kw_array(n_args, n_kw, all_args, MP_ARRAY_SIZE(allowed), allowed, args);
    int sda = args[ARG_sda].u_int == -1 ? pins->i2c_sda : args[ARG_sda].u_int;
    int scl = args[ARG_scl].u_int == -1 ? pins->i2c_scl : args[ARG_scl].u_int;
    if (args[ARG_id].u_int != 0 || sda != pins->i2c_sda || scl != pins->i2c_scl ||
        args[ARG_freq].u_int < 10000 || args[ARG_freq].u_int > 1000000 ||
        args[ARG_timeout].u_int < 1 || args[ARG_timeout].u_int > 1000) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C must use the board user pins and valid limits"));
    }
    controller_i2c_obj_t *self = mp_obj_malloc_with_finaliser(controller_i2c_obj_t, type);
    self->resource.kind = RESOURCE_I2C;
    self->resource.open = true;
    self->frequency = args[ARG_freq].u_int;
    self->timeout_ms = args[ARG_timeout].u_int;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    uint8_t access = CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE;
    esp_err_t ret = acquire_pin(sda, access, self);
    if (ret == ESP_OK) {
        ret = acquire_pin(scl, access, self);
    }
    if (ret == ESP_OK) {
        const i2c_master_bus_config_t bus = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = sda,
            .scl_io_num = scl,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ret = i2c_new_master_bus(&bus, &self->bus);
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t i2c_scan(mp_obj_t self_in)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(self_in);
    bool found[120] = {0};
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_peripheral_pins()->i2c_sda, CONTROLLER_ACCESS_WRITE, true);
    for (int address = 0x08; ret == ESP_OK && address <= 0x77; ++address) {
        int timeout = self->timeout_ms < 10 ? self->timeout_ms : 10;
        if (i2c_master_probe(self->bus, address, timeout) == ESP_OK) {
            found[address] = true;
        }
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int address = 0x08; address <= 0x77; ++address) {
        if (found[address]) {
            mp_obj_list_append(list, MP_OBJ_NEW_SMALL_INT(address));
        }
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_1(i2c_scan_obj, i2c_scan);

static mp_obj_t i2c_readfrom(mp_obj_t self_in, mp_obj_t address_in, mp_obj_t length_in)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(self_in);
    int length = mp_obj_get_int(length_in);
    if (length < 0 || length > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C transfer too large"));
    }
    uint8_t *data = m_new(uint8_t, length ? length : 1);
    if (!resource_lock()) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_peripheral_pins()->i2c_scl, CONTROLLER_ACCESS_WRITE, true);
    i2c_master_dev_handle_t device = NULL;
    if (ret == ESP_OK) {
        ret = i2c_device(self, mp_obj_get_int(address_in), &device);
    }
    if (ret == ESP_OK && length) {
        ret = i2c_master_receive(device, data, length, self->timeout_ms);
    }
    if (device) {
        i2c_master_bus_rm_device(device);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        m_del(uint8_t, data, length ? length : 1);
        raise_resource_error(ret);
    }
    mp_obj_t result = mp_obj_new_bytes(data, length);
    m_del(uint8_t, data, length ? length : 1);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_3(i2c_readfrom_obj, i2c_readfrom);

static mp_obj_t i2c_writeto(size_t n_args, const mp_obj_t *args)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    if (n_args == 4 && !mp_obj_is_true(args[3])) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C repeated start is not supported"));
    }
    mp_buffer_info_t data;
    mp_get_buffer_raise(args[2], &data, MP_BUFFER_READ);
    if (data.len > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C transfer too large"));
    }
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_peripheral_pins()->i2c_scl, CONTROLLER_ACCESS_WRITE, true);
    i2c_master_dev_handle_t device = NULL;
    if (ret == ESP_OK) {
        ret = i2c_device(self, mp_obj_get_int(args[1]), &device);
    }
    if (ret == ESP_OK) {
        ret = i2c_master_transmit(device, data.buf, data.len, self->timeout_ms);
    }
    if (device) {
        i2c_master_bus_rm_device(device);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return MP_OBJ_NEW_SMALL_INT(data.len);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(i2c_writeto_obj, 3, 4, i2c_writeto);

static mp_obj_t i2c_readfrom_mem(size_t n_args, const mp_obj_t *args)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    int length = mp_obj_get_int(args[3]);
    int address = mp_obj_get_int(args[2]);
    if ((n_args == 5 && mp_obj_get_int(args[4]) != 8) || length < 0 || length > CONTROLLER_TRANSFER_LIMIT || address < 0 || address > 255) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C memory transfer or address invalid"));
    }
    uint8_t *data = m_new(uint8_t, length ? length : 1);
    uint8_t memory_address = address;
    if (!resource_lock()) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_peripheral_pins()->i2c_scl, CONTROLLER_ACCESS_WRITE, true);
    i2c_master_dev_handle_t device = NULL;
    if (ret == ESP_OK) {
        ret = i2c_device(self, mp_obj_get_int(args[1]), &device);
    }
    if (ret == ESP_OK) {
        ret = i2c_master_transmit_receive(device, &memory_address, 1, data, length, self->timeout_ms);
    }
    if (device) {
        i2c_master_bus_rm_device(device);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        m_del(uint8_t, data, length ? length : 1);
        raise_resource_error(ret);
    }
    mp_obj_t result = mp_obj_new_bytes(data, length);
    m_del(uint8_t, data, length ? length : 1);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(i2c_readfrom_mem_obj, 4, 5, i2c_readfrom_mem);

static mp_obj_t i2c_writeto_mem(size_t n_args, const mp_obj_t *args)
{
    controller_i2c_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    int address = mp_obj_get_int(args[2]);
    mp_buffer_info_t data;
    mp_get_buffer_raise(args[3], &data, MP_BUFFER_READ);
    if ((n_args == 5 && mp_obj_get_int(args[4]) != 8) || address < 0 || address > 255 || data.len > CONTROLLER_TRANSFER_LIMIT - 1) {
        mp_raise_ValueError(MP_ERROR_TEXT("I2C memory transfer or address invalid"));
    }
    uint8_t *packet = m_new(uint8_t, data.len + 1);
    packet[0] = address;
    memcpy(packet + 1, data.buf, data.len);
    if (!resource_lock()) {
        m_del(uint8_t, packet, data.len + 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_peripheral_pins()->i2c_scl, CONTROLLER_ACCESS_WRITE, true);
    i2c_master_dev_handle_t device = NULL;
    if (ret == ESP_OK) {
        ret = i2c_device(self, mp_obj_get_int(args[1]), &device);
    }
    if (ret == ESP_OK) {
        ret = i2c_master_transmit(device, packet, data.len + 1, self->timeout_ms);
    }
    if (device) {
        i2c_master_bus_rm_device(device);
    }
    resource_unlock();
    m_del(uint8_t, packet, data.len + 1);
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return MP_OBJ_NEW_SMALL_INT(data.len);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(i2c_writeto_mem_obj, 4, 5, i2c_writeto_mem);

static const mp_rom_map_elem_t i2c_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_scan), MP_ROM_PTR(&i2c_scan_obj) },
    { MP_ROM_QSTR(MP_QSTR_readfrom), MP_ROM_PTR(&i2c_readfrom_obj) },
    { MP_ROM_QSTR(MP_QSTR_writeto), MP_ROM_PTR(&i2c_writeto_obj) },
    { MP_ROM_QSTR(MP_QSTR_readfrom_mem), MP_ROM_PTR(&i2c_readfrom_mem_obj) },
    { MP_ROM_QSTR(MP_QSTR_writeto_mem), MP_ROM_PTR(&i2c_writeto_mem_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&i2c_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&i2c_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&i2c_close_obj) },
};
static MP_DEFINE_CONST_DICT(i2c_locals, i2c_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_i2c_type, MP_QSTR_I2C, MP_TYPE_FLAG_NONE,
    make_new, i2c_make_new, locals_dict, &i2c_locals);

static mp_obj_t spi_close(mp_obj_t self_in)
{
    controller_spi_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(spi_close_obj, spi_close);

static mp_obj_t spi_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *all_args)
{
    const board_peripheral_pins_t *pins = board_peripheral_pins();
    enum { ARG_id, ARG_baudrate, ARG_mode };
    static const mp_arg_t allowed[] = {
        { MP_QSTR_id, MP_ARG_INT, {.u_int = 1} },
        { MP_QSTR_baudrate, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 1000000} },
        { MP_QSTR_mode, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 0} },
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed)];
    mp_arg_parse_all_kw_array(n_args, n_kw, all_args, MP_ARRAY_SIZE(allowed), allowed, args);
    if (args[ARG_id].u_int != 1 || args[ARG_baudrate].u_int < 1000 || args[ARG_baudrate].u_int > 10000000 ||
        args[ARG_mode].u_int < 0 || args[ARG_mode].u_int > 3) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported user SPI configuration"));
    }
    controller_spi_obj_t *self = mp_obj_malloc_with_finaliser(controller_spi_obj_t, type);
    self->resource.kind = RESOURCE_SPI;
    self->resource.open = true;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    uint8_t access = CONTROLLER_ACCESS_READ | CONTROLLER_ACCESS_WRITE;
    const int bus_pins[] = {pins->spi_sck, pins->spi_mosi, pins->spi_miso};
    esp_err_t ret = ESP_OK;
    for (size_t i = 0; ret == ESP_OK && i < MP_ARRAY_SIZE(bus_pins); ++i) {
        ret = acquire_pin(bus_pins[i], access, self);
    }
    if (ret == ESP_OK) {
        const spi_bus_config_t bus = {
            .miso_io_num = pins->spi_miso,
            .mosi_io_num = pins->spi_mosi,
            .sclk_io_num = pins->spi_sck,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = CONTROLLER_TRANSFER_LIMIT,
        };
        ret = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED);
    }
    if (ret == ESP_OK) {
        const spi_device_interface_config_t device = {
            .clock_speed_hz = args[ARG_baudrate].u_int,
            .mode = args[ARG_mode].u_int,
            .spics_io_num = -1,
            .queue_size = 1,
        };
        ret = spi_bus_add_device(SPI2_HOST, &device, &self->device);
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static esp_err_t spi_check(controller_spi_obj_t *self, bool write)
{
    return check_resource(&self->resource, board_peripheral_pins()->spi_sck,
                          write ? CONTROLLER_ACCESS_WRITE : CONTROLLER_ACCESS_READ, write);
}

static mp_obj_t spi_write(mp_obj_t self_in, mp_obj_t data_in)
{
    controller_spi_obj_t *self = MP_OBJ_TO_PTR(self_in);
    mp_buffer_info_t data;
    mp_get_buffer_raise(data_in, &data, MP_BUFFER_READ);
    if (data.len > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("SPI transfer too large"));
    }
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = spi_check(self, true);
    if (ret == ESP_OK) {
        spi_transaction_t transaction = {
            .length = data.len * 8,
            .tx_buffer = data.buf,
        };
        ret = spi_device_transmit(self->device, &transaction);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return MP_OBJ_NEW_SMALL_INT(data.len);
}
static MP_DEFINE_CONST_FUN_OBJ_2(spi_write_obj, spi_write);

static mp_obj_t spi_read(mp_obj_t self_in, mp_obj_t length_in)
{
    controller_spi_obj_t *self = MP_OBJ_TO_PTR(self_in);
    int length = mp_obj_get_int(length_in);
    if (length < 0 || length > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("SPI transfer too large"));
    }
    uint8_t *data = m_new(uint8_t, length ? length : 1);
    if (!resource_lock()) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = spi_check(self, true);
    if (ret == ESP_OK) {
        spi_transaction_t transaction = {
            .length = length * 8,
            .rxlength = length * 8,
            .rx_buffer = data,
        };
        ret = spi_device_transmit(self->device, &transaction);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        m_del(uint8_t, data, length ? length : 1);
        raise_resource_error(ret);
    }
    mp_obj_t result = mp_obj_new_bytes(data, length);
    m_del(uint8_t, data, length ? length : 1);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_2(spi_read_obj, spi_read);

static mp_obj_t spi_transfer(mp_obj_t self_in, mp_obj_t data_in)
{
    controller_spi_obj_t *self = MP_OBJ_TO_PTR(self_in);
    mp_buffer_info_t data;
    mp_get_buffer_raise(data_in, &data, MP_BUFFER_READ);
    if (data.len > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("SPI transfer too large"));
    }
    uint8_t *received = m_new(uint8_t, data.len ? data.len : 1);
    if (!resource_lock()) {
        m_del(uint8_t, received, data.len ? data.len : 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = spi_check(self, true);
    if (ret == ESP_OK) {
        spi_transaction_t transaction = {
            .length = data.len * 8,
            .rxlength = data.len * 8,
            .tx_buffer = data.buf,
            .rx_buffer = received,
        };
        ret = spi_device_transmit(self->device, &transaction);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        m_del(uint8_t, received, data.len ? data.len : 1);
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        m_del(uint8_t, received, data.len ? data.len : 1);
        raise_resource_error(ret);
    }
    mp_obj_t result = mp_obj_new_bytes(received, data.len);
    m_del(uint8_t, received, data.len ? data.len : 1);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_2(spi_transfer_obj, spi_transfer);

static const mp_rom_map_elem_t spi_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&spi_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&spi_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_transfer), MP_ROM_PTR(&spi_transfer_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&spi_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&spi_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&spi_close_obj) },
};
static MP_DEFINE_CONST_DICT(spi_locals, spi_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_spi_type, MP_QSTR_SPI, MP_TYPE_FLAG_NONE,
    make_new, spi_make_new, locals_dict, &spi_locals);

static mp_obj_t uart_close(mp_obj_t self_in)
{
    controller_uart_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (resource_lock()) {
        if (self->resource.open) {
            close_resource(self);
        }
        resource_unlock();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(uart_close_obj, uart_close);

static mp_obj_t uart_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *all_args)
{
    const board_uart_config_t *uart = board_uart_config();
    enum { ARG_id, ARG_baudrate, ARG_bits, ARG_parity, ARG_stop };
    static const mp_arg_t allowed[] = {
        { MP_QSTR_id, MP_ARG_INT, {.u_int = -1} },
        { MP_QSTR_baudrate, MP_ARG_INT, {.u_int = 115200} },
        { MP_QSTR_bits, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 8} },
        { MP_QSTR_parity, MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = mp_const_none} },
        { MP_QSTR_stop, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = 1} },
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed)];
    mp_arg_parse_all_kw_array(n_args, n_kw, all_args, MP_ARRAY_SIZE(allowed), allowed, args);
    int port = args[ARG_id].u_int == -1 ? uart->port : args[ARG_id].u_int;
    if (port != uart->port || args[ARG_baudrate].u_int < 1200 || args[ARG_baudrate].u_int > 1000000 ||
        args[ARG_bits].u_int != 8 || (args[ARG_stop].u_int != 1 && args[ARG_stop].u_int != 2)) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported UART port or format"));
    }
    uart_parity_t parity = UART_PARITY_DISABLE;
    if (args[ARG_parity].u_obj != mp_const_none) {
        parity = mp_obj_get_int(args[ARG_parity].u_obj) ? UART_PARITY_ODD : UART_PARITY_EVEN;
    }
    controller_uart_obj_t *self = mp_obj_malloc_with_finaliser(controller_uart_obj_t, type);
    self->resource.kind = RESOURCE_UART;
    self->resource.open = true;
    self->port = port;
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = acquire_pin(uart->tx, CONTROLLER_ACCESS_WRITE, self);
    if (ret == ESP_OK) {
        ret = acquire_pin(uart->rx, CONTROLLER_ACCESS_READ, self);
    }
    if (ret == ESP_OK) {
        const uart_config_t config = {
            .baud_rate = args[ARG_baudrate].u_int,
            .data_bits = UART_DATA_8_BITS,
            .parity = parity,
            .stop_bits = args[ARG_stop].u_int == 1 ? UART_STOP_BITS_1 : UART_STOP_BITS_2,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };
        ret = uart_driver_install(port, 2048, 1024, 0, NULL, 0);
        if (ret == ESP_OK) {
            ret = uart_param_config(port, &config);
        }
        if (ret == ESP_OK) {
            ret = uart_set_pin(port, uart->tx, uart->rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        }
        if (ret == ESP_OK) {
            ret = uart_set_mode(port, uart->mode);
        }
    }
    if (ret != ESP_OK) {
        close_resource(self);
        resource_unlock();
        if (ret == ESP_ERR_NOT_ALLOWED) {
            mp_raise_OSError(MP_EACCES);
        }
        raise_resource_error(ret);
    }
    resource_unlock();
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t uart_any(mp_obj_t self_in)
{
    controller_uart_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_uart_config()->rx, CONTROLLER_ACCESS_READ, false);
    size_t available = 0;
    if (ret == ESP_OK) {
        ret = uart_get_buffered_data_len(self->port, &available);
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK) {
        raise_resource_error(ret);
    }
    return MP_OBJ_NEW_SMALL_INT(available);
}
static MP_DEFINE_CONST_FUN_OBJ_1(uart_any_obj, uart_any);

static mp_obj_t uart_read(size_t n_args, const mp_obj_t *args)
{
    controller_uart_obj_t *self = MP_OBJ_TO_PTR(args[0]);
    int length = n_args >= 2 ? mp_obj_get_int(args[1]) : CONTROLLER_TRANSFER_LIMIT;
    int timeout = n_args == 3 ? mp_obj_get_int(args[2]) : 0;
    if (length < 0 || length > CONTROLLER_TRANSFER_LIMIT || timeout < 0 || timeout > 1000) {
        mp_raise_ValueError(MP_ERROR_TEXT("UART read length or timeout invalid"));
    }
    uint8_t *data = m_new(uint8_t, length ? length : 1);
    if (!resource_lock()) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_uart_config()->rx, CONTROLLER_ACCESS_READ, false);
    int count = ret == ESP_OK ? uart_read_bytes(self->port, data, length, pdMS_TO_TICKS(timeout)) : -1;
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK || count < 0) {
        m_del(uint8_t, data, length ? length : 1);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("UART read failed"));
    }
    mp_obj_t result = mp_obj_new_bytes(data, count);
    m_del(uint8_t, data, length ? length : 1);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(uart_read_obj, 1, 3, uart_read);

static mp_obj_t uart_write(mp_obj_t self_in, mp_obj_t data_in)
{
    controller_uart_obj_t *self = MP_OBJ_TO_PTR(self_in);
    mp_buffer_info_t data;
    mp_get_buffer_raise(data_in, &data, MP_BUFFER_READ);
    if (data.len > CONTROLLER_TRANSFER_LIMIT) {
        mp_raise_ValueError(MP_ERROR_TEXT("UART transfer too large"));
    }
    if (!resource_lock()) {
        mp_raise_OSError(MP_ETIMEDOUT);
    }
    esp_err_t ret = check_resource(&self->resource, board_uart_config()->tx, CONTROLLER_ACCESS_WRITE, true);
    int count = ret == ESP_OK ? uart_write_bytes(self->port, data.buf, data.len) : -1;
    if (ret == ESP_OK && count == (int)data.len) {
        ret = uart_wait_tx_done(self->port, pdMS_TO_TICKS(1000));
    }
    resource_unlock();
    if (ret == ESP_ERR_NOT_ALLOWED) {
        mp_raise_OSError(MP_EACCES);
    }
    if (ret != ESP_OK || count != (int)data.len) {
        raise_resource_error(ret == ESP_OK ? ESP_FAIL : ret);
    }
    return MP_OBJ_NEW_SMALL_INT(count);
}
static MP_DEFINE_CONST_FUN_OBJ_2(uart_write_obj, uart_write);

static const mp_rom_map_elem_t uart_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_any), MP_ROM_PTR(&uart_any_obj) },
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&uart_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&uart_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&uart_close_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&uart_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&uart_close_obj) },
};
static MP_DEFINE_CONST_DICT(uart_locals, uart_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(controller_uart_type, MP_QSTR_UART, MP_TYPE_FLAG_NONE,
    make_new, uart_make_new, locals_dict, &uart_locals);

static mp_obj_t controller_resources(void)
{
    const char *manifest = board_resource_manifest();
    return mp_obj_new_str(manifest, strlen(manifest));
}
static MP_DEFINE_CONST_FUN_OBJ_0(controller_resources_obj, controller_resources);

static mp_obj_t controller_permissions(void)
{
    char status[2048];
    controller_authorization_status(status, sizeof(status));
    return mp_obj_new_str(status, strlen(status));
}
static MP_DEFINE_CONST_FUN_OBJ_0(controller_permissions_obj, controller_permissions);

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
    { MP_ROM_QSTR(MP_QSTR_PWM), MP_ROM_PTR(&controller_pwm_type) },
    { MP_ROM_QSTR(MP_QSTR_ADC), MP_ROM_PTR(&controller_adc_type) },
    { MP_ROM_QSTR(MP_QSTR_I2C), MP_ROM_PTR(&controller_i2c_type) },
    { MP_ROM_QSTR(MP_QSTR_SPI), MP_ROM_PTR(&controller_spi_type) },
    { MP_ROM_QSTR(MP_QSTR_UART), MP_ROM_PTR(&controller_uart_type) },
    { MP_ROM_QSTR(MP_QSTR_IN), MP_OBJ_NEW_SMALL_INT(0) },
    { MP_ROM_QSTR(MP_QSTR_OUT), MP_OBJ_NEW_SMALL_INT(1) },
    { MP_ROM_QSTR(MP_QSTR_OPEN_DRAIN), MP_OBJ_NEW_SMALL_INT(2) },
    { MP_ROM_QSTR(MP_QSTR_PULL_NONE), MP_OBJ_NEW_SMALL_INT(0) },
    { MP_ROM_QSTR(MP_QSTR_PULL_UP), MP_OBJ_NEW_SMALL_INT(1) },
    { MP_ROM_QSTR(MP_QSTR_PULL_DOWN), MP_OBJ_NEW_SMALL_INT(2) },
    { MP_ROM_QSTR(MP_QSTR_resources), MP_ROM_PTR(&controller_resources_obj) },
    { MP_ROM_QSTR(MP_QSTR_permissions), MP_ROM_PTR(&controller_permissions_obj) },
    { MP_ROM_QSTR(MP_QSTR_memory), MP_ROM_PTR(&controller_memory_obj) },
};
static MP_DEFINE_CONST_DICT(controller_module_globals, controller_module_globals_table);

const mp_obj_module_t controller_module = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&controller_module_globals,
};
MP_REGISTER_MODULE(MP_QSTR_controller, controller_module);
