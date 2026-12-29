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
    unsigned long bits; /* review4 #10: protection bits (renames keep them) */
} fs_file;

typedef struct fake_fs {
    fs_file files[FS_FILES];
    unsigned int renames;
    unsigned int fail_rename_at;   /* 1-based; 0 = never */
    unsigned int fail_rename_also; /* a second failing call (rollback) */
    int fail_remove;
    int fail_write;
    unsigned int writes;
    unsigned int fail_write_at; /* 1-based write; 0 = never */
    int hash_calls;
    /* review3 #6: before rename number race_at (1-based; 0 = never) a
     * reader in another process runs (race_reader), e.g. the node's
     * settled prefs recovery; race_again re-arms it that many renames
     * later. */
    unsigned int race_at;
    unsigned int race_again;
    void (*race_reader)(struct fake_fs *fs);
    int race_runs;
    /* review4 #10: another writer's steps, run before each of our renames
     * (hook gets our 1-based rename number; its own renames do not nest). */
    void (*hook)(struct fake_fs *fs, unsigned int rename_number);
    int in_hook;
    int fail_bits_get;
    int fail_bits_set;
    unsigned int bits_sets;
    /* review4 #10 round 2: another program's steps before each of our
     * file operations (exists/read/write/rename/remove), numbered. */
    void (*op_hook)(struct fake_fs *fs, unsigned int op_number);
    unsigned int ops_seen;
    int in_op_hook;
    /* review4 #10 round 3: uncertain_path cannot be told (probe -1, exists
     * 0 like amiga_exists) after uncertain_skip normal looks at it, for
     * uncertain_probes looks (0: from then on). */
    const char *uncertain_path;
    unsigned int uncertain_skip;
    unsigned int uncertain_probes;
    unsigned int uncertain_looks;
    unsigned int uncertain_answers;
} fake_fs;

/* 1 when this look at path is an uncertain one. */
static int fs_uncertain(fake_fs *fs, const char *path)
{
    unsigned int look;
    if (fs->uncertain_path == NULL || strcmp(fs->uncertain_path, path) != 0) return 0;
    look = ++fs->uncertain_looks;
    if (look <= fs->uncertain_skip) return 0;
    if (fs->uncertain_probes != 0U && look > fs->uncertain_skip + fs->uncertain_probes) return 0;
    fs->uncertain_answers++;
    return 1;
}

static void fs_op(fake_fs *fs)
{
    if (fs->op_hook == NULL || fs->in_op_hook) return;
    fs->ops_seen++;
    fs->in_op_hook = 1;
    fs->op_hook(fs, fs->ops_seen);
    fs->in_op_hook = 0;
}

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
    file->bits = 0UL;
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
    fs_op((fake_fs *)user);
    if (fs_uncertain((fake_fs *)user, path)) return 0;
    return fs_find((fake_fs *)user, path) != NULL;
}

static int op_probe(void *user, const char *path)
{
    fs_op((fake_fs *)user);
    if (fs_uncertain((fake_fs *)user, path)) return -1;
    return fs_find((fake_fs *)user, path) != NULL;
}

static int op_rename(void *user, const char *from_path, const char *to_path)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    fs_op(fs);
    fs->renames++;
    if (fs->hook != NULL && !fs->in_hook) {
        unsigned int ours = fs->renames;
        fs->in_hook = 1;
        fs->hook(fs, ours);
        fs->in_hook = 0;
        fs->renames = ours;
    }
    if (fs->race_reader != NULL && fs->race_at != 0U && fs->renames == fs->race_at) {
        /* The reader's own renames run inside; keep the count of ours. */
        unsigned int ours = fs->renames;
        fs->race_at = fs->race_again != 0U ? ours + fs->race_again : 0U;
        fs->race_again = 0U;
        fs->race_runs++;
        fs->race_reader(fs);
        fs->renames = ours;
    }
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
    fs_op(fs);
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
    fs_op(fs);
    fs->writes++;
    if (fs->fail_write || fs->writes == fs->fail_write_at) return 221;
    if (length > FS_DATA) return 221;
    memcpy(copy, text, length);
    copy[length] = '\0';
    fs_put(fs, path, copy);
    return 0;
}

static int op_read_text(void *user, const char *path, char *out, size_t cap, size_t *length)
{
    fs_file *file;
    fs_op((fake_fs *)user);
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
    ops.probe = op_probe;
    return ops;
}

/* review4 #10: protection bits of the fake files. */
static int bits_get(void *user, const char *path, unsigned long *bits)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    if (fs->fail_bits_get) return 225;
    file = fs_find(fs, path);
    if (file == NULL) return 205;
    *bits = file->bits;
    return 0;
}

static int bits_set(void *user, const char *path, unsigned long bits)
{
    fake_fs *fs;
    fs_file *file;
    fs = (fake_fs *)user;
    fs->bits_sets++;
    if (fs->fail_bits_set) return 226;
    file = fs_find(fs, path);
    if (file == NULL) return 205;
    file->bits = bits;
    return 0;
}

static oc_update_bits_ops bits_for(fake_fs *fs)
{
    oc_update_bits_ops ops;
    ops.user = fs;
    ops.get = bits_get;
    ops.set = bits_set;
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


/* ------------------------------------------- 0.9.38: the online update's swap */

static void online_installed(fake_fs *fs)
{
    installed(fs);
    fs_put(fs, DIR "/AmiCrab.info", "MY-ICON-POSITION");
    fs_put(fs, DIR "/Catalogs/deutsch/OpenClaw.catalog", "cat-0.6.13");
    fs_put(fs, DIR "/Catalogs/deutsch/OpenClaw.catalog.new", "cat-0.6.14");
}

static void online_manifest(oc_update_manifest *manifest)
{
    standard_manifest(manifest);
    manifest->scope = OC_UPDATE_SCOPE_ONLINE;
    strcpy(manifest->version, "0.6.14+0");
    add_file(manifest, "Catalogs/deutsch/OpenClaw.catalog", "cat-0.6.14");
}

static oc_update_apply_options online_options(void)
{
    oc_update_apply_options options;
    options.pending_name = OC_UPDATE_ONLINE_PENDING_NAME;
    options.blocking_name = OC_UPDATE_PENDING_NAME;
    options.header = "0.6.14+0 0.6.13+0";
    options.mark_complete = 1;
    return options;
}

static void test_online_scope(void)
{
    expect_true(oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "AmiCrab") == OC_UPDATE_KIND_PROGRAM &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "Catalogs/deutsch/OpenClaw.catalog") == OC_UPDATE_KIND_DATA &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "Help/deutsch/AmiCrab.guide") == OC_UPDATE_KIND_DATA,
        "online list: programs, catalog, help");
    expect_true(oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "AmiCrab.info") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "Install") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "OpenClawNode.prefs") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "OpenClaw.identity") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "OpenClawChat.credentials") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "../AmiCrab") < 0 &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, "S:Startup-Sequence") < 0,
        "online list: never the icon, installers, prefs, identity, credentials, other paths");
    expect_true(oc_update_scope_kind(OC_UPDATE_SCOPE_NODE, "AmiCrab.info") == OC_UPDATE_KIND_DATA &&
        oc_update_scope_kind(OC_UPDATE_SCOPE_NODE, "Catalogs/deutsch/OpenClaw.catalog") < 0 &&
        oc_update_scope_kind(7, "AmiCrab") < 0, "node list unchanged; unknown scope refused");
}

static void test_online_apply_and_rollback(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_apply_options options;
    oc_update_ops ops;
    char detail[256];
    char before[4096];
    char after[4096];
    unsigned int restored;
    int code;
    online_installed(&fs);
    online_manifest(&manifest);
    options = online_options();
    ops = ops_for(&fs);
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply_ex(&ops, DIR, &manifest, &options, detail, sizeof(detail), &code) == OC_UPDATE_OK,
        "online swap applies");
    expect_true(strcmp(fs_text(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME),
        "0.6.14+0 0.6.13+0\nR AmiCrab\nR OpenClawNode\nN README.txt\nR Catalogs/deutsch/OpenClaw.catalog\nS\n") == 0,
        "online record: header, files, complete mark");
    expect_true(fs_find(&fs, DIR "/" OC_UPDATE_PENDING_NAME) == NULL, "the node's record is not written");
    expect_true(strcmp(fs_text(&fs, DIR "/Catalogs/deutsch/OpenClaw.catalog"), "cat-0.6.14") == 0 &&
        strcmp(fs_text(&fs, DIR "/Catalogs/deutsch/OpenClaw.catalog.bak"), "cat-0.6.13") == 0, "catalog swapped");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab.info"), "MY-ICON-POSITION") == 0, "icon untouched");
    /* The node's watchdog never sees this record. */
    expect_true(oc_update_rollback_pending(&ops, DIR, &restored, detail, sizeof(detail)) == OC_UPDATE_OK &&
        restored == 0U && strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.14") == 0, "node rollback ignores it");
    expect_true(oc_update_rollback_named(&ops, DIR, OC_UPDATE_ONLINE_PENDING_NAME, OC_UPDATE_SCOPE_ONLINE,
        &restored, detail, sizeof(detail)) == OC_UPDATE_OK && restored == 4U, "online rollback");
    fs_state(&fs, after, sizeof(after));
    /* Everything as before but the uploads (.new) that became live and went back. */
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.13") == 0 &&
        strcmp(fs_text(&fs, DIR "/Catalogs/deutsch/OpenClaw.catalog"), "cat-0.6.13") == 0 &&
        fs_find(&fs, DIR "/README.txt") == NULL &&
        fs_find(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME) == NULL, "online rollback restores the drawer");
    expect_true(oc_update_rollback_named(&ops, DIR, OC_UPDATE_ONLINE_PENDING_NAME, OC_UPDATE_SCOPE_ONLINE,
        &restored, detail, sizeof(detail)) == OC_UPDATE_OK && restored == 0U, "second rollback is a no-op");
}

static void test_online_interrupted_swap(void)
{
    static fake_fs fs;
    oc_update_ops ops;
    char detail[256];
    unsigned int restored;
    /* Power cut after AmiCrab -> .bak, before AmiCrab.new -> AmiCrab: no "S". */
    online_installed(&fs);
    ops = ops_for(&fs);
    fs_put(&fs, DIR "/AmiCrab.bak", "gui-0.6.13");
    fs.files[0].used = 0; /* the live AmiCrab (first file put) is gone */
    fs_put(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME, "0.6.14+0 0.6.13+0\nR AmiCrab\nR OpenClawNode\n");
    expect_true(oc_update_rollback_named(&ops, DIR, OC_UPDATE_ONLINE_PENDING_NAME, OC_UPDATE_SCOPE_ONLINE,
        &restored, detail, sizeof(detail)) == OC_UPDATE_OK, "interrupted swap rolls back");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.13") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode"), "node-0.6.13") == 0 &&
        fs_find(&fs, DIR "/AmiCrab.new") == NULL && fs_find(&fs, DIR "/OpenClawNode.new") == NULL,
        "old programs live again, unswapped uploads removed");
    /* A hostile record cannot reach other files. */
    fs_put(&fs, DIR "/OpenClaw.identity.bak", "EVIL");
    fs_put(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME,
        "x y\nR OpenClaw.identity\nN OpenClawNode.prefs\nR AmiCrab.info\nN ../x\nS\n");
    expect_true(oc_update_rollback_named(&ops, DIR, OC_UPDATE_ONLINE_PENDING_NAME, OC_UPDATE_SCOPE_ONLINE,
        &restored, detail, sizeof(detail)) == OC_UPDATE_OK && restored == 0U &&
        strcmp(fs_text(&fs, DIR "/OpenClaw.identity"), "IDENTITY-SECRET") == 0 &&
        strcmp(fs_text(&fs, DIR "/OpenClawNode.prefs"), "EXEC=TRUSTED\n") == 0 &&
        strcmp(fs_text(&fs, DIR "/AmiCrab.info"), "MY-ICON-POSITION") == 0, "record confined to the online list");
}

