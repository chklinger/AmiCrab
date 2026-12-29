/*
 * #49 on the host: oc_credstore.c built with AmigaOS rename() semantics
 * (an existing target is refused), so the ".bak" commit of promote and
 * rotate actually runs. Chosen renames can be made to fail to leave the
 * files as an interrupted commit would. Host only (mkdtemp, mkdir).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned int shim_calls = 0U;
static unsigned long shim_fail_mask = 0UL;

/* AmigaDOS Rename(): never replaces; bit n of the mask fails call n+1. */
static int amiga_rename(const char *from, const char *to)
{
    FILE *file;
    unsigned int call;
    call = shim_calls++;
    if (call < 32U && (shim_fail_mask & (1UL << call)) != 0UL) return -1;
    file = fopen(to, "rb");
    if (file != NULL) {
        fclose(file);
        return -1;
    }
    return rename(from, to);
}

/* Second review of #49: a path held under an exclusive lock by another
   task. AmigaDOS then refuses opening (fopen fails) and deleting it
   (remove fails), and Lock() fails with ERROR_OBJECT_IN_USE - it is
   there, not missing. Up to two such paths. */
static char shim_locked[2][256];

static int shim_is_locked(const char *path)
{
    return (shim_locked[0][0] != '\0' && strcmp(path, shim_locked[0]) == 0) ||
        (shim_locked[1][0] != '\0' && strcmp(path, shim_locked[1]) == 0);
}

static void shim_lock(unsigned int slot, const char *path)
{
    if (path == NULL) shim_locked[slot][0] = '\0';
    else strcpy(shim_locked[slot], path);
}

static FILE *amiga_fopen(const char *path, const char *mode)
{
    if (shim_is_locked(path)) return NULL;
    return fopen(path, mode);
}

static int amiga_remove(const char *path)
{
    if (shim_is_locked(path)) return -1;
    return remove(path);
}

/* What Lock()/IoErr() tell oc_credstore.c: absent only when it is not
   there (a locked object is ERROR_OBJECT_IN_USE). */
int oc_credstore_amiga_missing(const char *path)
{
    FILE *file;
    if (shim_is_locked(path)) return 0;
    file = fopen(path, "rb");
    if (file == NULL) return 1;
    fclose(file);
    return 0;
}

#define OC_CREDSTORE_AMIGA_SEMANTICS 1
#define rename amiga_rename
#define fopen amiga_fopen
#define remove amiga_remove
#include "../src/oc_credstore.c"
#undef rename
#undef fopen
#undef remove

static int failures = 0;
static char prefix[160];

#include "cred117_fixtures.h"

#define GW "wss://gateway.example.net:18789#ab12cd34"
#define TR "ws"

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void at(char *output, const char *name)
{
    strcpy(output, prefix);
    strcat(output, name);
}

static int openable(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0;
    fclose(file);
    return 1;
}

static void shim_reset(unsigned long mask)
{
    shim_calls = 0U;
    shim_fail_mask = mask;
}

static int save_as(const char *path, const char *token, unsigned char kind)
{
    oc_credential credential;
    int ok;
    ok = oc_credential_set(&credential, GW, token, kind) == OC_CREDSTORE_OK &&
        oc_credential_set_transport(&credential, TR) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK;
    oc_credential_wipe(&credential);
    return ok;
}

