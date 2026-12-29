#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/memory.h>
#include <exec/ports.h>
#include <dos/datetime.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>

#include "openclaw/oc_token_store_amiga.h"
#include "openclaw/oc_config.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_device_name.h"
#include "openclaw/oc_drbg.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_keystore.h"
#include "openclaw/oc_node_session_amiga.h"
#include "openclaw/oc_node_status_amiga.h"
#include "openclaw/oc_pairing.h"
#include "openclaw/oc_tls.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_version.h"
#include "openclaw/oc_worker_amiga.h"

/*
 * OpenClawNode HOST PORT IDENTITY CREDENTIALS GATEWAY_ID TOKENFILE [EXEC=SAFE|TRUSTED]
 *
 * Background node service. Started detached by OpenClawStart; it keeps one
 * Gateway session alive, reconnecting with capped exponential backoff, until
 * CTRL-C (OpenClawStart STOP). It never creates an identity: the identity is
 * provisioned by the installer or the chat application's entropy collector.
 * Status lines (never message or tool content) go to T:OpenClawNode.log,
 * plus one audit line per executed command or file mutation.
 *
 * Trust mode: EXEC=TRUSTED in OpenClawNode.prefs (in the program's drawer)
 * or as the optional last argument lets agents run any command and change
 * files without approval; SAFE (default) keeps the approval rules.
 *
 * app.update: after answering a successful update the node starts
 * "OpenClawStart RESTART" detached, which stops this process, starts the new
 * OpenClawNode with the same arguments and rolls the update back unless the
 * new node confirms its Gateway connection within the manifest's
 * confirmSeconds (the new node deletes OpenClawUpdate.pending).
 *
 * Device name (0.9.13): CTRL-F asks the running node to re-read DEVICENAME=
 * from its own OpenClawNode.prefs; the chat sends it after saving a changed
 * name. Only the name is taken. When it changes the announced label, the
 * node ends its session normally once idle and logs in again at once with
 * the same identity and credential; nothing else is re-read or changed.
 * Every login also re-reads the name, so one missed signal heals itself.
 */

const char openclaw_node_version_tag[] = "\0$VER: OpenClawNode " OC_APP_VERSION " (" OC_APP_DATE ")";

#define NODE_LOG_PATH "T:OpenClawNode.log"
#define NODE_LOG_LIMIT 32768L
#define NODE_BACKOFF_MIN_S 2UL
#define NODE_BACKOFF_MAX_S 60UL
#define NODE_REJECTED_BACKOFF_S 15UL
#define NODE_PREFS_NAME "OpenClawNode.prefs"
#define NODE_COMMAND_MAX 1024U
/* "OpenClawStart" RESTART ... "OpenClawNode" plus the argument line. */
#define NODE_RESTART_COMMAND_MAX (NODE_COMMAND_MAX + 512U)
/* OpenClawNode.prefs is small; the chat keeps it below this size. */
#define NODE_PREFS_TEXT_MAX 2048

typedef struct node_service {
    char host[OC_CONFIG_HOST_CAPACITY];
    unsigned int port;
    int secure;
    char tls_fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
    const char *identity_path;
    const char *credential_path;
    /* TOKENFILE argument: the one-shot bootstrap token. */
    const char *token_path;
    /* The chat's IDENTITY=, CREDENTIALS= and TOKENFILE= ToolTypes of
     * PROGDIR:AmiCrab ("" when unset), protected from fs.* like the
     * node's own files (#16). */
    char chat_paths[3][OC_NI_PATH_MAX];
    /* A ToolType path did not fit: fs.* stays closed (fail closed). */
    int chat_path_overflow;
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    long exit_code;
    int trusted;
    char install_dir[256];
    /* The node's own argument line, reused for the restart after an update
     * (OC_LAUNCH_ARGUMENTS_MAX in OpenClawStart is the same 1024). */
    char arguments[NODE_COMMAND_MAX];
    /* (#97) 1 when `arguments` holds every argument verbatim and the whole
     * restart line fits; otherwise app.update with a restart is refused
     * before anything is installed. */
    int restart_ready;
    /* Local status for the chat window's LED (NULL when not published). */
    oc_node_status_port *status;
    /* <install_dir>/OpenClawNode.prefs ("" when the drawer is unknown). */
    char prefs_path[OC_UPDATE_PATH_MAX];
    /* DEVICENAME= as UTF-8 connect displayName labels (or the default).
     * Startup writes it before the worker exists; afterwards only the
     * worker touches it. */
    oc_device_name_follow name_follow;
    /* The login's choice (oc_pairing.h): made at start
     * (install_bootstrap_token), checked again by every session before it
     * logs in and finished by the one that authenticated; afterwards only
     * the worker touches it. */
    oc_pairing pairing;
    /* Set by the main process on CTRL-F (under Forbid), taken by the worker. */
    volatile LONG name_check;
} node_service;

/* Only for reading the chat's ToolTypes at start; closed again at once. */
struct Library *IconBase = NULL;

static void audit(void *user, const char *line);
static void update_applied(void *user, const oc_update_manifest *manifest);
static void node_log(const char *first, const char *second, const char *third);
static void pending_installed(void *user, int consume_failed);

