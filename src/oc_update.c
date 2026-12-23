#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_update.h"

typedef struct oc_update_entry {
    const char *name;
    oc_update_kind kind;
} oc_update_entry;

/* The package files an update may replace (the Installer's copy list).
 * Identity, credentials, tokens and OpenClawNode.prefs are installation
 * state and deliberately absent. Since 0.9.22 the installers generate the
 * node scripts and the uninstaller for the chosen drawer (OpenClawStart
 * SETUP); they name that drawer, so they are not package payload either. */
static const oc_update_entry oc_update_entries[] = {
    { "AmiCrab", OC_UPDATE_KIND_PROGRAM },
    { "AmiCrab.info", OC_UPDATE_KIND_DATA },
    { "OpenClawNode", OC_UPDATE_KIND_PROGRAM },
    { "OpenClawStart", OC_UPDATE_KIND_PROGRAM },
    { "README.txt", OC_UPDATE_KIND_DATA }
};

int oc_update_file_kind(const char *name)
{
    size_t i;
    if (name == NULL) return -1;
    for (i = 0U; i < sizeof(oc_update_entries) / sizeof(oc_update_entries[0]); i++)
        if (strcmp(oc_update_entries[i].name, name) == 0) return (int)oc_update_entries[i].kind;
    return -1;
}

static void oc_update_say(char *detail, size_t capacity, const char *first, const char *second,
    const char *third, int code)
{
    oc_buffer buffer;
    if (detail == NULL || capacity == 0U) return;
    oc_buffer_init(&buffer, detail, capacity);
    oc_buffer_append_text(&buffer, first);
    if (second != NULL) oc_buffer_append_text(&buffer, second);
    if (third != NULL) oc_buffer_append_text(&buffer, third);
    if (code != 0) {
        oc_buffer_append_text(&buffer, " (IoErr ");
        oc_buffer_append_ulong(&buffer, (unsigned long)(code < 0 ? -code : code));
        oc_buffer_append_char(&buffer, ')');
    }
    if (!oc_buffer_finish(&buffer)) {
        /* Keep the useful prefix of a long diagnostic. */
        detail[capacity - 1U] = '\0';
    }
}

