/*
 * oc_pairing (#4/#5 review): a login awaiting the owner's approval must
 * never bring back a pairing that Settings forgot meanwhile, nor overwrite
 * a token typed meanwhile. Runs the production code (oc_pairing,
 * oc_token_store, oc_credstore) on real files under $TMPDIR, with a real
 * mutex as the token lock; "Settings" below does exactly what
 * oc_app_settings_amiga_forget_pairing / _write do (one batch of the token
 * lock, then the token store and the record).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_pairing.h"
#include "openclaw/oc_token_file.h"
#include "openclaw/oc_token_store.h"

#define GATEWAY "ws://gateway.local:18789"
#define HOST "gateway.local"
#define PORT 18789U
#define TOKEN_T "start-token-T-0123456789"
#define TOKEN_T2 "start-token-T2-9876543210"
#define DEVICE_D "device-token-D-aaaaaaaaaaaaaaaa"
#define OTHER_RECORD "device-token-R-other-transport"
#define PIN "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"

static int failures;
static int checks;
static char dir[256];
static char token_path[320];
static char credential_path[320];
static char binding[OC_TOKEN_BINDING_CAPACITY];

/* --- the token lock and POSIX file primitives ------------------------------ */

typedef struct host_lock {
    pthread_mutex_t mutex;
    /* 1: lock() fails at once (another program holds it too long). */
    volatile int busy;
    /* Held right now (asserted by the install hook below). */
    volatile int held;
} host_lock;

static host_lock lock_state;
/* Token store writes and removals fail: 1 those of the store itself
 * ("<path>.bind*"), 2 every one (a write-protected disk). */
static volatile int fail_writes;

static int write_fails(const char *path)
{
    return fail_writes == 2 || (fail_writes == 1 && strstr(path, OC_TOKEN_STORE_SUFFIX) != NULL);
}

static int host_lock_take(void *user)
{
    host_lock *lock = (host_lock *)user;
    if (lock->busy) return 0;
    pthread_mutex_lock(&lock->mutex);
    lock->held = 1;
    return 1;
}

static void host_lock_give(void *user)
{
    host_lock *lock = (host_lock *)user;
    lock->held = 0;
    pthread_mutex_unlock(&lock->mutex);
}

static int host_exists(void *user, const char *path)
{
    struct stat info;
    (void)user;
    if (stat(path, &info) == 0) return 1;
    return errno == ENOENT ? 0 : -1;
}

static int host_read(void *user, const char *path, char *data, size_t capacity, size_t *length)
{
    FILE *file;
    size_t got;
    (void)user;
    *length = 0U;
    file = fopen(path, "rb");
    if (file == NULL) return errno == ENOENT ? 0 : -1;
    got = fread(data, 1U, capacity, file);
    if (ferror(file) || got >= capacity) {
        fclose(file);
        return -1;
    }
    fclose(file);
    data[got] = '\0';
    *length = got;
    return 1;
}

