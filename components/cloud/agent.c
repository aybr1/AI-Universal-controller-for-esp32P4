#include "cloud.h"

#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "app_ui.h"
#include "controller_resources.h"
#include "controller_runtime.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "session.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "workspace.h"

#define TOOL_RESULT_LIMIT (16 * 1024)
#define AGENT_TOOL_ROUNDS 20
static const char *TAG = "agent";
extern const char agent_micropython_api[] asm("_binary_AGENT_MICROPYTHON_md_start");
static char *s_prompt;
static char *s_result;
static volatile int s_state;
#define AGENT_TASK_STACK_BYTES 16384
static StaticTask_t s_agent_task_tcb;
static TaskHandle_t s_agent_task_handle;
static EXT_RAM_BSS_ATTR StackType_t s_agent_task_stack[AGENT_TASK_STACK_BYTES / sizeof(StackType_t)];
static volatile bool s_cancel_requested;
static char s_session_id[41] = "default";
static uint32_t s_next_session = 1;
static bool s_compact_only;
static int s_mode = 1;
#define AGENT_STREAM_LIMIT (256 * 1024)
static EXT_RAM_BSS_ATTR char s_stream_text[AGENT_STREAM_LIMIT + 1];
static volatile size_t s_stream_len;
static volatile uint32_t s_stream_revision;
static portMUX_TYPE s_stream_lock = portMUX_INITIALIZER_UNLOCKED;

static void agent_stream_append(const char *text)
{
    if (!text || !*text) {
        return;
    }
    portENTER_CRITICAL(&s_stream_lock);
    size_t len = strlen(text);
    size_t room = AGENT_STREAM_LIMIT - s_stream_len;
    size_t copy = len < room ? len : room;
    memcpy(s_stream_text + s_stream_len, text, copy);
    s_stream_len += copy;
    s_stream_text[s_stream_len] = '\0';
    ++s_stream_revision;
    portEXIT_CRITICAL(&s_stream_lock);
}

static void agent_stream_delta(const char *delta, void *user_data)
{
    (void)user_data;
    agent_stream_append(delta);
}

static void append_system_text(char *buffer, size_t size, const char *text)
{
    size_t used = strlen(buffer);
    if (used >= size - 1) {
        return;
    }
    size_t len = strlen(text);
    size_t room = size - used - 1;
    if (len > room) {
        len = room;
    }
    memcpy(buffer + used, text, len);
    buffer[used + len] = '\0';
}

uint32_t agent_stream_revision(void)
{
    return s_stream_revision;
}

uint32_t agent_stream_snapshot(char *buffer, size_t size)
{
    if (!buffer || !size) {
        return s_stream_revision;
    }
    portENTER_CRITICAL(&s_stream_lock);
    size_t len = s_stream_len < size - 1 ? s_stream_len : size - 1;
    memcpy(buffer, s_stream_text, len);
    buffer[len] = '\0';
    uint32_t revision = s_stream_revision;
    portEXIT_CRITICAL(&s_stream_lock);
    return revision;
}

