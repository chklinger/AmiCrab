#include <dos/dos.h>
#include <dos/rdargs.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <string.h>

#include <dos/datetime.h>
#include <dos/dosextens.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <proto/icon.h>
#include <proto/wb.h>
#include <workbench/workbench.h>

#include "openclaw/oc_install.h"
#include "openclaw/oc_launch_amiga.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_version.h"

/*
 * OpenClawStart START PROGRAM ARGS...   start PROGRAM detached from this Shell
 * OpenClawStart STOP                    CTRL-C the running node and wait (RC 0
 *                                       also when it was not running)
 * OpenClawStart STATUS                  RC 0 when running, 5 otherwise
 * OpenClawStart RESTART [DELAY=s] [CONFIRM=s UPDATEDIR=drawer] PROGRAM ARGS...
 *     stop the running node, start PROGRAM; with CONFIRM, wait until the new
 *     node deleted UPDATEDIR/OpenClawUpdate.pending (its first Gateway
 *     connection), otherwise roll the update back and start the old node.
 *     After confirmation, a chat that was open when the update began is
 *     stopped with CTRL-C and relaunched from UPDATEDIR.
 *     Started detached by OpenClawNode after app.update; logs to
 *     T:OpenClawNode.log.
 * OpenClawStart SETUP [DRAWER=drawer] [EXEC=SAFE|TRUSTED]
 *     (0.9.22) run by both installers after copying the package: writes the
 *     drawer-specific Start-OpenClawNode, Stop-OpenClawNode and
 *     Uninstall-AmiCrab into DRAWER (default: the drawer OpenClawStart was
 *     loaded from) and sets the protection bits of the package files there.
 *     Paths are quoted, so drawers with spaces work on any volume. EXEC sets
 *     the node trust mode in OpenClawNode.prefs (created when missing) and
 *     keeps every other line of that file. (0.9.25) A drawer without an
 *     icon of its own gets the system's default drawer icon, so Workbench
 *     shows it; an existing icon is never replaced.
 * OpenClawStart UPDATEWATCH [CONFIRM=s] UPDATEDIR=drawer PROGRAM ARGS...
 *     (0.9.38) the watchdog of AmiCrab's online update, started detached
 *     by the AmiCrab that just swapped the files (from this program's
 *     backup when the update replaced it, so it is the known-good one):
 *     waits until that AmiCrab has ended (its port AmiCrab.update.restart
 *     is gone), starts PROGRAM (the new AmiCrab) with ARGS, and waits until
 *     it deletes UPDATEDIR/AmiCrabUpdate.pending (once its window is
 *     open). When that does not happen within CONFIRM seconds (default 90)
 *     or the new AmiCrab ends first, it is stopped, the update is rolled
 *     back, UPDATEDIR/AmiCrabUpdate.result says so and the previous
 *     AmiCrab starts again. No network, no Gateway, no node are involved.
 *     (1.0.20) An AmiCrab is also seen when started from a Shell; none is
 *     ever started while one runs. One still running after the 60 s exit
 *     window may confirm by its own start within CONFIRM more seconds; if
 *     it ends without that, the new one is started and watched.
 *     (review4) CTRL-C goes only to the AmiCrab this watchdog launched
 *     (known by process and seglist, never by name); one it did not start
 *     that runs on past 60 + CONFIRM s is left alone and nothing is
 *     launched or undone (NOT UNDONE: the next AmiCrab start decides).
 *     Files are only rolled back while no AmiCrab runs; after the watched
 *     one ended, another one gets 60 s to end. CONFIRM is clamped to
 *     10..3600 s.
 *     (review3) AmiCrabUpdate.result is one tagged line
 *     (oc_update_watch_note): UNDONE / UNDO FAILED / NOT UNDONE, why (not
 *     started, ended unconfirmed, no confirmation in time, another
 *     AmiCrab ran on, or the installing one did not end), and whether the
 *     launched one got or ignored CTRL-C. It is written for every outcome
 *     but a confirmed update, also when the watchdog gives up before
 *     launching.
 *     Logs to T:AmiCrabUpdate.log.
 * OpenClawStart UPDATEROLLBACK UPDATEDIR=drawer
 *     (0.9.38) undoes an online update whose record is still there (for
 *     a new AmiCrab that does not start at all).
 */

const char openclaw_start_version_tag[] = "\0$VER: OpenClawStart " OC_APP_VERSION " (" OC_APP_DATE ")";

#define START_TEMPLATE "START/S,STOP/S,STATUS/S,RESTART/S,SETUP/S,DRAWER/K,EXEC/K,NAME/K,STACK/K/N,TIMEOUT/K/N,DELAY/K/N,CONFIRM/K/N,UPDATEDIR/K,UPDATEWATCH/S,UPDATEROLLBACK/S,PROGRAM,ARGS/F"
#define DEFAULT_NAME "OpenClaw Node"
/* The chat program (0.9.22: AmiCrab). Workbench, WBDock and the Shell all
 * name its process after the program. */
#define CHAT_NAME "AmiCrab"
#define CHAT_PROGRAM "AmiCrab"
#define LOG_PATH "T:OpenClawNode.log"

enum { ARG_START, ARG_STOP, ARG_STATUS, ARG_RESTART, ARG_SETUP, ARG_DRAWER, ARG_EXEC, ARG_NAME, ARG_STACK, ARG_TIMEOUT, ARG_DELAY,
    ARG_CONFIRM, ARG_UPDATEDIR, ARG_UPDATEWATCH, ARG_UPDATEROLLBACK, ARG_PROGRAM, ARG_ARGS, ARG_COUNT };

static void say(const char *first, const char *second)
{
    PutStr((CONST_STRPTR)first);
    if (second != NULL) PutStr((CONST_STRPTR)second);
    PutStr((CONST_STRPTR)"\n");
}

