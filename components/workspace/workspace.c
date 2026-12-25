#include "workspace.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "cJSON.h"
#include "controller_runtime.h"
#include "controller_resources.h"
#include "esp_check.h"
#include "esp_log.h"

#define PATH_CAP 256
static const char *TAG = "workspace";
static char s_root[PATH_CAP] = "/internal/workspaces/selftest/project";
static char s_name[64] = "selftest";
static esp_err_t remove_contents(const char *path, bool preserve_data);

static bool relative_safe(const char *path)
{
    if (!path || !*path || path[0] == '/' || strchr(path, '\\')) {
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
    return true;
}

static int join_path(char *out, const char *base, const char *relative)
{
    if (!relative_safe(relative)) {
        return -1;
    }
    int len = snprintf(out, PATH_CAP, "%s/%s", base, relative);
    return len > 0 && len < PATH_CAP ? 0 : -1;
}

static esp_err_t mkdir_one(const char *path)
{
    if (mkdir(path, 0775) == 0) {
        return ESP_OK;
    }
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return ESP_OK;
    }
    ESP_LOGE(TAG, "mkdir %s failed, errno=%d", path, errno);
    return ESP_FAIL;
}

static esp_err_t mkdir_p(const char *path)
{
    char current[PATH_CAP];
    if (strlen(path) >= sizeof(current)) {
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(current, path);
    for (char *p = current + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            ESP_RETURN_ON_ERROR(mkdir_one(current), TAG, "mkdir parent");
            *p = '/';
        }
    }
    return mkdir_one(current);
}

static void recover_interrupted_writes(const char *path)
{
    DIR *dir = opendir(path);
    if (!dir) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            continue;
        }
        char child[PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)) {
            continue;
        }
        struct stat st;
        if (stat(child, &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            recover_interrupted_writes(child);
        } else if (S_ISREG(st.st_mode)) {
            size_t len = strlen(child);
            if (len > 4 && !strcmp(child + len - 4, ".tmp")) {
                unlink(child);
            } else if (len > 4 && !strcmp(child + len - 4, ".bak")) {
                child[len - 4] = '\0';
                if (access(child, F_OK) == 0) {
                    char backup[PATH_CAP];
                    snprintf(backup, sizeof(backup), "%s.bak", child);
                    unlink(backup);
                } else {
                    char backup[PATH_CAP];
                    snprintf(backup, sizeof(backup), "%s.bak", child);
                    rename(backup, child);
                }
            }
        }
    }
    closedir(dir);
}

const char *workspace_root(void)
{
    return s_root;
}

const char *workspace_name(void)
{
    return s_name;
}

static bool workspace_name_safe(const char *name)
{
    return name && strlen(name) < sizeof(s_name) && !strchr(name, '/') && relative_safe(name);
}

static const char *workspace_parent(void)
{
    return board_sdcard_mounted() ? "/sdcard/workspaces" : "/internal/workspaces";
}

static int workspace_project_path(char *path, const char *name)
{
    char base[PATH_CAP];
    if (!workspace_name_safe(name) || snprintf(base, sizeof(base), "%s/%s", workspace_parent(), name) >= PATH_CAP) {
        return -1;
    }
    return join_path(path, base, "project");
}

#define WORKSPACE_ORDER_PATH "/internal/system/workspace_order.json"

static cJSON *order_load(void)
{
    cJSON *root = NULL;
    FILE *file = fopen(WORKSPACE_ORDER_PATH, "rb");
    if (file) {
        char *text = malloc(32769);
        if (text) {
            size_t len = fread(text, 1, 32768, file);
            text[len] = '\0';
            root = cJSON_Parse(text);
            free(text);
        }
        fclose(file);
    }
    if (!root) {
        root = cJSON_CreateObject();
    }
    if (root && !cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(root, "projects"))) {
        cJSON_AddItemToObject(root, "projects", cJSON_CreateObject());
    }
    if (root && !cJSON_GetObjectItemCaseSensitive(root, "next")) {
        cJSON_AddNumberToObject(root, "next", 1);
    } else if (root && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(root, "next")) < 1) {
        cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(root, "next"), 1);
    }
    return root;
}