static int host_write(void *user, const char *path, const char *data, size_t length)
{
    FILE *file;
    (void)user;
    if (write_fails(path)) return 0;
    file = fopen(path, "wb");
    if (file == NULL) return 0;
    if (fwrite(data, 1U, length, file) != length || fflush(file) != 0) {
        fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static int host_rename(void *user, const char *from, const char *to)
{
    if (host_exists(user, to) != 0) return 0;
    return rename(from, to) == 0;
}

static int host_remove(void *user, const char *path)
{
    (void)user;
    if (write_fails(path)) return 0;
    return remove(path) == 0 || errno == ENOENT;
}

static oc_token_store_ops ops;

static void ops_init(void)
{
    memset(&ops, 0, sizeof(ops));
    ops.user = &lock_state;
    ops.lock = host_lock_take;
    ops.unlock = host_lock_give;
    ops.exists = host_exists;
    ops.read = host_read;
    ops.write = host_write;
    ops.rename = host_rename;
    ops.remove = host_remove;
}

/* --- helpers ----------------------------------------------------------------- */

static void expect(int condition, const char *name)
{
    checks++;
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* output = a + b + c (the buffers are sized for it). */
static void join3(char *output, const char *a, const char *b, const char *c)
{
    strcpy(output, a);
    strcat(output, b);
    strcat(output, c);
}

static int file_exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static void remove_tree_entry(const char *suffix)
{
    char path[400];
    join3(path, credential_path, suffix, "");
    rmdir(path);
    remove(path);
    join3(path, token_path, suffix, "");
    remove(path);
}

/* Fresh files for every case. */
static void reset(void)
{
    remove_tree_entry("");
    remove_tree_entry(".old");
    remove_tree_entry(".tmp");
    remove_tree_entry(".bak");
    remove_tree_entry(OC_TOKEN_STORE_SUFFIX);
    remove_tree_entry(OC_TOKEN_STORE_SUFFIX ".bak");
    remove_tree_entry(OC_TOKEN_STORE_SUFFIX ".tmp");
    lock_state.busy = 0;
    fail_writes = 0;
}

/* Settings > Speichern with a typed token (oc_app_settings_amiga_write). */
static int settings_put(const char *token)
{
    oc_token_store_batch batch;
    oc_token_store_result put;
    oc_token_store_batch_begin(&batch, &ops);
    put = oc_token_store_put(&batch.ops, token_path, binding, token);
    oc_token_store_batch_end(&batch);
    return put == OC_TOKEN_STORE_OK;
}

/* Settings > Neu koppeln (oc_app_settings_amiga_forget_pairing). */
static int settings_forget(void)
{
    oc_token_store_batch batch;
    int done;
    oc_token_store_batch_begin(&batch, &ops);
    done = oc_token_store_forget(&batch.ops, token_path, binding) == OC_TOKEN_STORE_OK;
    if (done && file_exists(credential_path) && remove(credential_path) != 0) done = 0;
    oc_token_store_batch_end(&batch);
    return done;
}

/* The token pending for this connection now ("" none). */
static void pending_now(int allow_legacy, char *token, size_t capacity)
{
    (void)oc_token_store_find(&ops, token_path, binding, allow_legacy, token, capacity);
}

static int has_pending(const char *expected, int allow_legacy)
{
    char token[OC_CREDSTORE_TOKEN_CAPACITY];
    pending_now(allow_legacy, token, sizeof(token));
    return strcmp(token, expected) == 0;
}

/* The record on disk as the connection would load it. */
static int record_is(const char *token, unsigned char kind, const char *transport)
{
    oc_credential credential;
    int same;
    if (oc_credstore_load_for(credential_path, GATEWAY, transport, &credential) !=
        OC_CREDSTORE_OK)
        return 0;
    same = strcmp(credential.token, token) == 0 && credential.token_kind == kind;
    oc_credential_wipe(&credential);
    return same;
}

static int save_record(const char *token, unsigned char kind, const char *transport)
{
    oc_credential credential;
    int saved;
    saved = oc_credential_set(&credential, GATEWAY, token, kind) == OC_CREDSTORE_OK &&
        oc_credential_set_transport(&credential, transport) == OC_CREDSTORE_OK &&
        oc_credstore_save(credential_path, &credential) == OC_CREDSTORE_OK;
    oc_credential_wipe(&credential);
    return saved;
}

static int write_legacy(const char *token)
{
    FILE *file;
    file = fopen(token_path, "wb");
    if (file == NULL) return 0;
    fprintf(file, "%s\n", token);
    return fclose(file) == 0;
}

static oc_pairing_result start(oc_pairing *pairing, oc_credential *credential)
{
    return oc_pairing_start(pairing, &ops, token_path, credential_path, GATEWAY, "ws", binding,
        credential);
}

static int all_zero(const void *data, size_t length)
{
    const unsigned char *bytes = (const unsigned char *)data;
    size_t i;
    for (i = 0U; i < length; i++)
        if (bytes[i] != 0U) return 0;
    return 1;
}

/* --- cases -------------------------------------------------------------------- */

/* The owner approves after a while: every retry checks again and keeps the
 * token; the approved login installs the device record and spends it. */
static void test_delayed_approval(void)
{
    oc_pairing pairing;
    oc_credential credential;
    int round;
    reset();
    expect(settings_put(TOKEN_T), "approval: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "approval: pending");
    expect(strcmp(credential.token, TOKEN_T) == 0 &&
               credential.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP,
        "approval: logs in with the start token from memory");
    expect(!file_exists(credential_path), "approval: nothing written before the login");
    for (round = 0; round < 5; round++)
        expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_PENDING &&
                   strcmp(credential.token, TOKEN_T) == 0,
            "approval: every retry keeps the unchanged token");
    expect(!lock_state.held, "approval: no lock held between retries (network)");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_INSTALLED,
        "approval: installed");
    expect(!pairing.consume_failed, "approval: token consumed");
    expect(record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "approval: device record");
    expect(!has_pending(TOKEN_T, 1), "approval: start token spent");
    expect(!pairing.active && all_zero(pairing.token, sizeof(pairing.token)),
        "approval: pending token wiped");
    /* The next login uses the record. */
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_RECORD &&
               strcmp(credential.token, DEVICE_D) == 0,
        "approval: next login uses the record");
    oc_credential_wipe(&credential);
}

/* The reviewed failure: Neu koppeln while the approval is awaited; the
 * approval arrives afterwards. Nothing comes back. */
static void test_forget_while_waiting(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(settings_put(TOKEN_T), "forget: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "forget: pending");
    expect(settings_forget(), "forget: Settings forgot the pairing");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_STALE,
        "forget: late approval is stale");
    expect(!file_exists(credential_path), "forget: no record recreated");
    expect(!file_exists(token_path) && !has_pending(TOKEN_T, 1), "forget: token stays gone");
    expect(all_zero(pairing.token, sizeof(pairing.token)), "forget: token wiped");

    /* The same, noticed before the next retry: never sent again. */
    reset();
    expect(settings_put(TOKEN_T), "forget retry: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "forget retry: pending");
    expect(settings_forget(), "forget retry: forgotten");
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_NO_TOKEN &&
               pairing.loaded == OC_CREDSTORE_NOT_FOUND,
        "forget retry: stops (no credentials)");
    expect(!pairing.active && credential.token[0] == '\0', "forget retry: nothing to send");
    expect(!file_exists(credential_path), "forget retry: no record");

    /* Forget of a working record while a pending login for another
     * transport waits: the record is gone and stays gone. */
    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "forget bound: record of another transport");
    expect(settings_put(TOKEN_T), "forget bound: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "forget bound: pending");
    expect(settings_forget(), "forget bound: forgotten");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_STALE, "forget bound: stale");
    expect(!file_exists(credential_path), "forget bound: record not recreated");
    oc_credential_wipe(&credential);
}