static void test_online_exclusion_and_mark(void)
{
    static fake_fs fs;
    oc_update_manifest manifest;
    oc_update_apply_options options;
    oc_update_ops ops;
    char detail[256];
    char before[4096];
    char after[4096];
    int code;
    /* A node update is not finished: the online update changes nothing. */
    online_installed(&fs);
    fs_put(&fs, DIR "/" OC_UPDATE_PENDING_NAME, "0.6.14\nR AmiCrab\n");
    online_manifest(&manifest);
    options = online_options();
    ops = ops_for(&fs);
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply_ex(&ops, DIR, &manifest, &options, detail, sizeof(detail), &code) ==
        OC_UPDATE_PREPARE_FAILED, "online update waits for the node's record");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0, "nothing changed");
    /* And the node's app.update waits for the online record. */
    online_installed(&fs);
    fs_put(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME, "0.6.14+0 0.6.13+0\nR AmiCrab\nS\n");
    standard_manifest(&manifest);
    fs_state(&fs, before, sizeof(before));
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_PREPARE_FAILED,
        "node update waits for the online record");
    fs_state(&fs, after, sizeof(after));
    expect_true(strcmp(before, after) == 0, "nothing changed either");
    /* The online manifest is refused in the node's scope (catalog). */
    online_installed(&fs);
    online_manifest(&manifest);
    manifest.scope = OC_UPDATE_SCOPE_NODE;
    expect_true(oc_update_apply(&ops, DIR, &manifest, detail, sizeof(detail), &code) == OC_UPDATE_INVALID_MANIFEST,
        "scope decides the list");
    /* The complete mark cannot be written: the swap is undone, since the
     * next start would take a record without "S" for an interrupted swap. */
    online_installed(&fs);
    online_manifest(&manifest);
    fs.fail_write_at = 2U;
    expect_true(oc_update_apply_ex(&ops, DIR, &manifest, &options, detail, sizeof(detail), &code) ==
        OC_UPDATE_ROLLED_BACK && code == 221, "unwritable complete mark rolls back");
    expect_true(strcmp(fs_text(&fs, DIR "/AmiCrab"), "gui-0.6.13") == 0 &&
        strcmp(fs_text(&fs, DIR "/AmiCrab.new"), "gui-0.6.14") == 0 &&
        strcmp(fs_text(&fs, DIR "/Catalogs/deutsch/OpenClaw.catalog"), "cat-0.6.13") == 0 &&
        fs_find(&fs, DIR "/README.txt") == NULL &&
        fs_find(&fs, DIR "/" OC_UPDATE_ONLINE_PENDING_NAME) == NULL, "old drawer back, record gone");
}

static void test_join(void)
{
    char out[64];
    expect_true(oc_update_join(out, sizeof(out), "RAM:", "a", ".new") && strcmp(out, "RAM:a.new") == 0, "join volume");
    expect_true(oc_update_join(out, sizeof(out), "RAM:x/", "a", NULL) && strcmp(out, "RAM:x/a") == 0, "join slash");
    expect_true(oc_update_join(out, sizeof(out), "RAM:x", "a", NULL) && strcmp(out, "RAM:x/a") == 0, "join drawer");
    expect_true(!oc_update_join(out, 8U, "RAM:xxxxxxx", "a", NULL), "join overflow");
}

/* ------------------------------------- 1.0.20: single-file replace (B-W4) */

#define PREFS DIR "/OpenClawNode.prefs"
#define PREFS_TMP DIR "/OpenClawNode.prefs.tmp"
#define PREFS_BAK DIR "/OpenClawNode.prefs.bak"

static void prefs_with_new(fake_fs *fs)
{
    memset(fs, 0, sizeof(*fs));
    fs_put(fs, PREFS, "old");
    fs_put(fs, PREFS_TMP, "new");
}

static void test_replace_file(void)
{
    fake_fs fs;
    oc_update_ops ops;
    char state[512];

    prefs_with_new(&fs);
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) == 0, "replace: ok");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "replace: only the new file left");

    /* No original yet: the new file simply arrives. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_TMP, "new");
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) == 0, "replace: no original");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "replace: no original, new file");

    /* A stale backup from an earlier run does not block the replace. */
    prefs_with_new(&fs);
    fs_put(&fs, PREFS_BAK, "stale");
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) == 0, "replace: stale backup");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "replace: stale backup gone");

    /* The original cannot be moved aside: it stays, the temp goes. */
    prefs_with_new(&fs);
    fs.fail_rename_at = 1U;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) != 0, "replace: first rename fails");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0, "replace: original kept (first rename)");

    /* The review's case: the new file cannot be renamed into place. The
     * old code had deleted the original by then; now it comes back. */
    prefs_with_new(&fs);
    fs.fail_rename_at = 2U;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) != 0, "replace: second rename fails");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0, "replace: original restored (second rename)");

    /* Even the way back fails: the original survives as the backup and
     * the next read recovers it. */
    prefs_with_new(&fs);
    fs.fail_rename_at = 2U;
    fs.fail_rename_also = 3U;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) != 0, "replace: all renames fail");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS_BAK "=old;") == 0, "replace: original kept as backup");
    fs.fail_rename_at = 0U;
    fs.fail_rename_also = 0U;
    expect_true(oc_update_recover_file(&ops, PREFS, PREFS_BAK) == 1, "recover: restored");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0, "recover: original back");

    /* Recovery never replaces an existing file. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "current");
    fs_put(&fs, PREFS_BAK, "older");
    ops = ops_for(&fs);
    expect_true(oc_update_recover_file(&ops, PREFS, PREFS_BAK) == 0, "recover: target present");
    expect_true(strcmp(fs_text(&fs, PREFS), "current") == 0, "recover: target untouched");
    memset(&fs, 0, sizeof(fs));
    ops = ops_for(&fs);
    expect_true(oc_update_recover_file(&ops, PREFS, PREFS_BAK) == 0, "recover: nothing to do");
    expect_true(oc_update_replace_file(NULL, PREFS, PREFS_TMP, PREFS_BAK) == -1, "replace: NULL ops");
}

/* ------------- 1.0.20: settled recovery for another process (B-W4) */

typedef struct settle_sim {
    fake_fs *fs;
    /* 1: a writer finishes its second rename during the settle. */
    int writer_finishes;
    int calls;
} settle_sim;

static void settle_writer(void *user)
{
    settle_sim *sim = (settle_sim *)user;
    sim->calls++;
    if (sim->writer_finishes) {
        fs_file *tmp = fs_find(sim->fs, PREFS_TMP);
        if (tmp != NULL) {
            strcpy(tmp->path, PREFS);
        }
        /* ... and drops its backup. */
        {
            fs_file *bak = fs_find(sim->fs, PREFS_BAK);
            if (bak != NULL) bak->used = 0;
        }
    }
}

static void test_recover_settled(void)
{
    fake_fs fs;
    oc_update_ops ops;
    settle_sim sim;
    char state[512];

    /* Crash between the two renames: the backup comes back after the
     * settle (what the node's direct reads now do). */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_BAK, "HOST=gw\nEXEC=TRUSTED\n");
    fs_put(&fs, PREFS_TMP, "half");
    ops = ops_for(&fs);
    memset(&sim, 0, sizeof(sim));
    sim.fs = &fs;
    expect_true(oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, settle_writer, &sim) == 1,
        "settled: crash state recovered");
    expect_true(sim.calls == 1, "settled: waited once");
    expect_true(strcmp(fs_text(&fs, PREFS), "HOST=gw\nEXEC=TRUSTED\n") == 0, "settled: user's file back");

    /* A writer in another process is mid-way and finishes during the
     * settle: its new file is never replaced by the old backup. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_BAK, "old");
    fs_put(&fs, PREFS_TMP, "new");
    ops = ops_for(&fs);
    memset(&sim, 0, sizeof(sim));
    sim.fs = &fs;
    sim.writer_finishes = 1;
    expect_true(oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, settle_writer, &sim) == 0,
        "settled: writer finished, nothing recovered");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "settled: writer's file kept");

    /* Normal states cost no wait. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "current");
    fs_put(&fs, PREFS_BAK, "stale");
    ops = ops_for(&fs);
    memset(&sim, 0, sizeof(sim));
    sim.fs = &fs;
    expect_true(oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, settle_writer, &sim) == 0 && sim.calls == 0,
        "settled: target present, no wait");
    expect_true(strcmp(fs_text(&fs, PREFS), "current") == 0, "settled: target untouched");
    memset(&fs, 0, sizeof(fs));
    ops = ops_for(&fs);
    memset(&sim, 0, sizeof(sim));
    expect_true(oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, settle_writer, &sim) == 0 && sim.calls == 0,
        "settled: nothing there, no wait");
    /* NULL settle: plain recovery. */
    fs_put(&fs, PREFS_BAK, "b");
    expect_true(oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, NULL, NULL) == 1, "settled: NULL settle");
    expect_true(oc_update_recover_file_settled(NULL, PREFS, PREFS_BAK, NULL, NULL) == 0, "settled: NULL ops");
}

/* review3 #6: the settled reader against a save that began during its
 * wait. The real reader runs (oc_update_recover_file_settled) right before
 * the writer's last rename, i.e. while the writer is between its two
 * renames; its settle sees nothing change (the writer is mid-way). */
static int race_settles;

static void race_settle(void *user)
{
    (void)user;
    race_settles++;
}

static int race_restored;

static void race_node_reader(fake_fs *fs)
{
    oc_update_ops ops;
    ops = ops_for(fs);
    race_restored += oc_update_recover_file_settled(&ops, PREFS, PREFS_BAK, race_settle, NULL);
}

static void test_settled_writer_race(void)
{
    fake_fs fs;
    oc_update_ops ops;
    char state[512];

    /* The reader puts the moved-aside original back under the writer: the
     * writer moves it aside again and its newer file wins. */
    prefs_with_new(&fs);
    fs.race_at = 2U; /* before temporary -> target */
    fs.race_reader = race_node_reader;
    race_settles = 0;
    race_restored = 0;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) == 0, "race: newer save still wins");
    expect_true(fs.race_runs == 1 && race_settles == 1 && race_restored == 1, "race: reader settled and restored");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "race: only the new file left");

    /* The reader strikes again in the retry: the writer gives up and
     * reports it; the user's older file is complete, nothing half. */
    prefs_with_new(&fs);
    fs.race_at = 2U;
    fs.race_again = 2U; /* before the retry's temporary -> target */
    fs.race_reader = race_node_reader;
    race_settles = 0;
    race_restored = 0;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) != 0, "race twice: writer reports failure");
    expect_true(fs.race_runs == 2 && race_restored == 2, "race twice: reader restored twice");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0, "race twice: older file complete, temp gone");

    /* No retry for a target that is not the restored original: with the
     * backup still there someone else wrote it; the writer fails as
     * before and the other file is not touched. */
    prefs_with_new(&fs);
    fs.fail_rename_at = 2U;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) != 0, "race: plain failure, no retry");
    expect_true(fs.renames == 3U, "race: plain failure, only the way back");

    /* A first save (no original) never retries. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_TMP, "new");
    fs.race_at = 1U;
    fs.race_reader = race_node_reader;
    race_restored = 0;
    ops = ops_for(&fs);
    expect_true(oc_update_replace_file(&ops, PREFS, PREFS_TMP, PREFS_BAK) == 0 && race_restored == 0,
        "race: first save, reader finds nothing");
}

/* ------------------- review4 #10: a user's protection is never cleared */

static void test_user_file_protection(void)
{
    fake_fs fs;
    oc_update_ops ops;
    oc_update_bits_ops bits;
    char state[512];
    int had;

    /* Normal bits carry over (rwd plus the script bit here); the archive
     * bit goes, the file changed. */
    prefs_with_new(&fs);
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_EXECUTE | 0x40UL | OC_UPDATE_BIT_ARCHIVE;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, &had) == 0 && had,
        "user file: replaced");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=new;") == 0, "user file: new content only");
    expect_true(fs_find(&fs, PREFS)->bits == (OC_UPDATE_BIT_DENY_EXECUTE | 0x40UL), "user file: bits kept");

    /* Write-protected: not replaced, nothing cleared, temp gone. */
    prefs_with_new(&fs);
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_WRITE | OC_UPDATE_BIT_DENY_EXECUTE;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, &had) ==
        OC_UPDATE_ERROR_WRITE_PROTECTED, "user file: write-protected refused");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0 && fs.renames == 0U && fs.bits_sets == 0U,
        "user file: write-protected untouched");
    expect_true(fs_find(&fs, PREFS)->bits == (OC_UPDATE_BIT_DENY_WRITE | OC_UPDATE_BIT_DENY_EXECUTE),
        "user file: write protection still set");

    /* Delete-protected: the same. */
    prefs_with_new(&fs);
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_DELETE;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, NULL) ==
        OC_UPDATE_ERROR_DELETE_PROTECTED, "user file: delete-protected refused");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0 && fs_find(&fs, PREFS)->bits == OC_UPDATE_BIT_DENY_DELETE,
        "user file: delete-protected untouched");

    /* Bits unknown: fail safe, nothing replaced. */
    prefs_with_new(&fs);
    fs.fail_bits_get = 1;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, NULL) == 225,
        "user file: bits unreadable refused");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0, "user file: bits unreadable untouched");

    /* The bits cannot be put on the new file: reported, not a success. */
    prefs_with_new(&fs);
    fs.fail_bits_set = 1;
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_EXECUTE;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, NULL) == 226,
        "user file: bits not set is reported");

    /* No original: the new file arrives, no bits to carry. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_TMP, "new");
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, &had) == 0 && !had &&
        fs.bits_sets == 0U, "user file: first save");
    expect_true(strcmp(fs_text(&fs, PREFS), "new") == 0, "user file: first save content");

    /* The replace itself fails: the original keeps its bits. */
    prefs_with_new(&fs);
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_EXECUTE;
    fs.fail_rename_at = 2U;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_replace_user_file(&ops, &bits, PREFS, PREFS_TMP, PREFS_BAK, NULL) != 0,
        "user file: replace fails");
    fs_state(&fs, state, sizeof(state));
    expect_true(strcmp(state, PREFS "=old;") == 0 && fs_find(&fs, PREFS)->bits == OC_UPDATE_BIT_DENY_EXECUTE,
        "user file: original with its bits");
    expect_true(oc_update_replace_user_file(NULL, &bits, PREFS, PREFS_TMP, PREFS_BAK, NULL) == -1 &&
        oc_update_replace_user_file(&ops, NULL, PREFS, PREFS_TMP, PREFS_BAK, NULL) == -1, "user file: NULL");
}