/* Appends one dated line to the node log (the node bounds its size). */
static void log_line(const char *first, const char *second)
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
    file = Open((CONST_STRPTR)LOG_PATH, MODE_READWRITE);
    if (file == 0) return;
    (void)Seek(file, 0L, OFFSET_END);
    FPuts(file, (CONST_STRPTR)date);
    FPuts(file, (CONST_STRPTR)" ");
    FPuts(file, (CONST_STRPTR)time);
    FPuts(file, (CONST_STRPTR)" OpenClawStart: ");
    FPuts(file, (CONST_STRPTR)first);
    if (second != NULL) FPuts(file, (CONST_STRPTR)second);
    FPuts(file, (CONST_STRPTR)"\n");
    Close(file);
}

static int start_node(const char *name, LONG *args)
{
    oc_launch_spec spec;
    oc_launch_result result;
    if (args[ARG_PROGRAM] == 0L) {
        say("OpenClawStart: PROGRAM missing", NULL);
        return RETURN_FAIL;
    }
    spec.program = (const char *)args[ARG_PROGRAM];
    spec.arguments = args[ARG_ARGS] != 0L ? (const char *)args[ARG_ARGS] : "";
    spec.process_name = name;
    spec.stack_size = args[ARG_STACK] != 0L ? (unsigned long)*(LONG *)args[ARG_STACK] : OC_LAUNCH_DEFAULT_STACK;
    if (spec.stack_size < 16384UL) spec.stack_size = 16384UL;
    result = oc_launch_detached(&spec);
    switch (result) {
    case OC_LAUNCH_OK:
        say("OpenClaw: background process started: ", name);
        return RETURN_OK;
    case OC_LAUNCH_ALREADY_RUNNING:
        say("OpenClaw: already running: ", name);
        return RETURN_WARN;
    case OC_LAUNCH_PROGRAM_NOT_FOUND:
        say("OpenClaw: cannot load program: ", spec.program);
        return RETURN_ERROR;
    case OC_LAUNCH_INVALID_ARGUMENT:
        say("OpenClawStart: invalid arguments", NULL);
        return RETURN_FAIL;
    default:
        say("OpenClaw: could not create the process (memory?)", NULL);
        return RETURN_ERROR;
    }
}

static int stop_node(const char *name, LONG *args)
{
    unsigned long seconds;
    oc_launch_result result;
    seconds = args[ARG_TIMEOUT] != 0L ? (unsigned long)*(LONG *)args[ARG_TIMEOUT] : 15UL;
    result = oc_launch_stop(name, seconds * 50UL);
    if (result == OC_LAUNCH_OK) {
        say("OpenClaw: stopped: ", name);
        return RETURN_OK;
    }
    /* Idempotent: installers and uninstallers stop unconditionally. */
    if (result == OC_LAUNCH_NOT_RUNNING) {
        say("OpenClaw: not running: ", name);
        return RETURN_OK;
    }
    say("OpenClaw: does not respond to CTRL-C: ", name);
    return RETURN_ERROR;
}

static int pending_exists(const char *dir)
{
    char path[OC_UPDATE_PATH_MAX];
    BPTR lock;
    if (!oc_update_join(path, sizeof(path), dir, OC_UPDATE_PENDING_NAME, NULL)) return 0;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == 0) return 0;
    UnLock(lock);
    return 1;
}

/*
 * The AmiCrab process, under Forbid (1.0.20, B-W2): by task name (started
 * from Workbench, WBDock or by this program) or by the command a Shell
 * runs ("Shell Process", "Background CLI" after Run): such a task does not
 * carry the program's name. Only a Shell that has a command loaded counts.
 */
static struct Task *find_chat_forbidden(void)
{
    struct ExecBase *exec;
    struct List *lists[2];
    struct Node *node;
    struct Task *self;
    unsigned int i;
    node = (struct Node *)FindTask((CONST_STRPTR)CHAT_NAME);
    if (node != NULL) return (struct Task *)node;
    exec = SysBase;
    self = FindTask(NULL);
    lists[0] = &exec->TaskReady;
    lists[1] = &exec->TaskWait;
    for (i = 0U; i < 2U; i++) {
        for (node = lists[i]->lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
            struct Process *process;
            struct CommandLineInterface *cli;
            const UBYTE *name;
            if (node->ln_Type != NT_PROCESS || (struct Task *)node == self) continue;
            process = (struct Process *)node;
            cli = (struct CommandLineInterface *)BADDR(process->pr_CLI);
            if (cli == NULL || cli->cli_Module == (BPTR)0) continue;
            name = (const UBYTE *)BADDR(cli->cli_CommandName);
            if (name != NULL && oc_update_command_names((const char *)name + 1, (size_t)name[0], CHAT_PROGRAM))
                return (struct Task *)node;
        }
    }
    return NULL;
}

static int chat_running(void)
{
    int found;
    Forbid();
    found = find_chat_forbidden() != NULL;
    Permit();
    return found;
}

/* CTRL-C to every AmiCrab found (also one in a Shell) and wait up to
 * ticks for none to be left. OC_LAUNCH_OK, _NOT_RUNNING or _TIMEOUT. */
static oc_launch_result stop_chat(unsigned long ticks)
{
    struct Task *task;
    struct Task *signalled;
    unsigned long waited;
    Forbid();
    task = find_chat_forbidden();
    if (task != NULL) Signal(task, SIGBREAKF_CTRL_C);
    Permit();
    if (task == NULL) return OC_LAUNCH_NOT_RUNNING;
    signalled = task;
    for (waited = 0UL; waited < ticks; waited += 10UL) {
        Delay(10L);
        Forbid();
        task = find_chat_forbidden();
        /* A second one (rare): it gets its CTRL-C too, once. */
        if (task != NULL && task != signalled) {
            Signal(task, SIGBREAKF_CTRL_C);
            signalled = task;
        }
        Permit();
        if (task == NULL) return OC_LAUNCH_OK;
    }
    return OC_LAUNCH_TIMEOUT;
}

