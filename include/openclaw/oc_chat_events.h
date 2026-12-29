#ifndef OPENCLAW_OC_CHAT_EVENTS_H
#define OPENCLAW_OC_CHAT_EVENTS_H

#include "openclaw/oc_chat_jobs.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_worker.h"

/*
 * How the chat window reads its worker's events (platform-free).
 *
 * The worker (oc_chat_amiga.h) runs a persistent session: one posted
 * command at a time, plus idle events (live output, tail pages, link
 * state) and events of any chat (run ends, unread replies, other clients'
 * activity). Each event is routed once (oc_ce_route_event); a command's
 * progress becomes a status text (oc_ce_command_progress); a link change
 * becomes a link plan; and a command's end becomes a job plan
 * (oc_ce_plan_job): which list to merge, what the transcript shows, and
 * which status text to set, in the order the window applies them.
 *
 * The window carries a plan out with its own state (transcript, sidebar,
 * status line, timer); nothing here touches them. tests/test_chat_events.c
 * pins the rules.
 */

/* --- Routing ------------------------------------------------------------ */

typedef enum oc_ce_route {
    OC_CE_IGNORE = 0,
    /* Without a session only the Einstellungen test uses the worker. */
    OC_CE_TEST = 1,
    /* The session's worker started (shows "connecting" while a command
     * waits for it). */
    OC_CE_SESSION_STARTED = 2,
    /* A tracked run's event (STAGE_RUN), any chat, any time. */
    OC_CE_RUN = 3,
    /* A visible reply arrived somewhere (STAGE_UNREAD). */
    OC_CE_UNREAD = 4,
    /* Another client's run, or the idle activity check (STAGE_ACTIVITY). */
    OC_CE_ACTIVITY = 5,
    /* The session itself ended (terminal event). */
    OC_CE_SESSION_END = 6,
    /* The posted command finished (STAGE_DONE of its progress_seq). */
    OC_CE_COMMAND_DONE = 7,
    /* Progress of the posted command. */
    OC_CE_COMMAND = 8,
    /* Idle events (live output, tail pages, link state, pairing). */
    OC_CE_IDLE = 9
} oc_ce_route;

oc_ce_route oc_ce_route_event(oc_worker_event_kind kind, unsigned int stage, int session_running,
    int command_active, unsigned long progress_seq, unsigned long command_seq, int job);

/* --- A command's progress ----------------------------------------------- */

/*
 * The status text (MSG_ id) of a command's STARTED or PROGRESS event; 0
 * for none. *live is set for live output (STAGE_STREAM), which the window
 * draws only for the open chat (and then shows MSG_RECEIVING).
 */
unsigned long oc_ce_command_progress(oc_worker_event_kind kind, unsigned int stage, int job,
    int *live);

/* --- Idle events -------------------------------------------------------- */

typedef enum oc_ce_idle {
    OC_CE_IDLE_NONE = 0,
    OC_CE_IDLE_LIVE = 1,
    OC_CE_IDLE_TAIL = 2,
    OC_CE_IDLE_LINK = 3,
    OC_CE_IDLE_PAIRING = 4
} oc_ce_idle;

oc_ce_idle oc_ce_idle_kind(oc_worker_event_kind kind, unsigned int stage);

typedef enum oc_ce_idle_action {
    OC_CE_IDLE_ACTION_NONE = 0,
    /* Draw the open chat's live text, then MSG_RECEIVING. */
    OC_CE_IDLE_ACTION_LIVE = 1,
    /* Merge the tail page, then set_ready_status. */
    OC_CE_IDLE_ACTION_TAIL = 2,
    /* The link plan (oc_ce_plan_link). */
    OC_CE_IDLE_ACTION_LINK = 3,
    /* MSG_WAIT_PAIRING in the status line. */
    OC_CE_IDLE_ACTION_PAIRING = 4
} oc_ce_idle_action;

