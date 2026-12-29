#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_token_store.h"

/*
 * #4/#5 review of the pending token files on disk (oc_token_store.h), on
 * an in-memory file system (no host files, no fixed temporary names) that
 * fails any single write, rename or removal on request:
 *
 *  - rollback: the old name never holds a bound line, older readers
 *    find no foreign token; the installer's and older files are migrated;
 *  - every primitive runs under the lock (the node and the chat's Save
 *    are serialised), and every operation releases it;
 *  - .bak recovery, and no recovery brings back a spent token;
 *  - no loss: whichever single step fails, every other binding's token
 *    is still there, and a reported success is on disk;
 *  - legacy duplicates, take (the node), forget, names FFS would cut.
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

#define A "a:1#ws"
#define B "b:2#ws"
#define C "c:3#ws"
#define PATH "Work:AmiCrab/OpenClaw.token.2"
#define STORE PATH ".bind"
#define FILES_MAX 16U
#define DATA_MAX (OC_TOKEN_FILE_CAPACITY + 64U)

typedef struct fake_file {
    int used;
    char name[OC_TOKEN_STORE_PATH_MAX + 32U];
    char data[DATA_MAX];
    size_t length;
    /* read fails (an I/O error) */
    int broken;
} fake_file;

/* exists answers -1 (in use, I/O error) for this name. */
static char uncertain_name[OC_TOKEN_STORE_PATH_MAX + 32U];

typedef struct fake_fs {
    fake_file files[FILES_MAX];
    int locked;
    int lock_refused;
    /* The n-th write/rename/remove fails (0 = the first); -1: none. */
    long fail_at;
    long steps;
    unsigned int unlocked_calls;
    unsigned int locks;
    /* Every call of lock, granted or not (a busy lock is asked once). */
    unsigned int lock_calls;
} fake_fs;

static fake_fs fs;

static fake_file *lookup(const char *name)
{
    unsigned int i;
    for (i = 0U; i < FILES_MAX; i++)
        if (fs.files[i].used && strcmp(fs.files[i].name, name) == 0) return &fs.files[i];
    return NULL;
}

static void note_call(void)
{
    if (!fs.locked) fs.unlocked_calls++;
}

static int step_fails(void)
{
    long step;
    step = fs.steps++;
    return fs.fail_at >= 0 && step == fs.fail_at;
}

static int fake_lock(void *user)
{
    (void)user;
    fs.lock_calls++;
    if (fs.lock_refused) return 0;
    /* Not reentrant: a nested take would show here. */
    if (fs.locked) {
        fs.unlocked_calls += 1000U;
        return 0;
    }
    fs.locked = 1;
    fs.locks++;
    return 1;
}

static void fake_unlock(void *user)
{
    (void)user;
    if (!fs.locked) fs.unlocked_calls += 1000U;
    fs.locked = 0;
}

static int fake_exists(void *user, const char *path)
{
    (void)user;
    note_call();
    if (uncertain_name[0] != '\0' && strcmp(path, uncertain_name) == 0) return -1;
    return lookup(path) != NULL;
}

static int fake_read(void *user, const char *path, char *data, size_t capacity, size_t *length)
{
    fake_file *file;
    (void)user;
    note_call();
    *length = 0U;
    file = lookup(path);
    if (file == NULL) return 0;
    if (file->broken || file->length > capacity - 1U) return -1;
    memcpy(data, file->data, file->length);
    data[file->length] = '\0';
    *length = file->length;
    return 1;
}

static void put_file(const char *name, const char *data)
{
    fake_file *file;
    unsigned int i;
    file = lookup(name);
    for (i = 0U; file == NULL && i < FILES_MAX; i++)
        if (!fs.files[i].used) file = &fs.files[i];
    if (file == NULL) return;
    memset(file, 0, sizeof(*file));
    file->used = 1;
    strcpy(file->name, name);
    file->length = strlen(data);
    memcpy(file->data, data, file->length);
}