/* A new token typed while the approval is awaited. */
static void test_token_replaced(void)
{
    oc_pairing pairing;
    oc_pairing old;
    oc_credential credential;
    reset();
    expect(settings_put(TOKEN_T), "replace: T typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "replace: pending T");
    old = pairing;
    expect(settings_put(TOKEN_T2), "replace: T2 typed meanwhile");
    /* Approved before any retry noticed it: T's pairing is not written. */
    expect(oc_pairing_finish(&old, DEVICE_D) == OC_PAIRING_STALE, "replace: T stale");
    expect(!file_exists(credential_path), "replace: nothing written for T");
    expect(has_pending(TOKEN_T2, 0), "replace: T2 untouched");
    /* The retry switches to T2 and never sends T again. */
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_PENDING &&
               strcmp(credential.token, TOKEN_T2) == 0 && strcmp(pairing.token, TOKEN_T2) == 0,
        "replace: retry logs in with T2");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_INSTALLED, "replace: T2 installed");
    expect(record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "replace: record");
    expect(!has_pending(TOKEN_T2, 1), "replace: T2 spent");
    oc_credential_wipe(&credential);
    oc_pairing_wipe(&old);
}

/* The record changed while the approval was awaited (another login of
 * this program paired, a restore): the newer one stays. */