/*
 * What an idle event does. While a command is posted it owns the status
 * line and the transcript end: live text, tail pages and the pairing note
 * are left alone (a tail page the window does not take stays due in the
 * worker); a link change always applies. live_open: turn.live_session_key
 * is the open chat (only its live text is drawn).
 */
oc_ce_idle_action oc_ce_plan_idle(oc_worker_event_kind kind, unsigned int stage,
    int command_active, int live_open);

typedef enum oc_ce_link_status {
    OC_CE_LINK_STATUS_NONE = 0,
    /* set_ready_status (the open chat's send state, else Ready). */
    OC_CE_LINK_STATUS_READY = 1,
    /* MSG_READY_RETRYING. */
    OC_CE_LINK_STATUS_RETRYING = 2,
    /* MSG_READY_LINK with the worker's error. */
    OC_CE_LINK_STATUS_ERROR = 3
} oc_ce_link_status;

typedef struct oc_ce_link_plan {
    /* Back after a loss: confirm other clients' runs again soon. */
    int check_soon;
    /* Not authenticated: acknowledged runs may lose events, foreign
     * activity is unknown. */
    int link_lost;
    /* Authenticated: never-written messages may be tried again. */
    int retry_held;
    /* Without a command: the live reply gives way (link not up). */
    int clear_live;
    oc_ce_link_status status;
} oc_ce_link_plan;

/* STAGE_LINK: previous and detail are link states (-1 unknown, 0 down or
 * retrying, 1 authenticated, 2 stopped until the next command). */
void oc_ce_plan_link(int previous, unsigned long detail, int command_active, oc_ce_link_plan *plan);

/* --- A command's end ---------------------------------------------------- */

typedef struct oc_ce_job_input {
    int job;
    oc_worker_outcome outcome;
    /* turn.check_restored_chat / restored_chat_missing. */
    int check_restored_chat;
    int restored_chat_missing;
    /* turn.created_key is not empty. */
    int created_key;
    /* turn.sessions_loaded / sessions_view / sessions_archived. */
    int sessions_loaded;
    int sessions_view;
    int sessions_archived;
    /* The window asked for a "Weitere laden" page. */
    int sessions_more;
    /* The automatic history refresh after a reply (at the event's start). */
    int refreshing_after_send;
    /* Pages of the open chat's history loaded so far. */
    unsigned int history_pages;
    /* turn.connect_failed: the Gateway could not be reached at all. */
    int connect_failed;
    /* turn.request_refused: the Gateway answered the last request ok:false
     * (not a timeout, lost connection, or cancellation). */
    int request_refused;
    /* This command was the automatic reconnect attempt. */
    int auto_reconnect;
} oc_ce_job_input;

typedef enum oc_ce_action {
    OC_CE_ACTION_NONE = 0,
    /* SEND and ABORT end at the Gateway's answer; the window's send/abort
     * handling applies, nothing below. */
    OC_CE_ACTION_SEND_DONE,
    OC_CE_ACTION_ABORT_DONE,
    /* The restored chat no longer exists: open the main chat instead;
     * the rest of the plan does not apply. */
    OC_CE_ACTION_RESTORE_FALLBACK,
    /* OLDER: the older page goes above the history / paging failed. */
    OC_CE_ACTION_SHOW_OLDER,
    OC_CE_ACTION_OLDER_FAILED,
    /* HISTORY/NAVIGATE: the newest page becomes the transcript. */
    OC_CE_ACTION_SHOW_HISTORY,
    /* CREATE: the new chat opens empty. */
    OC_CE_ACTION_NEW_CHAT,
    /* RENAME confirmed (rename_local: the list was not reloaded). */
    OC_CE_ACTION_RENAMED,
    /* SESSIONS of the archive failed: no archive on this Gateway. */
    OC_CE_ACTION_ARCHIVE_UNAVAILABLE,
    /* RENAME cancelled or failed: the title field shows the old name. */
    OC_CE_ACTION_TITLE_BACK,
    /* Any other cancelled command: "Cancelled." in the transcript. */
    OC_CE_ACTION_CANCELLED,
    /* The automatic refresh after a reply failed. */
    OC_CE_ACTION_HISTORY_STALE,
    /* Nothing loaded and the Gateway unreachable: try again by itself. */
    OC_CE_ACTION_RECONNECT,
    /* Any other failure: the error in the transcript. */
    OC_CE_ACTION_FAILED
} oc_ce_action;

