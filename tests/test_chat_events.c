#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_events.h"
#include "openclaw/oc_text_ids.h"

/*
 * Characterization of how the chat window reads its worker's events, as
 * worker_observer, session_observer, idle_observer, job_observer,
 * send_done and run_event_observer in src/openclaw_app.c decided inline up
 * to 0.9.18: which handler an event reaches, the status text of a
 * command's progress, what a link change does, and the plan for every
 * command's end (job x outcome x list/restore/refresh/reconnect state).
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static void test_route(void)
{
    const oc_worker_event_kind P = OC_WORKER_EVENT_PROGRESS;
    /* No session: only the connection test's events count. */
    CHECK(oc_ce_route_event(P, 1U, 0, 0, 0UL, 0UL, OC_CHAT_AMIGA_JOB_TEST) == OC_CE_TEST);
    CHECK(oc_ce_route_event(OC_WORKER_EVENT_TERMINAL, 0U, 0, 1, 1UL, 1UL, OC_CHAT_AMIGA_JOB_TEST) ==
        OC_CE_TEST);
    CHECK(oc_ce_route_event(P, 1U, 0, 1, 1UL, 1UL, OC_CHAT_AMIGA_JOB_HISTORY) == OC_CE_IGNORE);
    /* With a session: kind and stage first, whatever command runs. */
    CHECK(oc_ce_route_event(OC_WORKER_EVENT_STARTED, 0U, 1, 1, 5UL, 5UL, 0) == OC_CE_SESSION_STARTED);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_RUN, 1, 1, 5UL, 5UL, 0) == OC_CE_RUN);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_UNREAD, 1, 1, 5UL, 5UL, 0) == OC_CE_UNREAD);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_ACTIVITY, 1, 0, 0UL, 5UL, 0) == OC_CE_ACTIVITY);
    CHECK(oc_ce_route_event(OC_WORKER_EVENT_TERMINAL, OC_CHAT_AMIGA_STAGE_DONE, 1, 1, 5UL, 5UL, 0) ==
        OC_CE_SESSION_END);
    /* The posted command's own progress, by progress_seq. */
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_DONE, 1, 1, 5UL, 5UL, 0) == OC_CE_COMMAND_DONE);
    CHECK(oc_ce_route_event(P, 6U, 1, 1, 5UL, 5UL, 0) == OC_CE_COMMAND);
    /* Idle progress (seq 0), a stale command's progress, or no command. */
    CHECK(oc_ce_route_event(P, 6U, 1, 1, 0UL, 0UL, 0) == OC_CE_IDLE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_DONE, 1, 1, 4UL, 5UL, 0) == OC_CE_IDLE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_DONE, 1, 0, 5UL, 5UL, 0) == OC_CE_IDLE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_TAIL, 1, 0, 0UL, 5UL, 0) == OC_CE_IDLE);
}

static void test_progress(void)
{
    int live;
    const oc_worker_event_kind P = OC_WORKER_EVENT_PROGRESS;
    live = 7;
    CHECK(oc_ce_command_progress(OC_WORKER_EVENT_STARTED, 0U, 0, &live) == MSG_CONNECTING && !live);
    CHECK(oc_ce_command_progress(P, 1U, 0, &live) == MSG_CREDENTIALS_LOADED);
    CHECK(oc_ce_command_progress(P, 2U, 0, &live) == MSG_CONNECTED);
    CHECK(oc_ce_command_progress(P, 3U, 0, &live) == MSG_WAIT_RECEIPT);
    CHECK(oc_ce_command_progress(P, 4U, 0, &live) == 0UL && live);
    CHECK(oc_ce_command_progress(P, 5U, 0, &live) == MSG_WAIT_PAIRING && !live);
    CHECK(oc_ce_command_progress(P, 6U, OC_CHAT_AMIGA_JOB_OLDER, &live) == MSG_LOADING_OLDER);
    CHECK(oc_ce_command_progress(P, 6U, OC_CHAT_AMIGA_JOB_NAVIGATE, &live) == MSG_LOADING_GATEWAY);
    CHECK(oc_ce_command_progress(P, 7U, 0, &live) == MSG_UNREACHABLE_RETRY);
    CHECK(oc_ce_command_progress(P, 0U, 0, &live) == 0UL);
    CHECK(oc_ce_command_progress(P, OC_CHAT_AMIGA_STAGE_TAIL, 0, &live) == 0UL);
    CHECK(oc_ce_command_progress(P, OC_CHAT_AMIGA_STAGE_LINK, 0, &live) == 0UL);
    CHECK(oc_ce_command_progress(OC_WORKER_EVENT_TERMINAL, 1U, 0, &live) == 0UL && !live);
    /* The named generic stages are the worker's literal numbers. */
    CHECK(OC_CHAT_AMIGA_STAGE_CREDENTIALS == 1U && OC_CHAT_AMIGA_STAGE_UNREACHABLE == 7U);
    CHECK(OC_CHAT_AMIGA_STAGE_STREAM == 4U && OC_CHAT_AMIGA_STAGE_TAIL == 8U);
}

static void test_idle(void)
{
    oc_ce_link_plan plan;
    const oc_worker_event_kind P = OC_WORKER_EVENT_PROGRESS;
    CHECK(oc_ce_idle_kind(P, 4U) == OC_CE_IDLE_LIVE);
    CHECK(oc_ce_idle_kind(P, OC_CHAT_AMIGA_STAGE_TAIL) == OC_CE_IDLE_TAIL);
    CHECK(oc_ce_idle_kind(P, OC_CHAT_AMIGA_STAGE_LINK) == OC_CE_IDLE_LINK);
    CHECK(oc_ce_idle_kind(P, 5U) == OC_CE_IDLE_PAIRING);
    CHECK(oc_ce_idle_kind(P, OC_CHAT_AMIGA_STAGE_LIVE) == OC_CE_IDLE_NONE);
    CHECK(oc_ce_idle_kind(P, 6U) == OC_CE_IDLE_NONE);
    CHECK(oc_ce_idle_kind(OC_WORKER_EVENT_STARTED, 4U) == OC_CE_IDLE_NONE);
    CHECK(oc_ce_idle_kind(OC_WORKER_EVENT_TERMINAL, 4U) == OC_CE_IDLE_NONE);
    /* Back after a loss: confirm foreign runs, retry unsent, Ready. */
    oc_ce_plan_link(0, 1UL, 0, &plan);
    CHECK(plan.check_soon && !plan.link_lost && plan.retry_held && !plan.clear_live);
    CHECK(plan.status == OC_CE_LINK_STATUS_READY);
    /* After a stop: Ready, no check. From unknown: nothing to say. */
    oc_ce_plan_link(2, 1UL, 0, &plan);
    CHECK(!plan.check_soon && plan.status == OC_CE_LINK_STATUS_READY);
    oc_ce_plan_link(-1, 1UL, 0, &plan);
    CHECK(!plan.check_soon && plan.retry_held && plan.status == OC_CE_LINK_STATUS_NONE);
    oc_ce_plan_link(1, 1UL, 0, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_NONE);
    /* Down: runs lose events, the live reply gives way. */
    oc_ce_plan_link(1, 0UL, 0, &plan);
    CHECK(plan.link_lost && !plan.retry_held && plan.clear_live);
    CHECK(plan.status == OC_CE_LINK_STATUS_RETRYING);
    oc_ce_plan_link(1, 2UL, 0, &plan);
    CHECK(plan.link_lost && plan.clear_live && plan.status == OC_CE_LINK_STATUS_ERROR);
    /* A command owns the status line and the transcript end. */
    oc_ce_plan_link(0, 1UL, 1, &plan);
    CHECK(plan.check_soon && plan.retry_held && plan.status == OC_CE_LINK_STATUS_NONE);
    oc_ce_plan_link(1, 0UL, 1, &plan);
    CHECK(plan.link_lost && !plan.clear_live && plan.status == OC_CE_LINK_STATUS_NONE);
}

