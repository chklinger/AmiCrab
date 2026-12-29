#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_activity.h"
#include "openclaw/oc_chat_events.h"
#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_chat_link.h"
#include "openclaw/oc_connect_auth.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_drbg.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_history.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_keystore.h"
#include "openclaw/oc_pairing.h"
#include "openclaw/oc_random.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_token_file.h"
#include "openclaw/oc_token_store_amiga.h"
#include "openclaw/oc_version.h"
#include "openclaw/oc_ws_amiga.h"

#define CHAT_STREAM_CAPACITY 16384U
/* One reassembled Gateway message; hello-ok and history pages are the large ones. */
#define CHAT_MESSAGE_CAPACITY 262144UL
#define CHAT_WIRE_CAPACITY 16384U
#define CHAT_JSON_CAPACITY 12288U
/* hello-ok, a 64-row sessions.list, and history pages are the largest token
 * consumers. History is paged (OC_CHAT_HISTORY_PAGE_BYTES per page) so that
 * a tool-heavy session never needs more than this workspace at once. */
#define CHAT_GATEWAY_TOKEN_CAPACITY 16384U
#define CHAT_CONNECT_ATTEMPTS 3U
#define CHAT_REQUEST_TIMEOUT_S 60UL
#define CHAT_KEEPALIVE_IDLE_S 30UL
/* The idle session listens in slices this long, then looks for a command. */
#define CHAT_IDLE_SLICE_MS 200U

/*
 * vbcc's libc checks Ctrl-C in its stdio functions and calls exit() when the
 * signal is set. The worker runs on the program's code and libc state, and
 * Ctrl-C is its cancel signal (oc_amiga_worker_cancel): a cancel arriving
 * while it read its identity or credentials made exit() run in the worker
 * process and close every FILE of the program (Software Failure 8700000E,
 * AN_FileReclosed, seen when the live job was ended for an older page). The
 * window handles Ctrl-C itself; the library's check is disabled.
 */
void _chkabort(void)
{
}

/* vbcc's FILE list is shared by window and worker; see oc_chat_amiga.h. */
static struct SignalSemaphore file_lock;
static int file_lock_ready;

void oc_chat_amiga_files_init(void)
{
    InitSemaphore(&file_lock);
    file_lock_ready = 1;
}

void oc_chat_amiga_files_obtain(void)
{
    if (file_lock_ready) ObtainSemaphore(&file_lock);
}

void oc_chat_amiga_files_release(void)
{
    if (file_lock_ready) ReleaseSemaphore(&file_lock);
}

/*
 * Everything the worker owns. The connection, the private copy of the
 * window's inputs, and the live state live here, never in the shared turn:
 * the window may rewrite turn->config while the session idles.
 */
typedef struct chat_runtime {
    unsigned char stream[CHAT_STREAM_CAPACITY];
    unsigned char wire[CHAT_WIRE_CAPACITY];
    char json[CHAT_JSON_CAPACITY];
    char connect_request[4096];
    oc_json_token gateway_tokens[CHAT_GATEWAY_TOKEN_CAPACITY];
    /* The frame read last, classified once for every reader (review
     * A-06): frame_serial counts reads, frame_read is the read the
     * readings belong to, frame_stream 1 for a chat or agent frame. The
     * readings are values, so a later decode reusing gateway_tokens on the
     * same frame does not disturb them. Other frames decode into
     * frame.event/frame.progress as before. */
    oc_chat_stream_frame frame;
    unsigned long frame_serial;
    unsigned long frame_read;
    char frame_key[OC_CHAT_SESSION_CAPACITY];
    int frame_stream;
    oc_amiga_ws ws;
    oc_chat_amiga_config config;
    oc_chat_amiga_job job;
    oc_chat_amiga_turn *turn;
    oc_amiga_worker_context *worker;
    oc_drbg *drbg;
    const oc_identity *identity;
    const oc_random_source *source;
    oc_credential credential;
    char bootstrap[OC_CREDSTORE_TOKEN_CAPACITY];
    /* Active: credential holds a pending token's pairing, in memory only,
     * written (oc_pairing_finish) once the Gateway accepted it (#4/#5). */
    oc_pairing pairing;
    oc_chat_link link;
    /* Runs this worker wrote, routed by session key + run id (any chat). */
    oc_chat_run_table runs;
    /* Other clients' runs: report rate limit and the decoded signal. */
    oc_chat_activity_gate activity_gate;
    /* SEND command input: the message's chat and client run id. */
    char send_key[OC_CHAT_SESSION_CAPACITY];
    char send_run[OC_CHAT_ID_CAPACITY];
    /* How the last routed run ended (one-shot SEND waits for it). */
    oc_chat_run_event_kind last_end_kind;
    char last_end_run[OC_CHAT_ID_CAPACITY];
    oc_history_live live;
    unsigned long known_newest_seq;
    int live_updates;
    /* 1 for the persistent session, 0 for a one-shot job. */
    int session;
    /* The command being run (0 while idle). */
    unsigned long cmd_seq;
    /* Idle work: a newly posted command interrupts it. */
    int interruptible;
    int ever_connected;
    int idle_connect;
    /* The last activity_check_seq answered. */
    unsigned long activity_checked;
    unsigned int reported_link;
    char live_run[OC_CHAT_ID_CAPACITY];
    char active_item[OC_CHAT_ITEM_CAPACITY];
    size_t active_offset;
} chat_runtime;

/* The one chat worker of this program (window and worker share the code). */
static chat_runtime *chat_active;

static void apply_progress_item(
    oc_chat_amiga_turn *turn,
    const oc_chat_progress_event *progress,
    char *active_item,
    size_t *active_offset)
{
    size_t used;
    size_t available;
    if (strcmp(active_item, progress->item_id) != 0) {
        used = strlen(turn->response);
        if (used != 0U) {
            if (used + 2U >= sizeof(turn->response)) {
                turn->response_truncated = 1;
                return;
            }
            turn->response[used++] = '\n';
            turn->response[used++] = '\n';
            turn->response[used] = '\0';
        }
        *active_offset = used;
        strncpy(active_item, progress->item_id, OC_CHAT_ITEM_CAPACITY - 1U);
        active_item[OC_CHAT_ITEM_CAPACITY - 1U] = '\0';
    } else if (*active_offset < sizeof(turn->response)) {
        turn->response[*active_offset] = '\0';
    }
    used = strlen(turn->response);
    available = sizeof(turn->response) - used - 1U;
    if (strlen(progress->text) > available || progress->truncated)
        turn->response_truncated = 1;
    strncat(turn->response, progress->text, available);
}

