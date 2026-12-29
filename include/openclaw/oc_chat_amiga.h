#ifndef OPENCLAW_OC_CHAT_AMIGA_H
#define OPENCLAW_OC_CHAT_AMIGA_H

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_chat_jobs.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_device_name.h"
#include "openclaw/oc_tls.h"
#include "openclaw/oc_worker_amiga.h"

#define OC_CHAT_AMIGA_MESSAGE_CAPACITY 4096U
/* Live reply text of a send job (UTF-8); larger content is cut and flagged.
 * History pages use page_text instead and have no fixed display limit. */
#define OC_CHAT_AMIGA_RESPONSE_CAPACITY 49152U
#define OC_CHAT_AMIGA_ERROR_CAPACITY 256U
/* Hardware-bounded roster. The Mac asks for 200; this client can retain 64. */
/* One sessions.list page; keeps each response within Amiga RAM. */
#define OC_CHAT_AMIGA_SESSIONS_PAGE 64U
#define OC_CHAT_AMIGA_ENTROPY_BYTES 32U


/*
 * Persistent session (turn.session_mode = 1): one worker process for the
 * window's lifetime owns the authenticated WebSocket and runs every SEND,
 * HISTORY, SESSIONS, NAVIGATE, CREATE, OLDER, and RENAME as a command on
 * it. The worker alone opens bsdsocket.library and AmiSSL (their bases are
 * task-private), so no other task ever touches the socket.
 *
 * Command protocol (the window is the only writer of the inputs):
 * - Only while no command is active (command_seq == done_seq), the window
 *   fills job, message, config.session_key/history_limit, page_offset,
 *   sessions_offset, rename_label, known_newest_seq, live_updates, entropy,
 *   then increments command_seq inside Forbid()/Permit().
 * - The worker copies the inputs when it picks the command up, runs it on
 *   the open connection (connecting first when needed), sets done_seq, and
 *   reports the result as progress OC_CHAT_AMIGA_STAGE_DONE (detail = the
 *   oc_worker_outcome, command_code = the code). It waits for that
 *   acknowledgement; the window reads every result field only then.
 * - Every progress event carries progress_seq: the command it belongs to,
 *   or 0 for idle events (live output, tail pages, link state).
 * - Abort: abort_seq = command_seq ends just that command (a SEND sends
 *   chat.abort); the connection stays. oc_amiga_worker_cancel ends the
 *   whole session (window closing, new settings).
 * - page_text belongs to the worker: it is valid while the window handles
 *   the DONE or TAIL event and freed by the worker after the ack.
 * - A chat.send is written at most once; see oc_chat_link.h.
 * - SEND (0.9.3) ends with the Gateway's acknowledgement, not with the
 *   reply: send_session_key/send_run_id name the message (any chat, not
 *   only the visible one), send_result reports an oc_chat_send_result, and
 *   run_id the Gateway's run id. The ACK wait is bounded by
 *   OC_CHAT_OUTBOX_ACK_TIMEOUT_S; a written send is never written again.
 *   The run is then tracked by session key + run id, and its events reach
 *   the window as OC_CHAT_AMIGA_STAGE_RUN whatever the worker does (idle,
 *   another command, another chat open), including a late ACK or refusal.
 * - Live output of a tracked or foreign run of the open chat arrives as
 *   stage 4 with live_session_key naming that chat; other chats' output
 *   is never put into response.
 * The session ends with a terminal event only on cancellation or when the
 * identity or credentials cannot be loaded at all.
 */

/* oc_chat_amiga_config: see oc_chat_config.h. */

/*
 * One worker job. The window task fills config, job, message, and (when the
 * input-event collector is ready) entropy before starting the worker, and
 * reads the result fields only after the terminal event.
 */
