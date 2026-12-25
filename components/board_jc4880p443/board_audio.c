#include "board.h"

#include <stdlib.h>

#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "es8311_codec.h"

static const char *TAG = "audio";
static esp_codec_dev_handle_t s_record;
static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;

esp_err_t board_audio_init(void)
{
    if (s_record) {
        return ESP_OK;
    }
    if (!board_i2c_handle()) {
        return ESP_ERR_INVALID_STATE;
    }

    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, &s_tx, &s_rx), TAG, "I2S channel");
    const i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = GPIO_NUM_13,
            .bclk = GPIO_NUM_12,
            .ws = GPIO_NUM_10,
            .dout = GPIO_NUM_9,
            .din = GPIO_NUM_48,
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &standard), TAG, "I2S TX");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &standard), TAG, "I2S RX");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "I2S TX enable");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "I2S RX enable");

    audio_codec_i2s_cfg_t data_config = {
        .port = I2S_NUM_0,
        .tx_handle = s_tx,
        .rx_handle = s_rx,
    };
    const audio_codec_data_if_t *data = audio_codec_new_i2s_data(&data_config);
    ESP_RETURN_ON_FALSE(data, ESP_FAIL, TAG, "I2S data interface");

    audio_codec_i2c_cfg_t control_config = {
        .port = I2C_NUM_1,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = board_i2c_handle(),
    };
    const audio_codec_ctrl_if_t *control = audio_codec_new_i2c_ctrl(&control_config);
    ESP_RETURN_ON_FALSE(control, ESP_FAIL, TAG, "I2C control interface");
    const audio_codec_gpio_if_t *gpio = audio_codec_new_gpio();
    esp_codec_dev_hw_gain_t gain = {
        .pa_voltage = 5.0,
        .codec_dac_voltage = 3.3,
    };
    es8311_codec_cfg_t codec_config = {
        .ctrl_if = control,
        .gpio_if = gpio,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = GPIO_NUM_11,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .hw_gain = gain,
    };
    const audio_codec_if_t *codec = es8311_codec_new(&codec_config);
    ESP_RETURN_ON_FALSE(codec, ESP_FAIL, TAG, "ES8311 interface");
    esp_codec_dev_cfg_t device_config = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = codec,
        .data_if = data,
    };
    s_record = esp_codec_dev_new(&device_config);
    ESP_RETURN_ON_FALSE(s_record, ESP_FAIL, TAG, "recording device");

    esp_codec_dev_sample_info_t sample = {
        .sample_rate = 16000,
        .channel = 1,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_record, &sample), TAG, "open recording");
    ESP_RETURN_ON_ERROR(esp_codec_dev_set_in_gain(s_record, 24.0), TAG, "microphone gain");
    return ESP_OK;
}

static void wav_u16(uint8_t *data, uint16_t value)
{
    data[0] = value;
    data[1] = value >> 8;
}

static void wav_u32(uint8_t *data, uint32_t value)
{
    data[0] = value;
    data[1] = value >> 8;
    data[2] = value >> 16;
    data[3] = value >> 24;
}

esp_err_t board_audio_record_wav_cancellable(uint32_t duration_ms, volatile bool *stop, uint8_t **data, size_t *len)
{
    if (!s_record || duration_ms == 0 || duration_ms > 120000 || !data || !len) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t samples = (size_t)16000 * duration_ms / 1000;
    size_t payload = samples * sizeof(int16_t);
    uint8_t *wav = heap_caps_malloc(44 + payload, MALLOC_CAP_SPIRAM);
    if (!wav) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(wav, "RIFF", 4);
    wav_u32(wav + 4, 36 + payload);
    memcpy(wav + 8, "WAVEfmt ", 8);
    wav_u32(wav + 16, 16);
    wav_u16(wav + 20, 1);
    wav_u16(wav + 22, 1);
    wav_u32(wav + 24, 16000);
    wav_u32(wav + 28, 32000);
    wav_u16(wav + 32, 2);
    wav_u16(wav + 34, 16);
    memcpy(wav + 36, "data", 4);
    wav_u32(wav + 40, payload);

    size_t done = 0;
    while (done < payload && (!stop || !*stop)) {
        size_t chunk = payload - done;
        if (chunk > 3200) {
            chunk = 3200;
        }
        int ret = esp_codec_dev_read(s_record, wav + 44 + done, chunk);
        if (ret != ESP_OK) {
            free(wav);
            return ret;
        }
        done += chunk;
    }
    if (!done) {
        free(wav);
        return ESP_ERR_INVALID_STATE;
    }
    wav_u32(wav + 4, 36 + done);
    wav_u32(wav + 40, done);
    *data = wav;
    *len = 44 + done;
    return ESP_OK;
}

esp_err_t board_audio_record_wav(uint32_t duration_ms, uint8_t **data, size_t *len)
{
    return board_audio_record_wav_cancellable(duration_ms, NULL, data, len);
}

esp_err_t board_audio_record_probe(void)
{
    if (!s_record) {
        return ESP_ERR_INVALID_STATE;
    }
    enum { SAMPLE_COUNT = 1600 };
    int16_t *samples = malloc(SAMPLE_COUNT * sizeof(*samples));
    if (!samples) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t ret = esp_codec_dev_read(s_record, samples, SAMPLE_COUNT * sizeof(*samples));
    if (ret == ESP_OK) {
        uint32_t energy = 0;
        int peak = 0;
        for (size_t i = 0; i < SAMPLE_COUNT; ++i) {
            int value = samples[i];
            int magnitude = abs(value);
            energy += magnitude;
            if (magnitude > peak) {
                peak = magnitude;
            }
        }
        ESP_LOGI(TAG, "Microphone 100 ms capture: mean=%lu peak=%d",
                 (unsigned long)(energy / SAMPLE_COUNT), peak);
    }
    free(samples);
    return ret;
}
