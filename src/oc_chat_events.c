#include <string.h>

#include "openclaw/oc_chat_events.h"
#include "openclaw/oc_text_ids.h"

oc_ce_route oc_ce_route_event(oc_worker_event_kind kind, unsigned int stage, int session_running,
    int command_active, unsigned long progress_seq, unsigned long command_seq, int job)
{
    if (!session_running) return job == OC_CHAT_AMIGA_JOB_TEST ? OC_CE_TEST : OC_CE_IGNORE;
    if (kind == OC_WORKER_EVENT_STARTED) return OC_CE_SESSION_STARTED;
    if (kind == OC_WORKER_EVENT_PROGRESS && stage == OC_CHAT_AMIGA_STAGE_RUN) return OC_CE_RUN;
    if (kind == OC_WORKER_EVENT_PROGRESS && stage == OC_CHAT_AMIGA_STAGE_UNREAD) return OC_CE_UNREAD;
    if (kind == OC_WORKER_EVENT_PROGRESS && stage == OC_CHAT_AMIGA_STAGE_ACTIVITY)
        return OC_CE_ACTIVITY;
    if (kind == OC_WORKER_EVENT_TERMINAL) return OC_CE_SESSION_END;
    /* progress_seq names the command a progress event belongs to; 0 is idle. */
    if (command_active && progress_seq != 0UL && progress_seq == command_seq)
        return stage == OC_CHAT_AMIGA_STAGE_DONE ? OC_CE_COMMAND_DONE : OC_CE_COMMAND;
    return OC_CE_IDLE;
}

unsigned long oc_ce_command_progress(oc_worker_event_kind kind, unsigned int stage, int job,
    int *live)
{
    *live = 0;
    if (kind == OC_WORKER_EVENT_STARTED) return MSG_CONNECTING;
    if (kind != OC_WORKER_EVENT_PROGRESS) return 0UL;
    switch (stage) {
    case OC_CHAT_AMIGA_STAGE_CREDENTIALS:
        return MSG_CREDENTIALS_LOADED;
    case OC_CHAT_AMIGA_STAGE_CONNECTED:
        return MSG_CONNECTED;
    case OC_CHAT_AMIGA_STAGE_RECEIPT:
        return MSG_WAIT_RECEIPT;
    case OC_CHAT_AMIGA_STAGE_STREAM:
        *live = 1;
        return 0UL;
    case OC_CHAT_AMIGA_STAGE_PAIRING:
        return MSG_WAIT_PAIRING;
    case OC_CHAT_AMIGA_STAGE_LOADING:
        return job == OC_CHAT_AMIGA_JOB_OLDER ? MSG_LOADING_OLDER : MSG_LOADING_GATEWAY;
    case OC_CHAT_AMIGA_STAGE_UNREACHABLE:
        return MSG_UNREACHABLE_RETRY;
    default:
        return 0UL;
    }
}

oc_ce_idle oc_ce_idle_kind(oc_worker_event_kind kind, unsigned int stage)
{
    if (kind != OC_WORKER_EVENT_PROGRESS) return OC_CE_IDLE_NONE;
    if (stage == OC_CHAT_AMIGA_STAGE_STREAM) return OC_CE_IDLE_LIVE;
    if (stage == OC_CHAT_AMIGA_STAGE_TAIL) return OC_CE_IDLE_TAIL;
    if (stage == OC_CHAT_AMIGA_STAGE_LINK) return OC_CE_IDLE_LINK;
    if (stage == OC_CHAT_AMIGA_STAGE_PAIRING) return OC_CE_IDLE_PAIRING;
    return OC_CE_IDLE_NONE;
}

void oc_ce_plan_link(int previous, unsigned long detail, int command_active, oc_ce_link_plan *plan)
{
    plan->check_soon = detail == 1UL && previous == 0;
    plan->link_lost = detail != 1UL;
    plan->retry_held = detail == 1UL;
    plan->clear_live = 0;
    plan->status = OC_CE_LINK_STATUS_NONE;
    /* While a command runs, it owns the status line and the transcript end. */
    if (command_active) return;
    if (detail == 1UL) {
        if (previous == 0 || previous == 2) plan->status = OC_CE_LINK_STATUS_READY;
        return;
    }
    plan->clear_live = 1;
    plan->status = detail == 0UL ? OC_CE_LINK_STATUS_RETRYING : OC_CE_LINK_STATUS_ERROR;
}

