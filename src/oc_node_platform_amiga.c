#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <exec/memory.h>
#include <utility/tagitem.h>
#include <devices/timer.h>
/* The run clock opens timer.device by itself, under its own base name. */
#define TimerBase oc_node_run_timer_base
#include <proto/timer.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_node_platform_amiga.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_version.h"

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;
struct Device *oc_node_run_timer_base = NULL;

static int write_text(char *out, size_t cap, size_t *len, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= cap) return ERROR_NO_FREE_STORE;
    memcpy(out, text, length + 1U);
    *len = length;
    return 0;
}

static int amiga_device_info(void *user, char *out, size_t cap, size_t *len)
{
    oc_node_platform_amiga *platform;
    oc_buffer buffer;
    platform = (oc_node_platform_amiga *)user;
    oc_buffer_init(&buffer, out, cap);
    oc_buffer_append_text(&buffer, "{\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"cpu\":\"m68k\","
        "\"version\":\"" OC_APP_VERSION "\",\"execMode\":");
    oc_buffer_append_text(&buffer, platform->trusted ? "\"trusted\"" : "\"safe\"");
    oc_buffer_append_text(&buffer, ",\"installDir\":");
    oc_buffer_append_json_string(&buffer, platform->install_dir);
    oc_buffer_append_char(&buffer, '}');
    if (!oc_buffer_finish(&buffer)) return ERROR_NO_FREE_STORE;
    *len = buffer.length;
    return 0;
}

static int amiga_device_status(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    return write_text(out, cap, len, "{\"ready\":true}");
}

static int amiga_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len, int *truncated)
{
    BPTR lock;
    struct FileInfoBlock *fib;
    oc_buffer buffer;
    int first;
    int error;
    (void)user;
    *truncated = 0;
    if (cap < 3U) return ERROR_NO_FREE_STORE;
    lock = Lock((STRPTR)path, ACCESS_READ);
    if (lock == 0) return (int)IoErr();
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) {
        UnLock(lock);
        return ERROR_NO_FREE_STORE;
    }
    if (!Examine(lock, fib) || fib->fib_DirEntryType <= 0) {
        error = (int)IoErr();
        FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
        return error != 0 ? error : ERROR_OBJECT_WRONG_TYPE;
    }
    /* One byte stays free for the closing bracket. */
    oc_buffer_init(&buffer, out, cap - 1U);
    oc_buffer_append_char(&buffer, '[');
    first = 1;
    error = ERROR_NO_MORE_ENTRIES;
    while (ExNext(lock, fib)) {
        size_t mark;
        mark = buffer.length;
        if (!first) oc_buffer_append_char(&buffer, ',');
        oc_buffer_append_json_string(&buffer, fib->fib_FileName);
        if (buffer.failed) {
            /* A big drawer: end after the last whole entry and say so,
             * instead of failing or cutting a name (C-M2). */
            buffer.failed = 0;
            buffer.length = mark;
            out[mark] = '\0';
            *truncated = 1;
            break;
        }
        first = 0;
    }
    if (!*truncated) error = (int)IoErr();
    FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    if (error != ERROR_NO_MORE_ENTRIES) return error;
    out[buffer.length] = ']';
    out[buffer.length + 1U] = '\0';
    *len = buffer.length + 1U;
    return 0;
}

static int amiga_read_file(void *user, const char *path, char *out, size_t cap, size_t *len)
{
    BPTR file;
    LONG got;
    (void)user;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return (int)IoErr();
    /* A file larger than the buffer returns its prefix; the core marks the
     * result truncated because it exceeds the output cap. */
    got = Read(file, out, (LONG)(cap - 1U));
    if (got < 0L) {
        int error;
        error = (int)IoErr();
        Close(file);
        return error;
    }
    Close(file);
    out[(size_t)got] = '\0';
    *len = (size_t)got;
    return 0;
}

static int amiga_write_file(void *user, const char *path, const char *data, size_t length, int overwrite)
{
    BPTR existing;
    BPTR file;
    LONG written;
    (void)user;
    existing = Lock((STRPTR)path, ACCESS_READ);
    if (existing != 0) {
        UnLock(existing);
        if (!overwrite) return ERROR_OBJECT_EXISTS;
    }
    file = Open((STRPTR)path, MODE_NEWFILE);
    if (file == 0) return (int)IoErr();
    written = Write(file, (APTR)data, (LONG)length);
    if (written != (LONG)length) {
        int error;
        error = (int)IoErr();
        Close(file);
        return error != 0 ? error : ERROR_DISK_FULL;
    }
    if (!Close(file)) return (int)IoErr();
    return 0;
}