static int restart_chat(const char *dir)
{
    char program[OC_UPDATE_PATH_MAX];
    oc_launch_spec spec;
    oc_launch_result result;
    if (!chat_running()) {
        log_line("Chat closed in the meantime; no restart", NULL);
        return RETURN_OK;
    }
    result = stop_chat(30UL * 50UL);
    if (result == OC_LAUNCH_TIMEOUT) {
        log_line("Chat does not respond to CTRL-C; no second process started", NULL);
        return RETURN_WARN;
    }
    if (!oc_update_join(program, sizeof(program), dir, CHAT_PROGRAM, NULL)) {
        log_line("Chat path after update is too long", NULL);
        return RETURN_WARN;
    }
    spec.program = program;
    spec.arguments = "";
    spec.process_name = CHAT_NAME;
    spec.stack_size = OC_LAUNCH_DEFAULT_STACK;
    result = oc_launch_detached(&spec);
    if (result != OC_LAUNCH_OK) {
        log_line("updated chat could not be started", NULL);
        return RETURN_WARN;
    }
    log_line("updated chat restarted", NULL);
    return RETURN_OK;
}

/*
 * Restart after app.update. The node that asked for it has already sent its
 * answer; it is stopped with CTRL-C, then PROGRAM (the new binary) starts.
 */
static int restart_node(const char *name, LONG *args)
{
    unsigned long delay;
    unsigned long confirm;
    unsigned long waited;
    const char *dir;
    int chat_was_running;
    int rc;
    delay = args[ARG_DELAY] != 0L ? (unsigned long)*(LONG *)args[ARG_DELAY] : 1UL;
    confirm = args[ARG_CONFIRM] != 0L ? (unsigned long)*(LONG *)args[ARG_CONFIRM] : 0UL;
    dir = args[ARG_UPDATEDIR] != 0L ? (const char *)args[ARG_UPDATEDIR] : NULL;
    chat_was_running = chat_running();
    if (delay > 0UL) Delay((LONG)(delay * 50UL));
    if (oc_launch_stop(name, 30UL * 50UL) == OC_LAUNCH_TIMEOUT) {
        log_line("Restart cancelled: old node does not respond to CTRL-C", NULL);
        return RETURN_ERROR;
    }
    rc = start_node(name, args);
    if (rc != RETURN_OK) log_line("new node cannot be started: ", (const char *)args[ARG_PROGRAM]);
    else log_line("new node started: ", (const char *)args[ARG_PROGRAM]);
    if (confirm == 0UL || dir == NULL) {
        if (rc == RETURN_OK && dir != NULL && chat_was_running)
            (void)restart_chat(dir);
        return rc;
    }
    /* The new node confirms by deleting the pending record once online. */
    for (waited = 0UL; rc == RETURN_OK && waited < confirm; waited++) {
        if (!pending_exists(dir)) {
            log_line("Update confirmed", NULL);
            if (chat_was_running) (void)restart_chat(dir);
            return RETURN_OK;
        }
        if (!oc_launch_is_running(name)) break;
        Delay(50L);
    }
    if (!pending_exists(dir)) {
        if (chat_was_running) (void)restart_chat(dir);
        return RETURN_OK;
    }
    log_line("new node not online; rolling the update back", NULL);
    (void)oc_launch_stop(name, 30UL * 50UL);
    {
        oc_update_ops ops;
        char detail[160];
        unsigned int restored;
        oc_update_amiga_ops(&ops);
        if (oc_update_rollback_pending(&ops, dir, &restored, detail, sizeof(detail)) != OC_UPDATE_OK) {
            log_line("ROLLBACK FEHLGESCHLAGEN: ", detail);
            return RETURN_FAIL;
        }
        log_line("Rollback: ", detail);
    }
    rc = start_node(name, args);
    log_line(rc == RETURN_OK ? "old node started again" : "old node cannot be started", NULL);
    return rc == RETURN_OK ? RETURN_WARN : rc;
}

/* --- online update watchdog (0.9.38) --------------------------------------- */

#define UPDATE_LOG_PATH "T:AmiCrabUpdate.log"
#define UPDATE_RESTART_PORT "AmiCrab.update.restart"
#define UPDATE_RESULT_NAME "AmiCrabUpdate.result"

static void update_log(const char *first, const char *second)
{
    BPTR file;
    file = Open((CONST_STRPTR)UPDATE_LOG_PATH, MODE_READWRITE);
    if (file == (BPTR)0) return;
    (void)Seek(file, 0L, OFFSET_END);
    FPuts(file, (CONST_STRPTR)"UPDATEWATCH ");
    FPuts(file, (CONST_STRPTR)first);
    if (second != NULL) FPuts(file, (CONST_STRPTR)second);
    FPuts(file, (CONST_STRPTR)"\n");
    Close(file);
}

static int restart_port_present(void)
{
    struct MsgPort *port;
    Forbid();
    port = FindPort((CONST_STRPTR)UPDATE_RESTART_PORT);
    Permit();
    return port != NULL;
}

/* 1: the record exists; *complete: it ends with the "S" line. */
static int online_record(const char *dir, int *complete)
{
    char path[OC_UPDATE_PATH_MAX];
    char text[OC_UPDATE_PENDING_MAX + 1U];
    BPTR file;
    LONG got;
    *complete = 0;
    if (!oc_update_join(path, sizeof(path), dir, OC_UPDATE_ONLINE_PENDING_NAME, NULL)) return 0;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (file == (BPTR)0) return 0;
    got = Read(file, text, (LONG)sizeof(text) - 1L);
    Close(file);
    if (got < 0L) got = 0L;
    text[got] = '\0';
    *complete = got >= 2L && text[got - 1L] == '\n' && text[got - 2L] == 'S' && (got == 2L || text[got - 3L] == '\n');
    return 1;
}

