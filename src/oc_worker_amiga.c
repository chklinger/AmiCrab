#include <stddef.h>

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/nodes.h>
#include <exec/ports.h>
#include <utility/tagitem.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "openclaw/oc_worker_amiga.h"

typedef struct oc_amiga_worker_message {
    struct Message message;
    oc_amiga_worker *worker;
    oc_worker_event event;
} oc_amiga_worker_message;

typedef struct oc_amiga_worker_startup {
    struct Message message;
    oc_amiga_worker *worker;
} oc_amiga_worker_startup;

struct oc_amiga_worker_context {
    oc_amiga_worker *worker;
    struct MsgPort *reply_port;
    oc_amiga_worker_message *started;
    oc_amiga_worker_message *terminal;
    unsigned long outstanding;
    unsigned long sent;
    unsigned long acked;
};

static char worker_process_name[] = "OpenClaw worker";

/* --- worker side ---------------------------------------------------------- */

static oc_amiga_worker_message *message_alloc(oc_amiga_worker_context *context)
{
    oc_amiga_worker_message *message;
    message = (oc_amiga_worker_message *)AllocMem(sizeof(*message), MEMF_PUBLIC | MEMF_CLEAR);
    if (message == NULL) return NULL;
    message->message.mn_Node.ln_Type = NT_MESSAGE;
    message->message.mn_ReplyPort = context->reply_port;
    message->message.mn_Length = (UWORD)sizeof(*message);
    message->worker = context->worker;
    return message;
}

static void message_free(struct Message *message)
{
    FreeMem(message, (ULONG)message->mn_Length);
}

static void drain_replies(oc_amiga_worker_context *context)
{
    struct Message *reply;
    while ((reply = GetMsg(context->reply_port)) != NULL) {
        message_free(reply);
        context->outstanding--;
        context->acked++;
    }
}

static void send_message_and_wait(oc_amiga_worker_context *context, oc_amiga_worker_message *message)
{
    drain_replies(context);
    context->outstanding++;
    context->sent++;
    PutMsg(context->worker->parent_port, &message->message);
    while (context->outstanding != 0UL) {
        WaitPort(context->reply_port);
        drain_replies(context);
    }
}

const oc_worker_request *oc_amiga_worker_request(const oc_amiga_worker_context *context)
{
    if (context == NULL) return NULL;
    return &context->worker->job.request;
}

int oc_amiga_worker_cancel_requested(const oc_amiga_worker_context *context)
{
    if (context == NULL) return 1;
    return context->worker->job.cancel_requested;
}

int oc_amiga_worker_progress(oc_amiga_worker_context *context, unsigned int stage, unsigned long detail)
{
    oc_amiga_worker_message *message;
    if (context == NULL) return 0;
    message = message_alloc(context);
    /* Accepted edge: a dropped progress report is visible as a gap in stages, never a hang. */
    if (message == NULL) return 0;
    oc_worker_event_progress(&message->event, stage, detail);
    send_message_and_wait(context, message);
    return 1;
}

static void run_protocol(oc_amiga_worker_context *context)
{
    oc_amiga_worker *worker;
    oc_worker_outcome outcome;
    long code;
    worker = context->worker;
    oc_worker_event_started(&context->started->event);
    send_message_and_wait(context, context->started);
    context->started = NULL;
    code = 0L;
    if (worker->job.cancel_requested || worker->body == NULL) {
        outcome = worker->body == NULL ? OC_WORKER_OUTCOME_FAILED : OC_WORKER_OUTCOME_CANCELLED;
    } else {
        outcome = worker->body(context, worker->body_user, &code);
        if (outcome != OC_WORKER_OUTCOME_COMPLETED && outcome != OC_WORKER_OUTCOME_CANCELLED) {
            outcome = OC_WORKER_OUTCOME_FAILED;
        }
    }
    /* The terminal message was reserved at entry, so it is sent exactly once and never fails. */
    oc_worker_event_terminal(&context->terminal->event, outcome, code);
    send_message_and_wait(context, context->terminal);
    context->terminal = NULL;
}

