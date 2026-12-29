#include <string.h>

#include "openclaw/oc_token_store.h"

/*
 * Static (the Amiga's stack is small) and used only while ops->lock is
 * held: on the Amiga that lock is a semaphore every task of the program
 * takes, so the buffers are never shared. All of them hold secrets and are
 * wiped before the lock is released.
 */
typedef struct store_names {
    char legacy[OC_TOKEN_STORE_PATH_MAX + 16U];
    char legacy_backup[OC_TOKEN_STORE_PATH_MAX + 16U];
    char legacy_temporary[OC_TOKEN_STORE_PATH_MAX + 16U];
    char store[OC_TOKEN_STORE_PATH_MAX + 16U];
    char store_backup[OC_TOKEN_STORE_PATH_MAX + 16U];
    char store_temporary[OC_TOKEN_STORE_PATH_MAX + 16U];
} store_names;

static store_names names;
static char text[OC_TOKEN_FILE_CAPACITY];
static char legacy[OC_TOKEN_FILE_CAPACITY];
static char next[OC_TOKEN_FILE_CAPACITY];
static char taken[OC_CREDSTORE_TOKEN_CAPACITY];

static void wipe_locked(void)
{
    memset(text, 0, sizeof(text));
    memset(legacy, 0, sizeof(legacy));
    memset(next, 0, sizeof(next));
    memset(taken, 0, sizeof(taken));
}

static int join(char *output, const char *path, const char *suffix_a, const char *suffix_b)
{
    size_t length;
    length = strlen(path) + strlen(suffix_a) + strlen(suffix_b);
    if (length >= sizeof(names.store)) return 0;
    strcpy(output, path);
    strcat(output, suffix_a);
    strcat(output, suffix_b);
    return 1;
}

static size_t name_length(const char *path)
{
    const char *name;
    const char *cursor;
    name = path;
    for (cursor = path; *cursor != '\0'; cursor++)
        if (*cursor == ':' || *cursor == '/') name = cursor + 1;
    return strlen(name);
}

/* 0 when a name does not fit: never a cut name, which could be the store
 * itself or its other sibling. */
static int names_of(const oc_token_store_ops *ops, const char *path)
{
    if (path == NULL || path[0] == '\0' || strlen(path) > OC_TOKEN_STORE_PATH_MAX) return 0;
    if (!join(names.legacy, path, "", "") || !join(names.legacy_backup, path, ".bak", "") ||
        !join(names.legacy_temporary, path, ".tmp", "") ||
        !join(names.store, path, OC_TOKEN_STORE_SUFFIX, "") ||
        !join(names.store_backup, path, OC_TOKEN_STORE_SUFFIX, ".bak") ||
        !join(names.store_temporary, path, OC_TOKEN_STORE_SUFFIX, ".tmp"))
        return 0;
    if (ops->name_max != 0U && name_length(names.store_backup) > ops->name_max) return 0;
    return 1;
}

static int valid_ops(const oc_token_store_ops *ops)
{
    return ops != NULL && ops->lock != NULL && ops->unlock != NULL && ops->exists != NULL &&
        ops->read != NULL && ops->write != NULL && ops->rename != NULL && ops->remove != NULL;
}

/* 1, 0, or -1 (unknown; also an out-of-range answer). */
static int presence(const oc_token_store_ops *ops, const char *path)
{
    int found;
    found = ops->exists(ops->user, path);
    return found == 0 || found == 1 ? found : -1;
}

/* A target missing next to its backup is put back. -1 when that fails or
 * either existence is unknown: reading on would take the file as absent
 * and a later write would delete the backup with the only copy. */
static int recover(const oc_token_store_ops *ops, const char *target, const char *backup)
{
    int target_there;
    int backup_there;
    target_there = presence(ops, target);
    if (target_there != 0) return target_there < 0 ? -1 : 0;
    backup_there = presence(ops, backup);
    if (backup_there <= 0) return backup_there;
    return ops->rename(ops->user, backup, target) ? 1 : -1;
}

/* 1 read, 0 none (data ""), -1 unreadable or oversized. */
static int read_text(const oc_token_store_ops *ops, const char *path, char *data, size_t *length)
{
    int read;
    *length = 0U;
    data[0] = '\0';
    read = ops->read(ops->user, path, data, OC_TOKEN_FILE_CAPACITY, length);
    if (read <= 0) {
        memset(data, 0, OC_TOKEN_FILE_CAPACITY);
        *length = 0U;
    }
    if (read > 0 && *length >= OC_TOKEN_FILE_CAPACITY) return -1;
    if (read > 0) data[*length] = '\0';
    return read;
}

