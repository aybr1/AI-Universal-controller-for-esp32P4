#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "cloud.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "py/nlr.h"
#include "py/obj.h"
#include "py/runtime.h"

#define AI_JOB_LIMIT 2

typedef struct {
    mp_obj_base_t base;
    cJSON *messages;
} ai_session_t;

typedef enum {
    AI_JOB_CHAT,
    AI_JOB_MESSAGES,
} ai_job_kind_t;

typedef struct {
    bool used;
    bool detached;
    volatile bool done;
    ai_job_kind_t kind;
    uint32_t generation;
    cloud_config_t config;
    char *prompt;
    cJSON *messages;
    char *answer;
    cJSON *reply;
    esp_err_t result;
    TaskHandle_t task;
} ai_job_t;

#define AI_TASK_STACK_BYTES 16384
static ai_job_t s_jobs[AI_JOB_LIMIT];
static StaticTask_t s_ai_task_tcbs[AI_JOB_LIMIT];
static EXT_RAM_BSS_ATTR StackType_t s_ai_task_stacks[AI_JOB_LIMIT][AI_TASK_STACK_BYTES / sizeof(StackType_t)];
static portMUX_TYPE s_job_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t s_cancel_generation;
static int s_calls;

static void job_release(ai_job_t *job)
{
    free(job->prompt);
    free(job->answer);
    cJSON_Delete(job->messages);
    cJSON_Delete(job->reply);
    cloud_config_clear(&job->config);
    portENTER_CRITICAL(&s_job_lock);
    memset(job, 0, sizeof(*job));
    portEXIT_CRITICAL(&s_job_lock);
}

void modai_reap(void)
{
    for (int i = 0; i < AI_JOB_LIMIT; ++i) {
        if (s_jobs[i].used && s_jobs[i].done && s_jobs[i].detached &&
            (!s_jobs[i].task || eTaskGetState(s_jobs[i].task) == eDeleted)) {
            job_release(&s_jobs[i]);
        }
    }
}

static ai_job_t *job_allocate(void)
{
    modai_reap();
    portENTER_CRITICAL(&s_job_lock);
    ai_job_t *job = NULL;
    for (int i = 0; i < AI_JOB_LIMIT; ++i) {
        if (!s_jobs[i].used) {
            job = &s_jobs[i];
            memset(job, 0, sizeof(*job));
            job->used = true;
            job->generation = s_cancel_generation;
            break;
        }
    }
    portEXIT_CRITICAL(&s_job_lock);
    return job;
}

static esp_err_t ai_prepare(cloud_config_t *config)
{
    esp_err_t ret = cloud_config_load(config);
    if (ret != ESP_OK || !cloud_config_has_llm(config) || !config->allow_program_ai) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_calls >= config->max_program_ai_calls) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static void ai_worker(void *arg)
{
    ai_job_t *job = arg;
    esp_err_t ret = ESP_OK;
    if (cloud_config_has_wifi(&job->config)) {
        ret = board_wifi_connect(job->config.ssid, job->config.password);
    }
    if (ret == ESP_OK && job->kind == AI_JOB_CHAT) {
        ret = cloud_chat(&job->config, job->prompt, &job->answer);
    } else if (ret == ESP_OK) {
        job->reply = cloud_agent_call(&job->config, job->messages, NULL);
        ret = job->reply ? ESP_OK : ESP_FAIL;
    }
    if (ret != ESP_OK) {
        ESP_LOGW("program_ai", "request failed: %s", cloud_last_error());
    }
    job->result = ret;
    job->done = true;
    vTaskDelete(NULL);
}

static ai_job_t *job_start(ai_job_kind_t kind, cloud_config_t *config, const char *prompt, cJSON *messages)
{
    ai_job_t *job = job_allocate();
    if (!job) {
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("AI request slots are full"));
    }
    job->kind = kind;
    job->config = *config;
    if (prompt) {
        job->prompt = strdup(prompt);
    }
    if (messages) {
        job->messages = cJSON_Duplicate(messages, true);
    }
    if ((prompt && !job->prompt) || (messages && !job->messages)) {
        job_release(job);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("Unable to start AI request"));
    }
    size_t slot = job - s_jobs;
    job->task = xTaskCreateStaticPinnedToCore(ai_worker, "program_ai", AI_TASK_STACK_BYTES, job, 4,
                                              s_ai_task_stacks[slot], &s_ai_task_tcbs[slot], 0);
    if (!job->task) {
        job_release(job);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("Unable to start AI request"));
    }
    ++s_calls;
    return job;
}

static void job_wait(ai_job_t *job)
{
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        while (!job->done || (job->task && eTaskGetState(job->task) != eDeleted)) {
            if (job->generation != s_cancel_generation) {
                mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("AI request cancelled"));
            }
            mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
            MP_THREAD_GIL_EXIT();
            vTaskDelay(pdMS_TO_TICKS(10));
            MP_THREAD_GIL_ENTER();
        }
        nlr_pop();
    } else {
        job->detached = true;
        nlr_jump(nlr.ret_val);
    }
}