typedef struct oc_chat_amiga_turn {
    oc_chat_amiga_config config;
    oc_chat_amiga_job job;
    unsigned char entropy[OC_CHAT_AMIGA_ENTROPY_BYTES];
    int has_entropy;
    char message[OC_CHAT_AMIGA_MESSAGE_CAPACITY];
    char response[OC_CHAT_AMIGA_RESPONSE_CAPACITY];
    int response_truncated;
    unsigned int history_count;
    /* OLDER jobs: the Gateway offset of the requested page. */
    unsigned long page_offset;
    /*
     * HISTORY, NAVIGATE, and OLDER results: the decoded page and its UTF-8
     * text, allocated by the worker with AllocVec. The window task owns and
     * frees page_text after the terminal event.
     */
    oc_chat_history_page page;
    char *page_text;
    /* Requests needed for the page (more than one after an overflow). */
    unsigned int page_attempts;
    /* WATCH input: the newest message seq the window holds (0 = none). */
    unsigned long known_newest_seq;
    /*
     * Set by any job that saw (and could not apply) an event that changed
     * the session's transcript, e.g. a foreign message arriving while an
     * older page was requested; also set by the window to make WATCH start
     * with a tail refresh. WATCH clears it once the refresh is merged.
     */
    int tail_dirty;
    /* WATCH: the window merged the page handed over at STAGE_TAIL. */
    int page_merged;
    /* WATCH input: seconds to wait before connecting, so a reader paging
     * back does not reconnect between pages (cancelling the wait is free). */
    unsigned int watch_delay;
    /* WATCH proof counters: tail pages handed over, event gaps, lost events. */
    unsigned long live_refreshes;
    unsigned long live_gaps;
    unsigned long live_lost;
    oc_chat_session_entry sessions[OC_CHAT_AMIGA_SESSIONS_PAGE];
    unsigned int session_count;
    /* SESSIONS input: Gateway row offset of the page (0 = first page). */
    unsigned long sessions_offset;
    /* SESSIONS input: 1 lists archived sessions (the sidebar's Archiv). */
    int sessions_archived;
    /* Result: the list sessions[] holds, 0 active, 1 archived. The window
     * merges it only into that list's roster. */
    int sessions_view;
    /* CREATE input: parent key of a child, "" for an independent root. */
    char create_parent[OC_CHAT_SESSION_CAPACITY];
    /* ARCHIVE input: the exact target and its incarnation. */
    char patch_key[OC_CHAT_SESSION_CAPACITY];
    char patch_session_id[OC_CHAT_SESSION_ID_CAPACITY];
    char patch_lifecycle[OC_CHAT_SESSION_ID_CAPACITY];
    int patch_archived;
    /* Paging facts of the page in sessions[]. */
    oc_chat_sessions_page sessions_page;
    /* Navigate jobs: 1 when sessions[] holds a fresh roster. */
    int sessions_loaded;
    int check_restored_chat;
    int restored_chat_missing;
    /* Create jobs: the new session's key. */
    char created_key[OC_CHAT_SESSION_CAPACITY];
    /* RENAME input, UTF-8. */
    char rename_label[512];
    char sessions_error[OC_CHAT_AMIGA_ERROR_CAPACITY];
    char error[OC_CHAT_AMIGA_ERROR_CAPACITY];
    /* Set when the job ended because the Gateway could not be reached (TCP,
     * TLS handshake, HTTP Upgrade), not for credential or pairing errors. */
    int connect_failed;
    /* The job's last Gateway request was answered ok:false (a refusal, not
     * a timeout, lost connection, or cancellation). */
    int request_refused;
    char run_id[96];
    /* TEST input: the edited address; the result text arrives in response. */
    char test_host[120];
    unsigned int test_port;
    int test_secure;
    char test_tls_fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
    /* SEND input: the message's chat and client run id (idempotencyKey). */
    char send_session_key[OC_CHAT_SESSION_CAPACITY];
    char send_run_id[OC_CHAT_ID_CAPACITY];
    /*
     * SEND input: the pictures sent with the message, in order
     * (send_picture_count 0: none). The bytes stay the window's
     * (oc_chat_attach): they are valid and unchanged from the post until
     * the command's DONE was handled, and the worker only reads them,
     * inside this one command.
     */
    struct {
        const unsigned char *png;
        unsigned long length;
        unsigned long width;
        unsigned long height;
        char name[OC_CHAT_ATTACH_NAME_CAPACITY];
        /* 0.9.35: a file's bytes (png is then any data) and its type. */
        int file;
        char mime[OC_CHAT_ATTACH_MIME_CAPACITY];
    } send_pictures[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned int send_picture_count;
    /* SEND result (oc_chat_send_result). */
    int send_result;
    /* ABORT input. */
    char abort_session_key[OC_CHAT_SESSION_CAPACITY];
    char abort_run_id[OC_CHAT_ID_CAPACITY];
    int abort_forget;
    /* STAGE_RUN mailbox. */
    char run_event_key[OC_CHAT_SESSION_CAPACITY];
    char run_event_id[OC_CHAT_ID_CAPACITY];
    char run_event_error[OC_CHAT_AMIGA_ERROR_CAPACITY];
    /* Stage 4: the chat whose live text response holds. */
    char live_session_key[OC_CHAT_SESSION_CAPACITY];
    /*
     * Unread markers. unread_seq counts the replies the worker reported
     * (it keeps counting across sessions: only the worker writes it, the
     * window never resets it). page_unread_seq is unread_seq when the
     * request of page was sent; the window reads it with page. The
     * STAGE_UNREAD mailbox is valid while that event is handled.
     */
    unsigned long unread_seq;
    unsigned long page_unread_seq;
    /* The session whose page the request asked for. */
    char page_session_key[OC_CHAT_SESSION_CAPACITY];
    char unread_key[OC_CHAT_SESSION_CAPACITY];
    int unread_tracked;
    /*
     * Activity symbol. activity_seq counts the STAGE_ACTIVITY reports and
     * the STAGE_RUN ends of own runs (only the worker writes it; the window
     * reads it while handling either); sessions_activity_seq is that count when the
     * last sessions.list request was sent and is read with sessions[]. The
     * mailbox is valid while STAGE_ACTIVITY is handled.
     */
    unsigned long activity_seq;
    unsigned long sessions_activity_seq;
    /* Window input at any time: incremented to ask the idle worker for an
     * activity check (a sessions.list read as idle work; a posted command
     * interrupts it and it runs again afterwards). */
    volatile unsigned long activity_check_seq;
    char activity_key[OC_CHAT_SESSION_CAPACITY];
    char activity_run[OC_CHAT_ID_CAPACITY];
    /* Persistent session (see above). */
    int session_mode;
    /* Session started without a command: connect at once (idle live view). */
    int idle_connect;
    int live_updates;
    volatile unsigned long command_seq;
    volatile unsigned long abort_seq;
    volatile unsigned long done_seq;
    unsigned long progress_seq;
    long command_code;
    /* Proof counters of the session, current at every DONE event. */
    unsigned long link_authentications;
    unsigned long link_drops;
    unsigned long link_requests;
    /* Stale break signals cleared before a login (stack shutdown, 0.9.26;
     * OC_CHAT_AMIGA_HAS_BREAKS_CLEARED). */
    unsigned long link_breaks_cleared;
    unsigned long commands_done;
} oc_chat_amiga_turn;
#define OC_CHAT_AMIGA_HAS_BREAKS_CLEARED 1

/*
 * vbcc's stdio keeps one unsynchronized list of open FILEs for the whole
 * program, so window and worker must not open or close files at the same
 * time. The program calls init once before the first worker; both sides
 * then bracket every fopen..fclose with obtain/release (a no-op before
 * init, e.g. in the single-task worker test).
 */
void oc_chat_amiga_files_init(void);
void oc_chat_amiga_files_obtain(void);
void oc_chat_amiga_files_release(void);

oc_worker_outcome oc_chat_amiga_worker_body(
    oc_amiga_worker_context *context,
    void *user,
    long *code);

/*
 * The window's side of the protocol above: the system calls that start,
 * post to, interrupt and end the worker. What the window may do when
 * (busy, may post, idle start, the session's end) is oc_ce_life
 * (oc_chat_events.h); these only carry it out on the task and its turn.
 */

/* Starts the worker on turn (a session or the one-shot connection test,
 * as turn->session_mode says): 1 when its process runs. */
int oc_chat_amiga_start(oc_amiga_worker *worker, oc_chat_amiga_turn *turn);
/* The running session takes the command whose inputs are written
 * (command_seq inside Forbid()/Permit()). */
void oc_chat_amiga_post(oc_chat_amiga_turn *turn);
/* No worker runs yet: the command is pending when it starts (done_seq is
 * the previous command_seq). post_undo takes it back when the worker
 * could not be started. */
void oc_chat_amiga_post_pending(oc_chat_amiga_turn *turn);
void oc_chat_amiga_post_undo(oc_chat_amiga_turn *turn);
/* Ends just the running command (abort_seq); the connection stays. */
void oc_chat_amiga_abort_command(oc_chat_amiga_turn *turn);
/* Asks the idle worker for an activity check (activity_check_seq). */
void oc_chat_amiga_check_activity(oc_chat_amiga_turn *turn);
/* Ends the worker (cancelled while its job runs) and waits until it
 * finished; its events on port are dispatched meanwhile, so a page or
 * result being handed over is still taken. The worker's storage must stay,
 * so the wait does not give up: every five seconds without an end the
 * cancel goes out again and `overdue` (may be NULL) is told (B-W1); it
 * must not block (no file, no file lock). Returns the rounds waited, 0 when
 * the worker ended within the first, so the caller can take back what it
 * showed. */
unsigned long oc_chat_amiga_stop(
    oc_amiga_worker *worker,
    struct MsgPort *port,
    oc_amiga_worker_overdue_fn overdue,
    void *overdue_user);

#endif
