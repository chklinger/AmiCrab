#ifndef OPENCLAW_OC_UPDATE_H
#define OPENCLAW_OC_UPDATE_H

#include <stddef.h>

/*
 * Atomic-per-file replacement of the installed Companion programs (app.update).
 *
 * The new files are uploaded beforehand as <dir>/<name>.new (fs.writeFile in
 * chunks). oc_update_apply then
 *   1. validates the manifest: every name is on the fixed list of updatable
 *      package files (identity, credentials, tokens and OpenClawNode.prefs
 *      are never touched), unique, with a lowercase SHA-256 and a size;
 *   2. verifies every <name>.new against size and SHA-256: any mismatch or a
 *      missing file stops here, before a single installed file changes;
 *   3. removes stale <name>.bak files from an earlier update;
 *   4. writes OpenClawUpdate.pending (version, then "R name" for a replaced
 *      file, "N name" for a newly added one) for the restart watchdog;
 *   5. swaps file by file: <name> -> <name>.bak, <name>.new -> <name>;
 *      a failing rename rolls every already swapped file back in reverse
 *      order (<name> -> <name>.new, <name>.bak -> <name>) and removes the
 *      pending file, so the installation is again the old one;
 *   6. sets the protection bits of the package (programs rwed, scripts
 *      rweds, documents and icons rwd).
 * The .bak files stay for a manual or watchdog rollback until the next
 * update. oc_update_rollback_pending restores the state recorded in
 * OpenClawUpdate.pending (used by OpenClawStart RESTART when the new node
 * does not come online).
 *
 * The module performs no I/O itself; the platform supplies oc_update_ops,
 * so the whole flow, including every failure point, is tested on the host.
 */

#define OC_UPDATE_FILES_MAX 10U
/* 48 since 0.9.38: the online update names Catalogs/deutsch/OpenClaw.catalog. */
#define OC_UPDATE_NAME_MAX 48U
#define OC_UPDATE_VERSION_MAX 32U
#define OC_UPDATE_SHA256_HEX 65U
#define OC_UPDATE_PATH_MAX 320U
#define OC_UPDATE_PENDING_NAME "OpenClawUpdate.pending"
#define OC_UPDATE_PENDING_MAX 1024U
/* The online update's own record (0.9.38): its own name, so the node never
 * takes it for its confirmation, and neither update starts while the other
 * one's record exists. After a complete swap it ends with a line "S". */
#define OC_UPDATE_ONLINE_PENDING_NAME "AmiCrabUpdate.pending"

/* Which list of files an update may touch. */
#define OC_UPDATE_SCOPE_NODE 0     /* app.update through the Gateway */
#define OC_UPDATE_SCOPE_ONLINE 1   /* AmiCrab's online update (0.9.38) */

typedef enum oc_update_kind {
    OC_UPDATE_KIND_PROGRAM = 0,  /* rwed, no script bit */
    OC_UPDATE_KIND_SCRIPT = 1,   /* rweds */
    OC_UPDATE_KIND_DATA = 2      /* rwd, not executable */
} oc_update_kind;

typedef struct oc_update_file {
    char name[OC_UPDATE_NAME_MAX];
    char sha256[OC_UPDATE_SHA256_HEX];
    unsigned long size;
} oc_update_file;

typedef struct oc_update_manifest {
    char version[OC_UPDATE_VERSION_MAX];
    oc_update_file files[OC_UPDATE_FILES_MAX];
    unsigned int count;
    int restart;                   /* restart the node after the swap */
    unsigned long confirm_seconds; /* watchdog: wait for the new node */
    int scope;                     /* OC_UPDATE_SCOPE_*; 0 (node) when zeroed */
} oc_update_manifest;

typedef enum oc_update_result {
    OC_UPDATE_OK = 0,
    OC_UPDATE_INVALID_MANIFEST = 1,
    OC_UPDATE_VERIFY_FAILED = 2,      /* nothing installed was changed */
    OC_UPDATE_PREPARE_FAILED = 3,     /* nothing installed was changed */
    OC_UPDATE_ROLLED_BACK = 4,        /* swap failed, old files restored */
    OC_UPDATE_ROLLBACK_FAILED = 5     /* swap failed and so did the rollback */
} oc_update_result;