/*
 * 1.0.20 (B-W4), review4 #10 (round 2): the chat and OpenClawStart SETUP
 * replace OpenClawNode.prefs via <prefs>.bak under the cross-program
 * prefs lock. The node takes the same lock around its recovery and its
 * read (node_prefs_open / node_prefs_close), so it never puts a backup
 * back under a writer between its renames, nor reads the moment in which
 * only the backup exists. 1 locked and the file (if any) in place; 0 busy
 * or the backup could not be put back: nothing was read or changed.
 */
static oc_update_lock_ops prefs_lock;

static int node_prefs_open(const char *path)
{
    char backup[OC_UPDATE_PATH_MAX + 8U];
    oc_update_ops ops;
    int there;
    int saved;
    if (path == NULL || path[0] == '\0' || strlen(path) + 5U > sizeof(backup)) return 0;
    strcpy(backup, path);
    strcat(backup, OC_UPDATE_BACKUP_SUFFIX);
    oc_update_amiga_ops(&ops);
    oc_update_amiga_prefs_lock(&prefs_lock);
    if (!prefs_lock.obtain(prefs_lock.user)) {
        node_log("OpenClawNode.prefs is busy (being saved); not read", NULL, NULL);
        return 0;
    }
    /* review4 #10 (round 3): strict: a prefs file or backup that can be
     * neither found nor ruled out is never read as "none" nor recovered. */
    there = ops.probe(ops.user, path);
    saved = ops.probe(ops.user, backup);
    if (there == 0 && saved == 1) {
        if (oc_update_recover_file_settled(&ops, path, backup, prefs_lock.settle, prefs_lock.user))
            node_log("OpenClawNode.prefs restored from OpenClawNode.prefs.bak", NULL, NULL);
        there = ops.probe(ops.user, path);
        if (there == 0) {
            node_log("Error: OpenClawNode.prefs.bak cannot be put back; not read", NULL, NULL);
            prefs_lock.release(prefs_lock.user);
            return 0;
        }
    }
    if (there < 0 || saved < 0) {
        node_log("Error: OpenClawNode.prefs or its .bak cannot be checked (in use?); not read", NULL, NULL);
        prefs_lock.release(prefs_lock.user);
        return 0;
    }
    return 1;
}

static void node_prefs_close(void)
{
    prefs_lock.release(prefs_lock.user);
}

/*
 * The chat keeps its own identity, credentials and token where the
 * IDENTITY=, CREDENTIALS= and TOKENFILE= ToolTypes of its icon say. A
 * missing icon or icon.library leaves the defaults, which fs.* already
 * refuses by name. A value that does not fit cannot be protected by name,
 * so it closes fs.* (chat_path_overflow).
 */
static void node_read_chat_paths(node_service *service)
{
    static const char *const names[3] = { "IDENTITY", "CREDENTIALS", "TOKENFILE" };
    struct DiskObject *icon;
    unsigned int i;
    for (i = 0U; i < 3U; i++) service->chat_paths[i][0] = '\0';
    service->chat_path_overflow = 0;
    IconBase = OpenLibrary((CONST_STRPTR)"icon.library", 36UL);
    if (IconBase == NULL) return;
    icon = GetDiskObject((STRPTR)OC_APP_ICON);
    if (icon != NULL) {
        if (icon->do_ToolTypes != NULL) {
            for (i = 0U; i < 3U; i++) {
                const char *value;
                value = (const char *)FindToolType((CONST_STRPTR *)icon->do_ToolTypes,
                    (CONST_STRPTR)names[i]);
                if (value != NULL && value[0] != '\0') {
                    if (strlen(value) >= OC_NI_PATH_MAX) service->chat_path_overflow = 1;
                    else strcpy(service->chat_paths[i], value);
                }
            }
        }
        FreeDiskObject(icon);
    }
    CloseLibrary(IconBase);
    IconBase = NULL;
}

/* fs.* must not reach any state file this node or the chat uses (#16). */
static void node_protect_state(const node_service *service, oc_ni_dispatcher *dispatcher)
{
    unsigned int i;
    int ok;
    ok = oc_ni_dispatcher_protect_path(dispatcher, service->identity_path);
    ok = oc_ni_dispatcher_protect_path(dispatcher, service->credential_path) && ok;
    ok = oc_ni_dispatcher_protect_path(dispatcher, service->token_path) && ok;
    ok = oc_ni_dispatcher_protect_path(dispatcher, service->prefs_path) && ok;
    for (i = 0U; i < 3U; i++)
        ok = oc_ni_dispatcher_protect_path(dispatcher, service->chat_paths[i]) && ok;
    if (service->chat_path_overflow) {
        dispatcher->protect_failed = 1;
        ok = 0;
    }
    if (!ok) node_log("Warning: a state file path could not be protected; fs.* stays closed", NULL, NULL);
}

/*
 * Reads only DEVICENAME= from this installation's OpenClawNode.prefs into
 * label (the default when no valid name is set). Returns 0 and leaves label
 * alone when the file cannot be read, so a prefs file that is being
 * replaced never renames the node.
 */
static int node_read_label(const node_service *service, char *label, size_t capacity, int *invalid)
{
    char text[NODE_PREFS_TEXT_MAX];
    char name[OC_DEVICE_NAME_CAPACITY];
    BPTR file;
    LONG got;
    oc_device_name_scan scan;
    *invalid = 0;
    if (service->prefs_path[0] == '\0') return 0;
    if (!node_prefs_open(service->prefs_path)) return 0;
    file = Open((CONST_STRPTR)service->prefs_path, MODE_OLDFILE);
    got = -1L;
    if (file != (BPTR)0) {
        got = Read(file, text, (LONG)sizeof(text));
        Close(file);
    }
    node_prefs_close();
    if (got < 0L) return 0;
    scan = oc_device_name_from_prefs_text(text, (size_t)got, name, sizeof(name));
    *invalid = scan == OC_DEVICE_NAME_SCAN_INVALID;
    (void)oc_device_name_display(name, OC_DEVICE_NAME_NODE_DEFAULT, label, capacity);
    return 1;
}

