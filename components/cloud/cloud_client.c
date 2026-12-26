#include "cloud.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define RESPONSE_LIMIT (256 * 1024)
static const char *TAG = "cloud";
static char s_last_error[40] = "NONE";
static StaticSemaphore_t s_http_mutex_storage;
static SemaphoreHandle_t s_http_mutex;
static portMUX_TYPE s_http_init_lock = portMUX_INITIALIZER_UNLOCKED;

static bool http_lock(void)
{
    portENTER_CRITICAL(&s_http_init_lock);
    if (!s_http_mutex) {
        s_http_mutex = xSemaphoreCreateMutexStatic(&s_http_mutex_storage);
    }
    portEXIT_CRITICAL(&s_http_init_lock);
    if (!s_http_mutex || xSemaphoreTake(s_http_mutex, pdMS_TO_TICKS(90000)) != pdTRUE) {
        snprintf(s_last_error, sizeof(s_last_error), "CLOUD_BUSY");
        return false;
    }
    return true;
}

static void http_unlock(void)
{
    xSemaphoreGive(s_http_mutex);
}

const char *cloud_last_error(void)
{
    return s_last_error;
}

typedef struct {
    char *data;
    size_t len;
    bool truncated;
    bool streaming;
    size_t parse_pos;
    char *content;
    size_t content_len;
    cJSON *tool_calls;
    cloud_delta_callback_t callback;
    void *callback_data;
} response_t;

static void response_dispose_stream(response_t *response)
{
    free(response->content);
    response->content = NULL;
    cJSON_Delete(response->tool_calls);
    response->tool_calls = NULL;
}

static void json_set_string(cJSON *object, const char *name, const char *value)
{
    cJSON_DeleteItemFromObject(object, name);
    cJSON_AddStringToObject(object, name, value);
}

static void stream_tool_call(response_t *response, cJSON *delta)
{
    int index = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(delta, "index"));
    cJSON *call = cJSON_GetArrayItem(response->tool_calls, index);
    if (!call) {
        call = cJSON_CreateObject();
        cJSON_AddItemToArray(response->tool_calls, call);
    }
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(delta, "id"));
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(delta, "type"));
    if (id) {
        json_set_string(call, "id", id);
    }
    if (type) {
        json_set_string(call, "type", type);
    }
    cJSON *function = cJSON_GetObjectItemCaseSensitive(delta, "function");
    if (!cJSON_IsObject(function)) {
        return;
    }
    cJSON *target = cJSON_GetObjectItemCaseSensitive(call, "function");
    if (!cJSON_IsObject(target)) {
        target = cJSON_CreateObject();
        cJSON_AddItemToObject(call, "function", target);
    }
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(function, "name"));
    const char *arguments = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(function, "arguments"));
    if (name) {
        json_set_string(target, "name", name);
    }
    if (arguments) {
        const char *previous = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(target, "arguments"));
        size_t previous_len = previous ? strlen(previous) : 0;
        size_t arguments_len = strlen(arguments);
        char *combined = malloc(previous_len + arguments_len + 1);
        if (!combined) {
            response->truncated = true;
            return;
        }
        if (previous) {
            memcpy(combined, previous, previous_len);
        }
        memcpy(combined + previous_len, arguments, arguments_len + 1);
        json_set_string(target, "arguments", combined);
        free(combined);
    }
}

static void stream_delta(response_t *response, cJSON *root)
{
    cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    cJSON *delta = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(choices, 0), "delta");
    const char *reasoning = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(delta, "reasoning_content"));
    if (reasoning && *reasoning && response->callback) {
        response->callback(reasoning, response->callback_data);
    }
    const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(delta, "content"));
    if (content && *content) {
        size_t len = strlen(content);
        size_t room = RESPONSE_LIMIT - response->content_len;
        size_t copy = len < room ? len : room;
        memcpy(response->content + response->content_len, content, copy);
        response->content_len += copy;
        response->content[response->content_len] = '\0';
        if (copy != len) {
            response->truncated = true;
        }
        if (response->callback) {
            response->callback(content, response->callback_data);
        }
    }
    cJSON *calls = cJSON_GetObjectItemCaseSensitive(delta, "tool_calls");
    cJSON *call;
    cJSON_ArrayForEach(call, calls) {
        stream_tool_call(response, call);
    }
}

static void stream_lines(response_t *response)
{
    while (response->parse_pos < response->len) {
        char *start = response->data + response->parse_pos;
        char *newline = memchr(start, '\n', response->len - response->parse_pos);
        if (!newline) {
            return;
        }
        size_t line_len = (size_t)(newline - start);
        response->parse_pos += line_len + 1;
        if (line_len && start[line_len - 1] == '\r') {
            --line_len;
        }
        if (line_len < 5 || memcmp(start, "data:", 5)) {
            continue;
        }
        start += 5;
        line_len -= 5;
        if (line_len && *start == ' ') {
            ++start;
            --line_len;
        }
        if (line_len == 6 && !memcmp(start, "[DONE]", 6)) {
            continue;
        }
        cJSON *root = cJSON_ParseWithLength(start, line_len);
        if (root) {
            stream_delta(response, root);
            cJSON_Delete(root);
        }
    }
}