/* Platform primitives; each returns 0 or an AmigaDOS error code. */
typedef struct oc_update_ops {
    void *user;
    int (*hash)(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size);
    /* 1 when the object exists, 0 when it does not. */
    int (*exists)(void *user, const char *path);
    int (*rename)(void *user, const char *from_path, const char *to_path);
    int (*remove)(void *user, const char *path);
    int (*protect)(void *user, const char *path, oc_update_kind kind);
    int (*write_text)(void *user, const char *path, const char *text, size_t length);
    int (*read_text)(void *user, const char *path, char *out, size_t cap, size_t *length);
    /* review4 #10 (round 3): 1 exists, 0 certainly absent (not found), -1
     * cannot be told (in use, device error, ...). Only the prefs
     * transactions (oc_update_edit_file, oc_update_read_file) use it and
     * require it; exists keeps its 1/0 meaning for everything else. */
    int (*probe)(void *user, const char *path);
} oc_update_ops;

/* Kind of an updatable package file; -1 when the name may not be updated. */
int oc_update_file_kind(const char *name);

/*
 * The same for a scope. The online update (0.9.38) may replace the three
 * programs, the readme, the licence texts, both help files and the German
 * catalog; never AmiCrab.info (the user's icon position and tool types),
 * the installers, any prefs, identity, credential, token or draft file.
 */
int oc_update_scope_kind(int scope, const char *name);

/* Checks names, digests, sizes and duplicates. Returns OC_UPDATE_OK or
 * OC_UPDATE_INVALID_MANIFEST with a reason in `detail`. */
oc_update_result oc_update_validate(const oc_update_manifest *manifest, char *detail, size_t detail_capacity);

/* "<dir>/<name><suffix>" with ':' or '/' handled; 0 when it does not fit. */
int oc_update_join(char *out, size_t capacity, const char *dir, const char *name, const char *suffix);

/*
 * (#97) OpenClawNode's own argument line, repeated for the restart after
 * app.update: argv[1] .. argv[argc - 1], each as "text", one blank between
 * them, in their order. All or nothing: 0 and out = "" when an argument
 * holds a '"', a '*' (the AmigaDOS escape inside quotes) or a control
 * byte, which this quoting cannot carry unchanged, or when the line with
 * its terminator does not fit into `capacity` bytes. Never writes past
 * `capacity`; an argument is never dropped or shortened.
 */
int oc_update_node_arguments(int argc, const char *const *argv, char *out, size_t capacity);

/* The largest CONFIRM= value; the startup check of the restart line uses
 * it, so every real value fits as well. */
#define OC_UPDATE_CONFIRM_SECONDS_LONGEST 4294967295UL

/*
 * (#97) The detached restart after app.update:
 *   "<dir>/OpenClawStart" RESTART DELAY=1 CONFIRM=<n> UPDATEDIR="<dir>"
 *   "<dir>/OpenClawNode" <arguments>
 * (<arguments> from oc_update_node_arguments, verbatim). All or nothing:
 * 0 and out = "" when the drawer is empty or holds a '"' or control byte,
 * or the line does not fit.
 */
int oc_update_node_restart_command(const char *dir, unsigned long confirm_seconds, const char *arguments,
    char *out, size_t capacity);

/* (#97) 1 when an update that asks for a restart must be refused because
 * the node cannot repeat its start arguments (`restart_refused`); the
 * reason goes to `detail`. 0 for every other update (no restart wanted,
 * or the restart line is ready). Decided before oc_update_apply, so a
 * refusal changes no file. */
int oc_update_refuse_restart(const oc_update_manifest *manifest, int restart_refused, char *detail,
    size_t detail_capacity);

/*
 * Runs the whole update in `dir` (the install drawer). `detail` receives a
 * one-line human summary (the failing file, step, and AmigaDOS code on
 * failure); *error_code the AmigaDOS code of the first failure (0 if none).
 */