typedef enum oc_ce_status {
    OC_CE_STATUS_NONE = 0,
    /* oc_text(status_id). */
    OC_CE_STATUS_TEXT,
    /* set_ready_status. */
    OC_CE_STATUS_READY,
    /* status_id with turn.error (native) as %s. */
    OC_CE_STATUS_ERROR,
    /* status_id with turn.sessions_error (native) as %s. */
    OC_CE_STATUS_SESSIONS_ERROR,
    /* status_id with MSG_CANCELLED_LOWER as %s. */
    OC_CE_STATUS_CANCELLED,
    /* status_id with the reconnect delay in seconds as %s. */
    OC_CE_STATUS_SECONDS,
    /* A list was read: oc_ce_list_status once it was merged. */
    OC_CE_STATUS_LIST
} oc_ce_status;

typedef struct oc_ce_job_plan {
    oc_ce_action action;
    /* In this order before the action: */
    /* A completed NAVIGATE/HISTORY settles the restored-chat check. */
    int restore_checked;
    /* CREATE: the created chat becomes the open one (and, when the list
     * was not reloaded, the tree is rebuilt for it at once). */
    int adopt_created;
    int adopt_rebuild;
    /* ARCHIVE: the patch result leaves or stays in its list. */
    int archive_result;
    /* The roster the worker read joins its list (merge_later: a "Weitere
     * laden" page), then the tree is rebuilt; or only the rebuild. */
    int merge;
    int merge_later;
    int rebuild_only;
    /* A "Weitere laden" request ended (reselect: it failed). */
    int more_done;
    int more_reselect;
    /* A completed command (not OLDER) ends the reconnect backoff. */
    int reconnect_reset;
    /* The action's details. */
    int rename_local;
    int append_error;
    /* The status line, after the action. */
    oc_ce_status status;
    unsigned long status_id;
    /* After the status: */
    /* RESULT= proof marker (not for page loads or the automatic refresh). */
    int result_marker;
    /* The automatic refresh ended (refresh_marker: REFRESH= proof). */
    int refresh_done;
    int refresh_marker;
} oc_ce_job_plan;

void oc_ce_plan_job(const oc_ce_job_input *input, oc_ce_job_plan *plan);
/* The status text (MSG_ id) after a list was read and merged: the
 * archive is read-only or empty; the active list is ready or empty. */
unsigned long oc_ce_list_status(int archive_view, int has_rows);

/* --- Own runs ------------------------------------------------------------- */

/* A run event that ends the run. */
int oc_ce_run_ends(oc_chat_run_event_kind kind);

/*
 * The sessions.describe check before a restored chat's history (worker):
 * 1 when its outcome lets the history load unchecked, which is only the
 * Gateway's refusal of the request (an older Gateway without the method,
 * review A-09). A missing chat is an answer (session null), not a refusal;
 * a timeout, lost connection, or cancellation still ends the job.
 */
int oc_ce_describe_skipped(oc_worker_outcome outcome, int refused);
/* The SEND command's result as the outbox takes it: when the session ended
 * under it (terminal CANCELLED), a written message is uncertain. */
oc_chat_send_result oc_ce_send_result(oc_worker_event_kind kind, oc_worker_outcome outcome,
    oc_chat_send_result reported);