static void test_record_changed(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "record: another transport's record");
    expect(settings_put(TOKEN_T), "record: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "record: pending");
    remove(credential_path);
    expect(save_record("device-token-R2-newer", OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "record: replaced meanwhile");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_STALE, "record: stale");
    expect(record_is("device-token-R2-newer", OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "record: newer record kept");
    expect(has_pending(TOKEN_T, 0), "record: token kept");

    /* Unchanged: installed, the previous generation kept as .old. */
    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN), "record: again");
    expect(settings_put(TOKEN_T), "record: token again");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "record: pending again");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_INSTALLED, "record: installed");
    expect(record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "record: new record");
    {
        char old_path[400];
        join3(old_path, credential_path, ".old", "");
        expect(file_exists(old_path), "record: previous kept as .old");
    }
    oc_credential_wipe(&credential);
}

/* Abort (window closed, program stopped) while waiting. */
static void test_abort(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(settings_put(TOKEN_T), "abort: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "abort: pending");
    oc_pairing_wipe(&pairing);
    oc_credential_wipe(&credential);
    expect(!pairing.active && all_zero(pairing.token, sizeof(pairing.token)) &&
               all_zero(&pairing.record, sizeof(pairing.record)),
        "abort: token and snapshot wiped");
    expect(all_zero(&credential, sizeof(credential)), "abort: credential wiped");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_STALE,
        "abort: a finish afterwards writes nothing");
    expect(!file_exists(credential_path), "abort: no record");
    expect(has_pending(TOKEN_T, 0), "abort: token kept for the next start");
}

/* The record cannot be written: the previous one stays, the token too. */
static void test_failed_save(void)
{
    oc_pairing pairing;
    oc_credential credential;
    char temp_path[400];
    reset();
    join3(temp_path, credential_path, ".tmp", "");
    expect(settings_put(TOKEN_T), "save: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "save: pending");
    expect(mkdir(temp_path, 0700) == 0, "save: temp file blocked");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_SAVE_FAILED, "save: failed");
    expect(!file_exists(credential_path), "save: no record");
    expect(has_pending(TOKEN_T, 0), "save: token not consumed");
    rmdir(temp_path);

    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "save: previous record");
    expect(settings_put(TOKEN_T), "save: token again");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "save: pending again");
    expect(mkdir(temp_path, 0700) == 0, "save: temp blocked again");
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_SAVE_FAILED, "save: failed again");
    expect(record_is(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "save: previous record moved back");
    expect(has_pending(TOKEN_T, 0), "save: token kept again");
    rmdir(temp_path);
    oc_credential_wipe(&credential);
}

/* The Gateway issued no device token, or one that cannot be stored. */
static void test_device_token(void)
{
    oc_pairing pairing;
    oc_credential credential;
    char long_token[300];
    reset();
    expect(settings_put(TOKEN_T), "device: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "device: pending");
    expect(oc_pairing_finish(&pairing, NULL) == OC_PAIRING_INSTALLED, "device: none issued");
    expect(record_is(TOKEN_T, OC_CREDSTORE_TOKEN_BOOTSTRAP, "ws"),
        "device: record holds the start token");
    expect(has_pending(TOKEN_T, 0), "device: start token stays usable");

    reset();
    memset(long_token, 'x', sizeof(long_token) - 1U);
    long_token[sizeof(long_token) - 1U] = '\0';
    expect(settings_put(TOKEN_T), "device: token again");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "device: pending again");
    expect(oc_pairing_finish(&pairing, long_token) == OC_PAIRING_TOKEN_INVALID,
        "device: oversized device token refused");
    expect(!file_exists(credential_path), "device: nothing written");
    expect(has_pending(TOKEN_T, 0), "device: token kept");
    oc_credential_wipe(&credential);
}

/* The record is written but the spent token cannot be removed: harmless
 * (the Gateway refuses it), reported, and the record stays. */