oc_update_result oc_update_apply(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    char *detail,
    size_t detail_capacity,
    int *error_code);

/* oc_update_apply with the online update's record (0.9.38): the pending
 * file is pending_name, the first line `header` (NULL: the version), the
 * update refuses to start while blocking_name exists (another update's
 * record), and after a complete swap the record gets a final "S" line. */
typedef struct oc_update_apply_options {
    const char *pending_name;
    const char *blocking_name;
    const char *header;
    int mark_complete;
} oc_update_apply_options;

oc_update_result oc_update_apply_ex(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    const oc_update_apply_options *options,
    char *detail,
    size_t detail_capacity,
    int *error_code);

/* oc_update_rollback_pending for a named record and scope (0.9.38). Lines
 * other than "R name" and "N name" (the header, "S") are skipped; a name
 * outside the scope is never touched. Leftover <name>.new files of the
 * record are removed too. */
oc_update_result oc_update_rollback_named(
    const oc_update_ops *ops,
    const char *dir,
    const char *pending_name,
    int scope,
    unsigned int *restored,
    char *detail,
    size_t detail_capacity);

/*
 * Restores the installation recorded in <dir>/OpenClawUpdate.pending: every
 * "R name" gets its <name>.bak back, every "N name" is removed; the pending
 * file is deleted afterwards. Returns OC_UPDATE_OK (also when no pending
 * file exists: *restored is 0 then) or OC_UPDATE_ROLLBACK_FAILED.
 */
oc_update_result oc_update_rollback_pending(
    const oc_update_ops *ops,
    const char *dir,
    unsigned int *restored,
    char *detail,
    size_t detail_capacity);

/*
 * One file replaced without a moment in which neither version exists
 * (1.0.20, review B-W4): <target> -> <backup>, <temporary> -> <target>,
 * then the backup goes. On any failure the original is put back (or, if
 * even that fails, stays as <backup>) and <temporary> is removed. A stale
 * <backup> is removed first. Returns 0 or the failing operation's error
 * (-1 for NULL arguments).
 *
 * <temporary> must belong to this writer alone (review4 #10): two
 * processes writing the same file (the chat and OpenClawStart SETUP both
 * write OpenClawNode.prefs) each use their own suffix below, so one never
 * renames the other's half-written or foreign content into place and
 * reports it as its own save. <backup> is shared: it is what a reader
 * recovers.
 */
int oc_update_replace_file(const oc_update_ops *ops, const char *target, const char *temporary,
    const char *backup);

/* Temporary siblings per writer of a shared file (review4 #10). */
#define OC_UPDATE_TEMP_SUFFIX_CHAT ".tmp"
#define OC_UPDATE_TEMP_SUFFIX_SETUP ".setup.tmp"
#define OC_UPDATE_BACKUP_SUFFIX ".bak"

/*
 * Protection bits of a user's file (review4 #10). AmigaDOS RWED bits are
 * active low: a set bit denies. get: 0 and *bits, or an error; set: 0 or
 * an error.
 */
typedef struct oc_update_bits_ops {
    void *user;
    int (*get)(void *user, const char *path, unsigned long *bits);
    int (*set)(void *user, const char *path, unsigned long bits);
} oc_update_bits_ops;

#define OC_UPDATE_BIT_DENY_DELETE 0x01UL  /* FIBF_DELETE */
#define OC_UPDATE_BIT_DENY_EXECUTE 0x02UL /* FIBF_EXECUTE */
#define OC_UPDATE_BIT_DENY_WRITE 0x04UL   /* FIBF_WRITE */
#define OC_UPDATE_BIT_ARCHIVE 0x10UL      /* FIBF_ARCHIVE: cleared, the file changed */
#define OC_UPDATE_ERROR_WRITE_PROTECTED 214  /* ERROR_WRITE_PROTECTED */
#define OC_UPDATE_ERROR_DELETE_PROTECTED 222 /* ERROR_DELETE_PROTECTED */