static void status(oc_ce_job_plan *plan, oc_ce_status kind, unsigned long id)
{
    plan->status = kind;
    plan->status_id = id;
}

void oc_ce_plan_job(const oc_ce_job_input *input, oc_ce_job_plan *plan)
{
    int ok;
    int job;
    memset(plan, 0, sizeof(*plan));
    job = input->job;
    /* 0.9.3: a SEND ends at the ACK; its reply arrives as run events. */
    if (job == OC_CHAT_AMIGA_JOB_SEND) {
        plan->action = OC_CE_ACTION_SEND_DONE;
        return;
    }
    if (job == OC_CHAT_AMIGA_JOB_ABORT) {
        plan->action = OC_CE_ACTION_ABORT_DONE;
        return;
    }
    ok = input->outcome == OC_WORKER_OUTCOME_COMPLETED;
    if (input->check_restored_chat && ok &&
            (job == OC_CHAT_AMIGA_JOB_NAVIGATE || job == OC_CHAT_AMIGA_JOB_HISTORY)) {
        plan->restore_checked = 1;
        if (input->restored_chat_missing) {
            plan->action = OC_CE_ACTION_RESTORE_FALLBACK;
            status(plan, OC_CE_STATUS_TEXT, MSG_RESTORE_LOADING_MAIN);
            return;
        }
    }
    /* A created thread becomes current before the tree is rebuilt. */
    if (job == OC_CHAT_AMIGA_JOB_CREATE && ok && input->created_key) {
        plan->adopt_created = 1;
        plan->adopt_rebuild = !input->sessions_loaded;
    }
    /* A confirmed archive/restore leaves its list before the reload is
     * merged (a first page keeps earlier rows it does not contain). */
    if (job == OC_CHAT_AMIGA_JOB_ARCHIVE) plan->archive_result = 1;
    /* A refreshed roster is kept even when the history request failed. */
    if (input->sessions_loaded || (job == OC_CHAT_AMIGA_JOB_SESSIONS && ok)) {
        plan->merge = 1;
        plan->merge_later = job == OC_CHAT_AMIGA_JOB_SESSIONS && input->sessions_more;
    } else if (job == OC_CHAT_AMIGA_JOB_ARCHIVE) {
        plan->rebuild_only = 1;
    }
    if (job == OC_CHAT_AMIGA_JOB_SESSIONS && input->sessions_more) {
        plan->more_done = 1;
        plan->more_reselect = !ok;
    }
    if (job == OC_CHAT_AMIGA_JOB_OLDER) {
        /* Paging never adds output at the bottom, so the view stays. */
        if (ok) {
            plan->action = OC_CE_ACTION_SHOW_OLDER;
            status(plan, OC_CE_STATUS_READY, 0UL);
        } else {
            plan->action = OC_CE_ACTION_OLDER_FAILED;
            status(plan, input->outcome == OC_WORKER_OUTCOME_CANCELLED ? OC_CE_STATUS_CANCELLED
                : OC_CE_STATUS_ERROR, MSG_OLDER_FAILED);
        }
    } else if (ok) {
        plan->reconnect_reset = 1;
        if (job == OC_CHAT_AMIGA_JOB_HISTORY || job == OC_CHAT_AMIGA_JOB_NAVIGATE) {
            plan->action = OC_CE_ACTION_SHOW_HISTORY;
            if (job == OC_CHAT_AMIGA_JOB_NAVIGATE && !input->sessions_loaded)
                status(plan, OC_CE_STATUS_SESSIONS_ERROR, MSG_READY_LIST_MISSING);
            else
                status(plan, OC_CE_STATUS_READY, 0UL);
        } else if (job == OC_CHAT_AMIGA_JOB_CREATE) {
            /* Like macOS, the new thread opens empty and ready for input. */
            plan->action = OC_CE_ACTION_NEW_CHAT;
            if (input->sessions_loaded) status(plan, OC_CE_STATUS_READY, 0UL);
            else status(plan, OC_CE_STATUS_SESSIONS_ERROR, MSG_READY_LIST_MISSING);
        } else if (job == OC_CHAT_AMIGA_JOB_ARCHIVE) {
            /* The archive result reported it. */
        } else if (job == OC_CHAT_AMIGA_JOB_SESSIONS) {
            /* The text depends on the merged list (oc_ce_list_status). */
            status(plan, OC_CE_STATUS_LIST, 0UL);
        } else if (job == OC_CHAT_AMIGA_JOB_RENAME) {
            plan->action = OC_CE_ACTION_RENAMED;
            plan->rename_local = !input->sessions_loaded;
            if (input->sessions_loaded) status(plan, OC_CE_STATUS_TEXT, MSG_RENAMED);
            else status(plan, OC_CE_STATUS_SESSIONS_ERROR, MSG_RENAMED_LIST_MISSING);
        }
    } else if (job == OC_CHAT_AMIGA_JOB_ARCHIVE) {
        /* Refused, failed, or cancelled: the archive result reported it
         * and nothing left the list. */
    } else if (job == OC_CHAT_AMIGA_JOB_SESSIONS && input->sessions_archived &&
            input->outcome == OC_WORKER_OUTCOME_FAILED && input->request_refused) {
        /* No archive list: an older Gateway rejects "archived" in
         * sessions.list. Nothing is simulated. Only that refusal counts; a
         * timeout, lost connection, or cancellation of the archive list
         * ends like any list's (review A-17). */
        plan->action = OC_CE_ACTION_ARCHIVE_UNAVAILABLE;
        status(plan, OC_CE_STATUS_ERROR, MSG_ARCHIVE_NOT_LOADED);
    } else if (input->outcome == OC_WORKER_OUTCOME_CANCELLED && job == OC_CHAT_AMIGA_JOB_RENAME) {
        plan->action = OC_CE_ACTION_TITLE_BACK;
        status(plan, OC_CE_STATUS_TEXT, MSG_RENAME_CANCELLED);
    } else if (input->outcome == OC_WORKER_OUTCOME_FAILED && job == OC_CHAT_AMIGA_JOB_RENAME) {
        plan->action = OC_CE_ACTION_TITLE_BACK;
        status(plan, OC_CE_STATUS_ERROR, MSG_RENAME_FAILED);
    } else if (input->outcome == OC_WORKER_OUTCOME_CANCELLED) {
        plan->action = OC_CE_ACTION_CANCELLED;
        status(plan, OC_CE_STATUS_TEXT, MSG_CANCELLED);
    } else if (input->refreshing_after_send) {
        plan->action = OC_CE_ACTION_HISTORY_STALE;
        status(plan, OC_CE_STATUS_TEXT, MSG_READY_HISTORY_STALE);
    } else if (input->history_pages == 0U && input->connect_failed &&
            (job == OC_CHAT_AMIGA_JOB_NAVIGATE || job == OC_CHAT_AMIGA_JOB_SESSIONS ||
             job == OC_CHAT_AMIGA_JOB_HISTORY)) {
        /* Nothing loaded yet (typically right after boot): keep trying by
         * itself instead of waiting for user input; the error is shown
         * once, not for every automatic attempt. */
        plan->action = OC_CE_ACTION_RECONNECT;
        plan->append_error = !input->auto_reconnect;
        status(plan, OC_CE_STATUS_SECONDS, MSG_RETRY_IN);
    } else {
        plan->action = OC_CE_ACTION_FAILED;
        plan->append_error = 1;
        status(plan, OC_CE_STATUS_TEXT, MSG_ERROR);
    }
    /* Page loads have their own PAGED marker. */
    plan->result_marker = !input->refreshing_after_send && job != OC_CHAT_AMIGA_JOB_OLDER;
    if (job == OC_CHAT_AMIGA_JOB_HISTORY && input->refreshing_after_send) {
        plan->refresh_done = 1;
        plan->refresh_marker = ok;
    }
}