static int fake_write(void *user, const char *path, const char *data, size_t length)
{
    fake_file *file;
    unsigned int i;
    (void)user;
    note_call();
    if (step_fails()) {
        /* A torn write leaves part of the new file behind. */
        file = lookup(path);
        for (i = 0U; file == NULL && i < FILES_MAX; i++)
            if (!fs.files[i].used) file = &fs.files[i];
        if (file != NULL) {
            memset(file, 0, sizeof(*file));
            file->used = 1;
            strcpy(file->name, path);
            file->length = length / 2U;
            memcpy(file->data, data, file->length);
        }
        return 0;
    }
    if (length >= DATA_MAX) return 0;
    file = lookup(path);
    for (i = 0U; file == NULL && i < FILES_MAX; i++)
        if (!fs.files[i].used) file = &fs.files[i];
    if (file == NULL) return 0;
    memset(file, 0, sizeof(*file));
    file->used = 1;
    strcpy(file->name, path);
    memcpy(file->data, data, length);
    file->length = length;
    return 1;
}

static int fake_rename(void *user, const char *from, const char *to)
{
    fake_file *file;
    (void)user;
    note_call();
    if (step_fails()) return 0;
    file = lookup(from);
    if (file == NULL || lookup(to) != NULL) return 0;
    strcpy(file->name, to);
    return 1;
}

static int fake_remove(void *user, const char *path)
{
    fake_file *file;
    (void)user;
    note_call();
    file = lookup(path);
    if (file == NULL) return 1;
    if (step_fails()) return 0;
    memset(file, 0, sizeof(*file));
    return 1;
}

static oc_token_store_ops ops;
static char token[OC_CREDSTORE_TOKEN_CAPACITY];

static void reset(void)
{
    memset(&fs, 0, sizeof(fs));
    uncertain_name[0] = '\0';
    fs.fail_at = -1;
    memset(&ops, 0, sizeof(ops));
    ops.lock = fake_lock;
    ops.unlock = fake_unlock;
    ops.exists = fake_exists;
    ops.read = fake_read;
    ops.write = fake_write;
    ops.rename = fake_rename;
    ops.remove = fake_remove;
    ops.name_max = 30U;
}

static const char *content(const char *name)
{
    fake_file *file;
    static char text[DATA_MAX + 1U];
    file = lookup(name);
    if (file == NULL) return NULL;
    memcpy(text, file->data, file->length);
    text[file->length] = '\0';
    return text;
}

static int has(const char *name)
{
    return lookup(name) != NULL;
}

/* Whether any file at all still holds value (spent tokens must not),
 * once the next operation tidied up what a failed last step left. */
static int anywhere(const char *value)
{
    unsigned int i;
    size_t length;
    size_t at;
    (void)oc_token_store_find(&ops, PATH, A, 0, token, sizeof(token));
    length = strlen(value);
    for (i = 0U; i < FILES_MAX; i++) {
        if (!fs.files[i].used || fs.files[i].length < length) continue;
        for (at = 0U; at + length <= fs.files[i].length; at++)
            if (memcmp(fs.files[i].data + at, value, length) == 0) return 1;
    }
    return 0;
}

static int finds(const char *binding, int allow_legacy, const char *expected)
{
    oc_token_match match;
    match = oc_token_store_find(&ops, PATH, binding, allow_legacy, token, sizeof(token));
    if (expected == NULL) return match == OC_TOKEN_NONE && token[0] == '\0';
    return match != OC_TOKEN_NONE && strcmp(token, expected) == 0;
}

/* Older readers take the first line of PATH as the token. */
static int old_reader_safe(void)
{
    const char *text;
    text = content(PATH);
    return text == NULL || strncmp(text, "BIND ", 5U) != 0;
}

