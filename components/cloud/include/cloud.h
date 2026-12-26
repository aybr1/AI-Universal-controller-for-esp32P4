#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "cJSON.h"

typedef struct {
    char base_url[128];
    char api_key[192];
    char model[64];
    char ssid[64];
    char password[96];
    char asr_url[160];
    char asr_api_key[192];
    char search_url[160];
    char search_api_key[192];
    char fetch_url[160];
    char fetch_api_key[192];
    bool allow_program_ai;
    int max_program_ai_calls;
    int context_limit;
} cloud_config_t;

typedef void (*cloud_delta_callback_t)(const char *delta, void *user_data);

void cloud_config_init(void);
esp_err_t cloud_config_load(cloud_config_t *config);
esp_err_t cloud_config_save_wifi(const char *ssid, const char *password);
esp_err_t cloud_config_save_profile(const cloud_config_t *config);
bool cloud_config_has_llm(const cloud_config_t *config);
bool cloud_config_has_asr(const cloud_config_t *config);
bool cloud_config_has_wifi(const cloud_config_t *config);
void cloud_config_clear(cloud_config_t *config);

esp_err_t cloud_chat(const cloud_config_t *config, const char *prompt, char **answer);
cJSON *cloud_agent_call(const cloud_config_t *config, cJSON *messages, cJSON *tools);
cJSON *cloud_agent_call_stream(const cloud_config_t *config, cJSON *messages, cJSON *tools,
                               cloud_delta_callback_t callback, void *user_data);
esp_err_t cloud_search(const cloud_config_t *config, const char *query, char **result);
esp_err_t cloud_fetch(const cloud_config_t *config, const char *url, char **result);
esp_err_t cloud_asr(const cloud_config_t *config, const uint8_t *wav, size_t wav_len, char **transcript);
const char *cloud_last_error(void);
esp_err_t cloud_stream_selftest(void);

esp_err_t agent_start(const char *prompt);
esp_err_t agent_cancel(void);
esp_err_t agent_set_mode(int mode);
int agent_mode(void);
int agent_context_usage_percent(void);
esp_err_t agent_new_session(void);
const char *agent_session_id(void);
esp_err_t agent_switch_session(const char *id);
esp_err_t agent_rename_session(const char *new_id);
esp_err_t agent_delete_session(const char *id);
esp_err_t agent_list_sessions(char *buffer, size_t size);
char *agent_history_text(void);
esp_err_t agent_compact_start(void);
int agent_state(void);
const char *agent_result(void);
uint32_t agent_stream_revision(void);
uint32_t agent_stream_snapshot(char *buffer, size_t size);