static void wipe(void *data, size_t length)
{
    volatile unsigned char *bytes;
    size_t i;
    bytes = (volatile unsigned char *)data;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

static void set_error(oc_chat_amiga_turn *turn, const char *text)
{
    size_t length;
    if (turn == NULL || text == NULL) return;
    length = strlen(text);
    if (length >= sizeof(turn->error)) length = sizeof(turn->error) - 1U;
    memcpy(turn->error, text, length);
    turn->error[length] = '\0';
}

/* Catalog text as UTF-8: worker errors travel with Gateway (UTF-8) text. */
static void set_error_id(oc_chat_amiga_turn *turn, unsigned long id)
{
    if (turn == NULL) return;
    (void)oc_text_utf8(turn->error, sizeof(turn->error), id);
}

static void copy_error_id(char *output, size_t capacity, unsigned long id)
{
    (void)oc_text_utf8(output, capacity, id);
}

static void copy_error(char *output, size_t capacity, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

static void copy_text(char *output, size_t capacity, const char *text)
{
    copy_error(output, capacity, text != NULL ? text : "");
}

static int payload_contains(const unsigned char *payload, size_t length, const char *needle)
{
    size_t needle_length;
    size_t i;
    if (payload == NULL || needle == NULL) return 0;
    needle_length = strlen(needle);
    if (needle_length == 0U || needle_length > length) return 0;
    for (i = 0U; i + needle_length <= length; i++) {
        if (memcmp(payload + i, needle, needle_length) == 0) return 1;
    }
    return 0;
}

/* A command the window posted and the worker has not finished yet. */
static int command_posted(const chat_runtime *runtime)
{
    return runtime->session && runtime->turn->command_seq != runtime->turn->done_seq;
}

/*
 * The one cancellation predicate of every wait: the whole worker ends
 * (window closing), the running command is aborted, or idle work gives way
 * to a newly posted command.
 */
static int cancelled(void *context)
{
    chat_runtime *runtime;
    if (oc_amiga_worker_cancel_requested((oc_amiga_worker_context *)context)) return 1;
    runtime = chat_active;
    if (runtime == NULL || runtime->worker != (oc_amiga_worker_context *)context) return 0;
    if (runtime->cmd_seq != 0UL) return runtime->turn->abort_seq == runtime->cmd_seq;
    return runtime->interruptible && command_posted(runtime);
}

static unsigned long now_seconds(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 86400UL + (unsigned long)stamp.ds_Minute * 60UL +
        (unsigned long)stamp.ds_Tick / 50UL;
}

/* Waits ticks (1/50 s) in short steps; returns early on cancellation. */
static void wait_ticks(oc_amiga_worker_context *context, unsigned long ticks)
{
    unsigned long waited;
    for (waited = 0UL; waited < ticks && !cancelled(context); waited += 10UL) Delay(10UL);
}

/* Every read of the socket: the frame it leaves is new to the readers. */
static oc_amiga_ws_status read_frame(chat_runtime *runtime, unsigned int timeout_ms,
    oc_socket_cancel_fn cancel, void *context)
{
    oc_amiga_ws_status status;
    status = oc_amiga_ws_next(&runtime->ws, timeout_ms, cancel, context);
    runtime->frame_serial++;
    return status;
}

/*
 * 1 when the frame read last is a chat or agent event; runtime->frame then
 * holds its readings from one head scan and one parse in the large token
 * workspace (oc_chat_classify_stream_frame), made at the first reader and
 * shared by the others (review A-06). Chat frames need the large
 * workspace: a run's final with a large message must still end the run
 * (review A-05).
 */
static int stream_frame(chat_runtime *runtime)
{
    oc_amiga_ws *ws;
    ws = &runtime->ws;
    if (runtime->frame_read == runtime->frame_serial &&
            strcmp(runtime->frame_key, runtime->config.session_key) == 0)
        return runtime->frame_stream;
    runtime->frame_read = runtime->frame_serial;
    copy_text(runtime->frame_key, sizeof(runtime->frame_key), runtime->config.session_key);
    runtime->frame_stream = ws->reader.message_opcode == OC_WS_OPCODE_TEXT &&
        oc_chat_classify_stream_frame((const char *)ws->reader.message,
            ws->reader.message_length, runtime->config.session_key, runtime->gateway_tokens,
            CHAT_GATEWAY_TOKEN_CAPACITY, &runtime->frame) == OC_OK;
    return runtime->frame_stream;
}

/*
 * Decodes the current frame into runtime->frame.event when it is a chat
 * event of any session. A frame of another layout keeps the small decoder.
 */
static int decode_any_chat_event(chat_runtime *runtime)
{
    if (stream_frame(runtime))
        return runtime->frame.chat_frame && runtime->frame.chat_result == OC_OK;
    return oc_chat_decode_event_any((const char *)runtime->ws.reader.message,
        runtime->ws.reader.message_length, &runtime->frame.event) == OC_OK;
}

/* The same for an agent item into runtime->frame.progress. */
static int decode_any_progress(chat_runtime *runtime)
{
    if (stream_frame(runtime))
        return !runtime->frame.chat_frame && runtime->frame.progress_result == OC_OK;
    return oc_chat_decode_progress_event_any((const char *)runtime->ws.reader.message,
        runtime->ws.reader.message_length, &runtime->frame.progress) == OC_OK;
}

/* oc_chat_decode_session_signal of the current frame for the open chat. */
static oc_result session_signal(chat_runtime *runtime, oc_chat_signal *signal)
{
    if (stream_frame(runtime)) {
        *signal = runtime->frame.session;
        return runtime->frame.session_result;
    }
    return oc_chat_decode_session_signal((const char *)runtime->ws.reader.message,
        runtime->ws.reader.message_length, runtime->config.session_key, runtime->gateway_tokens,
        CHAT_GATEWAY_TOKEN_CAPACITY, signal);
}

/* Keeps the connection's event numbering current for gap detection. */
static void track_sequence(chat_runtime *runtime)
{
    oc_chat_signal signal;
    unsigned long sequence;
    if (stream_frame(runtime)) {
        if (!runtime->frame.has_sequence) return;
        sequence = runtime->frame.sequence;
    } else if (!oc_chat_event_sequence((const char *)runtime->ws.reader.message,
            runtime->ws.reader.message_length, &sequence)) return;
    memset(&signal, 0, sizeof(signal));
    signal.kind = OC_CHAT_SIGNAL_NONE;
    signal.has_sequence = 1;
    signal.sequence = sequence;
    (void)oc_history_live_feed(&runtime->live, OC_OK, &signal);
}

/*
 * Tells the window about a tracked run (OC_CHAT_AMIGA_STAGE_RUN). The end,
 * ACK, or refusal of a run must arrive, so those are retried while public
 * memory is short; activity is best effort.
 */
static void report_run(
    chat_runtime *runtime,
    const char *session_key,
    const char *run_id,
    oc_chat_run_event_kind kind,
    const char *error)
{
    oc_chat_amiga_turn *turn;
    turn = runtime->turn;
    copy_text(turn->run_event_key, sizeof(turn->run_event_key), session_key);
    copy_text(turn->run_event_id, sizeof(turn->run_event_id), run_id);
    copy_text(turn->run_event_error, sizeof(turn->run_event_error), error);
    if (kind == OC_CHAT_RUN_EVENT_ACTIVITY) {
        (void)oc_amiga_worker_progress(runtime->worker, OC_CHAT_AMIGA_STAGE_RUN, (unsigned long)kind);
        return;
    }
    /* A run end gets an activity report number too, so a roster requested
     * before it (and answered after it) cannot show the ended run again
     * (oc_chat_activity.h). */
    if (kind == OC_CHAT_RUN_EVENT_FINAL || kind == OC_CHAT_RUN_EVENT_ABORTED ||
        kind == OC_CHAT_RUN_EVENT_ERROR)
        turn->activity_seq++;
    while (!oc_amiga_worker_progress(runtime->worker, OC_CHAT_AMIGA_STAGE_RUN, (unsigned long)kind)) {
        if (oc_amiga_worker_cancel_requested(runtime->worker)) break;
        Delay(25UL);
    }
}

/* Live text of a run of the open chat switches to that run first. */
static void live_follow_run(chat_runtime *runtime, const char *run_id, const char *session_key)
{
    oc_chat_amiga_turn *turn;
    turn = runtime->turn;
    copy_text(turn->live_session_key, sizeof(turn->live_session_key), session_key);
    if (strcmp(runtime->live_run, run_id) == 0) return;
    /* Another run: its output replaces the previous temporary text. */
    copy_text(runtime->live_run, sizeof(runtime->live_run), run_id);
    turn->response[0] = '\0';
    turn->response_truncated = 0;
    runtime->active_item[0] = '\0';
    runtime->active_offset = 0U;
}

static void live_apply_chat(chat_runtime *runtime, const oc_chat_event *event)
{
    oc_chat_amiga_turn *turn;
    turn = runtime->turn;
    live_follow_run(runtime, event->run_id, event->session_key);
    if (event->truncated) turn->response_truncated = 1;
    if (event->replace || turn->response[0] == '\0') {
        strncpy(turn->response, event->text, sizeof(turn->response) - 1U);
        turn->response[sizeof(turn->response) - 1U] = '\0';
    } else {
        size_t available;
        available = sizeof(turn->response) - strlen(turn->response) - 1U;
        if (strlen(event->text) > available) turn->response_truncated = 1;
        strncat(turn->response, event->text, available);
    }
    oc_amiga_worker_progress(runtime->worker, 4U, event->sequence);
}

static void live_apply_progress(chat_runtime *runtime, const oc_chat_progress_event *progress)
{
    live_follow_run(runtime, progress->run_id, progress->session_key);
    apply_progress_item(runtime->turn, progress, runtime->active_item, &runtime->active_offset);
    oc_amiga_worker_progress(runtime->worker, 4U, progress->sequence);
}

/*
 * Routes a frame that belongs to a run this worker wrote, in any chat and
 * whatever the worker is doing: a late chat.send answer, the run's live
 * output (drawn only for the open chat), and its end. Returns 1 when the
 * frame was such a frame. Runs of other clients are left to the caller.
 */
static int route_run_frame(chat_runtime *runtime)
{
    oc_amiga_ws *ws;
    oc_chat_run_table *runs;
    oc_chat_amiga_turn *turn;
    const char *json;
    size_t length;
    unsigned int i;
    int slot;
    int visible;
    oc_chat_run_event_kind kind;
    char pattern[24];
    char key[OC_CHAT_SESSION_CAPACITY];
    char run[OC_CHAT_ID_CAPACITY];
    char answer[OC_CHAT_AMIGA_ERROR_CAPACITY];
    ws = &runtime->ws;
    runs = &runtime->runs;
    turn = runtime->turn;
    json = (const char *)ws->reader.message;
    length = ws->reader.message_length;
    if (oc_chat_run_table_count(runs) == 0U || ws->reader.message_opcode != OC_WS_OPCODE_TEXT)
        return 0;
    /* The answer to a chat.send whose ACK wait already ended. */
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        oc_chat_run_entry *entry;
        entry = &runs->entries[i];
        if (!entry->used || entry->request_id[0] == '\0') continue;
        strcpy(pattern, "\"id\":\"");
        strcat(pattern, entry->request_id);
        strcat(pattern, "\"");
        if (!payload_contains(ws->reader.message, length, pattern)) continue;
        copy_text(key, sizeof(key), entry->session_key);
        copy_text(run, sizeof(run), entry->run_id);
        if (oc_chat_decode_send_response(json, length, entry->request_id, answer,
                sizeof(answer)) == OC_OK) {
            oc_chat_run_table_answered(runs, (int)i, answer);
            copy_text(turn->run_id, sizeof(turn->run_id), answer[0] != '\0' ? answer : run);
            report_run(runtime, key, run, OC_CHAT_RUN_EVENT_ACCEPTED, "");
            return 1;
        }
        if (oc_chat_decode_response_error(json, length, entry->request_id, answer,
                sizeof(answer)) == OC_OK) {
            oc_chat_run_table_remove(runs, (int)i);
            if (answer[0] == '\0') copy_error_id(answer, sizeof(answer), MSG_GATEWAY_REJECTED);
            report_run(runtime, key, run, OC_CHAT_RUN_EVENT_REJECTED, answer);
            return 1;
        }
    }
    if (!payload_contains(ws->reader.message, length, "\"runId\"")) return 0;
    if (decode_any_chat_event(runtime)) {
        oc_chat_event *event;
        event = &runtime->frame.event;
        slot = oc_chat_run_table_find(runs, event->session_key, event->run_id);
        if (slot < 0) return 0;
        visible = oc_chat_session_keys_match(event->session_key, runtime->config.session_key);
        if (event->state == OC_CHAT_STATE_FINAL) kind = OC_CHAT_RUN_EVENT_FINAL;
        else if (event->state == OC_CHAT_STATE_ABORTED) kind = OC_CHAT_RUN_EVENT_ABORTED;
        else if (event->state == OC_CHAT_STATE_ERROR) kind = OC_CHAT_RUN_EVENT_ERROR;
        else kind = OC_CHAT_RUN_EVENT_ACTIVITY;
        if (kind == OC_CHAT_RUN_EVENT_ACTIVITY) {
            if (visible && event->state == OC_CHAT_STATE_DELTA) live_apply_chat(runtime, event);
            if (oc_chat_run_table_activity_due(runs, slot, now_seconds()))
                report_run(runtime, event->session_key, event->run_id, kind, "");
            return 1;
        }
        if (visible) {
            /* The open chat's reply: the final text, else what streamed. */
            if (strcmp(runtime->live_run, event->run_id) != 0) {
                turn->response[0] = '\0';
                turn->response_truncated = 0;
            }
            if (kind == OC_CHAT_RUN_EVENT_FINAL && event->text[0] != '\0') {
                strncpy(turn->response, event->text, sizeof(turn->response) - 1U);
                turn->response[sizeof(turn->response) - 1U] = '\0';
                if (event->truncated) turn->response_truncated = 1;
            }
            copy_text(turn->live_session_key, sizeof(turn->live_session_key), event->session_key);
        } else {
            /* response keeps another chat's text: never this run's reply. */
            turn->live_session_key[0] = '\0';
        }
        oc_chat_run_table_remove(runs, slot);
        runtime->last_end_kind = kind;
        copy_text(runtime->last_end_run, sizeof(runtime->last_end_run), event->run_id);
        if (kind == OC_CHAT_RUN_EVENT_ERROR) {
            if (event->error[0] != '\0') copy_text(turn->error, sizeof(turn->error), event->error);
            else set_error_id(turn, MSG_ERR_GATEWAY);
        }
        report_run(runtime, event->session_key, event->run_id, kind,
            kind == OC_CHAT_RUN_EVENT_ERROR && event->error[0] == '\0' ? turn->error : event->error);
        if (visible) {
            runtime->live_run[0] = '\0';
            runtime->active_item[0] = '\0';
            runtime->active_offset = 0U;
        }
        return 1;
    }
    if (decode_any_progress(runtime)) {
        oc_chat_progress_event *progress;
        progress = &runtime->frame.progress;
        slot = oc_chat_run_table_find(runs, progress->session_key, progress->run_id);
        if (slot < 0) return 0;
        if (oc_chat_session_keys_match(progress->session_key, runtime->config.session_key))
            live_apply_progress(runtime, progress);
        if (oc_chat_run_table_activity_due(runs, slot, now_seconds()))
            report_run(runtime, progress->session_key, progress->run_id, OC_CHAT_RUN_EVENT_ACTIVITY, "");
        return 1;
    }
    return 0;
}

/*
 * Unread markers (oc_chat_unread.h): every visible reply of any chat gets
 * the next report number the moment its frame arrives, before anything is
 * requested after it, and is handed to the window, which decides whether
 * the chat is marked. page_unread_seq records the count when a history
 * request is sent, so the window clears a marker only by a page that was
 * requested after the reply arrived. Session only; nothing is kept here.
 */
static void observe_reply(chat_runtime *runtime)
{
    oc_amiga_ws *ws;
    oc_chat_amiga_turn *turn;
    oc_chat_event *event;
    ws = &runtime->ws;
    turn = runtime->turn;
    if (!runtime->session || ws->reader.message_opcode != OC_WS_OPCODE_TEXT ||
        !payload_contains(ws->reader.message, ws->reader.message_length, "\"state\":\"final\""))
        return;
    event = &runtime->frame.event;
    if (!decode_any_chat_event(runtime) || !oc_chat_event_is_reply(event))
        return;
    turn->unread_seq++;
    copy_text(turn->unread_key, sizeof(turn->unread_key), event->session_key);
    turn->unread_tracked = oc_chat_run_table_find(&runtime->runs, event->session_key,
        event->run_id) >= 0;
    while (!oc_amiga_worker_progress(runtime->worker, OC_CHAT_AMIGA_STAGE_UNREAD, turn->unread_seq)) {
        if (oc_amiga_worker_cancel_requested(runtime->worker)) break;
        Delay(25UL);
    }
}

/* Reports one activity mailbox entry (detail = oc_chat_run_signal_kind, 0 =
 * every foreign fact is unknown). Ends and resets must arrive. */
static void report_activity(chat_runtime *runtime, unsigned long detail)
{
    oc_chat_amiga_turn *turn;
    turn = runtime->turn;
    turn->activity_seq++;
    while (!oc_amiga_worker_progress(runtime->worker, OC_CHAT_AMIGA_STAGE_ACTIVITY, detail)) {
        if (oc_amiga_worker_cancel_requested(runtime->worker) ||
            detail == (unsigned long)OC_CHAT_RUN_SIGNAL_ACTIVE)
            break;
        Delay(25UL);
    }
}

/*
 * Sidebar activity symbol (oc_chat_activity.h): every chat or agent frame of
 * a run this worker did not write is classified, whichever chat is open and
 * whatever the worker does; ACTIVE is rate limited per run, END always
 * passes. The worker's own runs are reported by STAGE_RUN instead (their
 * agent frames count as run activity there).
 */
static void observe_activity(chat_runtime *runtime)
{
    oc_amiga_ws *ws;
    oc_chat_amiga_turn *turn;
    const oc_chat_run_signal *signal;
    int slot;
    ws = &runtime->ws;
    turn = runtime->turn;
    if (!runtime->session || ws->reader.message_opcode != OC_WS_OPCODE_TEXT) return;
    /* Only chat and agent frames carry run activity. */
    if (!stream_frame(runtime)) return;
    signal = &runtime->frame.run;
    if (runtime->frame.run_result != OC_OK || signal->kind == OC_CHAT_RUN_SIGNAL_NONE)
        return;
    slot = oc_chat_run_table_find(&runtime->runs, signal->session_key, signal->run_id);
    if (slot >= 0) {
        /* One of this worker's runs. Its chat frames and live text items are
         * routed by route_run_frame; every other agent frame (lifecycle,
         * tool items, thinking, assistant) is activity too, so a run busy
         * with a long tool before any text is not taken for silent (outbox
         * reply timeout) and keeps its symbol. */
        if (signal->kind == OC_CHAT_RUN_SIGNAL_ACTIVE && !signal->chat_event &&
            !decode_any_progress(runtime) &&
            oc_chat_run_table_activity_due(&runtime->runs, slot, now_seconds()))
            report_run(runtime, signal->session_key, signal->run_id, OC_CHAT_RUN_EVENT_ACTIVITY, "");
        return;
    }
    if (!oc_chat_activity_gate_pass(&runtime->activity_gate, signal->session_key,
            signal->run_id, signal->kind, now_seconds()))
        return;
    copy_text(turn->activity_key, sizeof(turn->activity_key), signal->session_key);
    copy_text(turn->activity_run, sizeof(turn->activity_run), signal->run_id);
    report_activity(runtime, (unsigned long)signal->kind);
}

/*
 * Another frame arrived while a response was awaited. Frames of the
 * worker's own runs are routed at once; a message or run end of the open
 * session (from any client) cannot be applied here, so the window learns
 * that its tail is stale and refreshes it afterwards.
 */
static void note_foreign_event(oc_chat_amiga_turn *turn, chat_runtime *runtime)
{
    oc_chat_signal signal;
    oc_result decoded;
    (void)route_run_frame(runtime);
    decoded = session_signal(runtime, &signal);
    if (decoded == OC_OK || decoded == OC_BUFFER_TOO_SMALL)
        (void)oc_history_live_feed(&runtime->live, decoded, &signal);
    if (decoded == OC_BUFFER_TOO_SMALL ||
        (decoded == OC_OK && (signal.kind == OC_CHAT_SIGNAL_MESSAGE ||
            signal.kind == OC_CHAT_SIGNAL_RUN_END)))
        turn->tail_dirty = 1;
}

/*
 * The pending bootstrap token typed for this connection (oc_token_store.h):
 * an entry bound to its binding (address, port, transport and pin), or
 * with allow_legacy the unbound token of an older file or of the
 * installer, which only a first pairing takes. A token bound to another
 * binding is never read (#5); without a binding (TLS without a valid pin)
 * none is.
 */
static int chat_binding(const chat_runtime *runtime, char *binding, size_t capacity)
{
    return oc_token_binding_of(runtime->config.host, runtime->config.port,
        runtime->config.secure, runtime->config.tls_fingerprint, binding, capacity);
}

static void make_run_id(char *output, size_t capacity)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    sprintf(output, "amiga-%ld-%ld-%ld", stamp.ds_Days, stamp.ds_Minute, stamp.ds_Tick);
    output[capacity - 1U] = '\0';
}

