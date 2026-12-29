#ifndef OPENCLAW_OC_NODE_INVOKE_H
#define OPENCLAW_OC_NODE_INVOKE_H

#include <stddef.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_update.h"

/*
 * Bounded node.invoke dispatcher and read/write Amiga capability core.
 *
 * The core parses bounded node.invoke request / cancel JSON, tracks active
 * invocations with exactly-once progress and result emission per request id,
 * and dispatches commands through injected platform callbacks. It never
 * touches the filesystem, screen, or shell itself, so it builds and is fully
 * tested on the host; the native layer supplies real callbacks on AmigaOS.
 *
 * Safety contract enforced here, independent of the platform layer:
 *   - every filesystem path must be an explicit absolute AmigaDOS path
 *     (oc_amiga_path), rejecting relative paths and parent traversal;
 *   - params, write payloads, and result payloads are capped; oversized
 *     platform output is truncated and flagged in the result;
 *   - mutating commands require an idempotency key, and a replayed key is
 *     answered from the recorded outcome without re-invoking the platform;
 *   - the owner chooses the trust mode (oc_ni_dispatcher_set_trust):
 *     SAFE (default): destructive operations (fs.delete, fs.rename, app.update,
 *     overwriting or appending fs.writeFile) require an explicit
 *     "approved":true (or "approval":"approved") in their params, and
 *     system.run.prepare reports ask:off only for a small read-only list
 *     (C:List without TO, C:Version without arguments, judged on the
 *     whole line); a deny in any approval field wins over an approval;
 *     TRUSTED: the owner trusts every agent with access to this node:
 *     prepare reports ask:off for every command, so the Gateway forwards
 *     system.run without an approval record, and fs mutations need no
 *     "approved". Overwriting still needs an explicit "overwrite":true;
 *   - system.run follows the Gateway's forwarding contract: a command that
 *     system.run.prepare reported as ask:off runs without approval fields
 *     (the Gateway strips them); in SAFE mode any other command needs the
 *     Gateway's approved/approvalDecision or an approvalSource of
 *     auto-review or ask-fallback. When a systemRunPlan is present, its
 *     commandText is what runs and the raw command must match it or its
 *     preview;
 *   - in both modes fs.* refuses the installation's own state files
 *     (identity, tokens, credential records, OpenClawNode.prefs,
 *     Companion.prefs, update records), matched case-insensitively on the
 *     last path component, and every path the owner registered with
 *     oc_ni_dispatcher_protect_path (custom identity, credential and token
 *     files: the file, its siblings name.*, and for fs.rename/fs.delete the
 *     drawers above it). A registration that does not fit refuses fs.*
 *     altogether (fail closed);
 *   - SAFE mode does not take a caller-supplied approval alone for a
 *     sensitive mutation (#13, #16, #17): app.update, and fs.writeFile,
 *     fs.mkdir, fs.rename or fs.delete touching a system command or
 *     startup location (C:, S:, L:, LIBS:, DEVS:, ENV:, ENVARC:, REXX:,
 *     LOCALE:, FONTS:, KEYMAPS:, PRINTERS:, CLASSES:, STORAGE:, or a C, S,
 *     L, Libs, Devs, WBStartup, Expansion, Prefs, Rexxc, Classes, Locale,
 *     Fonts, Keymaps or Storage drawer at the top of any volume) or an installed program of this node, even
 *     when the file is new. Such a request needs a trusted approval
 *     (oc_ni_dispatcher_set_trusted_approval); without one it is refused.
 *     A deny still wins. Assigns or links to these places under other
 *     names cannot be seen here;
 *   - every object the node reads (frame, payload, params, run plan,
 *     manifest entries) must not repeat a key, and must not spell an
 *     identifier-like key with backslash-u escapes: a JSON reader that keeps the
 *     last duplicate or decodes the escape would see another request than
 *     this one. Such a request is refused as malformed;
 *   - every executed command and every mutation (and every refusal) leaves
 *     one audit line (oc_ni_take_audit) for the node log;
 *   - invocations carry an optional timeout and a cooperative cancel flag;
 *     a cancelled or expired invocation resolves to an error result. Times
 *     are milliseconds: the owner advances the clock with
 *     oc_ni_dispatcher_set_now before each request and again before a
 *     late answer such as a screen.snapshot (C-M1, #47). The clock may
 *     wrap (a 32-bit millisecond clock does after 49.7 days): only the
 *     time elapsed since oc_ni_begin counts, never an absolute deadline;
 *   - an invocation id that already has an answer may come again: it
 *     takes over its old slot, so ids never occupy two slots and retired
 *     slots are reused (#54);
 *   - system.run never waits without a bound (C-H2): the effective limit is
 *     the params' timeoutMs (otherwise OC_NI_RUN_TIMEOUT_DEFAULT_MS),
 *     clamped to [OC_NI_RUN_TIMEOUT_MIN_MS, OC_NI_RUN_TIMEOUT_MAX_MS], and
 *     never later than the envelope's timeoutMs minus
 *     OC_NI_RUN_REPLY_MARGIN_MS (break grace, one poll, cleanup and send),
 *     so the answer reaches the Gateway before it stops waiting. An
 *     envelope too short for OC_NI_RUN_TIMEOUT_MIN_MS plus that margin is
 *     refused before admission: nothing starts and no approval is asked
 *     for. A platform with system_run_bounded runs the command under that
 *     limit, breaks it on expiry, cancel or a lost connection and reports
 *     timedOut:true (exitCode null when it is unknown). A run whose end
 *     could not be confirmed never reports success. SAFE, approval,
 *     deny-wins and run-plan checks are unchanged;
 *   - a system.run command line is one shell line (oc_ni_run_line_ok),
 *     checked once here before admission and again by the native layer;
 *   - system.run runs with a stack of OC_NI_RUN_STACK_BYTES (#50), and in
 *     its cwd when one is given (#51): params cwd, else the approved
 *     systemRunPlan's cwd. It must be an absolute AmigaDOS path; when
 *     both are given they must be equal (approval-plan-mismatch), and a
 *     cwd the native layer cannot enter fails the run before it starts.
 *     system.run.prepare refuses a cwd that system.run would refuse.
 *     A run with a cwd that needs an approval (SAFE, not on the ask:off
 *     list) must carry a systemRunPlan with exactly that cwd, also when
 *     the Gateway authorized it. With a cwd the line's program must be an
 *     absolute path (oc_ni_run_line_cwd_ok): the shell looks a bare name
 *     up in the current directory, so the cwd would decide what runs.
 *     The native layer runs with a cwd only while the script's helper
 *     commands (oc_ni_run_script_helper) are resident, so no file in the
 *     cwd can stand in for them. A platform without system_run_bounded
 *     refuses prepare and run with a cwd before any approval;
 *   - an idempotent replay of a run that timed out, was cancelled or whose
 *     end was not confirmed answers that, not a plain success; a replay of
 *     a run that ended carries the run's exitCode, success and timedOut
 *     like the original answer, with empty stdout/stderr marked truncated
 *     (the output is not kept) and an "idempotent-replay" note (#55). A
 *     replay is bound to the effective command line and cwd it recorded:
 *     the same idempotencyKey with another line or cwd is refused
 *     (idempotency-mismatch), neither replayed nor run;
 *   - every request whose id and nodeId could be read is answered with
 *     exactly one valid node.invoke.result (oc_ni_respond), including
 *     malformed params, rejected paths, and internal failures. Platform
 *     failures carry the AmigaDOS IoErr code and its Fault() text.
 */