unsigned long oc_ce_list_status(int archive_view, int has_rows)
{
    if (archive_view) return has_rows ? MSG_ARCHIVE_READONLY : MSG_ARCHIVE_EMPTY;
    return has_rows ? MSG_READY : MSG_NO_SESSIONS;
}

int oc_ce_describe_skipped(oc_worker_outcome outcome, int refused)
{
    return outcome == OC_WORKER_OUTCOME_FAILED && refused;
}

int oc_ce_run_ends(oc_chat_run_event_kind kind)
{
    return kind == OC_CHAT_RUN_EVENT_FINAL || kind == OC_CHAT_RUN_EVENT_ABORTED ||
        kind == OC_CHAT_RUN_EVENT_ERROR;
}

oc_chat_send_result oc_ce_send_result(oc_worker_event_kind kind, oc_worker_outcome outcome,
    oc_chat_send_result reported)
{
    /* The session ended under the command: the worker's result stands, but
     * a written message stays unknown. */
    if (kind == OC_WORKER_EVENT_TERMINAL && outcome == OC_WORKER_OUTCOME_CANCELLED &&
        reported != OC_CHAT_SEND_RESULT_CANCELLED && reported != OC_CHAT_SEND_RESULT_UNSENT)
        return OC_CHAT_SEND_RESULT_UNCERTAIN;
    return reported;
}