/*
 * oc_update_replace_file for a file the user owns (review4 #10: never
 * clear its protection silently). An existing <target> that denies write
 * or delete is not replaced: <temporary> goes and the protection error is
 * returned, the file stays as it is. Otherwise the new file gets the old
 * one's protection bits but the archive bit (it changed, so a backup tool
 * sees it again) (a failure to set them is returned too, so the
 * caller does not report a plain success). Without an original the new
 * file keeps what the file system gave it. *had_target (may be NULL): an
 * original existed.
 */
int oc_update_replace_user_file(const oc_update_ops *ops, const oc_update_bits_ops *bits,
    const char *target, const char *temporary, const char *backup, int *had_target);

/* Before reading <target>: a missing <target> gets <backup> back (an
 * interrupted oc_update_replace_file). 1 when it was restored. */
int oc_update_recover_file(const oc_update_ops *ops, const char *target, const char *backup);

/*
 * The same for a reader in another process than the writer (1.0.20, review
 * B-W4: the node reads OpenClawNode.prefs, the chat and OpenClawStart SETUP
 * write it). A missing <target> next to a <backup> is also the normal
 * moment between a writer's two renames, so settle(settle_user) waits
 * first (NULL: no wait) and only a state that is still the same is
 * recovered; a writer that finished meanwhile is never undone.
 *
 * The state after the settle cannot tell a crash from a second save that
 * began during the wait (both: no <target>, <backup> and <temporary>
 * there), so such a save can still have its backup put back under it.
 * oc_update_replace_file handles that (review3 #6): when its last rename
 * finds <target> back and <backup> gone, it moves the restored file
 * aside once more and retries, so the newest save still wins. Only when
 * that retry fails too does the writer report the failure (the window:
 * MSG_PREFS_SAVED_NODE_FAILED, "save again"). 1 when <backup> was
 * restored.
 */
int oc_update_recover_file_settled(const oc_update_ops *ops, const char *target, const char *backup,
    void (*settle)(void *user), void *settle_user);

/*
 * A file several programs read and rewrite (review4 #10, round 2):
 * OpenClawNode.prefs is edited by the chat (Settings) and by OpenClawStart
 * SETUP, and recovered by both and by the node. Every read-modify-write
 * and every recovery runs under one cross-program lock (on AmigaOS a
 * named public semaphore, oc_update_amiga_prefs_lock), taken with a
 * bounded wait: two edits are serialized, so neither writes a stale copy
 * over the other's change, and no recovery puts a backup back under a
 * writer that is between its renames.
 *
 * Lock order: a program-internal lock (the chat's file lock) may be held
 * when this lock is taken; while it is held no other lock is taken.
 */
typedef struct oc_update_lock_ops {
    void *user;
    /* 1 obtained (within the platform's bound), 0 busy. Nestable. */
    int (*obtain)(void *user);
    void (*release)(void *user);
    /* Optional (NULL: none): the wait before a recovery under the lock,
     * for an older writer that does not take the lock yet. */
    void (*settle)(void *user);
} oc_update_lock_ops;

typedef enum oc_update_edit_result {
    OC_UPDATE_EDIT_OK = 0,        /* written, or nothing to change */
    OC_UPDATE_EDIT_BUSY = 1,      /* lock not obtained: nothing done */
    OC_UPDATE_EDIT_RECOVER_FAILED = 2, /* only <backup> there and it could not be put back */
    OC_UPDATE_EDIT_READ_FAILED = 3,    /* <target> there but unreadable or too big */
    OC_UPDATE_EDIT_EDIT_FAILED = 4,    /* the edit refused the text */
    OC_UPDATE_EDIT_WRITE_FAILED = 5,   /* <temporary> or the replace failed */
    OC_UPDATE_EDIT_PROTECTED = 6,      /* <target> denies write or delete */
    /* review4 #10 (round 3): <target> or <backup> can be neither found nor
     * ruled out (probe -1), or ops->probe is missing: nothing done. */
    OC_UPDATE_EDIT_UNCERTAIN = 7
} oc_update_edit_result;