static int holds(const char *path, const char *token, unsigned char kind)
{
    oc_credential loaded;
    int ok;
    ok = oc_credstore_load_for(path, GW, TR, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == kind && strcmp(loaded.token, token) == 0;
    oc_credential_wipe(&loaded);
    return ok;
}

static int copy_file(const char *from, const char *to)
{
    unsigned char data[OC_CREDSTORE_FILE_BYTES + 1U];
    FILE *file;
    size_t length;
    file = fopen(from, "rb");
    if (file == NULL) return 0;
    length = fread(data, 1U, sizeof(data), file);
    fclose(file);
    file = fopen(to, "wb");
    if (file == NULL) return 0;
    if (fwrite(data, 1U, length, file) != length) {
        fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static void test_commit_with_amiga_rename(void)
{
    char path[256];
    char backup[256];
    char temp[256];
    char inner[256];
    at(path, "a.cred");
    at(backup, "a.cred.bak");
    at(temp, "a.cred.tmp");

    /* The plain AmigaOS commit: old aside, new in, backup gone. */
    shim_reset(0UL);
    expect_true(save_as(path, "boot-1", OC_CREDSTORE_TOKEN_BOOTSTRAP), "bootstrap saves");
    expect_true(oc_credstore_promote(path, GW, TR, "dev-1") == OC_CREDSTORE_OK,
        "promote commits through .bak");
    expect_true(holds(path, "dev-1", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup) &&
        !openable(temp), "commit leaves only the record");

    /* The finding: a leftover .bak blocked every later commit (IO_ERROR). */
    expect_true(copy_file(path, backup), "stale .bak fixture");
    expect_true(oc_credstore_rotate(path, GW, TR, "dev-1", "dev-2") == OC_CREDSTORE_OK,
        "a stale .bak no longer blocks rotate");
    expect_true(holds(path, "dev-2", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup) &&
        !openable(temp), "rotate past a stale .bak leaves only the record");
    remove(path);
    expect_true(save_as(path, "boot-2", OC_CREDSTORE_TOKEN_BOOTSTRAP) && copy_file(path, backup),
        "bootstrap with stale .bak");
    expect_true(oc_credstore_promote(path, GW, TR, "dev-3") == OC_CREDSTORE_OK &&
        holds(path, "dev-3", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup),
        "a stale .bak no longer blocks promote");

    /* A .bak that cannot be removed still refuses, record untouched. */
    expect_true(mkdir(backup, 0700) == 0, "undeletable .bak directory");
    at(inner, "a.cred.bak/keep");
    expect_true(copy_file(path, inner), "directory not empty");
    shim_reset(0UL);
    expect_true(oc_credstore_rotate(path, GW, TR, "dev-3", "dev-4") == OC_CREDSTORE_IO_ERROR,
        "an undeletable .bak refuses the commit");
    expect_true(holds(path, "dev-3", OC_CREDSTORE_TOKEN_DEVICE) && !openable(temp),
        "refused commit keeps the record and removes the temp");
    remove(inner);
    rmdir(backup);

    /* Interrupted: the commit (3rd rename) and the rollback (4th) fail,
       leaving the committed record in .bak, the new one in .tmp and none
       at path. Re-pairing used to fail here for good. */
    remove(path);
    expect_true(save_as(path, "boot-3", OC_CREDSTORE_TOKEN_BOOTSTRAP), "bootstrap again");
    shim_reset((1UL << 2) | (1UL << 3));
    expect_true(oc_credstore_promote(path, GW, TR, "dev-5") == OC_CREDSTORE_IO_ERROR,
        "interrupted commit reports io error");
    expect_true(!openable(path) && openable(backup) && openable(temp),
        "interruption leaves .bak and .tmp, no record");
    shim_reset(0UL);
    expect_true(holds(path, "boot-3", OC_CREDSTORE_TOKEN_BOOTSTRAP) && !openable(backup),
        "load restores the committed record from .bak");
    expect_true(oc_credstore_promote(path, GW, TR, "dev-6") == OC_CREDSTORE_OK &&
        holds(path, "dev-6", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup) && !openable(temp),
        "promotion works again after recovery");

    /* Only the rename of the restore may fail: nothing is lost. */
    expect_true(rename(path, backup) == 0, "record moved aside");
    shim_reset(1UL);
    {
        oc_credential loaded;
        oc_credstore_snapshot snapshot;
        /* A valid .bak that cannot be put back: the record exists but is
           unavailable - never "missing", so nothing pairs over it. */
        expect_true(oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_IO_ERROR &&
            openable(backup), "failed restore keeps .bak and reports io error");
        shim_reset(1UL);
        oc_credstore_snapshot_take(path, &snapshot);
        expect_true(snapshot.state == OC_CREDSTORE_SNAPSHOT_UNKNOWN && openable(backup),
            "failed restore makes the snapshot unknown");
        oc_credential_wipe(&loaded);
    }
    shim_reset(0UL);
    expect_true(holds(path, "dev-6", OC_CREDSTORE_TOKEN_DEVICE), "next load restores");
    remove(path);
    remove(backup);
    remove(temp);
}

/* The independent review of #49: forgetting removed the record only, and
   the next read restored the forgotten pairing from .bak. */
static void test_forget(void)
{
    char path[256];
    char backup[256];
    char inner[256];
    oc_credential loaded;
    oc_credstore_snapshot snapshot;
    at(path, "f.cred");
    at(backup, "f.cred.bak");
    shim_reset(0UL);
    /* Backup only (interrupted commit): forget, nothing comes back. */
    expect_true(save_as(path, "dev-f", OC_CREDSTORE_TOKEN_DEVICE) &&
        rename(path, backup) == 0, "backup-only fixture");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !openable(backup) &&
        !openable(path), "forget removes a lone .bak");
    expect_true(oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "a forgotten backup-only pairing stays forgotten");
    oc_credstore_snapshot_take(path, &snapshot);
    expect_true(snapshot.state == OC_CREDSTORE_SNAPSHOT_ABSENT, "snapshot sees it absent");
    /* Record and stale .bak. */
    expect_true(save_as(path, "dev-g", OC_CREDSTORE_TOKEN_DEVICE) && copy_file(path, backup),
        "record and .bak fixture");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !openable(path) &&
        !openable(backup) &&
        oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "forget removes record and .bak");
    /* A .bak that cannot be removed: fail closed, record left alone. */
    expect_true(save_as(path, "dev-h", OC_CREDSTORE_TOKEN_DEVICE) && mkdir(backup, 0700) == 0,
        "undeletable .bak fixture");
    at(inner, "f.cred.bak/keep");
    expect_true(copy_file(path, inner), "directory not empty");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_IO_ERROR &&
        holds(path, "dev-h", OC_CREDSTORE_TOKEN_DEVICE), "undeletable .bak fails closed");
    remove(inner);
    rmdir(backup);
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !openable(path),
        "forget then succeeds");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK, "forget of nothing is ok");
    expect_true(oc_credstore_forget("") == OC_CREDSTORE_INVALID_ARGUMENT,
        "forget rejects an empty path");
    oc_credential_wipe(&loaded);
}