static void test_migration(void)
{
    reset();
    /* The installer's (or an older version's) one-line file. */
    put_file(PATH, "pkg-token\r\n");
    CHECK(finds(A, 1, "pkg-token"));
    CHECK(!has(PATH));
    CHECK(strcmp(content(STORE), "pkg-token\n") == 0);
    CHECK(finds(A, 0, NULL));
    /* Bound to its owner, then typed for another: never in PATH. */
    CHECK(oc_token_store_bind(&ops, PATH, A) == OC_TOKEN_STORE_OK);
    CHECK(oc_token_store_put(&ops, PATH, B, "tok-b") == OC_TOKEN_STORE_OK);
    CHECK(strcmp(content(STORE), "BIND a:1#ws pkg-token\nBIND b:2#ws tok-b\n") == 0);
    CHECK(old_reader_safe());
    CHECK(!has(PATH));
    /* The unreleased interim build wrote "BIND host:port token" into
     * PATH: moved out of the old readers' way, kept but never used. */
    reset();
    put_file(PATH, "BIND a:1 interim\n");
    put_file(PATH ".bak", "stale-older\n");
    CHECK(finds(A, 1, NULL));
    CHECK(!has(PATH));
    CHECK(!has(PATH ".bak"));
    CHECK(old_reader_safe());
    CHECK(strcmp(content(STORE), "BIND a:1 interim\n") == 0);
    /* A downgrade wrote PATH again (an older version, a new install):
     * joined, without duplicates of what the store has. */
    put_file(PATH, "interim\nfresh\n");
    CHECK(finds(A, 1, "fresh"));
    CHECK(strcmp(content(STORE), "BIND a:1 interim\nfresh\n") == 0);
    CHECK(!has(PATH));
    /* An interrupted migration (store written, PATH left) is redone. */
    put_file(PATH, "fresh\n");
    CHECK(oc_token_store_put(&ops, PATH, C, "tok-c") == OC_TOKEN_STORE_OK);
    CHECK(strcmp(content(STORE), "BIND a:1 interim\nfresh\nBIND c:3#ws tok-c\n") == 0);
    CHECK(!has(PATH));
    /* An old writer stopped between its renames: PATH.bak is PATH. */
    reset();
    put_file(PATH ".bak", "from-backup\n");
    CHECK(finds(A, 1, "from-backup"));
    CHECK(!has(PATH ".bak"));
    CHECK(!has(PATH));
    CHECK(fs.unlocked_calls == 0U);
}

static void test_recovery(void)
{
    reset();
    /* Interrupted between the store's two renames. */
    put_file(STORE ".bak", "BIND a:1#ws tok-a\n");
    put_file(STORE ".tmp", "BIND a:1#ws to");
    CHECK(finds(A, 0, "tok-a"));
    CHECK(has(STORE));
    CHECK(!has(STORE ".bak"));
    /* A backup left next to its complete target is not used. */
    put_file(STORE ".bak", "BIND a:1#ws older\n");
    CHECK(finds(A, 0, "tok-a"));
    /* ... and is gone with the next write. */
    CHECK(oc_token_store_put(&ops, PATH, B, "tok-b") == OC_TOKEN_STORE_OK);
    CHECK(!has(STORE ".bak"));
    CHECK(!has(STORE ".tmp"));
    /* A removal never leaves a backup that would bring a token back. */
    put_file(STORE ".bak", "BIND a:1#ws older\n");
    CHECK(oc_token_store_keep(&ops, PATH, NULL, 0) == OC_TOKEN_STORE_OK);
    CHECK(!has(STORE));
    CHECK(!has(STORE ".bak"));
    CHECK(finds(A, 1, NULL));
    /* Recovery that fails changes nothing and finds nothing. */
    reset();
    put_file(STORE ".bak", "BIND a:1#ws tok-a\n");
    fs.fail_at = 0;
    CHECK(finds(A, 0, NULL));
    fs.steps = 0;
    CHECK(oc_token_store_put(&ops, PATH, B, "tok-b") == OC_TOKEN_STORE_IO_ERROR);
    CHECK(content(STORE ".bak") != NULL);
    fs.fail_at = -1;
    CHECK(content(STORE ".bak") != NULL &&
        strcmp(content(STORE ".bak"), "BIND a:1#ws tok-a\n") == 0);
    CHECK(finds(A, 0, "tok-a"));
}