/* ------- review4 #10: the chat and OpenClawStart SETUP save the same file */

#define PREFS_TMP_CHAT DIR "/OpenClawNode.prefs" OC_UPDATE_TEMP_SUFFIX_CHAT
#define PREFS_TMP_SETUP DIR "/OpenClawNode.prefs" OC_UPDATE_TEMP_SUFFIX_SETUP

/* The other writer: writes its temporary before our rename write_at and
 * replaces before our rename replace_at (0: after we returned). */
typedef struct other_writer {
    const char *temporary;
    const char *content;
    unsigned int write_at;
    unsigned int replace_at;
    int wrote;
    int replaced;
    int result;
    /* What the target held when its replace returned. */
    char at_return[16];
} other_writer;

static other_writer other;

static void other_replace(fake_fs *fs)
{
    oc_update_ops ops;
    ops = ops_for(fs);
    other.result = oc_update_replace_file(&ops, PREFS, other.temporary, PREFS_BAK);
    other.replaced = 1;
    snprintf(other.at_return, sizeof(other.at_return), "%s", fs_text(fs, PREFS));
}

static void other_hook(fake_fs *fs, unsigned int number)
{
    if (!other.wrote && number >= other.write_at) {
        fs_put(fs, other.temporary, other.content);
        other.wrote = 1;
    }
    if (other.wrote && !other.replaced && other.replace_at != 0U && number >= other.replace_at)
        other_replace(fs);
}

/* 1 when every interleaving keeps both writers honest. */
static int competing_writers(const char *mine, const char *theirs, int report)
{
    fake_fs fs;
    oc_update_ops ops;
    unsigned int write_at;
    unsigned int replace_at;
    int honest;
    honest = 1;
    for (write_at = 1U; write_at <= 3U; write_at++) {
        for (replace_at = 0U; replace_at <= 3U; replace_at++) {
            int result;
            char at_return[16];
            if (replace_at != 0U && replace_at < write_at) continue;
            memset(&fs, 0, sizeof(fs));
            fs_put(&fs, PREFS, "orig");
            fs_put(&fs, mine, "MINE");
            memset(&other, 0, sizeof(other));
            other.temporary = theirs;
            other.content = "THEIRS";
            other.write_at = write_at;
            other.replace_at = replace_at;
            fs.hook = other_hook;
            ops = ops_for(&fs);
            result = oc_update_replace_file(&ops, PREFS, mine, PREFS_BAK);
            snprintf(at_return, sizeof(at_return), "%s", fs_text(&fs, PREFS));
            fs.hook = NULL;
            if (!other.wrote) {
                fs_put(&fs, other.temporary, other.content);
                other.wrote = 1;
            }
            if (!other.replaced) other_replace(&fs);
            /* A success means the writer's own content is what it left. */
            if (result == 0 && strcmp(at_return, "MINE") != 0) honest = 0;
            if (other.result == 0 && strcmp(other.at_return, "THEIRS") != 0) honest = 0;
            /* Never a half state: the target is one complete save. */
            if (strcmp(fs_text(&fs, PREFS), "MINE") != 0 && strcmp(fs_text(&fs, PREFS), "THEIRS") != 0 &&
                strcmp(fs_text(&fs, PREFS), "orig") != 0)
                honest = 0;
            if (fs_find(&fs, mine) != NULL && strcmp(mine, theirs) != 0) honest = 0;
            if (report && !honest)
                fprintf(stderr, "  writers: write_at=%u replace_at=%u mine=%d '%s' theirs=%d '%s'\n", write_at,
                    replace_at, result, at_return, other.result, other.at_return);
            if (!honest) return 0;
        }
    }
    return 1;
}

static void test_competing_writers(void)
{
    expect_true(strcmp(OC_UPDATE_TEMP_SUFFIX_CHAT, OC_UPDATE_TEMP_SUFFIX_SETUP) != 0,
        "writers: each has its own temporary");
    /* FFS keeps 30 characters: the two names must stay apart. */
    expect_true(strlen("OpenClawNode.prefs" OC_UPDATE_TEMP_SUFFIX_SETUP) <= 30U, "writers: SETUP name fits FFS");
    expect_true(competing_writers(PREFS_TMP_SETUP, PREFS_TMP_CHAT, 1), "writers: SETUP vs chat honest");
    expect_true(competing_writers(PREFS_TMP_CHAT, PREFS_TMP_SETUP, 1), "writers: chat vs SETUP honest");
    /* The review's bug, kept as a check of this test: one shared name
     * installs the other's content and calls it a success. */
    expect_true(!competing_writers(PREFS_TMP_CHAT, PREFS_TMP_CHAT, 0), "writers: a shared temp is caught");
}

/* ---- review4 #10 round 2: one lock over read-modify-write and recovery */

/* A cross-program lock in the simulation: owner 0 free, else the
 * program's id (nests for the owner). disabled: every obtain succeeds
 * (the old, unlocked behaviour, to show the test catches it). */
typedef struct fake_lock {
    int owner;
    int depth;
    int disabled;
    int busy_answers;
    int settles;
} fake_lock;

typedef struct program {
    fake_lock *lock;
    int id;
    /* Set: each obtain is also a point where the other program may run. */
    fake_fs *fs;
} program;

static int lock_obtain(void *user)
{
    program *p = (program *)user;
    if (p->fs != NULL) fs_op(p->fs);
    if (p->lock->disabled) return 1;
    if (p->lock->owner != 0 && p->lock->owner != p->id) {
        p->lock->busy_answers++;
        return 0;
    }
    p->lock->owner = p->id;
    p->lock->depth++;
    return 1;
}

static void lock_release(void *user)
{
    program *p = (program *)user;
    if (p->lock->disabled) return;
    if (p->lock->depth > 0 && --p->lock->depth == 0) p->lock->owner = 0;
}

static void lock_settle(void *user)
{
    ((program *)user)->lock->settles++;
}

static oc_update_lock_ops lock_for(program *p)
{
    oc_update_lock_ops ops;
    ops.user = p;
    ops.obtain = lock_obtain;
    ops.release = lock_release;
    ops.settle = lock_settle;
    return ops;
}

/* Edit: sets the line "<key>=1", keeps every other line. */
static int edit_set_key(void *user, const char *old_text, size_t old_length, int existed, char *out,
    size_t capacity, size_t *out_length)
{
    const char *key = (const char *)user;
    size_t key_length = strlen(key);
    size_t used = 0U;
    size_t i = 0U;
    int found = 0;
    (void)existed;
    while (i < old_length) {
        size_t end = i;
        while (end < old_length && old_text[end] != '\n') end++;
        if (end < old_length) end++;
        if (end - i > key_length && memcmp(old_text + i, key, key_length) == 0 && old_text[i + key_length] == '=') {
            if (used + key_length + 3U > capacity) return 0;
            memcpy(out + used, key, key_length);
            used += key_length;
            memcpy(out + used, "=1\n", 3U);
            used += 3U;
            found = 1;
        } else {
            if (used + (end - i) > capacity) return 0;
            memcpy(out + used, old_text + i, end - i);
            used += end - i;
        }
        i = end;
    }
    if (!found) {
        if (used + key_length + 3U > capacity) return 0;
        memcpy(out + used, key, key_length);
        used += key_length;
        memcpy(out + used, "=1\n", 3U);
        used += 3U;
    }
    *out_length = used;
    return 1;
}

static int edit_refuse(void *user, const char *old_text, size_t old_length, int existed, char *out,
    size_t capacity, size_t *out_length)
{
    (void)user; (void)old_text; (void)old_length; (void)existed; (void)out; (void)capacity; (void)out_length;
    return 0;
}

/* The other program, run once at the chosen operation of ours. */
typedef struct intruder {
    int kind; /* 0 SETUP-style edit "B", 1 a recovering reader (the node) */
    unsigned int at;
    int ran;
    oc_update_edit_result result;
    int read;
    program *self;
} intruder;

static intruder intr;

static void intruder_hook(fake_fs *fs, unsigned int number)
{
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops lock;
    char old_buffer[128];
    char new_buffer[128];
    size_t length;
    if (intr.ran || number != intr.at) return;
    intr.ran = 1;
    ops = ops_for(fs);
    bits = bits_for(fs);
    lock = lock_for(intr.self);
    if (intr.kind == 0)
        intr.result = oc_update_edit_file(&ops, &bits, &lock, PREFS, PREFS_TMP_SETUP, PREFS_BAK, old_buffer,
            sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"B", NULL);
    else
        intr.read = oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length);
}

/* Contains the line? */
static int has_line(const char *text, const char *line)
{
    size_t n = strlen(line);
    const char *p = text;
    while ((p = strstr(p, line)) != NULL) {
        if ((p == text || p[-1] == '\n') && p[n] == '\n') return 1;
        p += n;
    }
    return 0;
}

/*
 * Chat edit "A" with the other program's whole run (SETUP edit "B" or the
 * node's recovering read) injected before each of the chat's file
 * operations, from a normal file or from a crash state (only .bak).
 * Every change either survives or its writer saw a visible error; X and
 * the user's protection bits survive; no temporary is left.
 */
static int interleavings(int kind, int crash_start, int lock_disabled, int report)
{
    fake_fs fs;
    fake_lock lock;
    program chat;
    program other;
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops chat_lock;
    char old_buffer[128];
    char new_buffer[128];
    unsigned int at;
    unsigned int runs;
    int honest = 1;
    for (at = 1U; at <= 40U; at++) {
        oc_update_edit_result mine;
        const char *text;
        memset(&fs, 0, sizeof(fs));
        memset(&lock, 0, sizeof(lock));
        lock.disabled = lock_disabled;
        chat.lock = &lock;
        chat.id = 1;
        chat.fs = &fs;
        other.lock = &lock;
        other.id = 2;
        other.fs = NULL;
        fs_put(&fs, crash_start ? PREFS_BAK : PREFS, "X=0\n");
        fs_find(&fs, crash_start ? PREFS_BAK : PREFS)->bits = OC_UPDATE_BIT_DENY_EXECUTE | 0x40UL;
        memset(&intr, 0, sizeof(intr));
        intr.kind = kind;
        intr.at = at;
        intr.self = &other;
        fs.op_hook = intruder_hook;
        ops = ops_for(&fs);
        bits = bits_for(&fs);
        chat_lock = lock_for(&chat);
        mine = oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
            sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL);
        fs.op_hook = NULL;
        if (!intr.ran) break; /* past our last operation */
        runs = at;
        text = fs_text(&fs, PREFS);
        if (!has_line(text, "X=0")) honest = 0;
        if (mine == OC_UPDATE_EDIT_OK && !has_line(text, "A=1")) honest = 0;
        if (mine != OC_UPDATE_EDIT_OK && mine != OC_UPDATE_EDIT_BUSY) honest = 0;
        if (kind == 0 && intr.result == OC_UPDATE_EDIT_OK && !has_line(text, "B=1")) honest = 0;
        if (kind == 0 && intr.result != OC_UPDATE_EDIT_OK && intr.result != OC_UPDATE_EDIT_BUSY) honest = 0;
        if (kind == 1 && intr.read == 0) honest = 0; /* never "no file" */
        if (fs_find(&fs, PREFS) == NULL || fs_find(&fs, PREFS)->bits != (OC_UPDATE_BIT_DENY_EXECUTE | 0x40UL))
            honest = 0;
        if (fs_find(&fs, PREFS_TMP_CHAT) != NULL || fs_find(&fs, PREFS_TMP_SETUP) != NULL) honest = 0;
        if (lock.owner != 0 || lock.depth != 0) honest = 0;
        if (report && !honest)
            fprintf(stderr, "  lock: kind=%d crash=%d at=%u mine=%d other=%d/%d text=%s", kind, crash_start, at,
                (int)mine, (int)intr.result, intr.read, text);
        if (!honest) return 0;
    }
    (void)runs;
    return at > 3U;
}