/* Chunked upload: append at `offset`, which must be the current size. */
static int amiga_append_file(void *user, const char *path, const char *data, size_t length,
    unsigned long offset, unsigned long *new_size)
{
    BPTR file;
    LONG end;
    LONG written;
    int error;
    (void)user;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return (int)IoErr();
    if (Seek(file, 0L, OFFSET_END) < 0L || (end = Seek(file, 0L, OFFSET_CURRENT)) < 0L) {
        error = (int)IoErr();
        Close(file);
        return error != 0 ? error : ERROR_SEEK_ERROR;
    }
    if ((unsigned long)end != offset) {
        Close(file);
        return ERROR_SEEK_ERROR;
    }
    written = Write(file, (APTR)data, (LONG)length);
    error = written == (LONG)length ? 0 : (int)IoErr();
    if (!Close(file) && error == 0) error = (int)IoErr();
    if (error == 0 && written != (LONG)length) error = ERROR_DISK_FULL;
    if (error != 0) return error;
    *new_size = offset + (unsigned long)length;
    return 0;
}

static int amiga_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    (void)user;
    return oc_update_amiga_hash(path, hex, size);
}

static int amiga_app_update(void *user, const oc_update_manifest *manifest, char *detail, size_t cap,
    int *error_code)
{
    oc_node_platform_amiga *platform;
    oc_update_ops ops;
    platform = (oc_node_platform_amiga *)user;
    /* (#97) Refused before the first file changes: the restart could not
     * repeat every start argument in its place. */
    if (oc_update_refuse_restart(manifest, platform->restart_refused, detail, cap)) {
        if (error_code != NULL) *error_code = 0;
        return (int)OC_UPDATE_PREPARE_FAILED;
    }
    oc_update_amiga_ops(&ops);
    return (int)oc_update_apply(&ops, platform->install_dir, manifest, detail, cap, error_code);
}

static int amiga_mkdir(void *user, const char *path)
{
    BPTR lock;
    (void)user;
    lock = CreateDir((STRPTR)path);
    if (lock == 0) return (int)IoErr();
    UnLock(lock);
    return 0;
}

static int amiga_rename(void *user, const char *from_path, const char *to_path)
{
    (void)user;
    return Rename((STRPTR)from_path, (STRPTR)to_path) ? 0 : (int)IoErr();
}

static int amiga_delete(void *user, const char *path)
{
    (void)user;
    return DeleteFile((STRPTR)path) ? 0 : (int)IoErr();
}

static int amiga_which(void *user, const char *name, char *out, size_t cap, size_t *len)
{
    char candidate[OC_NI_PATH_MAX];
    BPTR lock;
    size_t name_length;
    (void)user;
    name_length = strlen(name);
    if (name_length + 3U >= sizeof(candidate)) return ERROR_LINE_TOO_LONG;
    strcpy(candidate, "C:");
    strcat(candidate, name);
    lock = Lock((STRPTR)candidate, ACCESS_READ);
    if (lock == 0) return (int)IoErr();
    UnLock(lock);
    return write_text(out, cap, len, candidate);
}

/* ------------------------------------------------------------ system.run */

/*
 * system.run without an unbounded wait (C-H2). The command line goes into a
 * three-line script run asynchronously by a background shell:
 *
 *     FailAt 2147483647
 *     Stack 32768
 *     <command line>
 *     Echo >T:OpenClaw-Run-<n>.rc $RC
 *
 * (oc_ni_run_script). The node worker has no CLI to inherit a default
 * stack from, so both the shell process (NP_StackSize) and the command
 * (the Stack line) get OC_NI_RUN_STACK_BYTES explicitly (#50). A cwd is
 * entered for SystemTagList only (CurrentDir), which gives the shell a
 * DupLock of it; the node's own directory is restored at once (#51).
 *
 * so the node keeps serving its connection, sees the command's return code
 * in the .rc record, and finds the child by its output handle. On expiry,
 * cancellation or a lost connection it sends CTRL-C and CTRL-D to that
 * shell and waits at most OC_NI_RUN_BREAK_GRACE_MS more.
 *
 * Nothing the child may still use is freed or removed without evidence
 * that it ended (H1): the child was seen (or wrote its record), can no
 * longer be found, and its output handle is released - with SYS_Asynch the
 * shell closes that handle when it ends, and until then the T: output file
 * cannot be locked exclusively. Otherwise the start string, script, output
 * and record stay with the child (oc_node_run_left), the number is never
 * reused, and a later run frees them once the evidence is there.
 */

static unsigned long platform_datestamp_ms(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 86400000UL +
        (unsigned long)stamp.ds_Minute * 60000UL +
        (unsigned long)stamp.ds_Tick * 20UL;
}

