#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/var.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_config_save.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_token_file.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_token_store_amiga.h"

#define CONFIG_PATH_CAPACITY 512U
/* OpenClawNode.prefs stays small; foreign keys are preserved, not unbounded. */
#define NODE_PREFS_CAPACITY 2048U

/* 1 present, 0 proven absent, -1 unknown. */
static int path_state(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) {
        LONG error = IoErr();
        return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND ? 0 : -1;
    }
    UnLock(lock);
    return 1;
}

/*
 * AmigaDOS Rename does not replace an existing file. A write therefore
 * keeps the old complete file as .bak until the new complete .tmp has its
 * final name. If power was lost between those renames, the next read puts
 * the backup back before opening the preference file.
 */
static int recover_backup(const char *path)
{
    char backup[CONFIG_PATH_CAPACITY + 8U];
    int state;
    if (strlen(path) + 5U > sizeof(backup)) return -1;
    state = path_state(path);
    if (state != 0) return state;
    strcpy(backup, path);
    strcat(backup, OC_UPDATE_BACKUP_SUFFIX);
    state = path_state(backup);
    if (state != 1) return state;
    return Rename((CONST_STRPTR)backup, (CONST_STRPTR)path) ? 1 : -1;
}

/*
 * Every fopen..fclose of this file runs under the program's file lock
 * (oc_chat_amiga_files_obtain, nestable: the Settings write already holds
 * it): vbcc's FILE list is shared with the chat and terminal workers, which
 * read their credentials while the window saves (1.0.20, F-H2).
 */
static int read_file_locked(const char *path, char *output, size_t capacity, size_t *length)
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

static int read_file(const char *path, char *output, size_t capacity, size_t *length)
{
    int read;
    oc_chat_amiga_files_obtain();
    read = read_file_locked(path, output, capacity, length);
    oc_chat_amiga_files_release();
    return read;
}

/*
 * The save's read (#11): 0 only when the file is really missing (AmigaDOS
 * says object or drawer not found); any other failure to reach or open it
 * (a busy or locked file, a read error, a full RAM:) is -1, like a read
 * error or an oversized file. read_file above treats every failed open as
 * missing, which is right for loading (fall back to ENVARC:) but not for
 * a save that would then remove or replace an intact file.
 */