/* A transcript entry a plan adds (speaker and text). */
typedef enum oc_ce_entry {
    OC_CE_ENTRY_NONE = 0,
    /* Assistant: turn.response (UTF-8). */
    OC_CE_ENTRY_REPLY,
    /* Assistant: MSG_EMPTY_REPLY. */
    OC_CE_ENTRY_EMPTY_REPLY,
    /* OpenClaw: MSG_CANCELLED_DOT. */
    OC_CE_ENTRY_CANCELLED,
    /* OpenClaw: the worker's error (UTF-8; run_event_error for a run
     * event, turn.error for a SEND). */
    OC_CE_ENTRY_ERROR,
    /* OpenClaw: MSG_ERR_GATEWAY. */
    OC_CE_ENTRY_GATEWAY_ERROR,
    /* OpenClaw: MSG_SEND_FAILED. */
    OC_CE_ENTRY_SEND_FAILED,
    /* OpenClaw: turn.error, else MSG_GATEWAY_REJECTED (UTF-8); with the
     * plan's hint MSG_QUEUE_RELEASE_HINT after a space. */
    OC_CE_ENTRY_REJECTED
} oc_ce_entry;

/* A tracked run's event (STAGE_RUN), after the outbox took it. */
typedef struct oc_ce_run_input {
    oc_chat_run_event_kind kind;
    /* The outbox ignored it: released, stale, or a duplicate end. */
    int ignored;
    /* The run's chat is the open chat. */
    int visible;
    int command_active;
    /* turn.live_session_key is the run's chat: turn.response is its reply. */
    int live_is_run;
    /* turn.response is not empty. */
    int has_response;
    /* turn.run_event_error is not empty. */
    int has_error;
    /* A late ACK named its outbox slot, and turn.run_id is set and fits. */
    int run_id_fits;
} oc_ce_run_input;

/*
 * The window applies the plan in this order: own_end (the end of an own
 * run never shows it as foreign activity, even when the outbox ignores
 * it); then nothing more when done; the title watch (title_sent on a late
 * ACK, title_end on a run end); for progress (ACTIVITY, ACCEPTED) only the
 * run id, the status and the controls; otherwise clear_live, the entry,
 * refresh_after_send, the status, show_transcript, the RESULT= reply
 * marker (ok: turn.response, else run_event_error), the controls and the
 * AUTOQUIT check.
 */
typedef struct oc_ce_run_plan {
    int own_end;
    int done;
    int title_sent;
    int title_end;
    int progress;
    int adopt_run_id;
    int clear_live;
    oc_ce_entry entry;
    int refresh_after_send;
    /* NONE, READY (set_ready_status) or TEXT (status_id). */
    oc_ce_status status;
    unsigned long status_id;
    int show_transcript;
    int reply_marker;
    int reply_ok;
} oc_ce_run_plan;

void oc_ce_plan_run(const oc_ce_run_input *input, oc_ce_run_plan *plan);

/* The SEND command's end, after the outbox took its result. */
typedef struct oc_ce_send_input {
    oc_chat_send_result result;
    /* The message's chat is the open chat. */
    int visible;
    /* The outbox now holds the message (never written, Gateway unreachable). */
    int held;
    /* turn.error is not empty. */
    int has_error;
} oc_ce_send_input;

typedef enum oc_ce_send_marker {
    OC_CE_SEND_MARKER_NONE = 0,
    /* RESULT= not ok with turn.error. */
    OC_CE_SEND_MARKER_ERROR,
    /* RESULT= not ok with MSG_CANCELLED. */
    OC_CE_SEND_MARKER_CANCELLED
} oc_ce_send_marker;

/* In this order: title_sent (accepted: an unnamed chat's title watch
 * starts), arm_poll (the outbox poll), clear_live, the entry (hint: the
 * release hint follows), the RESULT= marker, show_transcript. */
typedef struct oc_ce_send_plan {
    int title_sent;
    int arm_poll;
    int clear_live;
    oc_ce_entry entry;
    int hint;
    oc_ce_send_marker marker;
    int show_transcript;
} oc_ce_send_plan;

