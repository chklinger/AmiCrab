#include <stdio.h>
#include <string.h>

#include "openclaw/oc_worker.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static oc_worker_result apply_started(oc_worker_job *job)
{
    oc_worker_event event;
    oc_worker_event_started(&event);
    return oc_worker_job_apply(job, &event);
}

static oc_worker_result apply_progress(oc_worker_job *job, unsigned int stage, unsigned long detail)
{
    oc_worker_event event;
    oc_worker_event_progress(&event, stage, detail);
    return oc_worker_job_apply(job, &event);
}

static oc_worker_result apply_terminal(oc_worker_job *job, oc_worker_outcome outcome, long code)
{
    oc_worker_event event;
    oc_worker_event_terminal(&event, outcome, code);
    return oc_worker_job_apply(job, &event);
}

static void test_request_path(void)
{
    char long_path[OC_WORKER_PATH_MAX + 16U];
    char exact_path[OC_WORKER_PATH_MAX];
    oc_worker_request request;
    memset(long_path, 'a', sizeof(long_path) - 1U);
    long_path[sizeof(long_path) - 1U] = '\0';
    memset(exact_path, 'b', sizeof(exact_path) - 1U);
    exact_path[sizeof(exact_path) - 1U] = '\0';
    expect_true(oc_worker_request_init(NULL, 1U, "/x", 0UL) == OC_WORKER_INVALID_ARGUMENT, "request rejects NULL");
    expect_true(oc_worker_request_init(&request, 7U, "/openclaw", 18789UL) == OC_WORKER_OK, "request stores path");
    expect_true(request.operation == 7U && request.argument == 18789UL, "request stores operation and argument");
    expect_true(strcmp(request.path, "/openclaw") == 0, "request path matches");
    expect_true(oc_worker_request_init(&request, 1U, NULL, 0UL) == OC_WORKER_OK, "request accepts NULL path");
    expect_true(request.path[0] == '\0', "NULL path stored as empty");
    expect_true(oc_worker_request_init(&request, 1U, exact_path, 0UL) == OC_WORKER_OK, "exact-fit path accepted");
    expect_true(strlen(request.path) == OC_WORKER_PATH_MAX - 1U, "exact-fit path length preserved");
    expect_true(oc_worker_request_init(&request, 1U, long_path, 0UL) == OC_WORKER_TRUNCATED, "long path reports truncation");
    expect_true(strlen(request.path) == OC_WORKER_PATH_MAX - 1U, "truncated path fills buffer");
    expect_true(request.path[OC_WORKER_PATH_MAX - 1U] == '\0', "truncated path NUL-terminated");
    expect_true(memcmp(request.path, long_path, OC_WORKER_PATH_MAX - 1U) == 0, "truncated path keeps prefix");
}

static void test_start_and_lifecycle(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_job_init(&job);
    expect_true(job.state == OC_WORKER_IDLE && job.exited && oc_worker_job_can_start(&job), "init is idle and reusable");
    expect_true(!oc_worker_job_is_busy(&job), "init is not busy");
    oc_worker_request_init(&request, 3U, "/connect", 42UL);
    expect_true(oc_worker_job_start(NULL, &request) == OC_WORKER_INVALID_ARGUMENT, "start rejects NULL job");
    expect_true(oc_worker_job_start(&job, NULL) == OC_WORKER_INVALID_ARGUMENT, "start rejects NULL request");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "start accepted");
    expect_true(job.state == OC_WORKER_STARTING && !job.exited && job.generation == 1UL, "start enters STARTING");
    expect_true(strcmp(job.request.path, "/connect") == 0 && job.request.argument == 42UL, "start copies request");
    expect_true(oc_worker_job_is_busy(&job) && !oc_worker_job_can_start(&job), "starting job is busy");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_BUSY, "start while busy rejected");
    expect_true(apply_progress(&job, 1U, 0UL) == OC_WORKER_OUT_OF_ORDER, "progress before STARTED rejected");
    expect_true(job.rejected_events == 1UL, "rejection counted");
    expect_true(apply_started(&job) == OC_WORKER_OK, "STARTED accepted");
    expect_true(job.state == OC_WORKER_RUNNING && job.started_seen, "STARTED enters RUNNING");
    expect_true(apply_started(&job) == OC_WORKER_DUPLICATE, "duplicate STARTED rejected");
    expect_true(job.state == OC_WORKER_RUNNING, "duplicate STARTED leaves state");
    expect_true(apply_progress(&job, 2U, 10UL) == OC_WORKER_OK, "first progress accepted");
    expect_true(apply_progress(&job, 3U, 20UL) == OC_WORKER_OK, "second progress accepted");
    expect_true(job.progress_count == 2UL && job.last_stage == 3U && job.last_detail == 20UL, "progress recorded");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_COMPLETED, 0L) == OC_WORKER_OK, "terminal accepted");
    expect_true(job.state == OC_WORKER_IDLE && job.outcome == OC_WORKER_OUTCOME_COMPLETED, "terminal enters IDLE");
    expect_true(!job.exited, "terminal does not imply exited");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_FAILED, 5L) == OC_WORKER_DUPLICATE, "duplicate terminal rejected");
    expect_true(job.outcome == OC_WORKER_OUTCOME_COMPLETED && job.code == 0L, "duplicate terminal does not overwrite");
    expect_true(apply_progress(&job, 4U, 0UL) == OC_WORKER_OUT_OF_ORDER, "progress after terminal rejected");
    expect_true(apply_started(&job) == OC_WORKER_OUT_OF_ORDER, "STARTED after terminal rejected");
    expect_true(job.progress_count == 2UL, "late progress not counted");
    expect_true(job.rejected_events == 5UL, "all rejections counted");
}