static oc_ce_job_input input_of(int job, oc_worker_outcome outcome)
{
    oc_ce_job_input input;
    memset(&input, 0, sizeof(input));
    input.job = job;
    input.outcome = outcome;
    input.sessions_loaded = 1;
    input.history_pages = 1U;
    return input;
}

static oc_ce_job_plan plan_of(const oc_ce_job_input *input)
{
    oc_ce_job_plan plan;
    memset(&plan, 0x5A, sizeof(plan));
    oc_ce_plan_job(input, &plan);
    return plan;
}

static void test_send_abort(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_SEND, OC_WORKER_OUTCOME_FAILED);
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_SEND_DONE && !plan.merge && !plan.result_marker);
    input.job = OC_CHAT_AMIGA_JOB_ABORT;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_ABORT_DONE && plan.status == OC_CE_STATUS_NONE);
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_TERMINAL, OC_WORKER_OUTCOME_CANCELLED,
        OC_CHAT_SEND_RESULT_ACCEPTED) == OC_CHAT_SEND_RESULT_UNCERTAIN);
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_TERMINAL, OC_WORKER_OUTCOME_CANCELLED,
        OC_CHAT_SEND_RESULT_REJECTED) == OC_CHAT_SEND_RESULT_UNCERTAIN);
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_TERMINAL, OC_WORKER_OUTCOME_CANCELLED,
        OC_CHAT_SEND_RESULT_UNSENT) == OC_CHAT_SEND_RESULT_UNSENT);
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_TERMINAL, OC_WORKER_OUTCOME_CANCELLED,
        OC_CHAT_SEND_RESULT_CANCELLED) == OC_CHAT_SEND_RESULT_CANCELLED);
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_TERMINAL, OC_WORKER_OUTCOME_FAILED,
        OC_CHAT_SEND_RESULT_ACCEPTED) == OC_CHAT_SEND_RESULT_ACCEPTED);
    /* A command's DONE (turned into a terminal event) keeps the result. */
    CHECK(oc_ce_send_result(OC_WORKER_EVENT_PROGRESS, OC_WORKER_OUTCOME_CANCELLED,
        OC_CHAT_SEND_RESULT_ACCEPTED) == OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_ce_run_ends(OC_CHAT_RUN_EVENT_FINAL) && oc_ce_run_ends(OC_CHAT_RUN_EVENT_ABORTED) &&
        oc_ce_run_ends(OC_CHAT_RUN_EVENT_ERROR));
    /* #26 (review A-09): only the Gateway's refusal of sessions.describe
     * lets a restored chat load unchecked. */
    CHECK(oc_ce_describe_skipped(OC_WORKER_OUTCOME_FAILED, 1));
    CHECK(!oc_ce_describe_skipped(OC_WORKER_OUTCOME_FAILED, 0));
    CHECK(!oc_ce_describe_skipped(OC_WORKER_OUTCOME_CANCELLED, 1));
    CHECK(!oc_ce_describe_skipped(OC_WORKER_OUTCOME_CANCELLED, 0));
    CHECK(!oc_ce_describe_skipped(OC_WORKER_OUTCOME_COMPLETED, 0));
    CHECK(!oc_ce_describe_skipped(OC_WORKER_OUTCOME_COMPLETED, 1));
    CHECK(!oc_ce_run_ends(OC_CHAT_RUN_EVENT_ACTIVITY) && !oc_ce_run_ends(OC_CHAT_RUN_EVENT_ACCEPTED) &&
        !oc_ce_run_ends(OC_CHAT_RUN_EVENT_REJECTED));
}

static void test_history_jobs(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_NAVIGATE, OC_WORKER_OUTCOME_COMPLETED);
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_SHOW_HISTORY && plan.merge && !plan.merge_later);
    CHECK(plan.reconnect_reset && plan.status == OC_CE_STATUS_READY && plan.result_marker);
    CHECK(!plan.restore_checked && !plan.refresh_done && !plan.append_error);
    /* NAVIGATE without its roster: the list is missing, said with the
     * roster's error; the history still shows. */
    input.sessions_loaded = 0;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_SHOW_HISTORY && !plan.merge);
    CHECK(plan.status == OC_CE_STATUS_SESSIONS_ERROR && plan.status_id == MSG_READY_LIST_MISSING);
    /* HISTORY reads no roster: Ready. */
    input.job = OC_CHAT_AMIGA_JOB_HISTORY;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_SHOW_HISTORY && plan.status == OC_CE_STATUS_READY);
    /* The automatic refresh after a reply: no RESULT=, REFRESH= instead. */
    input.refreshing_after_send = 1;
    plan = plan_of(&input);
    CHECK(!plan.result_marker && plan.refresh_done && plan.refresh_marker);
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_HISTORY_STALE && plan.status_id == MSG_READY_HISTORY_STALE);
    CHECK(plan.refresh_done && !plan.refresh_marker && !plan.result_marker && !plan.reconnect_reset);
    /* NAVIGATE during a refresh: stale too, but no REFRESH= end. */
    input.job = OC_CHAT_AMIGA_JOB_NAVIGATE;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_HISTORY_STALE && !plan.refresh_done && !plan.result_marker);
    /* Restored chat: checked on a completed load; a missing one opens the
     * main chat and nothing else of the plan applies. */
    input = input_of(OC_CHAT_AMIGA_JOB_NAVIGATE, OC_WORKER_OUTCOME_COMPLETED);
    input.check_restored_chat = 1;
    plan = plan_of(&input);
    CHECK(plan.restore_checked && plan.action == OC_CE_ACTION_SHOW_HISTORY);
    input.restored_chat_missing = 1;
    plan = plan_of(&input);
    CHECK(plan.restore_checked && plan.action == OC_CE_ACTION_RESTORE_FALLBACK);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_RESTORE_LOADING_MAIN);
    CHECK(!plan.merge && !plan.result_marker && !plan.reconnect_reset);
    /* Not checked on failure or for other jobs. */
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(!plan.restore_checked && plan.action != OC_CE_ACTION_RESTORE_FALLBACK);
    input = input_of(OC_CHAT_AMIGA_JOB_SESSIONS, OC_WORKER_OUTCOME_COMPLETED);
    input.check_restored_chat = 1;
    input.restored_chat_missing = 1;
    plan = plan_of(&input);
    CHECK(!plan.restore_checked && plan.action == OC_CE_ACTION_NONE);
}

