#ifndef OPENCLAW_OC_WORKER_AMIGA_H
#define OPENCLAW_OC_WORKER_AMIGA_H

#include <exec/ports.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dosextens.h>

#include "openclaw/oc_worker.h"

/*
 * Native AmigaOS worker: runs a body function on a separate DOS process and
 * reports STARTED, PROGRESS, and one terminal event to a parent message port.
 *
 * Message ownership: every cross-process structure is allocated with
 * MEMF_PUBLIC. The worker allocates each event message and frees it only after
 * the parent has ReplyMsg'd it. At most one event message is outstanding. The
 * parent applies an event to the portable job, notifies the observer, then replies. After the
 * terminal reply the worker records its counters, sets `job.exited` under
 * Forbid, signals the parent port, and returns.
 *
 * Lifetime: the oc_amiga_worker storage must stay valid until `job.exited` is
 * set. Only then may the storage be reused or released.
 */

#define OC_AMIGA_WORKER_STACK_SIZE 65536UL
/* Bodies blocked in WaitSelect/Wait should include this mask to wake on cancel. */
#define OC_AMIGA_WORKER_CANCEL_SIGNALS SIGBREAKF_CTRL_C

struct oc_amiga_worker;
typedef struct oc_amiga_worker_context oc_amiga_worker_context;

/* Runs on the worker process. Must poll oc_amiga_worker_cancel_requested. */
typedef oc_worker_outcome (*oc_amiga_worker_body)(oc_amiga_worker_context *context, void *user, long *code);
/* Runs on the parent, after the event was applied and before it is acknowledged. */
typedef void (*oc_amiga_worker_observer)(void *user, const oc_worker_event *event, oc_worker_result result);

typedef struct oc_amiga_worker {
    oc_worker_job job;
    struct MsgPort *parent_port;
    /* Valid only while !job.exited; cancel reads it under Forbid. */
    struct Process *process;
    oc_amiga_worker_body body;
    void *body_user;
    oc_amiga_worker_observer observer;
    void *observer_user;
    /* Written by the worker before it sets job.exited. */
    unsigned long messages_sent;
    unsigned long messages_acked;
    int cancel_signal_sent;
    /* Set by oc_amiga_worker_init to BELOW_CALLER; change it only while no
     * job runs. Read by oc_amiga_worker_start. */
    oc_worker_priority_policy priority_policy;
    /* Priority the last started worker process was created with. */
    long started_priority;
} oc_amiga_worker;

/* Parent side. */
void oc_amiga_worker_init(
    oc_amiga_worker *worker,
    struct MsgPort *parent_port,
    oc_amiga_worker_observer observer,
    void *observer_user);
/* Interactive callers (the chat window) pass SAME_AS_CALLER; the node keeps
 * the BELOW_CALLER default. Takes effect at the next start. */
void oc_amiga_worker_set_priority_policy(oc_amiga_worker *worker, oc_worker_priority_policy policy);
oc_worker_result oc_amiga_worker_start(
    oc_amiga_worker *worker,
    const oc_worker_request *request,
    oc_amiga_worker_body body,
    void *body_user);
oc_worker_result oc_amiga_worker_cancel(oc_amiga_worker *worker);
/* Applies, observes, and acknowledges every pending message on the port. */
unsigned long oc_amiga_worker_dispatch(struct MsgPort *parent_port);
/* Nonzero once the job is IDLE and the worker process has exited. */
int oc_amiga_worker_finished(oc_amiga_worker *worker);

/*
 * Shutdown wait (B-W1): cancels a busy job, then dispatches `port` until the
 * worker process has exited, polling every two ticks. Nothing is freed or
 * killed: the worker's storage, port and code must stay valid until it is
 * gone. Instead, every `round_ticks` (1/50 s) without an exit the cancel
 * signal goes out again (a blocking bsdsocket call may have consumed the
 * first one) and `overdue` (may be NULL) is called with the number of
 * expired rounds, so the caller can say why AmiCrab still waits. Returns
 * that number; 0 means the worker ended within the first round.
 */
#define OC_AMIGA_WORKER_STOP_ROUND_TICKS 250UL
typedef void (*oc_amiga_worker_overdue_fn)(void *user, unsigned long rounds);
unsigned long oc_amiga_worker_stop(
    oc_amiga_worker *worker,
    struct MsgPort *port,
    unsigned long round_ticks,
    oc_amiga_worker_overdue_fn overdue,
    void *overdue_user);

/* Worker side, callable from the body. */
const oc_worker_request *oc_amiga_worker_request(const oc_amiga_worker_context *context);
int oc_amiga_worker_cancel_requested(const oc_amiga_worker_context *context);
/* Best effort: dropped when no public memory is available; returns 1 when the
 * parent received and acknowledged the event, 0 when it was dropped. */
int oc_amiga_worker_progress(oc_amiga_worker_context *context, unsigned int stage, unsigned long detail);

#endif