oc_ce_idle_action oc_ce_plan_idle(oc_worker_event_kind kind, unsigned int stage,
    int command_active, int live_open)
{
    switch (oc_ce_idle_kind(kind, stage)) {
    case OC_CE_IDLE_LIVE:
        /* Only the open chat's live text is drawn. */
        if (command_active || !live_open) return OC_CE_IDLE_ACTION_NONE;
        return OC_CE_IDLE_ACTION_LIVE;
    case OC_CE_IDLE_TAIL:
        return command_active ? OC_CE_IDLE_ACTION_NONE : OC_CE_IDLE_ACTION_TAIL;
    case OC_CE_IDLE_LINK:
        return OC_CE_IDLE_ACTION_LINK;
    case OC_CE_IDLE_PAIRING:
        return command_active ? OC_CE_IDLE_ACTION_NONE : OC_CE_IDLE_ACTION_PAIRING;
    case OC_CE_IDLE_NONE:
        break;
    }
    return OC_CE_IDLE_ACTION_NONE;
}

void oc_ce_plan_run(const oc_ce_run_input *input, oc_ce_run_plan *plan)
{
    oc_chat_run_event_kind kind;
    memset(plan, 0, sizeof(*plan));
    kind = input->kind;
    /* A late frame of an ended own run never shows it as a foreign run. */
    plan->own_end = oc_ce_run_ends(kind);
    /* Released, stale, or a duplicate end: nothing of ours any more. */
    if (input->ignored) {
        plan->done = 1;
        return;
    }
    /* A late ACK starts the title watch like a timely one; the end of the
     * acknowledged run is when the Gateway's title is normally saved. */
    if (kind == OC_CHAT_RUN_EVENT_ACCEPTED) plan->title_sent = 1;
    else if (oc_ce_run_ends(kind)) plan->title_end = 1;
    if (kind == OC_CHAT_RUN_EVENT_ACTIVITY || kind == OC_CHAT_RUN_EVENT_ACCEPTED) {
        plan->progress = 1;
        plan->adopt_run_id = kind == OC_CHAT_RUN_EVENT_ACCEPTED && input->run_id_fits;
        if (input->visible && !input->command_active) plan->status = OC_CE_STATUS_READY;
        return;
    }
    if (input->visible) {
        plan->clear_live = 1;
        if (kind == OC_CHAT_RUN_EVENT_FINAL) {
            /* turn.response is this reply only when the worker says so. */
            if (input->live_is_run)
                plan->entry = input->has_response ? OC_CE_ENTRY_REPLY : OC_CE_ENTRY_EMPTY_REPLY;
            plan->refresh_after_send = 1;
        } else if (kind == OC_CHAT_RUN_EVENT_ABORTED) {
            plan->entry = OC_CE_ENTRY_CANCELLED;
        } else {
            plan->entry = input->has_error ? OC_CE_ENTRY_ERROR : OC_CE_ENTRY_GATEWAY_ERROR;
        }
        if (!input->command_active) plan->status = OC_CE_STATUS_READY;
        /* The queued messages of the chat (if any) are no longer behind it. */
        plan->show_transcript = 1;
    } else if (!input->command_active) {
        plan->status = OC_CE_STATUS_TEXT;
        plan->status_id = kind == OC_CHAT_RUN_EVENT_FINAL ? MSG_OTHER_CHAT_REPLY
            : MSG_OTHER_CHAT_ENDED;
    }
    plan->reply_marker = 1;
    plan->reply_ok = kind == OC_CHAT_RUN_EVENT_FINAL;
}