static int read_file_strict_locked(const char *path, char *output, size_t capacity,
    size_t *length)
{
    int state;
    FILE *file;
    size_t used;
    state = recover_backup(path);
    if (state != 1) return state;
    file = fopen(path, "rb");
    if (file == NULL) return -1;
    used = fread(output, 1U, capacity - 1U, file);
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
static int write_atomic_locked(const char *path, const char *data, size_t length)
{
    char temporary[CONFIG_PATH_CAPACITY + 8U];
    char backup[CONFIG_PATH_CAPACITY + 8U];
    FILE *file;
    int failed;
    oc_update_ops ops;
    oc_update_bits_ops bits;
    if (strlen(path) + sizeof(OC_UPDATE_TEMP_SUFFIX_CHAT) > sizeof(temporary) ||
        strlen(path) + sizeof(OC_UPDATE_BACKUP_SUFFIX) > sizeof(backup))
        return 0;
    ensure_parent(path);
    strcpy(temporary, path);
    /* review4 #10: the chat's own temporary; OpenClawStart SETUP writes
     * OpenClawNode.prefs through OC_UPDATE_TEMP_SUFFIX_SETUP. */
    strcat(temporary, OC_UPDATE_TEMP_SUFFIX_CHAT);
    file = fopen(temporary, "wb");
    if (file == NULL) return 0;
    failed = fwrite(data, 1U, length, file) != length || fflush(file) != 0;
    if (fclose(file) != 0) failed = 1;
    if (failed) {
        remove(temporary);
        return 0;
    }
    strcpy(backup, path);
    strcat(backup, OC_UPDATE_BACKUP_SUFFIX);
    if (recover_backup(path) < 0) {
        remove(temporary);
        return 0;
    }
    /* review3 #6: the shared, host-tested replace (test_update). Besides
     * the same .bak steps as before it survives the node's settled
     * recovery putting our moved-aside original back between the two
     * renames (OpenClawNode.prefs is read by another process): the
     * newest save still wins. */
    oc_update_amiga_ops(&ops);
    oc_update_amiga_bits_ops(&bits);
    /* review4 #10: a write- or delete-protected file of the user is not
     * replaced (the save reports the failure); otherwise its protection
     * bits carry over to the new file. */
    return oc_update_replace_user_file(&ops, &bits, path, temporary, backup, NULL) == 0;
}

static int write_atomic(const char *path, const char *data, size_t length)
{
    int written;
    oc_chat_amiga_files_obtain();
    written = write_atomic_locked(path, data, length);
    oc_chat_amiga_files_release();
    return written;
}

/*
 * ENV: (this session, RAM) through dos.library's variable API: it supports
 * nested names and real ENV handlers. No GVF_SAVE_VAR: that rewrites
 * ENVARC: in place, so a crash or a full disk mid-write would lose the
 * saved settings; ENVARC: is a disk drawer and takes write_atomic.
 */
#define ENV_VAR_NAME "OpenClaw/Companion.prefs"

static int set_env(const char *text, size_t length)
{
    LONG flags = (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM);
    return SetVar((CONST_STRPTR)ENV_VAR_NAME, (CONST_STRPTR)text, (LONG)length, flags) != 0;
}

/* The put-back of an ENV: that was proven absent. */
static int remove_env(void)
{
    int state = path_state(OC_CONFIG_AMIGA_ENV_PATH);
    if (state != 1) return state == 0;
    (void)DeleteVar((CONST_STRPTR)ENV_VAR_NAME, (ULONG)GVF_GLOBAL_ONLY);
    return path_state(OC_CONFIG_AMIGA_ENV_PATH) == 0;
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

int oc_config_amiga_read_stored(int envarc, char *output, size_t capacity, size_t *length)
{
    int read;
    if (output == NULL || capacity < 2U || length == NULL) return -1;
    oc_chat_amiga_files_obtain();
    read = read_file_strict_locked(envarc ? OC_CONFIG_AMIGA_ENVARC_PATH : OC_CONFIG_AMIGA_ENV_PATH,
        output, capacity, length);
    oc_chat_amiga_files_release();
    return read;
}

/* --- the Companion.prefs save (oc_config_save.h) ------------------------- */

static int save_io_read(void *user, const char *path, char *output, size_t capacity,
    size_t *length)
{
    int read;
    (void)user;
    oc_chat_amiga_files_obtain();
    read = read_file_strict_locked(path, output, capacity, length);
    oc_chat_amiga_files_release();
    return read;
}

static int save_io_write(void *user, const char *path, const char *data, size_t length)
{
    (void)user;
    return write_atomic(path, data, length);
}

/* The put-back of an ENVARC: that did not exist before the save. */
static int save_io_remove(void *user, const char *path)
{
    int state;
    (void)user;
    state = path_state(path);
    if (state != 1) return state == 0;
    return DeleteFile((CONST_STRPTR)path) != 0 && path_state(path) == 0;
}

static int save_io_set_env(void *user, const char *text, size_t length)
{
    (void)user;
    return set_env(text, length);
}

static int save_io_remove_env(void *user)
{
    (void)user;
    return remove_env();
}

/* The file lock (oc_chat_amiga_files_obtain) is held by the callers of
 * oc_config_save_full and oc_config_save_part over the whole transaction;
 * read_file and write_atomic take it again (it nests). */
static const oc_config_save_io save_io = {
    NULL, save_io_read, save_io_write, save_io_remove, save_io_set_env, save_io_remove_env
};

static oc_config_amiga_result save_result(oc_config_save_result result)
{
    switch (result) {
    case OC_CONFIG_SAVE_OK: return OC_CONFIG_AMIGA_OK;
    case OC_CONFIG_SAVE_NOT_FOUND: return OC_CONFIG_AMIGA_NOT_FOUND;
    case OC_CONFIG_SAVE_INVALID: return OC_CONFIG_AMIGA_INVALID;
    case OC_CONFIG_SAVE_ROLLBACK_FAILED: return OC_CONFIG_AMIGA_ROLLBACK_FAILED;
    default: return OC_CONFIG_AMIGA_IO_ERROR;
    }
}

oc_config_amiga_result oc_config_amiga_save(
    const oc_app_config *config,
    int save_envarc)
{
    char text[OC_CONFIG_FILE_CAPACITY];
    oc_config_save_result saved;
    if (oc_config_write(config, text, sizeof(text)) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_INVALID;
    /* Save (1.0.20, B-W5): ENVARC: first and atomically, then ENV:; a
     * failed write puts back what changed, ENV: included (old text, or
     * removed when there was none). Use never touches ENVARC:. One lock
     * over the whole save: no task reads either file half way. */
    oc_chat_amiga_files_obtain();
    saved = oc_config_save_full(&save_io, OC_CONFIG_AMIGA_ENV_PATH,
        OC_CONFIG_AMIGA_ENVARC_PATH, text, save_envarc);
    oc_chat_amiga_files_release();
    return save_result(saved);
}

/*
 * A partial save (1.0.20, B-W5; oc_config_save_part): only its lines
 * change, in each of ENV: and ENVARC: that exists, each in its own text.
 * ENV: keeps what "Use" chose, ENVARC: what was saved: one is never made
 * from the other, and a missing ENVARC: is not created (that would make a
 * "Use" saved). Both are merged before anything is written; ENVARC: is
 * written first, then ENV:; what a failed write changed is put back.
 */
static oc_config_amiga_result save_part(const oc_shot_options *shot, const oc_app_config *box)
{
    oc_config_save_result saved;
    oc_chat_amiga_files_obtain();
    saved = oc_config_save_part(&save_io, OC_CONFIG_AMIGA_ENV_PATH,
        OC_CONFIG_AMIGA_ENVARC_PATH, shot, box);
    oc_chat_amiga_files_release();
    return save_result(saved);
}

oc_config_amiga_result oc_config_amiga_save_shot_defaults(const oc_shot_options *shot)
{
    if (shot == NULL) return OC_CONFIG_AMIGA_INVALID;
    return save_part(shot, NULL);
}

oc_config_amiga_result oc_config_amiga_save_window_box(const oc_app_config *config)
{
    if (config == NULL || config->win_width == 0UL || config->win_height == 0UL)
        return OC_CONFIG_AMIGA_INVALID;
    return save_part(NULL, config);
}

/*
 * OpenClawNode.prefs (review4 #10, round 2) is also read and rewritten by
 * OpenClawStart SETUP and recovered by the node: every read here, its
 * recovery and every read-modify-write run under the cross-program lock
 * (oc_update_amiga_prefs_lock, bounded wait) through oc_update_read_file /
 * oc_update_edit_file, with DOS I/O only (no vbcc FILE, so the chat's
 * file lock is not needed for it; it may be held by the caller: lock
 * order chat file lock -> prefs lock). Busy, a failed recovery or an
 * unreadable file fail closed: nothing is written.
 */
#define NODE_PREFS_TEMP OC_CONFIG_AMIGA_NODE_PREFS OC_UPDATE_TEMP_SUFFIX_CHAT
#define NODE_PREFS_BACKUP OC_CONFIG_AMIGA_NODE_PREFS OC_UPDATE_BACKUP_SUFFIX

/* Used only while the prefs lock is held (static: the stack is small). */
static char node_old[NODE_PREFS_CAPACITY];
static char node_new[NODE_PREFS_CAPACITY];
static char node_scratch[NODE_PREFS_CAPACITY];

/* 1 read, 0 no file, -1 busy or unreadable (text NUL terminated). */
static int node_prefs_read(char *text, size_t capacity, size_t *length)
{
    oc_update_ops ops;
    oc_update_lock_ops lock;
    oc_update_amiga_ops(&ops);
    oc_update_amiga_prefs_lock(&lock);
    return oc_update_read_file(&ops, &lock, OC_CONFIG_AMIGA_NODE_PREFS, NODE_PREFS_BACKUP, text, capacity,
        length);
}

int oc_config_amiga_read_node_prefs(char *output, size_t capacity, size_t *length)
{
    if (output == NULL || capacity < 2U || length == NULL) return -1;
    return node_prefs_read(output, capacity, length);
}

static oc_config_amiga_result node_prefs_edit(oc_update_edit_fn edit, void *user)
{
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops lock;
    oc_update_edit_result result;
    oc_update_amiga_ops(&ops);
    oc_update_amiga_bits_ops(&bits);
    oc_update_amiga_prefs_lock(&lock);
    result = oc_update_edit_file(&ops, &bits, &lock, OC_CONFIG_AMIGA_NODE_PREFS, NODE_PREFS_TEMP,
        NODE_PREFS_BACKUP, node_old, sizeof(node_old), node_new, sizeof(node_new), edit, user, NULL);
    switch (result) {
    case OC_UPDATE_EDIT_OK: return OC_CONFIG_AMIGA_OK;
    case OC_UPDATE_EDIT_EDIT_FAILED: return OC_CONFIG_AMIGA_INVALID;
    case OC_UPDATE_EDIT_READ_FAILED: return OC_CONFIG_AMIGA_INVALID;
    default: return OC_CONFIG_AMIGA_IO_ERROR; /* busy, recovery, protected, write */
    }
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
    read = node_prefs_read(text, sizeof(text), &length);
    if (read == 0) return OC_CONFIG_AMIGA_NOT_FOUND;
    if (read < 0) return OC_CONFIG_AMIGA_INVALID;
    if (oc_config_get_prefs_line(text, length, "EXEC", mode, capacity) != OC_CONFIG_OK)
        return OC_CONFIG_AMIGA_NOT_FOUND;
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
    if (node_prefs_read(text, sizeof(text), &length) != 1 ||
        oc_config_get_prefs_line(text, length, OC_DEVICE_NAME_PREFS_KEY, value,
            sizeof(value)) != OC_CONFIG_OK ||
        !oc_device_name_from_prefs_value(value, name, capacity))
        return OC_CONFIG_AMIGA_NOT_FOUND;
    return OC_CONFIG_AMIGA_OK;
}

typedef struct node_settings_edit {
    const oc_config_profile *profile;
    const char *mode;
    const char *device_name;
} node_settings_edit;

/* The merge runs on the text read under the lock, so a change another
 * program made since the Settings window opened is kept. */
static int edit_node_settings(void *user, const char *old_text, size_t old_length, int existed, char *out,
    size_t capacity, size_t *out_length)
{
    const node_settings_edit *edit = (const node_settings_edit *)user;
    if (capacity > sizeof(node_scratch)) return 0;
    if (oc_config_node_prefs_update(existed ? old_text : "", existed ? old_length : 0U, edit->profile,
            edit->mode, edit->device_name, out, node_scratch, capacity) != OC_CONFIG_OK)
        return 0;
    *out_length = strlen(out);
    return 1;
}

oc_config_amiga_result oc_config_amiga_set_node_settings(
    const oc_config_profile *profile,
    const char *mode,
    const char *device_name)
{
    node_settings_edit edit;
    if (profile == NULL || mode == NULL) return OC_CONFIG_AMIGA_INVALID;
    edit.profile = profile;
    edit.mode = mode;
    edit.device_name = device_name;
    return node_prefs_edit(edit_node_settings, &edit);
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

/* --- pending bootstrap tokens (oc_token_store.h) -------------------------- */

/*
 * The window's batch (oc_token_store_batch): one bounded wait for the
 * token lock per Save, startup binding or Neu koppeln, instead of one per
 * file. Only the task that began it uses it. The caller holds the chat's
 * file lock from begin to end, and every access below runs under it, so
 * the worker never even reads the batch meanwhile. Nested begins count.
 */
static oc_token_store_ops batch_inner;
static oc_token_store_batch batch;
static struct Task *batch_owner;
static unsigned int batch_depth;

void oc_config_amiga_token_batch_begin(void)
{
    if (batch_depth++ == 0U) {
        oc_token_store_amiga_ops(&batch_inner, OC_TOKEN_STORE_WAIT_WINDOW);
        oc_token_store_batch_begin(&batch, &batch_inner);
        batch_owner = FindTask(NULL);
    }
}

void oc_config_amiga_token_batch_end(void)
{
    if (batch_depth != 0U && --batch_depth == 0U) {
        oc_token_store_batch_end(&batch);
        batch_owner = NULL;
    }
}

/* Called with the file lock held. */
static const oc_token_store_ops *token_ops(oc_token_store_ops *local)
{
    if (batch_depth != 0U && batch_owner == FindTask(NULL)) return &batch.ops;
    oc_token_store_amiga_ops(local, OC_TOKEN_STORE_WAIT_WORKER);
    return local;
}

static oc_config_amiga_result token_result(oc_token_store_result result)
{
    if (result == OC_TOKEN_STORE_OK) return OC_CONFIG_AMIGA_OK;
    if (result == OC_TOKEN_STORE_INVALID) return OC_CONFIG_AMIGA_INVALID;
    return OC_CONFIG_AMIGA_IO_ERROR;
}

int oc_config_amiga_token_find(const char *path, const char *binding,
    int allow_legacy, char *token, size_t capacity)
{
    oc_token_store_ops local;
    oc_token_match match;
    oc_chat_amiga_files_obtain();
    match = oc_token_store_find(token_ops(&local), path, binding, allow_legacy, token, capacity);
    oc_chat_amiga_files_release();
    return match != OC_TOKEN_NONE;
}

oc_config_amiga_result oc_config_amiga_token_put(const char *path, const char *binding,
    const char *token)
{
    oc_token_store_ops local;
    oc_token_store_result result;
    oc_chat_amiga_files_obtain();
    result = oc_token_store_put(token_ops(&local), path, binding, token);
    oc_chat_amiga_files_release();
    return token_result(result);
}

oc_config_amiga_result oc_config_amiga_token_consume(const char *path, const char *binding,
    const char *token)
{
    oc_token_store_ops local;
    oc_token_store_result result;
    oc_chat_amiga_files_obtain();
    result = oc_token_store_consume(token_ops(&local), path, binding, token);
    oc_chat_amiga_files_release();
    return token_result(result);
}

oc_config_amiga_result oc_config_amiga_token_forget(const char *path, const char *binding)
{
    oc_token_store_ops local;
    oc_token_store_result result;
    oc_chat_amiga_files_obtain();
    result = oc_token_store_forget(token_ops(&local), path, binding);
    oc_chat_amiga_files_release();
    return token_result(result);
}

oc_config_amiga_result oc_config_amiga_token_bind(const char *path, const char *owner)
{
    oc_token_store_ops local;
    oc_token_store_result result;
    oc_chat_amiga_files_obtain();
    result = oc_token_store_bind(token_ops(&local), path, owner);
    oc_chat_amiga_files_release();
    return token_result(result);
}

oc_config_amiga_result oc_config_amiga_token_keep(const char *path, const char *owner,
    int keep_legacy)
{
    oc_token_store_ops local;
    oc_token_store_result result;
    oc_chat_amiga_files_obtain();
    result = oc_token_store_keep(token_ops(&local), path, owner, keep_legacy);
    oc_chat_amiga_files_release();
    return token_result(result);
}