/* Worker: re-reads the name; logs when a re-login became pending. */
static void node_refresh_name(node_service *service)
{
    char label[OC_DEVICE_NAME_UTF8_CAPACITY];
    int invalid;
    int was_pending;
    /* Startup already warned about an invalid name; no repeat per login. */
    if (!node_read_label(service, label, sizeof(label), &invalid)) return;
    was_pending = service->name_follow.pending;
    if (oc_device_name_follow_set(&service->name_follow, label) && !was_pending)
        node_log("Device name changed; signing in again once the node is idle", NULL, NULL);
}

/* Worker: takes the CTRL-F request of the main process. */
static int take_name_check(node_service *service)
{
    LONG requested;
    Forbid();
    requested = service->name_check;
    service->name_check = 0L;
    Permit();
    return requested != 0L;
}

/* Session hook, called while the session is idle. */
static int node_relogin_wanted(void *user, unsigned long quiet_ms)
{
    node_service *service;
    service = (node_service *)user;
    if (take_name_check(service)) node_refresh_name(service);
    return oc_device_name_follow_due(&service->name_follow, quiet_ms);
}

/* Called on the worker right after the Gateway accepted the node's hello. */
static void node_online(void *user)
{
    oc_node_status_online(((node_service *)user)->status);
}

static oc_node_end_reason end_reason(oc_node_session_end end)
{
    switch (end) {
    case OC_NODE_SESSION_CONNECT_FAILED: return OC_NODE_END_CONNECT_FAILED;
    case OC_NODE_SESSION_REJECTED: return OC_NODE_END_REJECTED;
    case OC_NODE_SESSION_CREDENTIALS_FAILED: return OC_NODE_END_CREDENTIALS;
    case OC_NODE_SESSION_PAIRING_CHANGED: return OC_NODE_END_REJECTED;
    case OC_NODE_SESSION_DISCONNECTED:
    case OC_NODE_SESSION_COMPLETED: return OC_NODE_END_DISCONNECTED;
    default: return OC_NODE_END_NONE;
    }
}

static void node_log(const char *first, const char *second, const char *third)
{
    struct DateTime now;
    char date[LEN_DATSTRING];
    char time[LEN_DATSTRING];
    BPTR file;
    memset(&now, 0, sizeof(now));
    DateStamp(&now.dat_Stamp);
    now.dat_Format = FORMAT_DOS;
    now.dat_StrDate = (STRPTR)date;
    now.dat_StrTime = (STRPTR)time;
    date[0] = '\0';
    time[0] = '\0';
    (void)DateToStr(&now);
    file = Open((CONST_STRPTR)NODE_LOG_PATH, MODE_READWRITE);
    if (file == (BPTR)0) return;
    /* Bounded: a long-running node restarts its log instead of filling RAM:. */
    if (Seek(file, 0L, OFFSET_END) < 0L || Seek(file, 0L, OFFSET_CURRENT) > NODE_LOG_LIMIT) {
        Close(file);
        file = Open((CONST_STRPTR)NODE_LOG_PATH, MODE_NEWFILE);
        if (file == (BPTR)0) return;
    }
    FPuts(file, (CONST_STRPTR)date);
    FPuts(file, (CONST_STRPTR)" ");
    FPuts(file, (CONST_STRPTR)time);
    FPuts(file, (CONST_STRPTR)" ");
    FPuts(file, (CONST_STRPTR)first);
    if (second != NULL) FPuts(file, (CONST_STRPTR)second);
    if (third != NULL) FPuts(file, (CONST_STRPTR)third);
    FPuts(file, (CONST_STRPTR)"\n");
    Close(file);
}

static void format_ulong(char *output, unsigned long value)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    while (used != 0U) *output++ = digits[--used];
    *output = '\0';
}

/* Returns nonzero when cancelled during the wait. */
static int wait_seconds(oc_amiga_worker_context *context, unsigned long seconds)
{
    unsigned long ticks;
    for (ticks = 0UL; ticks < seconds * 50UL; ticks += 10UL) {
        if (oc_amiga_worker_cancel_requested(context)) return 1;
        Delay(10UL);
    }
    return oc_amiga_worker_cancel_requested(context);
}

static const char *end_text(oc_node_session_end end)
{
    switch (end) {
    case OC_NODE_SESSION_CONNECT_FAILED: return "Gateway not reachable";
    case OC_NODE_SESSION_REJECTED: return "Sign-in rejected or pairing pending";
    case OC_NODE_SESSION_DISCONNECTED: return "Connection lost";
    case OC_NODE_SESSION_COMPLETED: return "Session ended";
    case OC_NODE_SESSION_CREDENTIALS_FAILED: return "Credentials missing or damaged";
    case OC_NODE_SESSION_RELOGIN: return "Signing in again with the changed device name";
    case OC_NODE_SESSION_PAIRING_CHANGED:
        return "Start token changed or in use meanwhile; nothing was saved";
    default: return "abgebrochen";
    }
}