static esp_err_t http_event(esp_http_client_event_t *event)
{
    response_t *response = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_DATA) {
        size_t room = RESPONSE_LIMIT - response->len;
        size_t copy = event->data_len < room ? event->data_len : room;
        memcpy(response->data + response->len, event->data, copy);
        response->len += copy;
        response->data[response->len] = '\0';
        if (copy != event->data_len) {
            response->truncated = true;
        }
        if (response->streaming) {
            stream_lines(response);
            if (response->parse_pos) {
                response->len -= response->parse_pos;
                memmove(response->data, response->data + response->parse_pos, response->len + 1);
                response->parse_pos = 0;
            }
        }
    }
    return ESP_OK;
}

static int make_url(char *url, size_t size, const char *base, const char *override, const char *path)
{
    if (override && *override) {
        return snprintf(url, size, "%s", override) < size ? 0 : -1;
    }
    size_t base_len = strlen(base);
    while (base_len && base[base_len - 1] == '/') {
        --base_len;
    }
    return snprintf(url, size, "%.*s%s", (int)base_len, base, path) < size ? 0 : -1;
}

static esp_err_t cloud_post_unlocked(const cloud_config_t *config, const char *path, cJSON *body, response_t *response,
                                     const char *override_url, const char *override_key)
{
    snprintf(s_last_error, sizeof(s_last_error), "TRANSPORT_ERROR");
    char url[256];
    if (make_url(url, sizeof(url), config->base_url, override_url, path) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    char *payload = cJSON_PrintUnformatted(body);
    if (!payload) {
        return ESP_ERR_NO_MEM;
    }
    char authorization[224];
    snprintf(authorization, sizeof(authorization), "Bearer %s", override_key && *override_key ? override_key : config->api_key);
    response->data = heap_caps_calloc(1, RESPONSE_LIMIT + 1, MALLOC_CAP_SPIRAM);
    if (!response->data) {
        free(payload);
        return ESP_ERR_NO_MEM;
    }
    response->len = 0;
    response->truncated = false;
    esp_http_client_config_t http = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .event_handler = http_event,
        .user_data = response,
        .timeout_ms = 30000,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http);
    if (!client) {
        free(payload);
        free(response->data);
        return ESP_FAIL;
    }
    esp_http_client_set_header(client, "Authorization", authorization);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, payload, strlen(payload));
    esp_err_t ret = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    free(payload);
    if (ret == ESP_OK && status != 200) {
        cJSON *error_root = cJSON_Parse(response->data);
        cJSON *error = cJSON_GetObjectItemCaseSensitive(error_root, "error");
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(error, "type"));
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(error, "code"));
        const char *message = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(error, "message"));
        ESP_LOGW(TAG, "HTTP %d type=%s code=%s message=%.192s", status,
                 type ? type : "unknown", code ? code : "unknown", message ? message : "none");
        cJSON_Delete(error_root);
        snprintf(s_last_error, sizeof(s_last_error), "HTTP_%d", status);
        ret = ESP_FAIL;
    } else if (ret == ESP_OK && response->truncated) {
        snprintf(s_last_error, sizeof(s_last_error), "RESPONSE_TOO_LARGE");
        ret = ESP_ERR_INVALID_SIZE;
    }
    if (ret != ESP_OK) {
        free(response->data);
        response->data = NULL;
    }
    return ret;
}

static esp_err_t cloud_post(const cloud_config_t *config, const char *path, cJSON *body, response_t *response,
                            const char *override_url, const char *override_key)
{
    if (!http_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = cloud_post_unlocked(config, path, body, response, override_url, override_key);
    http_unlock();
    return ret;
}

cJSON *cloud_agent_call(const cloud_config_t *config, cJSON *messages, cJSON *tools)
{
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "model", config->model[0] ? config->model : "deepseek-flash");
    cJSON_AddItemToObject(body, "messages", cJSON_Duplicate(messages, true));
    cJSON_AddBoolToObject(body, "stream", false);
    if (tools) {
        cJSON_AddItemToObject(body, "tools", cJSON_Duplicate(tools, true));
        cJSON_AddStringToObject(body, "tool_choice", "auto");
        ESP_LOGI(TAG, "LLM tools=%d, default thinking mode", cJSON_GetArraySize(tools));
    }
    response_t response = {0};
    esp_err_t ret = cloud_post(config, "/chat/completions", body, &response, NULL, NULL);
    cJSON_Delete(body);
    if (ret != ESP_OK) {
        return NULL;
    }
    cJSON *root = cJSON_Parse(response.data);
    free(response.data);
    if (!root) {
        snprintf(s_last_error, sizeof(s_last_error), "INVALID_JSON");
        return NULL;
    }
    cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
    cJSON *message = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(choices, 0), "message");
    if (!message) {
        cJSON_Delete(root);
        snprintf(s_last_error, sizeof(s_last_error), "MISSING_MESSAGE");
        return NULL;
    }
    cJSON *copy = cJSON_Duplicate(message, true);
    cJSON_Delete(root);
    snprintf(s_last_error, sizeof(s_last_error), "%s", copy ? "NONE" : "OUT_OF_MEMORY");
    return copy;
}

