#include "cloud.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_heap_caps.h"

static void *cloud_psram_malloc(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
}

void cloud_config_init(void)
{
    static bool initialized;
    if (!initialized) {
        cJSON_Hooks hooks = {cloud_psram_malloc, free};
        cJSON_InitHooks(&hooks);
        initialized = true;
    }
}
static char *read_text(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    char *data = malloc(32769);
    if (!data) {
        fclose(file);
        return NULL;
    }
    size_t len = fread(data, 1, 32768, file);
    fclose(file);
    data[len] = '\0';
    return data;
}

static esp_err_t write_json(const char *path, cJSON *root)
{
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }
    mkdir("/sdcard/system", 0775);
    mkdir("/sdcard/system/config", 0775);
    char temp[160];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    FILE *file = fopen(temp, "wb");
    if (!file) {
        free(text);
        return ESP_FAIL;
    }
    size_t len = strlen(text);
    bool ok = fwrite(text, 1, len, file) == len && fflush(file) == 0 && fsync(fileno(file)) == 0;
    free(text);
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(temp);
        return ESP_FAIL;
    }
    unlink(path);
    return rename(temp, path) == 0 ? ESP_OK : ESP_FAIL;
}

static cJSON *read_json(const char *path)
{
    char *text = read_text(path);
    if (!text) {
        return NULL;
    }
    cJSON *root = cJSON_Parse(text);
    free(text);
    return root;
}

static void set_string(cJSON *object, const char *name, const char *value)
{
    cJSON_DeleteItemFromObject(object, name);
    cJSON_AddStringToObject(object, name, value ? value : "");
}

static void copy_string(char *target, size_t size, cJSON *object, const char *name)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    if (cJSON_IsString(item) && item->valuestring) {
        snprintf(target, size, "%s", item->valuestring);
    }
}

esp_err_t cloud_config_load(cloud_config_t *config)
{
    cloud_config_init();
    memset(config, 0, sizeof(*config));
    char *text = read_text("/sdcard/system/config/credentials.json");
    if (!text) {
        return ESP_ERR_NOT_FOUND;
    }
    cJSON *root = cJSON_Parse(text);
    free(text);
    if (!root) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root, "profiles");
    cJSON *active = cJSON_GetObjectItemCaseSensitive(root, "active_profile");
    cJSON *profile = cJSON_IsString(active) ? cJSON_GetObjectItemCaseSensitive(profiles, active->valuestring) : NULL;
    if (!profile) {
        profile = cJSON_GetObjectItemCaseSensitive(profiles, "deepseek");
    }
    if (profile) {
        copy_string(config->base_url, sizeof(config->base_url), profile, "base_url");
        copy_string(config->api_key, sizeof(config->api_key), profile, "api_key");
        copy_string(config->model, sizeof(config->model), profile, "llm_model");
        copy_string(config->asr_url, sizeof(config->asr_url), profile, "asr_url");
        copy_string(config->asr_api_key, sizeof(config->asr_api_key), profile, "asr_api_key");
        copy_string(config->search_url, sizeof(config->search_url), profile, "search_url");
        copy_string(config->search_api_key, sizeof(config->search_api_key), profile, "search_api_key");
        copy_string(config->fetch_url, sizeof(config->fetch_url), profile, "fetch_url");
        copy_string(config->fetch_api_key, sizeof(config->fetch_api_key), profile, "fetch_api_key");
    }
    config->context_limit = 64 * 1024;
    cJSON *context_limit = cJSON_GetObjectItemCaseSensitive(profile, "context_limit_kib");
    if (cJSON_IsNumber(context_limit) && context_limit->valueint >= 16 && context_limit->valueint <= 256) {
        config->context_limit = context_limit->valueint * 1024;
    }
    cJSON *allow = cJSON_GetObjectItemCaseSensitive(root, "allow_program_ai");
    config->allow_program_ai = cJSON_IsTrue(allow);
    cJSON *limit = cJSON_GetObjectItemCaseSensitive(root, "max_program_ai_calls");
    config->max_program_ai_calls = cJSON_IsNumber(limit) && limit->valueint > 0 ? limit->valueint : 20;
    cJSON_Delete(root);

    text = read_text("/sdcard/system/config/wifi.json");
    if (text) {
        root = cJSON_Parse(text);
        free(text);
        if (root) {
            copy_string(config->ssid, sizeof(config->ssid), root, "ssid");
            copy_string(config->password, sizeof(config->password), root, "password");
            cJSON_Delete(root);
        }
    }
    return ESP_OK;
}

esp_err_t cloud_config_save_wifi(const char *ssid, const char *password)
{
    if (!ssid) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(root, "ssid", ssid);
    cJSON_AddStringToObject(root, "password", password ? password : "");
    return write_json("/sdcard/system/config/wifi.json", root);
}

esp_err_t cloud_config_save_profile(const cloud_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = read_json("/sdcard/system/config/credentials.json");
    if (!root) {
        root = cJSON_CreateObject();
    }
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    cJSON *profiles = cJSON_GetObjectItemCaseSensitive(root, "profiles");
    if (!cJSON_IsObject(profiles)) {
        cJSON_DeleteItemFromObject(root, "profiles");
        profiles = cJSON_CreateObject();
        cJSON_AddItemToObject(root, "profiles", profiles);
    }
    const char *active = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "active_profile"));
    if (!active || !*active) {
        active = "deepseek";
        set_string(root, "active_profile", active);
    }
    cJSON *profile = cJSON_GetObjectItemCaseSensitive(profiles, active);
    if (!cJSON_IsObject(profile)) {
        profile = cJSON_CreateObject();
        cJSON_AddItemToObject(profiles, active, profile);
    }
    set_string(profile, "base_url", config->base_url);
    set_string(profile, "api_key", config->api_key);
    set_string(profile, "llm_model", config->model);
    set_string(profile, "asr_url", config->asr_url);
    set_string(profile, "asr_api_key", config->asr_api_key);
    set_string(profile, "search_url", config->search_url);
    set_string(profile, "search_api_key", config->search_api_key);
    set_string(profile, "fetch_url", config->fetch_url);
    set_string(profile, "fetch_api_key", config->fetch_api_key);
    cJSON_DeleteItemFromObject(profile, "context_limit_kib");
    cJSON_AddNumberToObject(profile, "context_limit_kib", config->context_limit > 0 ? config->context_limit / 1024 : 64);
    return write_json("/sdcard/system/config/credentials.json", root);
}

bool cloud_config_has_llm(const cloud_config_t *config)
{
    return config->base_url[0] && config->api_key[0] && strcmp(config->api_key, "paste-your-key-here") != 0;
}

bool cloud_config_has_asr(const cloud_config_t *config)
{
    return (config->asr_url[0] || config->base_url[0]) &&
           (config->asr_api_key[0] || cloud_config_has_llm(config));
}

bool cloud_config_has_wifi(const cloud_config_t *config)
{
    return config->ssid[0] != '\0';
}

void cloud_config_clear(cloud_config_t *config)
{
    memset(config, 0, sizeof(*config));
}