/* data replaces the store; "" removes it, the backup first. */
static int store_write(const oc_token_store_ops *ops, const char *data)
{
    size_t length;
    int had_target;
    length = strlen(data);
    if (length == 0U) {
        if (!ops->remove(ops->user, names.store_backup)) return 0;
        if (!ops->remove(ops->user, names.store)) return 0;
        (void)ops->remove(ops->user, names.store_temporary);
        return 1;
    }
    if (!ops->write(ops->user, names.store_temporary, data, length)) {
        (void)ops->remove(ops->user, names.store_temporary);
        return 0;
    }
    had_target = presence(ops, names.store);
    if (had_target < 0) {
        (void)ops->remove(ops->user, names.store_temporary);
        return 0;
    }
    if (had_target) {
        if (!ops->remove(ops->user, names.store_backup) ||
            !ops->rename(ops->user, names.store, names.store_backup)) {
            (void)ops->remove(ops->user, names.store_temporary);
            return 0;
        }
    }
    if (!ops->rename(ops->user, names.store_temporary, names.store)) {
        if (had_target) (void)ops->rename(ops->user, names.store_backup, names.store);
        (void)ops->remove(ops->user, names.store_temporary);
        return 0;
    }
    /* Left over, it is ignored next to its complete target and removed by
     * the next write or removal. */
    if (had_target) (void)ops->remove(ops->user, names.store_backup);
    return 1;
}

/*
 * The store's text in text, the old file migrated first. strict: the
 * migration must be on disk (store written, old file removed) before
 * anything may change, or a consumed token would come back from the old
 * file. Not strict (find): the merged text is used even when it could not
 * be written yet.
 */
static oc_token_store_result load(const oc_token_store_ops *ops, int strict, size_t *length)
{
    size_t legacy_length;
    int read;
    int merged;
    *length = 0U;
    if (recover(ops, names.store, names.store_backup) < 0 ||
        recover(ops, names.legacy, names.legacy_backup) < 0)
        return OC_TOKEN_STORE_IO_ERROR;
    /* Only holders of the lock write the store, so a backup next to the
     * complete store and a temporary file are left over from a write whose
     * last removal failed: they may hold spent tokens. */
    switch (presence(ops, names.store)) {
    case 1:
        (void)ops->remove(ops->user, names.store_backup);
        break;
    case 0:
        break;
    default:
        return OC_TOKEN_STORE_IO_ERROR;
    }
    (void)ops->remove(ops->user, names.store_temporary);
    read = read_text(ops, names.store, text, length);
    if (read < 0) return OC_TOKEN_STORE_INVALID;
    read = read_text(ops, names.legacy, legacy, &legacy_length);
    if (read < 0) return OC_TOKEN_STORE_INVALID;
    if (read == 0) {
        /* No old file (and, recovered above, no old backup): an old
         * .tmp is a write no version will ever finish or read. Never a
         * token; removed by a change (strict), as it may hold a secret. */
        if (strict && !ops->remove(ops->user, names.legacy_temporary))
            return OC_TOKEN_STORE_IO_ERROR;
        return OC_TOKEN_STORE_OK;
    }
    merged = oc_token_file_merge(text, *length, legacy, legacy_length, next, sizeof(next));
    memset(legacy, 0, sizeof(legacy));
    if (merged < 0) return OC_TOKEN_STORE_INVALID;
    if (merged > 0 && !store_write(ops, next)) {
        if (strict) return OC_TOKEN_STORE_IO_ERROR;
    } else if (!ops->remove(ops->user, names.legacy_backup) ||
               !ops->remove(ops->user, names.legacy)) {
        /* The store has everything; the old file comes back next time
         * and is skipped as a duplicate, unless a token was spent. */
        if (strict) return OC_TOKEN_STORE_IO_ERROR;
    } else {
        (void)ops->remove(ops->user, names.legacy_temporary);
    }
    *length = strlen(next);
    memcpy(text, next, *length + 1U);
    memset(next, 0, sizeof(next));
    return OC_TOKEN_STORE_OK;
}

static oc_token_store_result begin(const oc_token_store_ops *ops, const char *path)
{
    if (!valid_ops(ops)) return OC_TOKEN_STORE_INVALID;
    if (!ops->lock(ops->user)) return OC_TOKEN_STORE_BUSY;
    if (!names_of(ops, path)) {
        ops->unlock(ops->user);
        return OC_TOKEN_STORE_INVALID;
    }
    return OC_TOKEN_STORE_OK;
}

