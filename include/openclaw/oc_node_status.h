#ifndef OPENCLAW_OC_NODE_STATUS_H
#define OPENCLAW_OC_NODE_STATUS_H

#include <stddef.h>

/*
 * Local status of the background node, as the chat window shows it in its
 * LED before "Senden", and the window's start/stop control of that node.
 *
 * Source of truth: the running OpenClawNode publishes a small public Exec
 * structure (see oc_node_status_amiga.h) that lives exactly as long as the
 * node process and is updated by the node itself: STARTING after setup,
 * CONNECTING before each login, ONLINE only after the Gateway accepted the
 * node's hello (authenticated session), OFFLINE after a session ended. The
 * window never infers ONLINE from a process name, its own chat connection,
 * or any Gateway query, and it never grants anything to the node.
 *
 * This file is portable; the host tests drive the controller with
 * synthetic snapshots.
 */

#define OC_NODE_STATUS_HOST_CAPACITY 128U
#define OC_NODE_STATUS_VERSION_CAPACITY 16U

typedef enum oc_node_state {
    OC_NODE_STATE_ABSENT = 0,      /* no node process */
    OC_NODE_STATE_STARTING = 1,    /* process set up, not yet connecting */
    OC_NODE_STATE_CONNECTING = 2,  /* login to the Gateway in progress */
    OC_NODE_STATE_ONLINE = 3,      /* hello-ok accepted: authenticated session */
    OC_NODE_STATE_OFFLINE = 4,     /* between sessions (backoff) */
    OC_NODE_STATE_STOPPING = 5,    /* CTRL-C received, closing */
    OC_NODE_STATE_UNKNOWN = 6      /* a node process without status (older node) */
} oc_node_state;

/* Why the last session ended (published with OFFLINE). */
typedef enum oc_node_end_reason {
    OC_NODE_END_NONE = 0,
    OC_NODE_END_CONNECT_FAILED = 1,
    OC_NODE_END_REJECTED = 2,
    OC_NODE_END_DISCONNECTED = 3,
    OC_NODE_END_CREDENTIALS = 4
} oc_node_end_reason;

typedef struct oc_node_status_snapshot {
    oc_node_state state;
    oc_node_end_reason last_end;
    /* Incremented on every published change. */
    unsigned long generation;
    /* Authenticated sessions since the node started. */
    unsigned long sessions;
    /* The endpoint this node uses (from OpenClawNode.prefs). */
    char host[OC_NODE_STATUS_HOST_CAPACITY];
    unsigned int port;
    int secure;
    char version[OC_NODE_STATUS_VERSION_CAPACITY];
} oc_node_status_snapshot;

typedef enum oc_node_led_color {
    OC_NODE_LED_RED = 0,
    OC_NODE_LED_GREEN = 1,
    OC_NODE_LED_YELLOW = 2
} oc_node_led_color;

/* Stable explanation codes; oc_node_explanation() gives the German text. */
typedef enum oc_node_reason {
    OC_NODE_REASON_ONLINE = 0,
    OC_NODE_REASON_ABSENT = 1,
    OC_NODE_REASON_OFFLINE = 2,
    OC_NODE_REASON_UNKNOWN = 3,
    OC_NODE_REASON_OTHER_GATEWAY = 4,
    OC_NODE_REASON_CONNECTING = 5,
    OC_NODE_REASON_STARTING = 6,
    OC_NODE_REASON_STOPPING = 7,
    OC_NODE_REASON_RESTARTING = 8,
    OC_NODE_REASON_START_FAILED = 9,
    OC_NODE_REASON_START_EXITED = 10,
    OC_NODE_REASON_STOP_TIMEOUT = 11,
    OC_NODE_REASON_STOPPED = 12,
    OC_NODE_REASON_PROGRAM_MISSING = 13,
    OC_NODE_REASON_REJECTED = 14,
    OC_NODE_REASON_BUSY = 15,
    OC_NODE_REASON_LAUNCH_FAILED = 16,
    OC_NODE_REASON_NO_IDENTITY = 17
} oc_node_reason;

typedef struct oc_node_view {
    oc_node_led_color color;
    int blink;
    oc_node_reason reason;
} oc_node_view;