/* A file system with several bindings, an unbound token in the old name
 * and leftovers. */
static void populate(void)
{
    reset();
    put_file(STORE, "BIND a:1#ws tok-a\nBIND b:2#ws tok-b\n");
    put_file(PATH, "pkg\n");
    put_file(STORE ".tmp", "BIND junk");
}

/* What may never go missing whatever fails: the other bindings' tokens. */
static int others_intact(void)
{
    return finds(B, 0, "tok-b");
}

static void test_faults(void)
{
    long k;
    long total;
    oc_token_store_result result;
    /* Count the steps of a fault-free run of each operation. */
    for (k = 0; k < 64; k++) {
        /* put a new binding */
        populate();
        fs.fail_at = k;
        result = oc_token_store_put(&ops, PATH, C, "tok-c");
        total = fs.steps;
        fs.fail_at = -1;
        CHECK(fs.unlocked_calls == 0U && !fs.locked);
        CHECK(others_intact());
        CHECK(finds(A, 0, "tok-a"));
        if (result == OC_TOKEN_STORE_OK) CHECK(finds(C, 0, "tok-c"));
        CHECK(finds(C, 1, "tok-c") || finds(C, 1, "pkg"));
        CHECK(old_reader_safe());
        /* consume a's token */
        populate();
        fs.fail_at = k;
        result = oc_token_store_consume(&ops, PATH, A, "tok-a");
        fs.fail_at = -1;
        CHECK(fs.unlocked_calls == 0U && !fs.locked);
        CHECK(others_intact());
        if (result == OC_TOKEN_STORE_OK) {
            CHECK(finds(A, 0, NULL));
            CHECK(!anywhere("tok-a"));
        } else {
            CHECK(finds(A, 0, "tok-a"));
        }
        CHECK(old_reader_safe());
        /* consume the unbound token a first pairing used: a failure at
         * the old file's removal must not let it come back later. */
        populate();
        fs.fail_at = k;
        result = oc_token_store_consume(&ops, PATH, C, "pkg");
        fs.fail_at = -1;
        CHECK(fs.unlocked_calls == 0U && !fs.locked);
        CHECK(others_intact());
        if (result == OC_TOKEN_STORE_OK) {
            CHECK(!anywhere("pkg"));
            CHECK(finds(C, 1, NULL));
        } else {
            CHECK(finds(C, 1, "pkg"));
            /* Retried without a fault, it is spent for good. */
            CHECK(oc_token_store_consume(&ops, PATH, C, "pkg") == OC_TOKEN_STORE_OK);
            CHECK(!anywhere("pkg"));
        }
        CHECK(finds(A, 0, "tok-a"));
        /* forget a */
        populate();
        fs.fail_at = k;
        result = oc_token_store_forget(&ops, PATH, A);
        fs.fail_at = -1;
        CHECK(others_intact());
        if (result == OC_TOKEN_STORE_OK) {
            CHECK(!anywhere("tok-a"));
            CHECK(!anywhere("pkg"));
        } else {
            CHECK(finds(A, 0, "tok-a"));
        }
        /* Speichern for a only */
        populate();
        fs.fail_at = k;
        result = oc_token_store_keep(&ops, PATH, A, 0);
        fs.fail_at = -1;
        CHECK(finds(A, 0, "tok-a"));
        if (result == OC_TOKEN_STORE_OK) CHECK(finds(B, 0, NULL));
        else CHECK(others_intact());
        if (total < k) break;
    }
    CHECK(k < 64);
}

typedef struct accept_state {
    int calls;
    int answer;
    int locked;
    char seen[OC_CREDSTORE_TOKEN_CAPACITY];
} accept_state;

static int accept_token(void *user, const char *value)
{
    accept_state *state;
    state = (accept_state *)user;
    state->calls++;
    state->locked = fs.locked;
    strcpy(state->seen, value);
    return state->answer;
}