static const char TOOL_DEFINITIONS[] =
    "["
    "{\"type\":\"function\",\"function\":{\"name\":\"read_file\",\"description\":\"Read a project text file\",\"parameters\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"write_file\",\"description\":\"Write a project text file after creating a snapshot\",\"parameters\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"content\":{\"type\":\"string\"}},\"required\":[\"path\",\"content\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"list_files\",\"description\":\"List files in the current project\",\"parameters\":{\"type\":\"object\",\"properties\":{}}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"delete_file\",\"description\":\"Delete a project file or directory after creating a snapshot\",\"parameters\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"move_file\",\"description\":\"Move a project file after creating a snapshot\",\"parameters\":{\"type\":\"object\",\"properties\":{\"source\":{\"type\":\"string\"},\"target\":{\"type\":\"string\"}},\"required\":[\"source\",\"target\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"run_file\",\"description\":\"Run a Python file in the current project\",\"parameters\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"wait_output\",\"description\":\"Wait for expected program output or exit with a bounded timeout\",\"parameters\":{\"type\":\"object\",\"properties\":{\"expected\":{\"type\":\"string\"},\"timeout_ms\":{\"type\":\"integer\"}}}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"repl\",\"description\":\"Queue Python source in the shared debugging environment\",\"parameters\":{\"type\":\"object\",\"properties\":{\"source\":{\"type\":\"string\"}},\"required\":[\"source\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"stop_program\",\"description\":\"Stop the running user program\",\"parameters\":{\"type\":\"object\",\"properties\":{}}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"gpio_set\",\"description\":\"Set an authorized open GPIO output\",\"parameters\":{\"type\":\"object\",\"properties\":{\"pin\":{\"type\":\"integer\"},\"value\":{\"type\":\"integer\"}},\"required\":[\"pin\",\"value\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"resources\",\"description\":\"Get current resource limits and free memory\",\"parameters\":{\"type\":\"object\",\"properties\":{}}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"web_search\",\"description\":\"Search the web and return sources\",\"parameters\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\"}},\"required\":[\"query\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"web_fetch\",\"description\":\"Fetch a web page as Markdown\",\"parameters\":{\"type\":\"object\",\"properties\":{\"url\":{\"type\":\"string\"}},\"required\":[\"url\"]}}}"
    "]";

static char *limited_result(const char *text)
{
    size_t len = strlen(text);
    if (len <= TOOL_RESULT_LIMIT) {
        return strdup(text);
    }
    char *result = malloc(TOOL_RESULT_LIMIT + 32);
    if (result) {
        memcpy(result, text, TOOL_RESULT_LIMIT);
        strcpy(result + TOOL_RESULT_LIMIT, "\n[truncated]");
    }
    return result;
}