static void end(const oc_token_store_ops *ops)
{
    wipe_locked();
    ops->unlock(ops->user);
}

oc_token_match oc_token_store_find(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, char *token, size_t capacity)
{
    oc_token_match match;
    size_t length;
    if (token == NULL || capacity == 0U) return OC_TOKEN_NONE;
    token[0] = '\0';
    if (!oc_token_binding_valid(binding) || begin(ops, path) != OC_TOKEN_STORE_OK)
        return OC_TOKEN_NONE;
    match = OC_TOKEN_NONE;
    if (load(ops, 0, &length) == OC_TOKEN_STORE_OK)
        match = oc_token_file_find(text, length, binding, allow_legacy, token, capacity);
    end(ops);
    return match;
}

typedef enum store_change {
    CHANGE_PUT,
    CHANGE_CONSUME,
    CHANGE_FORGET,
    CHANGE_BIND,
    CHANGE_KEEP
} store_change;

/* One read-modify-write under the lock. */
static oc_token_store_result change(const oc_token_store_ops *ops, const char *path,
    store_change kind, const char *binding, const char *token, int flag)
{
    oc_token_store_result result;
    size_t length;
    int changed;
    result = begin(ops, path);
    if (result != OC_TOKEN_STORE_OK) return result;
    result = load(ops, 1, &length);
    if (result == OC_TOKEN_STORE_OK) {
        switch (kind) {
        case CHANGE_PUT:
            changed = oc_token_file_put(text, length, binding, token, next, sizeof(next)) ? 1 : -1;
            break;
        case CHANGE_CONSUME:
            changed = oc_token_file_consume(text, length, binding, token, next, sizeof(next));
            break;
        case CHANGE_FORGET:
            changed = oc_token_file_forget(text, length, binding, next, sizeof(next));
            break;
        case CHANGE_BIND:
            changed = oc_token_file_bind_legacy(text, length, binding, next, sizeof(next));
            break;
        default:
            changed = oc_token_file_keep(text, length, binding, flag, next, sizeof(next));
            break;
        }
        if (changed < 0) result = OC_TOKEN_STORE_INVALID;
        else if (changed > 0 && !store_write(ops, next)) result = OC_TOKEN_STORE_IO_ERROR;
    }
    end(ops);
    return result;
}

oc_token_store_result oc_token_store_put(const oc_token_store_ops *ops, const char *path,
    const char *binding, const char *token)
{
    if (!oc_token_binding_valid(binding) || !oc_token_file_valid_token(token))
        return OC_TOKEN_STORE_INVALID;
    return change(ops, path, CHANGE_PUT, binding, token, 0);
}

oc_token_store_result oc_token_store_consume(const oc_token_store_ops *ops, const char *path,
    const char *binding, const char *token)
{
    if (!oc_token_binding_valid(binding) || !oc_token_file_valid_token(token))
        return OC_TOKEN_STORE_INVALID;
    return change(ops, path, CHANGE_CONSUME, binding, token, 0);
}

oc_token_store_result oc_token_store_forget(const oc_token_store_ops *ops, const char *path,
    const char *binding)
{
    if (!oc_token_binding_valid(binding)) return OC_TOKEN_STORE_INVALID;
    return change(ops, path, CHANGE_FORGET, binding, NULL, 0);
}

oc_token_store_result oc_token_store_bind(const oc_token_store_ops *ops, const char *path,
    const char *owner)
{
    if (owner != NULL && owner[0] != '\0' && !oc_token_binding_valid(owner))
        return OC_TOKEN_STORE_INVALID;
    return change(ops, path, CHANGE_BIND, owner, NULL, 0);
}

oc_token_store_result oc_token_store_keep(const oc_token_store_ops *ops, const char *path,
    const char *owner, int keep_legacy)
{
    if (owner != NULL && owner[0] != '\0' && !oc_token_binding_valid(owner))
        return OC_TOKEN_STORE_INVALID;
    return change(ops, path, CHANGE_KEEP, owner, NULL, keep_legacy);
}