static const char *tls_error_text(oc_socket_result result)
{
    switch (result) {
    case OC_SOCKET_TLS_UNAVAILABLE:
        return "AmiSSL 5 is not installed or too old";
    case OC_SOCKET_TLS_FINGERPRINT_MISMATCH:
        return "TLS certificate does not match the SHA-256 fingerprint";
    case OC_SOCKET_TLS_CERTIFICATE_MISSING:
        return "TLS peer sent no certificate that could be checked";
    case OC_SOCKET_TLS_FINGERPRINT_INVALID:
        return "TLS fingerprint is invalid";
    case OC_SOCKET_TLS_HANDSHAKE_FAILED:
        return "TLS handshake failed";
    default:
        return NULL;
    }
}

static oc_worker_outcome service_body(oc_amiga_worker_context *context, void *user, long *code)
{
    node_service *service;
    oc_node_session_runtime *runtime;
    oc_node_session_config config;
    oc_node_session_stats stats;
    oc_node_session_end end;
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_identity identity;
    oc_drbg drbg;
    oc_random_source random;
    struct DateStamp stamp;
    unsigned long backoff;
    unsigned long sessions;
    char number[12];

    service = (node_service *)user;
    *code = 20L;
    runtime = (oc_node_session_runtime *)AllocVec((ULONG)sizeof(*runtime), MEMF_PUBLIC | MEMF_CLEAR);
    if (runtime == NULL) {
        node_log("Error: not enough memory", NULL, NULL);
        return OC_WORKER_OUTCOME_FAILED;
    }
    memset(&identity, 0, sizeof(identity));
    if (oc_keystore_load_seed(service->identity_path, seed) != OC_KEYSTORE_OK ||
        oc_identity_from_seed(&identity, seed) != OC_IDENTITY_OK) {
        node_log("Error: identity missing or damaged: ", service->identity_path, NULL);
        memset(seed, 0, sizeof(seed));
        FreeVec(runtime);
        return OC_WORKER_OUTCOME_FAILED;
    }
    /* Per-connection keys and masks: secret seed plus run-unique state. */
    oc_drbg_init(&drbg);
    oc_drbg_mix(&drbg, seed, sizeof(seed));
    memset(seed, 0, sizeof(seed));
    DateStamp(&stamp);
    oc_drbg_mix(&drbg, &stamp, sizeof(stamp));
    oc_drbg_mix(&drbg, &runtime, sizeof(runtime));
    oc_drbg_random_source(&random, &drbg);
    oc_node_session_runtime_init(runtime, &random);
    strcpy(runtime->native.install_dir, service->install_dir);
    runtime->native.restart_refused = !service->restart_ready;
    runtime->native.trusted = service->trusted;
    oc_ni_dispatcher_set_trust(&runtime->dispatcher, service->trusted ? OC_NI_TRUST_TRUSTED : OC_NI_TRUST_SAFE);
    /* No trusted approval on the Amiga yet: in SAFE, sensitive mutations
     * (system locations, programs, app.update) are refused (#13). */
    oc_ni_dispatcher_set_trusted_approval(&runtime->dispatcher, NULL, NULL);
    node_protect_state(service, &runtime->dispatcher);

    memset(&config, 0, sizeof(config));
    config.host = service->host;
    config.port = service->port;
    config.secure = service->secure;
    config.tls_fingerprint = service->tls_fingerprint;
    config.gateway_id = service->gateway_id;
    config.credential_path = service->credential_path;
    config.client_version = OC_APP_VERSION;
    config.display_name = service->name_follow.session;
    config.bootstrap_is_shared_token = 1;
    config.ping_interval_ms = 30000UL;
    config.pong_timeout_ms = 15000UL;
    config.max_results = 0UL;
    config.audit = audit;
    config.update_applied = update_applied;
    config.online = node_online;
    config.relogin_wanted = node_relogin_wanted;
    config.pairing = &service->pairing;
    config.paired = pending_installed;
    config.hook_user = service;
    oc_amiga_worker_progress(context, 1U, 0UL);

    backoff = NODE_BACKOFF_MIN_S;
    sessions = 0UL;
    *code = 0L;
    for (;;) {
        /* Each login announces the name currently saved in the prefs. */
        (void)take_name_check(service);
        node_refresh_name(service);
        config.display_name = oc_device_name_follow_begin(&service->name_follow);
        oc_node_status_set(service->status, OC_NODE_STATE_CONNECTING, OC_NODE_END_NONE);
        end = oc_node_session_run(context, &config, &identity, runtime, &random, &stats);
        if (end == OC_NODE_SESSION_CANCELLED || oc_amiga_worker_cancel_requested(context)) break;
        if (end == OC_NODE_SESSION_RELOGIN) {
            /* Ended on purpose while idle: log in again at once, without a
             * backoff. The pending flag was the only trigger and the next
             * login clears it, so this cannot repeat by itself. */
            sessions++;
            format_ulong(number, stats.results);
            node_log(end_text(end), "; results sent: ", number);
            backoff = NODE_BACKOFF_MIN_S;
            continue;
        }
        oc_node_status_set(service->status, OC_NODE_STATE_OFFLINE, end_reason(end));
        if (stats.was_online) {
            sessions++;
            format_ulong(number, stats.results);
            node_log("Connection closed; results sent: ", number, NULL);
            backoff = NODE_BACKOFF_MIN_S;
        } else {
            const char *tls_error;
            tls_error = tls_error_text(runtime->ws.last_socket_result);
            if (tls_error != NULL) node_log("Error: ", tls_error, NULL);
        }
        if (end == OC_NODE_SESSION_CREDENTIALS_FAILED) {
            /* Retrying cannot repair a missing or foreign credential file. */
            node_log("Error: ", end_text(end), NULL);
            *code = 20L;
            break;
        }
        if (end == OC_NODE_SESSION_REJECTED && backoff < NODE_REJECTED_BACKOFF_S)
            backoff = NODE_REJECTED_BACKOFF_S;
        format_ulong(number, backoff);
        node_log(end_text(end), "; retrying in seconds: ", number);
        if (wait_seconds(context, backoff)) break;
        backoff = backoff * 2UL > NODE_BACKOFF_MAX_S ? NODE_BACKOFF_MAX_S : backoff * 2UL;
    }
    format_ulong(number, sessions);
    node_log("Node stopped; sessions: ", number, NULL);
    oc_pairing_wipe(&service->pairing);
    oc_identity_wipe(&identity);
    oc_drbg_wipe(&drbg);
    memset(runtime, 0, sizeof(*runtime));
    FreeVec(runtime);
    return *code == 0L ? OC_WORKER_OUTCOME_CANCELLED : OC_WORKER_OUTCOME_FAILED;
}

