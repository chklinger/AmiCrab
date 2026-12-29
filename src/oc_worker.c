#include <string.h>

#include "openclaw/oc_worker.h"

oc_worker_result oc_worker_request_init(
    oc_worker_request *request,
    unsigned int operation,
    const char *path,
    unsigned long argument)
{
    size_t length;
    if (request == NULL) return OC_WORKER_INVALID_ARGUMENT;
    request->operation = operation;
    request->argument = argument;
    if (path == NULL) {
        request->path[0] = '\0';
        return OC_WORKER_OK;
    }
    length = strlen(path);
    if (length >= OC_WORKER_PATH_MAX) {
        memcpy(request->path, path, OC_WORKER_PATH_MAX - 1U);
        request->path[OC_WORKER_PATH_MAX - 1U] = '\0';
        return OC_WORKER_TRUNCATED;
    }
    memcpy(request->path, path, length + 1U);
    return OC_WORKER_OK;
}

static void event_clear(oc_worker_event *event, oc_worker_event_kind kind)
{
    event->kind = kind;
    event->stage = 0U;
    event->detail = 0UL;
    event->outcome = OC_WORKER_OUTCOME_NONE;
    event->code = 0L;
}

void oc_worker_event_started(oc_worker_event *event)
{
    if (event == NULL) return;
    event_clear(event, OC_WORKER_EVENT_STARTED);
}

void oc_worker_event_progress(oc_worker_event *event, unsigned int stage, unsigned long detail)
{
    if (event == NULL) return;
    event_clear(event, OC_WORKER_EVENT_PROGRESS);
    event->stage = stage;
    event->detail = detail;
}

void oc_worker_event_terminal(oc_worker_event *event, oc_worker_outcome outcome, long code)
{
    if (event == NULL) return;
    event_clear(event, OC_WORKER_EVENT_TERMINAL);
    event->outcome = outcome;
    event->code = code;
}

static void job_reset_run(oc_worker_job *job)
{
    job->cancel_requested = 0;
    job->started_seen = 0;
    job->progress_count = 0UL;
    job->last_stage = 0U;
    job->last_detail = 0UL;
    job->outcome = OC_WORKER_OUTCOME_NONE;
    job->code = 0L;
    job->rejected_events = 0UL;
}

void oc_worker_job_init(oc_worker_job *job)
{
    if (job == NULL) return;
    job->state = OC_WORKER_IDLE;
    oc_worker_request_init(&job->request, 0U, NULL, 0UL);
    job->generation = 0UL;
    job_reset_run(job);
    /* No worker has ever owned this storage, so it is immediately reusable. */
    job->exited = 1;
}

int oc_worker_job_is_busy(const oc_worker_job *job)
{
    return job != NULL && job->state != OC_WORKER_IDLE;
}

int oc_worker_job_can_start(const oc_worker_job *job)
{
    return job != NULL && job->state == OC_WORKER_IDLE && job->exited;
}

oc_worker_result oc_worker_job_start(oc_worker_job *job, const oc_worker_request *request)
{
    if (job == NULL || request == NULL) return OC_WORKER_INVALID_ARGUMENT;
    if (job->state != OC_WORKER_IDLE) return OC_WORKER_BUSY;
    if (!job->exited) return OC_WORKER_NOT_EXITED;
    job->request = *request;
    job->generation++;
    job_reset_run(job);
    job->exited = 0;
    job->state = OC_WORKER_STARTING;
    return OC_WORKER_OK;
}

oc_worker_result oc_worker_job_cancel(oc_worker_job *job)
{
    if (job == NULL) return OC_WORKER_INVALID_ARGUMENT;
    if (job->state == OC_WORKER_IDLE) return OC_WORKER_NOT_RUNNING;
    /* Idempotent: a repeated request only re-asserts the flag. */
    job->cancel_requested = 1;
    job->state = OC_WORKER_CANCELLING;
    return OC_WORKER_OK;
}