static char *wait_output(const char *expected, int timeout_ms)
{
    if (timeout_ms <= 0 || timeout_ms > 10000) {
        timeout_ms = 5000;
    }
    char *output = heap_caps_calloc(1, TOOL_RESULT_LIMIT + 128, MALLOC_CAP_SPIRAM);
    if (!output) {
        return strdup("ERROR: no memory for output");
    }
    size_t used = 0;
    bool found = false;
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (esp_timer_get_time() < deadline && !s_cancel_requested) {
        char chunk[512];
        size_t count = controller_runtime_read_agent_output(chunk, sizeof(chunk));
        if (count) {
            size_t room = TOOL_RESULT_LIMIT - used;
            size_t copy = count < room ? count : room;
            memcpy(output + used, chunk, copy);
            used += copy;
            output[used] = '\0';
            if (expected && *expected && strstr(output, expected)) {
                found = true;
                break;
            }
        }
        if (!expected && used && controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    const char *state = found ? "EXPECTED_OUTPUT_FOUND" :
        controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE ? "PROGRAM_IDLE_OR_EXITED" : "PROGRAM_RUNNING_OR_TIMEOUT";
    size_t len = strlen(output);
    memmove(output + strlen(state) + 1, output, len + 1);
    memcpy(output, state, strlen(state));
    output[strlen(state)] = '\n';
    return output;
}

static bool tool_allowed(const char *name)
{
    if (s_mode == 1) {
        return true;
    }
    if (!strcmp(name, "list_files") || !strcmp(name, "read_file") || !strcmp(name, "resources") ||
        !strcmp(name, "web_search") || !strcmp(name, "web_fetch")) {
        return true;
    }
    return s_mode == 2 && (strcmp(name, "write_file") && strcmp(name, "delete_file") &&
                           strcmp(name, "move_file") && strcmp(name, "gpio_set"));
}

static char *execute_tool(const cloud_config_t *config, const char *name, cJSON *args, bool *snapshot)
{
    if (!tool_allowed(name)) {
        ESP_LOGI(TAG, "%s", s_mode == 0 ? "conversation mode is read-only" : "file mutation is disabled in debug mode");
        return strdup(s_mode == 0 ? "ERROR: conversation mode is read-only" : "ERROR: file mutation is disabled in debug mode");
    }
    const char *path = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "path"));
    if (!strcmp(name, "read_file")) {
        if (!path) {
            return strdup("ERROR: path required");
        }
        char *content = workspace_read_relative(path);
        if (!content) {
            return strdup("ERROR: file not found or access denied");
        }
        char *result = limited_result(content);
        free(content);
        return result;
    }
    if (!strcmp(name, "write_file")) {
        const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "content"));
        if (!path || !content) {
            return strdup("ERROR: path and content required");
        }
        if (!*snapshot && workspace_snapshot_create("agent-auto") != ESP_OK) {
            return strdup("ERROR: snapshot failed; write paused");
        }
        *snapshot = true;
        return strdup(workspace_write_relative(path, content) == ESP_OK ? "WRITE_OK" : "ERROR: write failed");
    }
    if (!strcmp(name, "list_files")) {
        char *listing = heap_caps_calloc(1, TOOL_RESULT_LIMIT, MALLOC_CAP_SPIRAM);
        if (!listing) {
            return strdup("ERROR: no memory");
        }
        esp_err_t ret = workspace_list_files(listing, TOOL_RESULT_LIMIT);
        if (ret != ESP_OK) {
            free(listing);
            return strdup("ERROR: list failed or output too large");
        }
        return listing;
    }
    if (!strcmp(name, "delete_file")) {
        if (!path) {
            return strdup("ERROR: path required");
        }
        if (!*snapshot && workspace_snapshot_create("agent-auto") != ESP_OK) {
            return strdup("ERROR: snapshot failed; delete paused");
        }
        *snapshot = true;
        return strdup(workspace_remove_relative(path) == ESP_OK ? "DELETE_OK" : "ERROR: delete failed");
    }
    if (!strcmp(name, "move_file")) {
        const char *source = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "source"));
        const char *target = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "target"));
        if (!source || !target) {
            return strdup("ERROR: source and target required");
        }
        if (!*snapshot && workspace_snapshot_create("agent-auto") != ESP_OK) {
            return strdup("ERROR: snapshot failed; move paused");
        }
        *snapshot = true;
        return strdup(workspace_move_relative(source, target) == ESP_OK ? "MOVE_OK" : "ERROR: move failed");
    }
    if (!strcmp(name, "run_file")) {
        if (!path) {
            return strdup("ERROR: path required");
        }
        char discard[512];
        while (controller_runtime_read_agent_output(discard, sizeof(discard))) {
        }
        return strdup(controller_runtime_run_file(path) == ESP_OK ? "RUN_QUEUED" : "ERROR: run failed or program already running");
    }
    if (!strcmp(name, "wait_output")) {
        const char *expected = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "expected"));
        int timeout = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(args, "timeout_ms"));
        return wait_output(expected, timeout);
    }
    if (!strcmp(name, "repl")) {
        const char *source = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "source"));
        if (!source) {
            return strdup("ERROR: source required");
        }
        char discard[512];
        while (controller_runtime_read_agent_output(discard, sizeof(discard))) {
        }
        return strdup(controller_runtime_submit(source) == ESP_OK ? "REPL_QUEUED" : "ERROR: REPL queue full");
    }
    if (!strcmp(name, "stop_program")) {
        return strdup(controller_runtime_stop(1000) == ESP_OK ? "STOPPED" : "ERROR: stop failed");
    }
    if (!strcmp(name, "gpio_set")) {
        int pin = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(args, "pin"));
        int value = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(args, "value"));
        return strdup(controller_gpio_set(pin, value) == ESP_OK ? "GPIO_SET_OK" : "ERROR: reserved or unauthorized GPIO");
    }
    if (!strcmp(name, "resources")) {
        char auth[2048];
        controller_authorization_status(auth, sizeof(auth));
        const char *manifest = board_resource_manifest();
        size_t size = strlen(manifest) + strlen(auth) + 128;
        char *buffer = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
        if (buffer) {
            snprintf(buffer, size, "%s\nAUTH:\n%s\nINTERNAL_FREE=%u PSRAM_FREE=%u\n", manifest, auth,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }
        return buffer ? buffer : strdup("ERROR: no memory");
    }
    if (!strcmp(name, "web_search")) {
        const char *query = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "query"));
        if (!query) {
            return strdup("ERROR: query required");
        }
        char *raw;
        if (cloud_search(config, query, &raw) != ESP_OK) {
            return strdup("ERROR: search failed");
        }
        char *result = limited_result(raw);
        free(raw);
        return result;
    }
    if (!strcmp(name, "web_fetch")) {
        const char *url = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(args, "url"));
        if (!url) {
            return strdup("ERROR: url required");
        }
        char *raw;
        if (cloud_fetch(config, url, &raw) != ESP_OK) {
            return strdup("ERROR: fetch failed");
        }
        char *result = limited_result(raw);
        free(raw);
        return result;
    }
    return strdup("ERROR: unknown tool");
}