/*
 * Monotonic milliseconds since the run started (M4): the E-clock of
 * timer.device, opened just for this run under its own base name, summed
 * up per reading so it never goes back and never wraps within a run.
 * DateStamp, which jumps when the clock is set, is the fallback when
 * timer.device cannot be opened (a jump then only ends the wait early).
 */
typedef struct amiga_run_clock {
    struct MsgPort *port;
    struct timerequest *request;
    int device_open;
    int open;              /* E-clock readings are used */
    ULONG frequency;
    ULONG last_lo;
    ULONG pending_ticks;   /* < frequency */
    unsigned long ms;      /* whole seconds so far, in ms */
    unsigned long start_ms;
} amiga_run_clock;

static void amiga_run_clock_open(amiga_run_clock *clock)
{
    struct EClockVal value;
    memset(clock, 0, sizeof(*clock));
    clock->start_ms = platform_datestamp_ms();
    clock->port = CreateMsgPort();
    if (clock->port == NULL) return;
    clock->request = (struct timerequest *)CreateIORequest(clock->port, (LONG)sizeof(struct timerequest));
    if (clock->request == NULL) {
        DeleteMsgPort(clock->port);
        clock->port = NULL;
        return;
    }
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)clock->request, 0UL) != 0L) {
        DeleteIORequest((struct IORequest *)clock->request);
        DeleteMsgPort(clock->port);
        clock->request = NULL;
        clock->port = NULL;
        return;
    }
    clock->device_open = 1;
    oc_node_run_timer_base = clock->request->tr_node.io_Device;
    clock->frequency = ReadEClock(&value);
    clock->last_lo = value.ev_lo;
    clock->open = 1;
    /* pending * 1000 must fit 32 bits; classic E-clocks are ~0.7 MHz. */
    if (clock->frequency == 0UL || clock->frequency > 4000000UL) clock->open = 0;
}

static unsigned long amiga_run_clock_ms(amiga_run_clock *clock)
{
    struct EClockVal value;
    ULONG delta;
    if (!clock->open) return platform_datestamp_ms() - clock->start_ms;
    (void)ReadEClock(&value);
    /* Readings are at most a few seconds apart, far below a low-word wrap. */
    delta = value.ev_lo - clock->last_lo;
    clock->last_lo = value.ev_lo;
    clock->ms += (unsigned long)(delta / clock->frequency) * 1000UL;
    clock->pending_ticks += delta % clock->frequency;
    if (clock->pending_ticks >= clock->frequency) {
        clock->pending_ticks -= clock->frequency;
        clock->ms += 1000UL;
    }
    return clock->ms + (unsigned long)(clock->pending_ticks * 1000UL / clock->frequency);
}

static void amiga_run_clock_close(amiga_run_clock *clock)
{
    if (clock->request != NULL) {
        /* E-clock unit: only the base was used, no request is pending. */
        if (clock->device_open) CloseDevice((struct IORequest *)clock->request);
        DeleteIORequest((struct IORequest *)clock->request);
    }
    if (clock->port != NULL) DeleteMsgPort(clock->port);
    oc_node_run_timer_base = NULL;
    memset(clock, 0, sizeof(*clock));
}

typedef struct amiga_run_child {
    BPTR output;                  /* compared only, never used after the start */
    struct MsgPort *output_type;  /* fh_Type/fh_Arg1 of that handle, taken */
    LONG output_arg1;             /* while it was still ours; compared only */
    struct Process *process;      /* NULL until adopted */
    ULONG cli_number;
    struct Process *candidate;    /* last snapshot */
    ULONG candidate_cli;
} amiga_run_child;

typedef struct amiga_run_ctx {
    oc_node_platform_amiga *platform;
    amiga_run_child child;
    amiga_run_clock *clock;       /* NULL while reaping */
    const char *output_path;
    const char *rc_path;
} amiga_run_ctx;

/*
 * Under Forbid only. A CLI process is the run's child only if its standard
 * output is the run's handle and that handle still has the identity it had
 * at the start (M1). A process whose cli_StandardOutput equals the handle
 * holds a live FileHandle there, so reading its fields is safe.
 */
static int amiga_run_is_child(const amiga_run_child *child, struct Process *process)
{
    struct CommandLineInterface *cli;
    struct FileHandle *handle;
    if (process == NULL || process->pr_CLI == 0 || child->output == 0) return 0;
    cli = (struct CommandLineInterface *)BADDR(process->pr_CLI);
    if (cli->cli_StandardOutput != child->output) return 0;
    handle = (struct FileHandle *)BADDR(child->output);
    return handle->fh_Type == child->output_type && handle->fh_Arg1 == child->output_arg1;
}

