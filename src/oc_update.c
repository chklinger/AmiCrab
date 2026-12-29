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

/* The online update's files (0.9.38): the installed package minus the
 * Workbench icon (the user's position and tool types stay) and minus the
 * installers. */
static const oc_update_entry oc_update_online_entries[] = {
    { "AmiCrab", OC_UPDATE_KIND_PROGRAM },
    { "OpenClawNode", OC_UPDATE_KIND_PROGRAM },
    { "OpenClawStart", OC_UPDATE_KIND_PROGRAM },
    { "README.txt", OC_UPDATE_KIND_DATA },
    { "AmiCrab.guide", OC_UPDATE_KIND_DATA },
    { "Help/deutsch/AmiCrab.guide", OC_UPDATE_KIND_DATA },
    { "Catalogs/deutsch/OpenClaw.catalog", OC_UPDATE_KIND_DATA },
    { "LICENSE", OC_UPDATE_KIND_DATA },
    { "THIRD-PARTY-NOTICES.txt", OC_UPDATE_KIND_DATA }
};

int oc_update_scope_kind(int scope, const char *name)
{
    size_t i;
    if (scope == OC_UPDATE_SCOPE_NODE) return oc_update_file_kind(name);
    if (scope != OC_UPDATE_SCOPE_ONLINE || name == NULL) return -1;
    for (i = 0U; i < sizeof(oc_update_online_entries) / sizeof(oc_update_online_entries[0]); i++)
        if (strcmp(oc_update_online_entries[i].name, name) == 0) return (int)oc_update_online_entries[i].kind;
    return -1;
}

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
        if (oc_update_scope_kind(manifest->scope, file->name) < 0) {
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

/* (#97) Text that "..." carries unchanged through the Shell, ReadArgs and
 * the C startup: no quote, no '*' escape, no control byte. */
static int oc_update_quotable(const char *text, int allow_star)
{
    const unsigned char *p;
    for (p = (const unsigned char *)text; *p != '\0'; p++) {
        if (*p == '"' || *p < 0x20U || *p == 0x7FU) return 0;
        if (*p == '*' && !allow_star) return 0;
    }
    return 1;
}

int oc_update_node_arguments(int argc, const char *const *argv, char *out, size_t capacity)
{
    oc_buffer buffer;
    int i;
    if (out == NULL || capacity == 0U) return 0;
    out[0] = '\0';
    if (argc < 1 || argv == NULL) return 0;
    oc_buffer_init(&buffer, out, capacity);
    for (i = 1; i < argc; i++) {
        if (argv[i] == NULL || !oc_update_quotable(argv[i], 0)) {
            out[0] = '\0';
            return 0;
        }
        if (i > 1) oc_buffer_append_char(&buffer, ' ');
        oc_buffer_append_char(&buffer, '"');
        oc_buffer_append_text(&buffer, argv[i]);
        oc_buffer_append_char(&buffer, '"');
    }
    if (!oc_buffer_finish(&buffer)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

int oc_update_node_restart_command(const char *dir, unsigned long confirm_seconds, const char *arguments,
    char *out, size_t capacity)
{
    char path[OC_UPDATE_PATH_MAX];
    oc_buffer buffer;
    if (out == NULL || capacity == 0U) return 0;
    out[0] = '\0';
    /* The drawer comes from NameFromLock; a '*' there is carried as
     * before (the restart line has always quoted it like this). */
    if (dir == NULL || dir[0] == '\0' || arguments == NULL || !oc_update_quotable(dir, 1)) return 0;
    oc_buffer_init(&buffer, out, capacity);
    if (!oc_update_join(path, sizeof(path), dir, "OpenClawStart", NULL)) return 0;
    oc_buffer_append_char(&buffer, '"');
    oc_buffer_append_text(&buffer, path);
    oc_buffer_append_text(&buffer, "\" RESTART DELAY=1 CONFIRM=");
    oc_buffer_append_ulong(&buffer, confirm_seconds);
    oc_buffer_append_text(&buffer, " UPDATEDIR=\"");
    oc_buffer_append_text(&buffer, dir);
    oc_buffer_append_text(&buffer, "\" \"");
    if (!oc_update_join(path, sizeof(path), dir, "OpenClawNode", NULL)) {
        out[0] = '\0';
        return 0;
    }
    oc_buffer_append_text(&buffer, path);
    oc_buffer_append_text(&buffer, "\" ");
    oc_buffer_append_text(&buffer, arguments);
    if (!oc_buffer_finish(&buffer)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

int oc_update_refuse_restart(const oc_update_manifest *manifest, int restart_refused, char *detail,
    size_t detail_capacity)
{
    if (manifest == NULL || !manifest->restart || !restart_refused) return 0;
    oc_update_say(detail, detail_capacity,
        "the node's start arguments are too long or not quotable for the restart; "
        "nothing was changed (start OpenClawNode with shorter arguments)", NULL, NULL, 0);
    return 1;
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
    oc_update_apply_options options;
    options.pending_name = OC_UPDATE_PENDING_NAME;
    options.blocking_name = OC_UPDATE_ONLINE_PENDING_NAME;
    options.header = NULL;
    options.mark_complete = 0;
    return oc_update_apply_ex(ops, dir, manifest, &options, detail, detail_capacity, error_code);
}

oc_update_result oc_update_apply_ex(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    const oc_update_apply_options *options,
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
    int undo;
    oc_update_result rc;
    if (error_code != NULL) *error_code = 0;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (ops == NULL || dir == NULL || dir[0] == '\0' || options == NULL || options->pending_name == NULL) {
        oc_update_say(detail, detail_capacity, "install drawer unknown", NULL, NULL, 0);
        return OC_UPDATE_INVALID_MANIFEST;
    }
    rc = oc_update_validate(manifest, detail, detail_capacity);
    if (rc != OC_UPDATE_OK) return rc;
    /* Another update is not finished (0.9.38): leave everything as it is. */
    if (options->blocking_name != NULL &&
        oc_update_join(path, sizeof(path), dir, options->blocking_name, NULL) && ops->exists(ops->user, path)) {
        oc_update_say(detail, detail_capacity, "another update is not finished: ", path, NULL, 0);
        return OC_UPDATE_PREPARE_FAILED;
    }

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
    oc_buffer_append_text(&text, options->header != NULL ? options->header : manifest->version);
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
        !oc_update_join(path, sizeof(path), dir, options->pending_name, NULL)) {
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
            (void)oc_update_join(path, sizeof(path), dir, options->pending_name, NULL);
            (void)ops->remove(ops->user, path);
            oc_update_say(detail, detail_capacity, "swap failed at ", name,
                "; previous version restored", code);
            return OC_UPDATE_ROLLED_BACK;
        }
        oc_update_say(detail, detail_capacity, "swap failed at ", name,
            options->mark_complete ? "; ROLLBACK FAILED, see AmiCrabUpdate.pending and *.bak" :
            "; ROLLBACK FAILED, see OpenClawUpdate.pending and *.bak", code);
        return OC_UPDATE_ROLLBACK_FAILED;
    }

    /* 4. The swap is complete (0.9.38): a restart may confirm it now; an
     * interrupted one (no "S") is rolled back at the next start. */
    if (options->mark_complete) {
        if (text.length + 2U < sizeof(pending)) {
            pending[text.length] = 'S';
            pending[text.length + 1U] = '\n';
            pending[text.length + 2U] = '\0';
            (void)oc_update_join(path, sizeof(path), dir, options->pending_name, NULL);
            code = ops->write_text(ops->user, path, pending, text.length + 2U);
        } else {
            code = 211;
        }
        if (code != 0) {
            /* Without the mark the next start would undo a good swap; undo
             * it now while every backup is known to exist. */
            undo = oc_update_undo(ops, dir, manifest, had_old, manifest->count, failed_name, sizeof(failed_name));
            if (error_code != NULL) *error_code = code;
            if (undo == 0) {
                (void)ops->remove(ops->user, path);
                oc_update_say(detail, detail_capacity, "cannot mark the update complete", 
                    "; previous version restored", NULL, code);
                return OC_UPDATE_ROLLED_BACK;
            }
            oc_update_say(detail, detail_capacity, "cannot mark the update complete",
                "; ROLLBACK FAILED, see AmiCrabUpdate.pending and *.bak", NULL, code);
            return OC_UPDATE_ROLLBACK_FAILED;
        }
    }

    /* 5. Protection bits; a failure here does not undo a complete swap. */
    for (i = 0U; i < manifest->count; i++) {
        (void)oc_update_join(path, sizeof(path), dir, manifest->files[i].name, NULL);
        (void)ops->protect(ops->user, path, (oc_update_kind)oc_update_scope_kind(manifest->scope, manifest->files[i].name));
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
    return oc_update_rollback_named(ops, dir, OC_UPDATE_PENDING_NAME, OC_UPDATE_SCOPE_NODE, restored,
        detail, detail_capacity);
}

oc_update_result oc_update_rollback_named(
    const oc_update_ops *ops,
    const char *dir,
    const char *pending_name,
    int scope,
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
    if (ops == NULL || dir == NULL || pending_name == NULL ||
        !oc_update_join(pending_path, sizeof(pending_path), dir, pending_name, NULL))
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
        if (oc_update_scope_kind(scope, name) < 0) continue; /* never touch anything else */
        if (!oc_update_join(live, sizeof(live), dir, name, NULL) ||
            !oc_update_join(backup, sizeof(backup), dir, name, ".bak")) continue;
        code = 0;
        if (text[start] == 'R') {
            /* No backup but a live file: this one was already put back. */
            if (!ops->exists(ops->user, backup)) {
                if (!ops->exists(ops->user, live)) code = 205;
                else {
                    /* Not swapped yet (0.9.38: drop its upload) or already back. */
                    if (scope == OC_UPDATE_SCOPE_ONLINE &&
                        oc_update_join(backup, sizeof(backup), dir, name, ".new") && ops->exists(ops->user, backup))
                        (void)ops->remove(ops->user, backup);
                    continue;
                }
            } else {
                if (ops->exists(ops->user, live)) code = ops->remove(ops->user, live);
                if (code == 0) code = ops->rename(ops->user, backup, live);
            }
        } else if (text[start] == 'N') {
            if (ops->exists(ops->user, live)) code = ops->remove(ops->user, live);
        } else continue;
        /* An upload that was never swapped in (0.9.38). */
        if (code == 0 && scope == OC_UPDATE_SCOPE_ONLINE && oc_update_join(backup, sizeof(backup), dir, name, ".new") && ops->exists(ops->user, backup))
            (void)ops->remove(ops->user, backup);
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

/* --- single-file replacement and the watchdog's start (1.0.20) ------------ */

int oc_update_recover_file(const oc_update_ops *ops, const char *target, const char *backup)
{
    if (ops == NULL || target == NULL || backup == NULL) return 0;
    if (ops->exists(ops->user, target) || !ops->exists(ops->user, backup)) return 0;
    return ops->rename(ops->user, backup, target) == 0;
}

int oc_update_replace_file(const oc_update_ops *ops, const char *target, const char *temporary,
    const char *backup)
{
    int had_target;
    int error;
    if (ops == NULL || target == NULL || temporary == NULL || backup == NULL) return -1;
    had_target = ops->exists(ops->user, target);
    if (had_target) {
        /* A stale backup would make the rename below fail (AmigaDOS
         * renames never overwrite); the target stays in place then. */
        if (ops->exists(ops->user, backup)) (void)ops->remove(ops->user, backup);
        error = ops->rename(ops->user, target, backup);
        if (error != 0) {
            (void)ops->remove(ops->user, temporary);
            return error;
        }
    }
    error = ops->rename(ops->user, temporary, target);
    if (error != 0 && had_target && ops->exists(ops->user, target) && !ops->exists(ops->user, backup) &&
        ops->exists(ops->user, temporary)) {
        /* review3 #6: a reader in another process (the node's settled
         * recovery) took our moved-aside original for a crash and put it
         * back between our two renames. It is that same original: move
         * it aside again and retry once, so this newer save still wins
         * and nothing is lost either way. */
        error = ops->rename(ops->user, target, backup);
        if (error == 0) error = ops->rename(ops->user, temporary, target);
    }
    if (error != 0) {
        /* The original comes back; if even that fails it stays as the
         * backup, which oc_update_recover_file (and the node's own prefs
         * reader) puts back before the next read. */
        if (had_target) (void)ops->rename(ops->user, backup, target);
        if (ops->exists(ops->user, temporary)) (void)ops->remove(ops->user, temporary);
        return error;
    }
    if (had_target) (void)ops->remove(ops->user, backup);
    return 0;
}

int oc_update_recover_file_settled(const oc_update_ops *ops, const char *target, const char *backup,
    void (*settle)(void *user), void *settle_user)
{
    if (ops == NULL || target == NULL || backup == NULL) return 0;
    if (ops->exists(ops->user, target) || !ops->exists(ops->user, backup)) return 0;
    if (settle != NULL) settle(settle_user);
    return oc_update_recover_file(ops, target, backup);
}

int oc_update_replace_user_file(const oc_update_ops *ops, const oc_update_bits_ops *bits,
    const char *target, const char *temporary, const char *backup, int *had_target)
{
    unsigned long old_bits;
    int had;
    int error;
    if (had_target != NULL) *had_target = 0;
    if (ops == NULL || bits == NULL || bits->get == NULL || bits->set == NULL || target == NULL ||
        temporary == NULL || backup == NULL)
        return -1;
    old_bits = 0UL;
    had = ops->exists(ops->user, target);
    if (had) {
        /* review4 #10: the user's protection is honoured, never cleared
         * on the way: a file that denies write or delete stays as it is. */
        error = bits->get(bits->user, target, &old_bits);
        if (error == 0 && (old_bits & OC_UPDATE_BIT_DENY_WRITE) != 0UL) error = OC_UPDATE_ERROR_WRITE_PROTECTED;
        if (error == 0 && (old_bits & OC_UPDATE_BIT_DENY_DELETE) != 0UL) error = OC_UPDATE_ERROR_DELETE_PROTECTED;
        if (error != 0) {
            (void)ops->remove(ops->user, temporary);
            return error;
        }
    }
    if (had_target != NULL) *had_target = had;
    error = oc_update_replace_file(ops, target, temporary, backup);
    if (error != 0) return error;
    /* The new file carries the old one's bits (a rename keeps the bits of
     * the file renamed, i.e. the temporary's defaults). */
    if (had) return bits->set(bits->user, target, old_bits & ~OC_UPDATE_BIT_ARCHIVE);
    return 0;
}

/*
 * review4 #10 (round 3): the prefs transactions see the file system
 * through these: exists is the strict probe with "cannot be told" counted
 * as present, so no step creates, recovers over or removes a file on a
 * guess (a rename onto it or from it fails instead).
 */
typedef struct strict_user {
    const oc_update_ops *base;
} strict_user;

static int strict_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->hash(b->user, path, hex, size);
}

static int strict_exists(void *user, const char *path)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->probe(b->user, path) != 0;
}

static int strict_rename(void *user, const char *from_path, const char *to_path)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->rename(b->user, from_path, to_path);
}

static int strict_remove(void *user, const char *path)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->remove(b->user, path);
}

static int strict_protect(void *user, const char *path, oc_update_kind kind)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->protect(b->user, path, kind);
}