/* A pending update for this very version is confirmed by a connection. */
static void confirm_update(node_service *service)
{
    char path[OC_UPDATE_PATH_MAX];
    char version[OC_UPDATE_VERSION_MAX + 2U];
    BPTR file;
    LONG got;
    LONG i;
    if (!oc_update_join(path, sizeof(path), service->install_dir, OC_UPDATE_PENDING_NAME, NULL)) return;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (file == (BPTR)0) return;
    got = Read(file, version, (LONG)sizeof(version) - 1L);
    Close(file);
    if (got <= 0L) return;
    version[got] = '\0';
    for (i = 0L; i < got; i++) if (version[i] == '\n') version[i] = '\0';
    if (strcmp(version, OC_APP_VERSION) != 0) return;
    if (DeleteFile((CONST_STRPTR)path)) node_log("Update confirmed: ", OC_APP_VERSION, " is online");
}

static void observe(void *user, const oc_worker_event *event, oc_worker_result result)
{
    if (result != OC_WORKER_OK || event->kind != OC_WORKER_EVENT_PROGRESS) return;
    if (event->stage == 2U) {
        node_log("Connected to the Gateway", NULL, NULL);
        confirm_update((node_service *)user);
    }
}

static void audit(void *user, const char *line)
{
    (void)user;
    node_log("Run: ", line, NULL);
}

/*
 * Runs in the worker after the app.update result was sent: starts
 * OpenClawStart RESTART detached. It CTRL-Cs this node, starts the new
 * binary, and rolls back when the new node does not come online.
 */
static void update_applied(void *user, const oc_update_manifest *manifest)
{
    node_service *service;
    char command[NODE_RESTART_COMMAND_MAX];
    struct TagItem tags[5];
    BPTR input;
    BPTR output;
    service = (node_service *)user;
    /* (#97) Checked at the start (amiga_app_update refuses otherwise), so
     * this only fails if that check was bypassed; never a partial line. */
    if (!service->restart_ready ||
        !oc_update_node_restart_command(service->install_dir, manifest->confirm_seconds,
            service->arguments, command, sizeof(command))) {
        node_log("Error: restart after update not possible (start arguments cannot be repeated)",
            NULL, NULL);
        return;
    }
    input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    output = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    if (input == (BPTR)0 || output == (BPTR)0) {
        if (input != (BPTR)0) Close(input);
        if (output != (BPTR)0) Close(output);
        node_log("Error: restart after update not possible (NIL:)", NULL, NULL);
        return;
    }
    tags[0].ti_Tag = SYS_Input;
    tags[0].ti_Data = (ULONG)input;
    tags[1].ti_Tag = SYS_Output;
    tags[1].ti_Data = (ULONG)output;
    tags[2].ti_Tag = SYS_Asynch;
    tags[2].ti_Data = TRUE;
    tags[3].ti_Tag = NP_StackSize;
    tags[3].ti_Data = 16384UL;
    tags[4].ti_Tag = TAG_DONE;
    tags[4].ti_Data = 0UL;
    node_log("Update ", manifest->version, " installed; node restarts");
    /* Asynchronous: the new process owns and closes both streams. */
    if (SystemTagList((CONST_STRPTR)command, tags) == -1L) {
        Close(input);
        Close(output);
        node_log("Error: cannot run OpenClawStart RESTART: ", command, NULL);
    }
}

