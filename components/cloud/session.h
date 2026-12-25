#pragma once

#include "cJSON.h"

cJSON *session_load(const char *id);
int session_exists(const char *id);
int session_save(const char *id, cJSON *messages);
int session_list(char *buffer, size_t size);
int session_rename(const char *id, const char *new_id);
int session_delete(const char *id);
int session_archive(const char *id, cJSON *messages);
