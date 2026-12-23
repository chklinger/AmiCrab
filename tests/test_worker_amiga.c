#include <stdio.h>

#include <exec/ports.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "openclaw/oc_worker_amiga.h"

/*
 * Native capability proof for the worker protocol. Run 1 drives a body to
 * completion; run 2 reuses the same worker storage and cancels before the
 * worker can start work. The parent runs at a higher priority around
 * start+cancel so the worker cannot be scheduled in between.
 */

#define PROGRESS_STEPS 4U

static int failures = 0;
static unsigned long body_runs = 0UL;
static unsigned long started_events = 0UL;
static unsigned long progress_events = 0UL;
static unsigned long terminal_events = 0UL;
static unsigned long rejected_events = 0UL;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static void reset_counters(void)
{
    body_runs = 0UL;
    started_events = 0UL;
    progress_events = 0UL;
    terminal_events = 0UL;
    rejected_events = 0UL;
}

static void observer(void *user, const oc_worker_event *event, oc_worker_result result)
{
    if (result != OC_WORKER_OK) rejected_events++;
    switch (event->kind) {
    case OC_WORKER_EVENT_STARTED: started_events++; break;
    case OC_WORKER_EVENT_PROGRESS: progress_events++; break;
    case OC_WORKER_EVENT_TERMINAL: terminal_events++; break;
    default: rejected_events++; break;
    }
}

static oc_worker_outcome body(oc_amiga_worker_context *context, void *user, long *code)
{
    unsigned int step;
    body_runs++;
    for (step = 0U; step < PROGRESS_STEPS; step++) {
        if (oc_amiga_worker_cancel_requested(context)) return OC_WORKER_OUTCOME_CANCELLED;
        Delay(2L);
        oc_amiga_worker_progress(context, step + 1U, (unsigned long)oc_amiga_worker_request(context)->argument);
    }
    *code = 0L;
    return OC_WORKER_OUTCOME_COMPLETED;
}

static LONG observed_priority = 999L;

static oc_worker_outcome priority_body(oc_amiga_worker_context *context, void *user, long *code)
{
    body_runs++;
    observed_priority = (LONG)FindTask(NULL)->tc_Node.ln_Pri;
    *code = 0L;
    return OC_WORKER_OUTCOME_COMPLETED;
}

static void wait_finished(oc_amiga_worker *worker, struct MsgPort *port)
{
    ULONG mask;
    mask = 1UL << port->mp_SigBit;
    for (;;) {
        oc_amiga_worker_dispatch(port);
        if (oc_amiga_worker_finished(worker)) return;
        Wait(mask);
    }
}

static void run_to_completion(oc_amiga_worker *worker, struct MsgPort *port)
{
    oc_worker_request request;
    reset_counters();
    oc_worker_request_init(&request, 1U, "/openclaw", 7UL);
    expect_true(oc_amiga_worker_start(worker, &request, body, NULL) == OC_WORKER_OK, "run1 start");
    expect_true(oc_amiga_worker_start(worker, &request, body, NULL) == OC_WORKER_BUSY, "run1 start while busy rejected");
    wait_finished(worker, port);
    expect_true(worker->job.exited, "run1 EXITED");
    expect_true(worker->job.started_seen && started_events == 1UL, "run1 STARTED once");
    expect_true(progress_events == PROGRESS_STEPS && worker->job.progress_count == PROGRESS_STEPS, "run1 progress delivered");
    expect_true(worker->job.last_stage == PROGRESS_STEPS && worker->job.last_detail == 7UL, "run1 progress payload");
    expect_true(terminal_events == 1UL, "run1 terminal exactly once");
    expect_true(worker->job.outcome == OC_WORKER_OUTCOME_COMPLETED && worker->job.code == 0L, "run1 COMPLETED");
    expect_true(rejected_events == 0UL && worker->job.rejected_events == 0UL, "run1 no rejected events");
    expect_true(body_runs == 1UL, "run1 body ran once");
    expect_true(worker->messages_sent == PROGRESS_STEPS + 2UL, "run1 message count");
    expect_true(worker->messages_acked == worker->messages_sent, "run1 every message ACKed before exit");
    expect_true(oc_worker_job_can_start(&worker->job), "run1 storage reusable");
    if (failures == 0) printf("worker lifecycle: OK\n");
}