static void test_prefs_lock(void)
{
    fake_fs fs;
    fake_lock lock;
    program chat;
    program other;
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops chat_lock;
    char old_buffer[128];
    char new_buffer[128];
    char small[8];
    size_t length;
    int error;

    expect_true(interleavings(0, 0, 0, 1), "lock: chat and SETUP edits, every interleaving honest");
    expect_true(interleavings(0, 1, 0, 1), "lock: both edits from a crash state");
    expect_true(interleavings(1, 0, 0, 1), "lock: edit and the node's recovering read");
    expect_true(interleavings(1, 1, 0, 1), "lock: recovery race from a crash state");
    /* The review's bugs, kept as a check of this test: without the lock a
     * change is lost silently (stale read, and recovery between renames). */
    expect_true(!interleavings(0, 0, 1, 0), "lock: unlocked edits are caught");
    expect_true(!interleavings(1, 1, 1, 0) || !interleavings(0, 1, 1, 0), "lock: unlocked recovery race caught");

    /* Both full writers in turn: independent fields both survive. */
    memset(&fs, 0, sizeof(fs));
    memset(&lock, 0, sizeof(lock));
    chat.lock = &lock;
    chat.id = 1;
    chat.fs = NULL;
    other.lock = &lock;
    other.id = 2;
    other.fs = NULL;
    fs_put(&fs, PREFS, "X=0\n");
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    chat_lock = lock_for(&chat);
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL) == OC_UPDATE_EDIT_OK,
        "lock: chat edit");
    chat_lock = lock_for(&other);
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_SETUP, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"B", NULL) == OC_UPDATE_EDIT_OK,
        "lock: SETUP edit");
    expect_true(strcmp(fs_text(&fs, PREFS), "X=0\nA=1\nB=1\n") == 0, "lock: both changes kept");

    /* Busy: nothing touched, a visible result. */
    lock.owner = 2;
    lock.depth = 1;
    chat_lock = lock_for(&chat);
    fs.renames = 0U;
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"C", NULL) == OC_UPDATE_EDIT_BUSY &&
        fs.renames == 0U && fs.writes == 2U, "lock: busy changes nothing");
    expect_true(oc_update_read_file(&ops, &chat_lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length) ==
        -1, "lock: busy read fails closed");
    lock.owner = 0;
    lock.depth = 0;

    /* Nothing to change: no write. */
    fs.writes = 0U;
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL) == OC_UPDATE_EDIT_OK &&
        fs.writes == 0U, "lock: unchanged, not written");

    /* A failed recovery fails closed: no fresh file without the old lines. */
    memset(&fs, 0, sizeof(fs));
    memset(&lock, 0, sizeof(lock));
    fs_put(&fs, PREFS_BAK, "X=0\n");
    fs.fail_rename_at = 1U;
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    chat_lock = lock_for(&chat);
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL) ==
        OC_UPDATE_EDIT_RECOVER_FAILED && fs_find(&fs, PREFS) == NULL && fs.writes == 0U,
        "lock: failed recovery, nothing written");
    expect_true(lock.settles == 1 && lock.owner == 0, "lock: settled under the lock, released");
    fs.fail_rename_at = 1U; /* the read's own recovery fails too */
    fs.renames = 0U;
    expect_true(oc_update_read_file(&ops, &chat_lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length) ==
        -1, "lock: read with failed recovery fails closed");
    fs.fail_rename_at = 0U;
    expect_true(oc_update_read_file(&ops, &chat_lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length) ==
        1 && strcmp(old_buffer, "X=0\n") == 0 && length == 4U, "lock: read recovers");

    /* Unreadable or too big: fail closed. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0123456789\n");
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, small, sizeof(small),
        new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", &error) == OC_UPDATE_EDIT_READ_FAILED &&
        fs.writes == 0U && strcmp(fs_text(&fs, PREFS), "X=0123456789\n") == 0, "lock: too big, nothing written");
    expect_true(oc_update_read_file(&ops, &chat_lock, PREFS, PREFS_BAK, small, sizeof(small), &length) == -1,
        "lock: too big read fails");

    /* No file at all: created; edit refusal and protection reported. */
    memset(&fs, 0, sizeof(fs));
    ops = ops_for(&fs);
    bits = bits_for(&fs);
    expect_true(oc_update_read_file(&ops, &chat_lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length) ==
        0, "lock: no file");
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL) == OC_UPDATE_EDIT_OK &&
        strcmp(fs_text(&fs, PREFS), "A=1\n") == 0, "lock: created");
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_refuse, NULL, NULL) == OC_UPDATE_EDIT_EDIT_FAILED,
        "lock: edit refused");
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_WRITE;
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"B", NULL) == OC_UPDATE_EDIT_PROTECTED &&
        strcmp(fs_text(&fs, PREFS), "A=1\n") == 0 && fs_find(&fs, PREFS)->bits == OC_UPDATE_BIT_DENY_WRITE &&
        fs_find(&fs, PREFS_TMP_CHAT) == NULL, "lock: protected kept");
    fs.fail_write = 1;
    fs_find(&fs, PREFS)->bits = 0UL;
    expect_true(oc_update_edit_file(&ops, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"B", NULL) ==
        OC_UPDATE_EDIT_WRITE_FAILED && strcmp(fs_text(&fs, PREFS), "A=1\n") == 0, "lock: write failure");
    expect_true(lock.owner == 0 && lock.depth == 0, "lock: always released");
    expect_true(oc_update_edit_file(NULL, &bits, &chat_lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
        sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, NULL, NULL) == OC_UPDATE_EDIT_WRITE_FAILED &&
        oc_update_read_file(NULL, &chat_lock, PREFS, PREFS_BAK, old_buffer, sizeof(old_buffer), &length) == -1,
        "lock: NULL");
}

/* ---------- review4 #10 round 3: uncertain target or backup, strictly */

static int lock_free_obtain(void *user)
{
    (void)user;
    return 1;
}

static void lock_free_release(void *user)
{
    (void)user;
}

static oc_update_edit_result uncertain_edit(fake_fs *fs, const char *uncertain, unsigned int skip,
    unsigned int probes)
{
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops lock;
    char old_buffer[128];
    char new_buffer[128];
    fs->uncertain_path = uncertain;
    fs->uncertain_skip = skip;
    fs->uncertain_probes = probes;
    fs->uncertain_looks = 0U;
    fs->uncertain_answers = 0U;
    ops = ops_for(fs);
    bits = bits_for(fs);
    lock.user = NULL;
    lock.obtain = lock_free_obtain;
    lock.release = lock_free_release;
    lock.settle = NULL;
    return oc_update_edit_file(&ops, &bits, &lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer, sizeof(old_buffer),
        new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL);
}

static void test_prefs_uncertain(void)
{
    fake_fs fs;
    oc_update_ops ops;
    oc_update_lock_ops lock;
    oc_update_edit_result result;
    char buffer[128];
    char state[512];
    size_t length;
    unsigned int skip;

    lock.user = NULL;
    lock.obtain = lock_free_obtain;
    lock.release = lock_free_release;
    lock.settle = NULL;

    /* The review's case: the target exists but a Lock fails (in use):
     * never read as "no file", nothing written, nothing renamed. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0\n");
    result = uncertain_edit(&fs, PREFS, 0U, 1U);
    fs_state(&fs, state, sizeof(state));
    expect_true(result == OC_UPDATE_EDIT_UNCERTAIN && fs.writes == 0U && fs.renames == 0U &&
        strcmp(state, PREFS "=X=0\n;") == 0, "uncertain: target, nothing changed");

    /* Crash state with an uncertain target: no recovery on a guess, the
     * backup stays. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_BAK, "X=0\n");
    result = uncertain_edit(&fs, PREFS, 0U, 1U);
    fs_state(&fs, state, sizeof(state));
    expect_true(result == OC_UPDATE_EDIT_UNCERTAIN && fs.renames == 0U && strcmp(state, PREFS_BAK "=X=0\n;") == 0,
        "uncertain: target in crash state, backup kept");

    /* Uncertain backup: refused, also next to a good target. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_BAK, "X=0\n");
    result = uncertain_edit(&fs, PREFS_BAK, 0U, 1U);
    fs_state(&fs, state, sizeof(state));
    expect_true(result == OC_UPDATE_EDIT_UNCERTAIN && fs.renames == 0U && fs.writes == 0U &&
        strcmp(state, PREFS_BAK "=X=0\n;") == 0, "uncertain: backup, never a fresh file");
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0\n");
    fs_put(&fs, PREFS_BAK, "old\n");
    result = uncertain_edit(&fs, PREFS_BAK, 0U, 1U);
    expect_true(result == OC_UPDATE_EDIT_UNCERTAIN && fs.renames == 0U && strcmp(fs_text(&fs, PREFS), "X=0\n") == 0,
        "uncertain: backup next to the target, refused");

    /* Recovered, but the target cannot be told right after: refused. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS_BAK, "X=0\n");
    result = uncertain_edit(&fs, PREFS, 1U, 0U);
    expect_true(result == OC_UPDATE_EDIT_UNCERTAIN && fs.writes == 0U, "uncertain: after the recovery, refused");
    expect_true(fs_find(&fs, PREFS) != NULL || fs_find(&fs, PREFS_BAK) != NULL, "uncertain: content still there");

    /* Uncertain at any later look (during the replace): the user's text is
     * never lost and never replaced by a guess; a success means the new
     * text with the old line. */
    for (skip = 1U; skip <= 12U; skip++) {
        memset(&fs, 0, sizeof(fs));
        fs_put(&fs, PREFS, "X=0\n");
        fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_EXECUTE;
        result = uncertain_edit(&fs, PREFS, skip, 1U);
        if (result == OC_UPDATE_EDIT_OK) {
            expect_true(strcmp(fs_text(&fs, PREFS), "X=0\nA=1\n") == 0, "uncertain later: ok means saved");
        } else {
            expect_true(result != OC_UPDATE_EDIT_BUSY, "uncertain later: a failure is reported");
            expect_true((fs_find(&fs, PREFS) != NULL && strstr(fs_text(&fs, PREFS), "X=0\n") != NULL) ||
                (fs_find(&fs, PREFS_BAK) != NULL && strcmp(fs_text(&fs, PREFS_BAK), "X=0\n") == 0),
                "uncertain later: the old text survives");
        }
        expect_true(fs_find(&fs, PREFS_TMP_CHAT) == NULL || result != OC_UPDATE_EDIT_OK, "uncertain later: no temp on ok");
        /* Backup uncertain during the replace too. */
        memset(&fs, 0, sizeof(fs));
        fs_put(&fs, PREFS, "X=0\n");
        result = uncertain_edit(&fs, PREFS_BAK, skip, 1U);
        expect_true(result == OC_UPDATE_EDIT_OK ? strcmp(fs_text(&fs, PREFS), "X=0\nA=1\n") == 0
            : (fs_find(&fs, PREFS) != NULL && strstr(fs_text(&fs, PREFS), "X=0\n") != NULL) ||
              (fs_find(&fs, PREFS_BAK) != NULL && strcmp(fs_text(&fs, PREFS_BAK), "X=0\n") == 0),
            "uncertain backup later: nothing lost");
    }

    /* A write-protected target that cannot be told at the protection
     * check (the look after the read): counted as present, so the check
     * runs and refuses; a loose view would skip it and replace the file
     * with its protection gone. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0\n");
    fs_find(&fs, PREFS)->bits = OC_UPDATE_BIT_DENY_WRITE;
    result = uncertain_edit(&fs, PREFS, 1U, 1U);
    expect_true(fs.uncertain_answers == 1U, "uncertain protect: the check's look was uncertain");
    expect_true(result != OC_UPDATE_EDIT_OK && strcmp(fs_text(&fs, PREFS), "X=0\n") == 0 &&
        fs_find(&fs, PREFS)->bits == OC_UPDATE_BIT_DENY_WRITE && fs_find(&fs, PREFS_TMP_CHAT) == NULL,
        "uncertain protect: not replaced, protection kept");

    /* Reads: uncertain is -1, never 0 ("no file"). */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0\n");
    fs.uncertain_path = PREFS;
    fs.uncertain_probes = 1U;
    ops = ops_for(&fs);
    expect_true(oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, buffer, sizeof(buffer), &length) == -1,
        "uncertain: read of the target fails closed");
    expect_true(oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, buffer, sizeof(buffer), &length) == 1 &&
        strcmp(buffer, "X=0\n") == 0, "uncertain: transient, read again");
    memset(&fs, 0, sizeof(fs));
    fs.uncertain_path = PREFS_BAK;
    fs.uncertain_probes = 1U;
    ops = ops_for(&fs);
    expect_true(oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, buffer, sizeof(buffer), &length) == -1,
        "uncertain: backup, not \"no file\"");
    expect_true(oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, buffer, sizeof(buffer), &length) == 0,
        "uncertain: both certainly absent, no file");

    /* No probe at all: refused, the transactions need the strict view. */
    memset(&fs, 0, sizeof(fs));
    fs_put(&fs, PREFS, "X=0\n");
    ops = ops_for(&fs);
    ops.probe = NULL;
    {
        oc_update_bits_ops bits = bits_for(&fs);
        char old_buffer[64];
        char new_buffer[64];
        expect_true(oc_update_edit_file(&ops, &bits, &lock, PREFS, PREFS_TMP_CHAT, PREFS_BAK, old_buffer,
            sizeof(old_buffer), new_buffer, sizeof(new_buffer), edit_set_key, (void *)"A", NULL) ==
            OC_UPDATE_EDIT_UNCERTAIN && fs.writes == 0U, "uncertain: no probe, refused");
    }
    expect_true(oc_update_read_file(&ops, &lock, PREFS, PREFS_BAK, buffer, sizeof(buffer), &length) == -1,
        "uncertain: no probe, read refused");
}