static void test_older(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_OLDER, OC_WORKER_OUTCOME_COMPLETED);
    input.sessions_loaded = 0;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_SHOW_OLDER && plan.status == OC_CE_STATUS_READY);
    /* Paging keeps the reconnect state and writes no RESULT=. */
    CHECK(!plan.reconnect_reset && !plan.result_marker && !plan.merge);
    input.outcome = OC_WORKER_OUTCOME_CANCELLED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_OLDER_FAILED);
    CHECK(plan.status == OC_CE_STATUS_CANCELLED && plan.status_id == MSG_OLDER_FAILED);
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(plan.status == OC_CE_STATUS_ERROR && plan.status_id == MSG_OLDER_FAILED);
    CHECK(!plan.append_error);
}

static void test_list_jobs(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_SESSIONS, OC_WORKER_OUTCOME_COMPLETED);
    input.sessions_loaded = 0;
    plan = plan_of(&input);
    /* A completed SESSIONS merges even without sessions_loaded. */
    CHECK(plan.merge && !plan.merge_later && plan.status == OC_CE_STATUS_LIST);
    CHECK(plan.action == OC_CE_ACTION_NONE && !plan.more_done);
    input.sessions_view = 1;
    plan = plan_of(&input);
    CHECK(plan.merge && plan.status == OC_CE_STATUS_LIST);
    /* The text follows the merged list. */
    CHECK(oc_ce_list_status(0, 1) == MSG_READY);
    CHECK(oc_ce_list_status(0, 0) == MSG_NO_SESSIONS);
    CHECK(oc_ce_list_status(1, 1) == MSG_ARCHIVE_READONLY);
    CHECK(oc_ce_list_status(1, 0) == MSG_ARCHIVE_EMPTY);
    /* "Weitere laden": a later page; a failure reselects the open chat. */
    input.sessions_more = 1;
    plan = plan_of(&input);
    CHECK(plan.merge && plan.merge_later && plan.more_done && !plan.more_reselect);
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(!plan.merge && plan.more_done && plan.more_reselect);
    /* A failed active list with a roster from before still merges it. */
    input = input_of(OC_CHAT_AMIGA_JOB_SESSIONS, OC_WORKER_OUTCOME_FAILED);
    plan = plan_of(&input);
    CHECK(plan.merge && plan.action == OC_CE_ACTION_FAILED && plan.append_error);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_ERROR);
    /* The archive cannot be listed: an older Gateway refuses it (ok:false). */
    input.sessions_archived = 1;
    input.sessions_loaded = 0;
    input.request_refused = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_ARCHIVE_UNAVAILABLE && !plan.merge);
    CHECK(plan.status == OC_CE_STATUS_ERROR && plan.status_id == MSG_ARCHIVE_NOT_LOADED);
    /* #27 (review A-17): a timeout or lost connection of the archive list
     * is no "archive not available"; it ends like any failed list. */
    input.request_refused = 0;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED && plan.append_error && !plan.merge);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_ERROR);
    /* Unreachable before anything loaded: the usual automatic retry. */
    input.history_pages = 0U;
    input.connect_failed = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RECONNECT);
    input.history_pages = 1U;
    input.connect_failed = 0;
    /* Cancelled, even with a refusal left from before: cancelled. */
    input.outcome = OC_WORKER_OUTCOME_CANCELLED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_CANCELLED && plan.status_id == MSG_CANCELLED);
    input.request_refused = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_CANCELLED);
    /* The active list's refusal stays an ordinary failure. */
    input = input_of(OC_CHAT_AMIGA_JOB_SESSIONS, OC_WORKER_OUTCOME_FAILED);
    input.sessions_loaded = 0;
    input.request_refused = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED);
    /* ARCHIVE: the result first, then merge or only rebuild; no status. */
    input = input_of(OC_CHAT_AMIGA_JOB_ARCHIVE, OC_WORKER_OUTCOME_COMPLETED);
    plan = plan_of(&input);
    CHECK(plan.archive_result && plan.merge && !plan.rebuild_only);
    CHECK(plan.action == OC_CE_ACTION_NONE && plan.status == OC_CE_STATUS_NONE && plan.result_marker);
    CHECK(plan.reconnect_reset);
    input.sessions_loaded = 0;
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(plan.archive_result && !plan.merge && plan.rebuild_only);
    CHECK(plan.action == OC_CE_ACTION_NONE && plan.status == OC_CE_STATUS_NONE && !plan.append_error);
}

static void test_create_rename(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_CREATE, OC_WORKER_OUTCOME_COMPLETED);
    input.created_key = 1;
    plan = plan_of(&input);
    CHECK(plan.adopt_created && !plan.adopt_rebuild && plan.merge);
    CHECK(plan.action == OC_CE_ACTION_NEW_CHAT && plan.status == OC_CE_STATUS_READY);
    input.sessions_loaded = 0;
    plan = plan_of(&input);
    CHECK(plan.adopt_created && plan.adopt_rebuild && !plan.merge && !plan.rebuild_only);
    CHECK(plan.status == OC_CE_STATUS_SESSIONS_ERROR && plan.status_id == MSG_READY_LIST_MISSING);
    /* Without a created key the chat stays, but the new chat still opens. */
    input.created_key = 0;
    plan = plan_of(&input);
    CHECK(!plan.adopt_created && plan.action == OC_CE_ACTION_NEW_CHAT);
    input.outcome = OC_WORKER_OUTCOME_CANCELLED;
    input.created_key = 1;
    plan = plan_of(&input);
    CHECK(!plan.adopt_created && plan.action == OC_CE_ACTION_CANCELLED);
    CHECK(plan.status_id == MSG_CANCELLED && !plan.append_error);
    input = input_of(OC_CHAT_AMIGA_JOB_RENAME, OC_WORKER_OUTCOME_COMPLETED);
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RENAMED && !plan.rename_local && plan.merge);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_RENAMED);
    input.sessions_loaded = 0;
    plan = plan_of(&input);
    CHECK(plan.rename_local && !plan.merge);
    CHECK(plan.status == OC_CE_STATUS_SESSIONS_ERROR && plan.status_id == MSG_RENAMED_LIST_MISSING);
    input.outcome = OC_WORKER_OUTCOME_CANCELLED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_TITLE_BACK && plan.status_id == MSG_RENAME_CANCELLED);
    CHECK(plan.status == OC_CE_STATUS_TEXT);
    input.outcome = OC_WORKER_OUTCOME_FAILED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_TITLE_BACK && plan.status == OC_CE_STATUS_ERROR);
    CHECK(plan.status_id == MSG_RENAME_FAILED);
    /* An outcome that is neither: the generic failure. */
    input.outcome = OC_WORKER_OUTCOME_NONE;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED && plan.append_error);
}

