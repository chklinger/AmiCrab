#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/var.h>
#include <proto/dos.h>

#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_text.h"

#define CONFIG_PATH_CAPACITY 512U
/* OpenClawNode.prefs stays small; foreign keys are preserved, not unbounded. */
#define NODE_PREFS_CAPACITY 2048U

static int path_exists(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) return 0;
    UnLock(lock);
    return 1;
}

/*
 * AmigaDOS Rename does not replace an existing file. A write therefore
 * keeps the old complete file as .bak until the new complete .tmp has its
 * final name. If power was lost between those renames, the next read puts
 * the backup back before opening the preference file.
 */
static void recover_backup(const char *path)
{
    char backup[CONFIG_PATH_CAPACITY + 8U];
    if (strlen(path) + 5U > sizeof(backup) || path_exists(path)) return;
    strcpy(backup, path);
    strcat(backup, ".bak");
    if (path_exists(backup))
        (void)Rename((CONST_STRPTR)backup, (CONST_STRPTR)path);
}

static int read_file(const char *path, char *output, size_t capacity, size_t *length)
{
    FILE *file;
    size_t used;
    recover_backup(path);
    file = fopen(path, "rb");
    if (file == NULL) return 0;
    used = fread(output, 1U, capacity - 1U, file);
    /* A file that fills the whole buffer is treated as oversized. */
    if (ferror(file) || used >= capacity - 1U) {
        fclose(file);
        return -1;
    }
    fclose(file);
    output[used] = '\0';
    *length = used;
    return 1;
}

/* ENV:OpenClaw/... or ENVARC:OpenClaw/...: the drawer may not exist yet. */
static void ensure_parent(const char *path)
{
    char parent[CONFIG_PATH_CAPACITY];
    const char *slash;
    size_t length;
    BPTR lock;
    slash = strrchr(path, '/');
    if (slash == NULL) return;
    length = (size_t)(slash - path);
    if (length >= sizeof(parent)) return;
    memcpy(parent, path, length);
    parent[length] = '\0';
    lock = CreateDir((CONST_STRPTR)parent);
    if (lock != (BPTR)0) UnLock(lock);
}

/* Full temporary sibling, flushed, then renamed over the target. */
static int write_atomic(const char *path, const char *data, size_t length)
{
    char temporary[CONFIG_PATH_CAPACITY + 8U];
    char backup[CONFIG_PATH_CAPACITY + 8U];
    FILE *file;
    int failed;
    int had_target;
    if (strlen(path) + 5U > sizeof(temporary)) return 0;
    ensure_parent(path);
    strcpy(temporary, path);
    strcat(temporary, ".tmp");
    file = fopen(temporary, "wb");
    if (file == NULL) return 0;
    failed = fwrite(data, 1U, length, file) != length || fflush(file) != 0;
    if (fclose(file) != 0) failed = 1;
    if (failed) {
        remove(temporary);
        return 0;
    }
    strcpy(backup, path);
    strcat(backup, ".bak");
    recover_backup(path);
    had_target = path_exists(path);
    if (had_target) {
        (void)DeleteFile((CONST_STRPTR)backup);
        if (!Rename((CONST_STRPTR)path, (CONST_STRPTR)backup)) {
            remove(temporary);
            return 0;
        }
    }
    if (!Rename((CONST_STRPTR)temporary, (CONST_STRPTR)path)) {
        if (had_target)
            (void)Rename((CONST_STRPTR)backup, (CONST_STRPTR)path);
        remove(temporary);
        return 0;
    }
    if (had_target) (void)DeleteFile((CONST_STRPTR)backup);
    return 1;
}