/* ------------------------- 1.0.20: AmiCrab started from a Shell (B-W2) */

static void test_command_names(void)
{
    expect_true(oc_update_command_names("AmiCrab", 7U, "AmiCrab"), "cmd: plain");
    expect_true(oc_update_command_names("amicrab", 7U, "AmiCrab"), "cmd: case");
    expect_true(oc_update_command_names("Work:AmiCrab/AmiCrab", 20U, "AmiCrab"), "cmd: path");
    expect_true(oc_update_command_names("DH0:AmiCrab", 11U, "AmiCrab"), "cmd: volume");
    /* BSTR text is not terminated: only length counts. */
    expect_true(oc_update_command_names("AmiCrabXYZ", 7U, "AmiCrab"), "cmd: length bounds");
    expect_true(!oc_update_command_names("AmiCrab/OpenClawStart", 21U, "AmiCrab"), "cmd: other program");
    expect_true(!oc_update_command_names("AmiCrabX", 8U, "AmiCrab"), "cmd: longer name");
    expect_true(!oc_update_command_names("Crab", 4U, "AmiCrab"), "cmd: shorter name");
    expect_true(!oc_update_command_names("Work:AmiCrab/", 13U, "AmiCrab"), "cmd: drawer only");
    expect_true(!oc_update_command_names("", 0U, "AmiCrab"), "cmd: empty");
    expect_true(!oc_update_command_names(NULL, 0U, "AmiCrab"), "cmd: NULL");
}

/* ------------------------------ 1.0.20: watchdog step machine (B-W2) */

/* A simulated system: the old AmiCrab ends after old_ends steps (never
 * when 0), port_goes is when its port goes (port_stays: never, even after
 * the process ended); an extra AmiCrab (a Shell start by the user) runs
 * from extra_from to extra_until (0: never) and may confirm the record at
 * extra_confirms. The new one the watchdog starts confirms after
 * new_confirms steps (0: never) or dies after new_dies; it ends on CTRL-C
 * when new_stops. identity_lost_at: from then on the caller no longer
 * certainly knows the new one (own_running 0 although it may run).
 * review4 #8: STOP reaches only the new one; signalling any other AmiCrab
 * is counted as an error (others_signalled). */
typedef struct watch_sim {
    unsigned long now;
    unsigned long old_ends;
    unsigned long port_goes;
    int port_stays;
    unsigned long extra_from;
    unsigned long extra_until;
    unsigned long extra_confirms;
    unsigned long new_confirms;
    unsigned long new_dies;
    int new_stops;
    unsigned long identity_lost_at;
    int launch_fails;
    int rollback_fails;
    int record;
    /* State. */
    int old_alive;
    int extra_alive;
    int new_alive;
    unsigned long new_started;
    int launches;
    int plain_starts;
    int rollbacks;
    int stops;
    int signals_sent;
    int others_signalled;
    int max_alive;
    int rollback_while_running;
    /* The machine asked for a start while an AmiCrab ran. */
    int duplicates;
    unsigned long steps;
} watch_sim;

static int sim_alive(const watch_sim *s)
{
    return s->old_alive + s->extra_alive + s->new_alive;
}

static int sim_own(const watch_sim *s)
{
    return s->new_alive && (s->identity_lost_at == 0UL || s->now < s->identity_lost_at);
}

static void sim_tick(watch_sim *s)
{
    s->now++;
    if (s->old_alive && s->old_ends != 0UL && s->now >= s->old_ends) s->old_alive = 0;
    if (!s->extra_alive && s->extra_from != 0UL && s->now == s->extra_from) s->extra_alive = 1;
    if (s->extra_alive && s->extra_until != 0UL && s->now >= s->extra_until) s->extra_alive = 0;
    if (s->extra_alive && s->extra_confirms != 0UL && s->now >= s->extra_confirms)
        s->record = OC_UPDATE_WATCH_RECORD_NONE;
    if (s->new_alive && s->new_confirms != 0UL && s->now - s->new_started >= s->new_confirms)
        s->record = OC_UPDATE_WATCH_RECORD_NONE;
    if (s->new_alive && s->new_dies != 0UL && s->now - s->new_started >= s->new_dies) s->new_alive = 0;
    if (sim_alive(s) > s->max_alive) s->max_alive = sim_alive(s);
}

/* The machine of the last sim_run, for its result note. */
static oc_update_watch sim_watch;

static int sim_run(watch_sim *s, unsigned long exit_steps, unsigned long confirm_steps)
{
    oc_update_watch watch;
    oc_update_watch_seen seen;
    oc_update_watch_do step;
    unsigned long guard;
    oc_update_watch_init(&watch, exit_steps, confirm_steps);
    s->old_alive = 1;
    s->max_alive = sim_alive(s);
    for (guard = 0UL; guard < 100000UL; guard++) {
        s->steps = guard;
        seen.restart_port = s->port_stays || (s->old_alive && (s->port_goes == 0UL || s->now < s->port_goes));
        seen.chat_running = sim_alive(s) != 0;
        seen.record = s->record;
        seen.own_running = sim_own(s);
        step = oc_update_watch_next(&watch, &seen);
        switch (step) {
        case OC_UPDATE_WATCH_DO_WAIT:
            sim_tick(s);
            break;
        case OC_UPDATE_WATCH_DO_LAUNCH:
            s->launches++;
            if (sim_alive(s)) s->duplicates++;
            if (sim_alive(s)) {
                oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING);
            } else if (s->launch_fails) {
                oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_LAUNCH_FAILED);
            } else {
                s->new_alive = 1;
                s->new_started = s->now;
                if (sim_alive(s) > s->max_alive) s->max_alive = sim_alive(s);
                oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_LAUNCH_OK);
            }
            break;
        case OC_UPDATE_WATCH_DO_STOP:
            /* What the platform does: only the certainly known new one. */
            s->stops++;
            if (!sim_own(s)) {
                oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_STOP_NOT_SENT);
                break;
            }
            s->signals_sent++;
            if (s->new_stops) s->new_alive = 0;
            oc_update_watch_report(&watch, step,
                s->new_alive ? OC_UPDATE_WATCH_STOP_TIMEOUT : OC_UPDATE_WATCH_STOP_STOPPED);
            break;
        case OC_UPDATE_WATCH_DO_ROLLBACK:
            s->rollbacks++;
            if (sim_alive(s) || seen.restart_port) s->rollback_while_running = 1;
            if (!s->rollback_fails) s->record = OC_UPDATE_WATCH_RECORD_NONE;
            oc_update_watch_report(&watch, step, !s->rollback_fails);
            break;
        case OC_UPDATE_WATCH_DO_START_PLAIN:
            s->plain_starts++;
            if (sim_alive(s)) s->duplicates++;
            oc_update_watch_report(&watch, step, 1);
            break;
        default:
            expect_true(s->duplicates == 0, "watch sim: never a second AmiCrab");
            expect_true(s->others_signalled == 0, "watch sim: no CTRL-C to another AmiCrab");
            expect_true(!s->rollback_while_running, "watch sim: never undone under a running AmiCrab");
            sim_watch = watch;
            return watch.outcome;
        }
    }
    return -1;
}

static void sim_init(watch_sim *s)
{
    memset(s, 0, sizeof(*s));
    s->record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    s->old_ends = 5UL;
    s->port_goes = 3UL;
    s->new_confirms = 4UL;
    s->new_stops = 1;
}

static void test_watch_machine(void)
{
    watch_sim s;
    int outcome;

    /* Normal: the old one ends, the new one starts and confirms. */
    sim_init(&s);
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_CONFIRMED && s.launches == 1 && s.rollbacks == 0 && s.max_alive == 1,
        "watch: normal update confirmed");

    /* The port goes, the process ends late (even after the exit window).
     * No second AmiCrab, no rollback of a good update. */
    sim_init(&s);
    s.port_goes = 2UL;
    s.old_ends = 400UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_CONFIRMED && s.launches == 1 && s.rollbacks == 0 && s.max_alive == 1,
        "watch: slow old AmiCrab, then confirmed");

    /* Old one without a port at all (CreateMsgPort failed), ends late. */
    sim_init(&s);
    s.port_goes = 1UL;
    s.old_ends = 200UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_CONFIRMED && s.launches == 1 && s.max_alive == 1,
        "watch: no port, waits for the task");

    /* review4 #8: the old one hangs forever: it is found by name only, so
     * it is never signalled; nothing started, nothing swapped. */
    sim_init(&s);
    s.old_ends = 0UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_STUCK && s.launches == 0 && s.rollbacks == 0 && s.stops == 0 &&
        sim_watch.cause == OC_UPDATE_WATCH_CAUSE_OTHER_RUNS && sim_watch.other_stayed,
        "watch: hanging old AmiCrab, no CTRL-C, no launch, no rollback");
    expect_true(s.steps >= 750UL && s.steps <= 760UL, "watch: hanging old one gets exit + confirm window");

    /* review4 #8: port only (the process is gone, its port stays): the
     * old code sent "CTRL-C" to nobody and reported it. */
    sim_init(&s);
    s.port_stays = 1;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_STUCK && s.launches == 0 && s.rollbacks == 0 && s.stops == 0 &&
        sim_watch.cause == OC_UPDATE_WATCH_CAUSE_OLD_STAYS && !sim_watch.stop_tried,
        "watch: port only, no CTRL-C claimed, nothing launched");

    /* The user starts AmiCrab from a Shell while the old one ends, and it
     * confirms: no second instance is launched at all. */
    sim_init(&s);
    s.extra_from = 4UL;
    s.extra_confirms = 8UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_CONFIRMED && s.launches == 0 && s.plain_starts == 0 && s.max_alive <= 2,
        "watch: Shell start confirms, no duplicate");

    /* A Shell-started AmiCrab that ends without confirming (a broken new
     * version): the watchdog starts it itself, watches and rolls back. */
    sim_init(&s);
    s.extra_from = 4UL;
    s.extra_until = 20UL;
    s.new_confirms = 0UL;
    s.new_dies = 3UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_ROLLED_BACK && s.launches == 1 && s.rollbacks == 1 &&
        s.plain_starts == 1 && s.max_alive <= 2, "watch: unconfirmed Shell start, rollback protected");

    /* review4 #8: a Shell-started one that runs on without confirming is
     * the user's: left alone, NOT UNDONE. */
    sim_init(&s);
    s.extra_from = 4UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_STUCK && s.stops == 0 && s.launches == 0 && s.rollbacks == 0,
        "watch: running Shell start never signalled");

    /* The new one never confirms but keeps running: CTRL-C to it (the
     * one launched), rolled back once nothing runs, previous started. */
    sim_init(&s);
    s.new_confirms = 0UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_ROLLED_BACK && s.stops == 1 && s.signals_sent == 1 && s.rollbacks == 1 &&
        s.plain_starts == 1 && s.max_alive == 1, "watch: no confirmation, stop, rollback, previous started");

    /* ... and does not stop: no rollback under a running program. */
    sim_init(&s);
    s.new_confirms = 0UL;
    s.new_stops = 0;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_STUCK && s.rollbacks == 0 && s.plain_starts == 0 &&
        sim_watch.stop_ignored && !sim_watch.other_stayed, "watch: unstoppable new one, nothing undone");

    /* review4 #8: identity not certain any more while it still runs: no
     * CTRL-C, no swap under it, NOT UNDONE after the bounded wait. */
    sim_init(&s);
    s.new_confirms = 0UL;
    s.identity_lost_at = 20UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_STUCK && s.signals_sent == 0 && s.rollbacks == 0 &&
        sim_watch.other_stayed && !sim_watch.stop_tried, "watch: identity lost, nothing signalled or undone");

    /* The new one ends, another AmiCrab runs a while and then ends: the
     * rollback waits for that proven exit. */
    sim_init(&s);
    s.new_confirms = 0UL;
    s.new_dies = 3UL;
    s.extra_from = 15UL;
    s.extra_until = 100UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_ROLLED_BACK && s.rollbacks == 1 && s.stops == 0,
        "watch: rollback after another one's proven exit");

    /* A real start failure rolls back (once nothing runs). */
    sim_init(&s);
    s.launch_fails = 1;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_ROLLED_BACK && s.rollbacks == 1 && s.plain_starts == 1,
        "watch: cannot start, rolled back");
    sim_init(&s);
    s.launch_fails = 1;
    s.rollback_fails = 1;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_ROLLBACK_FAILED && s.plain_starts == 0, "watch: rollback failed");

    /* No complete record: one restart once the old one ended, unwatched;
     * none while another AmiCrab runs. */
    sim_init(&s);
    s.record = OC_UPDATE_WATCH_RECORD_INCOMPLETE;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_NOTHING && s.plain_starts == 1 && s.launches == 0 && s.max_alive == 1,
        "watch: nothing to watch, plain restart");
    sim_init(&s);
    s.record = OC_UPDATE_WATCH_RECORD_NONE;
    s.extra_from = 1UL;
    outcome = sim_run(&s, 300UL, 450UL);
    expect_true(outcome == OC_UPDATE_WATCH_NOTHING && s.plain_starts == 0 && s.launches == 0,
        "watch: nothing to watch, one runs, no duplicate");

    /* Launch race: "already running" is waited for, never a rollback, no
     * CTRL-C, and bounded even when it always happens. */
    {
        oc_update_watch watch;
        oc_update_watch_seen seen;
        unsigned long i;
        int launches;
        int stops;
        oc_update_watch_init(&watch, 3UL, 3UL);
        memset(&seen, 0, sizeof(seen));
        seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
        launches = 0;
        stops = 0;
        for (i = 0UL; i < 100UL; i++) {
            oc_update_watch_do step = oc_update_watch_next(&watch, &seen);
            if (step == OC_UPDATE_WATCH_DO_FINISH) break;
            expect_true(step != OC_UPDATE_WATCH_DO_ROLLBACK, "watch race: never a rollback");
            if (step == OC_UPDATE_WATCH_DO_LAUNCH) {
                launches++;
                oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING);
            } else if (step == OC_UPDATE_WATCH_DO_STOP) {
                stops++;
            }
        }
        expect_true(i < 100UL && watch.outcome == OC_UPDATE_WATCH_STUCK && stops == 0 &&
            launches >= 1 && launches <= 3 + 3 + OC_UPDATE_WATCH_RACES_MAX * 3 + 1,
            "watch race: bounded, ends without rollback or CTRL-C");
    }
    expect_true(oc_update_watch_next(NULL, NULL) == OC_UPDATE_WATCH_DO_FINISH, "watch: NULL");
}