/* SHA-256 node ids are 64 hexadecimal characters plus the terminator. */
#define OC_NI_ID_MAX 65U
#define OC_NI_PATH_MAX 256U
/* Chunked uploads: one fs.writeFile carries up to 45055 base64 characters
 * (33789 bytes; remote-update.mjs sends 32 KiB chunks), so a frame stays
 * well inside the node's 64 KiB WebSocket message buffer. The params copy
 * and the data live in the (heap) request, not on the 64 KiB worker stack. */
#define OC_NI_DATA_MAX 45056U
#define OC_NI_PARAMS_MAX 49152U
#define OC_NI_AUDIT_MAX 400U
#define OC_NI_CMDLINE_MAX 256U
#define OC_NI_ARGV_JSON_MAX 512U
#define OC_NI_CONTEXT_MAX 256U
#define OC_NI_WHICH_MAX 16U
#define OC_NI_BIN_MAX 64U
#define OC_NI_OUTPUT_MAX 8192U
#define OC_NI_SCRATCH_MAX 12288U
#define OC_NI_SLOTS 8U
#define OC_NI_IDEMPOTENCY_MAX 16U
#define OC_NI_PREPARE_MAX 4U

/* system.run limits in milliseconds (C-H2). */
#define OC_NI_RUN_TIMEOUT_DEFAULT_MS 120000UL
#define OC_NI_RUN_TIMEOUT_MIN_MS 1000UL
#define OC_NI_RUN_TIMEOUT_MAX_MS 3600000UL
/* After a break (CTRL-C/CTRL-D) the child gets this long to end; then it
 * is left running on its own and the node no longer waits for it. */
#define OC_NI_RUN_BREAK_GRACE_MS 3000UL
/* The native layer checks a running command this often. */
#define OC_NI_RUN_POLL_MS 250UL
/* After the command ended: at most this long to confirm the shell left
 * and to collect the output. */
#define OC_NI_RUN_CLEANUP_MS 2000UL
/* Building and sending the answer, and clock granularity (1/50 s). */
#define OC_NI_RUN_SEND_SLACK_MS 750UL
/* Stack for system.run (#50): the shell process (NP_StackSize) and the
 * command it runs (the script's Stack line) - the node worker has no CLI
 * whose default stack it could pass on, so DOS would use its minimum. */