static void worker_entry(void)
{
    struct Process *self;
    oc_amiga_worker_startup *startup;
    oc_amiga_worker *worker;
    oc_amiga_worker_context context;
    struct MsgPort *parent_port;
    self = (struct Process *)FindTask(NULL);
    /* The startup message is the first and only message on the process port; DOS
     * packets use that port later, so our own replies go to a dedicated port. */
    WaitPort(&self->pr_MsgPort);
    startup = (oc_amiga_worker_startup *)GetMsg(&self->pr_MsgPort);
    worker = startup->worker;
    FreeMem(startup, sizeof(*startup));
    context.worker = worker;
    context.started = NULL;
    context.terminal = NULL;
    context.outstanding = 0UL;
    context.sent = 0UL;
    context.acked = 0UL;
    context.reply_port = CreateMsgPort();
    if (context.reply_port != NULL) {
        context.started = message_alloc(&context);
        context.terminal = message_alloc(&context);
        if (context.started != NULL && context.terminal != NULL) {
            run_protocol(&context);
        } else {
            /* Cannot report anything; the parent detects the lost worker via `exited`. */
            if (context.started != NULL) message_free(&context.started->message);
            if (context.terminal != NULL) message_free(&context.terminal->message);
        }
        DeleteMsgPort(context.reply_port);
    }
    worker->messages_sent = context.sent;
    worker->messages_acked = context.acked;
    parent_port = worker->parent_port;
    /* Forbid stays in effect until Exec removes this task, so the parent cannot
     * observe `exited` while any worker code could still touch its storage. */
    Forbid();
    worker->job.exited = 1;
    if (parent_port->mp_SigTask != NULL) Signal((struct Task *)parent_port->mp_SigTask, 1UL << parent_port->mp_SigBit);
}

/* --- parent side ---------------------------------------------------------- */

void oc_amiga_worker_init(
    oc_amiga_worker *worker,
    struct MsgPort *parent_port,
    oc_amiga_worker_observer observer,
    void *observer_user)
{
    if (worker == NULL) return;
    oc_worker_job_init(&worker->job);
    worker->parent_port = parent_port;
    worker->process = NULL;
    worker->body = NULL;
    worker->body_user = NULL;
    worker->observer = observer;
    worker->observer_user = observer_user;
    worker->messages_sent = 0UL;
    worker->messages_acked = 0UL;
    worker->cancel_signal_sent = 0;
    worker->priority_policy = OC_WORKER_PRIORITY_BELOW_CALLER;
    worker->started_priority = 0L;
}

void oc_amiga_worker_set_priority_policy(oc_amiga_worker *worker, oc_worker_priority_policy policy)
{
    if (worker == NULL) return;
    worker->priority_policy = policy;
}

oc_worker_result oc_amiga_worker_start(
    oc_amiga_worker *worker,
    const oc_worker_request *request,
    oc_amiga_worker_body body,
    void *body_user)
{
    struct TagItem tags[5];
    oc_amiga_worker_startup *startup;
    oc_worker_result result;
    LONG priority;
    if (worker == NULL || worker->parent_port == NULL || body == NULL) return OC_WORKER_INVALID_ARGUMENT;
    result = oc_worker_job_start(&worker->job, request);
    if (result != OC_WORKER_OK) return result;
    worker->body = body;
    worker->body_user = body_user;
    worker->messages_sent = 0UL;
    worker->messages_acked = 0UL;
    worker->cancel_signal_sent = 0;
    startup = (oc_amiga_worker_startup *)AllocMem(sizeof(*startup), MEMF_PUBLIC | MEMF_CLEAR);
    if (startup == NULL) {
        oc_worker_job_terminate_locally(&worker->job, OC_WORKER_CODE_SPAWN_FAILED);
        return OC_WORKER_SPAWN_FAILED;
    }
    startup->message.mn_Node.ln_Type = NT_MESSAGE;
    startup->message.mn_ReplyPort = NULL;
    startup->message.mn_Length = (UWORD)sizeof(*startup);
    startup->worker = worker;
    /* BELOW_CALLER (default, background node): one step below the starting
     * task, so the parent handles events first and a start+cancel sequence
     * completes before the worker runs. SAME_AS_CALLER (chat window): the
     * worker shares the window's priority, so a busy program at that
     * priority cannot starve a job the user is waiting for. Neither policy
     * ever runs the worker above its caller. */
    priority = (LONG)oc_worker_child_priority((long)FindTask(NULL)->tc_Node.ln_Pri,
        worker->priority_policy);
    worker->started_priority = (long)priority;
    tags[0].ti_Tag = NP_Entry;
    tags[0].ti_Data = (ULONG)worker_entry;
    tags[1].ti_Tag = NP_StackSize;
    tags[1].ti_Data = OC_AMIGA_WORKER_STACK_SIZE;
    tags[2].ti_Tag = NP_Name;
    tags[2].ti_Data = (ULONG)worker_process_name;
    tags[3].ti_Tag = NP_Priority;
    tags[3].ti_Data = (ULONG)priority;
    tags[4].ti_Tag = TAG_DONE;
    tags[4].ti_Data = 0UL;
    worker->process = CreateNewProc(tags);
    if (worker->process == NULL) {
        FreeMem(startup, sizeof(*startup));
        oc_worker_job_terminate_locally(&worker->job, OC_WORKER_CODE_SPAWN_FAILED);
        return OC_WORKER_SPAWN_FAILED;
    }
    /* The worker blocks on this message, so `process` is set before it can run or exit. */
    PutMsg(&worker->process->pr_MsgPort, &startup->message);
    return OC_WORKER_OK;
}