/* The node's start (review: Node vs Chat Save). */
static void test_take(void)
{
    accept_state state;
    long k;
    oc_token_store_result result;
    /* The chat's Save bound a token for the node's connection next to
     * another one; the installer's unbound copy is there too. */
    reset();
    put_file(STORE, "BIND b:2#ws tok-b\nBIND a:1#ws tok-a\n");
    put_file(PATH, "pkg\n");
    memset(&state, 0, sizeof(state));
    state.answer = 1;
    CHECK(oc_token_store_take(&ops, PATH, A, 1, accept_token, &state) == OC_TOKEN_STORE_OK);
    CHECK(state.calls == 1 && state.locked);
    CHECK(strcmp(state.seen, "tok-a") == 0);
    CHECK(!anywhere("tok-a"));
    CHECK(finds(B, 0, "tok-b"));
    CHECK(finds(C, 1, "pkg"));
    CHECK(fs.unlocked_calls == 0U && !fs.locked);
    /* Then the unbound one; refused: nothing changes. */
    memset(&state, 0, sizeof(state));
    CHECK(oc_token_store_take(&ops, PATH, A, 1, accept_token, &state) == OC_TOKEN_STORE_REFUSED);
    CHECK(strcmp(state.seen, "pkg") == 0);
    CHECK(finds(A, 1, "pkg"));
    /* Not for this connection: kept, accept never called. */
    memset(&state, 0, sizeof(state));
    state.answer = 1;
    CHECK(oc_token_store_take(&ops, PATH, A, 0, accept_token, &state) ==
        OC_TOKEN_STORE_NOT_FOUND);
    CHECK(state.calls == 0);
    CHECK(oc_token_store_take(&ops, PATH, "a:1", 1, accept_token, &state) ==
        OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_take(&ops, PATH, A, 1, NULL, &state) == OC_TOKEN_STORE_INVALID);
    /* Lost update of the old node (read, chat writes, node rewrites the
     * old text): with one hold of the lock per operation the chat's
     * later put is always on top of the node's consumption. */
    CHECK(oc_token_store_take(&ops, PATH, A, 1, accept_token, &state) == OC_TOKEN_STORE_OK);
    CHECK(oc_token_store_put(&ops, PATH, A, "typed-later") == OC_TOKEN_STORE_OK);
    CHECK(finds(A, 0, "typed-later"));
    CHECK(finds(B, 0, "tok-b"));
    CHECK(fs.locks >= 5U && fs.unlocked_calls == 0U);
    /* Any single fault: the credential may be stored with the token
     * still in the file (the next start forgets it), never another
     * binding's token lost; refused accept never consumes. */
    for (k = 0; k < 32; k++) {
        reset();
        put_file(STORE, "BIND b:2#ws tok-b\nBIND a:1#ws tok-a\n");
        put_file(PATH, "pkg\n");
        memset(&state, 0, sizeof(state));
        state.answer = 1;
        fs.fail_at = k;
        result = oc_token_store_take(&ops, PATH, A, 1, accept_token, &state);
        fs.fail_at = -1;
        CHECK(finds(B, 0, "tok-b"));
        CHECK(fs.unlocked_calls == 0U && !fs.locked);
        if (result == OC_TOKEN_STORE_OK) {
            CHECK(state.calls == 1);
            CHECK(!anywhere("tok-a"));
        } else {
            CHECK(finds(A, 0, "tok-a"));
            if (state.calls == 0) CHECK(result != OC_TOKEN_STORE_NOT_FOUND);
        }
        CHECK(old_reader_safe());
    }
}