static void test_reconnect(void)
{
    oc_ce_job_input input;
    oc_ce_job_plan plan;
    input = input_of(OC_CHAT_AMIGA_JOB_NAVIGATE, OC_WORKER_OUTCOME_FAILED);
    input.sessions_loaded = 0;
    input.history_pages = 0U;
    input.connect_failed = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RECONNECT && plan.append_error);
    CHECK(plan.status == OC_CE_STATUS_SECONDS && plan.status_id == MSG_RETRY_IN);
    CHECK(plan.result_marker && !plan.reconnect_reset);
    /* The automatic attempt does not repeat the error. */
    input.auto_reconnect = 1;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RECONNECT && !plan.append_error);
    input.job = OC_CHAT_AMIGA_JOB_SESSIONS;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RECONNECT);
    input.job = OC_CHAT_AMIGA_JOB_HISTORY;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_RECONNECT);
    /* Something loaded, a reachable Gateway, or another job: an error. */
    input.job = OC_CHAT_AMIGA_JOB_CREATE;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED);
    input.job = OC_CHAT_AMIGA_JOB_NAVIGATE;
    input.history_pages = 1U;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED && plan.append_error);
    input.history_pages = 0U;
    input.connect_failed = 0;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_FAILED);
    /* A cancelled load is not retried. */
    input.connect_failed = 1;
    input.outcome = OC_WORKER_OUTCOME_CANCELLED;
    plan = plan_of(&input);
    CHECK(plan.action == OC_CE_ACTION_CANCELLED);
}

/* Characterization of idle_observer's guards (up to 0.9.18 inline). */
static void test_idle_plan(void)
{
    const oc_worker_event_kind P = OC_WORKER_EVENT_PROGRESS;
    /* Live text: only idle, only the open chat. */
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_STREAM, 0, 1) == OC_CE_IDLE_ACTION_LIVE);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_STREAM, 0, 0) == OC_CE_IDLE_ACTION_NONE);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_STREAM, 1, 1) == OC_CE_IDLE_ACTION_NONE);
    /* A tail page waits in the worker while a command runs. */
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_TAIL, 0, 0) == OC_CE_IDLE_ACTION_TAIL);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_TAIL, 1, 1) == OC_CE_IDLE_ACTION_NONE);
    /* The link state applies always (the plan keeps the status quiet). */
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_LINK, 1, 0) == OC_CE_IDLE_ACTION_LINK);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_LINK, 0, 0) == OC_CE_IDLE_ACTION_LINK);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_PAIRING, 0, 0) == OC_CE_IDLE_ACTION_PAIRING);
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_PAIRING, 1, 0) == OC_CE_IDLE_ACTION_NONE);
    /* Anything else, and every non-progress kind, does nothing. */
    CHECK(oc_ce_plan_idle(P, OC_CHAT_AMIGA_STAGE_DONE, 0, 1) == OC_CE_IDLE_ACTION_NONE);
    CHECK(oc_ce_plan_idle(P, 0U, 0, 1) == OC_CE_IDLE_ACTION_NONE);
    CHECK(oc_ce_plan_idle(OC_WORKER_EVENT_STARTED, OC_CHAT_AMIGA_STAGE_STREAM, 0, 1) ==
        OC_CE_IDLE_ACTION_NONE);
    CHECK(oc_ce_plan_idle(OC_WORKER_EVENT_TERMINAL, OC_CHAT_AMIGA_STAGE_TAIL, 0, 1) ==
        OC_CE_IDLE_ACTION_NONE);
}

static oc_ce_run_plan run_of(const oc_ce_run_input *input)
{
    oc_ce_run_plan plan;
    memset(&plan, 0x5A, sizeof(plan));
    oc_ce_plan_run(input, &plan);
    return plan;
}