oc_config_amiga_result oc_config_amiga_load(
    oc_app_config *config,
    char *error,
    size_t error_capacity)
{
    char text[OC_CONFIG_FILE_CAPACITY];
    size_t length;
    int read;
    if (config == NULL) return OC_CONFIG_AMIGA_INVALID;
    oc_config_defaults(config);
    read = read_file(OC_CONFIG_AMIGA_ENV_PATH, text, sizeof(text), &length);
    if (read == 0)
        read = read_file(OC_CONFIG_AMIGA_ENVARC_PATH, text, sizeof(text), &length);
    if (read == 0) return OC_CONFIG_AMIGA_NOT_FOUND;
    if (read < 0) {
        if (error != NULL && error_capacity != 0U) {
            strncpy(error, oc_text(MSG_CFG_FILE_TOO_BIG), error_capacity - 1U);
            error[error_capacity - 1U] = '\0';
        }
        return OC_CONFIG_AMIGA_INVALID;
    }
    if (oc_config_parse(config, text, length, error, error_capacity) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_INVALID;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_save(
    const oc_app_config *config,
    int save_envarc)
{
    char text[OC_CONFIG_FILE_CAPACITY];
    LONG flags;
    if (oc_config_write(config, text, sizeof(text)) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_INVALID;
    /* This is the AmigaDOS API for ENV:/ENVARC: variables. It supports
     * nested filesystem-style names and real ENV handlers; manually
     * renaming sibling files is not portable across those handlers. */
    flags = (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM);
    if (save_envarc) flags |= (LONG)GVF_SAVE_VAR;
    if (!SetVar((CONST_STRPTR)"OpenClaw/Companion.prefs",
            (CONST_STRPTR)text, (LONG)strlen(text), flags))
        return OC_CONFIG_AMIGA_IO_ERROR;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_exec_mode(
    char *mode,
    size_t capacity)
{
    char text[NODE_PREFS_CAPACITY];
    size_t length;
    int read;
    if (mode == NULL || capacity == 0U) return OC_CONFIG_AMIGA_INVALID;
    mode[0] = '\0';
    read = read_file(OC_CONFIG_AMIGA_NODE_PREFS, text, sizeof(text), &length);
    if (read == 0) return OC_CONFIG_AMIGA_NOT_FOUND;
    if (read < 0) return OC_CONFIG_AMIGA_INVALID;
    if (oc_config_get_prefs_line(text, length, "EXEC", mode, capacity) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_NOT_FOUND;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_set_exec_mode(const char *mode)
{
    char text[NODE_PREFS_CAPACITY];
    char updated[NODE_PREFS_CAPACITY];
    size_t length;
    int read;
    if (mode == NULL ||
        (strcmp(mode, "SAFE") != 0 && strcmp(mode, "TRUSTED") != 0))
        return OC_CONFIG_AMIGA_INVALID;
    length = 0U;
    read = read_file(OC_CONFIG_AMIGA_NODE_PREFS, text, sizeof(text), &length);
    if (read < 0) return OC_CONFIG_AMIGA_INVALID;
    if (oc_config_set_prefs_line(read == 1 ? text : NULL, length, "EXEC", mode,
            updated, sizeof(updated)) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_INVALID;
    if (!write_atomic(OC_CONFIG_AMIGA_NODE_PREFS, updated, strlen(updated)))
        return OC_CONFIG_AMIGA_IO_ERROR;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_device_name(
    char *name,
    size_t capacity)
{
    char text[NODE_PREFS_CAPACITY];
    char value[OC_CONFIG_LINE_CAPACITY];
    size_t length;
    if (name == NULL || capacity == 0U) return OC_CONFIG_AMIGA_INVALID;
    name[0] = '\0';
    if (read_file(OC_CONFIG_AMIGA_NODE_PREFS, text, sizeof(text), &length) != 1 ||
        oc_config_get_prefs_line(text, length, OC_DEVICE_NAME_PREFS_KEY, value,
            sizeof(value)) != OC_CONFIG_OK ||
        !oc_device_name_from_prefs_value(value, name, capacity))
        return OC_CONFIG_AMIGA_NOT_FOUND;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_set_node_settings(
    const oc_config_profile *profile,
    const char *mode,
    const char *device_name)
{
    char first[NODE_PREFS_CAPACITY];
    char second[NODE_PREFS_CAPACITY];
    char port[12];
    size_t length;
    int read;
    unsigned char fingerprint[OC_TLS_SHA256_BYTES];
    if (profile == NULL || mode == NULL || !oc_device_name_valid(device_name) ||
        (strcmp(mode, "SAFE") != 0 && strcmp(mode, "TRUSTED") != 0) ||
        !oc_config_valid_host(profile->host) ||
        !oc_config_valid_port((unsigned long)profile->port) ||
        (profile->tls && !oc_tls_fingerprint_parse(profile->tls_fingerprint,
            fingerprint)))
        return OC_CONFIG_AMIGA_INVALID;
    length = 0U;
    read = read_file(OC_CONFIG_AMIGA_NODE_PREFS, first, sizeof(first), &length);
    if (read < 0) return OC_CONFIG_AMIGA_INVALID;
    if (read == 0) first[0] = '\0';
    sprintf(port, "%u", profile->port);
    if (oc_config_set_prefs_line(first, length, "EXEC", mode,
            second, sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), "HOST", profile->host,
            first, sizeof(first)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(first, strlen(first), "PORT", port,
            second, sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), "TLS",
            profile->tls ? "1" : "0", first, sizeof(first)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(first, strlen(first), "TLSFINGERPRINT",
            profile->tls_fingerprint, second, sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), OC_DEVICE_NAME_PREFS_KEY,
            device_name, first, sizeof(first)) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_INVALID;
    if (!write_atomic(OC_CONFIG_AMIGA_NODE_PREFS, first, strlen(first)))
        return OC_CONFIG_AMIGA_IO_ERROR;
    return OC_CONFIG_AMIGA_OK;
}

oc_config_amiga_result oc_config_amiga_write_line(
    const char *path,
    const char *line)
{
    char text[OC_CONFIG_LINE_CAPACITY];
    size_t length;
    if (path == NULL || line == NULL || line[0] == '\0') return OC_CONFIG_AMIGA_INVALID;
    length = strlen(line);
    if (length + 2U > sizeof(text)) return OC_CONFIG_AMIGA_INVALID;
    memcpy(text, line, length);
    text[length] = '\n';
    text[length + 1U] = '\0';
    if (!write_atomic(path, text, length + 1U)) return OC_CONFIG_AMIGA_IO_ERROR;
    return OC_CONFIG_AMIGA_OK;
}
