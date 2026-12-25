#include "resource_installer.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "esp_log.h"

extern const uint8_t resource_bundle_start[] asm("_binary_resource_bundle_bin_start");
extern const uint8_t resource_bundle_end[] asm("_binary_resource_bundle_bin_end");

static const char *TAG = "resources";

static uint16_t read_u16(const uint8_t **cursor)
{
    const uint8_t *p = *cursor;
    *cursor += 2;
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32(const uint8_t **cursor)
{
    const uint8_t *p = *cursor;
    *cursor += 4;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool safe_resource_path(const char *path)
{
    if (!*path || path[0] == '/' || strchr(path, '\\')) {
        return false;
    }
    const char *part = path;
    while (*part) {
        const char *end = strchr(part, '/');
        size_t len = end ? (size_t)(end - part) : strlen(part);
        if ((len == 1 && part[0] == '.') || (len == 2 && part[0] == '.' && part[1] == '.')) {
            return false;
        }
        part = end ? end + 1 : part + len;
    }
    return strncmp(path, "resources/", 10) == 0 || strncmp(path, "workspaces/offline_demo/", 24) == 0;
}

static int make_parents(char *path)
{
    for (char *p = path + 8; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(path, 0775);
            *p = '/';
        }
    }
    return 0;
}

esp_err_t resource_install_missing(void)
{
    if (!board_sdcard_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t *cursor = resource_bundle_start;
    const uint8_t *end = resource_bundle_end;
    if ((size_t)(end - cursor) < 8 || memcmp(cursor, "UCRES1\0", 7) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    cursor += 7;
    uint16_t count = read_u16(&cursor);
    uint16_t installed = 0;
    uint16_t skipped = 0;
    for (uint16_t index = 0; index < count; ++index) {
        if ((size_t)(end - cursor) < 6) {
            return ESP_ERR_INVALID_SIZE;
        }
        uint16_t path_len = read_u16(&cursor);
        uint32_t data_len = read_u32(&cursor);
        if (!path_len || path_len >= 192 || (size_t)(end - cursor) < (size_t)path_len + data_len) {
            return ESP_ERR_INVALID_SIZE;
        }
        char relative[192];
        memcpy(relative, cursor, path_len);
        relative[path_len] = '\0';
        cursor += path_len;
        if (!safe_resource_path(relative)) {
            return ESP_ERR_INVALID_ARG;
        }
        char target[256];
        if (snprintf(target, sizeof(target), "/sdcard/%s", relative) >= sizeof(target)) {
            return ESP_ERR_INVALID_SIZE;
        }
        make_parents(target);
        FILE *file = fopen(target, "rb");
        if (file) {
            fclose(file);
            ++skipped;
            cursor += data_len;
            continue;
        }
        file = fopen(target, "wb");
        if (!file) {
            ESP_LOGE(TAG, "Cannot install %.64s", relative);
            return ESP_FAIL;
        }
        bool ok = fwrite(cursor, 1, data_len, file) == data_len && fflush(file) == 0 && fsync(fileno(file)) == 0;
        if (fclose(file) != 0) {
            ok = false;
        }
        if (!ok) {
            remove(target);
            return ESP_FAIL;
        }
        ++installed;
        cursor += data_len;
    }
    ESP_LOGI(TAG, "RESOURCE_INSTALL_OK installed=%u preserved=%u", installed, skipped);
    return cursor == end ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