static void test_reuse_gating(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_job_init(&job);
    oc_worker_request_init(&request, 1U, "/a", 1UL);
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "first run starts");
    expect_true(apply_started(&job) == OC_WORKER_OK, "first run STARTED");
    expect_true(apply_progress(&job, 9U, 9UL) == OC_WORKER_OK, "first run progress");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_FAILED, -7L) == OC_WORKER_OK, "first run terminal");
    expect_true(job.state == OC_WORKER_IDLE && !oc_worker_job_can_start(&job), "idle but worker not exited");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_NOT_EXITED, "reuse before exit rejected");
    expect_true(job.generation == 1UL && job.outcome == OC_WORKER_OUTCOME_FAILED, "rejected reuse leaves run intact");
    job.exited = 1;
    expect_true(oc_worker_job_can_start(&job), "exited idle job reusable");
    oc_worker_request_init(&request, 2U, "/b", 2UL);
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "reuse after exit accepted");
    expect_true(job.generation == 2UL && job.state == OC_WORKER_STARTING && !job.exited, "reuse starts new generation");
    expect_true(job.progress_count == 0UL && job.outcome == OC_WORKER_OUTCOME_NONE && job.code == 0L, "reuse resets run fields");
    expect_true(!job.started_seen && !job.cancel_requested && job.rejected_events == 0UL, "reuse resets flags");
    expect_true(strcmp(job.request.path, "/b") == 0 && job.request.operation == 2U, "reuse copies new request");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_COMPLETED, 0L) == OC_WORKER_OK, "terminal without STARTED accepted");
    expect_true(job.state == OC_WORKER_IDLE && job.outcome == OC_WORKER_OUTCOME_COMPLETED, "early terminal enters IDLE");
}

static void test_cancel(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_job_init(&job);
    oc_worker_request_init(&request, 1U, "/c", 0UL);
    expect_true(oc_worker_job_cancel(NULL) == OC_WORKER_INVALID_ARGUMENT, "cancel rejects NULL");
    expect_true(oc_worker_job_cancel(&job) == OC_WORKER_NOT_RUNNING, "cancel while idle has no effect");
    expect_true(!job.cancel_requested && job.state == OC_WORKER_IDLE, "idle cancel sets nothing");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "cancel test starts");
    expect_true(apply_started(&job) == OC_WORKER_OK, "cancel test STARTED");
    expect_true(oc_worker_job_cancel(&job) == OC_WORKER_OK, "cancel accepted");
    expect_true(job.state == OC_WORKER_CANCELLING && job.cancel_requested, "cancel enters CANCELLING");
    expect_true(oc_worker_job_cancel(&job) == OC_WORKER_OK, "repeated cancel accepted");
    expect_true(job.state == OC_WORKER_CANCELLING && job.cancel_requested, "repeated cancel idempotent");
    expect_true(apply_progress(&job, 1U, 1UL) == OC_WORKER_OK, "progress during cancel accepted");
    expect_true(apply_started(&job) == OC_WORKER_DUPLICATE, "duplicate STARTED during cancel rejected");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_CANCELLED, 0L) == OC_WORKER_OK, "cancelled terminal accepted");
    expect_true(job.state == OC_WORKER_IDLE && job.outcome == OC_WORKER_OUTCOME_CANCELLED, "cancelled run idle");
    expect_true(oc_worker_job_cancel(&job) == OC_WORKER_NOT_RUNNING, "cancel after terminal has no effect");
}