/* Second review of #49: an exclusively locked .bak or record (remove and
   read fail together) is never taken for missing. */
static void test_locked_files(void)
{
    char path[256];
    char backup[256];
    oc_credential loaded;
    oc_credential fresh;
    oc_credstore_snapshot snapshot;
    oc_credstore_snapshot absent;
    at(path, "l.cred");
    at(backup, "l.cred.bak");
    shim_reset(0UL);
    expect_true(oc_credential_set(&fresh, GW, "dev-new", OC_CREDSTORE_TOKEN_DEVICE) ==
        OC_CREDSTORE_OK && oc_credential_set_transport(&fresh, TR) == OC_CREDSTORE_OK,
        "locked: fresh credential");

    /* Record and a locked .bak: forget fails closed, the record stays. */
    expect_true(save_as(path, "dev-l", OC_CREDSTORE_TOKEN_DEVICE) && copy_file(path, backup),
        "locked: record and .bak");
    shim_lock(0U, backup);
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_IO_ERROR,
        "a locked .bak fails forget");
    shim_lock(0U, NULL);
    expect_true(openable(path) && openable(backup) &&
        holds(path, "dev-l", OC_CREDSTORE_TOKEN_DEVICE),
        "the record is not deleted while the .bak stays");

    /* Locked record: forget, load, snapshot and install_if fail closed. */
    shim_lock(0U, path);
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_IO_ERROR,
        "a locked record fails forget");
    expect_true(oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_IO_ERROR,
        "a locked record is io error, not missing");
    oc_credstore_snapshot_take(path, &snapshot);
    expect_true(snapshot.state == OC_CREDSTORE_SNAPSHOT_UNKNOWN, "locked record: unknown");
    oc_credstore_snapshot_wipe(&snapshot);
    expect_true(oc_credstore_install(path, &fresh) == OC_CREDSTORE_IO_ERROR,
        "install never pairs over a locked record");
    shim_lock(0U, NULL);
    /* The unlocked stale .bak went first (by design); the record stays. */
    expect_true(holds(path, "dev-l", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup),
        "locked record untouched, nothing to restore it over");

    /* Backup only, the .bak locked: nothing is missing either. */
    expect_true(rename(path, backup) == 0, "backup-only fixture");
    oc_credstore_snapshot_take(path, &absent);
    expect_true(absent.state == OC_CREDSTORE_SNAPSHOT_PRESENT && !openable(backup),
        "fixture: snapshot restores the .bak");
    oc_credstore_snapshot_wipe(&absent);
    expect_true(rename(path, backup) == 0, "backup-only again");
    shim_lock(0U, backup);
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_IO_ERROR,
        "forget fails while the lone .bak is locked");
    expect_true(oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_IO_ERROR,
        "a locked lone .bak is io error, not missing");
    oc_credstore_snapshot_take(path, &snapshot);
    expect_true(snapshot.state == OC_CREDSTORE_SNAPSHOT_UNKNOWN,
        "a locked lone .bak makes the snapshot unknown");
    oc_credstore_snapshot_wipe(&snapshot);
    expect_true(oc_credstore_install(path, &fresh) == OC_CREDSTORE_IO_ERROR && !openable(path),
        "install never pairs beside a locked lone .bak");
    shim_lock(0U, NULL);
    /* An absent snapshot taken before; then the .bak is locked. */
    memset(&absent, 0, sizeof(absent));
    absent.state = OC_CREDSTORE_SNAPSHOT_ABSENT;
    shim_lock(0U, backup);
    expect_true(oc_credstore_install_if(path, &fresh, &absent) == OC_CREDSTORE_STATE_INVALID &&
        !openable(path), "install_if refuses on an absent snapshot with a locked .bak");
    shim_lock(0U, NULL);
    expect_true(holds(path, "dev-l", OC_CREDSTORE_TOKEN_DEVICE),
        "unlocked, the committed record comes back");

    /* Both locked: forget touches nothing. */
    expect_true(copy_file(path, backup), "both present");
    shim_lock(0U, path);
    shim_lock(1U, backup);
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_IO_ERROR, "both locked: forget fails");
    shim_lock(0U, NULL);
    shim_lock(1U, NULL);
    expect_true(openable(path) && openable(backup), "both locked: both kept");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !openable(path) &&
        !openable(backup) && oc_credstore_load(path, GW, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "unlocked, forget clears and nothing comes back");
    oc_credential_wipe(&fresh);
    oc_credential_wipe(&loaded);
}