/* ASCII case-insensitive prefix test (no utility.library needed). */
static int starts_nocase(const char *text, const char *prefix)
{
    for (; *prefix != '\0'; text++, prefix++) {
        char a;
        char b;
        a = *text;
        b = *prefix;
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

/* EXEC=TRUSTED|SAFE (case-insensitive); returns -1 for anything else. */
static int parse_exec(const char *text)
{
    char value[16];
    size_t i;
    if (!starts_nocase(text, "EXEC=")) return -1;
    for (i = 0U; i + 1U < sizeof(value) && text[5U + i] != '\0' && text[5U + i] != '\n' &&
            text[5U + i] != '\r' && text[5U + i] != ' '; i++)
        value[i] = text[5U + i];
    value[i] = '\0';
    if (starts_nocase(value, "TRUSTED") && value[7] == '\0') return 1;
    if (starts_nocase(value, "SAFE") && value[4] == '\0') return 0;
    return -1;
}

/* (#97) Builds service->arguments and checks that the complete restart
 * line (the longest CONFIRM= value) fits as well. 1 ready, 0 not (then
 * service->arguments is ""), -1 no memory for the check (likewise not
 * ready). The line is checked in a transient block, so the start's stack
 * does not carry it. */
static int restart_line_check(node_service *service, int argc, char **argv)
{
    char *command;
    int ok;
    if (!oc_update_node_arguments(argc, (const char *const *)argv, service->arguments,
            sizeof(service->arguments)))
        return 0;
    /* Without a drawer there is no app.update; nothing to repeat. */
    if (service->install_dir[0] == '\0') return 1;
    command = (char *)AllocVec(NODE_RESTART_COMMAND_MAX, MEMF_ANY);
    if (command == NULL) {
        service->arguments[0] = '\0';
        return -1;
    }
    ok = oc_update_node_restart_command(service->install_dir, OC_UPDATE_CONFIRM_SECONDS_LONGEST,
        service->arguments, command, NODE_RESTART_COMMAND_MAX);
    FreeVec(command);
    if (!ok) service->arguments[0] = '\0';
    return ok;
}

/* Install drawer, endpoint and trust mode (prefs file, then the optional
 * argument), and the argument line for a restart. Returns 1 when ready, 0
 * on an error, -1 when no Gateway address is configured yet. */
static int node_setup(node_service *service, int argc, char **argv)
{
    char path[OC_UPDATE_PATH_MAX];
    char line[OC_CONFIG_LINE_CAPACITY];
    BPTR lock;
    BPTR file;
    int prefs_invalid;
    char label[OC_DEVICE_NAME_UTF8_CAPACITY];
    int name_invalid;
    lock = GetProgramDir();
    if (lock == (BPTR)0 || !NameFromLock(lock, (STRPTR)service->install_dir, (LONG)sizeof(service->install_dir)))
        service->install_dir[0] = '\0';
    service->trusted = 0;
    prefs_invalid = 0;
    service->prefs_path[0] = '\0';
    if (service->install_dir[0] != '\0' &&
        oc_update_join(path, sizeof(path), service->install_dir, NODE_PREFS_NAME, NULL)) {
        strcpy(service->prefs_path, path);
        /* review4 #10: fail closed: a busy or unrecoverable prefs file
         * would start the node without its Gateway and trust mode. */
        if (!node_prefs_open(path)) return 0;
        file = Open((CONST_STRPTR)path, MODE_OLDFILE);
        if (file != (BPTR)0) {
            while (FGets(file, (STRPTR)line, (ULONG)sizeof(line)) != NULL) {
                int mode;
                mode = parse_exec(line);
                if (mode >= 0) service->trusted = mode;
                else if (starts_nocase(line, "HOST=")) {
                    size_t length;
                    length = strcspn(line + 5U, "\r\n");
                    if (length != 0U && length < sizeof(service->host)) {
                        memcpy(service->host, line + 5U, length);
                        service->host[length] = '\0';
                    } else prefs_invalid = 1;
                } else if (starts_nocase(line, "PORT=")) {
                    unsigned long value;
                    value = strtoul(line + 5U, NULL, 10);
                    if (value >= 1UL && value <= 65535UL)
                        service->port = (unsigned int)value;
                    else prefs_invalid = 1;
                } else if (starts_nocase(line, "TLS=")) {
                    if ((line[4] == '0' || line[4] == '1') &&
                        (line[5] == '\0' || line[5] == '\n' || line[5] == '\r'))
                        service->secure = line[4] == '1';
                    else prefs_invalid = 1;
                } else if (starts_nocase(line, "TLSFINGERPRINT=")) {
                    size_t length;
                    length = strcspn(line + 15U, "\r\n");
                    if (length < sizeof(service->tls_fingerprint)) {
                        memcpy(service->tls_fingerprint, line + 15U, length);
                        service->tls_fingerprint[length] = '\0';
                    } else prefs_invalid = 1;
                }
            }
            Close(file);
        }
        node_prefs_close();
    }
    if (service->tls_fingerprint[0] != '\0') {
        unsigned char parsed[OC_TLS_SHA256_BYTES];
        if (!oc_tls_fingerprint_parse(service->tls_fingerprint, parsed))
            prefs_invalid = 1;
    }
    /* DEVICENAME= is only a label: an invalid one falls back to the default
     * and never stops the node. Startup and the live re-read (CTRL-F, each
     * login) use the same reader, so they always agree. */
    strcpy(label, OC_DEVICE_NAME_NODE_DEFAULT);
    if (node_read_label(service, label, sizeof(label), &name_invalid) && name_invalid)
        node_log("Warning: invalid device name ignored", NULL, NULL);
    oc_device_name_follow_init(&service->name_follow, label);
    if (prefs_invalid) {
        node_log("Error: invalid TLS setting; no fallback to WS", NULL, NULL);
        return 0;
    }
    if (service->host[0] == '\0') {
        /* A fresh install: nothing to connect to, so no retries either. */
        node_log("No Gateway configured: in the chat window enter the address and token under "
            "Project/Settings > Connection; the node then starts by itself. "
            "Node stopped.", NULL, NULL);
        return -1;
    }
    if (argc == 8) {
        int mode;
        mode = parse_exec(argv[7]);
        if (mode >= 0) service->trusted = mode;
        else node_log("Warning: unknown argument ignored: ", argv[7], NULL);
    }
    /* (#97) All or nothing: either every argument in its place, or no
     * restart line and app.update with a restart is refused up front. The
     * running node itself is not affected. */
    {
        int check;
        check = restart_line_check(service, argc, argv);
        service->restart_ready = check > 0;
        if (check < 0)
            node_log("Warning: no memory to check the restart line; app.update with a restart "
                "will be refused, nothing is changed", NULL, NULL);
        else if (check == 0)
            node_log("Warning: the start arguments are too long or not quotable for the restart "
                "after an update; app.update with a restart will be refused, nothing is changed",
                NULL, NULL);
    }
    node_log(service->trusted ? "Execution mode TRUSTED: every command and file change without approval"
        : "Execution mode SAFE: approvals as before", NULL, NULL);
    /* The prefs select only the transport. The credential identity stays the
     * launcher's GATEWAY_ID argument ("local-gateway" since 0.3), so moving
     * the node to WSS or another port keeps its existing pairing. */
    if (service->secure) {
        unsigned char fingerprint[OC_TLS_SHA256_BYTES];
        if (!oc_tls_fingerprint_parse(service->tls_fingerprint, fingerprint)) {
            node_log("Error: TLS=1 needs a valid SHA-256 fingerprint", NULL, NULL);
            return 0;
        }
        node_log("Transport WSS with AmiSSL and certificate pin", NULL, NULL);
    } else {
        node_log("Transport WS without TLS", NULL, NULL);
    }
    {
        char number[12];
        format_ulong(number, (unsigned long)service->port);
        node_log("Gateway: ", service->host, NULL);
        node_log("Port: ", number, NULL);
    }
    if (service->install_dir[0] != '\0') node_log("Programmverzeichnis: ", service->install_dir, NULL);
    return 1;
}

/* The worker installed the pending token's pairing (oc_node_session_config):
 * the token is spent; only exactly it goes, other entries stay. Should the
 * rewrite fail, it stays behind harmlessly: the record now works, so it is
 * read only if that record is ever unusable, and then it replaces nothing
 * unless it authenticates again. */
static void pending_installed(void *user, int consume_failed)
{
    node_service *service;
    service = (node_service *)user;
    if (consume_failed)
        node_log("Warning: the Gateway token file could not be rewritten: ", service->token_path,
            NULL);
    else
        node_log("Paired; the start token was used", NULL, NULL);
}

/*
 * The node's start (#4/#5). The record keeps the launcher's fixed gateway
 * id, so an endpoint move keeps the pairing (by design since 0.3); its
 * transport and pin are part of the record (oc_credstore v2) and the
 * device token is never presented over another one, nor is a record of
 * an earlier version used. When there is no usable record, a pending
 * token for exactly this connection (or, without any record, the
 * installer's unbound one) is chosen (service->pairing, oc_pairing.h) and
 * the session logs in with it from memory; the stored record stays as it
 * is until that login succeeded, and only if the token is then still the
 * one pending and the record unchanged is the record installed and the
 * token consumed, under the token lock Settings also takes. A
 * spent token left in the file (its removal failed earlier, the program
 * stopped) is rejected by the Gateway and displaces nothing.
 */
/*
 * #117: a pairing of OpenClawNode 1.0.20 or earlier (a version-1 record)
 * is taken over for the transport this start uses: node_setup read it
 * from OpenClawNode.prefs exactly as 1.0.20 did (missing TLS= is WS, the
 * last line wins, an invalid one stops the node before this). The record
 * stays byte for byte as it is (an earlier version still reads it); an
 * adoption once written - here or by the chat's start - is never changed,
 * so prefs changed later never take the token to another transport.
 */
static void adopt_earlier_pairing(node_service *service, const char *transport)
{
    oc_credential credential;
    oc_credstore_result result;
    const char *list[1];
    result = oc_credstore_load_for(service->credential_path, service->gateway_id, transport,
        &credential);
    oc_credential_wipe(&credential);
    if (result != OC_CREDSTORE_TRANSPORT_UNKNOWN) return;
    list[0] = transport;
    result = oc_credstore_adopt(service->credential_path, service->gateway_id, list, 1U, 1);
    if (result == OC_CREDSTORE_OK &&
        oc_credstore_load_for(service->credential_path, service->gateway_id, transport,
            &credential) == OC_CREDSTORE_OK)
        node_log("Pairing of an earlier version kept for ",
            strcmp(transport, "ws") == 0 ? "WS" : "WSS with its certificate pin", NULL);
    else
        node_log("Pairing of an earlier version not taken over (decided for another "
            "connection, or not readable): ", service->credential_path, NULL);
    oc_credential_wipe(&credential);
}

static int install_bootstrap_token(node_service *service, const char *token_path)
{
    char binding[OC_TOKEN_BINDING_CAPACITY];
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    oc_token_store_ops ops;
    oc_credential credential;
    oc_pairing_result chosen;
    oc_pairing_init(&service->pairing);
    oc_token_store_amiga_ops(&ops, OC_TOKEN_STORE_WAIT_NODE);
    if (!oc_token_binding_of(service->host, service->port, service->secure,
            service->tls_fingerprint, binding, sizeof(binding)) ||
        !oc_token_transport_of(service->secure, service->tls_fingerprint, transport,
            sizeof(transport))) {
        /* Never reached with valid prefs (node_setup checks them). */
        node_log("Error: the Gateway address is not usable", NULL, NULL);
        return 0;
    }
    adopt_earlier_pairing(service, transport);
    chosen = oc_pairing_start(&service->pairing, &ops, token_path, service->credential_path,
        service->gateway_id, transport, binding, &credential);
    /* The session chooses (and checks) again before every login. */
    oc_credential_wipe(&credential);
    switch (chosen) {
    case OC_PAIRING_RECORD:
        /* Paired: a pending token for this connection is not needed; those
         * of other connections stay. A failed removal is harmless (above). */
        if (oc_token_store_forget(&ops, token_path, binding) != OC_TOKEN_STORE_OK)
            node_log("Warning: the Gateway token file could not be rewritten: ", token_path, NULL);
        return 1;
    case OC_PAIRING_PENDING:
        node_log("Pairing with the start token; the stored pairing stays until it succeeded",
            NULL, NULL);
        return 1;
    case OC_PAIRING_NO_TOKEN:
        if (service->pairing.loaded == OC_CREDSTORE_NOT_FOUND)
            node_log("Error: neither credentials nor a Gateway token for this Gateway: ", binding,
                NULL);
        else
            node_log("Error: paired over another transport or certificate, or by an earlier "
                "version; enter a new token for this connection or switch back: ", binding, NULL);
        return 0;
    case OC_PAIRING_TOKEN_INVALID:
        node_log("Error: the Gateway token for this connection is not valid: ", token_path, NULL);
        return 0;
    case OC_PAIRING_BUSY:
        node_log("Error: the Gateway token file is in use or unreadable: ", token_path, NULL);
        return 0;
    default:
        node_log("Error: credentials unreadable: ", service->credential_path, NULL);
        return 0;
    }
}

int main(int argc, char **argv)
{
    struct MsgPort *port;
    oc_amiga_worker worker;
    oc_worker_request request;
    node_service service;
    unsigned long port_value;
    ULONG port_signal;
    int setup;
    if (argc != 7 && argc != 8) {
        printf("usage: OpenClawNode HOST|- PORT IDENTITY CREDENTIALS GATEWAY_ID TOKENFILE [EXEC=SAFE|TRUSTED]\n");
        return 20;
    }
    port_value = strtoul(argv[2], NULL, 10);
    if (port_value == 0UL || port_value > 65535UL ||
        strlen(argv[1]) >= sizeof(service.host) ||
        strlen(argv[5]) >= sizeof(service.gateway_id))
        return 20;
    memset(&service, 0, sizeof(service));
    /* HOST "-" (the shipped launcher) takes the address only from
     * OpenClawNode.prefs, which Einstellungen > Verbindung writes. Older
     * launchers name a real host; HOST= in the prefs still wins. */
    if (strcmp(argv[1], "-") != 0) strcpy(service.host, argv[1]);
    service.port = (unsigned int)port_value;
    service.identity_path = argv[3];
    service.credential_path = argv[4];
    service.token_path = argv[6];
    strcpy(service.gateway_id, argv[5]);
    /* The log is kept across restarts (an update's watchdog writes to it);
     * node_log bounds it. */
    node_log("OpenClaw Node " OC_APP_VERSION " started", NULL, NULL);
    setup = node_setup(&service, argc, argv);
    if (setup < 0) return 5;
    if (setup == 0) return 20;
    node_read_chat_paths(&service);
    if (!install_bootstrap_token(&service, argv[6])) return 20;

    port = CreateMsgPort();
    if (port == NULL) return 20;
    /* Local status for the chat window; the node works without it. */
    service.status = oc_node_status_publish(service.host, service.port, service.secure, OC_APP_VERSION);
    oc_amiga_worker_init(&worker, port, observe, &service);
    oc_worker_request_init(&request, 2U, "/openclaw", port_value);
    if (oc_amiga_worker_start(&worker, &request, service_body, &service) != OC_WORKER_OK) {
        oc_node_status_withdraw(service.status);
        DeleteMsgPort(port);
        node_log("Error: the worker could not be started", NULL, NULL);
        return 20;
    }
    port_signal = 1UL << port->mp_SigBit;
    for (;;) {
        ULONG signals;
        oc_amiga_worker_dispatch(port);
        if (oc_amiga_worker_finished(&worker)) break;
        signals = Wait(port_signal | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
        if (signals & SIGBREAKF_CTRL_F) {
            /* Only a hint to re-read DEVICENAME=; the worker checks its own
             * prefs file when idle, so a stray CTRL-F changes nothing. */
            Forbid();
            service.name_check = 1L;
            Permit();
        }
        if (signals & SIGBREAKF_CTRL_C) {
            node_log("CTRL-C received; closing the connection in order", NULL, NULL);
            oc_node_status_set(service.status, OC_NODE_STATE_STOPPING, OC_NODE_END_NONE);
            (void)oc_amiga_worker_cancel(&worker);
        }
    }
    oc_amiga_worker_dispatch(port);
    /* The worker has exited: the status cannot outlive the node. */
    oc_node_status_withdraw(service.status);
    DeleteMsgPort(port);
    return worker.job.code == 0L ? 0 : (int)worker.job.code;
}