/* old_text/old_length: the current file (existed 0: none, old_text "").
 * Writes the new text to out (capacity bytes) and its length; 1 ok. */
typedef int (*oc_update_edit_fn)(void *user, const char *old_text, size_t old_length, int existed,
    char *out, size_t capacity, size_t *out_length);

/*
 * Under lock: recovery of an interrupted replace (settle, then <backup> ->
 * <target> when <target> is still missing), read of <target> into
 * old_buffer (old_capacity - 1 bytes at most; a file that fills it is too
 * big), edit, and, when the text changed, <temporary> written and
 * replaced as oc_update_replace_user_file (protection honoured). Fails
 * closed: busy, a failed recovery, an unreadable file and a <target> or
 * <backup> whose existence cannot be told (ops->probe, before the read
 * and again after a recovery) change nothing; during the replace an
 * uncertain file counts as present, so nothing is created over it or
 * removed on a guess.
 * *error (may be NULL): the failing operation's code.
 */
oc_update_edit_result oc_update_edit_file(const oc_update_ops *ops, const oc_update_bits_ops *bits,
    const oc_update_lock_ops *lock, const char *target, const char *temporary, const char *backup,
    char *old_buffer, size_t old_capacity, char *new_buffer, size_t new_capacity, oc_update_edit_fn edit,
    void *user, int *error);

/*
 * The same lock around a recovery and a read (NUL terminated in buffer).
 * 1 read, 0 no file (nor a backup, both certainly absent), -1 busy,
 * failed recovery, uncertain target or backup, unreadable or too big.
 */
int oc_update_read_file(const oc_update_ops *ops, const oc_update_lock_ops *lock, const char *target,
    const char *backup, char *buffer, size_t capacity, size_t *length);

/*
 * 1 when a Shell's command name (a BSTR's text: length bytes, not
 * terminated) names program: its last path part, case-insensitive
 * ("Work:AmiCrab/AmiCrab", "amicrab"). Used to see an AmiCrab started from
 * a Shell, whose task is called "Shell Process"/"Background CLI" and so
 * is not found by name (1.0.20, review B-W2).
 */
int oc_update_command_names(const char *command, size_t length, const char *program);

/*
 * The UPDATEWATCH watchdog as a step machine (1.0.20, review B-W2; review4
 * #8). The caller looks at the system, calls oc_update_watch_next and does
 * what it says; LAUNCH, STOP, ROLLBACK and START_PLAIN report their result
 * with oc_update_watch_report. The rules:
 *  - nothing is started while the AmiCrab that swapped the files (its
 *    restart port) or any other AmiCrab (Workbench, WBDock or a Shell)
 *    still runs: no second instance;
 *  - an AmiCrab still running after the exit window is one the watchdog
 *    did not start (the old one ending slowly, or one started by the
 *    user): its own start confirms a good update (the record goes), and
 *    when it ends without that, the watchdog starts the new AmiCrab itself
 *    and watches it. One that runs on past the exit and confirm windows is
 *    never signalled (a process found by its name alone may be anybody's):
 *    the watchdog gives up, NOT UNDONE, and leaves the decision to the
 *    next AmiCrab start (oc_update_startup_action);
 *  - CTRL-C (STOP) goes only to the AmiCrab this watchdog launched, and
 *    only while the caller is certain it is that process (own_running);
 *  - files are only rolled back while no AmiCrab runs: after the watched
 *    one ended (or could not be started), another one gets the exit window
 *    to end; one that does not leaves the update as it is (STUCK);
 *  - at most one watched launch; "already running" at launch time is a
 *    race, not a failure: the newcomer gets the confirm window, at most
 *    OC_UPDATE_WATCH_RACES_MAX times, so the whole watch stays bounded.
 * Times count steps of the caller's poll interval.
 */
typedef enum oc_update_watch_record {
    OC_UPDATE_WATCH_RECORD_NONE = 0,
    OC_UPDATE_WATCH_RECORD_INCOMPLETE = 1,
    OC_UPDATE_WATCH_RECORD_COMPLETE = 2
} oc_update_watch_record;