/* install_if decides on the state every read sees: a pending pairing
   chosen while nothing was stored is stale once a committed .bak is the
   record again. */
static void test_snapshot_backup_only(void)
{
    char path[256];
    char backup[256];
    oc_credstore_snapshot absent;
    oc_credential fresh;
    at(path, "s.cred");
    at(backup, "s.cred.bak");
    shim_reset(0UL);
    oc_credstore_snapshot_take(path, &absent);
    expect_true(absent.state == OC_CREDSTORE_SNAPSHOT_ABSENT, "nothing stored");
    expect_true(save_as(path, "dev-s", OC_CREDSTORE_TOKEN_DEVICE) && rename(path, backup) == 0,
        "backup-only after the snapshot");
    expect_true(oc_credential_set(&fresh, GW, "dev-new", OC_CREDSTORE_TOKEN_DEVICE) ==
        OC_CREDSTORE_OK && oc_credential_set_transport(&fresh, TR) == OC_CREDSTORE_OK,
        "fresh credential");
    expect_true(oc_credstore_install_if(path, &fresh, &absent) == OC_CREDSTORE_STATE_INVALID,
        "install_if refuses: the .bak is the record");
    expect_true(holds(path, "dev-s", OC_CREDSTORE_TOKEN_DEVICE) && !openable(backup),
        "the committed record was restored, not displaced");
    oc_credential_wipe(&fresh);
    oc_credstore_snapshot_wipe(&absent);
    (void)oc_credstore_forget(path);
}

/* #117 with AmigaOS semantics: the adoption is committed by a rename that
 * never replaces; an interrupted promote of an adopted 1.0.20 record
 * leaves it usable; a locked or damaged adoption refuses, nothing is
 * replaced and the record stays. */
