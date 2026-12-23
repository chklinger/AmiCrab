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
 *     system.run.prepare reports ask:off only for a small read-only list;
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
 *   - every executed command and every mutation (and every refusal) leaves
 *     one audit line (oc_ni_take_audit) for the node log;
 *   - invocations carry an optional timeout and a cooperative cancel flag;
 *     a cancelled or expired invocation resolves to an error result;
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
    char agent_id[OC_NI_CONTEXT_MAX];
    char session_key[OC_NI_CONTEXT_MAX];
    char bins[OC_NI_WHICH_MAX][OC_NI_BIN_MAX];
    unsigned int bin_count;
    char idempotency_key[OC_NI_ID_MAX];
    char prepare_token[OC_NI_ID_MAX];
    oc_ni_approval approval;
    int overwrite;
    unsigned long max_output_bytes; /* 0 = default cap */
    unsigned long timeout_ticks;    /* 0 = no timeout */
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

/*
 * Platform callbacks. Each returns 0 on success or a positive error code
 * reported verbatim in the error result. Query callbacks write at most `cap`
 * bytes and set `*len`; the core truncates to the effective output cap.
 */
typedef struct oc_ni_platform {
    void *user;
    int (*device_info)(void *user, char *out, size_t cap, size_t *len);
    int (*device_status)(void *user, char *out, size_t cap, size_t *len);
    int (*fs_list_dir)(void *user, const char *path, char *out, size_t cap, size_t *len);
    int (*fs_read_file)(void *user, const char *path, char *out, size_t cap, size_t *len);
    int (*fs_write_file)(void *user, const char *path, const char *data, size_t length, int overwrite);
    int (*fs_mkdir)(void *user, const char *path);
    int (*fs_rename)(void *user, const char *from_path, const char *to_path);
    int (*fs_delete)(void *user, const char *path);
    int (*system_which)(void *user, const char *name, char *out, size_t cap, size_t *len);
    int (*system_run)(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code);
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

typedef struct oc_ni_invocation {
    int in_use;
    char id[OC_NI_ID_MAX];
    char node_id[OC_NI_ID_MAX];
    oc_ni_command command;
    unsigned long progress_sequence;
    int result_emitted;
    int cancelled;
    int has_deadline;
    unsigned long deadline;
} oc_ni_invocation;

typedef struct oc_ni_idempotency_entry {
    int in_use;
    char key[OC_NI_ID_MAX];
    oc_ni_command command;
    int platform_code;
} oc_ni_idempotency_entry;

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
} oc_ni_dispatcher;

/* Parse a node.invoke.request JSON document into a bounded request. */
oc_ni_result oc_ni_parse_request(const char *json, size_t length, oc_ni_request *request);

/* Parse a node.invoke.cancel JSON event; writes the target request id. */
oc_ni_result oc_ni_parse_cancel(const char *json, size_t length, char *id, size_t id_capacity);

void oc_ni_dispatcher_init(oc_ni_dispatcher *dispatcher, const oc_ni_platform *platform);

/* SAFE (default) or TRUSTED; see the safety contract above. */
void oc_ni_dispatcher_set_trust(oc_ni_dispatcher *dispatcher, oc_ni_trust trust);

/* Copies and clears the pending audit line; 0 when there is none. */
int oc_ni_take_audit(oc_ni_dispatcher *dispatcher, char *out, size_t capacity);

/* Advance the monotonic tick used for timeout decisions. */
void oc_ni_dispatcher_set_now(oc_ni_dispatcher *dispatcher, unsigned long now);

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