typedef struct oc_update_watch_seen {
    /* The swapping AmiCrab's restart port still exists. */
    int restart_port;
    /* Any AmiCrab process exists (by task name or Shell command name). */
    int chat_running;
    /* AmiCrabUpdate.pending: oc_update_watch_record. */
    int record;
    /* review4 #8: the AmiCrab this watchdog launched still runs and is
     * certainly that process (the caller tracks its identity; once lost it
     * stays lost). Only this one may get CTRL-C. */
    int own_running;
} oc_update_watch_seen;

typedef enum oc_update_watch_do {
    /* Wait one step, look again. */
    OC_UPDATE_WATCH_DO_WAIT = 0,
    /* Start the new AmiCrab; report the oc_launch result class. */
    OC_UPDATE_WATCH_DO_LAUNCH = 1,
    /* CTRL-C the AmiCrab this watchdog launched (never another) and wait
     * for it; report oc_update_watch_stop. */
    OC_UPDATE_WATCH_DO_STOP = 2,
    /* Undo the update; report success. */
    OC_UPDATE_WATCH_DO_ROLLBACK = 3,
    /* Start AmiCrab without watching it (nothing to watch, or the
     * restored previous version); report the result, then finish. */
    OC_UPDATE_WATCH_DO_START_PLAIN = 4,
    /* Done: see outcome. */
    OC_UPDATE_WATCH_DO_FINISH = 5
} oc_update_watch_do;

typedef enum oc_update_watch_outcome {
    OC_UPDATE_WATCH_PENDING = 0,
    /* The record went: the new AmiCrab confirmed (or a start decided). */
    OC_UPDATE_WATCH_CONFIRMED = 1,
    /* No complete record: nothing was watched. */
    OC_UPDATE_WATCH_NOTHING = 2,
    /* The update was undone. */
    OC_UPDATE_WATCH_ROLLED_BACK = 3,
    OC_UPDATE_WATCH_ROLLBACK_FAILED = 4,
    /* An AmiCrab runs and did not confirm; nothing was undone under it. */
    OC_UPDATE_WATCH_STUCK = 5
} oc_update_watch_outcome;

typedef enum oc_update_watch_launch {
    OC_UPDATE_WATCH_LAUNCH_OK = 0,
    OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING = 1,
    OC_UPDATE_WATCH_LAUNCH_FAILED = 2
} oc_update_watch_launch;

/* STOP's result (review4 #8). 0 and 1 keep their old meaning. */
typedef enum oc_update_watch_stop {
    /* CTRL-C went out; the process still ran when the wait ended. */
    OC_UPDATE_WATCH_STOP_TIMEOUT = 0,
    /* CTRL-C went out and the process ended. */
    OC_UPDATE_WATCH_STOP_STOPPED = 1,
    /* Nothing was sent: the launched process was gone, or no longer
     * certainly the one launched. The machine stops trusting own_running. */
    OC_UPDATE_WATCH_STOP_NOT_SENT = 2
} oc_update_watch_stop;

/*
 * review4 #8 / 1.0.22 #8: is a task found in the system the AmiCrab this
 * watchdog launched? The caller fills the fields under Forbid from the task
 * whose address equals the launched process (same_process) and decides
 * with oc_update_watch_is_own; only then may it send CTRL-C.
 * The launched process is known by its address, its type and name, a CLI
 * and the seglist the launcher loaded (recorded). DOS keeps that seglist
 * in the CLI's cli_Module and, on Kickstart 3.1, also in pr_SegList entry
 * 3; AmigaOS 3.2 reports a seg array count of 2 for the same process, so
 * entry 3 may be read (seg_entry3) only when seg_count is 3 or more. Either
 * holder matching recorded identifies the process; recorded 0 never does.
 */
typedef struct oc_update_watch_identity {
    int same_process;
    int is_process;
    int name_matches;
    int has_cli;
    unsigned long cli_module;
    int has_segarray;
    unsigned long seg_count;
    unsigned long seg_entry3;
    unsigned long recorded;
} oc_update_watch_identity;