static int strict_write(void *user, const char *path, const char *text, size_t length)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->write_text(b->user, path, text, length);
}

static int strict_read(void *user, const char *path, char *out, size_t cap, size_t *length)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->read_text(b->user, path, out, cap, length);
}

static int strict_probe(void *user, const char *path)
{
    const oc_update_ops *b = ((strict_user *)user)->base;
    return b->probe(b->user, path);
}

static void strict_ops(oc_update_ops *out, strict_user *user, const oc_update_ops *base)
{
    user->base = base;
    out->user = user;
    out->hash = strict_hash;
    out->exists = strict_exists;
    out->rename = strict_rename;
    out->remove = strict_remove;
    out->protect = strict_protect;
    out->write_text = strict_write;
    out->read_text = strict_read;
    out->probe = strict_probe;
}

#define READ_UNCERTAIN (-3)
#define READ_RECOVER_FAILED (-1)
#define READ_FAILED (-2)

/* Under the lock, through strict ops: recovery, then the read. 1 read, 0
 * none (target and backup certainly absent), READ_*. */
static int locked_read(const oc_update_ops *ops, const oc_update_lock_ops *lock, const char *target,
    const char *backup, char *buffer, size_t capacity, size_t *length, int *error)
{
    size_t got;
    int code;
    int there;
    int saved;
    *length = 0U;
    buffer[0] = '\0';
    there = ops->probe(ops->user, target);
    saved = ops->probe(ops->user, backup);
    /* A target or backup that cannot be told: never "no file" (a fresh
     * one would drop every other line) and never a recovery on a guess. */
    if (there < 0 || saved < 0) return READ_UNCERTAIN;
    if (there == 0 && saved == 1) {
        (void)oc_update_recover_file_settled(ops, target, backup, lock->settle, lock->user);
        there = ops->probe(ops->user, target);
        if (there < 0) return READ_UNCERTAIN;
        /* review4 #10: a backup that cannot be put back is not "no file". */
        if (there == 0) {
            if (error != NULL) *error = -1;
            return READ_RECOVER_FAILED;
        }
    }
    if (there == 0) return 0;
    got = 0U;
    code = ops->read_text(ops->user, target, buffer, capacity - 1U, &got);
    if (code != 0 || got >= capacity - 1U) {
        if (error != NULL) *error = code != 0 ? code : OC_UPDATE_EDIT_READ_FAILED;
        return READ_FAILED;
    }
    buffer[got] = '\0';
    *length = got;
    return 1;
}