#define OC_NI_RUN_STACK_BYTES 32768UL
/* Longest single wait while the end is being confirmed; the last wait
 * is cut to what is left of OC_NI_RUN_CLEANUP_MS (L1). */
#define OC_NI_RUN_CLEANUP_STEP_MS 100UL
/* What the supervision itself may take beyond the limit (L1): the limit
 * is noticed up to one poll late, the end of the grace up to one more
 * poll late, then the confirmation. oc_ni_run_supervise stays within
 * timeout + OC_NI_RUN_SUPERVISE_EXTRA_MS plus the cost of three checks
 * (the polls at the limit and at the end of the grace, the last
 * confirmation); those, sending and clock granularity are the slack. */
#define OC_NI_RUN_SUPERVISE_EXTRA_MS \
    (OC_NI_RUN_BREAK_GRACE_MS + 2UL * OC_NI_RUN_POLL_MS + OC_NI_RUN_CLEANUP_MS)
#define OC_NI_RUN_REPLY_MARGIN_MS (OC_NI_RUN_SUPERVISE_EXTRA_MS + OC_NI_RUN_SEND_SLACK_MS)
/* A child never seen alive needs its released output and this much time
 * before the wait for it ends; that alone never proves its end. */
#define OC_NI_RUN_START_WINDOW_MS 5000UL
/* Worst-case busy answer (oc_ni_while_running): two fully escaped ids. */
#define OC_NI_BUSY_REPLY_MAX (2U * (6U * (OC_NI_ID_MAX - 1U) + 2U) + 256U)
/* params timeoutTicks (1/50 s, legacy) in milliseconds. */
#define OC_NI_MS_PER_TICK 20UL

typedef enum oc_ni_result {
    OC_NI_OK = 0,
    OC_NI_INVALID_ARGUMENT = 1,
    OC_NI_PARSE_ERROR = 2,
    OC_NI_WRONG_TYPE = 3,
    OC_NI_UNSUPPORTED_COMMAND = 4,
    OC_NI_PARAMS_TOO_LARGE = 5,
    OC_NI_MISSING_PARAM = 6,
    OC_NI_PATH_REJECTED = 7,
    OC_NI_BUSY = 8,
    OC_NI_DUPLICATE_ID = 9,
    OC_NI_UNKNOWN_ID = 10,
    OC_NI_RESULT_ALREADY_EMITTED = 11,
    OC_NI_BUFFER_TOO_SMALL = 12
} oc_ni_result;

typedef enum oc_ni_command {
    OC_NI_CMD_NONE = 0,
    OC_NI_CMD_DEVICE_INFO = 1,
    OC_NI_CMD_DEVICE_STATUS = 2,
    OC_NI_CMD_FS_LIST_DIR = 3,
    OC_NI_CMD_FS_READ_FILE = 4,
    OC_NI_CMD_FS_WRITE_FILE = 5,
    OC_NI_CMD_FS_MKDIR = 6,
    OC_NI_CMD_FS_RENAME = 7,
    OC_NI_CMD_FS_DELETE = 8,
    OC_NI_CMD_SYSTEM_WHICH = 9,
    OC_NI_CMD_SYSTEM_RUN_PREPARE = 10,
    OC_NI_CMD_SYSTEM_RUN = 11,
    OC_NI_CMD_SCREEN_SNAPSHOT = 12,
    OC_NI_CMD_FS_HASH = 13,
    OC_NI_CMD_APP_UPDATE = 14
} oc_ni_command;

typedef enum oc_ni_trust {
    OC_NI_TRUST_SAFE = 0,
    OC_NI_TRUST_TRUSTED = 1
} oc_ni_trust;

typedef enum oc_ni_approval {
    OC_NI_APPROVAL_NONE = 0,
    OC_NI_APPROVAL_APPROVED = 1,
    OC_NI_APPROVAL_DENIED = 2
} oc_ni_approval;

typedef struct oc_ni_request {
    char id[OC_NI_ID_MAX];
    char node_id[OC_NI_ID_MAX];
    oc_ni_command command;
    char path[OC_NI_PATH_MAX];
    char to_path[OC_NI_PATH_MAX];
    char params_json[OC_NI_PARAMS_MAX + 1U];
    char data[OC_NI_DATA_MAX];
    size_t data_length;
    int has_offset;                 /* fs.writeFile "offset": append there */
    unsigned long offset;
    int data_present;
    int binary_data;
    int read_base64;
    char command_line[OC_NI_CMDLINE_MAX];
    char approval_plan_command_line[OC_NI_CMDLINE_MAX];
    char approval_plan_preview[OC_NI_CMDLINE_MAX];
    int has_plan;
    int gateway_authorized; /* approvalSource auto-review / ask-fallback */
    char command_argv_json[OC_NI_ARGV_JSON_MAX];
    char cwd[OC_NI_CONTEXT_MAX];
    char plan_cwd[OC_NI_CONTEXT_MAX]; /* systemRunPlan.cwd; "" = none/null */
    char agent_id[OC_NI_CONTEXT_MAX];
    char session_key[OC_NI_CONTEXT_MAX];
    char bins[OC_NI_WHICH_MAX][OC_NI_BIN_MAX];
    unsigned int bin_count;
    char idempotency_key[OC_NI_ID_MAX];
    char prepare_token[OC_NI_ID_MAX];
    oc_ni_approval approval;
    int overwrite;
    unsigned long max_output_bytes; /* 0 = default cap */
    unsigned long timeout_ms;       /* envelope timeoutMs (or params timeoutTicks * 20); 0 = none */
    unsigned long run_timeout_ms;   /* system.run params timeoutMs; 0 = none */
    unsigned long max_width;        /* screen.snapshot; 0 = native */
    unsigned long max_height;       /* screen.snapshot; 0 = native */
    oc_update_manifest update;      /* app.update */
} oc_ni_request;

