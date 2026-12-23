#include <stdio.h>
#include <string.h>

#include "openclaw/oc_sha256.h"
#include "openclaw/oc_update.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* ------------------------------------------------- in-memory drawer + faults */

#define FS_FILES 32U
#define FS_DATA 1100U

typedef struct fs_file {
    int used;
    char path[OC_UPDATE_PATH_MAX];
    unsigned char data[FS_DATA];
    size_t length;
    int kind; /* protection kind set by protect(), -1 = untouched */
} fs_file;

typedef struct fake_fs {
    fs_file files[FS_FILES];
    unsigned int renames;
    unsigned int fail_rename_at;   /* 1-based; 0 = never */
    unsigned int fail_rename_also; /* a second failing call (rollback) */
    int fail_remove;
    int fail_write;
    int hash_calls;
} fake_fs;

static fs_file *fs_find(fake_fs *fs, const char *path)
{
    unsigned int i;
    for (i = 0U; i < FS_FILES; i++)
        if (fs->files[i].used && strcmp(fs->files[i].path, path) == 0) return &fs->files[i];
    return NULL;
}

static void fs_put(fake_fs *fs, const char *path, const char *text)
{
    fs_file *file;
    unsigned int i;
    file = fs_find(fs, path);
    for (i = 0U; file == NULL && i < FS_FILES; i++)
        if (!fs->files[i].used) file = &fs->files[i];
    if (file == NULL) return;
    file->used = 1;
    strcpy(file->path, path);
    file->length = strlen(text);
    memcpy(file->data, text, file->length);
    file->kind = -1;
}

static const char *fs_text(fake_fs *fs, const char *path)
{
    static char text[FS_DATA + 1U];
    fs_file *file;
    file = fs_find(fs, path);
    if (file == NULL) return "<none>";
    memcpy(text, file->data, file->length);
    text[file->length] = '\0';
    return text;
}

static void hex_of(const unsigned char *data, size_t length, char hex[OC_UPDATE_SHA256_HEX])
{
    static const char digits[] = "0123456789abcdef";
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    oc_sha256_digest(data, length, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        hex[i * 2U] = digits[digest[i] >> 4];
        hex[i * 2U + 1U] = digits[digest[i] & 15U];
    }
    hex[64] = '\0';
}

static int op_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    fs->hash_calls++;
    file = fs_find(fs, path);
    if (file == NULL) return 205;
    hex_of(file->data, file->length, hex);
    *size = (unsigned long)file->length;
    return 0;
}

static int op_exists(void *user, const char *path)
{
    return fs_find((fake_fs *)user, path) != NULL;
}

static int op_rename(void *user, const char *from_path, const char *to_path)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    fs->renames++;
    if (fs->renames == fs->fail_rename_at || fs->renames == fs->fail_rename_also) return 223;
    file = fs_find(fs, from_path);
    if (file == NULL) return 205;
    if (fs_find(fs, to_path) != NULL) return 203;
    strcpy(file->path, to_path);
    return 0;
}

static int op_remove(void *user, const char *path)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    if (fs->fail_remove) return 222;
    file = fs_find(fs, path);
    if (file == NULL) return 205;
    file->used = 0;
    return 0;
}

static int op_protect(void *user, const char *path, oc_update_kind kind)
{
    fs_file *file;
    file = fs_find((fake_fs *)user, path);
    if (file == NULL) return 205;
    file->kind = (int)kind;
    return 0;
}

static int op_write_text(void *user, const char *path, const char *text, size_t length)
{
    fake_fs *fs;
    char copy[FS_DATA + 1U];
    fs = (fake_fs *)user;
    if (fs->fail_write) return 221;
    if (length > FS_DATA) return 221;
    memcpy(copy, text, length);
    copy[length] = '\0';
    fs_put(fs, path, copy);
    return 0;
}

static int op_read_text(void *user, const char *path, char *out, size_t cap, size_t *length)
{
    fs_file *file;
    file = fs_find((fake_fs *)user, path);
    if (file == NULL) return 205;
    if (file->length > cap) return 120;
    memcpy(out, file->data, file->length);
    *length = file->length;
    return 0;
}

static oc_update_ops ops_for(fake_fs *fs)
{
    oc_update_ops ops;
    ops.user = fs;
    ops.hash = op_hash;
    ops.exists = op_exists;
    ops.rename = op_rename;
    ops.remove = op_remove;
    ops.protect = op_protect;
    ops.write_text = op_write_text;
    ops.read_text = op_read_text;
    return ops;
}