static void cancel_before_work(oc_amiga_worker *worker, struct MsgPort *port)
{
    oc_worker_request request;
    struct Task *self;
    LONG old_priority;
    reset_counters();
    oc_worker_request_init(&request, 2U, "/cancel", 0UL);
    self = FindTask(NULL);
    old_priority = (LONG)self->tc_Node.ln_Pri;
    SetTaskPri(self, old_priority + 1L);
    expect_true(oc_amiga_worker_start(worker, &request, body, NULL) == OC_WORKER_OK, "run2 start");
    expect_true(oc_amiga_worker_cancel(worker) == OC_WORKER_OK, "run2 cancel before work");
    expect_true(oc_amiga_worker_cancel(worker) == OC_WORKER_OK, "run2 repeated cancel idempotent");
    expect_true(worker->job.state == OC_WORKER_CANCELLING, "run2 CANCELLING before STARTED");
    SetTaskPri(self, old_priority);
    wait_finished(worker, port);
    expect_true(worker->job.exited, "run2 EXITED");
    expect_true(started_events == 1UL && worker->job.started_seen, "run2 STARTED once");
    expect_true(terminal_events == 1UL, "run2 terminal exactly once");
    expect_true(worker->job.outcome == OC_WORKER_OUTCOME_CANCELLED, "run2 CANCELLED");
    expect_true(body_runs == 0UL && progress_events == 0UL, "run2 body never ran");
    expect_true(rejected_events == 0UL, "run2 no rejected events");
    expect_true(worker->messages_sent == 2UL && worker->messages_acked == 2UL, "run2 STARTED and terminal ACKed");
    expect_true(oc_amiga_worker_cancel(worker) == OC_WORKER_NOT_RUNNING, "run2 cancel after exit has no effect");
    expect_true(worker->job.generation == 2UL, "run2 reused storage");
    if (failures == 0) printf("worker cancel-before-work: OK\n");
}

/* Starts one worker with the caller at caller_priority and checks the
 * priority the worker process actually ran with. */
static void check_priority(oc_amiga_worker *worker, struct MsgPort *port,
    oc_worker_priority_policy policy, LONG caller_priority, LONG expected, const char *name)
{
    oc_worker_request request;
    struct Task *self;
    LONG old_priority;
    char label[96];
    reset_counters();
    observed_priority = 999L;
    oc_worker_request_init(&request, 3U, "/priority", 0UL);
    self = FindTask(NULL);
    old_priority = (LONG)self->tc_Node.ln_Pri;
    oc_amiga_worker_set_priority_policy(worker, policy);
    SetTaskPri(self, caller_priority);
    sprintf(label, "%s start", name);
    expect_true(oc_amiga_worker_start(worker, &request, priority_body, NULL) == OC_WORKER_OK, label);
    wait_finished(worker, port);
    SetTaskPri(self, old_priority);
    sprintf(label, "%s recorded priority", name);
    expect_true(worker->started_priority == (long)expected, label);
    sprintf(label, "%s worker ran at expected priority", name);
    expect_true(observed_priority == expected, label);
    sprintf(label, "%s completed", name);
    expect_true(body_runs == 1UL && worker->job.outcome == OC_WORKER_OUTCOME_COMPLETED, label);
    printf("worker priority %s: caller=%ld expected=%ld observed=%ld\n", name,
        (long)caller_priority, (long)expected, (long)observed_priority);
}

static void priority_policies(oc_amiga_worker *worker, struct MsgPort *port)
{
    int before;
    before = failures;
    expect_true(worker->priority_policy == OC_WORKER_PRIORITY_BELOW_CALLER, "init policy is below caller");
    check_priority(worker, port, OC_WORKER_PRIORITY_BELOW_CALLER, 0L, -1L, "below@0");
    check_priority(worker, port, OC_WORKER_PRIORITY_BELOW_CALLER, -128L, -128L, "below@-128");
    check_priority(worker, port, OC_WORKER_PRIORITY_SAME_AS_CALLER, 0L, 0L, "same@0");
    check_priority(worker, port, OC_WORKER_PRIORITY_SAME_AS_CALLER, -1L, -1L, "same@-1");
    check_priority(worker, port, OC_WORKER_PRIORITY_SAME_AS_CALLER, -128L, -128L, "same@-128");
    check_priority(worker, port, OC_WORKER_PRIORITY_SAME_AS_CALLER, 2L, 2L, "same@2");
    oc_amiga_worker_set_priority_policy(worker, OC_WORKER_PRIORITY_BELOW_CALLER);
    if (failures == before) printf("worker priority policies: OK\n");
}

int main(void)
{
    struct MsgPort *port;
    oc_amiga_worker worker;
    setvbuf(stdout, NULL, _IONBF, 0);
    port = CreateMsgPort();
    if (port == NULL) {
        printf("CreateMsgPort failed\n");
        return 1;
    }
    oc_amiga_worker_init(&worker, port, observer, NULL);
    run_to_completion(&worker, port);
    cancel_before_work(&worker, port);
    priority_policies(&worker, port);
    /* Both runs ended with exited set, so no worker can touch the port or storage now. */
    DeleteMsgPort(port);
    if (failures != 0) {
        printf("%d test(s) failed\n", failures);
        return 1;
    }
    printf("all Amiga worker tests passed\n");
    return 0;
}