/* A PNG produced by the platform for screen.snapshot. */
typedef struct oc_ni_image {
    const unsigned char *png;
    size_t png_length;
    unsigned long width;
    unsigned long height;
} oc_ni_image;

/* How a bounded system.run ended (system_run_bounded). */
typedef struct oc_ni_run_outcome {
    int has_exit_code;   /* exit_code is the command's return code */
    long exit_code;
    int timed_out;       /* the limit expired; the command was broken */
    int cancelled;       /* cancel or node shutdown; the command was broken */
    int abandoned;       /* its end was not confirmed (still running after the
                          * grace period, or never seen and no record); its
                          * resources were left to it. Never a success. */
} oc_ni_run_outcome;

/*
 * Platform callbacks. Each returns 0 on success or a positive error code
 * reported verbatim in the error result. Query callbacks write at most `cap`
 * bytes and set `*len`. The payload kind is fixed per command:
 * device_info/device_status build a JSON object, sent whole; fs_list_dir
 * a JSON array of names, cut between entries only; file contents, command
 * output and the text screen_snapshot fallback are text, cut to the
 * effective output cap at a UTF-8 character boundary (base64 reads at the
 * byte) and to what fits the frame once escaped. A JSON callback result
 * that is not of its promised shape is answered UNAVAILABLE "malformed
 * platform result", never sent as payloadJSON.
 */
typedef struct oc_ni_platform {
    void *user;
    int (*device_info)(void *user, char *out, size_t cap, size_t *len);
    int (*device_status)(void *user, char *out, size_t cap, size_t *len);
    /* Writes a JSON array of names in at most `cap` bytes (NUL included).
     * When not every entry fits it ends after the last whole one, still
     * closed, and sets *truncated; never an error for a long list (C-M2). */
    int (*fs_list_dir)(void *user, const char *path, char *out, size_t cap, size_t *len, int *truncated);
    int (*fs_read_file)(void *user, const char *path, char *out, size_t cap, size_t *len);
    int (*fs_write_file)(void *user, const char *path, const char *data, size_t length, int overwrite);
    int (*fs_mkdir)(void *user, const char *path);
    int (*fs_rename)(void *user, const char *from_path, const char *to_path);
    int (*fs_delete)(void *user, const char *path);
    int (*system_which)(void *user, const char *name, char *out, size_t cap, size_t *len);
    int (*system_run)(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code);
    /* Optional, preferred over system_run: runs the command for at most
     * timeout_ms, breaks it on expiry or cancellation, waits at most
     * OC_NI_RUN_BREAK_GRACE_MS more and fills *outcome. cwd is NULL (the
     * node's own directory) or a validated absolute path the command must
     * run in; when it cannot be entered nothing starts. Returns 0 or an
     * error code when the command could not be started. system_run has
     * no cwd: a request with one is refused when only it exists. */
    int (*system_run_bounded)(void *user, const char *command_line, const char *cwd,
        unsigned long timeout_ms, char *out, size_t cap, size_t *len, oc_ni_run_outcome *outcome);
    int (*screen_snapshot)(void *user, char *out, size_t cap, size_t *len);
    /* Append at `offset`, which must equal the current file size; reports
     * the new size. A different size fails with ERROR_SEEK_ERROR (219). */
    int (*fs_append_file)(void *user, const char *path, const char *data, size_t length,
        unsigned long offset, unsigned long *new_size);
    /* SHA-256 of a whole file as 64 lowercase hex digits, and its size. */
    int (*fs_hash)(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size);
    /* Applies a validated manifest in the install drawer; returns an
     * oc_update_result, a one-line detail, and the AmigaDOS code. */
    int (*app_update)(void *user, const oc_update_manifest *manifest, char *detail, size_t cap,
        int *error_code);
    /* Optional: human text for a platform code (AmigaDOS Fault()). */
    void (*describe_error)(void *user, int code, char *out, size_t cap);
} oc_ni_platform;

/* Owner-side approval that does not come from the request itself (for
 * example a requester on the Amiga). summary names the command and paths.
 * Returns 1 to allow this one request, 0 to refuse it. */