void oc_ce_plan_send(const oc_ce_send_input *input, oc_ce_send_plan *plan)
{
    memset(plan, 0, sizeof(*plan));
    switch (input->result) {
    case OC_CHAT_SEND_RESULT_ACCEPTED:
        /* An unnamed chat gets the Gateway's automatic title now. */
        plan->title_sent = 1;
        plan->arm_poll = 1;
        break;
    case OC_CHAT_SEND_RESULT_UNSENT:
        /* Nothing left the Amiga; it is tried again a little later. */
        plan->arm_poll = 1;
        if (input->visible && input->held)
            plan->entry = input->has_error ? OC_CE_ENTRY_ERROR : OC_CE_ENTRY_SEND_FAILED;
        plan->marker = OC_CE_SEND_MARKER_ERROR;
        break;
    case OC_CHAT_SEND_RESULT_CANCELLED:
        if (input->visible) {
            plan->clear_live = 1;
            plan->entry = OC_CE_ENTRY_CANCELLED;
        }
        plan->marker = OC_CE_SEND_MARKER_CANCELLED;
        break;
    default:
        if (input->visible) {
            plan->entry = OC_CE_ENTRY_REJECTED;
            plan->hint = input->result == OC_CHAT_SEND_RESULT_UNCERTAIN;
        }
        plan->marker = OC_CE_SEND_MARKER_ERROR;
        break;
    }
    plan->show_transcript = input->visible;
}

oc_ce_session_end oc_ce_plan_session_end(int command_active, oc_worker_outcome outcome)
{
    if (command_active) return OC_CE_SESSION_END_COMMAND;
    return outcome == OC_WORKER_OUTCOME_FAILED ? OC_CE_SESSION_END_FAILED : OC_CE_SESSION_END_QUIET;
}

unsigned long oc_ce_test_text(oc_worker_outcome outcome, int timed_out, oc_ce_test_detail *detail)
{
    *detail = OC_CE_TEST_DETAIL_NONE;
    if (outcome == OC_WORKER_OUTCOME_COMPLETED) {
        *detail = OC_CE_TEST_DETAIL_RESPONSE;
        return MSG_TEST_RESULT;
    }
    if (timed_out) return MSG_TEST_TIMEOUT;
    if (outcome == OC_WORKER_OUTCOME_CANCELLED) return MSG_TEST_CANCELLED;
    *detail = OC_CE_TEST_DETAIL_ERROR;
    return MSG_TEST_RESULT;
}

void oc_ce_life_init(oc_ce_life *life)
{
    memset(life, 0, sizeof(*life));
    life->link_state = -1;
}

int oc_ce_life_session_running(const oc_ce_life *life)
{
    return life->session_running;
}

int oc_ce_life_command_active(const oc_ce_life *life)
{
    return life->command_active;
}

int oc_ce_life_link_up(const oc_ce_life *life)
{
    return life->session_running && life->link_state == 1;
}

unsigned long oc_ce_life_jobs(const oc_ce_life *life)
{
    return life->jobs;
}

