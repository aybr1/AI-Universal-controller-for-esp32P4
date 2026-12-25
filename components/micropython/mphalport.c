#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "controller_runtime.h"
#include "extmod/misc.h"
#include "py/mphal.h"
#include "py/mpstate.h"
#include "py/obj.h"
#include "py/stream.h"
#include "shared/runtime/interrupt_char.h"

TaskHandle_t mp_main_task_handle;
static uint8_t s_stdin_data[256];
ringbuf_t stdin_ringbuf = {s_stdin_data, sizeof(s_stdin_data), 0, 0};
portMUX_TYPE mp_atomic_mux = portMUX_INITIALIZER_UNLOCKED;

uintptr_t mp_hal_stdio_poll(uintptr_t poll_flags)
{
    uintptr_t ret = 0;
    if ((poll_flags & MP_STREAM_POLL_RD) && ringbuf_peek(&stdin_ringbuf) != -1) {
        ret |= MP_STREAM_POLL_RD;
    }
    if (poll_flags & MP_STREAM_POLL_WR) {
        ret |= MP_STREAM_POLL_WR;
    }
    return ret;
}

int mp_hal_stdin_rx_chr(void)
{
    for (;;) {
        int c = ringbuf_get(&stdin_ringbuf);
        if (c != -1) {
            return c;
        }
        MICROPY_EVENT_POLL_HOOK
    }
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len)
{
    extern void controller_runtime_output_write(const char *data, size_t len);
    controller_runtime_output_write(str, len);
    return len;
}

mp_uint_t mp_hal_ticks_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void mp_hal_delay_ms(mp_uint_t ms)
{
    uint64_t end = esp_timer_get_time() + (uint64_t)ms * 1000;
    while (esp_timer_get_time() < end) {
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
        MP_THREAD_GIL_EXIT();
        ulTaskNotifyTake(pdFALSE, 1);
        MP_THREAD_GIL_ENTER();
    }
}

void mp_hal_delay_us(mp_uint_t us)
{
    uint64_t end = esp_timer_get_time() + us;
    while (esp_timer_get_time() < end) {
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
    }
}

uint64_t mp_hal_time_ns(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000000ULL + (uint64_t)tv.tv_usec * 1000ULL;
}

void mp_hal_wake_main_task(void)
{
    if (mp_main_task_handle) {
        xTaskNotifyGive(mp_main_task_handle);
    }
}

void mp_hal_wake_main_task_from_isr(void)
{
    if (!mp_main_task_handle) {
        return;
    }
    BaseType_t wake = pdFALSE;
    vTaskNotifyGiveFromISR(mp_main_task_handle, &wake);
    if (wake == pdTRUE) {
        portYIELD_FROM_ISR();
    }
}

void mp_hal_get_random(size_t n, uint8_t *buf)
{
    uint32_t random = 0;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 3) == 0) {
            random = esp_random();
        }
        buf[i] = random;
        random >>= 8;
    }
}

uint32_t mp_hal_get_cpu_freq(void)
{
    return 400000000;
}
