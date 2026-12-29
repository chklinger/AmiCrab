#ifndef OPENCLAW_OC_LAUNCH_AMIGA_H
#define OPENCLAW_OC_LAUNCH_AMIGA_H

/*
 * Starts a CLI program as a process that owns nothing of the invoking Shell.
 *
 * Classic AmigaDOS `Run` starts a background *Shell* that inherits the
 * caller's pr_ConsoleTask ("*" and CONSOLE:), pr_WindowPtr (DOS requesters),
 * stack, path, and current directory; pre-V47 Shells also open CONSOLE: for
 * the background CLI themselves. `Run >NIL: <NIL:` replaces only the
 * program's two standard streams, so the program can still hold or block the
 * Shell window it was started from.
 *
 * oc_launch_detached() instead loads the executable and creates the process
 * directly with CreateNewProc(): NIL: input and output owned and closed by the
 * child, no console task, requesters suppressed (pr_WindowPtr = -1), its own
 * current/home directory locks on the program's drawer, an explicit stack,
 * and a CLI structure so ordinary C startup code takes the CLI path. The
 * seglist is released by DOS when the child exits. The launcher returns as
 * soon as the process exists; it never waits for the child.
 */

#define OC_LAUNCH_DEFAULT_STACK 65536UL
#define OC_LAUNCH_ARGUMENTS_MAX 1024U

typedef enum oc_launch_result {
    OC_LAUNCH_OK = 0,
    OC_LAUNCH_INVALID_ARGUMENT = 1,
    OC_LAUNCH_ALREADY_RUNNING = 2,
    OC_LAUNCH_PROGRAM_NOT_FOUND = 3,
    OC_LAUNCH_NO_RESOURCES = 4,
    OC_LAUNCH_SPAWN_FAILED = 5,
    OC_LAUNCH_NOT_RUNNING = 6,
    OC_LAUNCH_TIMEOUT = 7
} oc_launch_result;

typedef struct oc_launch_spec {
    /* Path of the executable; its drawer becomes CurrentDir and PROGDIR:. */
    const char *program;
    /* Command line without the program name and without a newline. */
    const char *arguments;
    /* Unique process name: single-instance check and STOP target. */
    const char *process_name;
    unsigned long stack_size;
} oc_launch_spec;

oc_launch_result oc_launch_detached(const oc_launch_spec *spec);

/*
 * The identity of a launched child (review4 #8): its process and the
 * seglist DOS runs in it (the CLI's cli_Module, and pr_SegList entry 3 where
 * the seg array has one; see oc_update_watch_is_own).
 * Both are freed and may be reused once the child exits, so a caller that
 * must not signal anybody else checks both, under Forbid, at every look
 * and stops trusting the identity the first time it is not found.
 */
typedef struct oc_launch_child {
    void *process;
    unsigned long seglist;
} oc_launch_child;

/* oc_launch_detached that also fills *child (zeroed when no child). */
oc_launch_result oc_launch_detached_child(const oc_launch_spec *spec, oc_launch_child *child);

/* Nonzero while a task with this exact name exists. */
int oc_launch_is_running(const char *process_name);

/*
 * Sends CTRL-C to the named process and waits up to timeout_ticks (1/50 s)
 * for it to disappear. Accepted edge: two different tasks sharing the name
 * would both be found in turn; the name is product-specific.
 */
oc_launch_result oc_launch_stop(const char *process_name, unsigned long timeout_ticks);

#endif