typedef int (*oc_ni_trusted_approval_fn)(void *user, const struct oc_ni_request *request,
    const char *summary);

/* Paths registered with oc_ni_dispatcher_protect_path. */
#define OC_NI_PROTECTED_MAX 12U

typedef struct oc_ni_invocation {
    int in_use;
    char id[OC_NI_ID_MAX];
    char node_id[OC_NI_ID_MAX];
    oc_ni_command command;
    unsigned long progress_sequence;
    int result_emitted;
    int cancelled;
    int has_deadline;
    unsigned long started;    /* dispatcher clock at oc_ni_begin */
    unsigned long timeout_ms; /* expired once more than this has elapsed */
} oc_ni_invocation;

typedef struct oc_ni_idempotency_entry {
    int in_use;
    char key[OC_NI_ID_MAX];
    oc_ni_command command;
    int platform_code;
    int run_state;          /* system.run: OC_NI_RUN_STATE_* */
    int has_exit_code;      /* system.run that ended: its exit code (#55) */
    long exit_code;
    /* system.run: the effective line and cwd ("" = none) it ran (#55). */
    char run_line[OC_NI_CMDLINE_MAX];
    char run_cwd[OC_NI_CONTEXT_MAX];
} oc_ni_idempotency_entry;

/* How a recorded system.run ended, for an idempotent replay. */
#define OC_NI_RUN_STATE_ENDED 0
#define OC_NI_RUN_STATE_TIMED_OUT 1
#define OC_NI_RUN_STATE_CANCELLED 2
#define OC_NI_RUN_STATE_UNCONFIRMED 3

typedef struct oc_ni_prepare_entry {
    int in_use;
    char token[OC_NI_ID_MAX];
    char command_line[OC_NI_CMDLINE_MAX];
} oc_ni_prepare_entry;

typedef struct oc_ni_dispatcher {
    const oc_ni_platform *platform;
    unsigned long now;
    unsigned long next_wire_request_id;
    oc_ni_invocation slots[OC_NI_SLOTS];
    oc_ni_idempotency_entry idempotency[OC_NI_IDEMPOTENCY_MAX];
    unsigned int idempotency_next;
    oc_ni_prepare_entry prepared[OC_NI_PREPARE_MAX];
    unsigned int prepared_next;
    char scratch[OC_NI_SCRATCH_MAX];
    char encoded[OC_BASE64_ENCODED_LENGTH(OC_NI_OUTPUT_MAX) + 1U];
    /* Detail of the last request-level rejection (missing param, path). */
    char detail[OC_NI_PATH_MAX + 64U];
    oc_ni_trust trust;
    /* One line per executed command or mutation, also per refusal. */
    char audit[OC_NI_AUDIT_MAX];
    int audit_pending;
    /* Set by a successful app.update whose manifest asks for a restart. */
    int restart_requested;
    /* Owner-registered state files (custom identity/credential/token). */
    char protected_paths[OC_NI_PROTECTED_MAX][OC_NI_PATH_MAX];
    unsigned int protected_count;
    /* A registration was refused: fs.* stays closed. */
    int protect_failed;
    /* Trusted approval for SAFE's sensitive mutations; NULL: none. */
    oc_ni_trusted_approval_fn trusted_approval;
    void *trusted_approval_user;
} oc_ni_dispatcher;

/* Parse a node.invoke.request JSON document into a bounded request. */
oc_ni_result oc_ni_parse_request(const char *json, size_t length, oc_ni_request *request);

/* Parse a node.invoke.cancel JSON event; writes the target request id. */
oc_ni_result oc_ni_parse_cancel(const char *json, size_t length, char *id, size_t id_capacity);

void oc_ni_dispatcher_init(oc_ni_dispatcher *dispatcher, const oc_ni_platform *platform);

/* SAFE (default) or TRUSTED; see the safety contract above. */
void oc_ni_dispatcher_set_trust(oc_ni_dispatcher *dispatcher, oc_ni_trust trust);

/*
 * Protects one more state file from fs.* in every trust mode (see the
 * contract). Empty or NULL paths are ignored (1). Returns 0, and closes
 * fs.* for this dispatcher, when the path is too long, has no file name or
 * the table is full.
 */
int oc_ni_dispatcher_protect_path(oc_ni_dispatcher *dispatcher, const char *path);

/* Installs (or with NULL removes) the trusted approval for SAFE mode. */
void oc_ni_dispatcher_set_trusted_approval(oc_ni_dispatcher *dispatcher,
    oc_ni_trusted_approval_fn approval, void *user);

/* Copies and clears the pending audit line; 0 when there is none. */
int oc_ni_take_audit(oc_ni_dispatcher *dispatcher, char *out, size_t capacity);

/* Advance the monotonic clock (milliseconds) used for timeout decisions. */
void oc_ni_dispatcher_set_now(oc_ni_dispatcher *dispatcher, unsigned long now);