/* Sends one text frame. Any failure may have left part of a frame on the
 * wire, so the connection is unusable afterwards. Idle work sends whole
 * frames (no cancellation); commands stay abortable. */
static int send_text(chat_runtime *runtime, oc_amiga_worker_context *context, const char *json)
{
    int sent;
    if (runtime->session && runtime->cmd_seq == 0UL)
        sent = oc_amiga_ws_send(&runtime->ws, OC_WS_OPCODE_TEXT, (const unsigned char *)json,
            strlen(json), NULL, NULL);
    else
        sent = oc_amiga_ws_send(&runtime->ws, OC_WS_OPCODE_TEXT, (const unsigned char *)json,
            strlen(json), cancelled, context);
    if (!sent) oc_chat_link_mark_broken(&runtime->link);
    return sent;
}

static int take_id(chat_runtime *runtime, char *output, size_t capacity)
{
    return oc_chat_link_take_id(&runtime->link, output, capacity);
}

static size_t read_attachment(void *user, unsigned char *output, size_t length)
{
    return oc_chat_attach_stream_read((oc_chat_attach_stream *)user, output, length);
}

/*
 * Builds and writes the chat.send of the SEND command: the plain request,
 * or with turn->send_pictures the request that carries them (screenshots
 * and files) in order,
 * streamed from the window's bytes (runtime->json holds only the text
 * around them). built is set once the request exists; from then on a
 * failure may have left bytes on the wire. Abortable like every command's
 * frame.
 */