static void test_consume_failed(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(settings_put(TOKEN_T), "consume: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "consume: pending");
    fail_writes = 1;
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_INSTALLED &&
               pairing.consume_failed,
        "consume: installed, removal failure reported");
    fail_writes = 0;
    expect(record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "consume: record stays");
    expect(has_pending(TOKEN_T, 0), "consume: spent token left behind");
    /* The next login uses the record, never the leftover token. */
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_RECORD &&
               strcmp(credential.token, DEVICE_D) == 0,
        "consume: record wins over the leftover");

    /* The store cannot even be brought into shape for a change: nothing
     * is installed (the token could not be consumed afterwards). */
    reset();
    expect(settings_put(TOKEN_T), "consume: token again");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "consume: pending again");
    fail_writes = 2;
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_BUSY,
        "consume: unwritable store refuses the install");
    fail_writes = 0;
    expect(!file_exists(credential_path) && has_pending(TOKEN_T, 0),
        "consume: nothing changed");
    oc_credential_wipe(&credential);
}

/* The lock busy: nothing decided, nothing written, never a stale send. */
static void test_busy(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(settings_put(TOKEN_T), "busy: token typed");
    lock_state.busy = 1;
    expect(start(&pairing, &credential) == OC_PAIRING_BUSY && !pairing.active &&
               credential.token[0] == '\0',
        "busy: start chooses nothing");
    lock_state.busy = 0;
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "busy: pending");
    lock_state.busy = 1;
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_BUSY && pairing.active,
        "busy: refresh waits, token kept for later");
    expect(all_zero(&credential, sizeof(credential)), "busy: nothing left to send (#129)");
    lock_state.busy = 0;
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_PENDING &&
               strcmp(credential.token, TOKEN_T) == 0,
        "busy: lock free again, the same token handed out (#129)");
    lock_state.busy = 1;
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_BUSY, "busy: finish refused");
    lock_state.busy = 0;
    expect(!file_exists(credential_path) && has_pending(TOKEN_T, 0), "busy: nothing changed");
    expect(!pairing.active && all_zero(pairing.token, sizeof(pairing.token)), "busy: wiped");

    /* A usable record needs no token lock. */
    expect(save_record(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "busy: record");
    lock_state.busy = 1;
    expect(start(&pairing, &credential) == OC_PAIRING_RECORD &&
               strcmp(credential.token, DEVICE_D) == 0,
        "busy: record used without the lock");
    lock_state.busy = 0;
    oc_credential_wipe(&credential);
}

/* The installer's unbound token: only without any record, and a bound
 * token typed meanwhile takes over. */
/* #129: what OpenClawNode does. install_bootstrap_token starts the pairing
 * and wipes the credential it got; every handshake then begins with a
 * zeroed credential of its own and asks oc_pairing_refresh. A pending
 * token that is still the same must be handed out again (the first
 * pairing of a fresh installation failed with an empty token), a replaced
 * one never, and a stored record is used as before. */
static int node_handshake(oc_pairing *pairing, oc_credential *credential)
{
    memset(credential, 0, sizeof(*credential));
    return (int)oc_pairing_refresh(pairing, credential);
}

static int is_bootstrap(const oc_credential *credential, const char *token)
{
    return strcmp(credential->token, token) == 0 &&
        credential->token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(credential->gateway_id, GATEWAY) == 0 &&
        strcmp(credential->transport, "ws") == 0;
}