int oc_update_watch_is_own(const oc_update_watch_identity *identity);

/* The swapping AmiCrab's time to end, and the bounds of CONFIRM=. */
#define OC_UPDATE_WATCH_EXIT_SECONDS 60UL
#define OC_UPDATE_WATCH_CONFIRM_DEFAULT 90UL
#define OC_UPDATE_WATCH_CONFIRM_MIN 10UL
#define OC_UPDATE_WATCH_CONFIRM_MAX 3600UL
/* "Already running" races that still restart the confirm window. */
#define OC_UPDATE_WATCH_RACES_MAX 3

typedef struct oc_update_watch {
    int phase;
    int outcome;
    unsigned long waited;
    /* Steps for the swapping AmiCrab to end (then an unknown one runs). */
    unsigned long exit_steps;
    /* Steps for a confirmation. */
    unsigned long confirm_steps;
    int launched;
    /* CTRL-C was sent to the launched AmiCrab (STOP reported TIMEOUT or
     * STOPPED); only then does a note say "got CTRL-C". */
    int stop_tried;
    int hold;
    /* A complete record was seen: its disappearance is a confirmation. */
    int seen_complete;
    /* Why a rollback happens: 0 the new one did not start, 1 it did not
     * confirm. */
    int started_unconfirmed;
    /* review3 #5: oc_update_watch_cause, for the result note. */
    int cause;
    /* review4 #8: the launched AmiCrab got CTRL-C and did not end. */
    int stop_ignored;
    /* review4 #8: the watch ended because an AmiCrab it did not start (or
     * the swapping one's port) stayed; that one was never signalled. */
    int other_stayed;
    /* review4 #8: STOP found no certain identity; own_running is ignored
     * from then on. */
    int own_lost;
    /* "Already running" races counted against OC_UPDATE_WATCH_RACES_MAX. */
    int races;
} oc_update_watch;

/* Why the watched update did not confirm (review3 #5). */
typedef enum oc_update_watch_cause {
    OC_UPDATE_WATCH_CAUSE_NONE = 0,
    /* An AmiCrab the watchdog did not start ran on without confirming;
     * the new one was never launched. */
    OC_UPDATE_WATCH_CAUSE_OTHER_RUNS = 1,
    /* The launch of the new AmiCrab failed. */
    OC_UPDATE_WATCH_CAUSE_NOT_STARTED = 2,
    /* The new AmiCrab started and ended without confirming. */
    OC_UPDATE_WATCH_CAUSE_ENDED = 3,
    /* The new AmiCrab started and ran past the confirm window. */
    OC_UPDATE_WATCH_CAUSE_NO_CONFIRM = 4,
    /* review4 #8: only the swapping AmiCrab's restart port stayed (no
     * AmiCrab process seen); the new one was never launched. */
    OC_UPDATE_WATCH_CAUSE_OLD_STAYS = 5
} oc_update_watch_cause;

/* CONFIRM= as given (given 0: the default), clamped to MIN..MAX so the
 * step counts cannot overflow and every note fits (review4 #8). */
unsigned long oc_update_watch_confirm_seconds(int given, long value);

/* Step counts are clamped too, each to OC_UPDATE_WATCH_STEPS_MAX, so no
 * sum of them overflows. */
#define OC_UPDATE_WATCH_STEPS_MAX 1000000UL
void oc_update_watch_init(oc_update_watch *watch, unsigned long exit_steps, unsigned long confirm_steps);
oc_update_watch_do oc_update_watch_next(oc_update_watch *watch, const oc_update_watch_seen *seen);
/* result: LAUNCH oc_update_watch_launch; STOP oc_update_watch_stop;
 * ROLLBACK/START_PLAIN 1 ok, 0 failed. */
void oc_update_watch_report(oc_update_watch *watch, oc_update_watch_do done, int result);