int oc_update_read_file(const oc_update_ops *ops, const oc_update_lock_ops *lock, const char *target,
    const char *backup, char *buffer, size_t capacity, size_t *length)
{
    oc_update_ops strict;
    strict_user user;
    int read;
    if (length != NULL) *length = 0U;
    if (ops == NULL || ops->probe == NULL || lock == NULL || lock->obtain == NULL || lock->release == NULL ||
        target == NULL || backup == NULL || buffer == NULL || capacity < 2U || length == NULL)
        return -1;
    buffer[0] = '\0';
    strict_ops(&strict, &user, ops);
    if (!lock->obtain(lock->user)) return -1;
    read = locked_read(&strict, lock, target, backup, buffer, capacity, length, NULL);
    lock->release(lock->user);
    return read < 0 ? -1 : read;
}

oc_update_edit_result oc_update_edit_file(const oc_update_ops *ops, const oc_update_bits_ops *bits,
    const oc_update_lock_ops *lock, const char *target, const char *temporary, const char *backup,
    char *old_buffer, size_t old_capacity, char *new_buffer, size_t new_capacity, oc_update_edit_fn edit,
    void *user, int *error)
{
    oc_update_edit_result result;
    size_t old_length;
    size_t new_length;
    oc_update_ops strict;
    strict_user strict_base;
    int read;
    int code;
    if (error != NULL) *error = 0;
    if (ops != NULL && ops->probe == NULL) return OC_UPDATE_EDIT_UNCERTAIN;
    if (ops == NULL || bits == NULL || lock == NULL || lock->obtain == NULL || lock->release == NULL ||
        target == NULL || temporary == NULL || backup == NULL || old_buffer == NULL || old_capacity < 2U ||
        new_buffer == NULL || new_capacity == 0U || edit == NULL)
        return OC_UPDATE_EDIT_WRITE_FAILED;
    strict_ops(&strict, &strict_base, ops);
    ops = &strict;
    if (!lock->obtain(lock->user)) return OC_UPDATE_EDIT_BUSY;
    code = 0;
    read = locked_read(ops, lock, target, backup, old_buffer, old_capacity, &old_length, &code);
    if (read == READ_UNCERTAIN) {
        result = OC_UPDATE_EDIT_UNCERTAIN;
    } else if (read == READ_RECOVER_FAILED) {
        result = OC_UPDATE_EDIT_RECOVER_FAILED;
    } else if (read < 0) {
        result = OC_UPDATE_EDIT_READ_FAILED;
    } else if (!edit(user, old_buffer, old_length, read == 1, new_buffer, new_capacity, &new_length) ||
               new_length > new_capacity) {
        result = OC_UPDATE_EDIT_EDIT_FAILED;
    } else if (read == 1 && new_length == old_length && memcmp(new_buffer, old_buffer, new_length) == 0) {
        result = OC_UPDATE_EDIT_OK;
    } else {
        code = ops->write_text(ops->user, temporary, new_buffer, new_length);
        if (code != 0) {
            (void)ops->remove(ops->user, temporary);
            result = OC_UPDATE_EDIT_WRITE_FAILED;
        } else {
            code = oc_update_replace_user_file(ops, bits, target, temporary, backup, NULL);
            result = code == 0 ? OC_UPDATE_EDIT_OK
                : code == OC_UPDATE_ERROR_WRITE_PROTECTED || code == OC_UPDATE_ERROR_DELETE_PROTECTED
                    ? OC_UPDATE_EDIT_PROTECTED : OC_UPDATE_EDIT_WRITE_FAILED;
        }
    }
    lock->release(lock->user);
    if (error != NULL) *error = code;
    return result;
}

