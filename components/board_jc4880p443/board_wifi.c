#include "board.h"

#include <stdlib.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"

static const char *TAG = "wifi";
static bool s_started;
static EventGroupHandle_t s_ip_events;

static bool wifi_has_ip(void)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    return netif && esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0;
}

bool board_wifi_connected(void)
{
    return wifi_has_ip();
}

static void ip_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_ip_events, BIT0);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && s_ip_events) {
        xEventGroupClearBits(s_ip_events, BIT0);
    }
}

esp_err_t board_wifi_scan(void)
{
    if (!s_started) {
        ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
        ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "WiFi init");
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "station mode");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "WiFi start");
        s_started = true;
    }

    ESP_RETURN_ON_ERROR(esp_wifi_scan_start(NULL, true), TAG, "WiFi scan");
    uint16_t count = 0;
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_num(&count), TAG, "scan count");
    ESP_LOGI(TAG, "Found %u access points", count);
    uint16_t capacity = count < 10 ? count : 10;
    if (capacity) {
        wifi_ap_record_t *records = calloc(capacity, sizeof(*records));
        ESP_RETURN_ON_FALSE(records, ESP_ERR_NO_MEM, TAG, "scan records");
        esp_err_t ret = esp_wifi_scan_get_ap_records(&capacity, records);
        if (ret == ESP_OK) {
            for (uint16_t i = 0; i < capacity; ++i) {
                ESP_LOGI(TAG, "AP %u: %s, RSSI %d, channel %d", i,
                         records[i].ssid, records[i].rssi, records[i].primary);
            }
        }
        free(records);
        ESP_RETURN_ON_ERROR(ret, TAG, "scan records");
    }
    return ESP_OK;
}

esp_err_t board_wifi_scan_list(char *buffer, size_t size)
{
    if (!buffer || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    buffer[0] = '\0';
    ESP_RETURN_ON_ERROR(board_wifi_scan(), TAG, "WiFi scan");
    uint16_t count = 0;
    ESP_RETURN_ON_ERROR(esp_wifi_scan_get_ap_num(&count), TAG, "scan count");
    uint16_t capacity = count < 12 ? count : 12;
    if (!capacity) {
        return ESP_OK;
    }
    wifi_ap_record_t *records = calloc(capacity, sizeof(*records));
    ESP_RETURN_ON_FALSE(records, ESP_ERR_NO_MEM, TAG, "scan records");
    esp_err_t ret = esp_wifi_scan_get_ap_records(&capacity, records);
    if (ret == ESP_OK) {
        for (uint16_t i = 0; i < capacity; ++i) {
            bool duplicate = false;
            for (char *cursor = buffer; *cursor;) {
                char *end = strchr(cursor, '\n');
                size_t len = end ? (size_t)(end - cursor) : strlen(cursor);
                if (len == strlen((const char *)records[i].ssid) &&
                    !strncmp(cursor, (const char *)records[i].ssid, len)) {
                    duplicate = true;
                    break;
                }
                cursor = end ? end + 1 : cursor + len;
            }
            if (!records[i].ssid[0] || duplicate) {
                continue;
            }
            size_t used = strlen(buffer);
            int len = snprintf(buffer + used, size - used, "%s\n", records[i].ssid);
            if (len < 0 || (size_t)len >= size - used) {
                ret = ESP_ERR_INVALID_SIZE;
                break;
            }
        }
    }
    free(records);
    return ret;
}

esp_err_t board_wifi_disconnect(void)
{
    if (!s_started) {
        return ESP_OK;
    }
    if (s_ip_events) {
        xEventGroupClearBits(s_ip_events, BIT0);
    }
    return esp_wifi_disconnect();
}

esp_err_t board_wifi_connect(const char *ssid, const char *password)
{
    if (!ssid || !*ssid) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t current = {0};
    bool same_network = s_started && esp_wifi_get_config(WIFI_IF_STA, &current) == ESP_OK &&
                        !strcmp((const char *)current.sta.ssid, ssid);
    if (wifi_has_ip() && same_network) {
        if (s_ip_events) {
            xEventGroupSetBits(s_ip_events, BIT0);
        }
        return ESP_OK;
    }
    if (wifi_has_ip() && !same_network) {
        ESP_RETURN_ON_ERROR(esp_wifi_disconnect(), TAG, "disconnect previous network");
    }
    if (!s_started) {
        ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
        ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        ESP_RETURN_ON_ERROR(esp_wifi_init(&config), TAG, "WiFi init");
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "station mode");
        s_ip_events = xEventGroupCreate();
        ESP_RETURN_ON_FALSE(s_ip_events, ESP_ERR_NO_MEM, TAG, "IP events");
        ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event_handler, NULL), TAG, "IP handler");
        ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, ip_event_handler, NULL), TAG, "disconnect handler");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "WiFi start");
        s_started = true;
    }
    if (!s_ip_events) {
        s_ip_events = xEventGroupCreate();
        ESP_RETURN_ON_FALSE(s_ip_events, ESP_ERR_NO_MEM, TAG, "IP events");
        ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event_handler, NULL), TAG, "IP handler");
        ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, ip_event_handler, NULL), TAG, "disconnect handler");
    }
    if (s_ip_events && (xEventGroupGetBits(s_ip_events) & BIT0)) {
        return ESP_OK;
    }
    wifi_config_t config = {0};
    strncpy((char *)config.sta.ssid, ssid, sizeof(config.sta.ssid) - 1);
    if (password) {
        strncpy((char *)config.sta.password, password, sizeof(config.sta.password) - 1);
    }
    config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    config.sta.pmf_cfg.capable = true;
    xEventGroupClearBits(s_ip_events, BIT0);
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &config), TAG, "station config");
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "connect");
    EventBits_t bits = xEventGroupWaitBits(s_ip_events, BIT0, pdTRUE, pdFALSE, pdMS_TO_TICKS(20000));
    return (bits & BIT0) || wifi_has_ip() ? ESP_OK : ESP_ERR_TIMEOUT;
}
