#include <dos/dos.h>
#include <dos/rdargs.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include <string.h>

#include <dos/datetime.h>
#include <exec/memory.h>
#include <proto/icon.h>
#include <proto/wb.h>
#include <workbench/workbench.h>

#include "openclaw/oc_install.h"
#include "openclaw/oc_launch_amiga.h"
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
 */

const char openclaw_start_version_tag[] = "\0$VER: OpenClawStart " OC_APP_VERSION " (" OC_APP_DATE ")";

#define START_TEMPLATE "START/S,STOP/S,STATUS/S,RESTART/S,SETUP/S,DRAWER/K,EXEC/K,NAME/K,STACK/K/N,TIMEOUT/K/N,DELAY/K/N,CONFIRM/K/N,UPDATEDIR/K,PROGRAM,ARGS/F"
#define DEFAULT_NAME "OpenClaw Node"
/* The chat program (0.9.22: AmiCrab). Workbench, WBDock and the Shell all
 * name its process after the program. */
#define CHAT_NAME "AmiCrab"
#define CHAT_PROGRAM "AmiCrab"
#define LOG_PATH "T:OpenClawNode.log"

enum { ARG_START, ARG_STOP, ARG_STATUS, ARG_RESTART, ARG_SETUP, ARG_DRAWER, ARG_EXEC, ARG_NAME, ARG_STACK, ARG_TIMEOUT, ARG_DELAY,
    ARG_CONFIRM, ARG_UPDATEDIR, ARG_PROGRAM, ARG_ARGS, ARG_COUNT };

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

static int chat_running(void)
{
    return oc_launch_is_running(CHAT_NAME);
}

static int restart_chat(const char *dir)
{
    char program[OC_UPDATE_PATH_MAX];
    oc_launch_spec spec;
    oc_launch_result result;
    const char *running;
    running = oc_launch_is_running(CHAT_NAME) ? CHAT_NAME : NULL;
    if (running == NULL) {
        log_line("Chat closed in the meantime; no restart", NULL);
        return RETURN_OK;
    }
    result = oc_launch_stop(running, 30UL * 50UL);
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

/* OpenClawNode.prefs with the chosen EXEC= line, everything else kept. */
static int apply_exec(const char *drawer, int trusted)
{
    char path[OC_INSTALL_DRAWER_MAX + 64U];
    char temporary[OC_INSTALL_DRAWER_MAX + 64U];
    char *old_text;
    char *new_text;
    LONG old_length;
    size_t new_length;
    BPTR file;
    int ok;
    if (!oc_install_join(path, sizeof(path), drawer, "OpenClawNode.prefs") ||
        !oc_install_join(temporary, sizeof(temporary), drawer, "OpenClawNode.prefs.tmp"))
        return 0;
    old_text = (char *)AllocVec(OC_INSTALL_PREFS_MAX + 1U, MEMF_ANY);
    new_text = (char *)AllocVec(OC_INSTALL_PREFS_MAX, MEMF_ANY);
    ok = 0;
    old_length = 0L;
    if (old_text != NULL && new_text != NULL) {
        ok = 1;
        file = Open((CONST_STRPTR)path, MODE_OLDFILE);
        if (file != (BPTR)0) {
            old_length = Read(file, old_text, (LONG)OC_INSTALL_PREFS_MAX + 1L);
            Close(file);
            if (old_length < 0L || old_length > (LONG)OC_INSTALL_PREFS_MAX) ok = 0;
        }
    }
    if (ok) {
        new_length = oc_install_set_exec(old_text, (size_t)old_length, trusted,
            new_text, OC_INSTALL_PREFS_MAX);
        ok = new_length != 0U;
        if (ok && (new_length != (size_t)old_length || memcmp(new_text, old_text, new_length) != 0)) {
            file = Open((CONST_STRPTR)temporary, MODE_NEWFILE);
            ok = file != (BPTR)0;
            if (ok) {
                ok = Write(file, new_text, (LONG)new_length) == (LONG)new_length;
                if (!Close(file)) ok = 0;
            }
            if (ok) {
                (void)SetProtection((CONST_STRPTR)path, 0L);
                (void)DeleteFile((CONST_STRPTR)path);
                ok = Rename((CONST_STRPTR)temporary, (CONST_STRPTR)path) ? 1 : 0;
            }
            if (!ok) (void)DeleteFile((CONST_STRPTR)temporary);
        }
        if (ok) (void)SetProtection((CONST_STRPTR)path, FIBF_EXECUTE);
    }
    if (old_text != NULL) FreeVec(old_text);
    if (new_text != NULL) FreeVec(new_text);
    if (!ok) say("OpenClawStart: cannot set the trust mode in ", path);
    return ok;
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
        say("OpenClawStart: drawer name not usable (max. 160 characters, no \" or *): ", drawer);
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
        (args[ARG_RESTART] != 0L) + (args[ARG_SETUP] != 0L) != 1) {
        say("usage: OpenClawStart START PROGRAM ARGS... | STOP | STATUS | RESTART PROGRAM ARGS... | SETUP [DRAWER=drawer] [EXEC=SAFE|TRUSTED]", NULL);
        rc = RETURN_FAIL;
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