/* Sorted "path=content;" listing for whole-drawer comparisons. */
static void fs_state(fake_fs *fs, char *out, size_t cap)
{
    unsigned int order[FS_FILES];
    unsigned int count;
    unsigned int i;
    unsigned int j;
    count = 0U;
    for (i = 0U; i < FS_FILES; i++) if (fs->files[i].used) order[count++] = i;
    for (i = 1U; i < count; i++) {
        for (j = i; j > 0U && strcmp(fs->files[order[j - 1U]].path, fs->files[order[j]].path) > 0; j--) {
            unsigned int t;
            t = order[j];
            order[j] = order[j - 1U];
            order[j - 1U] = t;
        }
    }
    out[0] = '\0';
    for (i = 0U; i < count; i++) {
        const fs_file *file;
        file = &fs->files[order[i]];
        if (strlen(out) + strlen(file->path) + file->length + 3U >= cap) break;
        strcat(out, file->path);
        strcat(out, "=");
        strncat(out, (const char *)file->data, file->length);
        strcat(out, ";");
    }
}

/* 0.9.22: a user-chosen drawer with a space on another volume. */
#define DIR "Work:My Tools/AmiCrab"

static void installed(fake_fs *fs)
{
    memset(fs, 0, sizeof(*fs));
    fs_put(fs, DIR "/AmiCrab", "gui-0.6.13");
    fs_put(fs, DIR "/OpenClawNode", "node-0.6.13");
    fs_put(fs, DIR "/OpenClawStart", "start-0.6.13");
    fs_put(fs, DIR "/OpenClaw.identity", "IDENTITY-SECRET");
    fs_put(fs, DIR "/credentials.occr", "NODE-CREDENTIALS");
    fs_put(fs, DIR "/OpenClawChat.credentials", "CHAT-CREDENTIALS");
    fs_put(fs, DIR "/OpenClawNode.prefs", "EXEC=TRUSTED\n");
    /* uploads */
    fs_put(fs, DIR "/AmiCrab.new", "gui-0.6.14");
    fs_put(fs, DIR "/OpenClawNode.new", "node-0.6.14");
    fs_put(fs, DIR "/README.txt.new", "stop-0.6.14");
}

static void add_file(oc_update_manifest *manifest, const char *name, const char *content)
{
    oc_update_file *file;
    file = &manifest->files[manifest->count++];
    strcpy(file->name, name);
    hex_of((const unsigned char *)content, strlen(content), file->sha256);
    file->size = (unsigned long)strlen(content);
}

static void standard_manifest(oc_update_manifest *manifest)
{
    memset(manifest, 0, sizeof(*manifest));
    strcpy(manifest->version, "0.6.14");
    manifest->restart = 1;
    add_file(manifest, "AmiCrab", "gui-0.6.14");
    add_file(manifest, "OpenClawNode", "node-0.6.14");
    add_file(manifest, "README.txt", "stop-0.6.14");
}

static void test_happy_path(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_ops ops;
    char detail[256];
    int code;
    unsigned int restored;
    installed(&fs);
    fs_put(&fs, DIR "/AmiCrab.bak", "stale-backup");
    standard_manifest(&manifest);
    ops = ops_for(&fs);
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_OK && code == 0,
        "update applies");
    expect_true(strcmp(detail, "installed 0.6.14: 3 file(s) replaced, backups *.bak") == 0, "summary");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.14") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode"), "node-0.6.14") == 0 &&
        strcmp(fs_text(&fs, DIR "/README.txt"), "stop-0.6.14") == 0, "new files live");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab.bak"), "gui-0.6.13") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode.bak"), "node-0.6.13") == 0, "old files kept as .bak");
    expect_true(fs_find(&fs, DIR "/AmiCrab.new") == NULL && fs_find(&fs, DIR "/README.txt.bak") == NULL,
        "no .new left; no backup for an added file");
    expect_true(strcmp(fs_text(&fs, DIR "/OpenClawStart"), "start-0.6.13") == 0, "unlisted file untouched");
    expect_true(strcmp(fs_text(&fs, DIR "/OpenClaw.identity"), "IDENTITY-SECRET") == 0 &&
        strcmp(fs_text(&fs, DIR "/credentials.occr"), "NODE-CREDENTIALS") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawChat.credentials"), "CHAT-CREDENTIALS") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode.prefs"), "EXEC=TRUSTED\n") == 0, "identity, credentials, prefs untouched");
    expect_true(strcmp(fs_text(&fs, DIR "/" OC_UPDATE_PENDING_NAME),
        "0.6.14\nR AmiCrab\nR OpenClawNode\nN README.txt\n") == 0, "pending record");
    expect_true(fs_find(&fs, DIR "/AmiCrab")->kind == OC_UPDATE_KIND_PROGRAM &&
        fs_find(&fs, DIR "/README.txt")->kind == OC_UPDATE_KIND_DATA, "protection bits set");

    /* Watchdog rollback restores the previous version exactly. */
    expect_true(oc_update_rollback_pending(&ops, DIR, &restored, detail, sizeof(detail)) == OC_UPDATE_OK &&
        restored == 3U, "watchdog rollback");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.13") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode"), "node-0.6.13") == 0 &&
        fs_find(&fs, DIR "/README.txt") == NULL &&
        fs_find(&fs, DIR "/" OC_UPDATE_PENDING_NAME) == NULL, "rollback restores the old drawer");
    expect_true(oc_update_rollback_pending(&ops, DIR, &restored, detail, sizeof(detail)) == OC_UPDATE_OK &&
        restored == 0U, "rollback without pending record is a no-op");
}