/*
 * The node's dispatcher clock (#47): milliseconds that only go forward,
 * from readings of a free-running tick counter - on the Amiga the 64-bit
 * E-clock of timer.device (ReadEClock), never DateStamp, which jumps when
 * the time of day is set. The result is a 32-bit millisecond count that
 * wraps after 49.7 days (the dispatcher's timeouts are wrap-safe).
 *
 * oc_ni_clock_eclock takes one reading (ev_hi, ev_lo and the frequency
 * ReadEClock returned) and answers the clock. Readings may be any time
 * apart (the 64-bit difference is used, also across a low-word wrap). The
 * first reading, a changed or unusable frequency (0 or above
 * OC_NI_CLOCK_MAX_FREQUENCY) and a reading before the previous one only
 * set a new base: the clock does not move then.
 *
 * oc_ni_clock_coarse is the fallback when timer.device cannot be opened:
 * a millisecond time of day; a step backwards (the clock was set) does
 * not move the clock, a step forwards does.
 */
#define OC_NI_CLOCK_MAX_FREQUENCY 4000000UL

typedef struct oc_ni_clock {
    unsigned long ms;          /* whole milliseconds; wraps */
    int eclock_valid;
    unsigned long eclock_hi;
    unsigned long eclock_lo;
    unsigned long frequency;
    unsigned long pending;     /* ticks not yet a whole second, < frequency */
    int coarse_valid;
    unsigned long coarse;
} oc_ni_clock;

void oc_ni_clock_init(oc_ni_clock *clock, unsigned long start_ms);
unsigned long oc_ni_clock_eclock(oc_ni_clock *clock, unsigned long hi, unsigned long lo,
    unsigned long frequency);
unsigned long oc_ni_clock_coarse(oc_ni_clock *clock, unsigned long coarse_ms);

/* The limit system.run runs under for this request (see the contract);
 * 0 when the envelope's timeoutMs leaves no room for a run plus
 * OC_NI_RUN_REPLY_MARGIN_MS (the request is refused). */
unsigned long oc_ni_run_timeout_ms(const oc_ni_request *request);

/* The directory system.run runs in (#51): params cwd, else the plan's;
 * NULL for the node's own directory. */
const char *oc_ni_run_cwd(const oc_ni_request *request);

/*
 * The script a native layer runs for one system.run line (#50):
 *
 *     FailAt 2147483647
 *     Stack <OC_NI_RUN_STACK_BYTES>
 *     <command line>
 *     Echo ><rc_path> $RC
 *
 * Returns 0 when it does not fit `capacity` or the line is not one shell
 * line (oc_ni_run_line_ok); otherwise its length.
 */
size_t oc_ni_run_script(char *out, size_t capacity, const char *command_line, const char *rc_path);

/*
 * The commands oc_ni_run_script uses besides the request's line, in
 * order ("FailAt", "Stack", "Echo"); NULL past the last. They are shell
 * built-ins, found on the resident list before the current directory; a
 * native layer runs a line in a cwd only while each of them is resident
 * (#51), so a file of that name in the cwd can never run instead.
 */
const char *oc_ni_run_script_helper(unsigned int index);

/*
 * 1 when `line` means the same program whatever the current directory is
 * (#51): its first word (a quoted one too) is an absolute AmigaDOS path -
 * a device, volume or assign name followed by ':' such as C:List - and the
 * line has no '`' (command substitution runs a bare command) and no '|'.
 * A bare name is looked up in the current directory before C: and the
 * path; with a cwd such a line is refused by prepare and run.
 */
int oc_ni_run_line_cwd_ok(const char *line);

/*
 * 1 when `line` is one shell line the native layer runs unchanged as a
 * script line: not empty or blank, no C0 control character other than tab,
 * no DEL, no byte 0x80..0x9F (the command reaches AmigaDOS as bytes, where
 * those are Latin-1 C1 controls such as CSI), no leading '.' (an Execute
 * directive) and no trailing '+' (it would feed the next script line to
 * the command as input).
 */
int oc_ni_run_line_ok(const char *line);

/*
 * While a system.run is in progress the session keeps reading (pings) and
 * hands every text message here instead of oc_ni_respond:
 *   - node.invoke.cancel for running_id sets *cancel_running (nothing sent);
 *   - another node.invoke.request with readable id and nodeId is answered
 *     at once with UNAVAILABLE "busy: ..." in `out` (returns OC_NI_OK);
 *   - a request repeating running_id, other cancels and events are
 *     dropped (nothing sent; exactly one result stays with the run).
 * Returns OC_NI_OK only when `out` holds a frame to send; an `out` of
 * OC_NI_BUSY_REPLY_MAX bytes holds every busy answer. The message is
 * parsed once with a bounded token array (no request storage is used).
 */
oc_ni_result oc_ni_while_running(
    oc_ni_dispatcher *dispatcher,
    const char *json,
    size_t length,
    const char *running_id,
    int *cancel_running,
    char *out,
    size_t out_capacity,
    size_t *out_length);