/* The endpoint the window expects its node to serve (the active profile). */
typedef struct oc_node_expected {
    const char *host;
    unsigned int port;
    int secure;
} oc_node_expected;

typedef enum oc_node_phase {
    OC_NODE_PHASE_IDLE = 0,
    OC_NODE_PHASE_STOPPING = 1,          /* stop requested; wait for ABSENT */
    OC_NODE_PHASE_RESTART_STOPPING = 2,  /* stop requested; start when ABSENT */
    OC_NODE_PHASE_STARTING = 3           /* start requested; wait for ONLINE */
} oc_node_phase;

typedef enum oc_node_action {
    OC_NODE_ACTION_NONE = 0,
    OC_NODE_ACTION_START = 1,
    OC_NODE_ACTION_STOP = 2
} oc_node_action;

/* Seconds a transition may take before it is reported as failed. A first
 * TLS login on a 68030 alone can take half a minute. */
#define OC_NODE_STOP_LIMIT_S 30UL
#define OC_NODE_START_LIMIT_S 120UL
/* A started node must show up as a process within this time. */
#define OC_NODE_APPEAR_LIMIT_S 15UL

typedef struct oc_node_control {
    oc_node_phase phase;
    unsigned long phase_started;
    /* STARTING: the node process was seen, and it reached CONNECTING. */
    int seen_present;
    int seen_connecting;
    unsigned long start_generation;
    /* Outcome of the last transition, shown until the next state change. */
    int has_result;
    oc_node_reason result;
    /* The node state the result belongs to; a change clears the result. */
    int result_state_valid;
    int result_state;
    /* Proof counters. */
    unsigned long starts;
    unsigned long stops;
} oc_node_control;

void oc_node_snapshot_absent(oc_node_status_snapshot *snapshot);

/* 1 when the node serves the expected endpoint (host case-insensitive). */
int oc_node_endpoint_matches(const oc_node_status_snapshot *snapshot, const oc_node_expected *expected);

void oc_node_control_init(oc_node_control *control);

/* What the LED shows now. */
oc_node_view oc_node_view_for(
    const oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    const oc_node_expected *expected);

/*
 * A click on the LED. Green stops the node (no restart); red starts it when
 * absent, otherwise stops it and starts it again; a click during any
 * transition (yellow) does nothing. programs_ok = 0 refuses to act.
 * Returns the action the window must launch now.
 */
oc_node_action oc_node_control_click(
    oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    const oc_node_expected *expected,
    int programs_ok,
    unsigned long now);

/* The launch the click asked for could not be started. */
void oc_node_control_launch_failed(oc_node_control *control);

/*
 * (#113) The control's time base: whole seconds of a DateStamp (days since
 * 1978, minute of the day, 1/50 s tick). Counted in seconds directly, so
 * it does not jump like days * 4320000 + ... in 32 bits does (about every
 * 994 days, next on 2026-12-30 16:43:46); in 32 bits it lasts until 2114.
 */
unsigned long oc_node_clock_seconds(unsigned long days, unsigned long minute, unsigned long tick);

/*
 * Periodic check with a fresh snapshot: completes transitions, starts the
 * node once a restart's stop finished, and turns timeouts into results.
 * (#113) A `now` before the phase's start (the clock was set back) starts
 * the phase's time again from `now`, so its limit still ends in real time.
 */
oc_node_action oc_node_control_tick(
    oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    unsigned long now);

const char *oc_node_explanation(oc_node_reason reason);

/*
 * 0.9.13: 1 when the snapshot shows a running node (any state but ABSENT or
 * UNKNOWN) whose published version is 0.9.13 or newer, i.e. a node that
 * re-reads DEVICENAME= on CTRL-F and logs in again with it when idle. Older
 * nodes ignore CTRL-F and keep their name until they are restarted.
 */
int oc_node_follows_device_name(const oc_node_status_snapshot *snapshot);

/* "Node: <explanation>" plus " (host:port)" for endpoint-related reasons. */
void oc_node_status_text(
    char *output,
    size_t capacity,
    const oc_node_view *view,
    const oc_node_status_snapshot *snapshot);

#endif