void oc_ce_plan_send(const oc_ce_send_input *input, oc_ce_send_plan *plan);

/* --- The session's end and the connection test ---------------------------- */

typedef enum oc_ce_session_end {
    /* A command was posted: its result is the session's end. */
    OC_CE_SESSION_END_COMMAND = 0,
    /* Idle and failed: no idle restart until the next user action;
     * MSG_READY_LINK_ENDED with turn.error. */
    OC_CE_SESSION_END_FAILED = 1,
    /* Idle and closed or cancelled: the live reply gives way, nothing else. */
    OC_CE_SESSION_END_QUIET = 2
} oc_ce_session_end;

/* Before this, the window forgets the link, foreign activity and the
 * outbox's acknowledged runs (the worker's run table is gone). An idle
 * end clears the live reply (FAILED and QUIET). */
oc_ce_session_end oc_ce_plan_session_end(int command_active, oc_worker_outcome outcome);

typedef enum oc_ce_test_detail {
    OC_CE_TEST_DETAIL_NONE = 0,
    /* turn.response (native) as %s. */
    OC_CE_TEST_DETAIL_RESPONSE = 1,
    /* turn.error (native) as %s. */
    OC_CE_TEST_DETAIL_ERROR = 2
} oc_ce_test_detail;

/* The Einstellungen connection test's result text (MSG_ id) and its %s:
 * a completed test reports the Gateway's answer; the window's time limit
 * wins over a cancel; any other end reports the error. */
unsigned long oc_ce_test_text(oc_worker_outcome outcome, int timed_out, oc_ce_test_detail *detail);

/* --- The worker's life as the window sees it ------------------------------ */

/*
 * The persistent chat session and its commands (oc_chat_amiga.h): the
 * worker that owns the Gateway connection runs while session_running; one
 * posted command at a time (command_active). session_failed stops the
 * idle restart after the session ended with an error, until the next
 * user action (a command or the connection test). link_state is the
 * worker's last reported link state (-1 unknown, 0 down or retrying,
 * 1 authenticated, 2 stopped). After a reply the open chat's history is
 * refreshed once (refresh_after_send wanted, refreshing_after_send
 * running); jobs counts the workers' jobs started (proof hook).
 *
 * The window owns the worker, the timer and the clock; it reports what
 * happened and asks these functions what it may do. The reconnect and the
 * test limit are oc_chat_retry and oc_chat_test_limit (oc_chat_timer.h).
 * The fields are private to src/oc_chat_events.c; the struct is public
 * so that the window can embed it.
 */
typedef struct oc_ce_life {
    int session_running;
    int command_active;
    int session_failed;
    int link_state;
    int refresh_after_send;
    int refreshing_after_send;
    unsigned long jobs;
} oc_ce_life;

void oc_ce_life_init(oc_ce_life *life);

int oc_ce_life_session_running(const oc_ce_life *life);
int oc_ce_life_command_active(const oc_ce_life *life);
/* The session is up and authenticated (the idle activity check reads). */
int oc_ce_life_link_up(const oc_ce_life *life);
unsigned long oc_ce_life_jobs(const oc_ce_life *life);

typedef enum oc_ce_ask {
    OC_CE_NO = 0,
    OC_CE_YES = 1,
    /* Depends on whether the worker finished: a one-shot worker (the
     * connection test) or a closing session may still run. The window
     * asks only then, since asking may end a lost worker locally. */
    OC_CE_ASK_WORKER = 2
} oc_ce_ask;

/*
 * Busy: a posted command has not finished (YES), the session is idle (NO),
 * or no session runs and the answer is whether a worker still runs. The
 * idle session never blocks input.
 */
oc_ce_ask oc_ce_life_busy(const oc_ce_life *life);
/* Whether a command may be posted now: never while one runs or without
 * an identity; with a running session yes; else once the last worker
 * finished (ASK_WORKER). */
oc_ce_ask oc_ce_life_can_post(const oc_ce_life *life, int need_identity);

