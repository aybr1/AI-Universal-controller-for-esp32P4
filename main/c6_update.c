#include "c6_update.h"

#include "esp_check.h"
#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "c6_update";
extern const uint8_t c6_firmware_start[] asm("_binary_network_adapter_bin_start");
extern const uint8_t c6_firmware_end[] asm("_binary_network_adapter_bin_end");

esp_err_t c6_update_if_needed(void)
{
    esp_hosted_coprocessor_fwver_t version;
    esp_err_t ret = esp_hosted_get_coprocessor_fwversion(&version);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Cannot read C6 version: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "C6 firmware: %lu.%lu.%lu", (unsigned long)version.major1,
             (unsigned long)version.minor1, (unsigned long)version.patch1);
    if (version.major1 == 2 && version.minor1 == 11 && version.patch1 == 6) {
        return ESP_OK;
    }

    size_t remaining = c6_firmware_end - c6_firmware_start;
    const uint8_t *data = c6_firmware_start;
    ESP_LOGW(TAG, "Updating C6 to 2.11.6, %u bytes", (unsigned)remaining);
    ESP_RETURN_ON_ERROR(esp_hosted_slave_ota_begin(), TAG, "OTA begin");
    while (remaining) {
        uint32_t chunk = remaining > 1400 ? 1400 : remaining;
        ret = esp_hosted_slave_ota_write((uint8_t *)data, chunk);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "OTA write failed: %s", esp_err_to_name(ret));
            return ret;
        }
        data += chunk;
        remaining -= chunk;
    }
    ESP_RETURN_ON_ERROR(esp_hosted_slave_ota_end(), TAG, "OTA end");

    if (version.major1 > 2 || (version.major1 == 2 && version.minor1 >= 6)) {
        ESP_RETURN_ON_ERROR(esp_hosted_slave_ota_activate(), TAG, "OTA activate");
    }
    ESP_LOGI(TAG, "C6 update complete; restarting host");
    esp_restart();
}