static void agent_finish(int state, const char *result)
{
    free(s_result);
    s_result = strdup(result);
    s_state = state;
}

static void auto_rename_session(const cloud_config_t *config)
{
    (void)config;
    const char *slug = "custom-session";
    if (strstr(s_prompt, "温度") || strstr(s_prompt, "temperature")) {
        slug = "temperature-log";
    } else if (strstr(s_prompt, "GPIO") || strstr(s_prompt, "gpio")) {
        slug = "gpio-control";
    } else if (strstr(s_prompt, "语音") || strstr(s_prompt, "录音") || strstr(s_prompt, "voice") || strstr(s_prompt, "asr")) {
        slug = "voice-input";
    } else if (strstr(s_prompt, "面板") || strstr(s_prompt, "显示") || strstr(s_prompt, "panel") || strstr(s_prompt, "ui")) {
        slug = "panel-ui";
    } else if (strstr(s_prompt, "文件") || strstr(s_prompt, "file")) {
        slug = "file-tools";
    } else if (strstr(s_prompt, "网络") || strstr(s_prompt, "wifi")) {
        slug = "wifi-setup";
    } else if (strstr(s_prompt, "测试") || strstr(s_prompt, "test")) {
        slug = "device-test";
    }
    char candidate[41];
    for (int suffix = 1; suffix < 1000; ++suffix) {
        int len = suffix == 1 ? snprintf(candidate, sizeof(candidate), "%s", slug) :
                  snprintf(candidate, sizeof(candidate), "%s-%d", slug, suffix);
        if (len <= 0 || len > 40 || session_exists(candidate)) {
            continue;
        }
        if (session_rename(s_session_id, candidate) == 0) {
            snprintf(s_session_id, sizeof(s_session_id), "%s", candidate);
            ESP_LOGI(TAG, "Session auto-renamed: %s", candidate);
        }
        return;
    }
    ESP_LOGW(TAG, "Session auto-rename could not find a unique name");
}

static cJSON *context_message_duplicate(const cJSON *message)
{
    cJSON *copy = cJSON_Duplicate(message, true);
    const char *role = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(message, "role"));
    const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(message, "content"));
    if (copy && role && !strcmp(role, "tool") && content && strlen(content) > 4096) {
        char *shortened = malloc(4112);
        if (shortened) {
            memcpy(shortened, content, 4096);
            strcpy(shortened + 4096, "\n[truncated]");
            cJSON_ReplaceItemInObject(copy, "content", cJSON_CreateString(shortened));
            free(shortened);
        }
    }
    return copy;
}