typedef struct oc_ce_idle_start_input {
    int need_identity;
    int gateway_missing;
    int want_quit;
    /* An automatic reconnect is scheduled (oc_chat_retry_pending). */
    int retry_pending;
    int live_updates;
} oc_ce_idle_start_input;

/*
 * Whether the idle session should start (live updates keep an idle
 * window's session listening): not while one runs, without an identity
 * or address, after a failed session until the next user action, while
 * closing, while a reconnect is scheduled, with live updates off, or
 * while the history refresh after a reply is due or runs. 1 means: start
 * it once the last worker finished (the window asks that last).
 */
int oc_ce_life_idle_start(const oc_ce_life *life, const oc_ce_idle_start_input *input);

/* --- Transitions the window reports, in its order ------------------------- */

/* A user action (a command or the connection test) lifts the stop after
 * a failed session. */
void oc_ce_life_user_action(oc_ce_life *life);
/* The session worker is about to start (its link is unknown), and it
 * started. */
void oc_ce_life_session_starting(oc_ce_life *life);
void oc_ce_life_session_started(oc_ce_life *life);
/* The command was posted (counted). */
void oc_ce_life_posted(oc_ce_life *life);
/* The connection test's worker started (counted; no session). */
void oc_ce_life_test_started(oc_ce_life *life);
/* The session was stopped and its worker has finished. */
void oc_ce_life_stopped(oc_ce_life *life);

/* Routes a worker event (oc_ce_route_event) by this state. */
oc_ce_route oc_ce_life_route(const oc_ce_life *life, oc_worker_event_kind kind, unsigned int stage,
    unsigned long progress_seq, unsigned long command_seq, int job);
/* What an idle event does (oc_ce_plan_idle) while a command is or is not
 * posted. */
oc_ce_idle_action oc_ce_life_plan_idle(const oc_ce_life *life, oc_worker_event_kind kind,
    unsigned int stage, int live_open);
/* STAGE_LINK: the new link state is kept; the plan (oc_ce_plan_link)
 * compares it with the previous one. */
void oc_ce_life_link(oc_ce_life *life, unsigned long detail, oc_ce_link_plan *plan);
/* STAGE_DONE of the posted command: no command any more. */
void oc_ce_life_command_done(oc_ce_life *life);
/*
 * The session's terminal event (oc_ce_plan_session_end): no session, link
 * unknown; under a command the command ended with it; an idle failure
 * stops the idle restart until the next user action.
 */
oc_ce_session_end oc_ce_life_session_end(oc_ce_life *life, oc_worker_outcome outcome);

/* --- The history refresh after a reply ------------------------------------ */

/* A run plan asked for it (oc_ce_run_plan.refresh_after_send). */
void oc_ce_life_refresh_wanted(oc_ce_life *life);
/* Another chat opened: the old chat's refresh is not wanted any more. */
void oc_ce_life_refresh_forget(oc_ce_life *life);
/* Due (wanted): controls stay locked, older pages and the idle session
 * wait. */
int oc_ce_life_refresh_due(const oc_ce_life *life);
/* The refresh is running (oc_ce_job_input.refreshing_after_send). */
int oc_ce_life_refreshing(const oc_ce_life *life);
/* The free worker takes a due refresh: 1 when it was due (now running;
 * the window posts HISTORY). */
int oc_ce_life_refresh_begin(oc_ce_life *life);
/* The HISTORY command could not be posted: the refresh is given up. */
void oc_ce_life_refresh_not_started(oc_ce_life *life);
/* A command's plan ended (oc_ce_plan_job): a stale or completed refresh
 * is no longer running. */
void oc_ce_life_job_finished(oc_ce_life *life, const oc_ce_job_plan *plan);
/* Nothing left for AUTOQUIT to wait for in this state: no refresh due or
 * running, no command posted (the outbox is the window's to ask). */
int oc_ce_life_settled(const oc_ce_life *life);

#endif