static esp_err_t order_save(cJSON *root)
{
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }
    const char *temp = WORKSPACE_ORDER_PATH ".tmp";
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
    unlink(WORKSPACE_ORDER_PATH);
    return rename(temp, WORKSPACE_ORDER_PATH) == 0 ? ESP_OK : ESP_FAIL;
}

static uint64_t order_next(cJSON *root)
{
    uint64_t value = (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(root, "next"));
    if (value < 1) {
        value = 1;
    }
    cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(root, "next"), (double)(value + 1));
    return value;
}

static cJSON *order_project(cJSON *root, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "projects"), name);
}

static esp_err_t order_create(const char *name)
{
    cJSON *root = order_load();
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    cJSON *projects = cJSON_GetObjectItemCaseSensitive(root, "projects");
    cJSON_DeleteItemFromObject(projects, name);
    cJSON *item = cJSON_CreateObject();
    uint64_t sequence = order_next(root);
    cJSON_AddNumberToObject(item, "created", (double)sequence);
    cJSON_AddNumberToObject(item, "modified", (double)sequence);
    cJSON_AddItemToObject(projects, name, item);
    return order_save(root);
}

esp_err_t workspace_note_modified(void)
{
    cJSON *root = order_load();
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    cJSON *projects = cJSON_GetObjectItemCaseSensitive(root, "projects");
    cJSON *item = order_project(root, s_name);
    if (!item) {
        item = cJSON_CreateObject();
        if (!item) {
            cJSON_Delete(root);
            return ESP_ERR_NO_MEM;
        }
        cJSON_AddNumberToObject(item, "created", 0);
        cJSON_AddItemToObject(projects, s_name, item);
    }
    uint64_t sequence = order_next(root);
    if (cJSON_GetObjectItemCaseSensitive(item, "modified")) {
        cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "modified"), (double)sequence);
    } else {
        cJSON_AddNumberToObject(item, "modified", (double)sequence);
    }
    return order_save(root);
}

esp_err_t workspace_order_status(const char *name, uint64_t *created, uint64_t *modified)
{
    if (!workspace_name_safe(name) || !created || !modified) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = order_load();
    if (!root) {
        return ESP_ERR_NO_MEM;
    }
    cJSON *item = order_project(root, name);
    *created = item ? (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "created")) : 0;
    *modified = item ? (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "modified")) : 0;
    cJSON_Delete(root);
    return ESP_OK;
}

static void order_remove(const char *name)
{
    cJSON *root = order_load();
    if (root) {
        cJSON_DeleteItemFromObject(cJSON_GetObjectItemCaseSensitive(root, "projects"), name);
        order_save(root);
    }
}

static void order_rename(const char *old_name, const char *new_name, uint64_t modified)
{
    cJSON *root = order_load();
    if (!root) {
        return;
    }
    cJSON *projects = cJSON_GetObjectItemCaseSensitive(root, "projects");
    cJSON *item = cJSON_DetachItemFromObject(projects, old_name);
    if (!item) {
        item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "created", 0);
    }
    if (cJSON_GetObjectItemCaseSensitive(item, "modified")) {
        cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(item, "modified"), (double)modified);
    } else {
        cJSON_AddNumberToObject(item, "modified", (double)modified);
    }
    cJSON_AddItemToObject(projects, new_name, item);
    order_save(root);
}