/* Characterization of run_event_observer (up to 0.9.18 inline). */
static void test_run_plan(void)
{
    oc_ce_run_input input;
    oc_ce_run_plan plan;
    memset(&input, 0, sizeof(input));
    /* Ignored by the outbox: an end still ends the own run's activity. */
    input.kind = OC_CHAT_RUN_EVENT_FINAL;
    input.ignored = 1;
    input.visible = 1;
    plan = run_of(&input);
    CHECK(plan.own_end && plan.done && !plan.title_end && !plan.reply_marker);
    CHECK(plan.entry == OC_CE_ENTRY_NONE && plan.status == OC_CE_STATUS_NONE);
    input.kind = OC_CHAT_RUN_EVENT_ACTIVITY;
    plan = run_of(&input);
    CHECK(!plan.own_end && plan.done && !plan.progress);
    input.kind = OC_CHAT_RUN_EVENT_ACCEPTED;
    plan = run_of(&input);
    CHECK(!plan.own_end && plan.done && !plan.title_sent && !plan.adopt_run_id);
    input.ignored = 0;

    /* Activity: status only for the open chat while no command runs. */
    input.kind = OC_CHAT_RUN_EVENT_ACTIVITY;
    input.run_id_fits = 1;
    plan = run_of(&input);
    CHECK(plan.progress && !plan.done && !plan.own_end && !plan.title_sent && !plan.title_end);
    CHECK(!plan.adopt_run_id && plan.status == OC_CE_STATUS_READY);
    CHECK(!plan.clear_live && !plan.reply_marker && !plan.show_transcript);
    input.command_active = 1;
    plan = run_of(&input);
    CHECK(plan.progress && plan.status == OC_CE_STATUS_NONE);
    input.command_active = 0;
    input.visible = 0;
    plan = run_of(&input);
    CHECK(plan.progress && plan.status == OC_CE_STATUS_NONE);

    /* A late ACK: title watch, run id only when it fits. */
    input.kind = OC_CHAT_RUN_EVENT_ACCEPTED;
    input.visible = 1;
    plan = run_of(&input);
    CHECK(plan.progress && plan.title_sent && !plan.title_end && plan.adopt_run_id);
    CHECK(plan.status == OC_CE_STATUS_READY && !plan.reply_marker);
    input.run_id_fits = 0;
    plan = run_of(&input);
    CHECK(plan.progress && plan.title_sent && !plan.adopt_run_id);

    /* The open chat's final: the reply only when the live text is this run's. */
    input.kind = OC_CHAT_RUN_EVENT_FINAL;
    input.live_is_run = 1;
    input.has_response = 1;
    plan = run_of(&input);
    CHECK(plan.own_end && !plan.done && !plan.progress && plan.title_end && !plan.title_sent);
    CHECK(plan.clear_live && plan.entry == OC_CE_ENTRY_REPLY && plan.refresh_after_send);
    CHECK(plan.status == OC_CE_STATUS_READY && plan.show_transcript);
    CHECK(plan.reply_marker && plan.reply_ok);
    input.has_response = 0;
    plan = run_of(&input);
    CHECK(plan.entry == OC_CE_ENTRY_EMPTY_REPLY && plan.refresh_after_send);
    input.live_is_run = 0;
    input.has_response = 1;
    plan = run_of(&input);
    CHECK(plan.entry == OC_CE_ENTRY_NONE && plan.refresh_after_send && plan.clear_live);
    CHECK(plan.show_transcript && plan.reply_ok);
    /* While a command runs it keeps the status line. */
    input.command_active = 1;
    plan = run_of(&input);
    CHECK(plan.status == OC_CE_STATUS_NONE && plan.show_transcript && plan.reply_marker);
    input.command_active = 0;

    /* Aborted and error ends of the open chat. */
    input.kind = OC_CHAT_RUN_EVENT_ABORTED;
    plan = run_of(&input);
    CHECK(plan.own_end && plan.title_end && plan.entry == OC_CE_ENTRY_CANCELLED);
    CHECK(!plan.refresh_after_send && plan.reply_marker && !plan.reply_ok);
    input.kind = OC_CHAT_RUN_EVENT_ERROR;
    input.has_error = 1;
    plan = run_of(&input);
    CHECK(plan.own_end && plan.title_end && plan.entry == OC_CE_ENTRY_ERROR && !plan.reply_ok);
    input.has_error = 0;
    plan = run_of(&input);
    CHECK(plan.entry == OC_CE_ENTRY_GATEWAY_ERROR);
    /* A late refusal is no run end: no own end, no title end, but shown. */
    input.kind = OC_CHAT_RUN_EVENT_REJECTED;
    plan = run_of(&input);
    CHECK(!plan.own_end && !plan.title_end && !plan.title_sent && !plan.progress);
    CHECK(plan.entry == OC_CE_ENTRY_GATEWAY_ERROR && plan.reply_marker && !plan.reply_ok);

    /* Another chat: only a status note, nothing drawn. */
    input.visible = 0;
    input.kind = OC_CHAT_RUN_EVENT_FINAL;
    input.live_is_run = 1;
    plan = run_of(&input);
    CHECK(!plan.clear_live && plan.entry == OC_CE_ENTRY_NONE && !plan.refresh_after_send);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_OTHER_CHAT_REPLY);
    CHECK(!plan.show_transcript && plan.reply_marker && plan.reply_ok);
    input.kind = OC_CHAT_RUN_EVENT_ERROR;
    plan = run_of(&input);
    CHECK(plan.status == OC_CE_STATUS_TEXT && plan.status_id == MSG_OTHER_CHAT_ENDED);
    input.kind = OC_CHAT_RUN_EVENT_REJECTED;
    plan = run_of(&input);
    CHECK(plan.status_id == MSG_OTHER_CHAT_ENDED && plan.reply_marker);
    input.command_active = 1;
    plan = run_of(&input);
    CHECK(plan.status == OC_CE_STATUS_NONE && plan.reply_marker && !plan.show_transcript);
}

static oc_ce_send_plan send_of(oc_chat_send_result result, int visible, int held, int has_error)
{
    oc_ce_send_input input;
    oc_ce_send_plan plan;
    input.result = result;
    input.visible = visible;
    input.held = held;
    input.has_error = has_error;
    memset(&plan, 0x5A, sizeof(plan));
    oc_ce_plan_send(&input, &plan);
    return plan;
}

/* Characterization of send_done (up to 0.9.18 inline). */
static void test_send_plan(void)
{
    oc_ce_send_plan plan;
    /* ACK: the title watch and the outbox poll; nothing in the transcript. */
    plan = send_of(OC_CHAT_SEND_RESULT_ACCEPTED, 1, 0, 1);
    CHECK(plan.title_sent && plan.arm_poll && !plan.clear_live && plan.entry == OC_CE_ENTRY_NONE);
    CHECK(plan.marker == OC_CE_SEND_MARKER_NONE && plan.show_transcript && !plan.hint);
    plan = send_of(OC_CHAT_SEND_RESULT_ACCEPTED, 0, 0, 0);
    CHECK(plan.title_sent && !plan.show_transcript);
    /* Never written: an entry only once the message is held, and shown. */
    plan = send_of(OC_CHAT_SEND_RESULT_UNSENT, 1, 0, 1);
    CHECK(!plan.title_sent && plan.arm_poll && plan.entry == OC_CE_ENTRY_NONE);
    CHECK(plan.marker == OC_CE_SEND_MARKER_ERROR && plan.show_transcript);
    plan = send_of(OC_CHAT_SEND_RESULT_UNSENT, 1, 1, 1);
    CHECK(plan.entry == OC_CE_ENTRY_ERROR);
    plan = send_of(OC_CHAT_SEND_RESULT_UNSENT, 1, 1, 0);
    CHECK(plan.entry == OC_CE_ENTRY_SEND_FAILED);
    plan = send_of(OC_CHAT_SEND_RESULT_UNSENT, 0, 1, 0);
    CHECK(plan.entry == OC_CE_ENTRY_NONE && plan.marker == OC_CE_SEND_MARKER_ERROR);
    CHECK(!plan.show_transcript);
    /* Cancelled: the live reply gives way in the open chat. */
    plan = send_of(OC_CHAT_SEND_RESULT_CANCELLED, 1, 0, 1);
    CHECK(!plan.arm_poll && plan.clear_live && plan.entry == OC_CE_ENTRY_CANCELLED);
    CHECK(plan.marker == OC_CE_SEND_MARKER_CANCELLED && plan.show_transcript);
    plan = send_of(OC_CHAT_SEND_RESULT_CANCELLED, 0, 0, 1);
    CHECK(!plan.clear_live && plan.entry == OC_CE_ENTRY_NONE);
    CHECK(plan.marker == OC_CE_SEND_MARKER_CANCELLED);
    /* Refused or uncertain: the error, the release hint only when uncertain. */
    plan = send_of(OC_CHAT_SEND_RESULT_REJECTED, 1, 0, 0);
    CHECK(plan.entry == OC_CE_ENTRY_REJECTED && !plan.hint && !plan.arm_poll);
    CHECK(plan.marker == OC_CE_SEND_MARKER_ERROR && !plan.clear_live);
    plan = send_of(OC_CHAT_SEND_RESULT_UNCERTAIN, 1, 0, 1);
    CHECK(plan.entry == OC_CE_ENTRY_REJECTED && plan.hint);
    plan = send_of(OC_CHAT_SEND_RESULT_UNCERTAIN, 0, 0, 1);
    CHECK(plan.entry == OC_CE_ENTRY_NONE && !plan.hint && plan.marker == OC_CE_SEND_MARKER_ERROR);
}