static cJSON *bounded_context(cJSON *messages, int context_limit)
{
    if (context_limit <= 0) {
        context_limit = 64 * 1024;
    }
    int count = cJSON_GetArraySize(messages);
    int starts[20];
    int ends[20];
    int group_count = 0;
    int used = 0;
    for (int end = count - 1; end > 0 && group_count < 20;) {
        int start = end;
        const char *role = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
            cJSON_GetArrayItem(messages, end), "role"));
        if (role && !strcmp(role, "tool")) {
            while (start > 0) {
                role = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
                    cJSON_GetArrayItem(messages, start), "role"));
                if (!role || strcmp(role, "tool")) {
                    break;
                }
                --start;
            }
            cJSON *assistant = cJSON_GetArrayItem(messages, start);
            if (!cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(assistant, "tool_calls"))) {
                end = start - 1;
                continue;
            }
        }
        int group_size = 0;
        for (int index = start; index <= end; ++index) {
            cJSON *copy = context_message_duplicate(cJSON_GetArrayItem(messages, index));
            char *printed = cJSON_PrintUnformatted(copy);
            if (printed) {
                group_size += strlen(printed);
            }
            free(printed);
            cJSON_Delete(copy);
        }
        if (group_count && used + group_size > context_limit) {
            break;
        }
        if (group_size > context_limit) {
            break;
        }
        starts[group_count] = start;
        ends[group_count] = end;
        ++group_count;
        used += group_size;
        end = start - 1;
    }
    cJSON *context = cJSON_CreateArray();
    if (count) {
        cJSON_AddItemToArray(context, cJSON_Duplicate(cJSON_GetArrayItem(messages, 0), true));
    }
    for (int group = group_count - 1; group >= 0; --group) {
        for (int index = starts[group]; index <= ends[group]; ++index) {
            cJSON_AddItemToArray(context, context_message_duplicate(cJSON_GetArrayItem(messages, index)));
        }
    }
    return context;
}