static oc_worker_result job_apply_checked(oc_worker_job *job, const oc_worker_event *event)
{
    switch (event->kind) {
    case OC_WORKER_EVENT_STARTED:
        if (job->state == OC_WORKER_IDLE) return OC_WORKER_OUT_OF_ORDER;
        if (job->started_seen) return OC_WORKER_DUPLICATE;
        job->started_seen = 1;
        /* A cancel that raced ahead of STARTED keeps the job in CANCELLING. */
        if (job->state == OC_WORKER_STARTING) job->state = OC_WORKER_RUNNING;
        return OC_WORKER_OK;
    case OC_WORKER_EVENT_PROGRESS:
        if (job->state == OC_WORKER_IDLE || !job->started_seen) return OC_WORKER_OUT_OF_ORDER;
        job->progress_count++;
        job->last_stage = event->stage;
        job->last_detail = event->detail;
        return OC_WORKER_OK;
    case OC_WORKER_EVENT_TERMINAL:
        if (event->outcome != OC_WORKER_OUTCOME_COMPLETED && event->outcome != OC_WORKER_OUTCOME_FAILED &&
            event->outcome != OC_WORKER_OUTCOME_CANCELLED) return OC_WORKER_INVALID_ARGUMENT;
        if (job->state == OC_WORKER_IDLE) {
            return job->outcome != OC_WORKER_OUTCOME_NONE ? OC_WORKER_DUPLICATE : OC_WORKER_OUT_OF_ORDER;
        }
        job->outcome = event->outcome;
        job->code = event->code;
        job->state = OC_WORKER_IDLE;
        return OC_WORKER_OK;
    default:
        return OC_WORKER_INVALID_ARGUMENT;
    }
}

oc_worker_result oc_worker_job_apply(oc_worker_job *job, const oc_worker_event *event)
{
    oc_worker_result result;
    if (job == NULL || event == NULL) return OC_WORKER_INVALID_ARGUMENT;
    result = job_apply_checked(job, event);
    if (result != OC_WORKER_OK) job->rejected_events++;
    return result;
}

oc_worker_result oc_worker_job_terminate_locally(oc_worker_job *job, long code)
{
    if (job == NULL) return OC_WORKER_INVALID_ARGUMENT;
    if (job->state == OC_WORKER_IDLE) return OC_WORKER_NOT_RUNNING;
    job->outcome = OC_WORKER_OUTCOME_FAILED;
    job->code = code;
    job->state = OC_WORKER_IDLE;
    job->exited = 1;
    return OC_WORKER_OK;
}

long oc_worker_child_priority(long caller_priority, oc_worker_priority_policy policy)
{
    long priority;
    priority = caller_priority;
    if (policy != OC_WORKER_PRIORITY_SAME_AS_CALLER) priority--;
    if (priority < OC_WORKER_PRIORITY_MIN) priority = OC_WORKER_PRIORITY_MIN;
    if (priority > OC_WORKER_PRIORITY_MAX) priority = OC_WORKER_PRIORITY_MAX;
    return priority;
}

void oc_worker_stop_clock_init(oc_worker_stop_clock *clock, unsigned long round_ticks)
{
    if (clock == NULL) return;
    clock->round_ticks = round_ticks == 0UL ? 1UL : round_ticks;
    clock->in_round = 0UL;
    clock->rounds = 0UL;
}

int oc_worker_stop_clock_advance(oc_worker_stop_clock *clock, unsigned long ticks)
{
    if (clock == NULL) return 0;
    /* No overflow: in_round stays below round_ticks before the addition. */
    if (ticks >= clock->round_ticks - clock->in_round) {
        unsigned long rest;
        rest = ticks - (clock->round_ticks - clock->in_round);
        /* Carry what exceeds this round, but never more than one more. */
        clock->in_round = rest >= clock->round_ticks ? clock->round_ticks - 1UL : rest;
        clock->rounds++;
        return 1;
    }
    clock->in_round += ticks;
    return 0;
}