esp_err_t workspace_create(const char *name)
{
    char path[PATH_CAP];
    if (workspace_project_path(path, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(path, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = mkdir_p(path);
    return ret == ESP_OK ? order_create(name) : ret;
}

esp_err_t workspace_activate(const char *name)
{
    bool was_idle = controller_runtime_get_state() == CONTROLLER_RUNTIME_IDLE;
    char path[PATH_CAP];
    struct stat st;
    if (workspace_project_path(path, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!strcmp(name, s_name)) {
        return ESP_OK;
    }
    snprintf(s_root, sizeof(s_root), "%s", path);
    snprintf(s_name, sizeof(s_name), "%s", name);
    if (!was_idle) {
        return ESP_OK;
    }
    esp_err_t ret = controller_runtime_reset(3000);
    controller_resources_workspace_changed();
    return ret;
}

esp_err_t workspace_browse(const char *name)
{
    char path[PATH_CAP];
    struct stat st;
    if (workspace_project_path(path, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return ESP_ERR_NOT_FOUND;
    }
    snprintf(s_root, sizeof(s_root), "%s", path);
    snprintf(s_name, sizeof(s_name), "%s", name);
    return ESP_OK;
}

esp_err_t workspace_init(void)
{
    snprintf(s_root, sizeof(s_root), "%s", board_workspace_root());
    snprintf(s_name, sizeof(s_name), "selftest");
    recover_interrupted_writes(workspace_root());
    char path[PATH_CAP];
    if (join_path(path, workspace_root(), "data") != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(mkdir_p(path), TAG, "workspace data");
    if (join_path(path, "/internal/system/snapshots/selftest", "baseline") != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    return mkdir_p(path);
}

static bool workspace_uses_sdcard(void)
{
    return strncmp(workspace_root(), BOARD_SD_MOUNT_POINT "/", sizeof(BOARD_SD_MOUNT_POINT)) == 0;
}

static esp_err_t workspace_prepare_sdcard(void)
{
    return workspace_uses_sdcard() ? board_sdcard_prepare() : ESP_OK;
}

static esp_err_t workspace_write_relative_once(const char *relative, const char *data)
{
    char path[PATH_CAP];
    char temp[PATH_CAP];
    if (join_path(path, workspace_root(), relative) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    int len = snprintf(temp, sizeof(temp), "%s.tmp", path);
    if (len <= 0 || len >= sizeof(temp)) {
        return ESP_ERR_INVALID_ARG;
    }
    char *slash = strrchr(path, '/');
    if (!slash) {
        return ESP_ERR_INVALID_ARG;
    }
    *slash = '\0';
    ESP_RETURN_ON_ERROR(mkdir_p(path), TAG, "parent directory");
    *slash = '/';

    FILE *file = fopen(temp, "wb");
    if (!file) {
        ESP_LOGE(TAG, "open %s failed, errno=%d", temp, errno);
        return ESP_FAIL;
    }
    size_t len_data = strlen(data);
    bool ok = fwrite(data, 1, len_data, file) == len_data && fflush(file) == 0;
    if (!ok) {
        ESP_LOGE(TAG, "write %s failed, errno=%d", temp, errno);
    } else if (fsync(fileno(file)) != 0) {
        ESP_LOGE(TAG, "fsync %s failed, errno=%d", temp, errno);
        ok = false;
    }
    if (fclose(file) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(temp);
        return ESP_FAIL;
    }
    char backup[PATH_CAP];
    len = snprintf(backup, sizeof(backup), "%s.bak", path);
    if (len <= 0 || len >= sizeof(backup)) {
        unlink(temp);
        return ESP_ERR_INVALID_ARG;
    }
    bool had_original = access(path, F_OK) == 0;
    if (had_original) {
        unlink(backup);
        if (rename(path, backup) != 0) {
            unlink(temp);
            return ESP_FAIL;
        }
    }
    if (rename(temp, path) != 0) {
        ESP_LOGE(TAG, "rename %s to %s failed, errno=%d", temp, path, errno);
        unlink(temp);
        if (had_original) {
            rename(backup, path);
        }
        return ESP_FAIL;
    }
    if (had_original) {
        unlink(backup);
    }
    return ESP_OK;
}

esp_err_t workspace_write_relative(const char *relative, const char *data)
{
    esp_err_t ret = workspace_prepare_sdcard();
    if (ret == ESP_OK) {
        ret = workspace_write_relative_once(relative, data);
    }
    if (ret == ESP_FAIL && workspace_uses_sdcard() && board_sdcard_recover() == ESP_OK) {
        ret = workspace_write_relative_once(relative, data);
    }
    if (ret == ESP_OK && strncmp(relative, "data/", 5) != 0) {
        ret = workspace_note_modified();
    }
    return ret;
}

static char *workspace_read_relative_once(const char *relative)
{
    char path[PATH_CAP];
    if (join_path(path, workspace_root(), relative) != 0) {
        return NULL;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size < 0 || size > 64 * 1024 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    char *data = malloc(size + 1);
    if (!data) {
        fclose(file);
        return NULL;
    }
    size_t len = fread(data, 1, size, file);
    fclose(file);
    if (len != (size_t)size) {
        free(data);
        return NULL;
    }
    data[len] = '\0';
    return data;
}

char *workspace_read_relative(const char *relative)
{
    if (workspace_prepare_sdcard() != ESP_OK) {
        return NULL;
    }
    errno = 0;
    char *data = workspace_read_relative_once(relative);
    bool io_error = errno == EIO || errno == ETIMEDOUT || errno == ENODEV || errno == ENXIO;
    if (!data && io_error && workspace_uses_sdcard() && board_sdcard_recover() == ESP_OK) {
        data = workspace_read_relative_once(relative);
    }
    return data;
}

static esp_err_t workspace_revision_once(const char *relative, uint64_t *revision)
{
    char path[PATH_CAP];
    if (!revision || join_path(path, workspace_root(), relative) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        return ESP_ERR_NOT_FOUND;
    }
    uint64_t hash = 1469598103934665603ULL;
    uint8_t buffer[1024];
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0) {
        for (size_t i = 0; i < count; ++i) {
            hash = (hash ^ buffer[i]) * 1099511628211ULL;
        }
    }
    bool ok = !ferror(file);
    fclose(file);
    if (!ok) {
        return ESP_FAIL;
    }
    *revision = hash;
    return ESP_OK;
}

esp_err_t workspace_revision(const char *relative, uint64_t *revision)
{
    esp_err_t ret = workspace_prepare_sdcard();
    if (ret == ESP_OK) {
        ret = workspace_revision_once(relative, revision);
    }
    if (ret == ESP_FAIL && workspace_uses_sdcard() && board_sdcard_recover() == ESP_OK) {
        ret = workspace_revision_once(relative, revision);
    }
    return ret;
}

static esp_err_t list_files_at(const char *root, const char *relative, char *buffer, size_t size, int depth)
{
    char directory[PATH_CAP];
    if (!*relative) {
        snprintf(directory, sizeof(directory), "%s", root);
    } else if (join_path(directory, root, relative) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    DIR *dir = opendir(directory);
    if (!dir) {
        return ESP_FAIL;
    }
    esp_err_t ret = ESP_OK;
    struct dirent *entry;
    while (ret == ESP_OK && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            continue;
        }
        char child[PATH_CAP];
        if (snprintf(child, sizeof(child), "%s%s", relative, entry->d_name) >= sizeof(child)) {
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }
        char full[PATH_CAP];
        if (join_path(full, root, child) != 0) {
            ret = ESP_ERR_INVALID_ARG;
            break;
        }
        struct stat st;
        if (stat(full, &st) != 0) {
            continue;
        }
        size_t used = strlen(buffer);
        int len = snprintf(buffer + used, size - used, "%s%s\n", child, S_ISDIR(st.st_mode) ? "/" : "");
        if (len < 0 || (size_t)len >= size - used) {
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (S_ISDIR(st.st_mode) && depth < 6) {
            char nested[PATH_CAP];
            if (snprintf(nested, sizeof(nested), "%s/", child) >= sizeof(nested)) {
                ret = ESP_ERR_INVALID_SIZE;
                break;
            }
            ret = list_files_at(root, nested, buffer, size, depth + 1);
        }
    }
    closedir(dir);
    return ret;
}

esp_err_t workspace_list_files(char *buffer, size_t size)
{
    if (!buffer || size < 2) {
        return ESP_ERR_INVALID_ARG;
    }
    buffer[0] = '\0';
    return list_files_at(workspace_root(), "", buffer, size, 0);
}

esp_err_t workspace_remove_relative(const char *relative)
{
    char path[PATH_CAP];
    struct stat st;
    if (join_path(path, workspace_root(), relative) != 0 || stat(path, &st) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (S_ISDIR(st.st_mode)) {
        ESP_RETURN_ON_ERROR(remove_contents(path, false), TAG, "remove directory");
        return rmdir(path) == 0 ? ESP_OK : ESP_FAIL;
    }
    return unlink(path) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t workspace_move_relative(const char *source, const char *target)
{
    char from[PATH_CAP];
    char to[PATH_CAP];
    if (join_path(from, workspace_root(), source) != 0 || join_path(to, workspace_root(), target) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(to, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    char *slash = strrchr(to, '/');
    if (!slash) {
        return ESP_ERR_INVALID_ARG;
    }
    *slash = '\0';
    ESP_RETURN_ON_ERROR(mkdir_p(to), TAG, "move parent");
    *slash = '/';
    esp_err_t ret = rename(from, to) == 0 ? ESP_OK : ESP_FAIL;
    return ret == ESP_OK ? workspace_note_modified() : ret;
}

static esp_err_t copy_file(const char *source, const char *target)
{
    uint8_t buffer[4096];
    FILE *in = fopen(source, "rb");
    if (!in) {
        return ESP_FAIL;
    }
    FILE *out = fopen(target, "wb");
    if (!out) {
        fclose(in);
        return ESP_FAIL;
    }
    esp_err_t ret = ESP_OK;
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), in)) != 0) {
        if (fwrite(buffer, 1, count, out) != count) {
            ret = ESP_FAIL;
            break;
        }
    }
    if (ferror(in) || fflush(out) != 0 || fsync(fileno(out)) != 0) {
        ret = ESP_FAIL;
    }
    fclose(in);
    if (fclose(out) != 0) {
        ret = ESP_FAIL;
    }
    return ret;
}

static esp_err_t copy_tree(const char *source, const char *target)
{
    ESP_RETURN_ON_ERROR(mkdir_p(target), TAG, "snapshot directory");
    DIR *dir = opendir(source);
    if (!dir) {
        return ESP_FAIL;
    }
    esp_err_t ret = ESP_OK;
    struct dirent *entry;
    while (ret == ESP_OK && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") || !strcmp(entry->d_name, "data")) {
            continue;
        }
        size_t name_len = strlen(entry->d_name);
        if ((name_len > 4 && !strcmp(entry->d_name + name_len - 4, ".bak")) ||
            (name_len > 4 && !strcmp(entry->d_name + name_len - 4, ".tmp"))) {
            continue;
        }
        char source_path[PATH_CAP];
        char target_path[PATH_CAP];
        if (snprintf(source_path, sizeof(source_path), "%s/%s", source, entry->d_name) >= sizeof(source_path) ||
            snprintf(target_path, sizeof(target_path), "%s/%s", target, entry->d_name) >= sizeof(target_path)) {
            ret = ESP_ERR_INVALID_ARG;
            break;
        }
        struct stat st;
        if (stat(source_path, &st) != 0) {
            ret = ESP_FAIL;
        } else if (S_ISDIR(st.st_mode)) {
            ret = copy_tree(source_path, target_path);
        } else if (S_ISREG(st.st_mode)) {
            ret = copy_file(source_path, target_path);
        }
    }
    closedir(dir);
    return ret;
}

static esp_err_t remove_contents(const char *path, bool preserve_data)
{
    DIR *dir = opendir(path);
    if (!dir) {
        return ESP_FAIL;
    }
    esp_err_t ret = ESP_OK;
    struct dirent *entry;
    while (ret == ESP_OK && (entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") ||
            (preserve_data && !strcmp(entry->d_name, "data"))) {
            continue;
        }
        char child[PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)) {
            ret = ESP_ERR_INVALID_ARG;
            break;
        }
        struct stat st;
        if (stat(child, &st) != 0) {
            ret = ESP_FAIL;
        } else if (S_ISDIR(st.st_mode)) {
            ret = remove_contents(child, false);
            if (ret == ESP_OK) {
                ret = rmdir(child) == 0 ? ESP_OK : ESP_FAIL;
            }
        } else if (unlink(child) != 0) {
            ret = ESP_FAIL;
        }
    }
    closedir(dir);
    return ret;
}

typedef struct {
    char name[64];
    uint64_t created;
    uint64_t modified;
} workspace_order_entry_t;

esp_err_t workspace_list_ordered(char *buffer, size_t size, workspace_sort_t sort)
{
    if (!buffer || !size || sort < WORKSPACE_SORT_MODIFIED || sort > WORKSPACE_SORT_NAME) {
        return ESP_ERR_INVALID_ARG;
    }
    buffer[0] = '\0';
    DIR *dir = opendir(workspace_parent());
    if (!dir) {
        return ESP_FAIL;
    }
    workspace_order_entry_t *entries = calloc(64, sizeof(*entries));
    if (!entries) {
        closedir(dir);
        return ESP_ERR_NO_MEM;
    }
    cJSON *root = order_load();
    cJSON *projects = root ? cJSON_GetObjectItemCaseSensitive(root, "projects") : NULL;
    size_t count = 0;
    struct dirent *entry;
    while (count < 64 && (entry = readdir(dir))) {
        if (!workspace_name_safe(entry->d_name)) {
            continue;
        }
        char path[PATH_CAP];
        if (workspace_project_path(path, entry->d_name) != 0) {
            continue;
        }
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            continue;
        }
        workspace_order_entry_t *item = &entries[count++];
        snprintf(item->name, sizeof(item->name), "%.*s", 63, entry->d_name);
        cJSON *record = cJSON_GetObjectItemCaseSensitive(projects, item->name);
        item->created = (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(record, "created"));
        item->modified = (uint64_t)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(record, "modified"));
    }
    closedir(dir);
    cJSON_Delete(root);
    for (size_t i = 0; i < count; ++i) {
        for (size_t j = i + 1; j < count; ++j) {
            uint64_t left = sort == WORKSPACE_SORT_CREATED ? entries[i].created :
                            sort == WORKSPACE_SORT_MODIFIED ? entries[i].modified : 0;
            uint64_t right = sort == WORKSPACE_SORT_CREATED ? entries[j].created :
                             sort == WORKSPACE_SORT_MODIFIED ? entries[j].modified : 0;
            bool reorder = sort == WORKSPACE_SORT_NAME ? strcmp(entries[j].name, entries[i].name) < 0 :
                           right > left || (right == left && strcmp(entries[j].name, entries[i].name) < 0);
            if (reorder) {
                workspace_order_entry_t temporary = entries[i];
                entries[i] = entries[j];
                entries[j] = temporary;
            }
        }
    }
    esp_err_t ret = ESP_OK;
    for (size_t i = 0; i < count; ++i) {
        size_t used = strlen(buffer);
        int len = snprintf(buffer + used, size - used, "%s%s\n", entries[i].name,
                           !strcmp(entries[i].name, s_name) ? " [current]" : "");
        if (len < 0 || (size_t)len >= size - used) {
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }
    }
    free(entries);
    return ret;
}

esp_err_t workspace_list(char *buffer, size_t size)
{
    return workspace_list_ordered(buffer, size, WORKSPACE_SORT_MODIFIED);
}

esp_err_t workspace_rename(const char *name)
{
    if (!strcmp(name, s_name) || controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    char source[PATH_CAP];
    char target[PATH_CAP];
    char source_parent[PATH_CAP];
    char target_parent[PATH_CAP];
    if (workspace_project_path(source, s_name) != 0 || workspace_project_path(target, name) != 0 ||
        snprintf(source_parent, sizeof(source_parent), "%s/%s", workspace_parent(), s_name) >= PATH_CAP ||
        snprintf(target_parent, sizeof(target_parent), "%s/%s", workspace_parent(), name) >= PATH_CAP) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(target, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = rename(source_parent, target_parent) == 0 ? ESP_OK : ESP_FAIL;
    if (ret == ESP_OK) {
        char previous[64];
        snprintf(previous, sizeof(previous), "%s", s_name);
        snprintf(s_root, sizeof(s_root), "%s", target);
        snprintf(s_name, sizeof(s_name), "%s", name);
        order_rename(previous, name, 0);
        ret = workspace_note_modified();
    }
    return ret;
}

esp_err_t workspace_copy(const char *name)
{
    char target[PATH_CAP];
    if (!strcmp(name, s_name) || workspace_project_path(target, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(target, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = copy_tree(workspace_root(), target);
    return ret == ESP_OK ? order_create(name) : ret;
}

esp_err_t workspace_delete(const char *name)
{
    if (!strcmp(name, s_name) || controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    char target[PATH_CAP];
    char parent[PATH_CAP];
    if (workspace_project_path(target, name) != 0 ||
        snprintf(parent, sizeof(parent), "%s/%s", workspace_parent(), name) >= PATH_CAP) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(remove_contents(target, false), TAG, "delete project");
    if (rmdir(target) != 0 || rmdir(parent) != 0) {
        return ESP_FAIL;
    }
    order_remove(name);
    return ESP_OK;
}

esp_err_t workspace_export(const char *name)
{
    char target[PATH_CAP];
    if (!workspace_name_safe(name) || snprintf(target, sizeof(target), "/sdcard/exports/%s", name) >= PATH_CAP) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!board_sdcard_mounted() || access(target, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    return copy_tree(workspace_root(), target);
}

esp_err_t workspace_import(const char *name)
{
    char source[PATH_CAP];
    char target[PATH_CAP];
    if (!workspace_name_safe(name) || workspace_project_path(target, name) != 0 ||
        snprintf(source, sizeof(source), "/sdcard/exports/%s", name) >= PATH_CAP) {
        return ESP_ERR_INVALID_ARG;
    }
    struct stat st;
    if (!board_sdcard_mounted() || stat(source, &st) != 0 || !S_ISDIR(st.st_mode) || access(target, F_OK) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t ret = copy_tree(source, target);
    return ret == ESP_OK ? order_create(name) : ret;
}

const char *workspace_autostart_name(void)
{
    static char name[64];
    FILE *file = fopen("/internal/system/autostart", "rb");
    if (!file) {
        return "";
    }
    size_t len = fread(name, 1, sizeof(name) - 1, file);
    fclose(file);
    name[len] = '\0';
    if (!workspace_name_safe(name)) {
        return "";
    }
    return name;
}

esp_err_t workspace_set_autostart(bool enabled)
{
    const char *path = "/internal/system/autostart";
    if (!enabled) {
        esp_err_t ret = unlink(path) == 0 || errno == ENOENT ? ESP_OK : ESP_FAIL;
        return ret == ESP_OK ? workspace_note_modified() : ret;
    }
    const char *temp = "/internal/system/autostart.tmp";
    FILE *file = fopen(temp, "wb");
    if (!file) {
        return ESP_FAIL;
    }
    size_t len = strlen(s_name);
    esp_err_t ret = fwrite(s_name, 1, len, file) == len && fflush(file) == 0 && fsync(fileno(file)) == 0 ? ESP_OK : ESP_FAIL;
    if (fclose(file) != 0) {
        ret = ESP_FAIL;
    }
    if (ret == ESP_OK && rename(temp, path) != 0) {
        ret = ESP_FAIL;
    }
    if (ret != ESP_OK) {
        unlink(temp);
    }
    return ret == ESP_OK ? workspace_note_modified() : ret;
}

esp_err_t workspace_try_autostart(void)
{
    if (board_maintenance_button_pressed()) {
        ESP_LOGW(TAG, "AUTOSTART_SKIPPED_BY_MAINTENANCE_BUTTON");
        return ESP_OK;
    }
    const char *name = workspace_autostart_name();
    if (!*name) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(workspace_activate(name), TAG, "autostart workspace");
    ESP_RETURN_ON_ERROR(controller_runtime_run_file("/main.py"), TAG, "autostart run");
    ESP_LOGI(TAG, "AUTOSTART_STARTED %s", name);
    return ESP_OK;
}

esp_err_t workspace_snapshot_create(const char *name)
{
    char snapshot[PATH_CAP];
    char root[PATH_CAP];
    if (snprintf(root, sizeof(root), "/internal/system/snapshots/%s", s_name) >= PATH_CAP ||
        join_path(snapshot, root, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(snapshot, F_OK) == 0) {
        ESP_RETURN_ON_ERROR(remove_contents(snapshot, false), TAG, "clean snapshot");
    }
    return copy_tree(workspace_root(), snapshot);
}

esp_err_t workspace_snapshot_restore(const char *name)
{
    if (controller_runtime_get_state() != CONTROLLER_RUNTIME_IDLE) {
        return ESP_ERR_INVALID_STATE;
    }
    char snapshot[PATH_CAP];
    char root[PATH_CAP];
    if (snprintf(root, sizeof(root), "/internal/system/snapshots/%s", s_name) >= PATH_CAP ||
        join_path(snapshot, root, name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(remove_contents(workspace_root(), true), TAG, "clear project");
    esp_err_t ret = copy_tree(snapshot, workspace_root());
    return ret == ESP_OK ? workspace_note_modified() : ret;
}

static bool file_contains(const char *relative, const char *needle)
{
    char path[PATH_CAP];
    if (join_path(path, workspace_root(), relative) != 0) {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        return false;
    }
    char buffer[1024];
    size_t len = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);
    buffer[len] = '\0';
    return strstr(buffer, needle) != NULL;
}

esp_err_t workspace_run_selftest(void)
{
    ESP_RETURN_ON_ERROR(workspace_init(), TAG, "init");
    ESP_RETURN_ON_ERROR(workspace_write_relative("main.py", "import driver\nprint('OFFLINE_MAIN_OK', driver.VALUE)\n"), TAG, "main");
    ESP_RETURN_ON_ERROR(workspace_write_relative("driver.py", "VALUE = 42\n"), TAG, "driver");
    ESP_RETURN_ON_ERROR(workspace_write_relative("data/capture.txt", "preserve-me\n"), TAG, "data");
    ESP_RETURN_ON_ERROR(workspace_snapshot_create("baseline"), TAG, "snapshot");
    ESP_RETURN_ON_ERROR(workspace_write_relative("main.py", "raise RuntimeError('broken')\n"), TAG, "modify");
    ESP_RETURN_ON_ERROR(workspace_write_relative("new.py", "NEW = True\n"), TAG, "new file");
    char driver[PATH_CAP];
    if (join_path(driver, workspace_root(), "driver.py") != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    unlink(driver);
    ESP_RETURN_ON_ERROR(workspace_snapshot_restore("baseline"), TAG, "restore");
    if (!file_contains("main.py", "OFFLINE_MAIN_OK") || !file_contains("driver.py", "42") ||
        !file_contains("data/capture.txt", "preserve-me")) {
        return ESP_FAIL;
    }
    char added[PATH_CAP];
    if (join_path(added, workspace_root(), "new.py") != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (access(added, F_OK) == 0) {
        return ESP_FAIL;
    }
    if (workspace_write_relative("../credentials.json", "blocked") == ESP_OK) {
        return ESP_FAIL;
    }
    char listing[2048];
    ESP_RETURN_ON_ERROR(workspace_list_files(listing, sizeof(listing)), TAG, "list files");
    if (!strstr(listing, "main.py") || !strstr(listing, "driver.py")) {
        return ESP_FAIL;
    }
    ESP_RETURN_ON_ERROR(workspace_write_relative("move-a.txt", "move"), TAG, "move source");
    ESP_RETURN_ON_ERROR(workspace_move_relative("move-a.txt", "nested/move-b.txt"), TAG, "move file");
    ESP_RETURN_ON_ERROR(workspace_remove_relative("nested"), TAG, "remove directory");
    ESP_LOGI(TAG, "WORKSPACE_FILE_TOOLS_OK");
    workspace_delete("manager-copy");
    workspace_delete("manager-renamed");
    ESP_RETURN_ON_ERROR(workspace_copy("manager-copy"), TAG, "copy workspace");
    ESP_RETURN_ON_ERROR(workspace_activate("manager-copy"), TAG, "activate copy");
    ESP_RETURN_ON_ERROR(workspace_rename("manager-renamed"), TAG, "rename copy");
    ESP_RETURN_ON_ERROR(workspace_activate("selftest"), TAG, "restore active workspace");
    ESP_RETURN_ON_ERROR(workspace_delete("manager-renamed"), TAG, "delete copy");
    char path[PATH_CAP];
    if (workspace_project_path(path, "manager-renamed") != 0 || access(path, F_OK) == 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "WORKSPACE_MANAGER_OK");
    ESP_LOGI(TAG, "WORKSPACE_SELFTEST_OK");
    return ESP_OK;
}