/* Characterization of session_ended and test_observer (up to 0.9.18). */
static void test_session_end_and_test(void)
{
    oc_ce_test_detail detail;
    CHECK(oc_ce_plan_session_end(1, OC_WORKER_OUTCOME_FAILED) == OC_CE_SESSION_END_COMMAND);
    CHECK(oc_ce_plan_session_end(1, OC_WORKER_OUTCOME_COMPLETED) == OC_CE_SESSION_END_COMMAND);
    CHECK(oc_ce_plan_session_end(0, OC_WORKER_OUTCOME_FAILED) == OC_CE_SESSION_END_FAILED);
    CHECK(oc_ce_plan_session_end(0, OC_WORKER_OUTCOME_CANCELLED) == OC_CE_SESSION_END_QUIET);
    CHECK(oc_ce_plan_session_end(0, OC_WORKER_OUTCOME_COMPLETED) == OC_CE_SESSION_END_QUIET);
    detail = OC_CE_TEST_DETAIL_ERROR;
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_COMPLETED, 0, &detail) == MSG_TEST_RESULT &&
        detail == OC_CE_TEST_DETAIL_RESPONSE);
    /* A completed answer wins over a time limit noticed meanwhile. */
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_COMPLETED, 1, &detail) == MSG_TEST_RESULT &&
        detail == OC_CE_TEST_DETAIL_RESPONSE);
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_CANCELLED, 1, &detail) == MSG_TEST_TIMEOUT &&
        detail == OC_CE_TEST_DETAIL_NONE);
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_FAILED, 1, &detail) == MSG_TEST_TIMEOUT);
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_CANCELLED, 0, &detail) == MSG_TEST_CANCELLED &&
        detail == OC_CE_TEST_DETAIL_NONE);
    CHECK(oc_ce_test_text(OC_WORKER_OUTCOME_FAILED, 0, &detail) == MSG_TEST_RESULT &&
        detail == OC_CE_TEST_DETAIL_ERROR);
}

/*
 * Edge cases of the routing and the session's end, as worker_observer,
 * session_ended and stop_session in src/openclaw_app.c relied on them up
 * to 0.9.18: events that arrive after the window moved on.
 */
static void test_late_events(void)
{
    const oc_worker_event_kind P = OC_WORKER_EVENT_PROGRESS;
    const oc_worker_event_kind T = OC_WORKER_EVENT_TERMINAL;
    /* After stop_session: whatever the stopped session still reports is
     * dropped, unless the turn now belongs to the connection test. */
    CHECK(oc_ce_route_event(T, 0U, 0, 0, 5UL, 5UL, OC_CHAT_AMIGA_JOB_HISTORY) == OC_CE_IGNORE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_RUN, 0, 0, 0UL, 5UL,
        OC_CHAT_AMIGA_JOB_SEND) == OC_CE_IGNORE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_LINK, 0, 0, 0UL, 5UL,
        OC_CHAT_AMIGA_JOB_TEST) == OC_CE_TEST);
    CHECK(oc_ce_route_event(OC_WORKER_EVENT_STARTED, 0U, 0, 0, 0UL, 0UL,
        OC_CHAT_AMIGA_JOB_TEST) == OC_CE_TEST);
    /* The previous command's DONE after the next one was posted (seq 6):
     * an idle event, never the new command's result. */
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_DONE, 1, 1, 5UL, 6UL, 0) == OC_CE_IDLE);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_LOADING, 1, 1, 5UL, 6UL, 0) == OC_CE_IDLE);
    /* A second DONE of the same command after command_done cleared it. */
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_DONE, 1, 0, 6UL, 6UL, 0) == OC_CE_IDLE);
    /* Run ends, unread replies and activity reach the window even while
     * another command runs and whatever its seq. */
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_RUN, 1, 1, 5UL, 6UL, 0) == OC_CE_RUN);
    CHECK(oc_ce_route_event(P, OC_CHAT_AMIGA_STAGE_UNREAD, 1, 0, 0UL, 6UL, 0) == OC_CE_UNREAD);
    /* The terminal event ends the session first, even with a command. */
    CHECK(oc_ce_route_event(T, 6U, 1, 1, 6UL, 6UL, 0) == OC_CE_SESSION_END);
    CHECK(oc_ce_route_event(T, 0U, 1, 0, 0UL, 6UL, 0) == OC_CE_SESSION_END);
    /* The session ends under a command: the command's result, whatever
     * the outcome; idle, only a failure stops the idle restart. */
    CHECK(oc_ce_plan_session_end(1, OC_WORKER_OUTCOME_CANCELLED) == OC_CE_SESSION_END_COMMAND);
    CHECK(oc_ce_plan_session_end(0, OC_WORKER_OUTCOME_FAILED) == OC_CE_SESSION_END_FAILED);
    /* The link after a stop, after a loss, and twice down in a row. */
    {
        oc_ce_link_plan plan;
        oc_ce_plan_link(-1, 0UL, 0, &plan);
        CHECK(plan.link_lost && plan.clear_live && !plan.check_soon);
        CHECK(plan.status == OC_CE_LINK_STATUS_RETRYING);
        oc_ce_plan_link(0, 0UL, 0, &plan);
        CHECK(plan.link_lost && plan.status == OC_CE_LINK_STATUS_RETRYING);
        oc_ce_plan_link(2, 2UL, 0, &plan);
        CHECK(plan.link_lost && plan.status == OC_CE_LINK_STATUS_ERROR);
        oc_ce_plan_link(2, 1UL, 1, &plan);
        CHECK(!plan.check_soon && plan.retry_held && plan.status == OC_CE_LINK_STATUS_NONE);
    }
}