/* review4 #8: the reviewer's sequences, driven by hand. */
/* 1.0.22 #8: the identity of the launched AmiCrab on Kickstart 3.1 and
 * AmigaOS 3.2 (values from the 3.2 diagnostic: count 2, cli_Module and
 * entry 3 hold the loaded seglist), and every way a task is not it. */
static void test_watch_identity(void)
{
    oc_update_watch_identity id;
    oc_update_watch_identity base;

    memset(&base, 0, sizeof(base));
    base.same_process = 1;
    base.is_process = 1;
    base.name_matches = 1;
    base.has_cli = 1;
    base.has_segarray = 1;
    base.recorded = 0x10024bc5UL;

    id = base; id.seg_count = 2UL; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 1, "identity: AmigaOS 3.2 count 2, cli_Module matches");
    id = base; id.seg_count = 4UL; id.seg_entry3 = 0x10024bc5UL; id.cli_module = 0UL;
    expect_true(oc_update_watch_is_own(&id) == 1, "identity: KS 3.1 entry 3 matches, no cli_Module");
    id = base; id.seg_count = 3UL; id.seg_entry3 = 0x10024bc5UL; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 1, "identity: both holders match");
    id = base; id.has_segarray = 0; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 1, "identity: cli_Module alone suffices");

    /* Entry 3 is only trusted where the array has it. */
    id = base; id.seg_count = 2UL; id.seg_entry3 = 0x10024bc5UL; id.cli_module = 0x2000UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: entry 3 beyond count 2 ignored");
    id = base; id.has_segarray = 0; id.seg_count = 4UL; id.seg_entry3 = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: entry 3 without seg array ignored");

    /* A user's AmiCrab, a reused process, another program. */
    id = base; id.same_process = 0; id.seg_count = 4UL; id.seg_entry3 = 0x10024bc5UL; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: other process address");
    id = base; id.seg_count = 4UL; id.seg_entry3 = 0x3000UL; id.cli_module = 0x3000UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: same address, other seglist");
    id = base; id.name_matches = 0; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: other name");
    id = base; id.is_process = 0; id.cli_module = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: plain task");
    id = base; id.has_cli = 0; id.seg_count = 4UL; id.seg_entry3 = 0x10024bc5UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: no CLI");
    id = base; id.recorded = 0UL; id.seg_count = 4UL;
    expect_true(oc_update_watch_is_own(&id) == 0, "identity: nothing recorded never matches 0");
    expect_true(oc_update_watch_is_own(NULL) == 0, "identity: NULL");
}

static void test_watch_review4(void)
{
    oc_update_watch watch;
    oc_update_watch_seen seen;
    char text[OC_UPDATE_WATCH_NOTE_MAX + 1U];
    unsigned long waits;
    oc_update_watch_do step;

    /* A late "already running" after the old one used up almost the
     * whole window: the newcomer gets the confirm window, not the stale
     * rest of it, and then is left alone (no CTRL-C, no "ignored"). */
    oc_update_watch_init(&watch, 10UL, 20UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    seen.chat_running = 1;
    for (waits = 0UL; oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_WAIT; waits++) {
        if (waits == 28UL) seen.chat_running = 0; /* ends at the last moment */
    }
    expect_true(watch.waited == 29UL, "review4 race: old one used the window");
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_LAUNCH, OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING);
    seen.chat_running = 1;
    for (waits = 0UL; (step = oc_update_watch_next(&watch, &seen)) == OC_UPDATE_WATCH_DO_WAIT; waits++) {
    }
    expect_true(step == OC_UPDATE_WATCH_DO_FINISH && waits >= 20UL && watch.outcome == OC_UPDATE_WATCH_STUCK &&
        !watch.stop_tried, "review4 race: newcomer waited for, never signalled");
    expect_true(oc_update_watch_note(&watch, 90UL, text, sizeof(text)) != 0U && strstr(text, "CTRL-C") == NULL,
        "review4 race: note claims no CTRL-C");

    /* LAUNCH failed, then an AmiCrab appears: it gets the exit window to
     * end (no immediate "ignored CTRL-C", no CTRL-C at all) ... */
    oc_update_watch_init(&watch, 10UL, 20UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_LAUNCH, "review4 failed: launch");
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_LAUNCH, OC_UPDATE_WATCH_LAUNCH_FAILED);
    seen.chat_running = 1;
    for (waits = 0UL; (step = oc_update_watch_next(&watch, &seen)) == OC_UPDATE_WATCH_DO_WAIT; waits++) {
    }
    expect_true(step == OC_UPDATE_WATCH_DO_FINISH && waits == 10UL && watch.outcome == OC_UPDATE_WATCH_STUCK,
        "review4 failed: waited the exit window, no STOP");
    expect_true(oc_update_watch_note(&watch, 90UL, text, sizeof(text)) != 0U &&
        strcmp(text, "NOT UNDONE: the new AmiCrab could not be started; another AmiCrab runs, nothing was swapped."
            " Restart AmiCrab to finish the update") == 0, "review4 failed: note");
    /* ... and when it ends in that window, the rollback happens. */
    oc_update_watch_init(&watch, 10UL, 20UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    (void)oc_update_watch_next(&watch, &seen);
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_LAUNCH, OC_UPDATE_WATCH_LAUNCH_FAILED);
    seen.chat_running = 1;
    for (waits = 0UL; waits < 5UL; waits++)
        expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_WAIT, "review4 failed: waits");
    seen.chat_running = 0;
    expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_ROLLBACK, "review4 failed: proven exit");

    /* The same after a long wait for the old one: no stale wait count
     * cuts the newcomer's exit window short. */
    oc_update_watch_init(&watch, 10UL, 20UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    seen.chat_running = 1;
    for (waits = 0UL; waits < 25UL; waits++) (void)oc_update_watch_next(&watch, &seen);
    seen.chat_running = 0;
    expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_LAUNCH, "review4 stale: launch");
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_LAUNCH, OC_UPDATE_WATCH_LAUNCH_FAILED);
    seen.chat_running = 1;
    for (waits = 0UL; (step = oc_update_watch_next(&watch, &seen)) == OC_UPDATE_WATCH_DO_WAIT; waits++) {
    }
    expect_true(step == OC_UPDATE_WATCH_DO_FINISH && waits == 10UL && !watch.stop_tried,
        "review4 stale: full exit window after a failed launch");

    /* STOP then the launched one had already gone (NOT_SENT): no CTRL-C
     * claimed, the rollback follows its exit. */
    oc_update_watch_init(&watch, 10UL, 2UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    (void)oc_update_watch_next(&watch, &seen);
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_LAUNCH, OC_UPDATE_WATCH_LAUNCH_OK);
    seen.chat_running = 1;
    seen.own_running = 1;
    while ((step = oc_update_watch_next(&watch, &seen)) == OC_UPDATE_WATCH_DO_WAIT) {
    }
    expect_true(step == OC_UPDATE_WATCH_DO_STOP, "review4 not sent: stop the launched one");
    oc_update_watch_report(&watch, step, OC_UPDATE_WATCH_STOP_NOT_SENT);
    /* own_running would be stale now; the machine no longer trusts it. */
    expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_WAIT, "review4 not sent: no second STOP");
    seen.chat_running = 0;
    seen.own_running = 0;
    expect_true(oc_update_watch_next(&watch, &seen) == OC_UPDATE_WATCH_DO_ROLLBACK, "review4 not sent: rollback");
    oc_update_watch_report(&watch, OC_UPDATE_WATCH_DO_ROLLBACK, 1);
    expect_true(oc_update_watch_note(&watch, 90UL, text, sizeof(text)) != 0U &&
        strcmp(text, "UNDONE: the new AmiCrab did not confirm within 90 s; the previous version is installed again")
            == 0, "review4 not sent: note without CTRL-C");

    /* own_running before any launch is ignored (no STOP of a stranger). */
    oc_update_watch_init(&watch, 1UL, 1UL);
    memset(&seen, 0, sizeof(seen));
    seen.record = OC_UPDATE_WATCH_RECORD_COMPLETE;
    seen.own_running = 1;
    while ((step = oc_update_watch_next(&watch, &seen)) == OC_UPDATE_WATCH_DO_WAIT) {
    }
    expect_true(step == OC_UPDATE_WATCH_DO_FINISH && watch.outcome == OC_UPDATE_WATCH_STUCK, "review4: no STOP pre-launch");

    /* CONFIRM= clamp and step overflow. */
    expect_true(oc_update_watch_confirm_seconds(0, 12345L) == OC_UPDATE_WATCH_CONFIRM_DEFAULT, "confirm: default");
    expect_true(oc_update_watch_confirm_seconds(1, 120L) == 120UL, "confirm: given");
    expect_true(oc_update_watch_confirm_seconds(1, 0L) == OC_UPDATE_WATCH_CONFIRM_MIN, "confirm: zero");
    expect_true(oc_update_watch_confirm_seconds(1, -5L) == OC_UPDATE_WATCH_CONFIRM_MIN, "confirm: negative");
    expect_true(oc_update_watch_confirm_seconds(1, 2147483647L) == OC_UPDATE_WATCH_CONFIRM_MAX, "confirm: huge");
    expect_true(oc_update_watch_confirm_seconds(1, (long)OC_UPDATE_WATCH_CONFIRM_MAX) == OC_UPDATE_WATCH_CONFIRM_MAX &&
        OC_UPDATE_WATCH_CONFIRM_MAX * 5UL + OC_UPDATE_WATCH_EXIT_SECONDS * 5UL < 0xFFFFFFFFUL, "confirm: steps fit 32 bit");
    oc_update_watch_init(&watch, 0xFFFFFFFFUL, 0xFFFFFFFFUL);
    expect_true(watch.exit_steps == OC_UPDATE_WATCH_STEPS_MAX && watch.confirm_steps == OC_UPDATE_WATCH_STEPS_MAX &&
        watch.exit_steps + watch.confirm_steps > watch.exit_steps, "confirm: steps clamped, no wrap");
}