static int write_chat_send(oc_chat_amiga_turn *turn, chat_runtime *runtime,
    oc_amiga_worker_context *context, const char *send_id, int *built)
{
    oc_chat_attach_stream stream;
    oc_chat_send_picture pictures[OC_CHAT_ATTACH_PER_MESSAGE];
    const unsigned char *data[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t lengths[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t cuts[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t text_length;
    unsigned int count;
    unsigned int i;
    int sent;
    *built = 0;
    count = turn->send_picture_count;
    if (count == 0U) {
        if (oc_build_chat_send_request(runtime->json, sizeof(runtime->json), send_id,
                runtime->send_key, turn->message, runtime->send_run) != OC_OK)
            return 0;
        *built = 1;
        return send_text(runtime, context, runtime->json);
    }
    if (count > OC_CHAT_ATTACH_PER_MESSAGE) return 0;
    for (i = 0U; i < count; i++) {
        /* A screenshot is a PNG of at most 2 MiB, a file 1 byte to 4 MiB. */
        if (turn->send_pictures[i].file
                ? (turn->send_pictures[i].png == NULL || turn->send_pictures[i].length == 0UL ||
                      turn->send_pictures[i].length > OC_CHAT_ATTACH_FILE_BYTES_MAX)
                : (!oc_chat_attach_is_png(turn->send_pictures[i].png,
                       (size_t)turn->send_pictures[i].length) ||
                      turn->send_pictures[i].length > OC_CHAT_ATTACH_BYTES_MAX))
            return 0;
        memset(&pictures[i], 0, sizeof(pictures[i]));
        pictures[i].file_name = turn->send_pictures[i].name;
        pictures[i].width = turn->send_pictures[i].width;
        pictures[i].height = turn->send_pictures[i].height;
        pictures[i].file = turn->send_pictures[i].file;
        pictures[i].mime_type = turn->send_pictures[i].mime;
        pictures[i].size_bytes = turn->send_pictures[i].length;
        data[i] = turn->send_pictures[i].png;
        lengths[i] = (size_t)turn->send_pictures[i].length;
    }
    if (oc_build_chat_send_pictures(runtime->json, sizeof(runtime->json), send_id,
            runtime->send_key, turn->message, runtime->send_run, pictures, count, cuts,
            &text_length) != OC_OK ||
        !oc_chat_attach_stream_init_many(&stream, runtime->json, text_length, cuts, data,
            lengths, count))
        return 0;
    *built = 1;
    sent = oc_amiga_ws_send_stream(&runtime->ws, OC_WS_OPCODE_TEXT,
        oc_chat_attach_stream_total(&stream), read_attachment, &stream, cancelled, context);
    if (!sent) oc_chat_link_mark_broken(&runtime->link);
    return sent;
}

/*
 * Next text message; control frames are answered inside the helper. While a
 * reply may take arbitrarily long, a quiet connection is probed with PING and
 * declared dead when even that stays unanswered, so a silently broken TCP
 * path ends the wait instead of hanging until the user aborts. Every
 * transport failure marks the connection broken; a cancellation does not.
 */
static oc_amiga_ws_status next_text_until(
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    int wait_forever,
    unsigned long deadline);

static oc_amiga_ws_status next_text(chat_runtime *runtime, oc_amiga_worker_context *context, int wait_forever)
{
    return next_text_until(runtime, context, wait_forever, 0UL);
}

/*
 * deadline (wait_forever only): at that time OC_AMIGA_WS_IDLE is returned
 * and the link stays usable, so a late answer can still be routed by its
 * unique request id.
 */
static oc_amiga_ws_status next_text_until(
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    int wait_forever,
    unsigned long deadline)
{
    oc_amiga_ws *ws;
    oc_amiga_ws_status status;
    unsigned long started;
    unsigned long quiet_since;
    int probing;
    ws = &runtime->ws;
    started = now_seconds();
    quiet_since = started;
    probing = 0;
    for (;;) {
        /* Check even when unrelated messages keep the socket busy. */
        if (deadline != 0UL && now_seconds() >= deadline) return OC_AMIGA_WS_IDLE;
        status = read_frame(runtime, 500U, cancelled, context);
        if (status != OC_AMIGA_WS_IDLE && status != OC_AMIGA_WS_FAILED) {
            quiet_since = now_seconds();
            probing = 0;
            oc_chat_link_traffic(&runtime->link, quiet_since);
        }
        if (status == OC_AMIGA_WS_MESSAGE && ws->reader.message_opcode == OC_WS_OPCODE_TEXT) {
            track_sequence(runtime);
            observe_reply(runtime);
            observe_activity(runtime);
        }
        if (cancelled(context)) {
            /* The frame read last is not lost for the live view. */
            if (status == OC_AMIGA_WS_MESSAGE && ws->reader.message_opcode == OC_WS_OPCODE_TEXT)
                note_foreign_event(runtime->turn, runtime);
            return OC_AMIGA_WS_FAILED;
        }
        if (status == OC_AMIGA_WS_MESSAGE && ws->reader.message_opcode != OC_WS_OPCODE_TEXT) continue;
        if (status == OC_AMIGA_WS_FAILED || status == OC_AMIGA_WS_CLOSED) {
            oc_chat_link_mark_broken(&runtime->link);
            return status;
        }
        if (status != OC_AMIGA_WS_IDLE && status != OC_AMIGA_WS_CONTROL) return status;
        if (!wait_forever) {
            if (now_seconds() - started > CHAT_REQUEST_TIMEOUT_S) {
                /* A late answer could still arrive; a fresh connection is
                 * cleaner than guessing which request it belongs to. */
                oc_chat_link_mark_broken(&runtime->link);
                return OC_AMIGA_WS_IDLE;
            }
            continue;
        }
        if (now_seconds() - quiet_since <= CHAT_KEEPALIVE_IDLE_S) continue;
        if (probing) {
            oc_chat_link_mark_broken(&runtime->link);
            return OC_AMIGA_WS_IDLE;
        }
        if (!oc_amiga_ws_send(ws, OC_WS_OPCODE_PING, (const unsigned char *)"keepalive", 9U,
                cancelled, context)) {
            oc_chat_link_mark_broken(&runtime->link);
            return OC_AMIGA_WS_FAILED;
        }
        probing = 1;
        quiet_since = now_seconds();
    }
}

/* The transport (and pin) this connection uses, as records keep it. */
static int chat_transport(const chat_runtime *runtime, char *transport, size_t capacity)
{
    return oc_token_transport_of(runtime->config.secure, runtime->config.tls_fingerprint,
        transport, capacity);
}

/* The error a choice that gives nothing to log in with stands for. */
static void pairing_error(oc_chat_amiga_turn *turn, oc_pairing_result chosen,
    oc_credstore_result loaded)
{
    switch (chosen) {
    case OC_PAIRING_NO_TOKEN:
        if (loaded == OC_CREDSTORE_NOT_FOUND) set_error_id(turn, MSG_ERR_NO_CREDENTIALS);
        else if (loaded == OC_CREDSTORE_GATEWAY_MISMATCH) set_error_id(turn, MSG_ERR_PAIRED_OTHER);
        else set_error_id(turn, MSG_ERR_PAIRED_TRANSPORT);
        break;
    case OC_PAIRING_TOKEN_INVALID:
        /* A token was there but cannot be one: saying "none" or "another
         * Gateway" would send the user looking in the wrong place. */
        set_error_id(turn, MSG_ERR_TOKEN_INVALID);
        break;
    case OC_PAIRING_BUSY:
        set_error_id(turn, MSG_ERR_TOKEN_BUSY);
        break;
    default:
        set_error_id(turn, MSG_ERR_BAD_CREDENTIALS);
        break;
    }
}

/* runtime->credential from a choice (oc_pairing.h): the record, or a
 * pending token in memory only (runtime->pairing.active). 1 when there is
 * something to log in with. Called with the file lock held. */
static int take_choice(oc_chat_amiga_turn *turn, chat_runtime *runtime,
    oc_pairing_result chosen)
{
    if (chosen == OC_PAIRING_RECORD || chosen == OC_PAIRING_PENDING) return 1;
    oc_credential_wipe(&runtime->credential);
    oc_pairing_wipe(&runtime->pairing);
    pairing_error(turn, chosen, runtime->pairing.loaded);
    return 0;
}

static int load_credentials(oc_chat_amiga_turn *turn, chat_runtime *runtime)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    char binding[OC_TOKEN_BINDING_CAPACITY];
    oc_token_store_ops ops;
    oc_pairing_result chosen;
    int ok;
    oc_pairing_wipe(&runtime->pairing);
    memset(&runtime->credential, 0, sizeof(runtime->credential));
    /* TLS without a valid pin never connects either; no credential. */
    if (!chat_transport(runtime, transport, sizeof(transport))) {
        set_error_id(turn, MSG_ERR_BAD_CREDENTIALS);
        return 0;
    }
    if (!chat_binding(runtime, binding, sizeof(binding))) {
        /* No token can be bound to this address: the record only. */
        oc_chat_amiga_files_obtain();
        runtime->pairing.loaded = oc_credstore_load_for(runtime->config.credential_path,
            runtime->config.gateway_id, transport, &runtime->credential);
        ok = take_choice(turn, runtime, runtime->pairing.loaded == OC_CREDSTORE_OK
            ? OC_PAIRING_RECORD
            : oc_credstore_pairing_for(runtime->pairing.loaded) == OC_CREDSTORE_REFUSE
                ? OC_PAIRING_DAMAGED : OC_PAIRING_NO_TOKEN);
        oc_chat_amiga_files_release();
        wipe(transport, sizeof(transport));
        return ok;
    }
    oc_token_store_amiga_ops(&ops, OC_TOKEN_STORE_WAIT_WORKER);
    /* Review #5: the record names its gateway id and the transport and pin
     * it was paired over, in one checksummed record; it is used only for
     * both. Without one, only a token for exactly this connection (or,
     * with no record at all, the installer's unbound one) is logged in
     * with, from memory: the record on disk stays until it authenticated
     * (#4/#5). File lock, then token lock, as Settings takes them. */
    oc_chat_amiga_files_obtain();
    chosen = oc_pairing_start(&runtime->pairing, &ops, runtime->config.token_path,
        runtime->config.credential_path, runtime->config.gateway_id, transport, binding,
        &runtime->credential);
    ok = take_choice(turn, runtime, chosen);
    oc_chat_amiga_files_release();
    wipe(transport, sizeof(transport));
    return ok;
}

/* Before every (re)try with a pending token: still the one pending, the
 * record unchanged, or a fresh choice (review: a token forgotten or
 * replaced while the approval was awaited is never sent again). 1 to go
 * on with runtime->credential, 0 failed (error set), 2 busy: try later. */
static int recheck_pending(oc_chat_amiga_turn *turn, chat_runtime *runtime)
{
    oc_pairing_result chosen;
    int ok;
    if (!runtime->pairing.active) return 1;
    oc_chat_amiga_files_obtain();
    chosen = oc_pairing_refresh(&runtime->pairing, &runtime->credential);
    ok = chosen == OC_PAIRING_BUSY ? 2 : take_choice(turn, runtime, chosen);
    oc_chat_amiga_files_release();
    return ok;
}

/* 1 = authenticated, 0 = failed (error set), 2 = connect failure worth a retry. */
static int authenticate(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context)
{
    oc_amiga_ws *ws;
    oc_gateway_frame gateway_frame;
    oc_connect_hello_auth hello_auth;
    oc_credential *credential;
    unsigned int pairing_attempt;
    int result;
    ws = &runtime->ws;
    credential = &runtime->credential;
    pairing_attempt = 0U;
    memset(&hello_auth, 0, sizeof(hello_auth));
    result = 0;
    for (;;) {
        if (!oc_amiga_ws_open(ws, runtime->config.host, runtime->config.port, "/openclaw",
                runtime->config.secure, runtime->config.tls_fingerprint,
                runtime->source, cancelled, context)) {
            if (ws->last_socket_result == OC_SOCKET_TLS_UNAVAILABLE)
                set_error_id(turn, MSG_ERR_NO_AMISSL);
            else if (ws->last_socket_result == OC_SOCKET_TLS_FINGERPRINT_MISMATCH)
                set_error_id(turn, MSG_ERR_TLS_PIN);
            else if (ws->last_socket_result == OC_SOCKET_TLS_HANDSHAKE_FAILED)
                set_error_id(turn, MSG_ERR_NO_TLS);
            else if (ws->last_socket_result >= OC_SOCKET_TLS_HANDSHAKE_FAILED)
                set_error_id(turn, MSG_ERR_TLS_INVALID);
            else if (ws->last_socket_result == OC_SOCKET_TIMEOUT)
                set_error_id(turn, MSG_ERR_TIMEOUT);
            else set_error_id(turn, MSG_ERR_UNREACHABLE);
            turn->connect_failed = 1;
            /* A missing AmiSSL or a wrong pin answers the same way again;
             * everything else (no network yet after boot, a handshake or
             * Upgrade that did not finish) is worth another attempt. */
            result = cancelled(context) ||
                ws->last_socket_result == OC_SOCKET_TLS_UNAVAILABLE ||
                ws->last_socket_result == OC_SOCKET_TLS_FINGERPRINT_INVALID ||
                ws->last_socket_result == OC_SOCKET_TLS_FINGERPRINT_MISMATCH ? 0 : 2;
            break;
        }
        if (next_text(runtime, context, 0) != OC_AMIGA_WS_MESSAGE ||
            oc_decode_gateway_frame_with_tokens((const char *)ws->reader.message,
                ws->reader.message_length, &gateway_frame, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY) != OC_OK ||
            strcmp(gateway_frame.event, "connect.challenge") != 0) {
            set_error_id(turn, MSG_ERR_CHALLENGE);
            result = cancelled(context) ? 0 : 2;
            break;
        }
        if (oc_connect_auth_build_request_with_field(runtime->connect_request,
                sizeof(runtime->connect_request), runtime->identity, gateway_frame.nonce,
                gateway_frame.timestamp_ms, "1", OC_APP_VERSION,
                gateway_frame.supports_device_label ? runtime->config.display_name : NULL,
                credential->token_kind == OC_CREDSTORE_TOKEN_DEVICE ? "deviceToken" : "token",
                credential->token) != OC_OK) {
            set_error_id(turn, MSG_ERR_LOGIN_SEND);
            break;
        }
        if (!oc_amiga_ws_send(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)runtime->connect_request,
                strlen(runtime->connect_request), cancelled, context)) {
            set_error_id(turn, MSG_ERR_LOGIN_SEND);
            /* The connection broke (e.g. the stack shut down meanwhile):
             * the Gateway refused nothing, so background reconnects go on. */
            result = cancelled(context) ? 0 : 2;
            break;
        }
        wipe(runtime->connect_request, sizeof(runtime->connect_request));
        if (next_text(runtime, context, 0) != OC_AMIGA_WS_MESSAGE) {
            set_error_id(turn, MSG_ERR_LOGIN_NO_ANSWER);
            result = cancelled(context) ? 0 : 2;
            break;
        }
        if (oc_decode_gateway_frame_with_tokens((const char *)ws->reader.message,
                ws->reader.message_length, &gateway_frame, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY) != OC_OK) {
            set_error_id(turn, MSG_ERR_LOGIN_BAD);
            break;
        }
        if (gateway_frame.kind != OC_GATEWAY_FRAME_RESPONSE || strcmp(gateway_frame.id, "1") != 0) {
            set_error_id(turn, MSG_ERR_LOGIN_MISMATCH);
            break;
        }
        if (!gateway_frame.response_ok) {
            if ((payload_contains(ws->reader.message, ws->reader.message_length, "PAIRING_REQUIRED") ||
                    payload_contains(ws->reader.message, ws->reader.message_length, "NOT_PAIRED")) &&
                    pairing_attempt < 120U && !cancelled(context)) {
                int checked;
                pairing_attempt++;
                oc_amiga_worker_progress(context, 5U, pairing_attempt);
                oc_amiga_ws_close(ws, 1000U);
                /* Awaiting the owner's approval: the token is checked
                 * again before every new login (forgotten or replaced
                 * meanwhile: never sent again), the locks only for that,
                 * never across the network. Busy: not sent this round. */
                for (;;) {
                    Delay(50UL);
                    if (cancelled(context)) {
                        checked = 0;
                        break;
                    }
                    checked = recheck_pending(turn, runtime);
                    if (checked != 2) break;
                    if (++pairing_attempt >= 120U) {
                        set_error_id(turn, MSG_ERR_TOKEN_BUSY);
                        checked = 0;
                        break;
                    }
                }
                if (checked == 1) continue;
                if (cancelled(context)) set_error_id(turn, MSG_ERR_LOGIN_REJECTED);
                break;
            }
            set_error_id(turn, MSG_ERR_LOGIN_REJECTED);
            break;
        }
        if (oc_connect_auth_parse_hello_auth_with_tokens((const char *)ws->reader.message,
                ws->reader.message_length, &hello_auth, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY) != OC_OK) {
            set_error_id(turn, MSG_ERR_HELLO_AUTH);
            break;
        }
        if (runtime->pairing.active) {
            /* The pending token authenticated: now, and only now, its
             * pairing becomes the record (the previous one is kept as
             * .old), with the device token when the Gateway issued one -
             * in one hold of the locks, and only if the token is still
             * the one pending and the record unchanged (review: Neu
             * koppeln or a new token while the approval was awaited). */
            oc_pairing_result finished;
            oc_chat_amiga_files_obtain();
            finished = oc_pairing_finish(&runtime->pairing,
                hello_auth.has_device_token ? hello_auth.device_token : NULL);
            oc_chat_amiga_files_release();
            oc_credential_wipe(credential);
            if (finished == OC_PAIRING_STALE) {
                /* Nothing written: this login is not used; decide anew
                 * (a new token logs in, a forgotten pairing stops). */
                oc_amiga_ws_close(ws, 1000U);
                wipe(&hello_auth, sizeof(hello_auth));
                if (cancelled(context) || ++pairing_attempt >= 120U) {
                    set_error_id(turn, MSG_ERR_TOKEN_SAVE);
                    break;
                }
                /* Its own error when there is nothing left to log in. */
                if (load_credentials(turn, runtime)) continue;
                break;
            }
            if (finished != OC_PAIRING_INSTALLED) {
                set_error_id(turn, finished == OC_PAIRING_BUSY ? MSG_ERR_TOKEN_BUSY
                    : finished == OC_PAIRING_TOKEN_INVALID ? MSG_ERR_TOKEN_INVALID
                    : MSG_ERR_TOKEN_SAVE);
                break;
            }
        } else if (credential->token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
                   hello_auth.has_device_token) {
            /* A bootstrap record of an earlier build: promoted as before. */
            int promoted;
            char binding[OC_TOKEN_BINDING_CAPACITY];
            oc_chat_amiga_files_obtain();
            copy_text(runtime->bootstrap, sizeof(runtime->bootstrap), credential->token);
            promoted = oc_credstore_promote(runtime->config.credential_path,
                runtime->config.gateway_id, credential->transport,
                hello_auth.device_token) == OC_CREDSTORE_OK;
            if (promoted && chat_binding(runtime, binding, sizeof(binding)))
                (void)oc_config_amiga_token_consume(runtime->config.token_path, binding,
                    runtime->bootstrap);
            wipe(runtime->bootstrap, sizeof(runtime->bootstrap));
            oc_chat_amiga_files_release();
            if (!promoted) {
                set_error_id(turn, MSG_ERR_TOKEN_SAVE);
                break;
            }
        }
        result = 1;
        break;
    }
    wipe(runtime->connect_request, sizeof(runtime->connect_request));
    wipe(&hello_auth, sizeof(hello_auth));
    /* Aborted, refused or failed: the pending token leaves memory. */
    oc_pairing_wipe(&runtime->pairing);
    return result;
}

static void close_link(chat_runtime *runtime)
{
    unsigned int i;
    /* Request ids restart on the next connection: an unanswered chat.send
     * can no longer be answered, only its run events can still arrive. */
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (runtime->runs.entries[i].used && runtime->runs.entries[i].request_id[0] != '\0')
            oc_chat_run_table_answered(&runtime->runs, (int)i, NULL);
    oc_amiga_ws_close(&runtime->ws, 1000U);
    oc_chat_link_closed(&runtime->link, now_seconds());
    /* Events of the closed connection may be lost: other clients' runs are
     * unknown until the next connection reports them again. */
    oc_chat_activity_gate_reset(&runtime->activity_gate);
    if (runtime->session && !oc_amiga_worker_cancel_requested(runtime->worker)) {
        runtime->turn->activity_key[0] = '\0';
        runtime->turn->activity_run[0] = '\0';
        report_activity(runtime, 0UL);
    }
}

/*
 * Makes the connection usable: reuses an authenticated one, otherwise
 * connects and logs in (up to attempts times for network failures). The
 * credential is read from disk for every login and wiped afterwards.
 */
static int ensure_link(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    unsigned int attempts)
{
    unsigned int attempt;
    int result;
    if (oc_chat_link_usable(&runtime->link)) return 1;
    if (runtime->link.up) close_link(runtime);
    for (attempt = 0U; attempt < attempts; attempt++) {
        if (cancelled(context)) break;
        if (!load_credentials(turn, runtime)) {
            oc_chat_link_connect_failed(&runtime->link, now_seconds(), 1);
            return 0;
        }
        result = authenticate(turn, runtime, context);
        oc_credential_wipe(&runtime->credential);
        if (result == 1) {
            oc_chat_link_authenticated(&runtime->link, now_seconds());
            /* The Gateway numbers this connection's events from 1. */
            oc_history_live_init(&runtime->live, runtime->known_newest_seq);
            runtime->ever_connected = 1;
            turn->error[0] = '\0';
            turn->connect_failed = 0;
            return 1;
        }
        oc_amiga_ws_close(&runtime->ws, 1000U);
        oc_chat_link_connect_failed(&runtime->link, now_seconds(), result == 0 && !cancelled(context));
        if (result != 2) break;
        if (attempt + 1U < attempts && !cancelled(context)) {
            oc_amiga_worker_progress(context, 7U, attempt + 1U);
            wait_ticks(context, 50UL * (attempt + 1U));
        }
    }
    return 0;
}

/*
 * Before a chat.send on a connection that was quiet for a while: one PING
 * must be answered (or any frame arrive) within a few seconds. A link that
 * fails here never carried a byte of the send, so a fresh connection may
 * send it once.
 */
static int probe_link(oc_chat_amiga_turn *turn, chat_runtime *runtime, oc_amiga_worker_context *context)
{
    oc_amiga_ws_status status;
    unsigned long started;
    if (!oc_amiga_ws_send(&runtime->ws, OC_WS_OPCODE_PING, (const unsigned char *)"probe", 5U,
            cancelled, context)) {
        oc_chat_link_mark_broken(&runtime->link);
        return 0;
    }
    started = now_seconds();
    while (now_seconds() - started <= OC_CHAT_LINK_PROBE_WAIT_S) {
        status = read_frame(runtime, 200U, cancelled, context);
        if (cancelled(context)) return 0;
        if (status == OC_AMIGA_WS_IDLE) continue;
        if (status == OC_AMIGA_WS_FAILED || status == OC_AMIGA_WS_CLOSED) {
            oc_chat_link_mark_broken(&runtime->link);
            return 0;
        }
        oc_chat_link_traffic(&runtime->link, now_seconds());
        if (status == OC_AMIGA_WS_MESSAGE && runtime->ws.reader.message_opcode == OC_WS_OPCODE_TEXT) {
            track_sequence(runtime);
            observe_reply(runtime);
            note_foreign_event(turn, runtime);
        }
        return 1;
    }
    oc_chat_link_mark_broken(&runtime->link);
    return 0;
}

/*
 * One chat.send, for any chat (send_key), written at most once. It ends with
 * the Gateway's acknowledgement (or refusal) and leaves the run tracked, so
 * the worker is free for the next command while the reply is produced; the
 * reply arrives as run events (route_run_frame). The ACK wait is bounded by
 * OC_CHAT_OUTBOX_ACK_TIMEOUT_S on a usable link; when it ends, a lost link,
 * or an unconfirmed Abbrechen leaves the message UNCERTAIN, never resent.
 */
static oc_worker_outcome run_send(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code,
    oc_chat_send_phase *phase)
{
    oc_amiga_ws *ws;
    char ack_run_id[OC_CHAT_ID_CAPACITY];
    char send_id[12];
    char abort_id[12];
    oc_amiga_ws_status status;
    unsigned long deadline;
    int slot;
    int abort_sent;
    int built;
    ws = &runtime->ws;
    turn->send_result = OC_CHAT_SEND_RESULT_UNSENT;
    /* A one-shot job (no session) sends to its configured chat. */
    if (runtime->send_key[0] == '\0')
        copy_text(runtime->send_key, sizeof(runtime->send_key), runtime->config.session_key);
    if (runtime->send_run[0] == '\0') make_run_id(runtime->send_run, sizeof(runtime->send_run));
    copy_text(turn->run_id, sizeof(turn->run_id), runtime->send_run);
    if (runtime->send_key[0] == '\0' || runtime->send_run[0] == '\0' ||
        !take_id(runtime, send_id, sizeof(send_id))) {
        set_error_id(turn, MSG_SEND_FAILED);
        return OC_WORKER_OUTCOME_FAILED;
    }
    if (oc_chat_run_table_find(&runtime->runs, runtime->send_key, runtime->send_run) >= 0 ||
        !oc_chat_run_table_add(&runtime->runs, runtime->send_key, runtime->send_run, send_id)) {
        set_error_id(turn, MSG_ERR_TOO_MANY_RUNS);
        return OC_WORKER_OUTCOME_FAILED;
    }
    /* From the first byte on the Gateway may have the message: it is never
     * replayed. A request that could not be built wrote nothing. */
    *phase = OC_CHAT_SEND_WRITTEN;
    turn->send_result = OC_CHAT_SEND_RESULT_UNCERTAIN;
    if (!write_chat_send(turn, runtime, context, send_id, &built)) {
        if (!built) {
            slot = oc_chat_run_table_find(&runtime->runs, runtime->send_key, runtime->send_run);
            oc_chat_run_table_remove(&runtime->runs, slot);
            /* As before the run was registered: nothing left the Amiga. */
            *phase = OC_CHAT_SEND_UNSENT;
            turn->send_result = OC_CHAT_SEND_RESULT_UNSENT;
            set_error_id(turn, MSG_SEND_FAILED);
            return OC_WORKER_OUTCOME_FAILED;
        }
        set_error_id(turn, cancelled(context) ? MSG_ERR_SEND_ABORTED : MSG_ERR_SEND_LINK);
        return OC_WORKER_OUTCOME_FAILED;
    }
    oc_amiga_worker_progress(context, 3U, 0UL);
    *code = 30L;
    deadline = now_seconds() + OC_CHAT_OUTBOX_ACK_TIMEOUT_S;
    for (;;) {
        status = next_text_until(runtime, context, 1, deadline);
        if (cancelled(context)) {
            abort_sent = 0;
            if (oc_chat_link_usable(&runtime->link) && take_id(runtime, abort_id, sizeof(abort_id)) &&
                oc_build_chat_abort_request(runtime->json, sizeof(runtime->json), abort_id,
                    runtime->send_key, runtime->send_run) == OC_OK) {
                if (oc_amiga_ws_send(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)runtime->json,
                        strlen(runtime->json), NULL, NULL))
                    abort_sent = 1;
                else
                    oc_chat_link_mark_broken(&runtime->link);
            }
            if (!abort_sent) {
                set_error_id(turn, MSG_ERR_ABORT_UNCONFIRMED);
                return OC_WORKER_OUTCOME_FAILED;
            }
            /* The aborted run's last events reach the window as a refresh. */
            turn->tail_dirty = 1;
            slot = oc_chat_run_table_find(&runtime->runs, runtime->send_key, runtime->send_run);
            oc_chat_run_table_remove(&runtime->runs, slot);
            turn->send_result = OC_CHAT_SEND_RESULT_CANCELLED;
            *code = 0L;
            return OC_WORKER_OUTCOME_CANCELLED;
        }
        if (status == OC_AMIGA_WS_OVERSIZED) continue;
        if (status == OC_AMIGA_WS_IDLE) {
            set_error_id(turn, MSG_ERR_NO_ACK);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (status != OC_AMIGA_WS_MESSAGE) {
            set_error_id(turn, MSG_ERR_ACK_LINK);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (oc_chat_decode_send_response((const char *)ws->reader.message,
                ws->reader.message_length, send_id, ack_run_id, sizeof(ack_run_id)) == OC_OK) {
            /* An end that arrived before the ACK already left the table. */
            slot = oc_chat_run_table_find_request(&runtime->runs, send_id);
            oc_chat_run_table_answered(&runtime->runs, slot, ack_run_id);
            if (ack_run_id[0] != '\0') copy_text(turn->run_id, sizeof(turn->run_id), ack_run_id);
            *phase = OC_CHAT_SEND_ACCEPTED;
            turn->send_result = OC_CHAT_SEND_RESULT_ACCEPTED;
            *code = 0L;
            return OC_WORKER_OUTCOME_COMPLETED;
        }
        if (oc_chat_decode_response_error((const char *)ws->reader.message,
                ws->reader.message_length, send_id, turn->error, sizeof(turn->error)) == OC_OK) {
            slot = oc_chat_run_table_find_request(&runtime->runs, send_id);
            oc_chat_run_table_remove(&runtime->runs, slot);
            if (turn->error[0] == '\0') set_error_id(turn, MSG_GATEWAY_REJECTED);
            turn->send_result = OC_CHAT_SEND_RESULT_REJECTED;
            return OC_WORKER_OUTCOME_FAILED;
        }
        /* Every other frame, including this run's own early output. */
        note_foreign_event(turn, runtime);
    }
}

/*
 * One sessions.list, sessions.create, or sessions.patch request and its
 * response. Failure text goes to error_text (turn->error or
 * turn->sessions_error).
 */
static oc_worker_outcome run_request(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code,
    oc_chat_amiga_job job,
    char *error_text,
    size_t error_capacity)
{
    oc_amiga_ws *ws;
    oc_amiga_ws_status status;
    oc_result built;
    oc_result decoded;
    char request_id[12];
    char id_pattern[24];
    ws = &runtime->ws;
    error_text[0] = '\0';
    turn->request_refused = 0;
    if (!take_id(runtime, request_id, sizeof(request_id))) built = OC_INVALID_ARGUMENT;
    else if (job == OC_CHAT_AMIGA_JOB_DESCRIBE)
        built = oc_build_sessions_describe_request(runtime->json, sizeof(runtime->json),
            request_id, runtime->config.session_key);
    else if (job == OC_CHAT_AMIGA_JOB_CREATE)
        built = oc_build_sessions_create_request(runtime->json, sizeof(runtime->json), request_id,
            turn->created_key, turn->create_parent);
    else if (job == OC_CHAT_AMIGA_JOB_ARCHIVE)
        built = oc_build_sessions_archive_request(runtime->json, sizeof(runtime->json), request_id,
            turn->patch_key, turn->patch_session_id, turn->patch_lifecycle, turn->patch_archived);
    else if (job == OC_CHAT_AMIGA_JOB_RENAME)
        built = oc_build_sessions_rename_request(runtime->json, sizeof(runtime->json), request_id,
            runtime->config.session_key, turn->rename_label);
    else if (job == OC_CHAT_AMIGA_JOB_ABORT)
        built = oc_build_chat_abort_request(runtime->json, sizeof(runtime->json), request_id,
            turn->abort_session_key, turn->abort_run_id);
    else {
        /* sessions_view was set by the caller for this list request. The
         * activity report count is stamped as it is sent: activity seen up
         * to it is older than the roster snapshot. */
        turn->sessions_activity_seq = turn->activity_seq;
        built = oc_build_sessions_list_view_request(runtime->json, sizeof(runtime->json), request_id,
            OC_CHAT_AMIGA_SESSIONS_PAGE, runtime->job == OC_CHAT_AMIGA_JOB_SESSIONS
                ? turn->sessions_offset : 0UL, turn->sessions_view);
    }
    if (built != OC_OK || !send_text(runtime, context, runtime->json)) {
        copy_error_id(error_text, error_capacity, MSG_ERR_REQUEST_SEND);
        if (cancelled(context)) {
            *code = 0L;
            return OC_WORKER_OUTCOME_CANCELLED;
        }
        return OC_WORKER_OUTCOME_FAILED;
    }
    strcpy(id_pattern, "\"id\":\"");
    strcat(id_pattern, request_id);
    strcat(id_pattern, "\"");
    oc_amiga_worker_progress(context, 6U, 0UL);
    *code = 40L;
    for (;;) {
        status = next_text(runtime, context, 0);
        if (cancelled(context)) {
            *code = 0L;
            return OC_WORKER_OUTCOME_CANCELLED;
        }
        if (status == OC_AMIGA_WS_OVERSIZED) {
            /* Accepted edge: the oversized message could also be an unrelated event. */
            copy_error_id(error_text, error_capacity, MSG_ERR_LIST_TOO_BIG);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (status == OC_AMIGA_WS_IDLE) {
            copy_error_id(error_text, error_capacity, MSG_ERR_TIMEOUT_LONG);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (status != OC_AMIGA_WS_MESSAGE) {
            copy_error_id(error_text, error_capacity, MSG_ERR_DISCONNECTED);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (oc_chat_decode_response_error((const char *)ws->reader.message,
                ws->reader.message_length, request_id, error_text, error_capacity) == OC_OK) {
            if (error_text[0] == '\0')
                copy_error_id(error_text, error_capacity, MSG_ERR_REQUEST_REJECTED);
            turn->request_refused = 1;
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (job == OC_CHAT_AMIGA_JOB_DESCRIBE) {
            int available;
            decoded = oc_chat_decode_session_available((const char *)ws->reader.message,
                ws->reader.message_length, request_id, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY, runtime->config.session_key, &available);
            if (decoded == OC_OK) turn->restored_chat_missing = !available;
        } else if (job == OC_CHAT_AMIGA_JOB_CREATE)
            decoded = oc_chat_decode_create_response((const char *)ws->reader.message,
                ws->reader.message_length, request_id, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY, turn->created_key, sizeof(turn->created_key));
        else if (job == OC_CHAT_AMIGA_JOB_RENAME || job == OC_CHAT_AMIGA_JOB_ARCHIVE)
            decoded = oc_chat_decode_success_response((const char *)ws->reader.message,
                ws->reader.message_length, request_id, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY);
        else if (job == OC_CHAT_AMIGA_JOB_ABORT)
            /* Any non-error answer to this id accepts the abort; the run's
             * own aborted event ends it. */
            decoded = payload_contains(ws->reader.message, ws->reader.message_length, id_pattern)
                ? OC_OK : OC_INVALID_ARGUMENT;
        else
            decoded = oc_chat_decode_sessions_page((const char *)ws->reader.message,
                ws->reader.message_length, request_id, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY, turn->sessions, OC_CHAT_AMIGA_SESSIONS_PAGE,
                &turn->session_count, &turn->sessions_page);
        if (decoded == OC_OK) {
            *code = 0L;
            return OC_WORKER_OUTCOME_COMPLETED;
        }
        /* Other events share the socket; only our response may end the wait.
         * The id pattern is a cheap prefilter: a payload may contain it. */
        if (!payload_contains(ws->reader.message, ws->reader.message_length, id_pattern) ||
            !oc_chat_is_response_to((const char *)ws->reader.message,
                ws->reader.message_length, request_id)) {
            note_foreign_event(turn, runtime);
            continue;
        }
        if (decoded == OC_BUFFER_TOO_SMALL) {
            copy_error_id(error_text, error_capacity, MSG_ERR_LIST_TOO_MANY);
            return OC_WORKER_OUTCOME_FAILED;
        }
        /* Our answer, but not readable: no other frame can answer this
         * request, so waiting would only end in the timeout and a broken
         * link (review A-03). */
        copy_error_id(error_text, error_capacity, MSG_ERR_GATEWAY);
        return OC_WORKER_OUTCOME_FAILED;
    }
}

/*
 * One chat.history page at offset (0 = newest). A page that overflows the
 * token workspace or the message buffer is requested again with a smaller
 * bound, then as a single message; a message that never fits is replaced by
 * a visible placeholder, so one entry cannot fail the whole history.
 */
static oc_worker_outcome run_history_page(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code,
    unsigned long offset,
    unsigned int limit)
{
    oc_amiga_ws *ws;
    oc_amiga_ws_status status;
    oc_chat_history_attempt attempt;
    oc_result decoded;
    char request_id[12];
    char id_pattern[24];
    char user_label[64];
    char assistant_label[64];
    int overflow;
    ws = &runtime->ws;
    /* The page is UTF-8; the window converts it, labels included. */
    (void)oc_text_utf8(user_label, sizeof(user_label), MSG_SPEAKER_USER);
    (void)oc_text_utf8(assistant_label, sizeof(assistant_label), MSG_SPEAKER_ASSISTANT);
    oc_chat_history_attempt_start(&attempt, limit != 0U ? limit : runtime->config.history_limit);
    for (;;) {
        turn->page_attempts++;
        /* Every reply counted so far is in what this request returns. */
        turn->page_unread_seq = turn->unread_seq;
        copy_text(turn->page_session_key, sizeof(turn->page_session_key), runtime->config.session_key);
        if (!take_id(runtime, request_id, sizeof(request_id)) ||
            oc_build_chat_history_page_request(runtime->json, sizeof(runtime->json), request_id,
                runtime->config.session_key, attempt.limit, attempt.max_bytes, offset) != OC_OK ||
            !send_text(runtime, context, runtime->json)) {
            if (cancelled(context)) {
                *code = 0L;
                return OC_WORKER_OUTCOME_CANCELLED;
            }
            set_error_id(turn, MSG_ERR_REQUEST_SEND);
            return OC_WORKER_OUTCOME_FAILED;
        }
        strcpy(id_pattern, "\"id\":\"");
        strcat(id_pattern, request_id);
        strcat(id_pattern, "\"");
        oc_amiga_worker_progress(context, 6U, 0UL);
        *code = 40L;
        overflow = 0;
        while (!overflow) {
            status = next_text(runtime, context, 0);
            if (cancelled(context)) {
                *code = 0L;
                return OC_WORKER_OUTCOME_CANCELLED;
            }
            /* Accepted edge: the dropped message could also be an unrelated
             * event; the smaller retry then costs one request. */
            if (status == OC_AMIGA_WS_OVERSIZED) {
                overflow = 1;
                break;
            }
            if (status == OC_AMIGA_WS_IDLE) {
                set_error_id(turn, MSG_ERR_TIMEOUT_LONG);
                return OC_WORKER_OUTCOME_FAILED;
            }
            if (status != OC_AMIGA_WS_MESSAGE) {
                set_error_id(turn, MSG_ERR_DISCONNECTED);
                return OC_WORKER_OUTCOME_FAILED;
            }
            if (oc_chat_decode_response_error((const char *)ws->reader.message,
                    ws->reader.message_length, request_id, turn->error, sizeof(turn->error)) == OC_OK) {
                if (turn->error[0] == '\0') set_error_id(turn, MSG_ERR_REQUEST_REJECTED);
                return OC_WORKER_OUTCOME_FAILED;
            }
            /* Other events share the socket; only our response may end the
             * wait. The id pattern is a cheap prefilter. */
            if (!payload_contains(ws->reader.message, ws->reader.message_length, id_pattern) ||
                !oc_chat_is_response_to((const char *)ws->reader.message,
                    ws->reader.message_length, request_id)) {
                note_foreign_event(turn, runtime);
                continue;
            }
            turn->page_text = (char *)AllocVec((ULONG)ws->reader.message_length + 1UL, MEMF_PUBLIC);
            if (turn->page_text == NULL) {
                set_error_id(turn, MSG_ERR_HISTORY_MEMORY);
                return OC_WORKER_OUTCOME_FAILED;
            }
            decoded = oc_chat_decode_history_page((const char *)ws->reader.message,
                ws->reader.message_length, request_id, offset, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY, user_label, assistant_label, turn->page_text,
                ws->reader.message_length + 1U, &turn->page);
            if (decoded == OC_OK) {
                turn->history_count = turn->page.count;
                turn->response_truncated = turn->page.has_more || turn->page.truncated;
                *code = 0L;
                return OC_WORKER_OUTCOME_COMPLETED;
            }
            FreeVec(turn->page_text);
            turn->page_text = NULL;
            if (decoded == OC_BUFFER_TOO_SMALL) {
                overflow = 1;
            } else {
                /* Our answer, but not readable: fail now instead of after
                 * the timeout with a broken link (review A-03). */
                set_error_id(turn, MSG_ERR_GATEWAY);
                return OC_WORKER_OUTCOME_FAILED;
            }
        }
        if (oc_chat_history_attempt_shrink(&attempt)) continue;
        turn->page_text = (char *)AllocVec(128UL, MEMF_PUBLIC);
        if (turn->page_text == NULL ||
            oc_chat_history_placeholder_page(turn->page_text, 128U, offset, &turn->page) != OC_OK) {
            if (turn->page_text != NULL) FreeVec(turn->page_text);
            turn->page_text = NULL;
            set_error_id(turn, MSG_ERR_HISTORY_MEMORY);
            return OC_WORKER_OUTCOME_FAILED;
        }
        turn->history_count = 1U;
        turn->response_truncated = 1;
        *code = 0L;
        return OC_WORKER_OUTCOME_COMPLETED;
    }
}

/* Live output of any run in the session, shown like a send's (stage 4). */
static void apply_live_output(chat_runtime *runtime)
{
    /* The frame's readings for any session, then the open chat's key, as
     * oc_chat_decode_progress_event/oc_chat_decode_event check it. */
    if (decode_any_progress(runtime) &&
            oc_chat_session_keys_match(runtime->frame.progress.session_key,
                runtime->config.session_key)) {
        live_apply_progress(runtime, &runtime->frame.progress);
        return;
    }
    if (decode_any_chat_event(runtime) &&
            oc_chat_session_keys_match(runtime->frame.event.session_key,
                runtime->config.session_key) &&
            runtime->frame.event.state == OC_CHAT_STATE_DELTA)
        live_apply_chat(runtime, &runtime->frame.event);
}

/*
 * Loads the newest page and hands it to the window, which merges it by seq
 * while this worker waits for the acknowledgement. A merged page clears the
 * window's stale-tail flag; events that arrive meanwhile set it again.
 */
static oc_worker_outcome hand_over_tail(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code)
{
    oc_worker_outcome outcome;
    int changed_meanwhile;
    turn->tail_dirty = 0;
    outcome = run_history_page(turn, runtime, context, code, 0UL, 0U);
    changed_meanwhile = turn->tail_dirty;
    if (outcome != OC_WORKER_OUTCOME_COMPLETED) {
        /* Given way to a command or lost: the refresh is still due. */
        runtime->live.refresh = 1;
        turn->tail_dirty = 1;
        return outcome;
    }
    turn->page_merged = 0;
    oc_amiga_worker_progress(context, OC_CHAT_AMIGA_STAGE_TAIL, turn->page.newest_seq);
    FreeVec(turn->page_text);
    turn->page_text = NULL;
    if (turn->page_merged) {
        turn->live_refreshes++;
        oc_history_live_merged(&runtime->live, turn->page.newest_seq);
    }
    /* Messages committed during the request need one more page. A page the
     * window could not take (no public memory for the progress message)
     * waits for the next event or job instead of being fetched in a loop. */
    if (changed_meanwhile) runtime->live.refresh = 1;
    turn->tail_dirty = changed_meanwhile || !turn->page_merged;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/*
 * Reachability test for the Einstellungen window: TCP, HTTP Upgrade, and the
 * Gateway's connect.challenge prove an OpenClaw Gateway answers at the edited
 * address. No identity, credentials, or pairing are involved.
 */
static oc_worker_outcome run_test(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code,
    const oc_random_source *source)
{
    oc_amiga_ws *ws;
    oc_gateway_frame frame;
    ws = &runtime->ws;
    *code = 20L;
    turn->response[0] = '\0';
    turn->response_truncated = 0;
    if (turn->test_host[0] == '\0' || turn->test_port == 0U) {
        set_error_id(turn, MSG_ERR_TEST_ADDRESS);
        return OC_WORKER_OUTCOME_FAILED;
    }
    if (!oc_amiga_ws_open(ws, turn->test_host, turn->test_port, "/openclaw",
            turn->test_secure, turn->test_tls_fingerprint,
            source, cancelled, context)) {
        if (cancelled(context)) set_error_id(turn, MSG_CANCELLED);
        else if (ws->last_socket_result == OC_SOCKET_TLS_UNAVAILABLE)
            set_error_id(turn, MSG_ERR_NO_AMISSL);
        else if (ws->last_socket_result == OC_SOCKET_TLS_FINGERPRINT_MISMATCH)
            set_error_id(turn, MSG_ERR_TLS_PIN);
        else if (ws->last_socket_result == OC_SOCKET_TLS_HANDSHAKE_FAILED)
            set_error_id(turn, MSG_ERR_NO_TLS);
        else if (ws->last_socket_result >= OC_SOCKET_TLS_HANDSHAKE_FAILED)
            set_error_id(turn, MSG_ERR_TLS_INVALID);
        else if (ws->last_socket_result == OC_SOCKET_TIMEOUT)
            set_error_id(turn, MSG_ERR_TIMEOUT);
        else set_error_id(turn, MSG_ERR_UNREACHABLE);
        return cancelled(context) ? OC_WORKER_OUTCOME_CANCELLED
            : OC_WORKER_OUTCOME_FAILED;
    }
    if (next_text(runtime, context, 0) != OC_AMIGA_WS_MESSAGE ||
        oc_decode_gateway_frame_with_tokens((const char *)ws->reader.message,
            ws->reader.message_length, &frame, runtime->gateway_tokens,
            CHAT_GATEWAY_TOKEN_CAPACITY) != OC_OK ||
        strcmp(frame.event, "connect.challenge") != 0) {
        set_error_id(turn, MSG_ERR_NOT_GATEWAY);
        return OC_WORKER_OUTCOME_FAILED;
    }
    (void)oc_text_utf8(turn->response, sizeof(turn->response), MSG_TEST_REACHABLE);
    *code = 0L;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/* History, sessions, or the sidebar's navigate pair on the open connection. */
static oc_worker_outcome run_query(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code)
{
    oc_worker_outcome outcome;
    oc_chat_amiga_job job;
    job = runtime->job;
    /* Every list of these jobs is the active roster, except SESSIONS in the
     * archive view and the reload after a restore. */
    turn->sessions_view = job == OC_CHAT_AMIGA_JOB_SESSIONS ? turn->sessions_archived != 0 : 0;
    if (job == OC_CHAT_AMIGA_JOB_ARCHIVE) {
        outcome = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_ARCHIVE,
            turn->error, sizeof(turn->error));
        if (outcome != OC_WORKER_OUTCOME_COMPLETED) return outcome;
        /* Confirmed. A failed reload only leaves that list stale. */
        turn->sessions_view = turn->patch_archived ? 0 : 1;
        turn->sessions_loaded = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_SESSIONS,
            turn->sessions_error, sizeof(turn->sessions_error)) == OC_WORKER_OUTCOME_COMPLETED;
        if (!turn->sessions_loaded) turn->session_count = 0U;
        *code = 0L;
        return OC_WORKER_OUTCOME_COMPLETED;
    }
    if (job == OC_CHAT_AMIGA_JOB_CREATE) {
        unsigned char random[16];
        if (oc_random_fill(runtime->source, random, sizeof(random)) != OC_RANDOM_OK ||
            oc_chat_new_session_key(turn->created_key, sizeof(turn->created_key),
                turn->create_parent[0] != '\0' ? turn->create_parent : runtime->config.session_key,
                random) != OC_OK) {
            set_error_id(turn, MSG_ERR_NEW_CHAT_KEY);
            return OC_WORKER_OUTCOME_FAILED;
        }
        outcome = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_CREATE,
            turn->error, sizeof(turn->error));
        if (outcome != OC_WORKER_OUTCOME_COMPLETED) {
            turn->created_key[0] = '\0';
            return outcome;
        }
        /* The thread exists now; a roster failure only leaves the list stale. */
        turn->sessions_loaded = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_SESSIONS,
            turn->sessions_error, sizeof(turn->sessions_error)) == OC_WORKER_OUTCOME_COMPLETED;
        if (!turn->sessions_loaded) turn->session_count = 0U;
        *code = 0L;
        return OC_WORKER_OUTCOME_COMPLETED;
    }
    if (job == OC_CHAT_AMIGA_JOB_RENAME) {
        outcome = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_RENAME,
            turn->error, sizeof(turn->error));
        if (outcome != OC_WORKER_OUTCOME_COMPLETED) return outcome;
        turn->sessions_loaded = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_SESSIONS,
            turn->sessions_error, sizeof(turn->sessions_error)) == OC_WORKER_OUTCOME_COMPLETED;
        if (!turn->sessions_loaded) turn->session_count = 0U;
        *code = 0L;
        return OC_WORKER_OUTCOME_COMPLETED;
    }
    if (turn->check_restored_chat &&
            (job == OC_CHAT_AMIGA_JOB_HISTORY || job == OC_CHAT_AMIGA_JOB_NAVIGATE)) {
        outcome = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_DESCRIBE,
            turn->error, sizeof(turn->error));
        if (oc_ce_describe_skipped(outcome, turn->request_refused)) {
            /* An older Gateway without sessions.describe (review A-09): the
             * chat loads unchecked; a real problem shows in its history. */
            turn->error[0] = '\0';
            turn->request_refused = 0;
            turn->restored_chat_missing = 0;
        } else if (outcome != OC_WORKER_OUTCOME_COMPLETED) {
            return outcome;
        } else if (turn->restored_chat_missing) {
            return OC_WORKER_OUTCOME_COMPLETED;
        }
    }
    if (job == OC_CHAT_AMIGA_JOB_HISTORY)
        return run_history_page(turn, runtime, context, code, 0UL, 0U);
    if (job == OC_CHAT_AMIGA_JOB_OLDER)
        return run_history_page(turn, runtime, context, code, turn->page_offset, 0U);
    if (job != OC_CHAT_AMIGA_JOB_NAVIGATE)
        return run_request(turn, runtime, context, code, job, turn->error, sizeof(turn->error));
    outcome = run_request(turn, runtime, context, code, OC_CHAT_AMIGA_JOB_SESSIONS,
        turn->sessions_error, sizeof(turn->sessions_error));
    if (outcome == OC_WORKER_OUTCOME_CANCELLED) return outcome;
    turn->sessions_loaded = outcome == OC_WORKER_OUTCOME_COMPLETED;
    if (!turn->sessions_loaded) {
        turn->session_count = 0U;
        /* A lost connection cannot carry the history request; a refusal can. */
        char lost[96];
        char unsent[96];
        if (strcmp(turn->sessions_error, oc_text_utf8(lost, sizeof(lost), MSG_ERR_DISCONNECTED)) == 0 ||
            strcmp(turn->sessions_error, oc_text_utf8(unsent, sizeof(unsent), MSG_ERR_REQUEST_SEND)) == 0) {
            set_error(turn, turn->sessions_error);
            return OC_WORKER_OUTCOME_FAILED;
        }
    }
    return run_history_page(turn, runtime, context, code, 0UL, 0U);
}

/* Reads repeat safely on a fresh connection; mutations and sends do not. */
static int job_is_read(oc_chat_amiga_job job)
{
    return job == OC_CHAT_AMIGA_JOB_HISTORY || job == OC_CHAT_AMIGA_JOB_OLDER ||
        job == OC_CHAT_AMIGA_JOB_SESSIONS || job == OC_CHAT_AMIGA_JOB_NAVIGATE;
}

/* Clears every result field before a job; the worker owns page_text. */
static void reset_results(oc_chat_amiga_turn *turn)
{
    /* response is the open chat's live text (and the TEST result): a
     * command in between, e.g. another chat's SEND, leaves it alone. */
    turn->history_count = 0U;
    if (turn->page_text != NULL) FreeVec(turn->page_text);
    turn->page_text = NULL;
    turn->page_attempts = 0U;
    memset(&turn->page, 0, sizeof(turn->page));
    turn->session_count = 0U;
    memset(&turn->sessions_page, 0, sizeof(turn->sessions_page));
    turn->sessions_loaded = 0;
    turn->restored_chat_missing = 0;
    turn->sessions_view = 0;
    turn->sessions_error[0] = '\0';
    turn->created_key[0] = '\0';
    turn->error[0] = '\0';
    turn->connect_failed = 0;
    turn->request_refused = 0;
    turn->run_id[0] = '\0';
    turn->send_result = (int)OC_CHAT_SEND_RESULT_UNSENT;
    turn->page_merged = 0;
}

/*
 * A one-shot SEND (no persistent session, e.g. the native worker proof)
 * keeps the 0.9.2 contract: the job ends with the reply, routed like the
 * session's run events.
 */
static oc_worker_outcome finish_one_shot_send(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code)
{
    oc_amiga_ws_status status;
    char run[OC_CHAT_ID_CAPACITY];
    copy_text(run, sizeof(run), runtime->send_run);
    *code = 30L;
    while (oc_chat_run_table_find(&runtime->runs, runtime->send_key, run) >= 0 ||
           oc_chat_run_table_find(&runtime->runs, runtime->send_key, turn->run_id) >= 0) {
        status = next_text(runtime, context, 1);
        if (cancelled(context)) {
            *code = 0L;
            return OC_WORKER_OUTCOME_CANCELLED;
        }
        if (status == OC_AMIGA_WS_OVERSIZED) continue;
        if (status != OC_AMIGA_WS_MESSAGE) {
            turn->tail_dirty = 1;
            set_error_id(turn, MSG_ERR_REPLY_LINK);
            return OC_WORKER_OUTCOME_FAILED;
        }
        note_foreign_event(turn, runtime);
    }
    if (runtime->last_end_kind == OC_CHAT_RUN_EVENT_ABORTED) {
        set_error_id(turn, MSG_ERR_REPLY_CANCELLED);
        *code = 0L;
        return OC_WORKER_OUTCOME_CANCELLED;
    }
    if (runtime->last_end_kind == OC_CHAT_RUN_EVENT_ERROR) return OC_WORKER_OUTCOME_FAILED;
    *code = 0L;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/*
 * One job on the (possibly reused) connection. A read that fails because a
 * reused connection turned out dead is repeated once on a fresh one. A send
 * is written at most once: only a send whose connection failed the liveness
 * probe before any of its bytes were written connects again and sends.
 */
static oc_worker_outcome execute_job(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code)
{
    oc_worker_outcome outcome;
    oc_chat_send_phase phase;
    unsigned int round;
    int reused;
    for (round = 0U; round < 2U; round++) {
        reused = oc_chat_link_usable(&runtime->link);
        *code = 20L;
        if (!ensure_link(turn, runtime, context, CHAT_CONNECT_ATTEMPTS)) {
            if (cancelled(context)) {
                *code = 0L;
                return OC_WORKER_OUTCOME_CANCELLED;
            }
            if (turn->error[0] == '\0') set_error_id(turn, MSG_ERR_UNREACHABLE);
            return OC_WORKER_OUTCOME_FAILED;
        }
        if (!reused) oc_amiga_worker_progress(context, 2U, 0UL);
        /* Aborted before it started: nothing is written, the link stays. */
        if (cancelled(context)) {
            *code = 0L;
            return OC_WORKER_OUTCOME_CANCELLED;
        }
        if (runtime->job == OC_CHAT_AMIGA_JOB_SEND) {
            phase = OC_CHAT_SEND_UNSENT;
            if (reused && oc_chat_link_needs_probe(&runtime->link, now_seconds()) &&
                    !probe_link(turn, runtime, context)) {
                close_link(runtime);
                if (cancelled(context)) {
                    *code = 0L;
                    return OC_WORKER_OUTCOME_CANCELLED;
                }
                /* Nothing of the message left the Amiga: send it once on a
                 * fresh connection. */
                if (oc_chat_send_may_retry(phase)) continue;
            }
            outcome = run_send(turn, runtime, context, code, &phase);
            if (runtime->session || outcome != OC_WORKER_OUTCOME_COMPLETED) return outcome;
            return finish_one_shot_send(turn, runtime, context, code);
        }
        outcome = run_query(turn, runtime, context, code);
        if (outcome == OC_WORKER_OUTCOME_FAILED && reused && round == 0U &&
                job_is_read(runtime->job) && runtime->link.broken && !cancelled(context)) {
            close_link(runtime);
            reset_results(turn);
            continue;
        }
        return outcome;
    }
    return OC_WORKER_OUTCOME_FAILED;
}

/* --- persistent session --------------------------------------------------- */

static unsigned long begin_command(oc_chat_amiga_turn *turn, chat_runtime *runtime)
{
    struct DateStamp stamp;
    unsigned long seq;
    Forbid();
    seq = turn->command_seq;
    Permit();
    runtime->cmd_seq = seq;
    turn->progress_seq = seq;
    runtime->job = turn->job;
    copy_text(runtime->config.session_key, sizeof(runtime->config.session_key),
        turn->config.session_key);
    runtime->config.history_limit = turn->config.history_limit;
    copy_text(runtime->send_key, sizeof(runtime->send_key),
        runtime->job == OC_CHAT_AMIGA_JOB_SEND ? turn->send_session_key : "");
    copy_text(runtime->send_run, sizeof(runtime->send_run),
        runtime->job == OC_CHAT_AMIGA_JOB_SEND ? turn->send_run_id : "");
    /* The window's explicit decision: stop routing that run at once, even
     * when the chat.abort cannot be delivered. */
    if (runtime->job == OC_CHAT_AMIGA_JOB_ABORT && turn->abort_forget)
        oc_chat_run_table_remove(&runtime->runs, oc_chat_run_table_find(&runtime->runs,
            turn->abort_session_key, turn->abort_run_id));
    runtime->live_updates = turn->live_updates;
    runtime->known_newest_seq = turn->known_newest_seq;
    runtime->live.known_newest_seq = turn->known_newest_seq;
    /* Fresh input-event entropy and run state for this command's frames. */
    if (turn->has_entropy) oc_drbg_mix(runtime->drbg, turn->entropy, sizeof(turn->entropy));
    wipe(turn->entropy, sizeof(turn->entropy));
    turn->has_entropy = 0;
    DateStamp(&stamp);
    oc_drbg_mix(runtime->drbg, &stamp, sizeof(stamp));
    oc_drbg_mix(runtime->drbg, turn->message, strlen(turn->message));
    reset_results(turn);
    oc_chat_link_command(&runtime->link);
    /* A fresh newest page covers every message seen before. */
    if (runtime->job == OC_CHAT_AMIGA_JOB_HISTORY || runtime->job == OC_CHAT_AMIGA_JOB_NAVIGATE ||
            runtime->job == OC_CHAT_AMIGA_JOB_CREATE) {
        turn->tail_dirty = 0;
        runtime->live.refresh = 0;
    }
    return seq;
}

static void run_command(oc_chat_amiga_turn *turn, chat_runtime *runtime, oc_amiga_worker_context *context)
{
    oc_worker_outcome outcome;
    oc_chat_amiga_job job;
    unsigned long seq;
    unsigned long newest;
    long code;
    seq = begin_command(turn, runtime);
    job = runtime->job;
    code = 10L;
    if (job == OC_CHAT_AMIGA_JOB_TEST || job == OC_CHAT_AMIGA_JOB_WATCH) {
        set_error_id(turn, MSG_ERR_SESSION_JOB);
        outcome = OC_WORKER_OUTCOME_FAILED;
    } else {
        outcome = execute_job(turn, runtime, context, &code);
    }
    if (runtime->link.broken) close_link(runtime);
    newest = turn->page.newest_seq;
    turn->command_code = code;
    turn->commands_done++;
    turn->link_authentications = runtime->link.authentications;
    turn->link_drops = runtime->link.drops;
    turn->link_requests = runtime->link.requests;
    turn->link_breaks_cleared = runtime->ws.breaks_cleared;
    turn->done_seq = seq;
    /* The result must reach the window; retry while public memory is short. */
    while (!oc_amiga_worker_progress(context, OC_CHAT_AMIGA_STAGE_DONE, (unsigned long)outcome)) {
        if (oc_amiga_worker_cancel_requested(context)) break;
        Delay(25UL);
    }
    runtime->cmd_seq = 0UL;
    turn->progress_seq = 0UL;
    if (turn->page_text != NULL) FreeVec(turn->page_text);
    turn->page_text = NULL;
    /* The live view follows what the window shows now. */
    if (outcome == OC_WORKER_OUTCOME_COMPLETED) {
        if (job == OC_CHAT_AMIGA_JOB_CREATE && turn->created_key[0] != '\0') {
            copy_text(runtime->config.session_key, sizeof(runtime->config.session_key),
                turn->created_key);
            runtime->known_newest_seq = 0UL;
            runtime->live.known_newest_seq = 0UL;
        } else if (job == OC_CHAT_AMIGA_JOB_HISTORY || job == OC_CHAT_AMIGA_JOB_NAVIGATE) {
            runtime->known_newest_seq = newest;
            runtime->live.known_newest_seq = newest;
        }
    }
}

/* Subscribes the idle connection to the open session (and leaves the old). */
static void idle_subscription(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    oc_chat_link_subscription wanted)
{
    oc_amiga_ws *ws;
    oc_amiga_ws_status status;
    oc_gateway_frame frame;
    oc_chat_signal signal;
    oc_result decoded;
    oc_worker_outcome outcome;
    char request_id[12];
    long code;
    ws = &runtime->ws;
    if (wanted == OC_CHAT_LINK_SWITCH || wanted == OC_CHAT_LINK_UNSUBSCRIBE) {
        /* Fire and forget: the answer carries an id nobody waits for. */
        if (!take_id(runtime, request_id, sizeof(request_id)) ||
            oc_build_sessions_messages_unsubscribe_request(runtime->json, sizeof(runtime->json),
                request_id, runtime->link.subscribed_key) != OC_OK ||
            !send_text(runtime, context, runtime->json))
            return;
        oc_chat_link_unsubscribed(&runtime->link);
        if (wanted == OC_CHAT_LINK_UNSUBSCRIBE) return;
    }
    if (!take_id(runtime, request_id, sizeof(request_id)) ||
        oc_build_sessions_messages_subscribe_request(runtime->json, sizeof(runtime->json), request_id,
            runtime->config.session_key) != OC_OK ||
        !send_text(runtime, context, runtime->json))
        return;
    for (;;) {
        status = next_text(runtime, context, 0);
        if (cancelled(context)) return;
        if (status == OC_AMIGA_WS_OVERSIZED) {
            oc_history_live_lost(&runtime->live);
            continue;
        }
        if (status != OC_AMIGA_WS_MESSAGE) return;
        /* A chat or agent event is never the answer. */
        if (!stream_frame(runtime) &&
            oc_decode_gateway_frame_with_tokens((const char *)ws->reader.message,
                ws->reader.message_length, &frame, runtime->gateway_tokens,
                CHAT_GATEWAY_TOKEN_CAPACITY) == OC_OK &&
            frame.kind == OC_GATEWAY_FRAME_RESPONSE && strcmp(frame.id, request_id) == 0)
            break;
        decoded = session_signal(runtime, &signal);
        (void)oc_history_live_feed(&runtime->live, decoded, &signal);
        (void)route_run_frame(runtime);
    }
    /* An older Gateway without the method still broadcasts chat events, so
     * a refused subscription is remembered too instead of being retried. */
    oc_chat_link_subscribed(&runtime->link, runtime->config.session_key);
    runtime->live_run[0] = '\0';
    if (turn->tail_dirty) runtime->live.refresh = 1;
    if (!runtime->live.refresh && runtime->known_newest_seq != 0UL) {
        /* A one-message probe closes the gap since the previous connection. */
        code = 0L;
        outcome = run_history_page(turn, runtime, context, &code, 0UL, 1U);
        if (outcome != OC_WORKER_OUTCOME_COMPLETED) {
            if (turn->page_text != NULL) FreeVec(turn->page_text);
            turn->page_text = NULL;
            runtime->live.refresh = 1;
            return;
        }
        if (turn->page.newest_seq > runtime->known_newest_seq) runtime->live.refresh = 1;
        if (turn->tail_dirty) runtime->live.refresh = 1;
        FreeVec(turn->page_text);
        turn->page_text = NULL;
    }
}

/*
 * The window's activity check (oc_chat_activity.h): the active roster's
 * first page, read as idle work and handed over with STAGE_ACTIVITY. It
 * uses the result fields of a list job, which no command uses while the
 * worker is idle; the window reads them while the event is handled. A
 * command posted meanwhile interrupts it; it then runs again when idle.
 */
static void idle_activity_check(oc_chat_amiga_turn *turn, chat_runtime *runtime,
    oc_amiga_worker_context *context)
{
    oc_worker_outcome outcome;
    oc_chat_amiga_job job;
    unsigned long wanted;
    long code;
    wanted = turn->activity_check_seq;
    job = runtime->job;
    /* Not SESSIONS: run_request then asks for offset 0 of the active list. */
    runtime->job = OC_CHAT_AMIGA_JOB_NAVIGATE;
    turn->sessions_view = 0;
    turn->session_count = 0U;
    code = 0L;
    outcome = run_request(turn, runtime, context, &code, OC_CHAT_AMIGA_JOB_SESSIONS,
        turn->sessions_error, sizeof(turn->sessions_error));
    runtime->job = job;
    if (command_posted(runtime) || oc_amiga_worker_cancel_requested(context)) return;
    runtime->activity_checked = wanted;
    (void)oc_amiga_worker_progress(context, OC_CHAT_AMIGA_STAGE_ACTIVITY,
        outcome == OC_WORKER_OUTCOME_COMPLETED ? OC_CHAT_AMIGA_ACTIVITY_ROSTER
            : OC_CHAT_AMIGA_ACTIVITY_CHECK_FAILED);
    turn->session_count = 0U;
}

/* One slice of the idle connection: subscription, tail, events, keepalive. */
static void idle_step(oc_chat_amiga_turn *turn, chat_runtime *runtime, oc_amiga_worker_context *context)
{
    oc_amiga_ws *ws;
    oc_amiga_ws_status status;
    oc_chat_link_subscription wanted;
    oc_chat_signal signal;
    oc_result decoded;
    oc_history_live_action action;
    unsigned long now;
    long code;
    ws = &runtime->ws;
    wanted = oc_chat_link_subscription_for(&runtime->link, runtime->live_updates,
        runtime->config.session_key);
    if (wanted != OC_CHAT_LINK_SUBSCRIBED) {
        idle_subscription(turn, runtime, context, wanted);
        return;
    }
    turn->live_gaps = runtime->live.gaps;
    turn->live_lost = runtime->live.lost;
    if (turn->activity_check_seq != runtime->activity_checked) {
        idle_activity_check(turn, runtime, context);
        return;
    }
    if (runtime->live_updates && runtime->link.subscribed_key[0] != '\0' &&
            oc_history_live_take_refresh(&runtime->live)) {
        code = 0L;
        if (hand_over_tail(turn, runtime, context, &code) == OC_WORKER_OUTCOME_COMPLETED) {
            runtime->live_run[0] = '\0';
            turn->response[0] = '\0';
        }
        return;
    }
    status = read_frame(runtime, CHAT_IDLE_SLICE_MS, NULL, NULL);
    now = now_seconds();
    if (status == OC_AMIGA_WS_IDLE) {
        oc_chat_link_keepalive keep;
        keep = oc_chat_link_idle(&runtime->link, now);
        if (keep == OC_CHAT_LINK_PING) {
            if (!oc_amiga_ws_send(ws, OC_WS_OPCODE_PING, (const unsigned char *)"keepalive", 9U,
                    NULL, NULL))
                oc_chat_link_mark_broken(&runtime->link);
        } else if (keep == OC_CHAT_LINK_DEAD) {
            oc_chat_link_mark_broken(&runtime->link);
        }
        return;
    }
    if (status == OC_AMIGA_WS_FAILED || status == OC_AMIGA_WS_CLOSED) {
        oc_chat_link_mark_broken(&runtime->link);
        return;
    }
    oc_chat_link_traffic(&runtime->link, now);
    if (status == OC_AMIGA_WS_OVERSIZED) {
        oc_history_live_lost(&runtime->live);
        turn->tail_dirty = 1;
        return;
    }
    if (status != OC_AMIGA_WS_MESSAGE || ws->reader.message_opcode != OC_WS_OPCODE_TEXT) return;
    observe_reply(runtime);
    observe_activity(runtime);
    if (!runtime->live_updates) {
        /* Live view off: only the numbering is kept and the own runs are
         * followed; other clients' output is not shown. */
        track_sequence(runtime);
        (void)route_run_frame(runtime);
        return;
    }
    decoded = session_signal(runtime, &signal);
    action = oc_history_live_feed(&runtime->live, decoded, &signal);
    if (decoded == OC_BUFFER_TOO_SMALL ||
        (decoded == OC_OK && (signal.kind == OC_CHAT_SIGNAL_MESSAGE ||
            signal.kind == OC_CHAT_SIGNAL_RUN_END)))
        turn->tail_dirty = 1;
    if (route_run_frame(runtime)) return;
    if (action == OC_HISTORY_LIVE_TEXT) apply_live_output(runtime);
}

/* Tells the idle window about link changes (never during a command). */
static void report_link(oc_chat_amiga_turn *turn, chat_runtime *runtime, oc_amiga_worker_context *context)
{
    unsigned int state;
    if (!runtime->ever_connected && !runtime->idle_connect) return;
    if (oc_chat_link_usable(&runtime->link)) state = 1U;
    else if (runtime->link.refused) state = 2U;
    else state = 0U;
    if (state == runtime->reported_link) return;
    runtime->reported_link = state;
    if (state == 1U) turn->error[0] = '\0';
    turn->link_authentications = runtime->link.authentications;
    turn->link_drops = runtime->link.drops;
    turn->link_requests = runtime->link.requests;
    turn->link_breaks_cleared = runtime->ws.breaks_cleared;
    (void)oc_amiga_worker_progress(context, OC_CHAT_AMIGA_STAGE_LINK, (unsigned long)state);
}

/*
 * The window's lifetime connection. Commands run as they are posted; in
 * between, the connection listens (live view when enabled), answers the
 * Gateway's pings, probes a quiet line, and reconnects with backoff after a
 * loss. Only cancellation of the whole worker ends the loop.
 */
static oc_worker_outcome run_session(
    oc_chat_amiga_turn *turn,
    chat_runtime *runtime,
    oc_amiga_worker_context *context,
    long *code)
{
    runtime->reported_link = 0xFFFFU;
    *code = 50L;
    for (;;) {
        if (oc_amiga_worker_cancel_requested(context)) break;
        if (command_posted(runtime)) {
            run_command(turn, runtime, context);
            continue;
        }
        if (!runtime->link.up) {
            /* Background reconnects only after the window was connected
             * once (or asked for an idle connection); before that its own
             * retry timer posts commands. */
            if ((runtime->ever_connected || runtime->idle_connect) &&
                    oc_chat_link_background_due(&runtime->link, now_seconds())) {
                runtime->interruptible = 1;
                (void)ensure_link(turn, runtime, context, 1U);
                runtime->interruptible = 0;
            } else {
                Delay(10UL);
            }
        } else {
            runtime->interruptible = 1;
            idle_step(turn, runtime, context);
            runtime->interruptible = 0;
            if (runtime->link.broken) close_link(runtime);
        }
        if (!command_posted(runtime)) report_link(turn, runtime, context);
    }
    if (runtime->link.up) close_link(runtime);
    *code = 0L;
    return OC_WORKER_OUTCOME_CANCELLED;
}

oc_worker_outcome oc_chat_amiga_worker_body(
    oc_amiga_worker_context *context,
    void *user,
    long *code)
{
    oc_chat_amiga_turn *turn;
    chat_runtime *runtime;
    unsigned char *message_storage;
    oc_drbg drbg;
    oc_random_source source;
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_identity identity;
    struct DateStamp stamp;
    oc_worker_outcome outcome;

    turn = (oc_chat_amiga_turn *)user;
    *code = 10L;
    if (turn == NULL) return OC_WORKER_OUTCOME_FAILED;
    /* The window released the previous page before starting this worker. */
    turn->page_text = NULL;
    reset_results(turn);
    turn->response[0] = '\0';
    turn->response_truncated = 0;
    turn->live_session_key[0] = '\0';
    turn->live_refreshes = 0UL;
    turn->live_gaps = 0UL;
    turn->live_lost = 0UL;
    runtime = (chat_runtime *)AllocVec((ULONG)sizeof(*runtime), MEMF_PUBLIC | MEMF_CLEAR);
    message_storage = (unsigned char *)AllocVec((ULONG)CHAT_MESSAGE_CAPACITY, MEMF_ANY);
    if (runtime == NULL || message_storage == NULL) {
        if (runtime != NULL) FreeVec(runtime);
        if (message_storage != NULL) FreeVec(message_storage);
        set_error_id(turn, MSG_ERR_CONNECTION_MEMORY);
        return OC_WORKER_OUTCOME_FAILED;
    }
    memset(seed, 0, sizeof(seed));
    memset(&identity, 0, sizeof(identity));
    oc_drbg_init(&drbg);
    oc_drbg_random_source(&source, &drbg);
    /* Initialized first so cleanup is uniform; the source fails until seeded. */
    oc_amiga_ws_init(&runtime->ws, runtime->stream, sizeof(runtime->stream),
        message_storage, (size_t)CHAT_MESSAGE_CAPACITY, runtime->wire, sizeof(runtime->wire), &source);
    /* The worker's own copy: the window may edit turn->config meanwhile. */
    memcpy(&runtime->config, &turn->config, sizeof(runtime->config));
    runtime->job = turn->job;
    runtime->turn = turn;
    runtime->worker = context;
    runtime->drbg = &drbg;
    runtime->source = &source;
    runtime->identity = &identity;
    runtime->session = turn->session_mode;
    runtime->idle_connect = turn->idle_connect;
    runtime->live_updates = turn->live_updates;
    runtime->known_newest_seq = turn->known_newest_seq;
    oc_chat_link_init(&runtime->link);
    oc_chat_run_table_init(&runtime->runs);
    oc_chat_activity_gate_reset(&runtime->activity_gate);
    runtime->activity_checked = turn->activity_check_seq;
    oc_history_live_init(&runtime->live, runtime->known_newest_seq);
    Forbid();
    chat_active = runtime;
    Permit();
    outcome = OC_WORKER_OUTCOME_FAILED;

    if (!runtime->session && runtime->job == OC_CHAT_AMIGA_JOB_TEST) {
        /* The test needs no identity or credentials, only connection
         * randomness for the WebSocket key and masks. */
        DateStamp(&stamp);
        oc_drbg_mix(&drbg, &stamp, sizeof(stamp));
        if (turn->has_entropy) oc_drbg_mix(&drbg, turn->entropy, sizeof(turn->entropy));
        wipe(turn->entropy, sizeof(turn->entropy));
        turn->has_entropy = 0;
        outcome = run_test(turn, runtime, context, code, &source);
        goto cleanup;
    }
    if (!runtime->session && runtime->job == OC_CHAT_AMIGA_JOB_WATCH) {
        /* The live view is part of the persistent session now. */
        set_error_id(turn, MSG_ERR_LIVE_SESSION);
        goto cleanup;
    }
    oc_chat_amiga_files_obtain();
    if (oc_keystore_load_seed(runtime->config.identity_path, seed) != OC_KEYSTORE_OK) {
        oc_chat_amiga_files_release();
        set_error_id(turn, MSG_ERR_IDENTITY);
        goto cleanup;
    }
    oc_chat_amiga_files_release();
    if (oc_identity_from_seed(&identity, seed) != OC_IDENTITY_OK) {
        set_error_id(turn, MSG_ERR_IDENTITY);
        goto cleanup;
    }
    /* Device seed keeps keys and masks unpredictable to others; collected
     * input-event entropy and run state make every job distinct. */
    oc_drbg_mix(&drbg, seed, sizeof(seed));
    wipe(seed, sizeof(seed));
    if (turn->has_entropy) oc_drbg_mix(&drbg, turn->entropy, sizeof(turn->entropy));
    if (!runtime->session) {
        wipe(turn->entropy, sizeof(turn->entropy));
        turn->has_entropy = 0;
    }
    DateStamp(&stamp);
    oc_drbg_mix(&drbg, &stamp, sizeof(stamp));
    oc_drbg_mix(&drbg, turn->message, strlen(turn->message));

    /* Missing or foreign credentials fail before any connection. */
    if (!load_credentials(turn, runtime)) goto cleanup;
    oc_credential_wipe(&runtime->credential);
    /* Only a check: every login chooses (and checks) again. */
    oc_pairing_wipe(&runtime->pairing);
    oc_amiga_worker_progress(context, 1U, 0UL);
    if (runtime->session) {
        outcome = run_session(turn, runtime, context, code);
        goto cleanup;
    }
    outcome = execute_job(turn, runtime, context, code);

cleanup:
    Forbid();
    chat_active = NULL;
    Permit();
    oc_amiga_ws_close(&runtime->ws, 1000U);
    turn->link_authentications = runtime->link.authentications;
    turn->link_drops = runtime->link.drops;
    turn->link_requests = runtime->link.requests;
    turn->link_breaks_cleared = runtime->ws.breaks_cleared;
    /* A session hands pages over and frees them itself; none may survive it. */
    if (runtime->session && turn->page_text != NULL) {
        FreeVec(turn->page_text);
        turn->page_text = NULL;
    }
    oc_credential_wipe(&runtime->credential);
    oc_identity_wipe(&identity);
    oc_drbg_wipe(&drbg);
    wipe(seed, sizeof(seed));
    wipe(runtime, sizeof(*runtime));
    FreeVec(runtime);
    FreeVec(message_storage);
    return outcome;
}

/* --- The window's side ---------------------------------------------------- */

int oc_chat_amiga_start(oc_amiga_worker *worker, oc_chat_amiga_turn *turn)
{
    oc_worker_request request;
    oc_worker_request_init(&request, 1U, "/openclaw", turn->config.port);
    return oc_amiga_worker_start(worker, &request, oc_chat_amiga_worker_body, turn) == OC_WORKER_OK;
}

void oc_chat_amiga_post(oc_chat_amiga_turn *turn)
{
    Forbid();
    turn->command_seq++;
    Permit();
}

void oc_chat_amiga_post_pending(oc_chat_amiga_turn *turn)
{
    turn->done_seq = turn->command_seq;
    turn->command_seq++;
}

void oc_chat_amiga_post_undo(oc_chat_amiga_turn *turn)
{
    turn->command_seq = turn->done_seq;
}

void oc_chat_amiga_abort_command(oc_chat_amiga_turn *turn)
{
    Forbid();
    turn->abort_seq = turn->command_seq;
    Permit();
}

void oc_chat_amiga_check_activity(oc_chat_amiga_turn *turn)
{
    Forbid();
    turn->activity_check_seq++;
    Permit();
}

unsigned long oc_chat_amiga_stop(
    oc_amiga_worker *worker,
    struct MsgPort *port,
    oc_amiga_worker_overdue_fn overdue,
    void *overdue_user)
{
    return oc_amiga_worker_stop(worker, port, OC_AMIGA_WORKER_STOP_ROUND_TICKS,
        overdue, overdue_user);
}