static oc_ce_idle_start_input idle_free(void)
{
    oc_ce_idle_start_input input;
    memset(&input, 0, sizeof(input));
    input.live_updates = 1;
    return input;
}

/*
 * The worker's life (oc_ce_life) through the sequences start_job,
 * start_session, maybe_start_idle_session, start_test, stop_session and
 * the event handlers of src/openclaw_app.c ran up to 0.9.18.
 */
static void test_life_start(void)
{
    oc_ce_life life;
    oc_ce_idle_start_input idle;
    memset(&life, 0x5A, sizeof(life));
    oc_ce_life_init(&life);
    idle = idle_free();
    CHECK(!oc_ce_life_session_running(&life) && !oc_ce_life_command_active(&life));
    CHECK(!oc_ce_life_link_up(&life) && oc_ce_life_jobs(&life) == 0UL);
    CHECK(oc_ce_life_busy(&life) == OC_CE_ASK_WORKER);
    CHECK(oc_ce_life_can_post(&life, 0) == OC_CE_ASK_WORKER);
    CHECK(oc_ce_life_can_post(&life, 1) == OC_CE_NO);
    CHECK(oc_ce_life_settled(&life) && oc_ce_life_idle_start(&life, &idle));
    /* The worker could not be started: nothing runs, nothing counted. */
    oc_ce_life_user_action(&life);
    oc_ce_life_session_starting(&life);
    CHECK(!oc_ce_life_session_running(&life) && oc_ce_life_jobs(&life) == 0UL);
    CHECK(oc_ce_life_can_post(&life, 0) == OC_CE_ASK_WORKER);
    /* A command starts the session: busy, one job, no second command and
     * no idle start beside it (concurrent starts). */
    oc_ce_life_session_starting(&life);
    oc_ce_life_session_started(&life);
    oc_ce_life_posted(&life);
    CHECK(oc_ce_life_session_running(&life) && oc_ce_life_command_active(&life));
    CHECK(oc_ce_life_jobs(&life) == 1UL && !oc_ce_life_settled(&life));
    CHECK(oc_ce_life_busy(&life) == OC_CE_YES);
    CHECK(oc_ce_life_can_post(&life, 0) == OC_CE_NO);
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    /* Starting again while it runs changes nothing (start_session's
     * early return is the window's; the state stays). */
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_STARTED, 0U, 0UL, 1UL, 0) ==
        OC_CE_SESSION_STARTED);
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_PROGRESS, 6U, 1UL, 1UL, 0) == OC_CE_COMMAND);
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_PROGRESS, OC_CHAT_AMIGA_STAGE_DONE, 1UL, 1UL,
        0) == OC_CE_COMMAND_DONE);
    oc_ce_life_command_done(&life);
    CHECK(oc_ce_life_busy(&life) == OC_CE_NO && oc_ce_life_can_post(&life, 0) == OC_CE_YES);
    CHECK(oc_ce_life_settled(&life));
    /* Its DONE once more (late): idle, never a second result. */
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_PROGRESS, OC_CHAT_AMIGA_STAGE_DONE, 1UL, 1UL,
        0) == OC_CE_IDLE);
    /* The next command on the running session. */
    oc_ce_life_posted(&life);
    CHECK(oc_ce_life_jobs(&life) == 2UL);
    /* The previous command's progress is idle for this one (seq 2). */
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_PROGRESS, OC_CHAT_AMIGA_STAGE_DONE, 1UL, 2UL,
        0) == OC_CE_IDLE);
    /* An idle event while it runs: the link applies, live text waits. */
    CHECK(oc_ce_life_plan_idle(&life, OC_WORKER_EVENT_PROGRESS, 4U, 1) == OC_CE_IDLE_ACTION_NONE);
    oc_ce_life_command_done(&life);
    CHECK(oc_ce_life_plan_idle(&life, OC_WORKER_EVENT_PROGRESS, 4U, 1) == OC_CE_IDLE_ACTION_LIVE);
}

static void test_life_link_and_end(void)
{
    oc_ce_life life;
    oc_ce_link_plan plan;
    oc_ce_idle_start_input idle;
    idle = idle_free();
    oc_ce_life_init(&life);
    oc_ce_life_session_starting(&life);
    oc_ce_life_session_started(&life);
    /* The first link from unknown: nothing to say; up. */
    oc_ce_life_link(&life, 1UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_NONE && !plan.check_soon && oc_ce_life_link_up(&life));
    oc_ce_life_link(&life, 0UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_RETRYING && plan.link_lost && !oc_ce_life_link_up(&life));
    /* Back after the loss: Ready and a check soon. */
    oc_ce_life_link(&life, 1UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_READY && plan.check_soon);
    /* Stopped until the next command, then up again: Ready, no check. */
    oc_ce_life_link(&life, 2UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_ERROR && !oc_ce_life_link_up(&life));
    oc_ce_life_link(&life, 1UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_READY && !plan.check_soon);
    /* While a command runs it owns the status line. */
    oc_ce_life_posted(&life);
    oc_ce_life_link(&life, 0UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_NONE && !plan.clear_live && plan.link_lost);
    /* The session ends under the command: that is the command's end; the
     * idle restart is not stopped. */
    CHECK(oc_ce_life_session_end(&life, OC_WORKER_OUTCOME_FAILED) == OC_CE_SESSION_END_COMMAND);
    CHECK(!oc_ce_life_session_running(&life) && !oc_ce_life_command_active(&life));
    CHECK(!oc_ce_life_link_up(&life) && oc_ce_life_idle_start(&life, &idle));
    /* Its events after the end are dropped. */
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_PROGRESS, OC_CHAT_AMIGA_STAGE_LINK, 0UL, 1UL,
        OC_CHAT_AMIGA_JOB_HISTORY) == OC_CE_IGNORE);
    /* The link of the next session starts unknown again. */
    oc_ce_life_session_starting(&life);
    oc_ce_life_session_started(&life);
    oc_ce_life_link(&life, 1UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_NONE && !plan.check_soon);
    /* An idle failure: no idle restart, also not after a quiet end, until
     * a user action (a command or the connection test). */
    CHECK(oc_ce_life_session_end(&life, OC_WORKER_OUTCOME_FAILED) == OC_CE_SESSION_END_FAILED);
    CHECK(!oc_ce_life_idle_start(&life, &idle) && !oc_ce_life_link_up(&life));
    CHECK(oc_ce_life_session_end(&life, OC_WORKER_OUTCOME_CANCELLED) == OC_CE_SESSION_END_QUIET);
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    /* The failure does not block a user's command. */
    CHECK(oc_ce_life_can_post(&life, 0) == OC_CE_ASK_WORKER);
    oc_ce_life_user_action(&life);
    CHECK(oc_ce_life_idle_start(&life, &idle));
    /* A quiet idle end (closing) never stops the idle restart. */
    oc_ce_life_session_started(&life);
    CHECK(oc_ce_life_session_end(&life, OC_WORKER_OUTCOME_COMPLETED) == OC_CE_SESSION_END_QUIET);
    CHECK(oc_ce_life_idle_start(&life, &idle));
}