static void test_cancel_before_started(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_job_init(&job);
    oc_worker_request_init(&request, 1U, "/d", 0UL);
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "early cancel starts");
    expect_true(oc_worker_job_cancel(&job) == OC_WORKER_OK, "cancel before STARTED accepted");
    expect_true(job.state == OC_WORKER_CANCELLING, "cancel before STARTED enters CANCELLING");
    expect_true(apply_started(&job) == OC_WORKER_OK, "late STARTED accepted");
    expect_true(job.state == OC_WORKER_CANCELLING && job.started_seen, "late STARTED keeps CANCELLING");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_CANCELLED, 0L) == OC_WORKER_OK, "early cancel terminal");
    expect_true(job.state == OC_WORKER_IDLE && job.cancel_requested, "cancel flag survives until reuse");
    job.exited = 1;
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "restart after cancel");
    expect_true(!job.cancel_requested, "restart clears cancel flag");
}

static void test_terminate_locally(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_job_init(&job);
    oc_worker_request_init(&request, 1U, "/e", 0UL);
    expect_true(oc_worker_job_terminate_locally(NULL, 0L) == OC_WORKER_INVALID_ARGUMENT, "local terminate rejects NULL");
    expect_true(oc_worker_job_terminate_locally(&job, 0L) == OC_WORKER_NOT_RUNNING, "local terminate idle rejected");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "local terminate starts");
    expect_true(oc_worker_job_terminate_locally(&job, OC_WORKER_CODE_SPAWN_FAILED) == OC_WORKER_OK, "spawn failure recorded");
    expect_true(job.state == OC_WORKER_IDLE && job.exited, "spawn failure returns to idle and exited");
    expect_true(job.outcome == OC_WORKER_OUTCOME_FAILED && job.code == OC_WORKER_CODE_SPAWN_FAILED, "spawn failure outcome");
    expect_true(oc_worker_job_terminate_locally(&job, 0L) == OC_WORKER_NOT_RUNNING, "second local terminate rejected");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_COMPLETED, 0L) == OC_WORKER_DUPLICATE, "terminal after local terminate rejected");
    expect_true(oc_worker_job_can_start(&job), "job reusable after spawn failure");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "restart after spawn failure");
    expect_true(apply_started(&job) == OC_WORKER_OK, "lost worker STARTED");
    expect_true(oc_worker_job_terminate_locally(&job, OC_WORKER_CODE_WORKER_LOST) == OC_WORKER_OK, "lost worker recorded");
    expect_true(job.code == OC_WORKER_CODE_WORKER_LOST && job.exited, "lost worker outcome");
}

static void test_invalid_events(void)
{
    oc_worker_job job;
    oc_worker_request request;
    oc_worker_event event;
    oc_worker_job_init(&job);
    oc_worker_event_started(&event);
    oc_worker_request_init(&request, 1U, "/f", 0UL);
    expect_true(oc_worker_job_apply(NULL, &event) == OC_WORKER_INVALID_ARGUMENT, "apply rejects NULL job");
    expect_true(oc_worker_job_apply(&job, NULL) == OC_WORKER_INVALID_ARGUMENT, "apply rejects NULL event");
    expect_true(oc_worker_job_start(&job, &request) == OC_WORKER_OK, "invalid events test starts");
    expect_true(apply_started(&job) == OC_WORKER_OK, "invalid events test STARTED");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_NONE, 0L) == OC_WORKER_INVALID_ARGUMENT, "terminal without outcome rejected");
    expect_true(job.state == OC_WORKER_RUNNING, "invalid terminal leaves RUNNING");
    oc_worker_event_started(&event);
    event.kind = (oc_worker_event_kind)99;
    expect_true(oc_worker_job_apply(&job, &event) == OC_WORKER_INVALID_ARGUMENT, "unknown kind rejected");
    expect_true(job.rejected_events == 2UL, "invalid events counted");
    expect_true(apply_terminal(&job, OC_WORKER_OUTCOME_FAILED, 3L) == OC_WORKER_OK, "valid terminal still accepted");
    expect_true(job.code == 3L, "terminal code recorded");
    oc_worker_event_started(NULL);
    oc_worker_event_progress(NULL, 0U, 0UL);
    oc_worker_event_terminal(NULL, OC_WORKER_OUTCOME_FAILED, 0L);
    oc_worker_job_init(NULL);
    expect_true(!oc_worker_job_is_busy(NULL) && !oc_worker_job_can_start(NULL), "NULL job queries are false");
}