/*
 * Candidate snapshot under Forbid: the adopted child at its CLI number, or
 * (not adopted yet) any CLI with the run's handle. FindCliProc/MaxCli are
 * the only DOS calls here; their autodocs ask for Forbid. No I/O.
 */
static int amiga_run_snapshot(void *user)
{
    amiga_run_child *child;
    ULONG count;
    ULONG number;
    int found;
    child = &((amiga_run_ctx *)user)->child;
    child->candidate = NULL;
    child->candidate_cli = 0UL;
    found = 0;
    Forbid();
    if (child->process != NULL) {
        struct Process *process;
        process = FindCliProc(child->cli_number);
        if (process == child->process && amiga_run_is_child(child, process)) {
            child->candidate = process;
            child->candidate_cli = child->cli_number;
            found = 1;
        }
    } else {
        count = MaxCli();
        for (number = 1UL; number <= count; number++) {
            struct Process *process;
            process = FindCliProc(number);
            if (!amiga_run_is_child(child, process)) continue;
            child->candidate = process;
            child->candidate_cli = number;
            found = 1;
            break;
        }
    }
    Permit();
    return found;
}

/* Outside Forbid: is the run's output still held (by the child)? */
static oc_ni_run_output amiga_run_output(void *user)
{
    BPTR lock;
    LONG error;
    lock = Lock((STRPTR)((amiga_run_ctx *)user)->output_path, EXCLUSIVE_LOCK);
    if (lock != 0) {
        UnLock(lock);
        return oc_ni_run_output_from_lock(1, 0L);
    }
    error = IoErr();
    return oc_ni_run_output_from_lock(0, (long)error);
}

static void amiga_run_adopt(void *user)
{
    amiga_run_child *child;
    child = &((amiga_run_ctx *)user)->child;
    child->process = child->candidate;
    child->cli_number = child->candidate_cli;
}

/* The candidate again, in the same Forbid as the signal (M1). */
static int amiga_run_signal(void *user)
{
    amiga_run_child *child;
    int sent;
    child = &((amiga_run_ctx *)user)->child;
    sent = 0;
    Forbid();
    if (child->candidate != NULL) {
        struct Process *process;
        process = FindCliProc(child->candidate_cli);
        if (process == child->candidate && amiga_run_is_child(child, process)) {
            Signal(&process->pr_Task, SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D);
            sent = 1;
        }
    }
    Permit();
    return sent;
}

/* Waits about wait_ms through the session hook (pings) or by sleeping. */
static int amiga_run_wait(oc_node_platform_amiga *platform, unsigned long wait_ms)
{
    if (platform->run_poll != NULL) return platform->run_poll(platform->run_poll_user, wait_ms);
    Delay((LONG)(wait_ms / 20UL) > 0L ? (LONG)(wait_ms / 20UL) : 1L);
    return 0;
}

static int amiga_run_probe_wait(void *user, unsigned long wait_ms)
{
    return amiga_run_wait(((amiga_run_ctx *)user)->platform, wait_ms);
}

static unsigned long amiga_run_probe_now(void *user)
{
    amiga_run_ctx *ctx;
    ctx = (amiga_run_ctx *)user;
    return ctx->clock != NULL ? amiga_run_clock_ms(ctx->clock) : platform_datestamp_ms();
}

/* 1 when the .rc record is complete ("<number>\n"); stores the number. */
static int amiga_run_read_rc(const char *path, int *has_code, long *code)
{
    BPTR file;
    char text[16];
    LONG got;
    LONG value;
    LONG used;
    LONG i;
    if (path == NULL || path[0] == '\0') return 0;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return 0;
    got = Read(file, text, (LONG)sizeof(text) - 1L);
    Close(file);
    if (got <= 0L) return 0;
    text[got] = '\0';
    for (i = 0L; i < got && text[i] != '\n'; i++) {}
    if (i == got) return 0;
    text[i] = '\0';
    used = StrToLong((STRPTR)text, &value);
    *has_code = used > 0L;
    *code = used > 0L ? (long)value : 0L;
    return 1;
}

static int amiga_run_probe_rc(void *user, int *has_code, long *code)
{
    return amiga_run_read_rc(((amiga_run_ctx *)user)->rc_path, has_code, code);
}

static void amiga_run_probe_init(oc_ni_run_probe *probe, amiga_run_ctx *ctx)
{
    probe->user = ctx;
    probe->snapshot = amiga_run_snapshot;
    probe->output = amiga_run_output;
    probe->adopt = amiga_run_adopt;
    probe->signal = amiga_run_signal;
    probe->wait = amiga_run_probe_wait;
    probe->now_ms = amiga_run_probe_now;
    probe->read_rc = amiga_run_probe_rc;
}