static mp_obj_t ai_ask(mp_obj_t prompt)
{
    cloud_config_t config;
    esp_err_t ret = ai_prepare(&config);
    if (ret != ESP_OK) {
        cloud_config_clear(&config);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("program AI is disabled, unavailable, or over limit"));
    }
    ai_job_t *job = job_start(AI_JOB_CHAT, &config, mp_obj_str_get_str(prompt), NULL);
    cloud_config_clear(&config);
    job_wait(job);
    if (job->result != ESP_OK || !job->answer) {
        job_release(job);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("program AI request failed"));
    }
    mp_obj_t result = mp_obj_new_str(job->answer, strlen(job->answer));
    job_release(job);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_1(ai_ask_obj, ai_ask);

static mp_obj_t ai_cancel_all(void)
{
    ++s_cancel_generation;
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(ai_cancel_all_obj, ai_cancel_all);

static mp_obj_t ai_calls(void)
{
    return MP_OBJ_NEW_SMALL_INT(s_calls);
}
static MP_DEFINE_CONST_FUN_OBJ_0(ai_calls_obj, ai_calls);

static mp_obj_t ai_session_close(mp_obj_t self_in)
{
    ai_session_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->messages) {
        cJSON_Delete(self->messages);
        self->messages = NULL;
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(ai_session_close_obj, ai_session_close);

static mp_obj_t ai_session_cancel(mp_obj_t self_in)
{
    (void)self_in;
    return ai_cancel_all();
}
static MP_DEFINE_CONST_FUN_OBJ_1(ai_session_cancel_obj, ai_session_cancel);

static mp_obj_t ai_session_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args)
{
    (void)n_kw;
    mp_arg_check_num(n_args, 0, 1, 1, false);
    ai_session_t *self = mp_obj_malloc_with_finaliser(ai_session_t, type);
    self->messages = cJSON_CreateArray();
    if (n_args == 1) {
        cJSON *system = cJSON_CreateObject();
        cJSON_AddStringToObject(system, "role", "system");
        cJSON_AddStringToObject(system, "content", mp_obj_str_get_str(args[0]));
        cJSON_AddItemToArray(self->messages, system);
    }
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t ai_session_ask(mp_obj_t self_in, mp_obj_t prompt)
{
    ai_session_t *self = MP_OBJ_TO_PTR(self_in);
    if (!self->messages) {
        mp_raise_ValueError(MP_ERROR_TEXT("AI session is closed"));
    }
    cloud_config_t config;
    esp_err_t ret = ai_prepare(&config);
    if (ret != ESP_OK) {
        cloud_config_clear(&config);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("program AI is disabled, unavailable, or over limit"));
    }
    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "content", mp_obj_str_get_str(prompt));
    cJSON_AddItemToArray(self->messages, user);
    ai_job_t *job = job_start(AI_JOB_MESSAGES, &config, NULL, self->messages);
    cloud_config_clear(&config);
    job_wait(job);
    if (job->result != ESP_OK || !job->reply) {
        job_release(job);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("program AI request failed"));
    }
    cJSON_AddItemToArray(self->messages, cJSON_Duplicate(job->reply, true));
    const char *content = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(job->reply, "content"));
    if (!content) {
        job_release(job);
        mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("empty AI response"));
    }
    mp_obj_t result = mp_obj_new_str(content, strlen(content));
    job_release(job);
    return result;
}
static MP_DEFINE_CONST_FUN_OBJ_2(ai_session_ask_obj, ai_session_ask);

static const mp_rom_map_elem_t ai_session_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_ask), MP_ROM_PTR(&ai_session_ask_obj) },
    { MP_ROM_QSTR(MP_QSTR_cancel), MP_ROM_PTR(&ai_session_cancel_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&ai_session_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&ai_session_close_obj) },
};
static MP_DEFINE_CONST_DICT(ai_session_locals, ai_session_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(
    ai_session_type,
    MP_QSTR_Session,
    MP_TYPE_FLAG_NONE,
    make_new, ai_session_make_new,
    locals_dict, &ai_session_locals
);

static const mp_rom_map_elem_t ai_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_ai) },
    { MP_ROM_QSTR(MP_QSTR_ask), MP_ROM_PTR(&ai_ask_obj) },
    { MP_ROM_QSTR(MP_QSTR_cancel_all), MP_ROM_PTR(&ai_cancel_all_obj) },
    { MP_ROM_QSTR(MP_QSTR_calls), MP_ROM_PTR(&ai_calls_obj) },
    { MP_ROM_QSTR(MP_QSTR_Session), MP_ROM_PTR(&ai_session_type) },
};
static MP_DEFINE_CONST_DICT(ai_module_globals, ai_module_globals_table);

const mp_obj_module_t ai_module = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&ai_module_globals,
};
MP_REGISTER_MODULE(MP_QSTR_ai, ai_module);