static void test_child_priority(void)
{
    /* Background (node) default: one below the caller, clamped at -128. */
    expect_true(oc_worker_child_priority(0L, OC_WORKER_PRIORITY_BELOW_CALLER) == -1L, "below: 0 -> -1");
    expect_true(oc_worker_child_priority(5L, OC_WORKER_PRIORITY_BELOW_CALLER) == 4L, "below: 5 -> 4");
    expect_true(oc_worker_child_priority(-1L, OC_WORKER_PRIORITY_BELOW_CALLER) == -2L, "below: -1 -> -2");
    expect_true(oc_worker_child_priority(-127L, OC_WORKER_PRIORITY_BELOW_CALLER) == -128L, "below: -127 -> -128");
    expect_true(oc_worker_child_priority(-128L, OC_WORKER_PRIORITY_BELOW_CALLER) == -128L, "below: -128 stays -128");
    expect_true(oc_worker_child_priority(127L, OC_WORKER_PRIORITY_BELOW_CALLER) == 126L, "below: 127 -> 126");
    /* Interactive chat: exactly the caller's priority, never above it. */
    expect_true(oc_worker_child_priority(0L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == 0L, "same: 0 -> 0");
    expect_true(oc_worker_child_priority(3L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == 3L, "same: 3 -> 3");
    expect_true(oc_worker_child_priority(-5L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == -5L, "same: -5 -> -5");
    expect_true(oc_worker_child_priority(-128L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == -128L, "same: -128 -> -128");
    expect_true(oc_worker_child_priority(127L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == 127L, "same: 127 -> 127");
    /* Out-of-range inputs and unknown policies stay inside Exec's range. */
    expect_true(oc_worker_child_priority(-200L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == -128L, "same: clamp low");
    expect_true(oc_worker_child_priority(300L, OC_WORKER_PRIORITY_SAME_AS_CALLER) == 127L, "same: clamp high");
    expect_true(oc_worker_child_priority(0L, (oc_worker_priority_policy)7) == -1L, "unknown policy acts as below");
}

/* B-W1: the shutdown wait splits its time into rounds and never ends by
 * itself; each completed round is reported exactly once. */
static void test_stop_clock(void)
{
    oc_worker_stop_clock clock;
    unsigned long polls;
    unsigned long reported;
    oc_worker_stop_clock_init(&clock, 250UL);
    reported = 0UL;
    for (polls = 0UL; polls < 124UL; polls++) reported += (unsigned long)oc_worker_stop_clock_advance(&clock, 2UL);
    expect_true(reported == 0UL && clock.rounds == 0UL, "stop clock: 248 ticks, no round yet");
    expect_true(oc_worker_stop_clock_advance(&clock, 2UL) == 1, "stop clock: round at 250 ticks");
    expect_true(clock.rounds == 1UL && clock.in_round == 0UL, "stop clock: one round, nothing carried");
    for (polls = 0UL; polls < 1250UL; polls++) reported += (unsigned long)oc_worker_stop_clock_advance(&clock, 2UL);
    expect_true(reported == 10UL && clock.rounds == 11UL, "stop clock: one report per round");
    /* A long poll completes one round and carries at most one more. */
    oc_worker_stop_clock_init(&clock, 10UL);
    expect_true(oc_worker_stop_clock_advance(&clock, 1000UL) == 1 && clock.rounds == 1UL,
        "stop clock: long poll, one round");
    expect_true(clock.in_round == 9UL, "stop clock: carry clamped");
    expect_true(oc_worker_stop_clock_advance(&clock, 1UL) == 1, "stop clock: carried round");
    /* Edge values. */
    oc_worker_stop_clock_init(&clock, 0UL);
    expect_true(clock.round_ticks == 1UL, "stop clock: 0 acts as 1");
    expect_true(oc_worker_stop_clock_advance(&clock, 1UL) == 1, "stop clock: 1-tick rounds");
    expect_true(oc_worker_stop_clock_advance(&clock, 0UL) == 0, "stop clock: 0 ticks");
    oc_worker_stop_clock_init(&clock, (unsigned long)-1);
    expect_true(oc_worker_stop_clock_advance(&clock, (unsigned long)-2) == 0, "stop clock: no overflow below");
    expect_true(oc_worker_stop_clock_advance(&clock, (unsigned long)-1) == 1, "stop clock: no overflow above");
    expect_true(oc_worker_stop_clock_advance(NULL, 1UL) == 0, "stop clock: NULL");
    oc_worker_stop_clock_init(NULL, 1UL);
}

int main(void)
{
    test_stop_clock();
    test_child_priority();
    test_request_path();
    test_start_and_lifecycle();
    test_reuse_gating();
    test_cancel();
    test_cancel_before_started();
    test_terminate_locally();
    test_invalid_events();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all worker protocol tests passed\n");
    return 0;
}