static void agent_task(void *arg)
{
    (void)arg;
    cJSON *messages = NULL;
    cJSON *tools = NULL;
    cloud_config_t config;
    if (cloud_config_load(&config) != ESP_OK || !cloud_config_has_llm(&config)) {
        agent_finish(-1, "CONFIG_MISSING");
        goto done;
    }
    if (cloud_config_has_wifi(&config)) {
        esp_err_t ret = board_wifi_connect(config.ssid, config.password);
        if (ret != ESP_OK) {
            agent_finish(-2, "WIFI_FAILED");
            goto done;
        }
    }

    messages = session_load(s_session_id);
    if (!messages && session_exists(s_session_id)) {
        agent_finish(-5, "SESSION_LOAD_FAILED; original preserved");
        goto done;
    }
    bool first_dialogue = cJSON_GetArraySize(messages) == 0;
    if (!messages) {
        messages = cJSON_CreateArray();
    }
    char *project_notes = workspace_read_relative("AGENTS.md");
    char auth[2048];
    controller_authorization_status(auth, sizeof(auth));
    const char *generic =
        "You are a device development agent. Use tools when needed. After run_file, use wait_output and inspect real results. "
        "If a run fails, read the actual exception, fix its root cause in the responsible file, and test again. "
        "Never treat catching an exception, printing a diagnostic, or repeating the same failing run as a fix; preserve the requested success behavior. "
        "Distinguish queued, running, exited and observed hardware results. "
        "If a peripheral operation returns EACCES, unauthorized, revoked or permission denied, stop retrying that hardware operation. "
        "Tell the user the exact pin and read/write access required, and ask them to open 工程设置 -> 硬件授权 and tap 授权 on that pin's row. "
        "Do not request autonomous mode when a single resource grant is sufficient. Continue only after the user confirms authorization, then verify the current grant with resources. "
        "Treat missing authorization as a user-action requirement, not a code defect; do not claim that hardware was controlled before verification. "
        "Keep responses concise and never request or print credentials.\n";
    static const char *mode_names[] = {"conversation read-only", "development", "debug"};
    size_t system_size = strlen(generic) + strlen(agent_micropython_api) + strlen(board_agent_instructions()) +
                         strlen(auth) + (project_notes ? strlen(project_notes) : 0) + 128;
    if (system_size > 32768) {
        system_size = 32768;
    }
    char *system_text = heap_caps_malloc(system_size, MALLOC_CAP_SPIRAM);
    if (system_text) {
        system_text[0] = '\0';
        append_system_text(system_text, system_size, generic);
        append_system_text(system_text, system_size, "\nMODE:\n");
        append_system_text(system_text, system_size, mode_names[s_mode]);
        append_system_text(system_text, system_size, "\nMICROPYTHON:\n");
        append_system_text(system_text, system_size, agent_micropython_api);
        append_system_text(system_text, system_size, "\nBOARD:\n");
        append_system_text(system_text, system_size, board_agent_instructions());
        append_system_text(system_text, system_size, "\nAUTH:\n");
        append_system_text(system_text, system_size, auth);
        append_system_text(system_text, system_size, "\nPROJECT_AGENTS:\n");
        append_system_text(system_text, system_size, project_notes ? project_notes : "(none)");
        append_system_text(system_text, system_size, "\n");
        cJSON *system = cJSON_CreateObject();
        cJSON_AddStringToObject(system, "role", "system");
        cJSON_AddStringToObject(system, "content", system_text);
        free(system_text);
        if (cJSON_GetArraySize(messages)) {
            cJSON_ReplaceItemInArray(messages, 0, system);
        } else {
            cJSON_AddItemToArray(messages, system);
        }
    }
    free(project_notes);
    if (s_compact_only) {
        if (cJSON_GetArraySize(messages) < 2) {
            agent_finish(2, "SESSION_ALREADY_COMPACT");
            goto done;
        }
        if (session_archive(s_session_id, messages) != 0) {
            agent_finish(-6, "ARCHIVE_FAILED; original preserved");
            goto done;
        }
        cJSON *context = bounded_context(messages, config.context_limit);
        cJSON *summary = cloud_agent_call(&config, context, NULL);
        cJSON_Delete(context);
        const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "content"));
        if (!content) {
            cJSON_Delete(summary);
            agent_finish(-6, "COMPACT_FAILED; original preserved");
            goto done;
        }
        cJSON *compacted = cJSON_CreateArray();
        cJSON_AddItemToArray(compacted, cJSON_Duplicate(cJSON_GetArrayItem(messages, 0), true));
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "role", "assistant");
        cJSON_AddStringToObject(item, "content", content);
        cJSON_AddItemToArray(compacted, item);
        cJSON_Delete(summary);
        if (session_save(s_session_id, compacted) != 0) {
            cJSON_Delete(compacted);
            agent_finish(-6, "COMPACT_SAVE_FAILED; original preserved");
            goto done;
        }
        cJSON_Delete(compacted);
        agent_finish(2, "SESSION_COMPACTED; original archived");
        goto done;
    }
    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "content", s_prompt);
    cJSON_AddItemToArray(messages, user);
    if (session_save(s_session_id, messages) != 0) {
        agent_finish(-5, "SESSION_SAVE_FAILED; original preserved");
        goto done;
    }
    tools = cJSON_Parse(TOOL_DEFINITIONS);
    if (!tools) {
        agent_finish(-7, "TOOL_DEFINITION_INVALID");
        goto done;
    }
    bool snapshot = false;
    int round;
    for (round = 0; round < AGENT_TOOL_ROUNDS && !s_cancel_requested; ++round) {
        if (s_stream_len) {
            agent_stream_append("\n\n");
        }
        cJSON *context = bounded_context(messages, config.context_limit);
        cJSON *reply = cloud_agent_call_stream(&config, context, tools, agent_stream_delta, NULL);
        cJSON_Delete(context);
        if (!reply) {
            char error[96];
            snprintf(error, sizeof(error), "LLM_REQUEST_FAILED: %s", cloud_last_error());
            agent_finish(-3, error);
            break;
        }
        cJSON_AddItemToArray(messages, reply);
        session_save(s_session_id, messages);
        cJSON *calls = cJSON_GetObjectItemCaseSensitive(reply, "tool_calls");
        if (!cJSON_IsArray(calls) || cJSON_GetArraySize(calls) == 0) {
            const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply, "content"));
            agent_finish(2, content ? content : "AGENT_DONE");
            break;
        }
        cJSON *call;
        cJSON_ArrayForEach(call, calls) {
            if (s_cancel_requested) {
                break;
            }
            const char *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(call, "id"));
            cJSON *function = cJSON_GetObjectItemCaseSensitive(call, "function");
            const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(function, "name"));
            const char *arguments = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(function, "arguments"));
            cJSON *args = arguments ? cJSON_Parse(arguments) : NULL;
            ESP_LOGI(TAG, "tool %s", name ? name : "invalid");
            char *result = name ? execute_tool(&config, name, args, &snapshot) : strdup("ERROR: invalid tool call");
            cJSON *response = cJSON_CreateObject();
            cJSON_AddStringToObject(response, "role", "tool");
            if (id) {
                cJSON_AddStringToObject(response, "tool_call_id", id);
            }
            cJSON_AddStringToObject(response, "content", result ? result : "ERROR: tool failed");
            cJSON_AddItemToArray(messages, response);
            free(result);
            cJSON_Delete(args);
        }
    }
    if (s_cancel_requested) {
        agent_finish(4, "AGENT_CANCELLED; running program unchanged");
    } else if (round == AGENT_TOOL_ROUNDS) {
        agent_finish(3, "TOOL_LIMIT");
    }
    session_save(s_session_id, messages);
    cJSON_Delete(messages);
    cJSON_Delete(tools);
    if (first_dialogue && s_state == 2 && !strncmp(s_session_id, "session-", 8)) {
        auto_rename_session(&config);
    }

