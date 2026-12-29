#ifndef OPENCLAW_OC_WORKER_H
#define OPENCLAW_OC_WORKER_H

#include <stddef.h>

/*
 * Portable worker/controller protocol.
 *
 * A parent (controller) owns an oc_worker_job and drives it with three kinds
 * of worker events: exactly one STARTED, any number of PROGRESS, and exactly
 * one terminal event per run. The parent applies events through
 * oc_worker_job_apply, which rejects duplicates and out-of-order events, and
 * transitions the job to IDLE on the terminal event.
 *
 * Lifetime contract shared with the native layer: the job storage stays valid
 * from oc_worker_job_start until the worker sets `exited`. A job may be
 * reused only when it is IDLE and `exited` is set. Cancellation is a flag the
 * worker polls cooperatively; requesting it repeatedly is harmless.
 *
 * This file has no platform dependencies and no heap use so it builds and is
 * tested on the host.
 */

#define OC_WORKER_PATH_MAX 128U

/* Reserved terminal codes reported by the controller itself. */
#define OC_WORKER_CODE_SPAWN_FAILED (-1L)
#define OC_WORKER_CODE_WORKER_LOST (-2L)

typedef enum oc_worker_result {
    OC_WORKER_OK = 0,
    OC_WORKER_INVALID_ARGUMENT = 1,
    OC_WORKER_TRUNCATED = 2,
    OC_WORKER_BUSY = 3,
    OC_WORKER_NOT_EXITED = 4,
    OC_WORKER_NOT_RUNNING = 5,
    OC_WORKER_DUPLICATE = 6,
    OC_WORKER_OUT_OF_ORDER = 7,
    OC_WORKER_SPAWN_FAILED = 8
} oc_worker_result;

typedef enum oc_worker_state {
    OC_WORKER_IDLE = 0,
    OC_WORKER_STARTING = 1,
    OC_WORKER_RUNNING = 2,
    OC_WORKER_CANCELLING = 3
} oc_worker_state;

typedef enum oc_worker_event_kind {
    OC_WORKER_EVENT_STARTED = 0,
    OC_WORKER_EVENT_PROGRESS = 1,
    OC_WORKER_EVENT_TERMINAL = 2
} oc_worker_event_kind;

typedef enum oc_worker_outcome {
    OC_WORKER_OUTCOME_NONE = 0,
    OC_WORKER_OUTCOME_COMPLETED = 1,
    OC_WORKER_OUTCOME_FAILED = 2,
    OC_WORKER_OUTCOME_CANCELLED = 3
} oc_worker_outcome;

/*
 * Scheduling priority of a worker process relative to the task that starts
 * it. BELOW_CALLER (the default) runs the worker one step below the caller,
 * so the caller handles events first; the background node keeps that.
 * SAME_AS_CALLER is for interactive jobs a person waits for (the chat
 * window's list, history and send jobs): a CPU-bound program at the window's
 * own priority must not be able to starve them, while they still never run
 * above the window. Exec priorities are signed bytes (-128..127).
 */
typedef enum oc_worker_priority_policy {
    OC_WORKER_PRIORITY_BELOW_CALLER = 0,
    OC_WORKER_PRIORITY_SAME_AS_CALLER = 1
} oc_worker_priority_policy;

#define OC_WORKER_PRIORITY_MIN (-128L)
#define OC_WORKER_PRIORITY_MAX 127L

typedef struct oc_worker_request {
    unsigned int operation;
    unsigned long argument;
    char path[OC_WORKER_PATH_MAX];
} oc_worker_request;

typedef struct oc_worker_event {
    oc_worker_event_kind kind;
    unsigned int stage;
    unsigned long detail;
    oc_worker_outcome outcome;
    long code;
} oc_worker_event;

typedef struct oc_worker_job {
    oc_worker_state state;
    oc_worker_request request;
    unsigned long generation;
    /* Written by the parent, read by the worker. */
    volatile int cancel_requested;
    /* Written by the worker after its last acknowledgement, read by the parent. */
    volatile int exited;
    int started_seen;
    unsigned long progress_count;
    unsigned int last_stage;
    unsigned long last_detail;
    oc_worker_outcome outcome;
    long code;
    unsigned long rejected_events;
} oc_worker_job;

oc_worker_result oc_worker_request_init(
    oc_worker_request *request,
    unsigned int operation,
    const char *path,
    unsigned long argument);

void oc_worker_event_started(oc_worker_event *event);
void oc_worker_event_progress(oc_worker_event *event, unsigned int stage, unsigned long detail);
void oc_worker_event_terminal(oc_worker_event *event, oc_worker_outcome outcome, long code);

void oc_worker_job_init(oc_worker_job *job);
int oc_worker_job_is_busy(const oc_worker_job *job);
int oc_worker_job_can_start(const oc_worker_job *job);
oc_worker_result oc_worker_job_start(oc_worker_job *job, const oc_worker_request *request);
oc_worker_result oc_worker_job_cancel(oc_worker_job *job);
oc_worker_result oc_worker_job_apply(oc_worker_job *job, const oc_worker_event *event);
/* For when no worker is alive to report: spawn failure or a silently lost worker. */
oc_worker_result oc_worker_job_terminate_locally(oc_worker_job *job, long code);

/* Worker priority for a caller at caller_priority, clamped to -128..127.
 * Unknown policies behave like BELOW_CALLER. */
long oc_worker_child_priority(long caller_priority, oc_worker_priority_policy policy);

/*
 * Shutdown wait of a worker (B-W1), the portable part: counts the ticks
 * waited and splits them into rounds of `round_ticks` (0 acts as 1). A
 * worker's storage and code must stay until its process has exited, so the
 * wait never gives up and never kills; each expired round is the caller's
 * cue to send the cancel signal again and to tell the user why AmiCrab
 * still waits.
 */
typedef struct oc_worker_stop_clock {
    unsigned long round_ticks;
    unsigned long in_round;
    unsigned long rounds;
} oc_worker_stop_clock;

void oc_worker_stop_clock_init(oc_worker_stop_clock *clock, unsigned long round_ticks);
/* Adds `ticks` waited; returns 1 when that completed a round (at most one
 * per call, the rest carries over), else 0. NULL returns 0. */
int oc_worker_stop_clock_advance(oc_worker_stop_clock *clock, unsigned long ticks);

#endif