/* ----------------------- review3 #5: the watchdog's AmiCrabUpdate.result */

/* Runs the scenario and checks outcome, cause, whether CTRL-C went out
 * and the exact note (NULL: none is written). */
static void expect_note(watch_sim *s, int outcome, int cause, int signalled, const char *note, const char *name)
{
    char text[OC_UPDATE_WATCH_NOTE_MAX + 1U];
    char label[160];
    size_t length;
    int got;
    got = sim_run(s, 300UL, 450UL);
    length = oc_update_watch_note(&sim_watch, 90UL, text, sizeof(text));
    snprintf(label, sizeof(label), "note %s: outcome", name);
    expect_true(got == outcome, label);
    snprintf(label, sizeof(label), "note %s: cause", name);
    expect_true(sim_watch.cause == cause, label);
    snprintf(label, sizeof(label), "note %s: CTRL-C sent", name);
    expect_true((s->signals_sent != 0) == signalled && sim_watch.stop_tried == signalled, label);
    snprintf(label, sizeof(label), "note %s: text", name);
    if (note == NULL) expect_true(length == 0U && text[0] == '\0', label);
    else {
        expect_true(length == strlen(note) && strcmp(text, note) == 0, label);
        if (strcmp(text, note) != 0) fprintf(stderr, "  got:  %s\n  want: %s\n", text, note);
    }
}

static void test_watch_notes(void)
{
    watch_sim s;
    oc_update_watch watch;
    char text[OC_UPDATE_WATCH_NOTE_MAX + 1U];
    char small[40];
    static const unsigned long confirms[] = { 0UL, 10UL, 90UL, 3600UL, 3601UL, 0xFFFFFFFFUL };
    int outcome;
    int cause;
    int flags;
    unsigned int c;

    /* Confirmed: no note. */
    sim_init(&s);
    expect_note(&s, OC_UPDATE_WATCH_CONFIRMED, OC_UPDATE_WATCH_CAUSE_NONE, 0, NULL, "confirmed");
    sim_init(&s);
    s.record = OC_UPDATE_WATCH_RECORD_INCOMPLETE;
    expect_note(&s, OC_UPDATE_WATCH_NOTHING, OC_UPDATE_WATCH_CAUSE_NONE, 0, NULL, "nothing to watch");

    sim_init(&s);
    s.launch_fails = 1;
    expect_note(&s, OC_UPDATE_WATCH_ROLLED_BACK, OC_UPDATE_WATCH_CAUSE_NOT_STARTED, 0,
        "UNDONE: the new AmiCrab could not be started; the previous version is installed again", "not started");

    sim_init(&s);
    s.new_confirms = 0UL;
    s.new_dies = 3UL;
    expect_note(&s, OC_UPDATE_WATCH_ROLLED_BACK, OC_UPDATE_WATCH_CAUSE_ENDED, 0,
        "UNDONE: the new AmiCrab ended without confirming the update; the previous version is installed again",
        "ended");

    sim_init(&s);
    s.new_confirms = 0UL;
    expect_note(&s, OC_UPDATE_WATCH_ROLLED_BACK, OC_UPDATE_WATCH_CAUSE_NO_CONFIRM, 1,
        "UNDONE: the new AmiCrab did not confirm within 90 s and got CTRL-C; the previous version is installed again",
        "started unconfirmed");

    sim_init(&s);
    s.launch_fails = 1;
    s.rollback_fails = 1;
    expect_note(&s, OC_UPDATE_WATCH_ROLLBACK_FAILED, OC_UPDATE_WATCH_CAUSE_NOT_STARTED, 0,
        "UNDO FAILED: the new AmiCrab could not be started; see AmiCrabUpdate.pending, T:AmiCrabUpdate.log",
        "undo failed, not started");
    sim_init(&s);
    s.new_confirms = 0UL;
    s.rollback_fails = 1;
    expect_note(&s, OC_UPDATE_WATCH_ROLLBACK_FAILED, OC_UPDATE_WATCH_CAUSE_NO_CONFIRM, 1,
        "UNDO FAILED: the new AmiCrab did not confirm within 90 s and got CTRL-C;"
        " see AmiCrabUpdate.pending, T:AmiCrabUpdate.log", "undo failed, unconfirmed");

    /* Stuck before any launch: never signalled, and the note says so. */
    sim_init(&s);
    s.old_ends = 0UL;
    expect_note(&s, OC_UPDATE_WATCH_STUCK, OC_UPDATE_WATCH_CAUSE_OTHER_RUNS, 0,
        "NOT UNDONE: another AmiCrab ran 150 s without confirming; it was left running, the new one not started."
        " Restart AmiCrab to finish the update", "stuck before launch");
    expect_true(!sim_watch.launched, "note stuck before launch: nothing launched");

    /* Port only: no CTRL-C claimed (review4 #8). */
    sim_init(&s);
    s.port_stays = 1;
    expect_note(&s, OC_UPDATE_WATCH_STUCK, OC_UPDATE_WATCH_CAUSE_OLD_STAYS, 0,
        "NOT UNDONE: the AmiCrab that installed the update did not end within 150 s; the new one was not started."
        " Restart AmiCrab to finish the update", "port only");

    /* Stuck after the launch: the launched one really ignored CTRL-C. */
    sim_init(&s);
    s.new_confirms = 0UL;
    s.new_stops = 0;
    expect_note(&s, OC_UPDATE_WATCH_STUCK, OC_UPDATE_WATCH_CAUSE_NO_CONFIRM, 1,
        "NOT UNDONE: the new AmiCrab did not confirm within 90 s and ignored CTRL-C."
        " Restart AmiCrab to finish the update", "stuck after launch");

    /* Identity lost: nothing sent, nothing claimed. */
    sim_init(&s);
    s.new_confirms = 0UL;
    s.identity_lost_at = 20UL;
    expect_note(&s, OC_UPDATE_WATCH_STUCK, OC_UPDATE_WATCH_CAUSE_ENDED, 0,
        "NOT UNDONE: the new AmiCrab ended without confirming the update; another AmiCrab runs, nothing was swapped."
        " Restart AmiCrab to finish the update", "identity lost");

    /* Every combination fits what older readers take (159 bytes), with
     * any confirm value (clamped), carries a known tag, and names CTRL-C
     * only when it went out. */
    for (outcome = OC_UPDATE_WATCH_PENDING; outcome <= OC_UPDATE_WATCH_STUCK; outcome++) {
        for (cause = OC_UPDATE_WATCH_CAUSE_NONE; cause <= OC_UPDATE_WATCH_CAUSE_OLD_STAYS; cause++) {
            for (flags = 0; flags < 8; flags++) {
                for (c = 0U; c < sizeof(confirms) / sizeof(confirms[0]); c++) {
                    size_t length;
                    oc_update_watch_init(&watch, 1UL, 1UL);
                    watch.outcome = outcome;
                    watch.cause = cause;
                    watch.stop_tried = (flags & 1) != 0;
                    watch.stop_ignored = (flags & 2) != 0;
                    watch.other_stayed = (flags & 4) != 0;
                    length = oc_update_watch_note(&watch, confirms[c], text, sizeof(text));
                    if (outcome == OC_UPDATE_WATCH_ROLLED_BACK || outcome == OC_UPDATE_WATCH_ROLLBACK_FAILED ||
                        outcome == OC_UPDATE_WATCH_STUCK) {
                        expect_true(length > 0U && length <= OC_UPDATE_WATCH_NOTE_MAX && strlen(text) == length,
                            "note: every combination fits");
                        if (length == 0U) fprintf(stderr, "  o=%d c=%d f=%d confirm=%lu\n", outcome, cause, flags,
                            confirms[c]);
                        expect_true(oc_update_note_classify(text) ==
                            (outcome == OC_UPDATE_WATCH_ROLLED_BACK ? OC_UPDATE_NOTE_UNDONE
                                : outcome == OC_UPDATE_WATCH_ROLLBACK_FAILED ? OC_UPDATE_NOTE_UNDO_FAILED
                                : OC_UPDATE_NOTE_NOT_UNDONE), "note: tag matches the outcome");
                        expect_true(strchr(text, '\n') == NULL, "note: one line");
                        expect_true(strstr(text, "CTRL-C") == NULL || watch.stop_tried,
                            "note: CTRL-C only when sent");
                        expect_true(strstr(text, "4294967295") == NULL && strstr(text, "3601") == NULL,
                            "note: confirm clamped");
                    } else {
                        expect_true(length == 0U, "note: none without a failure");
                    }
                }
            }
        }
    }

    /* Too small a buffer: nothing half-written. */
    oc_update_watch_init(&watch, 1UL, 1UL);
    watch.outcome = OC_UPDATE_WATCH_STUCK;
    watch.cause = OC_UPDATE_WATCH_CAUSE_OTHER_RUNS;
    expect_true(oc_update_watch_note(&watch, 90UL, small, sizeof(small)) == 0U && small[0] == '\0',
        "note: small buffer, empty");
    expect_true(oc_update_watch_note(NULL, 90UL, small, sizeof(small)) == 0U, "note: NULL watch");
    expect_true(oc_update_watch_note(&watch, 90UL, NULL, 0U) == 0U, "note: NULL out");

    /* Classification, also of a pre-review3 note. */
    expect_true(oc_update_note_classify(NULL) == OC_UPDATE_NOTE_NONE, "classify: NULL");
    expect_true(oc_update_note_classify("") == OC_UPDATE_NOTE_NONE, "classify: empty");
    expect_true(oc_update_note_classify("the new AmiCrab did not start; the previous version is installed again") ==
        OC_UPDATE_NOTE_LEGACY, "classify: legacy");
    expect_true(oc_update_note_classify("UNDONE: x") == OC_UPDATE_NOTE_UNDONE, "classify: undone");
    expect_true(oc_update_note_classify("UNDO FAILED: x") == OC_UPDATE_NOTE_UNDO_FAILED, "classify: undo failed");
    expect_true(oc_update_note_classify("NOT UNDONE: x") == OC_UPDATE_NOTE_NOT_UNDONE, "classify: not undone");
    expect_true(oc_update_note_classify("UNDONE") == OC_UPDATE_NOTE_LEGACY, "classify: tag needs its colon");
}

/* --------------------------- 1.0.20: restart held for attachments (B-W3) */

static void test_restart_gate(void)
{
    oc_update_restart_gate gate;
    memset(&gate, 0, sizeof(gate));
    expect_true(oc_update_restart_gate_step(&gate, 0) == OC_UPDATE_RESTART_NONE, "gate: idle");
    expect_true(oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_NONE, "gate: idle with attachments");

    /* Nothing attached: restart at once, exactly once. */
    oc_update_restart_gate_arm(&gate);
    expect_true(oc_update_restart_gate_step(&gate, 0) == OC_UPDATE_RESTART_GO, "gate: go");
    expect_true(oc_update_restart_gate_step(&gate, 0) == OC_UPDATE_RESTART_NONE, "gate: go only once");

    /* Attached during the download: held, told once, then released. */
    oc_update_restart_gate_arm(&gate);
    expect_true(oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_HOLD_TELL, "gate: hold, tell");
    expect_true(oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_HOLD, "gate: hold quietly");
    expect_true(oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_HOLD, "gate: still held");
    expect_true(gate.due, "gate: due while held");
    expect_true(oc_update_restart_gate_step(&gate, 0) == OC_UPDATE_RESTART_GO, "gate: released");
    expect_true(!gate.due && oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_NONE, "gate: done");

    /* A second arm tells again. */
    oc_update_restart_gate_arm(&gate);
    expect_true(oc_update_restart_gate_step(&gate, 1) == OC_UPDATE_RESTART_HOLD_TELL, "gate: re-armed tells");
}