done:
    cloud_config_clear(&config);
    free(s_prompt);
    s_prompt = NULL;
    vTaskDelete(NULL);
}

static esp_err_t agent_start_mode(const char *prompt, bool compact)
{
    ESP_LOGI(TAG, "agent_start requested, state=%d", s_state);
    if (s_state == 1 || s_state == 4 || !prompt || !*prompt) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_agent_task_handle) {
        if (eTaskGetState(s_agent_task_handle) != eDeleted) {
            return ESP_ERR_INVALID_STATE;
        }
        s_agent_task_handle = NULL;
    }
    free(s_result);
    s_result = NULL;
    s_cancel_requested = false;
    s_compact_only = compact;
    portENTER_CRITICAL(&s_stream_lock);
    s_stream_len = 0;
    s_stream_text[0] = '\0';
    ++s_stream_revision;
    portEXIT_CRITICAL(&s_stream_lock);
    s_prompt = strdup(prompt);
    if (!s_prompt) {
        return ESP_ERR_NO_MEM;
    }
    s_state = 1;
    s_agent_task_handle = xTaskCreateStaticPinnedToCore(agent_task, "agent", AGENT_TASK_STACK_BYTES, NULL, 4,
                                                        s_agent_task_stack, &s_agent_task_tcb, 1);
    if (!s_agent_task_handle) {
        free(s_prompt);
        s_prompt = NULL;
        s_state = -4;
        return ESP_ERR_NO_MEM;
    }
    app_ui_set_launch_workspace(workspace_name());
    esp_err_t order_ret = workspace_note_modified();
    if (order_ret != ESP_OK) {
        ESP_LOGW(TAG, "Could not advance workspace modified order: %s", esp_err_to_name(order_ret));
    }
    return ESP_OK;
}

esp_err_t agent_start(const char *prompt)
{
    return agent_start_mode(prompt, false);
}

esp_err_t agent_compact_start(void)
{
    return agent_start_mode("compact", true);
}

esp_err_t agent_cancel(void)
{
    if (s_state != 1) {
        return ESP_ERR_INVALID_STATE;
    }
    s_cancel_requested = true;
    agent_finish(4, "AGENT_CANCELLED; running program unchanged");
    return ESP_OK;
}