cJSON *cloud_agent_call_stream(const cloud_config_t *config, cJSON *messages, cJSON *tools,
                               cloud_delta_callback_t callback, void *user_data)
{
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "model", config->model[0] ? config->model : "deepseek-flash");
    cJSON_AddItemToObject(body, "messages", cJSON_Duplicate(messages, true));
    cJSON_AddBoolToObject(body, "stream", true);
    if (tools) {
        cJSON_AddItemToObject(body, "tools", cJSON_Duplicate(tools, true));
        cJSON_AddStringToObject(body, "tool_choice", "auto");
        ESP_LOGI(TAG, "LLM tools=%d, streaming with default thinking mode", cJSON_GetArraySize(tools));
    }
    response_t response = {
        .streaming = true,
        .callback = callback,
        .callback_data = user_data,
        .content = heap_caps_calloc(1, RESPONSE_LIMIT + 1, MALLOC_CAP_SPIRAM),
        .tool_calls = cJSON_CreateArray(),
    };
    if (!response.content || !response.tool_calls) {
        cJSON_Delete(body);
        response_dispose_stream(&response);
        snprintf(s_last_error, sizeof(s_last_error), "OUT_OF_MEMORY");
        return NULL;
    }
    esp_err_t ret = cloud_post(config, "/chat/completions", body, &response, NULL, NULL);
    cJSON_Delete(body);
    if (ret != ESP_OK) {
        response_dispose_stream(&response);
        return NULL;
    }
    free(response.data);
    cJSON *message = cJSON_CreateObject();
    if (message) {
        cJSON_AddStringToObject(message, "role", "assistant");
        cJSON_AddStringToObject(message, "content", response.content);
        if (cJSON_GetArraySize(response.tool_calls)) {
            cJSON_AddItemToObject(message, "tool_calls", response.tool_calls);
            response.tool_calls = NULL;
        }
    }
    response_dispose_stream(&response);
    snprintf(s_last_error, sizeof(s_last_error), "%s", message ? "NONE" : "OUT_OF_MEMORY");
    return message;
}

esp_err_t cloud_chat(const cloud_config_t *config, const char *prompt, char **answer)
{
    cJSON *messages = cJSON_CreateArray();
    cJSON *message = cJSON_CreateObject();
    cJSON_AddStringToObject(message, "role", "user");
    cJSON_AddStringToObject(message, "content", prompt);
    cJSON_AddItemToArray(messages, message);
    cJSON *reply = cloud_agent_call(config, messages, NULL);
    cJSON_Delete(messages);
    if (!reply) {
        return ESP_FAIL;
    }
    cJSON *content = cJSON_GetObjectItemCaseSensitive(reply, "content");
    if (!cJSON_IsString(content)) {
        cJSON_Delete(reply);
        return ESP_FAIL;
    }
    *answer = strdup(content->valuestring);
    cJSON_Delete(reply);
    return *answer ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t cloud_search(const cloud_config_t *config, const char *query, char **result)
{
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "query", query);
    cJSON_AddNumberToObject(body, "count", 5);
    cJSON_AddBoolToObject(body, "need_content", false);
    response_t response = {0};
    esp_err_t ret = cloud_post(config, "/v1/tools/search", body, &response, config->search_url, config->search_api_key);
    cJSON_Delete(body);
    if (ret != ESP_OK) {
        return ret;
    }
    *result = response.data;
    snprintf(s_last_error, sizeof(s_last_error), "NONE");
    return ESP_OK;
}

esp_err_t cloud_fetch(const cloud_config_t *config, const char *url, char **result)
{
    cJSON *body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "url", url);
    response_t response = {0};
    esp_err_t ret = cloud_post(config, "/v1/tools/fetch", body, &response, config->fetch_url, config->fetch_api_key);
    cJSON_Delete(body);
    if (ret != ESP_OK) {
        return ret;
    }
    *result = response.data;
    snprintf(s_last_error, sizeof(s_last_error), "NONE");
    return ESP_OK;
}