/* 1 when written completely. */
static int write_result(const char *dir, const char *text)
{
    char path[OC_UPDATE_PATH_MAX];
    BPTR file;
    int ok;
    if (!oc_update_join(path, sizeof(path), dir, UPDATE_RESULT_NAME, NULL)) return 0;
    file = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (file == (BPTR)0) return 0;
    /* FPuts: 0 on success (buffered; Close flushes). */
    ok = FPuts(file, (CONST_STRPTR)text) == 0 && FPuts(file, (CONST_STRPTR)"\n") == 0;
    if (!Close(file)) ok = 0;
    return ok;
}

static oc_launch_result start_chat(const char *program, const char *arguments, oc_launch_child *child)
{
    oc_launch_spec spec;
    if (child != NULL) {
        child->process = NULL;
        child->seglist = 0UL;
    }
    /* Also one started from a Shell: never a second AmiCrab (B-W2). */
    if (chat_running()) return OC_LAUNCH_ALREADY_RUNNING;
    spec.program = program;
    spec.arguments = arguments != NULL ? arguments : "";
    spec.process_name = CHAT_NAME;
    spec.stack_size = OC_LAUNCH_DEFAULT_STACK;
    return oc_launch_detached_child(&spec, child);
}

/*
 * review4 #8: the AmiCrab this watchdog launched, the only one it may send
 * CTRL-C. A task found by its name (or a Shell's command name) may be one
 * the user started, so it is never signalled. The launched one is known by
 * its process and the seglist DOS runs in it (cli_Module of its CLI, or
 * pr_SegList entry 3 where the seg array has one: AmigaOS 3.2 reports a
 * count of 2; with the name AmiCrab, oc_update_watch_is_own); both are
 * checked under Forbid at every look, and the first look that does not
 * find them ends the trust for good: a process that ended may have its
 * memory reused, so it is never "found again".
 */
static oc_launch_child own_child;
static int own_lost;

static int own_present_forbidden(void)
{
    struct List *lists[2];
    struct Node *node;
    unsigned int i;
    if (own_lost || own_child.process == NULL) return 0;
    lists[0] = &SysBase->TaskReady;
    lists[1] = &SysBase->TaskWait;
    for (i = 0U; i < 2U; i++) {
        for (node = lists[i]->lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
            struct Process *process;
            oc_update_watch_identity identity;
            if ((void *)node != own_child.process) continue;
            memset(&identity, 0, sizeof(identity));
            identity.same_process = 1;
            identity.recorded = own_child.seglist;
            identity.is_process = node->ln_Type == NT_PROCESS;
            identity.name_matches = node->ln_Name != NULL &&
                strcmp((const char *)node->ln_Name, CHAT_NAME) == 0;
            if (!identity.is_process || !identity.name_matches) return 0;
            process = (struct Process *)node;
            identity.has_cli = process->pr_CLI != (BPTR)0;
            if (identity.has_cli) {
                struct CommandLineInterface *cli;
                cli = (struct CommandLineInterface *)BADDR(process->pr_CLI);
                identity.cli_module = (unsigned long)cli->cli_Module;
            }
            identity.has_segarray = process->pr_SegList != (BPTR)0;
            if (identity.has_segarray) {
                BPTR *segments = (BPTR *)BADDR(process->pr_SegList);
                identity.seg_count = (unsigned long)segments[0];
                /* Entry 3 only where the array says it has one. */
                if (identity.seg_count >= 3UL) identity.seg_entry3 = (unsigned long)segments[3];
            }
            return oc_update_watch_is_own(&identity);
        }
    }
    return 0;
}

static int own_running(void)
{
    int found;
    Forbid();
    found = own_present_forbidden();
    Permit();
    if (!found) own_lost = 1;
    return found;
}

/* CTRL-C to the launched AmiCrab only (checked and sent under Forbid),
 * then up to ticks for it to end: oc_update_watch_stop. */
static int stop_own(unsigned long ticks)
{
    unsigned long waited;
    int found;
    Forbid();
    found = own_present_forbidden();
    if (found) Signal((struct Task *)own_child.process, SIGBREAKF_CTRL_C);
    Permit();
    if (!found) {
        own_lost = 1;
        return OC_UPDATE_WATCH_STOP_NOT_SENT;
    }
    for (waited = 0UL; waited < ticks; waited += 10UL) {
        Delay(10L);
        if (!own_running()) return OC_UPDATE_WATCH_STOP_STOPPED;
    }
    return OC_UPDATE_WATCH_STOP_TIMEOUT;
}

/* AmiCrabUpdate.result for the watch's outcome (review3 #5); 1 when a
 * note was due (written or not: a failed write is logged). */
static int write_note(const char *dir, const oc_update_watch *watch, unsigned long confirm)
{
    char note[OC_UPDATE_WATCH_NOTE_MAX + 1U];
    if (oc_update_watch_note(watch, confirm, note, sizeof(note)) == 0U) return 0;
    if (!write_result(dir, note)) update_log("AmiCrabUpdate.result cannot be written: ", note);
    else update_log("result: ", note);
    return 1;
}

static int update_rollback(const char *dir)
{
    oc_update_ops ops;
    char detail[160];
    unsigned int restored;
    oc_update_amiga_ops(&ops);
    if (oc_update_rollback_named(&ops, dir, OC_UPDATE_ONLINE_PENDING_NAME, OC_UPDATE_SCOPE_ONLINE, &restored,
            detail, sizeof(detail)) != OC_UPDATE_OK) {
        update_log("ROLLBACK FAILED: ", detail);
        return 0;
    }
    update_log("rolled back: ", detail);
    return 1;
}

