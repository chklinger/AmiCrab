#ifndef OPENCLAW_OC_CHAT_JOBS_H
#define OPENCLAW_OC_CHAT_JOBS_H

/*
 * The chat worker's jobs and progress stages, as the window and the worker
 * (oc_chat_amiga.h) share them. Platform-free, so the window's event rules
 * (oc_chat_events.h) are host-tested against the same values.
 */

typedef enum oc_chat_amiga_job {
    OC_CHAT_AMIGA_JOB_SEND = 0,
    OC_CHAT_AMIGA_JOB_HISTORY = 1,
    OC_CHAT_AMIGA_JOB_SESSIONS = 2,
    /*
     * The sidebar's session switch on one connection: sessions.list (the
     * roster refresh) and then chat.history of config.session_key. A roster
     * failure is reported in sessions_error and does not stop the history.
     */
    OC_CHAT_AMIGA_JOB_NAVIGATE = 3,
    /*
     * sessions.create with a fresh client key, then sessions.list on the
     * same connection. create_parent names the parent of an intentional
     * child (sidebar context menu); empty creates an independent root
     * (sidebar +). The key's agent follows the parent, else the open chat.
     * created_key holds the Gateway's key; the roster outcome is reported
     * like NAVIGATE's.
     */
    OC_CHAT_AMIGA_JOB_CREATE = 4,
    /*
     * The next older chat.history page of config.session_key, from
     * page_offset (the previous page's nextOffset). HISTORY and NAVIGATE
     * load the newest page.
     */
    OC_CHAT_AMIGA_JOB_OLDER = 5,
    /*
     * Keeps config.session_key current while the window is otherwise idle:
     * sessions.messages.subscribe, then every message and run end of any
     * client (the macOS app, Control UI, channels) makes the worker load the
     * newest page and hand it over with progress stage
     * OC_CHAT_AMIGA_STAGE_TAIL; live output of foreign runs arrives as stage
     * 4 like a send's. Starting with tail_dirty or a newer Gateway tail than
     * known_newest_seq loads the page at once. The job reconnects after a
     * lost connection and ends only when cancelled (the window needs the
     * worker for another job) or when authentication is refused.
     */
    OC_CHAT_AMIGA_JOB_WATCH = 6,
    /*
     * Reachability test of the Einstellungen window: connects to
     * test_host:test_port, requires the Gateway's connect.challenge, and
     * closes. It needs no identity or credentials and never pairs, so the
     * edited (not yet applied) address can be tested safely.
     */
    OC_CHAT_AMIGA_JOB_TEST = 7,
    /* sessions.patch(label), followed by a fresh sessions.list roster. */
    OC_CHAT_AMIGA_JOB_RENAME = 8,
    /*
     * chat.abort for abort_session_key + abort_run_id (Abbrechen of an
     * acknowledged run, or the user's release of an uncertain one with
     * abort_forget set: the worker then stops routing that run's events).
     */
    OC_CHAT_AMIGA_JOB_ABORT = 9,
    /*
     * sessions.patch archived:true (patch_archived 1) or archived:false
     * (0) for exactly patch_key, guarded by patch_session_id and
     * patch_lifecycle (oc_build_sessions_archive_request); never a delete.
     * COMPLETED means the Gateway confirmed the change. Then the first page
     * of the list the action came from (active after archive, archived
     * after restore) is read again on the same connection; its outcome is
     * reported like NAVIGATE's (sessions_loaded, sessions_view). Not
     * repeated on a fresh connection: a mutation is sent at most once.
     */
    OC_CHAT_AMIGA_JOB_ARCHIVE = 10,
    OC_CHAT_AMIGA_JOB_DESCRIBE = 11 /* internal request, not a window job */
} oc_chat_amiga_job;

/* Generic progress stages of a command (detail as noted). */
/* Credentials loaded. */
#define OC_CHAT_AMIGA_STAGE_CREDENTIALS 1U
/* Connected (a fresh connection, not a reused one). */
#define OC_CHAT_AMIGA_STAGE_CONNECTED 2U
/* SEND: written, waiting for the Gateway's receipt. */
#define OC_CHAT_AMIGA_STAGE_RECEIPT 3U
/* Live output of the open chat's run: response, live_session_key. */
#define OC_CHAT_AMIGA_STAGE_STREAM 4U
/* Waiting for the pairing to be approved (detail = attempt). */
#define OC_CHAT_AMIGA_STAGE_PAIRING 5U
/* Loading a history page or the roster. */
#define OC_CHAT_AMIGA_STAGE_LOADING 6U
/* The Gateway is unreachable; retrying (detail = attempt). */
#define OC_CHAT_AMIGA_STAGE_UNREACHABLE 7U

/* Session: one command finished (detail = oc_worker_outcome). */
#define OC_CHAT_AMIGA_STAGE_DONE 10U
/* Session: link state while idle (0 down/retrying, 1 authenticated,
 * 2 stopped until the next command; error says why). */
#define OC_CHAT_AMIGA_STAGE_LINK 11U

/* Session: a tracked run's event (detail = oc_chat_run_event_kind);
 * run_event_key/run_event_id/run_event_error are valid while it is handled.
 * For the open chat's FINAL, response holds the reply text. */
#define OC_CHAT_AMIGA_STAGE_RUN 12U

/* Session: a visible reply arrived in unread_key, any chat, any client
 * (detail = its report number, also in unread_seq; unread_tracked = one of
 * this worker's runs). Idle or during any command; sent when the frame is
 * received, so it precedes the run's STAGE_RUN end. See oc_chat_unread.h. */
#define OC_CHAT_AMIGA_STAGE_UNREAD 13U

/* Session: another client's run of any chat (oc_chat_activity.h), idle or
 * during any command. detail = oc_chat_run_signal_kind for activity_key +
 * activity_run (valid while it is handled; each increments activity_seq),
 * 0: the connection closed and every foreign fact is unknown, or the
 * result of an idle activity check (activity_check_seq): ROSTER with the
 * active roster's first page in sessions[]/session_count and its stamp in
 * sessions_activity_seq, valid while it is handled; CHECK_FAILED. */
#define OC_CHAT_AMIGA_STAGE_ACTIVITY 14U
#define OC_CHAT_AMIGA_ACTIVITY_ROSTER 3UL
#define OC_CHAT_AMIGA_ACTIVITY_CHECK_FAILED 4UL

/* Progress stages beyond the generic ones (1-7). */
/* WATCH: page and page_text hold the newest page until this stage is
 * acknowledged; the window merges it and sets page_merged. */
#define OC_CHAT_AMIGA_STAGE_TAIL 8U
/* WATCH: subscribed and listening (detail 1), or reconnecting (detail 0). */
#define OC_CHAT_AMIGA_STAGE_LIVE 9U

#endif
