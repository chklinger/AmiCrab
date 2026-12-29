#ifndef OPENCLAW_OC_NODE_PLATFORM_AMIGA_H
#define OPENCLAW_OC_NODE_PLATFORM_AMIGA_H

#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_screen_grab_amiga.h"

/* The capture's bounds under their node names (oc_screen_grab_amiga.h). */
#define OC_SNAPSHOT_DEFAULT_MAX_WIDTH OC_SCREEN_GRAB_MAX_WIDTH
#define OC_SNAPSHOT_DEFAULT_MAX_HEIGHT OC_SCREEN_GRAB_MAX_HEIGHT
#define OC_SNAPSHOT_PNG_LIMIT OC_SCREEN_GRAB_PNG_LIMIT

/*
 * A system.run whose end was not confirmed (H1): everything the child may
 * still use - its start string, script, output and record in T: - stays
 * allocated and on disk, and the set's number is never reused. A later run
 * frees an entry only on evidence: the child was seen (or wrote its
 * record), can no longer be found, and its output is released. A child
 * never seen is never freed. Without a free entry the resources are just
 * left (still never freed or removed).
 *
 * The child is identified by its output handle together with the handle's
 * fh_Type/fh_Arg1 taken while the node still owned it, and - once adopted
 * (only while its output was held, M1) - its process and CLI number.
 *
 * Bounds (L2): per unconfirmed run one start string (64 bytes) and its
 * three T: files (the output grows as long as the child writes). Never
 * seen runs are tracked but never reaped; beyond OC_NODE_RUNS_LEFT_MAX
 * entries nothing is tracked any more, and each further unconfirmed run
 * leaks those resources until the node restarts (T: until reboot).
 */
#define OC_NODE_RUNS_LEFT_MAX 8U

typedef struct oc_node_run_left {
    int in_use;
    int seen;                   /* seen alive or its record written */
    unsigned long number;       /* T:OpenClaw-Run-<number>.* */
    void *process;              /* struct Process *, compared only; NULL if never seen */
    unsigned long cli_number;
    long output;                /* BPTR, compared only */
    void *output_type;          /* fh_Type of that handle, compared only */
    long output_arg1;           /* fh_Arg1 of that handle, compared only */
    char *start_command;        /* AllocVec'd; freed only on evidence */
} oc_node_run_left;

typedef struct oc_node_platform_amiga {
    oc_ni_platform callbacks;
    /* Absolute install drawer (app.update target); empty = no updates. */
    char install_dir[256];
    /* (#97) 1: the node's start arguments cannot be repeated verbatim for
     * the restart, so app.update with restart is refused before any file
     * changes (OC_UPDATE_PREPARE_FAILED: nothing installed was touched). */
    int restart_refused;
    /* Reported in device.info; the policy itself lives in the dispatcher. */
    int trusted;
    unsigned long run_counter;
    unsigned long snapshot_counter;
    /* Diagnostics: 1 reads native screens through ReadPixelLine8 too. */
    int snapshot_use_readpixel;
    /*
     * Optional, set by the session only around one request: called while a
     * system.run waits, at most every wait_ms. It should block about
     * wait_ms (serving pings meanwhile) and return nonzero when the run is
     * to be cancelled. NULL: the run just sleeps between checks.
     */
    int (*run_poll)(void *user, unsigned long wait_ms);
    void *run_poll_user;
    /* Runs whose end was not confirmed (diagnostics). */
    unsigned long runs_abandoned;
    /* Of those, freed later on evidence (diagnostics). */
    unsigned long runs_reaped;
    oc_node_run_left runs_left[OC_NODE_RUNS_LEFT_MAX];
} oc_node_platform_amiga;

/* How often a running system.run is checked, in milliseconds. */
#define OC_NODE_RUN_POLL_MS OC_NI_RUN_POLL_MS

/* One captured screen, PNG encoded (the shared capture's result). */
typedef oc_screen_grab oc_node_snapshot;

void oc_node_platform_amiga_init(oc_node_platform_amiga *platform);

/*
 * Captures the default public screen through oc_screen_grab_amiga and
 * returns its result (0 or an AmigaDOS error code: 103 no memory, 205 no
 * screen, 121 library missing).
 */
int oc_node_platform_amiga_snapshot(
    oc_node_platform_amiga *platform,
    unsigned long max_width,
    unsigned long max_height,
    oc_node_snapshot *snapshot);

void oc_node_snapshot_free(oc_node_snapshot *snapshot);

#endif