esp_err_t agent_new_session(void)
{
    if (s_state == 1 || s_state == 4) {
        return ESP_ERR_INVALID_STATE;
    }
    char previous[41];
    snprintf(previous, sizeof(previous), "%s", s_session_id);
    for (;;) {
        snprintf(s_session_id, sizeof(s_session_id), "session-%lu", (unsigned long)s_next_session++);
        cJSON *existing = session_load(s_session_id);
        if (!existing) {
            break;
        }
        cJSON_Delete(existing);
    }
    cJSON *messages = cJSON_CreateArray();
    esp_err_t ret = messages ? ESP_OK : ESP_ERR_NO_MEM;
    if (ret == ESP_OK && session_save(s_session_id, messages) != 0) {
        ret = ESP_FAIL;
    }
    cJSON_Delete(messages);
    if (ret != ESP_OK) {
        snprintf(s_session_id, sizeof(s_session_id), "%s", previous);
        return ret;
    }
    free(s_result);
    s_result = NULL;
    s_state = 0;
    s_mode = 1;
    return ESP_OK;
}

const char *agent_session_id(void)
{
    return s_session_id;
}

esp_err_t agent_switch_session(const char *id)
{
    if (s_state == 1 || s_state == 4 || !session_exists(id)) {
        ESP_LOGW(TAG, "Session switch rejected id=%s state=%d exists=%d", id ? id : "(null)", s_state,
                 id && session_exists(id));
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(s_session_id, sizeof(s_session_id), "%s", id);
    free(s_result);
    s_result = NULL;
    s_state = 0;
    return ESP_OK;
}

esp_err_t agent_rename_session(const char *new_id)
{
    if (s_state == 1 || s_state == 4 || session_rename(s_session_id, new_id) != 0) {
        return ESP_ERR_INVALID_STATE;
    }
    snprintf(s_session_id, sizeof(s_session_id), "%s", new_id);
    return ESP_OK;
}

esp_err_t agent_delete_session(const char *id)
{
    if (!id || !strcmp(id, s_session_id) || s_state == 1 || s_state == 4) {
        return ESP_ERR_INVALID_STATE;
    }
    return session_delete(id) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t agent_list_sessions(char *buffer, size_t size)
{
    return session_list(buffer, size) == 0 ? ESP_OK : ESP_FAIL;
}

char *agent_history_text(void)
{
    cJSON *messages = session_load(s_session_id);
    if (!messages) {
        return strdup("");
    }
    char *text = heap_caps_calloc(1, 30000, MALLOC_CAP_SPIRAM);
    if (!text) {
        cJSON_Delete(messages);
        return NULL;
    }
    size_t used = 0;
    cJSON *message;
    cJSON_ArrayForEach(message, messages) {
        const char *role = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(message, "role"));
        const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(message, "content"));
        if (!role || !content || !strcmp(role, "system")) {
            continue;
        }
        const char *label = !strcmp(role, "user") ? "User" : !strcmp(role, "assistant") ? "Agent" : "Tool";
        int written = snprintf(text + used, 30000 - used, "\n\n%s\n────────────────\n%s\n", label, content);
        if (written < 0 || (size_t)written >= 30000 - used) {
            break;
        }
        used += written;
    }
    cJSON_Delete(messages);
    return text;
}

esp_err_t agent_set_mode(int mode)
{
    if (mode < 0 || mode > 2 || s_state == 1 || s_state == 4) {
        return ESP_ERR_INVALID_STATE;
    }
    s_mode = mode;
    return ESP_OK;
}

int agent_mode(void)
{
    return s_mode;
}

int agent_context_usage_percent(void)
{
    cJSON *messages = session_load(s_session_id);
    if (!messages) {
        return 0;
    }
    char *text = cJSON_PrintUnformatted(messages);
    cJSON_Delete(messages);
    if (!text) {
        return 0;
    }
    size_t len = strlen(text);
    free(text);
    cloud_config_t config;
    int context_limit = 64 * 1024;
    if (cloud_config_load(&config) == ESP_OK && config.context_limit > 0) {
        context_limit = config.context_limit;
    }
    cloud_config_clear(&config);
    int percent = (int)(len * 100 / context_limit);
    return percent > 100 ? 100 : percent;
}

int agent_state(void)
{
    return s_state;
}

const char *agent_result(void)
{
    return s_result ? s_result : "";
}
