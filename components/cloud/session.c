#include "session.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board.h"
#include "workspace.h"

#define SESSION_PATH_CAP 256
#define SESSION_SIZE_CAP (512 * 1024)

static bool valid_utf8(const unsigned char *text)
{
    for (size_t i = 0; text[i];) {
        if (text[i] < 0x80) {
            ++i;
            continue;
        }
        uint32_t codepoint;
        size_t length;
        if (text[i] >= 0xc2 && text[i] <= 0xdf) {
            codepoint = text[i] & 0x1f;
            length = 2;
        } else if (text[i] >= 0xe0 && text[i] <= 0xef) {
            codepoint = text[i] & 0x0f;
            length = 3;
        } else if (text[i] >= 0xf0 && text[i] <= 0xf4) {
            codepoint = text[i] & 0x07;
            length = 4;
        } else {
            return false;
        }
        for (size_t j = 1; j < length; ++j) {
            if (!text[i + j] || (text[i + j] & 0xc0) != 0x80) {
                return false;
            }
            codepoint = (codepoint << 6) | (text[i + j] & 0x3f);
        }
        if ((length == 3 && codepoint < 0x800) || (length == 4 && codepoint < 0x10000) ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff) || codepoint > 0x10ffff) {
            return false;
        }
        i += length;
    }
    return true;
}

static bool valid_id(const char *id)
{
    if (!id || !*id || strlen(id) > 40 || !strcmp(id, ".") || !strcmp(id, "..") ||
        !valid_utf8((const unsigned char *)id)) {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p) {
        if (*p < 0x20 || *p == 0x7f || *p == '/' || *p == '\\' || *p == ':' ||
            *p == '*' || *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|') {
            return false;
        }
    }
    return true;
}

static int session_path(char *path, size_t size, const char *id, const char *suffix)
{
    if (!valid_id(id)) {
        return -1;
    }
    const char *base = board_sdcard_mounted() ? "/sdcard/system/sessions" : "/internal/system/sessions";
    char root[SESSION_PATH_CAP];
    if (snprintf(root, sizeof(root), "%s/%s", base, workspace_name()) >= sizeof(root)) {
        return -1;
    }
    mkdir(board_sdcard_mounted() ? "/sdcard/system" : "/internal/system", 0775);
    mkdir(base, 0775);
    mkdir(root, 0775);
    int len = snprintf(path, size, "%s/%s.json%s", root, id, suffix);
    return len > 0 && (size_t)len < size ? 0 : -1;
}

int session_exists(const char *id)
{
    char path[SESSION_PATH_CAP];
    return session_path(path, sizeof(path), id, "") == 0 && access(path, F_OK) == 0;
}

int session_list(char *buffer, size_t size)
{
    char path[SESSION_PATH_CAP];
    if (!buffer || !size || session_path(path, sizeof(path), "default", "") != 0) {
        return -1;
    }
    char *slash = strrchr(path, '/');
    *slash = '\0';
    DIR *dir = opendir(path);
    if (!dir) {
        return -1;
    }
    buffer[0] = '\0';
    int result = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        size_t len = strlen(entry->d_name);
        if (len <= 5 || strcmp(entry->d_name + len - 5, ".json")) {
            continue;
        }
        char id[64];
        snprintf(id, sizeof(id), "%.*s", (int)(len - 5), entry->d_name);
        if (!valid_id(id)) {
            continue;
        }
        size_t used = strlen(buffer);
        int written = snprintf(buffer + used, size - used, "%s\n", id);
        if (written < 0 || (size_t)written >= size - used) {
            result = -1;
            break;
        }
    }
    closedir(dir);
    return result;
}

int session_rename(const char *id, const char *new_id)
{
    char source[SESSION_PATH_CAP];
    char target[SESSION_PATH_CAP];
    if (session_path(source, sizeof(source), id, "") != 0 ||
        session_path(target, sizeof(target), new_id, "") != 0 || session_exists(new_id)) {
        return -1;
    }
    return rename(source, target);
}

int session_delete(const char *id)
{
    char path[SESSION_PATH_CAP];
    if (session_path(path, sizeof(path), id, "") != 0) {
        return -1;
    }
    return remove(path);
}

int session_archive(const char *id, cJSON *messages)
{
    char archive_id[48];
    int len = snprintf(archive_id, sizeof(archive_id), "%s-archive", id);
    if (len <= 0 || len > 40) {
        return -1;
    }
    cJSON *archive = session_load(archive_id);
    if (!archive) {
        if (session_exists(archive_id)) {
            return -1;
        }
        archive = cJSON_CreateArray();
    }
    cJSON *message;
    cJSON_ArrayForEach(message, messages) {
        cJSON_AddItemToArray(archive, cJSON_Duplicate(message, true));
    }
    int result = session_save(archive_id, archive);
    cJSON_Delete(archive);
    return result;
}

cJSON *session_load(const char *id)
{
    char path[SESSION_PATH_CAP];
    if (session_path(path, sizeof(path), id, "") != 0) {
        return NULL;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    char *text = malloc(SESSION_SIZE_CAP + 1);
    if (!text) {
        fclose(file);
        return NULL;
    }
    size_t len = fread(text, 1, SESSION_SIZE_CAP, file);
    bool complete = len < SESSION_SIZE_CAP && !ferror(file);
    fclose(file);
    if (!complete) {
        free(text);
        return NULL;
    }
    text[len] = '\0';
    cJSON *messages = cJSON_Parse(text);
    free(text);
    if (!cJSON_IsArray(messages)) {
        cJSON_Delete(messages);
        return NULL;
    }
    return messages;
}

int session_save(const char *id, cJSON *messages)
{
    char path[SESSION_PATH_CAP];
    char temp[SESSION_PATH_CAP];
    char backup[SESSION_PATH_CAP];
    if (!cJSON_IsArray(messages) || session_path(path, sizeof(path), id, "") != 0 ||
        session_path(temp, sizeof(temp), id, ".tmp") != 0 ||
        session_path(backup, sizeof(backup), id, ".bak") != 0) {
        return -1;
    }
    char *text = cJSON_PrintUnformatted(messages);
    if (!text) {
        return -1;
    }
    FILE *file = fopen(temp, "wb");
    if (!file) {
        free(text);
        return -1;
    }
    size_t len = strlen(text);
    int result = fwrite(text, 1, len, file) == len && fflush(file) == 0 && fsync(fileno(file)) == 0 ? 0 : -1;
    if (fclose(file) != 0) {
        result = -1;
    }
    free(text);
    if (result != 0) {
        remove(temp);
        return -1;
    }
    bool original = access(path, F_OK) == 0;
    if (original) {
        remove(backup);
        if (rename(path, backup) != 0) {
            remove(temp);
            return -1;
        }
    }
    if (rename(temp, path) != 0) {
        remove(temp);
        if (original) {
            rename(backup, path);
        }
        return -1;
    }
    if (original) {
        remove(backup);
    }
    return 0;
}