/* B-W9 (1.0.20): the Update menu always answers. */
static void test_menu_gate(void)
{
    expect_true(oc_update_menu_gate(1, 0, 0, 1) == OC_UPDATE_MENU_GO, "menu: check goes");
    expect_true(oc_update_menu_gate(1, 0, 0, 0) == OC_UPDATE_MENU_GO, "menu: options go");
    expect_true(oc_update_menu_gate(0, 0, 0, 1) == OC_UPDATE_MENU_UNAVAILABLE, "menu: check not ready");
    expect_true(oc_update_menu_gate(0, 0, 0, 0) == OC_UPDATE_MENU_UNAVAILABLE, "menu: options not ready");
    expect_true(oc_update_menu_gate(1, 1, 0, 1) == OC_UPDATE_MENU_SHOWN, "menu: progress shown (check)");
    expect_true(oc_update_menu_gate(0, 1, 1, 0) == OC_UPDATE_MENU_SHOWN, "menu: progress shown (options)");
    expect_true(oc_update_menu_gate(1, 0, 1, 1) == OC_UPDATE_MENU_RESTART_WAITS, "menu: restart waits");
    expect_true(oc_update_menu_gate(1, 0, 1, 0) == OC_UPDATE_MENU_GO, "menu: options while restart waits");
}

/* ------------------------------------------------ #97: restart arguments */

#define T97_LINE 1024U   /* NODE_COMMAND_MAX, OC_LAUNCH_ARGUMENTS_MAX */
#define T97_COMMAND (T97_LINE + 512U)
#define T97_CANARY 64U

/* Splits a line built by oc_update_node_arguments back into its words
 * (quoted, single blanks, no escapes: the builder refuses '"' and '*'). */
static int t97_split(const char *line, char words[8][1100], int max)
{
    int n = 0;
    const char *p = line;
    while (*p != '\0') {
        const char *end;
        if (n > 0) {
            if (*p != ' ') return -1;
            p++;
        }
        if (*p != '"') return -1;
        end = strchr(p + 1, '"');
        if (end == NULL || n >= max || (size_t)(end - p - 1) >= 1100U) return -1;
        memcpy(words[n], p + 1, (size_t)(end - p - 1));
        words[n][end - p - 1] = '\0';
        n++;
        p = end + 1;
    }
    return n;
}

static char *t97_fill(char *out, const char *prefix, char c, size_t total, const char *suffix)
{
    size_t p = strlen(prefix);
    size_t s = strlen(suffix);
    memcpy(out, prefix, p);
    memset(out + p, c, total - p - s);
    memcpy(out + total - s, suffix, s + 1U);
    return out;
}

static int t97_canary_intact(const char *block, size_t capacity)
{
    size_t i;
    for (i = capacity; i < capacity + T97_CANARY; i++)
        if ((unsigned char)block[i] != 0xA5U) return 0;
    return 1;
}

/* Builds into a capacity-byte area followed by canary bytes. */
static int t97_build(int argc, const char *const *argv, char *block, size_t capacity)
{
    memset(block, 0xA5, capacity + T97_CANARY);
    return oc_update_node_arguments(argc, argv, block, capacity);
}

static int t97_roundtrip(int argc, const char *const *argv, const char *line)
{
    char words[8][1100];
    int i;
    if (t97_split(line, words, 8) != argc - 1) return 0;
    for (i = 1; i < argc; i++)
        if (strcmp(words[i - 1], argv[i]) != 0) return 0;
    return 1;
}

static void test_node_restart_arguments(void)
{
    static char block[T97_COMMAND + T97_CANARY];
    char drawer[161];
    char identity[1100], credentials[1100], token[300], host[300], gateway[300];
    const char *argv[8];
    int ok;

    /* The shipped Start-OpenClawNode at the longest installer drawer
     * (OC_INSTALL_DRAWER_MAX = 160): every argument verbatim, in place. */
    t97_fill(drawer, "Work:", 'd', 160U, "");
    strcpy(identity, drawer); strcat(identity, "/OpenClaw.identity");
    strcpy(credentials, drawer); strcat(credentials, "/credentials.occr");
    strcpy(token, drawer); strcat(token, "/gateway-token");
    argv[0] = "OpenClawNode"; argv[1] = "-"; argv[2] = "18789"; argv[3] = identity;
    argv[4] = credentials; argv[5] = "local-gateway"; argv[6] = token; argv[7] = "EXEC=SAFE";
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(ok && t97_roundtrip(8, argv, block), "#97 shipped longest drawer kept verbatim");
    expect_true(t97_canary_intact(block, T97_LINE), "#97 shipped: nothing written past the line");
    /* Without EXEC= (6 arguments) likewise. */
    ok = t97_build(7, argv, block, T97_LINE);
    expect_true(ok && t97_roundtrip(7, argv, block), "#97 six arguments kept verbatim");
    {
        char command[T97_COMMAND];
        char line[T97_LINE];
        (void)oc_update_node_arguments(8, argv, line, sizeof(line));
        expect_true(oc_update_node_restart_command(drawer, OC_UPDATE_CONFIRM_SECONDS_LONGEST, line,
            command, sizeof(command)), "#97 shipped restart line fits with the longest CONFIRM=");
    }

    /* By hand at the checked limits, three 255-byte AmigaDOS paths: 1028
     * raw bytes. Before: the token path was dropped and EXEC=SAFE moved
     * into its place. Now: refused as a whole, never partially kept. */
    t97_fill(host, "", 'h', 118U, "");
    t97_fill(identity, "Work:", 'i', 255U, "");
    t97_fill(credentials, "Work:", 'c', 255U, "");
    t97_fill(gateway, "", 'g', 128U, "");
    t97_fill(token, "Work:", 't', 255U, "");
    argv[1] = host; argv[2] = "65535"; argv[3] = identity; argv[4] = credentials;
    argv[5] = gateway; argv[6] = token; argv[7] = "EXEC=SAFE";
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(!ok && block[0] == '\0', "#97 too long at the limits: refused, empty line");
    expect_true(t97_canary_intact(block, T97_LINE), "#97 limits: nothing written past the line");

    /* The crafted case: 1021 bytes after the fourth argument, then three
     * short ones; the old loop wrote one byte past the 1024-byte block. */
    argv[1] = "h"; argv[2] = "1";
    argv[3] = t97_fill(identity, "Work:", 'i', 505U, "");
    argv[4] = t97_fill(credentials, "", 'c', 503U, "");
    argv[5] = "g"; argv[6] = "t"; argv[7] = "EXEC=SAFE";
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(!ok && block[0] == '\0', "#97 crafted 1021 + 3: refused");
    expect_true(t97_canary_intact(block, T97_LINE), "#97 crafted: nothing written past the line");

    /* Exact boundary: 1023 characters fit a 1024-byte line, 1024 do not.
     * Seven quoted arguments cost 7 * 2 + 6 = 20 bytes around them. */
    argv[1] = "h"; argv[2] = "1"; argv[5] = "g"; argv[6] = "t"; argv[7] = "EXEC=SAFE";
    argv[4] = "c";
    argv[3] = t97_fill(identity, "Work:", 'i', 1023U - 20U - (1U + 1U + 1U + 1U + 1U + 9U), "");
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(ok && strlen(block) == 1023U && t97_roundtrip(8, argv, block),
        "#97 1023-byte line kept verbatim");
    expect_true(t97_canary_intact(block, T97_LINE), "#97 1023: nothing written past the line");
    argv[3] = t97_fill(identity, "Work:", 'i', 1024U - 20U - (1U + 1U + 1U + 1U + 1U + 9U), "");
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(!ok && block[0] == '\0' && t97_canary_intact(block, T97_LINE),
        "#97 1024-byte line refused");

    /* Not carried unchanged by "..." quoting: refused, not altered. */
    argv[3] = "Work:a\"b"; argv[4] = "c";
    expect_true(!t97_build(8, argv, block, T97_LINE) && block[0] == '\0', "#97 quote refused");
    argv[3] = "Work:a*Nb";
    expect_true(!t97_build(8, argv, block, T97_LINE) && block[0] == '\0', "#97 star refused");
    argv[3] = "Work:a\nb";
    expect_true(!t97_build(8, argv, block, T97_LINE) && block[0] == '\0', "#97 newline refused");
    /* Blanks and an empty argument keep their place. */
    argv[3] = "Work:My Drawer/OpenClaw.identity"; argv[5] = "";
    ok = t97_build(8, argv, block, T97_LINE);
    expect_true(ok && t97_roundtrip(8, argv, block), "#97 blank and empty argument kept in place");
    expect_true(!oc_update_node_arguments(8, argv, block, 0U), "#97 zero capacity refused");
}

static void test_node_restart_command(void)
{
    static char block[T97_COMMAND + T97_CANARY];
    char line[T97_LINE];
    char dir[300];
    const char *argv[8];
    int ok;
    argv[0] = "OpenClawNode"; argv[1] = "-"; argv[2] = "18789";
    argv[3] = "Work:AmiCrab/OpenClaw.identity"; argv[4] = "Work:AmiCrab/credentials.occr";
    argv[5] = "local-gateway"; argv[6] = "Work:AmiCrab/gateway-token"; argv[7] = "EXEC=SAFE";
    expect_true(oc_update_node_arguments(8, argv, line, sizeof(line)), "#97 short line");
    memset(block, 0xA5, sizeof(block));
    ok = oc_update_node_restart_command("Work:AmiCrab", 90UL, line, block, T97_COMMAND);
    /* Byte for byte the line 1.0.23 produced. */
    expect_true(ok && strcmp(block, "\"Work:AmiCrab/OpenClawStart\" RESTART DELAY=1 CONFIRM=90 "
        "UPDATEDIR=\"Work:AmiCrab\" \"Work:AmiCrab/OpenClawNode\" \"-\" \"18789\" "
        "\"Work:AmiCrab/OpenClaw.identity\" \"Work:AmiCrab/credentials.occr\" \"local-gateway\" "
        "\"Work:AmiCrab/gateway-token\" \"EXEC=SAFE\"") == 0, "#97 restart line unchanged");
    ok = oc_update_node_restart_command("Work:", 90UL, line, block, T97_COMMAND);
    expect_true(ok && strncmp(block, "\"Work:OpenClawStart\" RESTART DELAY=1 CONFIRM=90 UPDATEDIR=\"Work:\" "
        "\"Work:OpenClawNode\" \"-\"", 64U) == 0, "#97 volume root drawer");
    /* A 255-byte drawer with a full 1023-byte argument line does not fit
     * the 1536-byte command: refused whole, nothing past the block. */
    t97_fill(dir, "Work:", 'd', 255U, "");
    memset(line, 'x', 1023U);
    line[0] = '"'; line[1022] = '"'; line[1023] = '\0';
    memset(block, 0xA5, sizeof(block));
    ok = oc_update_node_restart_command(dir, OC_UPDATE_CONFIRM_SECONDS_LONGEST, line, block, T97_COMMAND);
    expect_true(!ok && block[0] == '\0' && t97_canary_intact(block, T97_COMMAND),
        "#97 long drawer + long line refused, nothing past the block");
    expect_true(!oc_update_node_restart_command("", 90UL, "\"-\"", block, T97_COMMAND),
        "#97 no drawer refused");
    expect_true(!oc_update_node_restart_command("Work:a\"b", 90UL, "\"-\"", block, T97_COMMAND),
        "#97 quote in drawer refused");
}

static void test_node_restart_refusal(void)
{
    oc_update_manifest manifest;
    char detail[160];
    memset(&manifest, 0, sizeof(manifest));
    manifest.restart = 1;
    detail[0] = '\0';
    expect_true(oc_update_refuse_restart(&manifest, 1, detail, sizeof(detail)) &&
        strstr(detail, "nothing was changed") != NULL, "#97 restart update refused up front");
    manifest.restart = 0;
    expect_true(!oc_update_refuse_restart(&manifest, 1, detail, sizeof(detail)),
        "#97 an update without restart is not refused");
    manifest.restart = 1;
    expect_true(!oc_update_refuse_restart(&manifest, 0, detail, sizeof(detail)),
        "#97 a ready restart line is not refused");
    expect_true(!oc_update_refuse_restart(NULL, 1, detail, sizeof(detail)), "#97 no manifest");
}

int main(void)
{
    test_happy_path();
    test_menu_gate();
    test_verify_failures();
    test_invalid_manifests();
    test_swap_rollback_everywhere();
    test_prepare_failures();
    test_pending_is_confined();
    test_join();
    test_online_scope();
    test_online_apply_and_rollback();
    test_online_interrupted_swap();
    test_online_exclusion_and_mark();
    test_replace_file();
    test_recover_settled();
    test_settled_writer_race();
    test_user_file_protection();
    test_competing_writers();
    test_prefs_lock();
    test_prefs_uncertain();
    test_command_names();
    test_watch_machine();
    test_watch_identity();
    test_watch_review4();
    test_watch_notes();
    test_restart_gate();
    test_node_restart_arguments();
    test_node_restart_command();
    test_node_restart_refusal();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_update: all tests passed\n");
    return 0;
}