static void test_node_first_pairing(void)
{
    oc_pairing pairing;
    oc_credential credential;
    int round;
    reset();
    expect(settings_put(TOKEN_T), "node: token typed (fresh installation)");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING, "node: start pending");
    oc_credential_wipe(&credential);
    for (round = 0; round < 3; round++) {
        expect(node_handshake(&pairing, &credential) == OC_PAIRING_PENDING &&
                   is_bootstrap(&credential, TOKEN_T),
            "node: unchanged pending token handed to a zeroed session credential");
        expect(pairing.active && strcmp(pairing.token, TOKEN_T) == 0,
            "node: token stays pending between handshakes");
        oc_credential_wipe(&credential);
    }
    expect(!file_exists(credential_path), "node: nothing written before the login");
    expect(has_pending(TOKEN_T, 0), "node: token file untouched by refresh");

    /* Replaced while waiting: the new token, never the old one, also on
     * every later handshake. */
    expect(settings_put(TOKEN_T2), "node: T2 typed meanwhile");
    expect(node_handshake(&pairing, &credential) == OC_PAIRING_PENDING &&
               is_bootstrap(&credential, TOKEN_T2),
        "node: replaced token switches to T2");
    oc_credential_wipe(&credential);
    expect(node_handshake(&pairing, &credential) == OC_PAIRING_PENDING &&
               is_bootstrap(&credential, TOKEN_T2) && strstr(credential.token, TOKEN_T) == NULL,
        "node: unchanged T2 handed out again, T never");
    oc_credential_wipe(&credential);

    /* Approved: record installed; later sessions use it as before. */
    expect(oc_pairing_finish(&pairing, DEVICE_D) == OC_PAIRING_INSTALLED, "node: installed");
    expect(record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "node: device record");
    expect(!has_pending(TOKEN_T2, 1), "node: T2 spent");
    expect(node_handshake(&pairing, &credential) == OC_PAIRING_RECORD &&
               strcmp(credential.token, DEVICE_D) == 0 &&
               credential.token_kind == OC_CREDSTORE_TOKEN_DEVICE,
        "node: next session uses the record");
    oc_credential_wipe(&credential);

    /* Existing pairing: the record wins, a typed token is not used and the
     * record stays byte for byte. */
    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "node: existing record");
    expect(settings_put(TOKEN_T), "node: token next to the record");
    expect(start(&pairing, &credential) == OC_PAIRING_RECORD && !pairing.active,
        "node: existing pairing chosen");
    oc_credential_wipe(&credential);
    expect(node_handshake(&pairing, &credential) == OC_PAIRING_RECORD &&
               strcmp(credential.token, OTHER_RECORD) == 0,
        "node: existing pairing used per session");
    expect(record_is(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "ws"), "node: record unchanged");
    oc_credential_wipe(&credential);

    /* The installer's unbound token, no record at all. */
    reset();
    expect(write_legacy(TOKEN_T), "node: installer token");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING && pairing.allow_legacy,
        "node: unbound pending");
    oc_credential_wipe(&credential);
    expect(node_handshake(&pairing, &credential) == OC_PAIRING_PENDING &&
               is_bootstrap(&credential, TOKEN_T),
        "node: unbound token handed to the session");
    oc_credential_wipe(&credential);
    oc_pairing_wipe(&pairing);
}

static void test_unbound(void)
{
    oc_pairing pairing;
    oc_credential credential;
    reset();
    expect(write_legacy(TOKEN_T), "unbound: installer token");
    expect(start(&pairing, &credential) == OC_PAIRING_PENDING && pairing.allow_legacy,
        "unbound: pending with no record");
    expect(settings_put(TOKEN_T2), "unbound: bound token typed");
    expect(oc_pairing_refresh(&pairing, &credential) == OC_PAIRING_PENDING &&
               strcmp(credential.token, TOKEN_T2) == 0,
        "unbound: bound token wins on retry");
    oc_pairing_wipe(&pairing);

    reset();
    expect(save_record(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN),
        "unbound: other record");
    expect(write_legacy(TOKEN_T), "unbound: installer token again");
    expect(start(&pairing, &credential) == OC_PAIRING_NO_TOKEN &&
               pairing.loaded == OC_CREDSTORE_TRANSPORT_MISMATCH,
        "unbound: not taken over another transport's record");
    expect(record_is(OTHER_RECORD, OC_CREDSTORE_TOKEN_DEVICE, "wss:" PIN), "unbound: record kept");

    /* A damaged record is never replaced. */
    reset();
    {
        FILE *file = fopen(credential_path, "wb");
        if (file != NULL) {
            fputs("damaged", file);
            fclose(file);
        }
    }
    expect(settings_put(TOKEN_T), "damaged: token typed");
    expect(start(&pairing, &credential) == OC_PAIRING_DAMAGED, "damaged: refused");
    oc_credential_wipe(&credential);
}