static void test_fail_closed(void)
{
    char oversized[DATA_MAX];
    reset();
    /* Busy lock. */
    put_file(STORE, "BIND a:1#ws tok-a\n");
    fs.lock_refused = 1;
    CHECK(finds(A, 0, NULL));
    CHECK(oc_token_store_put(&ops, PATH, A, "x") == OC_TOKEN_STORE_BUSY);
    CHECK(oc_token_store_keep(&ops, PATH, NULL, 0) == OC_TOKEN_STORE_BUSY);
    fs.lock_refused = 0;
    CHECK(finds(A, 0, "tok-a"));
    /* Unreadable store, unreadable old file. */
    lookup(STORE)->broken = 1;
    CHECK(finds(A, 0, NULL));
    CHECK(oc_token_store_keep(&ops, PATH, NULL, 0) == OC_TOKEN_STORE_INVALID);
    CHECK(has(STORE));
    lookup(STORE)->broken = 0;
    put_file(PATH, "pkg\n");
    lookup(PATH)->broken = 1;
    CHECK(oc_token_store_forget(&ops, PATH, A) == OC_TOKEN_STORE_INVALID);
    CHECK(has(PATH) && has(STORE));
    lookup(PATH)->broken = 0;
    /* Oversized. */
    memset(oversized, 'x', sizeof(oversized) - 1U);
    oversized[sizeof(oversized) - 1U] = '\0';
    oversized[OC_TOKEN_FILE_CAPACITY] = '\0';
    put_file(STORE, oversized);
    CHECK(finds(A, 1, NULL));
    CHECK(oc_token_store_put(&ops, PATH, A, "x") == OC_TOKEN_STORE_INVALID);
    CHECK(strlen(content(STORE)) == OC_TOKEN_FILE_CAPACITY);
    /* Names FFS would cut (the store's backup would be the store). */
    reset();
    put_file("PROGDIR:abcdefghijklmnopqrstuvw", "pkg\n");
    CHECK(oc_token_store_put(&ops, "PROGDIR:abcdefghijklmnopqrstuvw", A, "x") ==
        OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_find(&ops, "PROGDIR:abcdefghijklmnopqrstuvw", A, 1, token,
        sizeof(token)) == OC_TOKEN_NONE);
    CHECK(strcmp(content("PROGDIR:abcdefghijklmnopqrstuvw"), "pkg\n") == 0);
    CHECK(oc_token_store_put(&ops, "PROGDIR:abcdefghijklmnopqrstu", A, "x") ==
        OC_TOKEN_STORE_OK);
    CHECK(oc_token_store_put(&ops, "", A, "x") == OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_put(&ops, NULL, A, "x") == OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_put(NULL, PATH, A, "x") == OC_TOKEN_STORE_INVALID);
    /* Invalid bindings never reach the files. */
    CHECK(oc_token_store_put(&ops, PATH, "a:1", "x") == OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_put(&ops, PATH, A, "x y") == OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_bind(&ops, PATH, "a:1") == OC_TOKEN_STORE_INVALID);
    CHECK(oc_token_store_keep(&ops, PATH, "a:1", 0) == OC_TOKEN_STORE_INVALID);
    CHECK(!has(STORE));
    /* A full store cannot take the old file: both stay, nothing found. */
    reset();
    put_file(STORE, "BIND g0:1#ws t\nBIND g1:1#ws t\nBIND g2:1#ws t\nBIND g3:1#ws t\n"
        "BIND g4:1#ws t\nBIND g5:1#ws t\nBIND g6:1#ws t\nBIND g7:1#ws t\n");
    put_file(PATH, "pkg\n");
    CHECK(oc_token_store_put(&ops, PATH, "g0:1#ws", "u") == OC_TOKEN_STORE_INVALID);
    CHECK(finds("g0:1#ws", 0, NULL));
    CHECK(has(PATH));
    CHECK(fs.unlocked_calls == 0U && !fs.locked);
}

/* A migration that cannot be written: find still sees the merged view,
 * a change waits until it is on disk. */
