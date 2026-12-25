#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t workspace_init(void);
const char *workspace_root(void);
const char *workspace_name(void);
esp_err_t workspace_create(const char *name);
esp_err_t workspace_activate(const char *name);
esp_err_t workspace_browse(const char *name);
esp_err_t workspace_note_modified(void);
esp_err_t workspace_order_status(const char *name, uint64_t *created, uint64_t *modified);
typedef enum {
    WORKSPACE_SORT_MODIFIED = 0,
    WORKSPACE_SORT_CREATED = 1,
    WORKSPACE_SORT_NAME = 2,
} workspace_sort_t;
esp_err_t workspace_list_ordered(char *buffer, size_t size, workspace_sort_t sort);
esp_err_t workspace_rename(const char *name);
esp_err_t workspace_copy(const char *name);
esp_err_t workspace_delete(const char *name);
esp_err_t workspace_export(const char *name);
esp_err_t workspace_import(const char *name);
esp_err_t workspace_set_autostart(bool enabled);
const char *workspace_autostart_name(void);
esp_err_t workspace_try_autostart(void);
esp_err_t workspace_list(char *buffer, size_t size);
esp_err_t workspace_write_relative(const char *relative, const char *data);
char *workspace_read_relative(const char *relative);
esp_err_t workspace_list_files(char *buffer, size_t size);
esp_err_t workspace_revision(const char *relative, uint64_t *revision);
esp_err_t workspace_remove_relative(const char *relative);
esp_err_t workspace_move_relative(const char *source, const char *target);
esp_err_t workspace_snapshot_create(const char *name);
esp_err_t workspace_snapshot_restore(const char *name);
esp_err_t workspace_run_selftest(void);