/* --- concurrency ------------------------------------------------------------------ */

typedef struct race {
    int kind; /* 0 forget, 1 replace */
    int done;
} race;

static void *settings_thread(void *user)
{
    race *job = (race *)user;
    job->done = job->kind == 0 ? settings_forget() : settings_put(TOKEN_T2);
    return NULL;
}

/* Settings and the approved login at the same time, many times: the
 * outcome is one of the two orders, never a mix. */
static void test_concurrent(void)
{
    oc_pairing pairing;
    oc_credential credential;
    pthread_t thread;
    race job;
    oc_pairing_result finished;
    int round;
    int installed;
    int stale;
    int bad;
    int kind;
    for (kind = 0; kind < 2; kind++) {
        installed = 0;
        stale = 0;
        bad = 0;
        for (round = 0; round < 150; round++) {
            reset();
            if (!settings_put(TOKEN_T) ||
                start(&pairing, &credential) != OC_PAIRING_PENDING) {
                bad++;
                continue;
            }
            oc_credential_wipe(&credential);
            job.kind = kind;
            job.done = 0;
            if (pthread_create(&thread, NULL, settings_thread, &job) != 0) {
                bad++;
                oc_pairing_wipe(&pairing);
                continue;
            }
            if (round % 2 == 0) usleep(50);
            finished = oc_pairing_finish(&pairing, DEVICE_D);
            pthread_join(thread, NULL);
            if (!job.done) bad++;
            if (finished == OC_PAIRING_INSTALLED) installed++;
            else if (finished == OC_PAIRING_STALE) stale++;
            else bad++;
            if (kind == 0) {
                /* Forget after the install removes it; before, nothing
                 * was installed: never a record left behind. */
                if (file_exists(credential_path) || has_pending(TOKEN_T, 1)) bad++;
            } else {
                /* The typed token always survives; T's record only when
                 * it won the race. */
                if (!has_pending(TOKEN_T2, 0)) bad++;
                if (finished == OC_PAIRING_STALE && file_exists(credential_path)) bad++;
                if (finished == OC_PAIRING_INSTALLED &&
                    !record_is(DEVICE_D, OC_CREDSTORE_TOKEN_DEVICE, "ws"))
                    bad++;
            }
        }
        expect(bad == 0, kind == 0 ? "concurrent forget: always consistent"
                                   : "concurrent replace: always consistent");
        expect(installed + stale == 150, "concurrent: every round decided");
        printf("concurrent %s: installed %d, stale %d\n", kind == 0 ? "forget" : "replace",
            installed, stale);
    }
}

int main(void)
{
    const char *base;
    base = getenv("TMPDIR");
    if (base == NULL || base[0] == '\0' || strlen(base) + 40U > sizeof(dir)) {
        fprintf(stderr, "TMPDIR required\n");
        return 2;
    }
    join3(dir, base, base[strlen(base) - 1U] == '/' ? "" : "/", "oc-pairing-XXXXXX");
    if (mkdtemp(dir) == NULL) return 2;
    join3(token_path, dir, "/OpenClaw.token", "");
    join3(credential_path, dir, "/credentials.occr", "");
    if (!oc_token_binding_of(HOST, PORT, 0, NULL, binding, sizeof(binding))) {
        fprintf(stderr, "binding\n");
        return 2;
    }
    pthread_mutex_init(&lock_state.mutex, NULL);
    ops_init();
    test_delayed_approval();
    test_forget_while_waiting();
    test_token_replaced();
    test_record_changed();
    test_abort();
    test_failed_save();
    test_device_token();
    test_consume_failed();
    test_busy();
    test_unbound();
    test_node_first_pairing();
    test_concurrent();
    reset();
    rmdir(dir);
    pthread_mutex_destroy(&lock_state.mutex);
    if (failures != 0) {
        fprintf(stderr, "test_pairing: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_pairing: %d checks passed\n", checks);
    return 0;
}