static void test_lenient_find(void)
{
    reset();
    put_file(PATH, "pkg\n");
    fs.fail_at = 0;
    CHECK(finds(A, 1, "pkg"));
    fs.fail_at = -1;
    CHECK(has(PATH));
    CHECK(old_reader_safe());
    /* The store was written but the old file could not be removed. */
    reset();
    put_file(PATH, "pkg\n");
    fs.fail_at = 2;
    CHECK(finds(A, 1, "pkg"));
    CHECK(has(STORE));
    fs.steps = 0;
    fs.fail_at = 0;
    CHECK(oc_token_store_consume(&ops, PATH, A, "pkg") == OC_TOKEN_STORE_IO_ERROR);
    fs.fail_at = -1;
    CHECK(finds(A, 1, "pkg"));
    CHECK(oc_token_store_consume(&ops, PATH, A, "pkg") == OC_TOKEN_STORE_OK);
    CHECK(!anywhere("pkg"));
}

/* Review: an existence that cannot be told fails closed. */
static void test_uncertain_exists(void)
{
    /* The store's own name: no recovery, no read, no change. */
    reset();
    put_file(STORE ".bak", "BIND a:1#ws tok-a\n");
    strcpy(uncertain_name, STORE);
    CHECK(finds(A, 0, NULL));
    CHECK(oc_token_store_put(&ops, PATH, B, "tok-b") == OC_TOKEN_STORE_IO_ERROR);
    CHECK(oc_token_store_keep(&ops, PATH, NULL, 0) == OC_TOKEN_STORE_IO_ERROR);
    CHECK(has(STORE ".bak") && !has(STORE));
    uncertain_name[0] = '\0';
    CHECK(finds(A, 0, "tok-a"));
    /* The backup's: nothing is decided either. */
    reset();
    put_file(STORE ".bak", "BIND a:1#ws tok-a\n");
    strcpy(uncertain_name, STORE ".bak");
    CHECK(oc_token_store_put(&ops, PATH, B, "tok-b") == OC_TOKEN_STORE_IO_ERROR);
    CHECK(has(STORE ".bak") && !has(STORE));
    /* The old name's, during migration. */
    reset();
    put_file(PATH, "pkg\n");
    strcpy(uncertain_name, PATH);
    CHECK(oc_token_store_consume(&ops, PATH, A, "pkg") == OC_TOKEN_STORE_IO_ERROR);
    CHECK(has(PATH));
    uncertain_name[0] = '\0';
    CHECK(oc_token_store_consume(&ops, PATH, A, "pkg") == OC_TOKEN_STORE_OK);
    CHECK(!anywhere("pkg"));
    /* The store exists but cannot be told while rewriting: unchanged. */
    reset();
    put_file(STORE, "BIND a:1#ws tok-a\n");
    strcpy(uncertain_name, STORE);
    CHECK(oc_token_store_consume(&ops, PATH, A, "tok-a") == OC_TOKEN_STORE_IO_ERROR);
    uncertain_name[0] = '\0';
    CHECK(finds(A, 0, "tok-a"));
    CHECK(fs.unlocked_calls == 0U && !fs.locked);
}

/* Review: an older writer's .tmp without its file is never a token. */
static void test_stale_legacy_temporary(void)
{
    reset();
    put_file(PATH ".tmp", "half-written\n");
    CHECK(finds(A, 1, NULL));
    /* find leaves it; any change removes it (it may hold a secret). */
    CHECK(has(PATH ".tmp"));
    CHECK(oc_token_store_put(&ops, PATH, A, "tok-a") == OC_TOKEN_STORE_OK);
    CHECK(!has(PATH ".tmp"));
    CHECK(!anywhere("half-written"));
    CHECK(finds(A, 1, "tok-a"));
    /* Next to a complete old file: the old file wins, the .tmp goes with
     * the migration. */
    reset();
    put_file(PATH, "complete\n");
    put_file(PATH ".tmp", "newer-but-unknown\n");
    CHECK(oc_token_store_bind(&ops, PATH, A) == OC_TOKEN_STORE_OK);
    CHECK(finds(A, 0, "complete"));
    CHECK(!has(PATH) && !has(PATH ".tmp"));
    CHECK(!anywhere("newer-but-unknown"));
    /* Next to the old backup only: the backup is the file. */
    reset();
    put_file(PATH ".bak", "from-backup\n");
    put_file(PATH ".tmp", "partial");
    CHECK(oc_token_store_bind(&ops, PATH, A) == OC_TOKEN_STORE_OK);
    CHECK(finds(A, 0, "from-backup"));
    CHECK(!has(PATH ".tmp") && !has(PATH ".bak"));
    /* A removal that fails: reported, nothing else changed. */
    reset();
    put_file(PATH ".tmp", "half-written\n");
    fs.fail_at = 0;
    CHECK(oc_token_store_put(&ops, PATH, A, "tok-a") == OC_TOKEN_STORE_IO_ERROR);
    fs.fail_at = -1;
    CHECK(!has(STORE));
}