static int update_watch(LONG *args)
{
    const char *dir;
    const char *program;
    const char *arguments;
    unsigned long confirm;
    oc_update_watch watch;
    oc_update_watch_seen seen;
    oc_update_watch_do step;
    oc_launch_result launched;
    int complete;
    int present;
    int told_busy;
    int told_other;
    int noted;
    int result;
    oc_launch_child child;
    dir = args[ARG_UPDATEDIR] != 0L ? (const char *)args[ARG_UPDATEDIR] : NULL;
    program = args[ARG_PROGRAM] != 0L ? (const char *)args[ARG_PROGRAM] : NULL;
    arguments = args[ARG_ARGS] != 0L ? (const char *)args[ARG_ARGS] : "";
    /* review4 #8: clamped, so confirm * 5 cannot overflow and the note
     * names the window that was used. */
    confirm = oc_update_watch_confirm_seconds(args[ARG_CONFIRM] != 0L,
        args[ARG_CONFIRM] != 0L ? (long)*(LONG *)args[ARG_CONFIRM] : 0L);
    if (dir == NULL || program == NULL) {
        say("usage: OpenClawStart UPDATEWATCH [CONFIRM=s] UPDATEDIR=drawer PROGRAM ARGS...", NULL);
        return RETURN_FAIL;
    }
    update_log("started for ", dir);
    /*
     * 1.0.20 (B-W2): one loop, decided by oc_update_watch_next. The
     * swapping AmiCrab gets 60 s to end (its port goes a little before the
     * process, and there is none when it could not create it); an AmiCrab
     * that runs after that, also one started from a Shell, is never
     * doubled: its own start confirms a good update, and when it ends
     * without that, the new one is started and watched here. Files are
     * only rolled back while no AmiCrab runs.
     */
    /* One step: Delay(10), i.e. five steps a second. */
    oc_update_watch_init(&watch, OC_UPDATE_WATCH_EXIT_SECONDS * 5UL, confirm * 5UL);
    told_busy = 0;
    told_other = 0;
    noted = 0;
    own_child.process = NULL;
    own_child.seglist = 0UL;
    own_lost = 0;
    for (;;) {
        present = online_record(dir, &complete);
        seen.restart_port = restart_port_present();
        seen.chat_running = chat_running();
        seen.own_running = watch.launched ? own_running() : 0;
        seen.record = !present ? OC_UPDATE_WATCH_RECORD_NONE
            : complete ? OC_UPDATE_WATCH_RECORD_COMPLETE : OC_UPDATE_WATCH_RECORD_INCOMPLETE;
        step = oc_update_watch_next(&watch, &seen);
        switch (step) {
        case OC_UPDATE_WATCH_DO_WAIT:
            if (!told_busy && !watch.launched && watch.waited > watch.exit_steps) {
                update_log("an AmiCrab still runs; waiting for its confirmation or its end", NULL);
                told_busy = 1;
            }
            if (!told_other && watch.cause != OC_UPDATE_WATCH_CAUSE_NONE && !seen.own_running) {
                update_log("an AmiCrab the watchdog did not start runs; waiting for it to end (it gets no CTRL-C)",
                    NULL);
                told_other = 1;
            }
            Delay(10L);
            continue;
        case OC_UPDATE_WATCH_DO_LAUNCH:
            Delay(25L);
            launched = start_chat(program, arguments, &child);
            if (launched == OC_LAUNCH_OK) {
                own_child = child;
                own_lost = 0;
            }
            result = launched == OC_LAUNCH_OK ? OC_UPDATE_WATCH_LAUNCH_OK
                : launched == OC_LAUNCH_ALREADY_RUNNING ? OC_UPDATE_WATCH_LAUNCH_ALREADY_RUNNING
                : OC_UPDATE_WATCH_LAUNCH_FAILED;
            if (result == OC_UPDATE_WATCH_LAUNCH_OK) update_log("new AmiCrab started: ", program);
            else if (result == OC_UPDATE_WATCH_LAUNCH_FAILED) update_log("new AmiCrab cannot be started: ", program);
            else update_log("an AmiCrab appeared; not starting a second one", NULL);
            oc_update_watch_report(&watch, step, result);
            continue;
        case OC_UPDATE_WATCH_DO_STOP:
            /* review4 #8: only the AmiCrab launched here, never one found
             * by its name; the note says CTRL-C only when it went out. */
            update_log("the new AmiCrab did not confirm; sending it CTRL-C", NULL);
            result = stop_own(30UL * 50UL);
            if (result == OC_UPDATE_WATCH_STOP_TIMEOUT) update_log("it did not stop within 30 s", NULL);
            else if (result == OC_UPDATE_WATCH_STOP_NOT_SENT)
                update_log("the new AmiCrab has ended or is not certainly the one started; no CTRL-C sent", NULL);
            oc_update_watch_report(&watch, step, result);
            continue;
        case OC_UPDATE_WATCH_DO_ROLLBACK:
            update_log(watch.cause == OC_UPDATE_WATCH_CAUSE_NOT_STARTED ? "new AmiCrab could not be started; rolling back"
                : watch.cause == OC_UPDATE_WATCH_CAUSE_ENDED ? "new AmiCrab ended without confirming; rolling back"
                : "new AmiCrab did not confirm in time; rolling back", NULL);
            result = update_rollback(dir);
            oc_update_watch_report(&watch, step, result);
            /* Before the previous AmiCrab starts: it reads the note at
             * its start. */
            noted = write_note(dir, &watch, confirm);
            continue;
        case OC_UPDATE_WATCH_DO_START_PLAIN:
            if (watch.outcome == OC_UPDATE_WATCH_NOTHING)
                update_log("no complete update record; nothing to watch", NULL);
            launched = start_chat(program, arguments, NULL);
            update_log(launched == OC_LAUNCH_OK ? "AmiCrab started" : "AmiCrab cannot be started", NULL);
            oc_update_watch_report(&watch, step, launched == OC_LAUNCH_OK);
            /* "Already running" here is one that appeared meanwhile: fine. */
            if (launched != OC_LAUNCH_OK && launched != OC_LAUNCH_ALREADY_RUNNING) return RETURN_ERROR;
            continue;
        default:
            break;
        }
        break;
    }
    /* review3 #5: one note for every outcome that is not a confirmed
     * update: undone, undoing failed, or nothing undone (also when the
     * watchdog gave up before it launched anything). */
    if (!noted) (void)write_note(dir, &watch, confirm);
    switch (watch.outcome) {
    case OC_UPDATE_WATCH_CONFIRMED:
        /* review4 #8: neutral: the record went, which a confirming start
         * does, but also a start of the previous version or the user. */
        update_log("update record gone (confirmed, or decided by an AmiCrab start)", NULL);
        return RETURN_OK;
    case OC_UPDATE_WATCH_NOTHING:
        return RETURN_OK;
    case OC_UPDATE_WATCH_ROLLED_BACK:
        update_log("previous version installed again", NULL);
        return RETURN_WARN;
    case OC_UPDATE_WATCH_ROLLBACK_FAILED:
        return RETURN_FAIL;
    default:
        /* STUCK: never swap files under a running AmiCrab. The record stays
         * complete; the next start of the new AmiCrab confirms it, a start
         * of the previous one rolls it back. */
        update_log(watch.cause == OC_UPDATE_WATCH_CAUSE_OTHER_RUNS
                ? "an AmiCrab the watchdog did not start runs on unconfirmed; no CTRL-C, nothing launched, nothing undone"
            : watch.cause == OC_UPDATE_WATCH_CAUSE_OLD_STAYS
                ? "the restart port of the AmiCrab that installed the update stays; nothing launched, nothing undone"
            : watch.stop_ignored && !watch.other_stayed
                ? "the new AmiCrab did not confirm and does not stop; the update is not undone"
                : "another AmiCrab runs (no CTRL-C to it); nothing swapped under it, the update is not undone", NULL);
        return RETURN_ERROR;
    }
}