oc_ce_ask oc_ce_life_busy(const oc_ce_life *life)
{
    if (life->command_active) return OC_CE_YES;
    return life->session_running ? OC_CE_NO : OC_CE_ASK_WORKER;
}

oc_ce_ask oc_ce_life_can_post(const oc_ce_life *life, int need_identity)
{
    if (life->command_active || need_identity) return OC_CE_NO;
    return life->session_running ? OC_CE_YES : OC_CE_ASK_WORKER;
}

int oc_ce_life_idle_start(const oc_ce_life *life, const oc_ce_idle_start_input *input)
{
    return !life->session_running && !input->need_identity && !input->gateway_missing &&
        !life->session_failed && !input->want_quit && !input->retry_pending &&
        input->live_updates && !life->refresh_after_send && !life->refreshing_after_send;
}

void oc_ce_life_user_action(oc_ce_life *life)
{
    life->session_failed = 0;
}

void oc_ce_life_session_starting(oc_ce_life *life)
{
    life->link_state = -1;
}

void oc_ce_life_session_started(oc_ce_life *life)
{
    life->session_running = 1;
}

void oc_ce_life_posted(oc_ce_life *life)
{
    life->command_active = 1;
    life->jobs++;
}

void oc_ce_life_test_started(oc_ce_life *life)
{
    life->jobs++;
}

void oc_ce_life_stopped(oc_ce_life *life)
{
    life->session_running = 0;
    life->command_active = 0;
    life->link_state = -1;
}

oc_ce_route oc_ce_life_route(const oc_ce_life *life, oc_worker_event_kind kind, unsigned int stage,
    unsigned long progress_seq, unsigned long command_seq, int job)
{
    return oc_ce_route_event(kind, stage, life->session_running, life->command_active,
        progress_seq, command_seq, job);
}

oc_ce_idle_action oc_ce_life_plan_idle(const oc_ce_life *life, oc_worker_event_kind kind,
    unsigned int stage, int live_open)
{
    return oc_ce_plan_idle(kind, stage, life->command_active, live_open);
}

void oc_ce_life_link(oc_ce_life *life, unsigned long detail, oc_ce_link_plan *plan)
{
    int previous;
    previous = life->link_state;
    life->link_state = (int)detail;
    oc_ce_plan_link(previous, detail, life->command_active, plan);
}

void oc_ce_life_command_done(oc_ce_life *life)
{
    life->command_active = 0;
}

oc_ce_session_end oc_ce_life_session_end(oc_ce_life *life, oc_worker_outcome outcome)
{
    oc_ce_session_end end;
    end = oc_ce_plan_session_end(life->command_active, outcome);
    life->session_running = 0;
    life->link_state = -1;
    if (end == OC_CE_SESSION_END_COMMAND) life->command_active = 0;
    else if (end == OC_CE_SESSION_END_FAILED) life->session_failed = 1;
    return end;
}

void oc_ce_life_refresh_wanted(oc_ce_life *life)
{
    life->refresh_after_send = 1;
}

void oc_ce_life_refresh_forget(oc_ce_life *life)
{
    life->refresh_after_send = 0;
}

int oc_ce_life_refresh_due(const oc_ce_life *life)
{
    return life->refresh_after_send;
}

int oc_ce_life_refreshing(const oc_ce_life *life)
{
    return life->refreshing_after_send;
}

int oc_ce_life_refresh_begin(oc_ce_life *life)
{
    if (!life->refresh_after_send) return 0;
    life->refresh_after_send = 0;
    life->refreshing_after_send = 1;
    return 1;
}

void oc_ce_life_refresh_not_started(oc_ce_life *life)
{
    life->refreshing_after_send = 0;
}

void oc_ce_life_job_finished(oc_ce_life *life, const oc_ce_job_plan *plan)
{
    if (plan->action == OC_CE_ACTION_HISTORY_STALE || plan->refresh_done)
        life->refreshing_after_send = 0;
}

int oc_ce_life_settled(const oc_ce_life *life)
{
    return !life->refresh_after_send && !life->refreshing_after_send && !life->command_active;
}