static void put_bytes(const char *path, const unsigned char *data, size_t length)
{
    FILE *file = fopen(path, "wb");
    expect_true(file != NULL && fwrite(data, 1U, length, file) == length, "put fixture");
    if (file != NULL) fclose(file);
}

static int same_as(const char *path, const unsigned char *data, size_t length)
{
    unsigned char buffer[OC_CREDSTORE_FILE_BYTES + 1U];
    size_t got;
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0;
    got = fread(buffer, 1U, sizeof(buffer), file);
    fclose(file);
    return got == length && memcmp(buffer, data, length) == 0;
}

static oc_credstore_result adopt_ws(const char *path)
{
    const char *list[1];
    list[0] = "ws";
    return oc_credstore_adopt(path, "192.0.2.10:18789", list, 1U, 1);
}

static void test_adopt_amiga(void)
{
    char path[256];
    char adp[256];
    char backup[256];
    oc_credential c;
    at(path, "v1.cred");
    at(adp, "v1.cred.adp");
    at(backup, "v1.cred.bak");
    shim_reset(0UL);
    put_bytes(path, fx_chat1_bootstrap_v1, sizeof(fx_chat1_bootstrap_v1));
    expect_true(adopt_ws(path) == OC_CREDSTORE_OK &&
        openable(adp), "adopted with AmigaOS rename");
    expect_true(adopt_ws(path) == OC_CREDSTORE_OK,
        "again: unchanged");
    /* promote: old to .bak (1), temp to record (2) fails, .bak back (3). */
    shim_reset(1UL << 2);
    expect_true(oc_credstore_promote(path, "192.0.2.10:18789", "ws", "dev") ==
        OC_CREDSTORE_IO_ERROR, "interrupted promote");
    shim_reset(0UL);
    expect_true(same_as(path, fx_chat1_bootstrap_v1, sizeof(fx_chat1_bootstrap_v1)) &&
        openable(adp), "the 1.0.20 record and its adoption stay");
    expect_true(oc_credstore_load_for(path, "192.0.2.10:18789", "ws", &c) == OC_CREDSTORE_OK,
        "still usable");
    oc_credential_wipe(&c);
    expect_true(oc_credstore_promote(path, "192.0.2.10:18789", "ws", "dev") ==
        OC_CREDSTORE_OK && !openable(adp) && !openable(backup), "promote: v2, adoption gone");
    (void)oc_credstore_forget(path);

    put_bytes(path, fx_chat1_v1, sizeof(fx_chat1_v1));
    put_bytes(adp, fx_chat1_v1, 10U);
    shim_lock(0U, adp);
    expect_true(adopt_ws(path) == OC_CREDSTORE_STATE_INVALID,
        "a locked adoption name refuses");
    shim_lock(0U, NULL);
    expect_true(same_as(path, fx_chat1_v1, sizeof(fx_chat1_v1)), "record untouched");
    expect_true(adopt_ws(path) == OC_CREDSTORE_STATE_INVALID,
        "unlocked: the damaged one is never replaced");
    expect_true(same_as(adp, fx_chat1_v1, 10U), "damaged adoption left as it is");
    (void)oc_credstore_forget(path);
}

int main(void)
{
    const char *base = getenv("TMPDIR");
    if (base == NULL || base[0] == '\0' || strlen(base) + 40U > sizeof(prefix)) {
        fprintf(stderr, "FAIL: TMPDIR\n");
        return 1;
    }
    strcpy(prefix, base);
    if (prefix[strlen(prefix) - 1U] != '/') strcat(prefix, "/");
    strcat(prefix, "oc-credstore-amiga-XXXXXX");
    if (mkdtemp(prefix) == NULL) {
        fprintf(stderr, "FAIL: mkdtemp\n");
        return 1;
    }
    strcat(prefix, "/");
    test_commit_with_amiga_rename();
    test_forget();
    test_snapshot_backup_only();
    test_locked_files();
    test_adopt_amiga();
    prefix[strlen(prefix) - 1U] = '\0';
    rmdir(prefix);
    if (failures != 0) {
        fprintf(stderr, "%d credstore amiga-rename test failure(s)\n", failures);
        return 1;
    }
    printf("credstore amiga-rename tests passed\n");
    return 0;
}