/* --- SETUP (0.9.22) ---------------------------------------------------- */

static int path_exists(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, SHARED_LOCK);
    if (lock == (BPTR)0) return 0;
    UnLock(lock);
    return 1;
}

/* Writes one generated script; a protected old copy is unprotected first. */
static int write_script(const char *drawer, oc_install_script script, char *text)
{
    char path[OC_INSTALL_DRAWER_MAX + 64U];
    size_t length;
    BPTR file;
    LONG written;
    length = oc_install_script_text(script, drawer, OC_APP_VERSION, text, OC_INSTALL_SCRIPT_MAX);
    if (length == 0U || !oc_install_join(path, sizeof(path), drawer, oc_install_script_name(script)))
        return 0;
    if (path_exists(path)) (void)SetProtection((CONST_STRPTR)path, 0L);
    file = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (file == (BPTR)0) {
        PrintFault(IoErr(), (CONST_STRPTR)path);
        return 0;
    }
    written = Write(file, text, (LONG)length);
    if (!Close(file) || written != (LONG)length) {
        say("OpenClawStart: cannot write ", path);
        return 0;
    }
    /* rwed plus the script bit: Execute-able and runnable by name. */
    return SetProtection((CONST_STRPTR)path, FIBF_SCRIPT) ? 1 : 0;
}

/* Programs rwed, data rwd and not executable (bits arrive wrong after SMB). */
static void protect_payload(const char *drawer)
{
    char path[OC_INSTALL_DRAWER_MAX + 64U];
    unsigned int i;
    for (i = 0U; oc_install_programs[i] != NULL; i++)
        if (oc_install_join(path, sizeof(path), drawer, oc_install_programs[i]) && path_exists(path))
            (void)SetProtection((CONST_STRPTR)path, 0L);
    for (i = 0U; oc_install_data[i] != NULL; i++)
        if (oc_install_join(path, sizeof(path), drawer, oc_install_data[i]) && path_exists(path))
            (void)SetProtection((CONST_STRPTR)path, FIBF_EXECUTE);
}

/* Opened only by SETUP for the drawer icon; never by the node's paths. */
struct Library *IconBase = NULL;
struct Library *WorkbenchBase = NULL;

/* Tells a running Workbench that the drawer's icon is new, so an open
 * window of the parent drawer shows it at once. */
static void announce_icon(const char *drawer)
{
    BPTR lock;
    BPTR parent;
    WorkbenchBase = OpenLibrary("workbench.library", 39UL);
    if (WorkbenchBase == NULL) return;
    lock = Lock((CONST_STRPTR)drawer, SHARED_LOCK);
    parent = lock != (BPTR)0 ? ParentDir(lock) : (BPTR)0;
    if (lock != (BPTR)0) UnLock(lock);
    if (parent != (BPTR)0) {
        UpdateWorkbench(FilePart((CONST_STRPTR)drawer), parent, UPDATEWB_ObjectAdded);
        UnLock(parent);
    }
    CloseLibrary(WorkbenchBase);
    WorkbenchBase = NULL;
}

/*
 * 0.9.25: the drawer AmiCrab lives in gets a real drawer icon when it has
 * none (Workbench shows a drawer without one only with "Show all files").
 * It is the system's default drawer icon (ENV:Sys/def_drawer.info when
 * present), placed by Workbench. An existing <drawer>.info - the user's own
 * or one from an earlier install - is never touched. A volume root has its
 * Disk.info instead. A missing icon never fails the installation.
 */