static void test_life_stop_and_test(void)
{
    oc_ce_life life;
    oc_ce_link_plan plan;
    oc_ce_idle_start_input idle;
    idle = idle_free();
    oc_ce_life_init(&life);
    oc_ce_life_session_started(&life);
    oc_ce_life_link(&life, 1UL, &plan);
    oc_ce_life_posted(&life);
    /* Stopping (new settings, the test, closing) ends command and link. */
    oc_ce_life_stopped(&life);
    CHECK(!oc_ce_life_session_running(&life) && !oc_ce_life_command_active(&life));
    CHECK(!oc_ce_life_link_up(&life) && oc_ce_life_busy(&life) == OC_CE_ASK_WORKER);
    oc_ce_life_link(&life, 1UL, &plan);
    CHECK(plan.status == OC_CE_LINK_STATUS_NONE);
    oc_ce_life_stopped(&life);
    /* The test: a user action and a counted job, but no session or
     * command; its events route to the test only. */
    oc_ce_life_session_end(&life, OC_WORKER_OUTCOME_FAILED);
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    oc_ce_life_user_action(&life);
    oc_ce_life_test_started(&life);
    CHECK(oc_ce_life_jobs(&life) == 2UL && !oc_ce_life_command_active(&life));
    CHECK(oc_ce_life_busy(&life) == OC_CE_ASK_WORKER);
    CHECK(oc_ce_life_route(&life, OC_WORKER_EVENT_TERMINAL, 0U, 0UL, 1UL,
        OC_CHAT_AMIGA_JOB_TEST) == OC_CE_TEST);
    /* After the test the idle session may resume. */
    CHECK(oc_ce_life_idle_start(&life, &idle));
    /* Stopped twice in a row (Benutzen during a stop): the same state. */
    oc_ce_life_stopped(&life);
    oc_ce_life_stopped(&life);
    CHECK(!oc_ce_life_session_running(&life) && oc_ce_life_jobs(&life) == 2UL);
}

static void test_life_idle_start(void)
{
    oc_ce_life life;
    oc_ce_idle_start_input idle;
    oc_ce_life_init(&life);
    idle = idle_free();
    CHECK(oc_ce_life_idle_start(&life, &idle));
    idle.need_identity = 1;
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    idle = idle_free();
    idle.gateway_missing = 1;
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    idle = idle_free();
    idle.want_quit = 1;
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    /* A scheduled reconnect owns the next start (backoff). */
    idle = idle_free();
    idle.retry_pending = 1;
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    idle = idle_free();
    idle.live_updates = 0;
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    idle = idle_free();
    oc_ce_life_session_started(&life);
    CHECK(!oc_ce_life_idle_start(&life, &idle));
}

static void test_life_refresh(void)
{
    oc_ce_life life;
    oc_ce_idle_start_input idle;
    oc_ce_job_plan plan;
    idle = idle_free();
    oc_ce_life_init(&life);
    CHECK(!oc_ce_life_refresh_begin(&life) && !oc_ce_life_refreshing(&life));
    /* A reply ended: refresh wanted; the idle session and AUTOQUIT wait. */
    oc_ce_life_refresh_wanted(&life);
    CHECK(oc_ce_life_refresh_due(&life) && !oc_ce_life_settled(&life));
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    /* Another chat opened before the worker was free: forgotten. */
    oc_ce_life_refresh_forget(&life);
    CHECK(!oc_ce_life_refresh_due(&life) && oc_ce_life_settled(&life));
    /* Taken by the free worker once; a second take finds nothing. */
    oc_ce_life_refresh_wanted(&life);
    oc_ce_life_refresh_wanted(&life);
    CHECK(oc_ce_life_refresh_begin(&life));
    CHECK(!oc_ce_life_refresh_due(&life) && oc_ce_life_refreshing(&life));
    CHECK(!oc_ce_life_refresh_begin(&life) && !oc_ce_life_settled(&life));
    CHECK(!oc_ce_life_idle_start(&life, &idle));
    /* HISTORY could not be posted: given up. */
    oc_ce_life_refresh_not_started(&life);
    CHECK(!oc_ce_life_refreshing(&life) && oc_ce_life_settled(&life));
    /* It ends with its plan: done, stale, or not this command's. */
    memset(&plan, 0, sizeof(plan));
    oc_ce_life_refresh_wanted(&life);
    (void)oc_ce_life_refresh_begin(&life);
    plan.action = OC_CE_ACTION_SHOW_OLDER;
    oc_ce_life_job_finished(&life, &plan);
    CHECK(oc_ce_life_refreshing(&life));
    plan.refresh_done = 1;
    oc_ce_life_job_finished(&life, &plan);
    CHECK(!oc_ce_life_refreshing(&life));
    oc_ce_life_refresh_wanted(&life);
    (void)oc_ce_life_refresh_begin(&life);
    plan.refresh_done = 0;
    plan.action = OC_CE_ACTION_HISTORY_STALE;
    oc_ce_life_job_finished(&life, &plan);
    CHECK(!oc_ce_life_refreshing(&life));
    /* A reply arriving while the refresh runs is refreshed again later. */
    oc_ce_life_refresh_wanted(&life);
    (void)oc_ce_life_refresh_begin(&life);
    oc_ce_life_refresh_wanted(&life);
    CHECK(oc_ce_life_refresh_due(&life) && oc_ce_life_refreshing(&life));
    /* A command while a refresh is due is not settled. */
    oc_ce_life_init(&life);
    oc_ce_life_session_started(&life);
    oc_ce_life_posted(&life);
    CHECK(!oc_ce_life_settled(&life));
}

int main(void)
{
    test_route();
    test_late_events();
    test_progress();
    test_idle();
    test_send_abort();
    test_history_jobs();
    test_older();
    test_list_jobs();
    test_create_rename();
    test_reconnect();
    test_idle_plan();
    test_run_plan();
    test_send_plan();
    test_session_end_and_test();
    test_life_start();
    test_life_link_and_end();
    test_life_stop_and_test();
    test_life_idle_start();
    test_life_refresh();
    if (failures != 0U) {
        printf("test_chat_events: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_events: all %u checks passed\n", checks);
    return 0;
}