static int oc_update_hex_ok(const char *hex)
{
    size_t i;
    for (i = 0U; i < 64U; i++) {
        char c;
        c = hex[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return hex[64] == '\0';
}

oc_update_result oc_update_validate(const oc_update_manifest *manifest, char *detail, size_t detail_capacity)
{
    unsigned int i;
    unsigned int j;
    if (manifest == NULL || manifest->count == 0U || manifest->count > OC_UPDATE_FILES_MAX) {
        oc_update_say(detail, detail_capacity, "manifest needs 1 to 10 files", NULL, NULL, 0);
        return OC_UPDATE_INVALID_MANIFEST;
    }
    if (manifest->version[0] == '\0') {
        oc_update_say(detail, detail_capacity, "manifest version missing", NULL, NULL, 0);
        return OC_UPDATE_INVALID_MANIFEST;
    }
    for (i = 0U; i < manifest->count; i++) {
        const oc_update_file *file;
        file = &manifest->files[i];
        if (oc_update_file_kind(file->name) < 0) {
            oc_update_say(detail, detail_capacity, "file may not be updated: ", file->name, NULL, 0);
            return OC_UPDATE_INVALID_MANIFEST;
        }
        if (!oc_update_hex_ok(file->sha256)) {
            oc_update_say(detail, detail_capacity, "sha256 must be 64 lowercase hex digits: ", file->name, NULL, 0);
            return OC_UPDATE_INVALID_MANIFEST;
        }
        if (file->size == 0UL) {
            oc_update_say(detail, detail_capacity, "size missing or 0: ", file->name, NULL, 0);
            return OC_UPDATE_INVALID_MANIFEST;
        }
        for (j = 0U; j < i; j++) {
            if (strcmp(manifest->files[j].name, file->name) == 0) {
                oc_update_say(detail, detail_capacity, "file listed twice: ", file->name, NULL, 0);
                return OC_UPDATE_INVALID_MANIFEST;
            }
        }
    }
    return OC_UPDATE_OK;
}

int oc_update_join(char *out, size_t capacity, const char *dir, const char *name, const char *suffix)
{
    oc_buffer buffer;
    size_t length;
    if (out == NULL || dir == NULL || name == NULL || dir[0] == '\0') return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, dir);
    length = strlen(dir);
    if (dir[length - 1U] != ':' && dir[length - 1U] != '/') oc_buffer_append_char(&buffer, '/');
    oc_buffer_append_text(&buffer, name);
    if (suffix != NULL) oc_buffer_append_text(&buffer, suffix);
    return oc_buffer_finish(&buffer);
}

/* Undo the swaps of files [0, count) in reverse order. Returns the first
 * failure code (0 when everything was restored). */
static int oc_update_undo(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    const int *had_old,
    unsigned int count,
    char *failed_name,
    size_t failed_capacity)
{
    char live[OC_UPDATE_PATH_MAX];
    char other[OC_UPDATE_PATH_MAX];
    int first_error;
    unsigned int i;
    first_error = 0;
    i = count;
    while (i > 0U) {
        int code;
        const char *name;
        i--;
        name = manifest->files[i].name;
        code = 0;
        if (!oc_update_join(live, sizeof(live), dir, name, NULL) ||
            !oc_update_join(other, sizeof(other), dir, name, ".new")) code = 211;
        if (code == 0) code = ops->rename(ops->user, live, other);
        if (code == 0 && had_old[i]) {
            if (!oc_update_join(other, sizeof(other), dir, name, ".bak")) code = 211;
            else code = ops->rename(ops->user, other, live);
        }
        if (code != 0 && first_error == 0) {
            first_error = code;
            if (failed_name != NULL && failed_capacity > 0U) {
                strncpy(failed_name, name, failed_capacity - 1U);
                failed_name[failed_capacity - 1U] = '\0';
            }
        }
    }
    return first_error;
}

oc_update_result oc_update_apply(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    char *detail,
    size_t detail_capacity,
    int *error_code)
{
    char path[OC_UPDATE_PATH_MAX];
    char other[OC_UPDATE_PATH_MAX];
    char hex[OC_UPDATE_SHA256_HEX];
    char pending[OC_UPDATE_PENDING_MAX];
    char failed_name[OC_UPDATE_NAME_MAX];
    int had_old[OC_UPDATE_FILES_MAX];
    oc_buffer text;
    unsigned long size;
    unsigned int i;
    int code;
    oc_update_result rc;
    if (error_code != NULL) *error_code = 0;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (ops == NULL || dir == NULL || dir[0] == '\0') {
        oc_update_say(detail, detail_capacity, "install drawer unknown", NULL, NULL, 0);
        return OC_UPDATE_INVALID_MANIFEST;
    }
    rc = oc_update_validate(manifest, detail, detail_capacity);
    if (rc != OC_UPDATE_OK) return rc;

    /* 1. Verify every upload before anything installed changes. */
    for (i = 0U; i < manifest->count; i++) {
        const oc_update_file *file;
        file = &manifest->files[i];
        if (!oc_update_join(path, sizeof(path), dir, file->name, ".new")) {
            oc_update_say(detail, detail_capacity, "path too long: ", file->name, NULL, 0);
            return OC_UPDATE_INVALID_MANIFEST;
        }
        size = 0UL;
        hex[0] = '\0';
        code = ops->hash(ops->user, path, hex, &size);
        if (code != 0) {
            if (error_code != NULL) *error_code = code;
            oc_update_say(detail, detail_capacity, "verify failed: cannot read ", path, NULL, code);
            return OC_UPDATE_VERIFY_FAILED;
        }
        if (size != file->size || strcmp(hex, file->sha256) != 0) {
            oc_update_say(detail, detail_capacity, "verify failed: size or SHA-256 differs: ", path,
                size != file->size ? " (size)" : " (sha256)", 0);
            return OC_UPDATE_VERIFY_FAILED;
        }
    }

    /* 2. Clear old backups and record what the swap will do. */
    oc_buffer_init(&text, pending, sizeof(pending));
    oc_buffer_append_text(&text, manifest->version);
    oc_buffer_append_char(&text, '\n');
    for (i = 0U; i < manifest->count; i++) {
        const char *name;
        name = manifest->files[i].name;
        if (!oc_update_join(path, sizeof(path), dir, name, NULL) ||
            !oc_update_join(other, sizeof(other), dir, name, ".bak")) {
            oc_update_say(detail, detail_capacity, "path too long: ", name, NULL, 0);
            return OC_UPDATE_INVALID_MANIFEST;
        }
        if (ops->exists(ops->user, other)) {
            code = ops->remove(ops->user, other);
            if (code != 0) {
                if (error_code != NULL) *error_code = code;
                oc_update_say(detail, detail_capacity, "cannot remove old backup ", other, NULL, code);
                return OC_UPDATE_PREPARE_FAILED;
            }
        }
        had_old[i] = ops->exists(ops->user, path) ? 1 : 0;
        oc_buffer_append_text(&text, had_old[i] ? "R " : "N ");
        oc_buffer_append_text(&text, name);
        oc_buffer_append_char(&text, '\n');
    }
    if (!oc_buffer_finish(&text) ||
        !oc_update_join(path, sizeof(path), dir, OC_UPDATE_PENDING_NAME, NULL)) {
        oc_update_say(detail, detail_capacity, "pending record too long", NULL, NULL, 0);
        return OC_UPDATE_PREPARE_FAILED;
    }
    code = ops->write_text(ops->user, path, pending, text.length);
    if (code != 0) {
        if (error_code != NULL) *error_code = code;
        oc_update_say(detail, detail_capacity, "cannot write ", path, NULL, code);
        return OC_UPDATE_PREPARE_FAILED;
    }

    /* 3. Swap file by file; undo everything on the first failure. */
    for (i = 0U; i < manifest->count; i++) {
        const char *name;
        int undo;
        name = manifest->files[i].name;
        (void)oc_update_join(path, sizeof(path), dir, name, NULL);
        code = 0;
        if (had_old[i]) {
            (void)oc_update_join(other, sizeof(other), dir, name, ".bak");
            code = ops->rename(ops->user, path, other);
            if (code != 0) {
                undo = oc_update_undo(ops, dir, manifest, had_old, i, failed_name, sizeof(failed_name));
                goto swap_failed;
            }
        }
        (void)oc_update_join(other, sizeof(other), dir, name, ".new");
        code = ops->rename(ops->user, other, path);
        if (code != 0) {
            char backup[OC_UPDATE_PATH_MAX];
            undo = 0;
            if (had_old[i]) {
                (void)oc_update_join(backup, sizeof(backup), dir, name, ".bak");
                undo = ops->rename(ops->user, backup, path);
                if (undo != 0) {
                    strncpy(failed_name, name, sizeof(failed_name) - 1U);
                    failed_name[sizeof(failed_name) - 1U] = '\0';
                }
            }
            if (undo == 0) undo = oc_update_undo(ops, dir, manifest, had_old, i, failed_name, sizeof(failed_name));
            else (void)oc_update_undo(ops, dir, manifest, had_old, i, NULL, 0U);
            goto swap_failed;
        }
        continue;
swap_failed:
        if (error_code != NULL) *error_code = code;
        if (undo == 0) {
            (void)oc_update_join(path, sizeof(path), dir, OC_UPDATE_PENDING_NAME, NULL);
            (void)ops->remove(ops->user, path);
            oc_update_say(detail, detail_capacity, "swap failed at ", name,
                "; previous version restored", code);
            return OC_UPDATE_ROLLED_BACK;
        }
        oc_update_say(detail, detail_capacity, "swap failed at ", name,
            "; ROLLBACK FAILED, see OpenClawUpdate.pending and *.bak", code);
        return OC_UPDATE_ROLLBACK_FAILED;
    }

    /* 4. Protection bits; a failure here does not undo a complete swap. */
    for (i = 0U; i < manifest->count; i++) {
        (void)oc_update_join(path, sizeof(path), dir, manifest->files[i].name, NULL);
        (void)ops->protect(ops->user, path, (oc_update_kind)oc_update_file_kind(manifest->files[i].name));
    }
    {
        oc_buffer summary;
        if (detail != NULL && detail_capacity > 0U) {
            oc_buffer_init(&summary, detail, detail_capacity);
            oc_buffer_append_text(&summary, "installed ");
            oc_buffer_append_text(&summary, manifest->version);
            oc_buffer_append_text(&summary, ": ");
            oc_buffer_append_ulong(&summary, (unsigned long)manifest->count);
            oc_buffer_append_text(&summary, " file(s) replaced, backups *.bak");
            if (!oc_buffer_finish(&summary)) detail[detail_capacity - 1U] = '\0';
        }
    }
    return OC_UPDATE_OK;
}

oc_update_result oc_update_rollback_pending(
    const oc_update_ops *ops,
    const char *dir,
    unsigned int *restored,
    char *detail,
    size_t detail_capacity)
{
    char pending_path[OC_UPDATE_PATH_MAX];
    char text[OC_UPDATE_PENDING_MAX];
    char live[OC_UPDATE_PATH_MAX];
    char backup[OC_UPDATE_PATH_MAX];
    size_t length;
    size_t start;
    size_t end;
    int first_error;
    int line;
    if (restored != NULL) *restored = 0U;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (ops == NULL || dir == NULL ||
        !oc_update_join(pending_path, sizeof(pending_path), dir, OC_UPDATE_PENDING_NAME, NULL))
        return OC_UPDATE_ROLLBACK_FAILED;
    if (!ops->exists(ops->user, pending_path)) return OC_UPDATE_OK;
    length = 0U;
    if (ops->read_text(ops->user, pending_path, text, sizeof(text) - 1U, &length) != 0) {
        oc_update_say(detail, detail_capacity, "cannot read ", pending_path, NULL, 0);
        return OC_UPDATE_ROLLBACK_FAILED;
    }
    text[length] = '\0';
    first_error = 0;
    line = 0;
    for (start = 0U; start < length; start = end + 1U) {
        char name[OC_UPDATE_NAME_MAX];
        size_t name_length;
        int code;
        end = start;
        while (end < length && text[end] != '\n') end++;
        line++;
        if (line == 1) continue; /* version */
        if (end - start < 3U || text[start + 1U] != ' ') continue;
        name_length = end - start - 2U;
        if (name_length >= sizeof(name)) continue;
        memcpy(name, text + start + 2U, name_length);
        name[name_length] = '\0';
        if (oc_update_file_kind(name) < 0) continue; /* never touch anything else */
        if (!oc_update_join(live, sizeof(live), dir, name, NULL) ||
            !oc_update_join(backup, sizeof(backup), dir, name, ".bak")) continue;
        code = 0;
        if (text[start] == 'R') {
            /* No backup but a live file: this one was already put back. */
            if (!ops->exists(ops->user, backup)) {
                if (!ops->exists(ops->user, live)) code = 205;
                else continue;
            } else {
                if (ops->exists(ops->user, live)) code = ops->remove(ops->user, live);
                if (code == 0) code = ops->rename(ops->user, backup, live);
            }
        } else if (text[start] == 'N') {
            if (ops->exists(ops->user, live)) code = ops->remove(ops->user, live);
        } else continue;
        if (code != 0) {
            if (first_error == 0) {
                first_error = code;
                oc_update_say(detail, detail_capacity, "rollback failed at ", name, NULL, code);
            }
        } else if (restored != NULL) (*restored)++;
    }
    if (first_error != 0) return OC_UPDATE_ROLLBACK_FAILED;
    (void)ops->remove(ops->user, pending_path);
    oc_update_say(detail, detail_capacity, "previous version restored", NULL, NULL, 0);
    return OC_UPDATE_OK;
}