oc_worker_result oc_amiga_worker_cancel(oc_amiga_worker *worker)
{
    oc_worker_result result;
    if (worker == NULL) return OC_WORKER_INVALID_ARGUMENT;
    result = oc_worker_job_cancel(&worker->job);
    if (result != OC_WORKER_OK) return result;
    /* Under Forbid, !exited proves the worker task still exists. */
    Forbid();
    if (!worker->job.exited && worker->process != NULL && !worker->cancel_signal_sent) {
        worker->cancel_signal_sent = 1;
        Signal(&worker->process->pr_Task, OC_AMIGA_WORKER_CANCEL_SIGNALS);
    }
    Permit();
    return OC_WORKER_OK;
}

unsigned long oc_amiga_worker_dispatch(struct MsgPort *parent_port)
{
    oc_amiga_worker_message *message;
    unsigned long count;
    count = 0UL;
    if (parent_port == NULL) return 0UL;
    while ((message = (oc_amiga_worker_message *)GetMsg(parent_port)) != NULL) {
        oc_amiga_worker *worker;
        oc_worker_result result;
        worker = message->worker;
        result = oc_worker_job_apply(&worker->job, &message->event);
        if (worker->observer != NULL) worker->observer(worker->observer_user, &message->event, result);
        ReplyMsg(&message->message);
        count++;
    }
    return count;
}

int oc_amiga_worker_finished(oc_amiga_worker *worker)
{
    if (worker == NULL) return 0;
    if (!worker->job.exited) return 0;
    /* `exited` is set only after the terminal reply, so a busy job here means
     * the worker never managed to send one (no reply port or message memory). */
    if (oc_worker_job_is_busy(&worker->job)) {
        oc_worker_job_terminate_locally(&worker->job, OC_WORKER_CODE_WORKER_LOST);
    }
    worker->process = NULL;
    return 1;
}

#define STOP_POLL_TICKS 2UL

unsigned long oc_amiga_worker_stop(
    oc_amiga_worker *worker,
    struct MsgPort *port,
    unsigned long round_ticks,
    oc_amiga_worker_overdue_fn overdue,
    void *overdue_user)
{
    oc_worker_stop_clock clock;
    ULONG signal;
    if (worker == NULL || port == NULL) return 0UL;
    oc_worker_stop_clock_init(&clock, round_ticks);
    signal = 1UL << port->mp_SigBit;
    if (oc_worker_job_is_busy(&worker->job)) (void)oc_amiga_worker_cancel(worker);
    for (;;) {
        /* Cleared before the port is read, so no stale wake stays behind. */
        (void)SetSignal(0UL, signal);
        (void)oc_amiga_worker_dispatch(port);
        if (oc_amiga_worker_finished(worker)) break;
        Delay(STOP_POLL_TICKS);
        if (!oc_worker_stop_clock_advance(&clock, STOP_POLL_TICKS)) continue;
        /* Still running: cancel again, under Forbid, while the task exists. */
        if (oc_worker_job_is_busy(&worker->job)) (void)oc_worker_job_cancel(&worker->job);
        Forbid();
        if (!worker->job.exited && worker->process != NULL) {
            worker->cancel_signal_sent = 1;
            Signal(&worker->process->pr_Task, OC_AMIGA_WORKER_CANCEL_SIGNALS);
        }
        Permit();
        if (overdue != NULL) overdue(overdue_user, clock.rounds);
    }
    (void)oc_amiga_worker_dispatch(port);
    return clock.rounds;
}