static void amiga_run_name(char *out, size_t cap, unsigned long number, const char *suffix)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, out, cap);
    oc_buffer_append_text(&buffer, "T:OpenClaw-Run-");
    oc_buffer_append_ulong(&buffer, number);
    oc_buffer_append_text(&buffer, suffix);
    if (!oc_buffer_finish(&buffer)) out[0] = '\0';
}

static const char *const amiga_run_suffixes[3] = { ".sh", ".out", ".rc" };

/* A number is free only when no kept run holds it and none of its three
 * files exists: nothing is deleted to make room. Any other lock error
 * (T: missing, ...) is reported as it is (L3). */
static oc_ni_run_name_state amiga_run_number_state(const oc_node_platform_amiga *platform,
    unsigned long number, LONG *error)
{
    char path[48];
    unsigned int i;
    for (i = 0U; i < OC_NODE_RUNS_LEFT_MAX; i++)
        if (platform->runs_left[i].in_use && platform->runs_left[i].number == number) return OC_NI_RUN_NAME_TAKEN;
    for (i = 0U; i < 3U; i++) {
        BPTR lock;
        LONG code;
        oc_ni_run_name_state state;
        amiga_run_name(path, sizeof(path), number, amiga_run_suffixes[i]);
        if (path[0] == '\0') {
            *error = ERROR_LINE_TOO_LONG;
            return OC_NI_RUN_NAME_ERROR;
        }
        lock = Lock((STRPTR)path, SHARED_LOCK);
        code = lock != 0 ? 0L : IoErr();
        if (lock != 0) UnLock(lock);
        state = oc_ni_run_name_from_lock(lock != 0, (long)code);
        if (state == OC_NI_RUN_NAME_ERROR) *error = code != 0L ? code : ERROR_OBJECT_IN_USE;
        if (state != OC_NI_RUN_NAME_FREE) return state;
    }
    return OC_NI_RUN_NAME_FREE;
}

static void amiga_run_delete_set(unsigned long number)
{
    char path[48];
    unsigned int i;
    for (i = 0U; i < 3U; i++) {
        amiga_run_name(path, sizeof(path), number, amiga_run_suffixes[i]);
        if (path[0] != '\0') (void)DeleteFile((STRPTR)path);
    }
}

/* Leaves a run's resources to its child; tracked for a later reap. */
static void amiga_run_leave(oc_node_platform_amiga *platform, unsigned long number,
    const amiga_run_child *child, int seen, char *start_command)
{
    unsigned int i;
    platform->runs_abandoned++;
    for (i = 0U; i < OC_NODE_RUNS_LEFT_MAX; i++) {
        oc_node_run_left *left;
        left = &platform->runs_left[i];
        if (left->in_use) continue;
        left->in_use = 1;
        left->seen = seen;
        left->number = number;
        left->process = child->process;
        left->cli_number = (unsigned long)child->cli_number;
        left->output = (long)child->output;
        left->output_type = child->output_type;
        left->output_arg1 = (long)child->output_arg1;
        left->start_command = start_command;
        return;
    }
    /* No free entry: never freed, never removed; run_counter moves on. */
}

/*
 * Frees what earlier children left, but only on evidence of their end
 * (H1): no candidate - for a child only known by its record (process
 * NULL) no CLI with its handle and identity - and then its output
 * released. A stale match only keeps the entry; nothing is signalled.
 */
static void amiga_run_reap(oc_node_platform_amiga *platform)
{
    unsigned int i;
    for (i = 0U; i < OC_NODE_RUNS_LEFT_MAX; i++) {
        oc_node_run_left *left;
        amiga_run_ctx ctx;
        oc_ni_run_probe probe;
        char output_path[48];
        left = &platform->runs_left[i];
        if (!left->in_use || !left->seen) continue;
        amiga_run_name(output_path, sizeof(output_path), left->number, ".out");
        if (output_path[0] == '\0') continue;
        memset(&ctx, 0, sizeof(ctx));
        ctx.platform = platform;
        ctx.output_path = output_path;
        ctx.rc_path = "";
        ctx.child.output = (BPTR)left->output;
        ctx.child.output_type = (struct MsgPort *)left->output_type;
        ctx.child.output_arg1 = (LONG)left->output_arg1;
        ctx.child.process = (struct Process *)left->process;
        ctx.child.cli_number = (ULONG)left->cli_number;
        amiga_run_probe_init(&probe, &ctx);
        if (!oc_ni_run_end_confirmed(&probe)) continue;
        FreeVec(left->start_command);
        amiga_run_delete_set(left->number);
        memset(left, 0, sizeof(*left));
        platform->runs_reaped++;
    }
}