/*
 * Portable supervision of one bounded run, driven by the native layer in
 * a poll loop: it reports what it saw and acts on the returned step.
 * Bounded: at most timeout + OC_NI_RUN_BREAK_GRACE_MS (+ one poll) passes
 * between start and DONE/ABANDON, however the child behaves.
 * DONE means "stop waiting"; it never proves by itself that the child's
 * resources may be released (the native layer confirms that separately).
 */
typedef enum oc_ni_run_step {
    OC_NI_RUN_STEP_WAIT = 0,     /* keep polling */
    OC_NI_RUN_STEP_BREAK = 1,    /* send the break signals now (once), keep polling */
    OC_NI_RUN_STEP_DONE = 2,     /* the child ended: collect output */
    OC_NI_RUN_STEP_ABANDON = 3   /* stop waiting; leave the child its own resources */
} oc_ni_run_step;

typedef struct oc_ni_run_watch {
    unsigned long timeout_ms;
    unsigned long started_ms;
    unsigned long break_ms;
    int broken;
    int timed_out;
    int cancelled;
    int seen_alive;
    int finished;
    int unseen_ended;   /* DONE only because the unseen child's output was released */
} oc_ni_run_watch;

void oc_ni_run_watch_start(oc_ni_run_watch *watch, unsigned long timeout_ms, unsigned long now_ms);

/*
 * One observation: `rc_ready` the command's completion record exists,
 * `alive` the child process can still be found, `released` the child no
 * longer holds its output (it closed it on exit), `cancel` a cancel,
 * shutdown or lost connection is pending. The wait ends (DONE) when the
 * record exists, when a child seen alive is gone, or when its output is
 * released and it cannot be found - for a never seen child only after
 * OC_NI_RUN_START_WINDOW_MS. Not finding a child that was never seen is
 * no evidence: such a run is broken at the limit and ABANDONed after the
 * grace period.
 */
oc_ni_run_step oc_ni_run_watch_poll(oc_ni_run_watch *watch, unsigned long now_ms,
    int rc_ready, int alive, int released, int cancel);

/*
 * Evidence about the child of a bounded run (M1). The native layer finds
 * the child only through its CLI standard output handle. A child that
 * ended closed that handle, and the handle's memory may then belong to an
 * unrelated shell; a handle match alone is therefore never accepted, and
 * never a reason to signal. A candidate counts only when, after it was
 * taken under Forbid, the run's output file is still held (an exclusive
 * lock is refused with "object in use"): the handle was then still the
 * run's own when the candidate was taken. A break is sent only after such
 * a fresh candidate, and only if the candidate is still the same process
 * at the same CLI number with the same handle identity when it is checked
 * again under Forbid immediately before the signal.
 */

/* AmigaDOS codes the decision needs (portable copies). */
#define OC_NI_DOS_OBJECT_IN_USE 202L
#define OC_NI_DOS_OBJECT_NOT_FOUND 205L

typedef enum oc_ni_run_output {
    OC_NI_RUN_OUTPUT_HELD = 0,      /* exclusive lock refused: object in use */
    OC_NI_RUN_OUTPUT_RELEASED = 1,  /* exclusive lock granted: nobody holds it */
    OC_NI_RUN_OUTPUT_UNKNOWN = 2    /* any other failure: no evidence either way */
} oc_ni_run_output;

/* Exclusive lock attempt -> state: granted RELEASED, refused with
 * OC_NI_DOS_OBJECT_IN_USE HELD, every other error (missing file, T:
 * gone, no memory, ...) UNKNOWN. */
oc_ni_run_output oc_ni_run_output_from_lock(int locked, long io_error);

/* A run number's file, by a shared lock attempt (L3). */
typedef enum oc_ni_run_name_state {
    OC_NI_RUN_NAME_FREE = 0,    /* does not exist (object not found) */
    OC_NI_RUN_NAME_TAKEN = 1,   /* exists or is locked exclusively */
    OC_NI_RUN_NAME_ERROR = 2    /* anything else: report that error */
} oc_ni_run_name_state;

oc_ni_run_name_state oc_ni_run_name_from_lock(int locked, long io_error);

/*
 * The native side of one supervised run. snapshot and signal run under
 * Forbid and do no DOS I/O; output does DOS I/O and never runs under
 * Forbid. Every function is required.
 */
typedef struct oc_ni_run_probe {
    void *user;
    /* Takes a candidate: the adopted child at its CLI number with the
     * run's handle and handle identity, or - not adopted yet - any CLI
     * whose standard output is that handle with that identity. Keeps it
     * privately for adopt/signal; 1 when there is one. */
    int (*snapshot)(void *user);
    /* State of the run's output file now. */
    oc_ni_run_output (*output)(void *user);
    /* The last snapshot's candidate becomes the child. */
    void (*adopt)(void *user);
    /* Checks again that the last snapshot's candidate is still the same
     * process at the same CLI number with the same handle identity, and
     * only then signals CTRL-C|CTRL-D, in one Forbid. 1 when signalled. */
    int (*signal)(void *user);
    /* Waits about wait_ms (never much longer); nonzero: cancel the run. */
    int (*wait)(void *user, unsigned long wait_ms);
    /* Monotonic milliseconds. */
    unsigned long (*now_ms)(void *user);
    /* 1 when the completion record is complete; fills the code. */
    int (*read_rc)(void *user, int *has_code, long *code);
} oc_ni_run_probe;