/*
 * AmiCrabUpdate.result (review3 #5). One ASCII line the watchdog writes
 * once it finishes without a confirmed update, read and shown by the next
 * AmiCrab start; after a rollback that is the previous version, which
 * reads at most OC_UPDATE_WATCH_NOTE_MAX bytes (OC_UPDATE_DETAIL_MAX - 1 in
 * 1.0.18 and later) and shows the text as it is, so every note fits and
 * starts with a plain tag a newer reader classifies:
 *   "UNDONE: ..."       the update was undone, the previous version runs
 *   "UNDO FAILED: ..."  undoing failed (AmiCrabUpdate.pending stays)
 *   "NOT UNDONE: ..."   an AmiCrab kept running, so nothing was swapped
 *                       under it; the next start decides
 * The text says whether the new AmiCrab could not be started, started
 * and ended without confirming, or did not confirm within
 * confirm_seconds (clamped like CONFIRM=), and "got CTRL-C" / "ignored
 * CTRL-C" only when the watchdog really sent it to the AmiCrab it
 * launched. Returns the length written to out (NUL terminated); 0 when no
 * note is due (confirmed, nothing to watch) or out is too small.
 */
#define OC_UPDATE_WATCH_NOTE_MAX 159U

typedef enum oc_update_note_kind {
    OC_UPDATE_NOTE_NONE = 0,
    /* No tag: written by a watchdog before review3 (always an undo). */
    OC_UPDATE_NOTE_LEGACY = 1,
    OC_UPDATE_NOTE_UNDONE = 2,
    OC_UPDATE_NOTE_UNDO_FAILED = 3,
    OC_UPDATE_NOTE_NOT_UNDONE = 4
} oc_update_note_kind;

size_t oc_update_watch_note(const oc_update_watch *watch, unsigned long confirm_seconds, char *out,
    size_t capacity);
/* The tag of a note (NULL or empty: NONE). */
oc_update_note_kind oc_update_note_classify(const char *note);

/*
 * The chat window's restart after an installed online update (1.0.20,
 * review B-W3). Pictures and files attached to a draft live only in
 * memory, so the window starts the watchdog and quits only once none would
 * be lost; until then the restart waits (asked again at every wakeup of
 * the window's event loop) and the user is told once.
 */
typedef struct oc_update_restart_gate {
    /* An installed update waits for its restart. */
    int due;
    /* The user has been told why it waits. */
    int told;
} oc_update_restart_gate;

typedef enum oc_update_restart_step {
    /* Nothing waits. */
    OC_UPDATE_RESTART_NONE = 0,
    /* Attachments would be lost: tell the user (first time only). */
    OC_UPDATE_RESTART_HOLD_TELL = 1,
    /* Still waiting; already told. */
    OC_UPDATE_RESTART_HOLD = 2,
    /* Nothing would be lost: start the watchdog and quit (exactly once). */
    OC_UPDATE_RESTART_GO = 3
} oc_update_restart_step;

void oc_update_restart_gate_arm(oc_update_restart_gate *gate);
oc_update_restart_step oc_update_restart_gate_step(oc_update_restart_gate *gate, int would_lose_attachments);

/*
 * B-W9 (1.0.20): what Update > Check / Update > Options do. While the
 * progress window is open it is the answer (OC_UPDATE_MENU_SHOWN). Without
 * a ready update service (no program drawer, or its port/process could not
 * be set up) the menu says so (OC_UPDATE_MENU_UNAVAILABLE) instead of doing
 * nothing. A check while an installed update's restart waits for the
 * draft's attachments says that (OC_UPDATE_MENU_RESTART_WAITS).
 */
typedef enum oc_update_menu_answer {
    OC_UPDATE_MENU_GO = 0,
    OC_UPDATE_MENU_SHOWN = 1,
    OC_UPDATE_MENU_UNAVAILABLE = 2,
    OC_UPDATE_MENU_RESTART_WAITS = 3
} oc_update_menu_answer;

oc_update_menu_answer oc_update_menu_gate(int ready, int progress_open, int restart_due, int is_check);

#endif