/* Review: Save took the lock (and could wait for it) once per file. */
static void test_batch(void)
{
    oc_token_store_batch batch;
    unsigned int slot;
    char path[64];
    int failed;
    reset();
    oc_token_store_batch_begin(&batch, &ops);
    CHECK(batch.held && !batch.busy && fs.locked);
    /* A Save: five slot bindings, five prunings, the typed token for the
     * chat and the node. */
    for (slot = 0U; slot < 5U; slot++) {
        strcpy(path, "Work:AmiCrab/OpenClaw.token.1");
        path[strlen(path) - 1U] = (char)('1' + slot);
        CHECK(oc_token_store_bind(&batch.ops, path, A) == OC_TOKEN_STORE_OK);
        CHECK(oc_token_store_keep(&batch.ops, path, A, 1) == OC_TOKEN_STORE_OK);
    }
    CHECK(oc_token_store_put(&batch.ops, PATH, A, "typed") == OC_TOKEN_STORE_OK);
    CHECK(oc_token_store_put(&batch.ops, "Work:AmiCrab/gateway-token", A, "typed") ==
        OC_TOKEN_STORE_OK);
    CHECK(fs.locked);
    oc_token_store_batch_end(&batch);
    CHECK(!fs.locked);
    CHECK(fs.lock_calls == 1U && fs.unlocked_calls == 0U);
    CHECK(finds(A, 0, "typed"));
    /* Busy (the node is taking its token): the lock is asked once, every
     * step fails at once and changes nothing. */
    reset();
    put_file(STORE, "BIND a:1#ws tok-a\n");
    fs.lock_refused = 1;
    oc_token_store_batch_begin(&batch, &ops);
    CHECK(!batch.held && batch.busy);
    failed = 0;
    for (slot = 0U; slot < 12U; slot++)
        if (oc_token_store_put(&batch.ops, PATH, B, "x") == OC_TOKEN_STORE_BUSY) failed++;
    CHECK(failed == 12);
    CHECK(oc_token_store_find(&batch.ops, PATH, A, 0, token, sizeof(token)) == OC_TOKEN_NONE);
    CHECK(oc_token_store_forget(&batch.ops, PATH, A) == OC_TOKEN_STORE_BUSY);
    oc_token_store_batch_end(&batch);
    CHECK(fs.lock_calls == 1U);
    fs.lock_refused = 0;
    CHECK(strcmp(content(STORE), "BIND a:1#ws tok-a\n") == 0);
    /* Invalid inner ops: busy, never called. */
    oc_token_store_batch_begin(&batch, NULL);
    CHECK(batch.busy && !batch.held);
    CHECK(oc_token_store_put(&batch.ops, PATH, B, "x") == OC_TOKEN_STORE_BUSY);
    oc_token_store_batch_end(&batch);
}

int main(void)
{
    test_migration();
    test_recovery();
    test_faults();
    test_take();
    test_fail_closed();
    test_lenient_find();
    test_uncertain_exists();
    test_stale_legacy_temporary();
    test_batch();
    if (failures != 0U) {
        printf("test_token_store: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_token_store: %u checks passed\n", checks);
    return 0;
}