static void ensure_drawer_icon(const char *drawer)
{
    char icon[OC_INSTALL_DRAWER_MAX + 8U];
    struct DiskObject *object;
    LONG saved_x;
    LONG saved_y;
    int ok;
    if (!oc_install_drawer_icon_path(icon, sizeof(icon), drawer)) return;
    if (path_exists(icon)) {
        say("AmiCrab: drawer icon kept: ", icon);
        return;
    }
    ok = 0;
    IconBase = OpenLibrary("icon.library", 36UL);
    if (IconBase != NULL) {
        object = GetDefDiskObject(WBDRAWER);
        if (object != NULL) {
            saved_x = object->do_CurrentX;
            saved_y = object->do_CurrentY;
            object->do_CurrentX = (LONG)NO_ICON_POSITION;
            object->do_CurrentY = (LONG)NO_ICON_POSITION;
            ok = PutDiskObject((CONST_STRPTR)drawer, object) ? 1 : 0;
            object->do_CurrentX = saved_x;
            object->do_CurrentY = saved_y;
            FreeDiskObject(object);
        }
        CloseLibrary(IconBase);
        IconBase = NULL;
    }
    if (!ok) {
        say("OpenClawStart: could not create the drawer icon ", icon);
        return;
    }
    (void)SetProtection((CONST_STRPTR)icon, FIBF_EXECUTE);
    announce_icon(drawer);
    say("AmiCrab: drawer icon created: ", icon);
}