int oc_update_command_names(const char *command, size_t length, const char *program)
{
    size_t start;
    size_t i;
    size_t program_length;
    if (command == NULL || program == NULL) return 0;
    start = 0U;
    for (i = 0U; i < length; i++)
        if (command[i] == ':' || command[i] == '/') start = i + 1U;
    program_length = strlen(program);
    if (program_length == 0U || length - start != program_length) return 0;
    for (i = 0U; i < program_length; i++) {
        char a;
        char b;
        a = command[start + i];
        b = program[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

enum {
    WATCH_FREE = 0,     /* waiting until no AmiCrab runs, then launch */
    WATCH_CONFIRM = 1,  /* the new one was started: wait for the record to go */
    WATCH_ROLLBACK = 2, /* undo once no AmiCrab runs */
    WATCH_PLAIN = 3,    /* start AmiCrab unwatched unless one runs */
    WATCH_DONE = 4
};

unsigned long oc_update_watch_confirm_seconds(int given, long value)
{
    if (!given) return OC_UPDATE_WATCH_CONFIRM_DEFAULT;
    if (value < (long)OC_UPDATE_WATCH_CONFIRM_MIN) return OC_UPDATE_WATCH_CONFIRM_MIN;
    if ((unsigned long)value > OC_UPDATE_WATCH_CONFIRM_MAX) return OC_UPDATE_WATCH_CONFIRM_MAX;
    return (unsigned long)value;
}

void oc_update_watch_init(oc_update_watch *watch, unsigned long exit_steps, unsigned long confirm_steps)
{
    memset(watch, 0, sizeof(*watch));
    watch->phase = WATCH_FREE;
    watch->exit_steps = exit_steps > OC_UPDATE_WATCH_STEPS_MAX ? OC_UPDATE_WATCH_STEPS_MAX : exit_steps;
    watch->confirm_steps = confirm_steps > OC_UPDATE_WATCH_STEPS_MAX ? OC_UPDATE_WATCH_STEPS_MAX : confirm_steps;
}

static oc_update_watch_do watch_finish(oc_update_watch *watch, int outcome)
{
    watch->outcome = outcome;
    watch->phase = WATCH_DONE;
    return OC_UPDATE_WATCH_DO_FINISH;
}

oc_update_watch_do oc_update_watch_next(oc_update_watch *watch, const oc_update_watch_seen *seen)
{
    int busy;
    int own;
    if (watch == NULL || seen == NULL) return OC_UPDATE_WATCH_DO_FINISH;
    busy = seen->restart_port || seen->chat_running || seen->own_running;
    /* review4 #8: CTRL-C only to the one launched here, while certain. */
    own = watch->launched && !watch->own_lost && seen->own_running;
    switch (watch->phase) {
    case WATCH_FREE:
        if (seen->record != OC_UPDATE_WATCH_RECORD_COMPLETE) {
            /* Nothing (left) to watch. The swapping AmiCrab still ends
             * first (port and then process), so the restart is not lost. */
            if (busy && watch->waited < watch->exit_steps) {
                watch->waited++;
                return OC_UPDATE_WATCH_DO_WAIT;
            }
            watch->outcome = watch->seen_complete && seen->record == OC_UPDATE_WATCH_RECORD_NONE
                ? OC_UPDATE_WATCH_CONFIRMED : OC_UPDATE_WATCH_NOTHING;
            /* One that runs (e.g. a confirmed new one) is not doubled. */
            if (busy) return watch_finish(watch, watch->outcome);
            watch->phase = WATCH_PLAIN;
            return OC_UPDATE_WATCH_DO_START_PLAIN;
        }
        watch->seen_complete = 1;
        if (busy || watch->hold) {
            watch->hold = 0;
            /* The swapping one ending, then any other one: its own start
             * confirms a good update, so give it the confirm window too. */
            if (watch->waited < watch->exit_steps + watch->confirm_steps) {
                watch->waited++;
                return OC_UPDATE_WATCH_DO_WAIT;
            }
            /* review4 #8: not started by the watchdog (the old one ending
             * slowly, or one the user started): never signalled. Nothing
             * is launched or swapped under it; the next AmiCrab start
             * decides (it confirms, or the previous version undoes). */
            watch->cause = seen->chat_running || seen->own_running ? OC_UPDATE_WATCH_CAUSE_OTHER_RUNS
                : OC_UPDATE_WATCH_CAUSE_OLD_STAYS;
            watch->other_stayed = 1;
            return watch_finish(watch, OC_UPDATE_WATCH_STUCK);
        }
        return OC_UPDATE_WATCH_DO_LAUNCH;
    case WATCH_CONFIRM:
        if (seen->record == OC_UPDATE_WATCH_RECORD_NONE) return watch_finish(watch, OC_UPDATE_WATCH_CONFIRMED);
        /* Another AmiCrab running meanwhile may confirm too: same window. */
        if (busy && watch->waited < watch->confirm_steps) {
            watch->waited++;
            return OC_UPDATE_WATCH_DO_WAIT;
        }
        /* Ended without confirming, or the window passed. Only the one
         * launched here, still certainly running, "did not confirm". */
        watch->started_unconfirmed = 1;
        watch->cause = own ? OC_UPDATE_WATCH_CAUSE_NO_CONFIRM : OC_UPDATE_WATCH_CAUSE_ENDED;
        watch->phase = WATCH_ROLLBACK;
        watch->waited = 0UL;
        /* fall through */
    case WATCH_ROLLBACK:
        /* Confirmed at the last moment (e.g. while it was being stopped). */
        if (seen->record == OC_UPDATE_WATCH_RECORD_NONE) return watch_finish(watch, OC_UPDATE_WATCH_CONFIRMED);
        /* Proven exit: nothing runs, the files may be put back. */
        if (!busy) return OC_UPDATE_WATCH_DO_ROLLBACK;
        /* Never swap files under a running AmiCrab. */
        if (own) {
            if (!watch->stop_tried) return OC_UPDATE_WATCH_DO_STOP;
            /* CTRL-C went out and the stop's wait ended with it running. */
            watch->stop_ignored = 1;
            return watch_finish(watch, OC_UPDATE_WATCH_STUCK);
        }
        /* Another AmiCrab (never signalled), or ours no longer certain:
         * the exit window for it to end, then give up. */
        if (watch->waited < watch->exit_steps) {
            watch->waited++;
            return OC_UPDATE_WATCH_DO_WAIT;
        }
        watch->other_stayed = 1;
        return watch_finish(watch, OC_UPDATE_WATCH_STUCK);
    case WATCH_PLAIN:
        if (busy) return watch_finish(watch, watch->outcome);
        return OC_UPDATE_WATCH_DO_START_PLAIN;
    default:
        return OC_UPDATE_WATCH_DO_FINISH;
    }
}

int oc_update_watch_is_own(const oc_update_watch_identity *identity)
{
    if (identity == NULL || identity->recorded == 0UL) return 0;
    if (!identity->same_process || !identity->is_process || !identity->name_matches ||
        !identity->has_cli)
        return 0;
    if (identity->cli_module == identity->recorded) return 1;
    return identity->has_segarray && identity->seg_count >= 3UL &&
        identity->seg_entry3 == identity->recorded;
}

void oc_update_watch_report(oc_update_watch *watch, oc_update_watch_do done, int result)
{
    if (watch == NULL) return;
    switch (done) {
    case OC_UPDATE_WATCH_DO_LAUNCH:
        /* review4 #8: nothing of an earlier step carries over. */
        watch->stop_tried = 0;
        watch->stop_ignored = 0;
        if (result == OC_UPDATE_WATCH_LAUNCH_OK) {
            watch->phase = WATCH_CONFIRM;
            watch->waited = 0UL;
            watch->launched = 1;
            watch->own_lost = 0;
            watch->cause = OC_UPDATE_WATCH_CAUSE_NONE;
        } else if (result == OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING) {
            /* One appeared between the look and the launch: it gets the
             * confirm window (not a stale rest of an earlier wait), a
             * bounded number of times. */
            watch->hold = 1;
            if (watch->races < OC_UPDATE_WATCH_RACES_MAX) {
                watch->races++;
                if (watch->waited > watch->exit_steps) watch->waited = watch->exit_steps;
            }
        } else {
            watch->started_unconfirmed = 0;
            watch->cause = OC_UPDATE_WATCH_CAUSE_NOT_STARTED;
            watch->phase = WATCH_ROLLBACK;
            watch->waited = 0UL;
        }
        break;
    case OC_UPDATE_WATCH_DO_STOP:
        if (result == OC_UPDATE_WATCH_STOP_NOT_SENT) {
            /* Nothing went out: no "got CTRL-C"; never asked again. */
            watch->own_lost = 1;
        } else {
            watch->stop_tried = 1;
            if (result == OC_UPDATE_WATCH_STOP_TIMEOUT) watch->stop_ignored = 1;
        }
        /* A fresh exit window for whatever still runs after it. */
        watch->waited = 0UL;
        break;
    case OC_UPDATE_WATCH_DO_ROLLBACK:
        if (result) {
            watch->outcome = OC_UPDATE_WATCH_ROLLED_BACK;
            watch->phase = WATCH_PLAIN;
        } else {
            (void)watch_finish(watch, OC_UPDATE_WATCH_ROLLBACK_FAILED);
        }
        break;
    case OC_UPDATE_WATCH_DO_START_PLAIN:
        watch->phase = WATCH_DONE;
        break;
    default:
        break;
    }
}

/* --- the watchdog's result note (review3 #5, review4 #8) ------------------ */

#define NOTE_TAG_UNDONE "UNDONE: "
#define NOTE_TAG_UNDO_FAILED "UNDO FAILED: "
#define NOTE_TAG_NOT_UNDONE "NOT UNDONE: "
#define NOTE_RESTART ". Restart AmiCrab to finish the update"

static void note_cause(oc_buffer *buffer, const oc_update_watch *watch, unsigned long confirm_seconds)
{
    switch (watch->cause) {
    case OC_UPDATE_WATCH_CAUSE_NOT_STARTED:
        oc_buffer_append_text(buffer, "the new AmiCrab could not be started");
        break;
    case OC_UPDATE_WATCH_CAUSE_ENDED:
        oc_buffer_append_text(buffer, "the new AmiCrab ended without confirming the update");
        break;
    case OC_UPDATE_WATCH_CAUSE_NO_CONFIRM:
        oc_buffer_append_text(buffer, "the new AmiCrab did not confirm within ");
        oc_buffer_append_ulong(buffer, confirm_seconds);
        oc_buffer_append_text(buffer, " s");
        /* Only when it really went out (STOP reported it sent). */
        if (watch->stop_tried)
            oc_buffer_append_text(buffer, watch->stop_ignored ? " and ignored CTRL-C" : " and got CTRL-C");
        break;
    case OC_UPDATE_WATCH_CAUSE_OTHER_RUNS:
        oc_buffer_append_text(buffer, "another AmiCrab ran ");
        oc_buffer_append_ulong(buffer, OC_UPDATE_WATCH_EXIT_SECONDS + confirm_seconds);
        oc_buffer_append_text(buffer, " s without confirming");
        break;
    case OC_UPDATE_WATCH_CAUSE_OLD_STAYS:
        oc_buffer_append_text(buffer, "the AmiCrab that installed the update did not end within ");
        oc_buffer_append_ulong(buffer, OC_UPDATE_WATCH_EXIT_SECONDS + confirm_seconds);
        oc_buffer_append_text(buffer, " s");
        break;
    default:
        oc_buffer_append_text(buffer, "the update was not confirmed");
        break;
    }
}

size_t oc_update_watch_note(const oc_update_watch *watch, unsigned long confirm_seconds, char *out,
    size_t capacity)
{
    oc_buffer buffer;
    if (out == NULL || capacity == 0U) return 0U;
    out[0] = '\0';
    if (watch == NULL) return 0U;
    /* review4 #8: what the watchdog used (oc_update_watch_confirm_seconds);
     * also keeps every note within OC_UPDATE_WATCH_NOTE_MAX. */
    confirm_seconds = oc_update_watch_confirm_seconds(1, confirm_seconds > OC_UPDATE_WATCH_CONFIRM_MAX
        ? (long)OC_UPDATE_WATCH_CONFIRM_MAX : (long)confirm_seconds);
    oc_buffer_init(&buffer, out, capacity);
    switch (watch->outcome) {
    case OC_UPDATE_WATCH_ROLLED_BACK:
        oc_buffer_append_text(&buffer, NOTE_TAG_UNDONE);
        note_cause(&buffer, watch, confirm_seconds);
        oc_buffer_append_text(&buffer, "; the previous version is installed again");
        break;
    case OC_UPDATE_WATCH_ROLLBACK_FAILED:
        oc_buffer_append_text(&buffer, NOTE_TAG_UNDO_FAILED);
        note_cause(&buffer, watch, confirm_seconds);
        oc_buffer_append_text(&buffer, "; see AmiCrabUpdate.pending, T:AmiCrabUpdate.log");
        break;
    case OC_UPDATE_WATCH_STUCK:
        oc_buffer_append_text(&buffer, NOTE_TAG_NOT_UNDONE);
        note_cause(&buffer, watch, confirm_seconds);
        if (watch->cause == OC_UPDATE_WATCH_CAUSE_OTHER_RUNS)
            oc_buffer_append_text(&buffer, "; it was left running, the new one not started");
        else if (watch->cause == OC_UPDATE_WATCH_CAUSE_OLD_STAYS)
            oc_buffer_append_text(&buffer, "; the new one was not started");
        else if (!watch->stop_ignored || watch->other_stayed)
            /* The launched one ended (or is no longer certain); another
             * AmiCrab runs and was not signalled. */
            oc_buffer_append_text(&buffer, "; another AmiCrab runs, nothing was swapped");
        oc_buffer_append_text(&buffer, NOTE_RESTART);
        break;
    default:
        return 0U;
    }
    if (!oc_buffer_finish(&buffer) || buffer.length > OC_UPDATE_WATCH_NOTE_MAX) {
        out[0] = '\0';
        return 0U;
    }
    return buffer.length;
}

oc_update_note_kind oc_update_note_classify(const char *note)
{
    if (note == NULL || note[0] == '\0') return OC_UPDATE_NOTE_NONE;
    if (strncmp(note, NOTE_TAG_UNDONE, sizeof(NOTE_TAG_UNDONE) - 1U) == 0) return OC_UPDATE_NOTE_UNDONE;
    if (strncmp(note, NOTE_TAG_UNDO_FAILED, sizeof(NOTE_TAG_UNDO_FAILED) - 1U) == 0)
        return OC_UPDATE_NOTE_UNDO_FAILED;
    if (strncmp(note, NOTE_TAG_NOT_UNDONE, sizeof(NOTE_TAG_NOT_UNDONE) - 1U) == 0)
        return OC_UPDATE_NOTE_NOT_UNDONE;
    return OC_UPDATE_NOTE_LEGACY;
}

void oc_update_restart_gate_arm(oc_update_restart_gate *gate)
{
    gate->due = 1;
    gate->told = 0;
}

oc_update_restart_step oc_update_restart_gate_step(oc_update_restart_gate *gate, int would_lose_attachments)
{
    if (!gate->due) return OC_UPDATE_RESTART_NONE;
    if (would_lose_attachments) {
        if (gate->told) return OC_UPDATE_RESTART_HOLD;
        gate->told = 1;
        return OC_UPDATE_RESTART_HOLD_TELL;
    }
    gate->due = 0;
    gate->told = 0;
    return OC_UPDATE_RESTART_GO;
}

oc_update_menu_answer oc_update_menu_gate(int ready, int progress_open, int restart_due, int is_check)
{
    if (progress_open) return OC_UPDATE_MENU_SHOWN;
    if (!ready) return OC_UPDATE_MENU_UNAVAILABLE;
    if (is_check && restart_due) return OC_UPDATE_MENU_RESTART_WAITS;
    return OC_UPDATE_MENU_GO;
}