#define AMIGA_RUN_NAME_ATTEMPTS 32U

/* A shared lock on the run's directory, or the reason there is none (#51). */
static int amiga_run_dir_lock(const char *path, BPTR *dir)
{
    struct FileInfoBlock *fib;
    BPTR lock;
    int error;
    *dir = 0;
    lock = Lock((STRPTR)path, SHARED_LOCK);
    if (lock == 0) {
        error = (int)IoErr();
        return error != 0 ? error : ERROR_OBJECT_NOT_FOUND;
    }
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) {
        UnLock(lock);
        return ERROR_NO_FREE_STORE;
    }
    error = 0;
    if (!Examine(lock, fib)) {
        error = (int)IoErr();
        if (error == 0) error = ERROR_OBJECT_WRONG_TYPE;
    } else if (fib->fib_DirEntryType <= 0) error = ERROR_OBJECT_WRONG_TYPE;
    FreeDosObject(DOS_FIB, fib);
    if (error != 0) {
        UnLock(lock);
        return error;
    }
    *dir = lock;
    return 0;
}

/*
 * 1 when every command the script uses besides the request's line
 * (oc_ni_run_script_helper: FailAt, Stack, Echo) is resident and enabled
 * (#51). The shell looks a name up on the resident list - the user list,
 * then the system list with its built-ins - before the current directory,
 * so a file of that name in the run's cwd cannot run instead. A built-in
 * switched off with Resident REMOVE (CMD_DISABLED) would be looked up in
 * the cwd: then nothing runs there. The lists change only under Forbid.
 */
static int amiga_run_helpers_resident(void)
{
    const char *name;
    struct Segment *segment;
    unsigned int i;
    int resident;
    resident = 1;
    Forbid();
    for (i = 0U; resident && (name = oc_ni_run_script_helper(i)) != NULL; i++) {
        segment = FindSegment((STRPTR)name, NULL, FALSE);
        if (segment == NULL) segment = FindSegment((STRPTR)name, NULL, TRUE);
        if (segment == NULL || segment->seg_UC < CMD_INTERNAL) resident = 0;
    }
    Permit();
    return resident;
}