/* ASCII case-insensitive equality for the EXEC= keyword value. */
static int same_word(const char *a, const char *b)
{
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char x;
        char y;
        x = *a >= 'a' && *a <= 'z' ? (char)(*a - 'a' + 'A') : *a;
        y = *b >= 'a' && *b <= 'z' ? (char)(*b - 'a' + 'A') : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

typedef struct exec_edit {
    int trusted;
    int created;
} exec_edit;

static int edit_exec(void *user, const char *old_text, size_t old_length, int existed, char *out,
    size_t capacity, size_t *out_length)
{
    exec_edit *edit = (exec_edit *)user;
    size_t length;
    edit->created = !existed;
    length = oc_install_set_exec(old_text, old_length, edit->trusted, out, capacity);
    if (length == 0U) return 0;
    *out_length = length;
    return 1;
}

/*
 * OpenClawNode.prefs with the chosen EXEC= line, everything else kept.
 * review4 #10 (round 2): read, recovery and rewrite under the prefs lock
 * the chat and the node take too (oc_update_edit_file), so a Settings
 * save in between is never overwritten with what SETUP read before it;
 * busy, a failed recovery or an unreadable file change nothing and are
 * reported. SETUP's own temporary; the user's protection is honoured.
 */
static int apply_exec(const char *drawer, int trusted)
{
    char path[OC_INSTALL_DRAWER_MAX + 64U];
    char temporary[OC_INSTALL_DRAWER_MAX + 64U];
    char backup[OC_INSTALL_DRAWER_MAX + 64U];
    char *old_text;
    char *new_text;
    oc_update_ops ops;
    oc_update_bits_ops bits;
    oc_update_lock_ops lock;
    oc_update_edit_result result;
    exec_edit edit;
    if (!oc_install_join(path, sizeof(path), drawer, "OpenClawNode.prefs") ||
        !oc_install_join(temporary, sizeof(temporary), drawer, "OpenClawNode.prefs" OC_UPDATE_TEMP_SUFFIX_SETUP) ||
        !oc_install_join(backup, sizeof(backup), drawer, "OpenClawNode.prefs" OC_UPDATE_BACKUP_SUFFIX))
        return 0;
    oc_update_amiga_ops(&ops);
    oc_update_amiga_bits_ops(&bits);
    oc_update_amiga_prefs_lock(&lock);
    old_text = (char *)AllocVec(OC_INSTALL_PREFS_MAX + 2U, MEMF_ANY);
    new_text = (char *)AllocVec(OC_INSTALL_PREFS_MAX, MEMF_ANY);
    result = OC_UPDATE_EDIT_WRITE_FAILED;
    edit.trusted = trusted;
    edit.created = 0;
    if (old_text != NULL && new_text != NULL)
        result = oc_update_edit_file(&ops, &bits, &lock, path, temporary, backup, old_text,
            OC_INSTALL_PREFS_MAX + 2U, new_text, OC_INSTALL_PREFS_MAX, edit_exec, &edit, NULL);
    if (old_text != NULL) FreeVec(old_text);
    if (new_text != NULL) FreeVec(new_text);
    /* A new file gets the package's data bits (rwd). */
    if (result == OC_UPDATE_EDIT_OK && edit.created) (void)SetProtection((CONST_STRPTR)path, FIBF_EXECUTE);
    switch (result) {
    case OC_UPDATE_EDIT_OK:
        return 1;
    case OC_UPDATE_EDIT_PROTECTED:
        say("OpenClawStart: protected, trust mode not changed (Protect it +wd first): ", path);
        break;
    case OC_UPDATE_EDIT_BUSY:
        say("OpenClawStart: busy (AmiCrab is saving its settings), trust mode not changed; run SETUP again: ", path);
        break;
    case OC_UPDATE_EDIT_RECOVER_FAILED:
        say("OpenClawStart: OpenClawNode.prefs.bak cannot be put back, trust mode not changed: ", path);
        break;
    case OC_UPDATE_EDIT_READ_FAILED:
        say("OpenClawStart: cannot read, trust mode not changed: ", path);
        break;
    case OC_UPDATE_EDIT_UNCERTAIN:
        say("OpenClawStart: OpenClawNode.prefs or its .bak cannot be checked (in use?), trust mode not changed: ",
            path);
        break;
    default:
        say("OpenClawStart: cannot set the trust mode in ", path);
        break;
    }
    return 0;
}

static int setup_drawer(const char *requested, const char *exec)
{
    struct FileInfoBlock *fib;
    char drawer[OC_INSTALL_DRAWER_MAX + 64U];
    char *text;
    BPTR lock;
    int is_drawer;
    int ok;
    unsigned int i;
    lock = requested != NULL ? Lock((CONST_STRPTR)requested, SHARED_LOCK) : DupLock(GetProgramDir());
    if (lock == (BPTR)0) {
        PrintFault(IoErr(), (CONST_STRPTR)(requested != NULL ? requested : "PROGDIR:"));
        return RETURN_ERROR;
    }
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    is_drawer = fib != NULL && Examine(lock, fib) && fib->fib_DirEntryType > 0L;
    if (fib != NULL) FreeDosObject(DOS_FIB, fib);
    /* The volume's own name ("Work:My Tools/AmiCrab"): independent of the
     * assign or device name the installer was given. */
    ok = is_drawer && NameFromLock(lock, (STRPTR)drawer, (LONG)sizeof(drawer));
    UnLock(lock);
    if (!ok) {
        say("OpenClawStart: not a drawer: ", requested != NULL ? requested : "PROGDIR:");
        return RETURN_ERROR;
    }
    if (exec != NULL && !same_word(exec, "SAFE") && !same_word(exec, "TRUSTED")) {
        say("OpenClawStart: EXEC must be SAFE or TRUSTED", NULL);
        return RETURN_ERROR;
    }
    if (!oc_install_drawer_ok(drawer)) {
        say("OpenClawStart: drawer name not usable (max. 160 characters, none of \" # ? * ( ) | ~ [ ] % ' ` $): ",
            drawer);
        return RETURN_ERROR;
    }
    text = (char *)AllocVec(OC_INSTALL_SCRIPT_MAX, MEMF_ANY);
    if (text == NULL) {
        say("OpenClawStart: out of memory", NULL);
        return RETURN_FAIL;
    }
    ok = 1;
    for (i = 0U; ok && i < (unsigned int)OC_INSTALL_SCRIPT_COUNT; i++)
        ok = write_script(drawer, (oc_install_script)i, text);
    FreeVec(text);
    if (ok && exec != NULL)
        ok = apply_exec(drawer, same_word(exec, "TRUSTED"));
    if (!ok) return RETURN_ERROR;
    protect_payload(drawer);
    ensure_drawer_icon(drawer);
    say("AmiCrab: drawer set up: ", drawer);
    for (i = 0U; i < (unsigned int)OC_INSTALL_SCRIPT_COUNT; i++) {
        char path[OC_INSTALL_DRAWER_MAX + 64U];
        static const char *const labels[OC_INSTALL_SCRIPT_COUNT] = {
            "Start the node: Execute \"", "Stop the node:  Execute \"", "Uninstall:      Execute \""
        };
        if (oc_install_join(path, sizeof(path), drawer, oc_install_script_name((oc_install_script)i))) {
            PutStr((CONST_STRPTR)labels[i]);
            PutStr((CONST_STRPTR)path);
            PutStr((CONST_STRPTR)"\"\n");
        }
    }
    return RETURN_OK;
}

int main(void)
{
    LONG args[ARG_COUNT];
    struct RDArgs *rdargs;
    const char *name;
    int rc;
    int i;
    for (i = 0; i < ARG_COUNT; i++) args[i] = 0L;
    rdargs = ReadArgs((CONST_STRPTR)START_TEMPLATE, args, NULL);
    if (rdargs == NULL) {
        PrintFault(IoErr(), (CONST_STRPTR)"OpenClawStart");
        return RETURN_FAIL;
    }
    name = args[ARG_NAME] != 0L ? (const char *)args[ARG_NAME] : DEFAULT_NAME;
    if ((args[ARG_START] != 0L) + (args[ARG_STOP] != 0L) + (args[ARG_STATUS] != 0L) +
        (args[ARG_RESTART] != 0L) + (args[ARG_SETUP] != 0L) + (args[ARG_UPDATEWATCH] != 0L) +
        (args[ARG_UPDATEROLLBACK] != 0L) != 1) {
        say("usage: OpenClawStart START PROGRAM ARGS... | STOP | STATUS | RESTART PROGRAM ARGS... | SETUP [DRAWER=drawer] [EXEC=SAFE|TRUSTED] | UPDATEWATCH UPDATEDIR=drawer PROGRAM ARGS... | UPDATEROLLBACK UPDATEDIR=drawer", NULL);
        rc = RETURN_FAIL;
    } else if (args[ARG_UPDATEWATCH] != 0L) {
        rc = update_watch(args);
    } else if (args[ARG_UPDATEROLLBACK] != 0L) {
        if (args[ARG_UPDATEDIR] == 0L) {
            say("usage: OpenClawStart UPDATEROLLBACK UPDATEDIR=drawer", NULL);
            rc = RETURN_FAIL;
        } else {
            rc = update_rollback((const char *)args[ARG_UPDATEDIR]) ? RETURN_OK : RETURN_ERROR;
            say(rc == RETURN_OK ? "AmiCrab: online update undone (or none recorded)" :
                "AmiCrab: undoing the online update FAILED; see T:AmiCrabUpdate.log", NULL);
        }
    } else if (args[ARG_SETUP] != 0L) {
        rc = setup_drawer(args[ARG_DRAWER] != 0L ? (const char *)args[ARG_DRAWER] : NULL,
            args[ARG_EXEC] != 0L ? (const char *)args[ARG_EXEC] : NULL);
    } else if (args[ARG_RESTART] != 0L) {
        rc = restart_node(name, args);
    } else if (args[ARG_START] != 0L) {
        rc = start_node(name, args);
    } else if (args[ARG_STOP] != 0L) {
        rc = stop_node(name, args);
    } else if (oc_launch_is_running(name)) {
        say("OpenClaw: running: ", name);
        rc = RETURN_OK;
    } else {
        say("OpenClaw: not running: ", name);
        rc = RETURN_WARN;
    }
    FreeArgs(rdargs);
    return rc;
}