static void test_verify_failures(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_ops ops;
    char before[4096];
    char after[4096];
    char detail[256];
    int code;
    installed(&fs);
    fs_put(&fs, DIR "/OpenClawNode.new", "node-0.6.14-CORRUPT");
    standard_manifest(&manifest);
    ops = ops_for(&fs);
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_VERIFY_FAILED,
        "corrupt upload refused");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0 && fs.renames == 0U, "corrupt upload changes nothing");
    expect_true(strstr(detail, "OpenClawNode.new") != NULL && strstr(detail, "size") != NULL, "verify detail");

    installed(&fs);
    fs_put(&fs, DIR "/OpenClawNode.new", "node-0.6.1X"); /* same size, other bytes */
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_VERIFY_FAILED &&
        strstr(detail, "sha256") != NULL, "same-size corruption caught by SHA-256");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0, "sha mismatch changes nothing");

    installed(&fs);
    fs.files[9].used = 0; /* README.txt.new missing */
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_VERIFY_FAILED &&
        code == 205, "missing upload refused with IoErr 205");
}

static void test_invalid_manifests(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_ops ops;
    char detail[256];
    int code;
    installed(&fs);
    ops = ops_for(&fs);
    standard_manifest(&manifest);
    strcpy(manifest.files[1].name, "OpenClaw.identity");
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_INVALID_MANIFEST &&
        strstr(detail, "may not be updated") != NULL, "identity is not updatable");
    standard_manifest(&manifest);
    strcpy(manifest.files[1].name, "credentials.occr");
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "credentials not updatable");
    strcpy(manifest.files[1].name, "OpenClawNode.prefs");
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "prefs not updatable");
    strcpy(manifest.files[1].name, "/AmiCrab");
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "no path parts");
    standard_manifest(&manifest);
    strcpy(manifest.files[2].name, "AmiCrab");
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST &&
        strstr(detail, "twice") != NULL, "duplicate refused");
    standard_manifest(&manifest);
    manifest.files[0].sha256[3] = 'A';
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "uppercase hex refused");
    standard_manifest(&manifest);
    manifest.files[0].size = 0UL;
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "size required");
    standard_manifest(&manifest);
    manifest.version[0] = '\0';
    expect_true(oc_update_validate(&manifest, detail, sizeof(detail)) == OC_UPDATE_INVALID_MANIFEST, "version required");
    standard_manifest(&manifest);
    expect_true(oc_update_apply(&ops, "", &manifest, detail, sizeof(detail), &code) == OC_UPDATE_INVALID_MANIFEST,
        "install drawer required");
    expect_true(oc_update_file_kind("AmiCrab") == OC_UPDATE_KIND_PROGRAM &&
        oc_update_file_kind("AmiCrab.info") == OC_UPDATE_KIND_DATA &&
        oc_update_file_kind("OpenClawNode") == OC_UPDATE_KIND_PROGRAM &&
        oc_update_file_kind("OpenClawStart") == OC_UPDATE_KIND_PROGRAM &&
        oc_update_file_kind("README.txt") == OC_UPDATE_KIND_DATA && oc_update_file_kind("x") == -1, "kinds");
    /* 0.9.22: the drawer-specific scripts are generated by the installers and
     * the retired OpenClaw chat program and icon are no package payload. */
    expect_true(oc_update_file_kind("Start-OpenClawNode") == -1 &&
        oc_update_file_kind("Stop-OpenClawNode") == -1 &&
        oc_update_file_kind("Uninstall-AmiCrab") == -1 &&
        oc_update_file_kind("OpenClaw") == -1 &&
        oc_update_file_kind("OpenClaw.info") == -1 &&
        oc_update_file_kind("AmiCrab.new") == -1, "generated and retired names");
}