typedef struct oc_ni_run_evidence {
    int seen;          /* a candidate was adopted while the output was held */
    int alive;         /* last observation: the child still runs */
    int released;      /* last observation: the output is released */
    unsigned int signals;   /* breaks delivered */
} oc_ni_run_evidence;

/* One observation: snapshot first, then the output state. Adopts a
 * candidate only when the output is held. A seen child whose output state
 * is UNKNOWN counts as still running (it is waited for and never freed,
 * but never signalled on that observation). */
void oc_ni_run_observe(oc_ni_run_evidence *evidence, const oc_ni_run_probe *probe);

/* Fresh snapshot, then the output must be HELD, then signal (which
 * re-checks under Forbid). 1 when a break was delivered. */
int oc_ni_run_send_break(oc_ni_run_evidence *evidence, const oc_ni_run_probe *probe);

/* The end is confirmed (H1) when no candidate is found and then the
 * output is RELEASED. A stale match keeps everything (conservative). */
int oc_ni_run_end_confirmed(const oc_ni_run_probe *probe);

/* Next wait while confirming, given the time spent so far; 0 when the
 * OC_NI_RUN_CLEANUP_MS budget is used up (L1). */
unsigned long oc_ni_run_cleanup_wait_ms(unsigned long elapsed_ms);

typedef struct oc_ni_run_supervision {
    int confirmed;     /* the end is confirmed: output and files may be used and freed */
    int seen;          /* seen alive or the record was written (worth a later reap) */
    int broken;
    unsigned int signals;
} oc_ni_run_supervision;

/*
 * Supervises one started run: polls every OC_NI_RUN_POLL_MS through the
 * probe, breaks at the limit or on cancel, abandons after the grace, and
 * confirms the end within OC_NI_RUN_CLEANUP_MS. Fills *outcome: an exit
 * code only for a confirmed, unbroken run; abandoned whenever the end is
 * not confirmed (nothing may then be freed or removed).
 */
void oc_ni_run_supervise(const oc_ni_run_probe *probe, unsigned long timeout_ms,
    oc_ni_run_outcome *outcome, oc_ni_run_supervision *result);

/*
 * Register an invocation. Validates per-command params (paths, payload,
 * idempotency key presence) before any slot is taken. Rejects a request id
 * that is already active.
 */
oc_ni_result oc_ni_begin(oc_ni_dispatcher *dispatcher, const oc_ni_request *request);

/* Request cooperative cancellation of an active invocation. */
oc_ni_result oc_ni_cancel(oc_ni_dispatcher *dispatcher, const char *id);

/*
 * Emit one progress event for an active invocation. Sequence numbers are
 * monotonically increasing per invocation; emission after the result is
 * rejected so progress/result stay exactly-once in order.
 */
oc_ni_result oc_ni_emit_progress(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    unsigned int stage,
    char *out,
    size_t out_capacity,
    size_t *out_length);

/*
 * Execute the invocation and emit its result JSON exactly once, then retire
 * the slot. Cancelled, expired, denied, or unapproved invocations resolve to
 * an error result (still exactly one result). Returns OC_NI_OK whenever a
 * result document was written, including error results.
 */
oc_ni_result oc_ni_execute(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length);

/*
 * Parse, register, and execute one incoming text message. Writes exactly one
 * node.invoke.result into `out` for every request whose id and nodeId were
 * readable, also when params are malformed, a path is rejected, or the
 * platform fails, and returns OC_NI_OK then. Any other return means nothing
 * may be sent (not a request, or no id to answer). `request` is caller-owned
 * scratch storage (it is large). screen.snapshot is not executed here: the
 * request is parsed and registered, *needs_snapshot is set, and the caller
 * finishes it with oc_ni_execute_snapshot.
 */
oc_ni_result oc_ni_respond(
    oc_ni_dispatcher *dispatcher,
    const char *json,
    size_t length,
    oc_ni_request *request,
    int *needs_snapshot,
    char *out,
    size_t out_capacity,
    size_t *out_length);

/* Bytes needed for a snapshot result frame carrying `png_length` PNG bytes. */
size_t oc_ni_snapshot_result_capacity(size_t png_length);

/*
 * Emit the result of a registered screen.snapshot: the image when
 * platform_code is 0, otherwise the platform error. `out` must hold
 * oc_ni_snapshot_result_capacity(image->png_length) bytes for a success.
 */
oc_ni_result oc_ni_execute_snapshot(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    const oc_ni_image *image,
    int platform_code,
    char *out,
    size_t out_capacity,
    size_t *out_length);

#endif