oc_token_store_result oc_token_store_take(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, int (*accept)(void *user, const char *token),
    void *accept_user)
{
    oc_token_store_result result;
    size_t length;
    int dropped;
    if (!oc_token_binding_valid(binding) || accept == NULL) return OC_TOKEN_STORE_INVALID;
    result = begin(ops, path);
    if (result != OC_TOKEN_STORE_OK) return result;
    result = load(ops, 1, &length);
    if (result == OC_TOKEN_STORE_OK) {
        if (oc_token_file_find(text, length, binding, allow_legacy, taken, sizeof(taken)) ==
            OC_TOKEN_NONE) {
            result = OC_TOKEN_STORE_NOT_FOUND;
        } else if (!accept(accept_user, taken)) {
            result = OC_TOKEN_STORE_REFUSED;
        } else {
            dropped = oc_token_file_consume(text, length, binding, taken, next, sizeof(next));
            if (dropped < 0) result = OC_TOKEN_STORE_INVALID;
            else if (dropped > 0 && !store_write(ops, next)) result = OC_TOKEN_STORE_IO_ERROR;
        }
    }
    end(ops);
    return result;
}

oc_token_store_result oc_token_store_hold(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, int change_allowed,
    int (*step)(void *user, const char *token, oc_token_match match), void *user)
{
    oc_token_store_result result;
    size_t length;
    oc_token_match match;
    int answer;
    int dropped;
    if (!oc_token_binding_valid(binding) || step == NULL) return OC_TOKEN_STORE_INVALID;
    result = begin(ops, path);
    if (result != OC_TOKEN_STORE_OK) return result;
    /* A step that may consume needs the migration on disk first (strict),
     * or the spent token would come back from the old file. */
    result = load(ops, change_allowed, &length);
    if (result == OC_TOKEN_STORE_OK) {
        match = oc_token_file_find(text, length, binding, allow_legacy, taken, sizeof(taken));
        if (match == OC_TOKEN_NONE) taken[0] = '\0';
        answer = step(user, taken, match);
        if (answer == OC_TOKEN_STEP_CONSUME && change_allowed && taken[0] != '\0') {
            dropped = oc_token_file_consume(text, length, binding, taken, next, sizeof(next));
            if (dropped < 0) result = OC_TOKEN_STORE_INVALID;
            else if (dropped > 0 && !store_write(ops, next)) result = OC_TOKEN_STORE_IO_ERROR;
        }
    }
    end(ops);
    return result;
}

/* --- batch ----------------------------------------------------------------- */

static int batch_lock(void *user)
{
    return ((oc_token_store_batch *)user)->held;
}

static void batch_unlock(void *user)
{
    (void)user;
}

static int batch_exists(void *user, const char *path)
{
    const oc_token_store_ops *inner;
    inner = ((oc_token_store_batch *)user)->inner;
    return inner->exists(inner->user, path);
}

static int batch_read(void *user, const char *path, char *data, size_t capacity, size_t *length)
{
    const oc_token_store_ops *inner;
    inner = ((oc_token_store_batch *)user)->inner;
    return inner->read(inner->user, path, data, capacity, length);
}

static int batch_write(void *user, const char *path, const char *data, size_t length)
{
    const oc_token_store_ops *inner;
    inner = ((oc_token_store_batch *)user)->inner;
    return inner->write(inner->user, path, data, length);
}

static int batch_rename(void *user, const char *from, const char *to)
{
    const oc_token_store_ops *inner;
    inner = ((oc_token_store_batch *)user)->inner;
    return inner->rename(inner->user, from, to);
}

static int batch_remove(void *user, const char *path)
{
    const oc_token_store_ops *inner;
    inner = ((oc_token_store_batch *)user)->inner;
    return inner->remove(inner->user, path);
}

void oc_token_store_batch_begin(oc_token_store_batch *batch, const oc_token_store_ops *inner)
{
    memset(batch, 0, sizeof(*batch));
    batch->inner = inner;
    batch->ops.user = batch;
    batch->ops.lock = batch_lock;
    batch->ops.unlock = batch_unlock;
    batch->ops.exists = batch_exists;
    batch->ops.read = batch_read;
    batch->ops.write = batch_write;
    batch->ops.rename = batch_rename;
    batch->ops.remove = batch_remove;
    if (!valid_ops(inner)) {
        batch->busy = 1;
        return;
    }
    batch->ops.name_max = inner->name_max;
    batch->held = inner->lock(inner->user) ? 1 : 0;
    batch->busy = !batch->held;
}

void oc_token_store_batch_end(oc_token_store_batch *batch)
{
    if (batch->held) batch->inner->unlock(batch->inner->user);
    batch->held = 0;
}