/* A rename failing at any step leaves the old installation in place. */
static void test_swap_rollback_everywhere(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_ops ops;
    char before[4096];
    char after[4096];
    char detail[256];
    unsigned int k;
    int code;
    /* 2 renames for each replaced file, 1 for the added one: 5 in total. */
    for (k = 1U; k <= 5U; k++) {
        char name[64];
        installed(&fs);
        standard_manifest(&manifest);
        ops = ops_for(&fs);
        fs_state(&fs, before, sizeof(before));
        fs.fail_rename_at = k;
        strcpy(name, "rename 0 fails: rolled back");
        name[7] = (char)('0' + k);
        expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_ROLLED_BACK &&
            code == 223, name);
        fs_state(&fs, after, sizeof(after));
        strcpy(name, "rename 0 fails: drawer byte-identical");
        name[7] = (char)('0' + k);
        expect_true(strcmp(before, after) == 0, name);
        expect_true(strstr(detail, "previous version restored") != NULL, "rollback detail");
    }
    /* The rollback itself failing is reported, never silent. */
    installed(&fs);
    standard_manifest(&manifest);
    ops = ops_for(&fs);
    fs.fail_rename_at = 4U;   /* OpenClawNode.new -> OpenClawNode */
    fs.fail_rename_also = 5U; /* OpenClawNode.bak -> OpenClawNode */
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_ROLLBACK_FAILED &&
        strstr(detail, "ROLLBACK FAILED") != NULL, "failed rollback reported");
    expect_true(fs_find(&fs, DIR "/" OC_UPDATE_PENDING_NAME) != NULL, "pending record kept for manual repair");
    /* With the fault gone, the pending record repairs the drawer. */
    {
        unsigned int restored;
        fs.fail_rename_at = 0U;
        fs.fail_rename_also = 0U;
        expect_true(oc_update_rollback_pending(&ops, DIR, &restored, detail, sizeof(detail)) == OC_UPDATE_OK,
            "pending record repairs a failed rollback");
        expect_true(strcmp(fs_text(&fs, DIR "/OpenClawNode"), "node-0.6.13") == 0 &&
            strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.13") == 0, "old programs back after repair");
    }
}

static void test_prepare_failures(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_ops ops;
    char before[4096];
    char after[4096];
    char detail[256];
    int code;
    installed(&fs);
    fs_put(&fs, DIR "/OpenClawNode.bak", "old");
    standard_manifest(&manifest);
    ops = ops_for(&fs);
    fs_state(&fs, before, sizeof(before));
    fs.fail_remove = 1;
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_PREPARE_FAILED &&
        code == 222, "stale backup that cannot be removed stops the update");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0, "prepare failure changes nothing");
    installed(&fs);
    fs.fail_write = 1;
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_PREPARE_FAILED,
        "unwritable pending record stops the update");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0 && fs.renames == 0U, "no swap without a pending record");
}

static void test_pending_is_confined(void)
{
    static fake_fs fs;
    oc_update_ops ops;
    char detail[256];
    unsigned int restored;
    installed(&fs);
    ops = ops_for(&fs);
    fs_put(&fs, DIR "/OpenClaw.identity.bak", "EVIL");
    fs_put(&fs, DIR "/" OC_UPDATE_PENDING_NAME, "x\nR OpenClaw.identity\nN credentials.occr\nZ OpenClaw\n");
    expect_true(oc_update_rollback_pending(&ops, DIR, &restored, detail, sizeof(detail)) == OC_UPDATE_OK &&
        restored == 0U, "foreign names in the pending record are ignored");
    expect_true(strcmp(fs_text(&fs, DIR "/OpenClaw.identity"), "IDENTITY-SECRET") == 0 &&
        strcmp(fs_text(&fs, DIR "/credentials.occr"), "NODE-CREDENTIALS") == 0, "state files never rolled");
}

static void test_join(void)
{
    char out[64];
    expect_true(oc_update_join(out, sizeof(out), "RAM:", "a", ".new") && strcmp(out, "RAM:a.new") == 0, "join volume");
    expect_true(oc_update_join(out, sizeof(out), "RAM:x/", "a", NULL) && strcmp(out, "RAM:x/a") == 0, "join slash");
    expect_true(oc_update_join(out, sizeof(out), "RAM:x", "a", NULL) && strcmp(out, "RAM:x/a") == 0, "join drawer");
    expect_true(!oc_update_join(out, 8U, "RAM:xxxxxxx", "a", NULL), "join overflow");
}

int main(void)
{
    test_happy_path();
    test_verify_failures();
    test_invalid_manifests();
    test_swap_rollback_everywhere();
    test_prepare_failures();
    test_pending_is_confined();
    test_join();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_update: all tests passed\n");
    return 0;
}