esp_err_t cloud_stream_selftest(void)
{
    response_t response = {
        .streaming = true,
        .data = heap_caps_calloc(1, RESPONSE_LIMIT + 1, MALLOC_CAP_SPIRAM),
        .content = heap_caps_calloc(1, RESPONSE_LIMIT + 1, MALLOC_CAP_SPIRAM),
    };
    if (!response.data || !response.content) {
        free(response.data);
        response_dispose_stream(&response);
        return ESP_ERR_NO_MEM;
    }
    esp_err_t result = ESP_OK;
    size_t total = 0;
    for (int i = 0; i < 6000 && result == ESP_OK; ++i) {
        char chunk[96];
        int len = snprintf(chunk, sizeof(chunk), "data: {\"choices\":[{\"delta\":{\"content\":\"abcdefgh\"}}]}\r\n");
        int split = len / 2;
        esp_http_client_event_t event = {
            .event_id = HTTP_EVENT_ON_DATA,
            .user_data = &response,
            .data = chunk,
            .data_len = split,
        };
        http_event(&event);
        event.data = chunk + split;
        event.data_len = len - split;
        http_event(&event);
        total += len;
        if (response.truncated || response.len >= sizeof(chunk)) {
            result = ESP_FAIL;
        }
    }
    if (total <= RESPONSE_LIMIT || response.len != 0 || response.content_len != 6000 * 8 || response.truncated) {
        result = ESP_FAIL;
    }
    ESP_LOGI(TAG, "Stream parser selftest: raw=%u content=%u retained=%u result=%s",
             (unsigned)total, (unsigned)response.content_len, (unsigned)response.len, esp_err_to_name(result));
    free(response.data);
    response_dispose_stream(&response);
    return result;
}

static esp_err_t cloud_asr_unlocked(const cloud_config_t *config, const uint8_t *wav, size_t wav_len, char **transcript)
{
    static const char boundary[] = "controller-asr-boundary";
    char prefix[256];
    int prefix_len = snprintf(prefix, sizeof(prefix),
        "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n", boundary);
    char suffix[64];
    int suffix_len = snprintf(suffix, sizeof(suffix), "\r\n--%s--\r\n", boundary);
    if (prefix_len <= 0 || suffix_len <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t total = prefix_len + wav_len + suffix_len;
    uint8_t *body = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!body) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(body, prefix, prefix_len);
    memcpy(body + prefix_len, wav, wav_len);
    memcpy(body + prefix_len + wav_len, suffix, suffix_len);

    response_t response = {0};
    response.data = heap_caps_calloc(1, RESPONSE_LIMIT + 1, MALLOC_CAP_SPIRAM);
    if (!response.data) {
        free(body);
        return ESP_ERR_NO_MEM;
    }
    char url[256];
    if (make_url(url, sizeof(url), config->base_url, config->asr_url, "/v1/tools/asr") != 0) {
        free(body);
        free(response.data);
        return ESP_ERR_INVALID_ARG;
    }
    char authorization[224];
    snprintf(authorization, sizeof(authorization), "Bearer %s", config->asr_api_key[0] ? config->asr_api_key : config->api_key);
    esp_http_client_config_t http = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .event_handler = http_event,
        .user_data = &response,
        .timeout_ms = 60000,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http);
    if (!client) {
        free(body);
        free(response.data);
        return ESP_FAIL;
    }
    esp_http_client_set_header(client, "Authorization", authorization);
    char content_type[96];
    snprintf(content_type, sizeof(content_type), "multipart/form-data; boundary=%s", boundary);
    esp_http_client_set_header(client, "Content-Type", content_type);
    esp_http_client_set_post_field(client, (const char *)body, total);
    esp_err_t ret = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    free(body);
    if (ret == ESP_OK && status != 200) {
        ESP_LOGW(TAG, "ASR HTTP status %d", status);
        snprintf(s_last_error, sizeof(s_last_error), "HTTP_%d", status);
        ret = ESP_FAIL;
    }
    if (ret != ESP_OK) {
        free(response.data);
        return ret;
    }
    cJSON *root = cJSON_Parse(response.data);
    free(response.data);
    if (!root) {
        return ESP_FAIL;
    }
    cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
    esp_err_t result = ESP_FAIL;
    if (cJSON_IsString(text)) {
        *transcript = strdup(text->valuestring);
        result = *transcript ? ESP_OK : ESP_ERR_NO_MEM;
    }
    snprintf(s_last_error, sizeof(s_last_error), "%s", result == ESP_OK ? "NONE" : "INVALID_ASR_RESPONSE");
    cJSON_Delete(root);
    return result;
}

esp_err_t cloud_asr(const cloud_config_t *config, const uint8_t *wav, size_t wav_len, char **transcript)
{
    if (!http_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = cloud_asr_unlocked(config, wav, wav_len, transcript);
    http_unlock();
    return ret;
}