static int amiga_run_bounded(void *user, const char *command_line, const char *cwd,
    unsigned long timeout_ms, char *out, size_t cap, size_t *len, oc_ni_run_outcome *outcome)
{
    oc_node_platform_amiga *platform;
    char script_path[48];
    char output_path[48];
    char rc_path[48];
    char script_text[OC_NI_CMDLINE_MAX + 96U];
    size_t script_length;
    char *start_command;
    oc_buffer buffer;
    BPTR script;
    BPTR input;
    BPTR output;
    BPTR dir;
    BPTR caller_dir;
    LONG result;
    LONG got;
    LONG name_error;
    int error;
    unsigned int attempt;
    unsigned long number;
    struct TagItem tags[5];
    amiga_run_clock clock;
    amiga_run_ctx ctx;
    oc_ni_run_probe probe;
    oc_ni_run_supervision supervision;
    platform = (oc_node_platform_amiga *)user;
    memset(outcome, 0, sizeof(*outcome));
    *len = 0U;
    out[0] = '\0';
    /* The dispatcher's rule, again here (M5): one script line. */
    if (!oc_ni_run_line_ok(command_line)) return ERROR_BAD_TEMPLATE;
    /* With a cwd, again too (#51): an absolute program, and helpers the
     * cwd cannot shadow - checked before any file is made. */
    if (cwd != NULL && cwd[0] != '\0') {
        if (!oc_ni_run_line_cwd_ok(command_line)) return ERROR_BAD_TEMPLATE;
        if (!amiga_run_helpers_resident()) return ERROR_OBJECT_NOT_FOUND;
    }

    amiga_run_reap(platform);
    /* Fresh names: a set an earlier child may still use is skipped. */
    script = 0;
    number = 0UL;
    error = ERROR_OBJECT_IN_USE;
    for (attempt = 0U; attempt < AMIGA_RUN_NAME_ATTEMPTS; attempt++) {
        oc_ni_run_name_state state;
        platform->run_counter++;
        number = platform->run_counter;
        if (number == 0UL) continue;
        name_error = 0L;
        state = amiga_run_number_state(platform, number, &name_error);
        /* A genuine error (T: missing, ...) is the answer, not "in use" (L3). */
        if (state == OC_NI_RUN_NAME_ERROR) return (int)name_error;
        if (state == OC_NI_RUN_NAME_TAKEN) continue;
        amiga_run_name(script_path, sizeof(script_path), number, ".sh");
        amiga_run_name(output_path, sizeof(output_path), number, ".out");
        amiga_run_name(rc_path, sizeof(rc_path), number, ".rc");
        if (script_path[0] == '\0' || output_path[0] == '\0' || rc_path[0] == '\0') return ERROR_LINE_TOO_LONG;
        script = Open((STRPTR)script_path, MODE_NEWFILE);
        if (script != 0) break;
        error = (int)IoErr();
        if (error == 0) error = ERROR_OBJECT_IN_USE;
    }
    if (script == 0) return error;
    error = 0;
    script_length = oc_ni_run_script(script_text, sizeof(script_text), command_line, rc_path);
    if (script_length == 0U) error = ERROR_LINE_TOO_LONG;
    else if (Write(script, script_text, (LONG)script_length) != (LONG)script_length) {
        error = (int)IoErr();
        if (error == 0) error = ERROR_DISK_FULL;
    }
    if (!Close(script) && error == 0) error = (int)IoErr();
    if (error != 0) {
        /* No child yet: the script is ours. */
        (void)DeleteFile((STRPTR)script_path);
        return error;
    }

    /* The command string stays allocated if the child outlives the wait. */
    start_command = (char *)AllocVec(sizeof(script_path) + 16U, MEMF_PUBLIC | MEMF_CLEAR);
    if (start_command == NULL) {
        (void)DeleteFile((STRPTR)script_path);
        return ERROR_NO_FREE_STORE;
    }
    oc_buffer_init(&buffer, start_command, sizeof(script_path) + 16U);
    /* Absolute: the shell looks for a bare command in its current
     * directory before C:, and that is the request's cwd now (#51) - a
     * file named Execute there must not run instead. */
    oc_buffer_append_text(&buffer, "C:Execute ");
    oc_buffer_append_text(&buffer, script_path);
    if (!oc_buffer_finish(&buffer)) {
        FreeVec(start_command);
        (void)DeleteFile((STRPTR)script_path);
        return ERROR_LINE_TOO_LONG;
    }

    /* The run's directory must exist before anything starts (#51). */
    dir = 0;
    if (cwd != NULL && cwd[0] != '\0') {
        error = amiga_run_dir_lock(cwd, &dir);
        if (error != 0) {
            FreeVec(start_command);
            (void)DeleteFile((STRPTR)script_path);
            return error;
        }
    }
    input = Open((STRPTR)"NIL:", MODE_OLDFILE);
    if (input == 0) {
        error = (int)IoErr();
        if (dir != 0) UnLock(dir);
        FreeVec(start_command);
        (void)DeleteFile((STRPTR)script_path);
        return error;
    }
    output = Open((STRPTR)output_path, MODE_NEWFILE);
    if (output == 0) {
        error = (int)IoErr();
        Close(input);
        if (dir != 0) UnLock(dir);
        FreeVec(start_command);
        (void)DeleteFile((STRPTR)script_path);
        return error;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.platform = platform;
    ctx.output_path = output_path;
    ctx.rc_path = rc_path;
    ctx.child.output = output;
    /* The handle's identity, read while it is still ours (M1). */
    ctx.child.output_type = ((struct FileHandle *)BADDR(output))->fh_Type;
    ctx.child.output_arg1 = ((struct FileHandle *)BADDR(output))->fh_Arg1;
    tags[0].ti_Tag = SYS_Input;
    tags[0].ti_Data = (ULONG)input;
    tags[1].ti_Tag = SYS_Output;
    tags[1].ti_Data = (ULONG)output;
    tags[2].ti_Tag = SYS_Asynch;
    tags[2].ti_Data = TRUE;
    tags[3].ti_Tag = NP_StackSize;
    tags[3].ti_Data = OC_NI_RUN_STACK_BYTES;
    tags[4].ti_Tag = TAG_DONE;
    tags[4].ti_Data = 0UL;
    /* The shell inherits the caller's current directory (a DupLock). */
    caller_dir = 0;
    if (dir != 0) caller_dir = CurrentDir(dir);
    result = SystemTagList((STRPTR)start_command, tags);
    if (dir != 0) {
        (void)CurrentDir(caller_dir);
        UnLock(dir);
    }
    if (result == -1L) {
        /* Not started: the handles are still ours. */
        error = (int)IoErr();
        Close(output);
        Close(input);
        FreeVec(start_command);
        (void)DeleteFile((STRPTR)output_path);
        (void)DeleteFile((STRPTR)script_path);
        return error != 0 ? error : ERROR_OBJECT_NOT_FOUND;
    }
    /* From here on the shell owns input and output. */

    amiga_run_clock_open(&clock);
    ctx.clock = &clock;
    amiga_run_probe_init(&probe, &ctx);
    oc_ni_run_supervise(&probe, timeout_ms, outcome, &supervision);
    ctx.clock = NULL;
    amiga_run_clock_close(&clock);

    if (!supervision.confirmed) {
        /* Abandoned, or its end not confirmed: no exit code, no success,
         * nothing freed or removed (M3, H1). */
        amiga_run_leave(platform, number, &ctx.child, supervision.seen, start_command);
        return 0;
    }
    FreeVec(start_command);
    {
        BPTR readback;
        readback = Open((STRPTR)output_path, MODE_OLDFILE);
        if (readback != 0) {
            got = Read(readback, out, (LONG)(cap - 1U));
            Close(readback);
            if (got > 0L) {
                out[(size_t)got] = '\0';
                *len = (size_t)got;
            }
        }
    }
    amiga_run_delete_set(number);
    return 0;
}

/* AmigaDOS Fault() text for an IoErr code, e.g. "object not found". */
static void amiga_describe_error(void *user, int code, char *out, size_t cap)
{
    (void)user;
    out[0] = '\0';
    if (cap < 2U) return;
    if (!Fault((LONG)code, NULL, (STRPTR)out, (LONG)cap)) out[0] = '\0';
    out[cap - 1U] = '\0';
}

void oc_node_platform_amiga_init(oc_node_platform_amiga *platform)
{
    if (platform == NULL) return;
    memset(platform, 0, sizeof(*platform));
    /* Run names start elsewhere after each node start (seconds of the
     * clock), so a restarted node rarely meets an older set; a set that
     * still exists is skipped anyway (amiga_run_number_state). */
    {
        struct DateStamp stamp;
        DateStamp(&stamp);
        platform->run_counter = (unsigned long)stamp.ds_Days * 86400UL +
            (unsigned long)stamp.ds_Minute * 60UL + (unsigned long)stamp.ds_Tick / 50UL;
    }
    platform->callbacks.user = platform;
    platform->callbacks.device_info = amiga_device_info;
    platform->callbacks.device_status = amiga_device_status;
    platform->callbacks.fs_list_dir = amiga_list_dir;
    platform->callbacks.fs_read_file = amiga_read_file;
    platform->callbacks.fs_write_file = amiga_write_file;
    platform->callbacks.fs_mkdir = amiga_mkdir;
    platform->callbacks.fs_rename = amiga_rename;
    platform->callbacks.fs_delete = amiga_delete;
    platform->callbacks.system_which = amiga_which;
    platform->callbacks.system_run = NULL;
    platform->callbacks.system_run_bounded = amiga_run_bounded;
    /* screen.snapshot is served by oc_node_platform_amiga_snapshot, which
     * can produce more than the dispatcher's fixed output buffer. */
    platform->callbacks.screen_snapshot = NULL;
    platform->callbacks.describe_error = amiga_describe_error;
    platform->callbacks.fs_append_file = amiga_append_file;
    platform->callbacks.fs_hash = amiga_hash;
    platform->callbacks.app_update = amiga_app_update;
}

/* ------------------------------------------------------------ snapshot */

void oc_node_snapshot_free(oc_node_snapshot *snapshot)
{
    oc_screen_grab_free(snapshot);
}

/*
 * The node has no window and keeps no library open between requests:
 * intuition.library and graphics.library are opened for one capture. A
 * caller may hold the same globals open; they are restored afterwards.
 */
int oc_node_platform_amiga_snapshot(
    oc_node_platform_amiga *platform,
    unsigned long max_width,
    unsigned long max_height,
    oc_node_snapshot *snapshot)
{
    oc_screen_grab_request request;
    struct IntuitionBase *caller_intuition;
    struct GfxBase *caller_graphics;
    int error;
    if (platform == NULL || snapshot == NULL) return ERROR_REQUIRED_ARG_MISSING;
    memset(snapshot, 0, sizeof(*snapshot));
    memset(&request, 0, sizeof(request));
    request.max_width = max_width;
    request.max_height = max_height;
    request.use_readpixel = platform->snapshot_use_readpixel;
    caller_intuition = IntuitionBase;
    caller_graphics = GfxBase;
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39UL);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39UL);
    /* The default public screen, all of it. */
    if (IntuitionBase == NULL || GfxBase == NULL) error = ERROR_INVALID_RESIDENT_LIBRARY;
    else error = oc_screen_grab_amiga(&request, snapshot);
    if (GfxBase != NULL) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase != NULL) CloseLibrary((struct Library *)IntuitionBase);
    GfxBase = caller_graphics;
    IntuitionBase = caller_intuition;
    if (error == 0) platform->snapshot_counter++;
    return error;
}
