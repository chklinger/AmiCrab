/*
 * Gateway terminal windows (1.0.17): see include/openclaw/oc_term_amiga.h.
 *
 * Two halves share one MEMF_PUBLIC block (term_shared) under a semaphore:
 *
 *   - the worker process (term_worker_body) owns the terminal's own
 *     WebSocket (oc_ws_term_amiga.h), logs in with the chat's identity and
 *     device token, asks for and stores the operator.admin approval, and
 *     runs the sessions through oc_term_link;
 *   - the window side (the chat program's task) owns the Intuition
 *     windows, the screens of their text (oc_term_screen) and the
 *     keyboard, mouse and clipboard.
 *
 * Each window is a slot with a generation. Per slot the window writes its
 * wish (in use, size) and its typed bytes into a ring; the worker writes
 * the PTY's output and its own notes (UTF-8, as if the PTY had sent them)
 * into the other ring and the slot's state. Both rings are bounded: a full
 * input ring refuses more keys, a full output ring stops the worker from
 * reading the socket until the window caught up (the Gateway then pauses
 * the PTY itself). The worker signals the window task with the worker
 * port's signal; the window signals the worker with a signal the worker
 * allocated. Nothing in here logs a token: TERMLOG= gets states, sizes,
 * counters and the windows' visible text.
 */
#include <stdio.h>
#include <string.h>

#include <devices/inputevent.h>
#include <dos/dos.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <graphics/gfx.h>
#include <graphics/gfxbase.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <graphics/view.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <libraries/iffparse.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/iffparse.h>
#include <proto/intuition.h>
#include <proto/keymap.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_chat_window_amiga.h"
#include "openclaw/oc_config.h"
#include "openclaw/oc_connect_auth.h"
#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_token_file.h"
#include "openclaw/oc_drbg.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_keystore.h"
#include "openclaw/oc_term_amiga.h"
#include "openclaw/oc_term_grant.h"
#include "openclaw/oc_term_keys.h"
#include "openclaw/oc_term_link.h"
#include "openclaw/oc_term_pens.h"
#include "openclaw/oc_term_proto.h"
#include "openclaw/oc_term_screen.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_version.h"
#include "openclaw/oc_worker_amiga.h"
#include "openclaw/oc_ws_term_amiga.h"

struct Library *GadToolsBase = NULL;
struct Library *KeymapBase = NULL;
/* oc_chat_window_amiga.c: opened only while the clipboard is used. */
extern struct Library *IFFParseBase;

#define TERM_INPUT_RING 4096U
#define TERM_OUTPUT_RING 32768U
/* Output from the PTY leaves this much room for the worker's own notes. */
#define TERM_NOTICE_RESERVE 2048U
/* The scrollback (1.0.19): each window's history lives in a memory pool
 * of its own, taken line by line as output arrives. It never takes the
 * last of the machine's memory: below these reserves of free memory the
 * history stops growing and reuses its oldest lines (oc_term_screen.h). */
#define TERM_POOL_PUDDLE 16384UL
#define TERM_POOL_THRESHOLD 4096UL
#define TERM_RESERVE_ANY 524288UL
#define TERM_RESERVE_FAST 262144UL
#define TERM_RESERVE_CHIP 524288UL
/* Bytes one window takes from its ring per round, so the chat stays
 * responsive while a shell prints a lot. */
#define TERM_FEED_CHUNK 8192U
/* While a full chunk still waits, the window redraws at most this often
 * (ticks): a burst is drawn in fewer, larger steps. */
#define TERM_RENDER_TICKS 3UL
#define TERM_PASTE_MAX 65536UL

#define TERM_MESSAGE_CAPACITY 262144UL
#define TERM_STREAM_CAPACITY 16384U
#define TERM_WIRE_CAPACITY 16384U
#define TERM_JSON_CAPACITY 8192U
#define TERM_TOKENS 256U
#define TERM_SLICE_MS 40U
#define TERM_KEEPALIVE_S 25UL
#define TERM_ANSWER_TIMEOUT_S 60UL
/* A terminal request unanswered this long drops the connection (B-W14). */
#define TERM_REQUEST_TIMEOUT_S 60UL
#define TERM_IDLE_CLOSE_S 2UL
/* The worker's clock (ticks, 1/50 s) never goes back and one reading adds
 * at most this much (M2): a DateStamp set back or forward never fakes a
 * timeout. The waits read it per socket slice (40-200 ms); only a single
 * blocking call longer than 5 s (a send to a stalled peer) is counted
 * short, which can only lengthen a timeout, never cut it short. */
#define TERM_CLOCK_STEP_TICKS 250UL
#define TERM_CLOCK_START_TICKS (3600UL * 50UL)
/* Output wakes the window per this many bytes or ticks (1/50 s) at the
 * latest, and at once when the socket goes quiet: a shell printing line by
 * line is drawn in batches (one blit per batch, not per line), typing is
 * echoed within one socket slice. */
#define TERM_WAKE_BYTES 2048UL
#define TERM_WAKE_TICKS 3UL

enum {
    TERM_STATE_WAIT = 0,
    TERM_STATE_OPEN = 1,
    TERM_STATE_ENDED = 2
};

typedef struct term_slot {
    /* Written by the window. */
    int in_use;
    unsigned long generation;
    unsigned int cols;
    unsigned int rows;
    /* The agent of the chat the window was opened from ("" = none). */
    char agent_id[OC_TERM_AGENT_CAPACITY];
    unsigned char input[TERM_INPUT_RING];
    size_t input_head;
    size_t input_count;
    /* 1 while the window waits for room in the input ring (a paste, B-W13):
     * the worker wakes it once it took input, so it never spins. */
    int input_waiting;
    /* Written by the worker. */
    unsigned char output[TERM_OUTPUT_RING];
    size_t output_head;
    size_t output_count;
    int state;
    unsigned long state_generation;
    /* The owner agent the Gateway reported for the open PTY. */
    char opened_agent[OC_TERM_AGENT_CAPACITY];
} term_slot;

typedef struct term_shared {
    struct SignalSemaphore lock;
    struct Task *window_task;
    ULONG window_signal;
    struct Task *worker_task;
    ULONG worker_signal;
    oc_chat_amiga_config config;
    unsigned char entropy[32];
    int has_entropy;
    term_slot slots[OC_TERM_SLOTS];
    /* Proof counters (worker). */
    unsigned long connects;
    unsigned long admin_logins;
    unsigned long upgrades_requested;
    unsigned long upgrades_approved;
    unsigned long frames;
    unsigned long frames_skipped;
    /* Error answers to terminal.input / terminal.resize, and connections
     * dropped for an unanswered request (B-W14). */
    unsigned long inputs_failed;
    unsigned long resizes_failed;
    unsigned long requests_overdue;
    /* Approvals whose grant marker could not be written (B-W16). */
    unsigned long grants_unsaved;
    char request_id[OC_TERM_REQUEST_ID_CAPACITY];
    unsigned long request_seq;
    /* 1 while a session is opening or open or a close is unanswered
     * (quitting waits a moment for the closes). */
    int sessions_busy;
    /* 1 while the worker serves a connection made with config (from
     * reading it to the end of its sessions, the idle wait included):
     * a window for another Gateway must not join it (#6). */
    int serving;
} term_shared;

/* --- Shared rings (callers hold the lock) ----------------------------- */

static size_t ring_room(size_t count, size_t capacity)
{
    return capacity - count;
}

/* Copies in at most two pieces (no division per byte on a 68020). */
static size_t ring_put(unsigned char *ring, size_t capacity, size_t head, size_t *count,
    const unsigned char *data, size_t length)
{
    size_t n = ring_room(*count, capacity);
    size_t at;
    size_t first;
    if (length < n) n = length;
    if (n == 0U) return 0U;
    at = head + *count;
    if (at >= capacity) at -= capacity;
    first = capacity - at < n ? capacity - at : n;
    memcpy(ring + at, data, first);
    if (first < n) memcpy(ring, data + first, n - first);
    *count += n;
    return n;
}

static size_t ring_take(const unsigned char *ring, size_t capacity, size_t *head, size_t *count,
    unsigned char *output, size_t length)
{
    size_t n = *count < length ? *count : length;
    size_t first;
    if (n == 0U) return 0U;
    first = capacity - *head < n ? capacity - *head : n;
    memcpy(output, ring + *head, first);
    if (first < n) memcpy(output + first, ring, n - first);
    *head += n;
    if (*head >= capacity) *head -= capacity;
    *count -= n;
    return n;
}

static void wipe(void *data, size_t length)
{
    volatile unsigned char *p = (volatile unsigned char *)data;
    while (length-- > 0U) *p++ = 0U;
}

/* wipe for a large AllocVec block (longword aligned): four bytes a step,
 * so 256 KiB take a fraction of the time on a 68000. */
static void wipe_words(void *data, unsigned long length)
{
    volatile unsigned long *p = (volatile unsigned long *)data;
    unsigned long n = length / 4UL;
    while (n-- > 0UL) *p++ = 0UL;
    wipe((unsigned char *)data + (length & ~3UL), (size_t)(length & 3UL));
}

static void copy_text(char *output, size_t capacity, const char *text)
{
    size_t n = strlen(text);
    if (n >= capacity) n = capacity - 1U;
    memcpy(output, text, n);
    output[n] = '\0';
}

/* ======================================================================
 * The worker
 * ==================================================================== */

typedef enum term_auth {
    TERM_AUTH_OK = 0,
    TERM_AUTH_UNREACHABLE = 1,
    TERM_AUTH_REFUSED = 2,
    TERM_AUTH_CANCELLED = 3
} term_auth;

typedef struct term_runtime {
    unsigned char stream[TERM_STREAM_CAPACITY];
    unsigned char wire[TERM_WIRE_CAPACITY];
    char json[TERM_JSON_CAPACITY];
    char connect_request[4096];
    char notice[1024];
    char latin[OC_TERM_TEXT_CAPACITY + 64U];
    oc_json_token tokens[TERM_TOKENS];
    oc_term_frame frame;
    oc_term_event event;
    oc_term_hello hello;
    oc_term_link link;
    oc_amiga_ws ws;
    int ws_open;
    oc_chat_amiga_config config;
    oc_credential credential;
    oc_identity identity;
    char grant_path[OC_TERM_GRANT_PATH_CAPACITY];
    term_shared *shared;
    oc_amiga_worker_context *context;
    oc_drbg drbg;
    oc_random_source source;
    oc_term_want want[OC_TERM_SLOTS];
    unsigned char input_copy[OC_TERM_SLOTS][OC_TERM_INPUT_CHUNK];
    const unsigned char *input_view[OC_TERM_SLOTS];
    size_t input_length[OC_TERM_SLOTS];
    size_t input_taken[OC_TERM_SLOTS];
    /* The generation of each slot whose end was already reported. */
    unsigned long done_generation[OC_TERM_SLOTS];
    /* The generation that already got the "connecting" note. */
    unsigned long greeted_generation[OC_TERM_SLOTS];
    /* PTY output not yet in a ring (inside ws's message). */
    const unsigned char *pending_data;
    size_t pending_length;
    unsigned int pending_slot;
    unsigned long pending_generation;
    unsigned long quiet_since;
    int ping_out;
    unsigned long skipped_notice_at;
    /* Output put into rings since the window was last woken. */
    unsigned long unsignalled;
    unsigned long woken_at;
    /* Monotonic elapsed ticks for every wait of the worker (M2). */
    oc_term_clock clock;
    /* The request timeout's clock (B-W14, M1): elapsed ticks without the
     * time the link did not read the socket (a window catching up), so
     * answers that wait unread in the socket meanwhile never count. */
    oc_term_clock request_clock;
} term_runtime;

static int term_cancelled(void *context)
{
    return oc_amiga_worker_cancel_requested((oc_amiga_worker_context *)context);
}

/* DateStamp in ticks; it wraps (modulo 2^32) and jumps when the clock is
 * set, so it is only ever read through rt->clock. */
static unsigned long datestamp_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return ((unsigned long)stamp.ds_Days * 1440UL + (unsigned long)stamp.ds_Minute) * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

/* Ticks since the worker started; never back, bounded steps (M2). */
static unsigned long now_ticks(term_runtime *rt)
{
    return oc_term_clock_read(&rt->clock, datestamp_ticks(), TERM_CLOCK_STEP_TICKS);
}

/* Seconds on the same clock (never 0: 0 means "not set" to callers). */
static unsigned long now_seconds(term_runtime *rt)
{
    return now_ticks(rt) / 50UL;
}

static void wake_window(term_runtime *rt)
{
    rt->unsignalled = 0UL;
    rt->woken_at = now_ticks(rt);
    if (rt->shared->window_task != NULL) Signal(rt->shared->window_task, rt->shared->window_signal);
}


static int slot_wanted(term_runtime *rt, unsigned int s)
{
    term_slot *slot = &rt->shared->slots[s];
    /* An ended window (also one the window side ended, F-M1) never gets a
     * session from a later worker. */
    return slot->in_use && slot->generation != 0UL && slot->generation != rt->done_generation[s] &&
        !(slot->state == TERM_STATE_ENDED && slot->state_generation == slot->generation);
}

static int any_wanted(term_runtime *rt)
{
    unsigned int s;
    int any = 0;
    ObtainSemaphore(&rt->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (slot_wanted(rt, s)) any = 1;
    ReleaseSemaphore(&rt->shared->lock);
    return any;
}

/* A note for a slot, written into its output like PTY output: bold, on a
 * line of its own. text is catalog Latin-1; buffer (capacity > 32) is the
 * caller's. Lock held. */
static void slot_notice_locked(term_slot *slot, char *buffer, size_t capacity, const char *text)
{
    size_t length;
    strcpy(buffer, "\r\n\033[0;1m");
    length = strlen(buffer);
    length += oc_text_latin1_to_utf8(buffer + length, capacity - length - 16U, text);
    strcpy(buffer + length, "\033[0m\r\n");
    length += 6U;
    (void)ring_put(slot->output, TERM_OUTPUT_RING, slot->output_head, &slot->output_count,
        (const unsigned char *)buffer, length);
}

static void put_notice_locked(term_runtime *rt, unsigned int s, const char *text)
{
    slot_notice_locked(&rt->shared->slots[s], rt->notice, sizeof(rt->notice), text);
}

/* The note to every window that waits for this connection. */
static void notice_wanting(term_runtime *rt, const char *text)
{
    unsigned int s;
    ObtainSemaphore(&rt->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (slot_wanted(rt, s)) put_notice_locked(rt, s, text);
    ReleaseSemaphore(&rt->shared->lock);
    wake_window(rt);
}

static void set_state_locked(term_runtime *rt, unsigned int s, unsigned long generation, int state)
{
    term_slot *slot = &rt->shared->slots[s];
    if (slot->generation != generation) return;
    slot->state = state;
    slot->state_generation = generation;
}

/* The session of slot s (generation) ended: the note, then ENDED. */
static void end_slot(term_runtime *rt, unsigned int s, unsigned long generation, const char *text)
{
    term_slot *slot;
    if (s >= OC_TERM_SLOTS) return;
    slot = &rt->shared->slots[s];
    ObtainSemaphore(&rt->shared->lock);
    if (slot->generation == generation) {
        if (text != NULL && text[0] != '\0') put_notice_locked(rt, s, text);
        set_state_locked(rt, s, generation, TERM_STATE_ENDED);
        /* Whatever was typed and not sent stays unsent. */
        slot->input_count = 0U;
        slot->input_waiting = 0;
    }
    ReleaseSemaphore(&rt->shared->lock);
    rt->done_generation[s] = generation;
    wake_window(rt);
}

static void end_wanting(term_runtime *rt, const char *text)
{
    unsigned int s;
    unsigned long generation[OC_TERM_SLOTS];
    int wanted[OC_TERM_SLOTS];
    ObtainSemaphore(&rt->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        wanted[s] = slot_wanted(rt, s);
        generation[s] = rt->shared->slots[s].generation;
    }
    ReleaseSemaphore(&rt->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (wanted[s]) end_slot(rt, s, generation[s], text);
}

static void greet_wanting(term_runtime *rt)
{
    unsigned int s;
    ObtainSemaphore(&rt->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        term_slot *slot = &rt->shared->slots[s];
        if (!slot_wanted(rt, s) || rt->greeted_generation[s] == slot->generation) continue;
        rt->greeted_generation[s] = slot->generation;
        put_notice_locked(rt, s, oc_text(MSG_TERM_CONNECTING));
        set_state_locked(rt, s, slot->generation, TERM_STATE_WAIT);
    }
    ReleaseSemaphore(&rt->shared->lock);
    wake_window(rt);
}

/* A Gateway text (UTF-8) in a catalog template, Latin-1. */
static const char *format_gateway(term_runtime *rt, unsigned long id, const char *utf8)
{
    char display[OC_TERM_TEXT_CAPACITY];
    oc_term_text_for_display(utf8 != NULL ? utf8 : "", display, sizeof(display));
    return oc_text_format(rt->latin, sizeof(rt->latin), id, display, NULL);
}

static void close_ws(term_runtime *rt)
{
    if (!rt->ws_open) return;
    oc_term_ws_close(&rt->ws, 1000U);
    rt->ws_open = 0;
    rt->pending_length = 0U;
}

/* Next message within timeout_s; IDLE when none came. */
static oc_amiga_ws_status next_message(term_runtime *rt, unsigned long timeout_s)
{
    unsigned long started = now_seconds(rt);
    for (;;) {
        oc_amiga_ws_status status = oc_term_ws_next(&rt->ws, 200U, term_cancelled, rt->context);
        if (status == OC_AMIGA_WS_MESSAGE || status == OC_AMIGA_WS_FAILED || status == OC_AMIGA_WS_CLOSED)
            return status;
        if (term_cancelled(rt->context)) return OC_AMIGA_WS_FAILED;
        if (now_seconds(rt) - started > timeout_s) return OC_AMIGA_WS_IDLE;
    }
}

static int send_text(term_runtime *rt, const char *json, size_t length)
{
    return oc_term_ws_send(&rt->ws, OC_WS_OPCODE_TEXT, (const unsigned char *)json, length,
        term_cancelled, rt->context);
}

static int load_credential(term_runtime *rt)
{
    oc_credstore_result loaded;
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    /* Review #5: only over the transport and pin it was paired with. */
    if (!oc_token_transport_of(rt->config.secure, rt->config.tls_fingerprint, transport,
            sizeof(transport)))
        return 0;
    oc_chat_amiga_files_obtain();
    loaded = oc_credstore_load_for(rt->config.credential_path, rt->config.gateway_id, transport,
        &rt->credential);
    oc_chat_amiga_files_release();
    if (loaded != OC_CREDSTORE_OK || rt->credential.token_kind != OC_CREDSTORE_TOKEN_DEVICE) {
        oc_credential_wipe(&rt->credential);
        return 0;
    }
    return 1;
}

static term_auth authenticate(term_runtime *rt, int admin)
{
    oc_gateway_frame challenge;
    oc_amiga_ws_status status;
    if (!oc_term_ws_open(&rt->ws, rt->config.host, rt->config.port, "/openclaw", rt->config.secure,
            rt->config.tls_fingerprint, &rt->source, term_cancelled, rt->context))
        return term_cancelled(rt->context) ? TERM_AUTH_CANCELLED : TERM_AUTH_UNREACHABLE;
    rt->ws_open = 1;
    rt->shared->connects++;
    status = next_message(rt, 30UL);
    if (status != OC_AMIGA_WS_MESSAGE ||
        oc_decode_gateway_frame_with_tokens((const char *)rt->ws.reader.message, rt->ws.reader.message_length,
            &challenge, rt->tokens, TERM_TOKENS) != OC_OK ||
        strcmp(challenge.event, "connect.challenge") != 0) {
        close_ws(rt);
        return term_cancelled(rt->context) ? TERM_AUTH_CANCELLED : TERM_AUTH_UNREACHABLE;
    }
    if (oc_connect_auth_build_request_scoped(rt->connect_request, sizeof(rt->connect_request),
            &rt->identity, challenge.nonce, challenge.timestamp_ms, "1", OC_APP_VERSION,
            challenge.supports_device_label ? rt->config.display_name : NULL, "deviceToken",
            rt->credential.token, admin ? OC_TERM_SCOPES_CSV : OC_DEVICE_SCOPES_CSV,
            admin ? OC_TERM_SCOPES_JSON : OC_DEVICE_SCOPES_JSON) != OC_OK) {
        wipe(rt->connect_request, sizeof(rt->connect_request));
        close_ws(rt);
        copy_text(rt->hello.error_message, sizeof(rt->hello.error_message), "connect request");
        return TERM_AUTH_REFUSED;
    }
    if (!send_text(rt, rt->connect_request, strlen(rt->connect_request))) {
        wipe(rt->connect_request, sizeof(rt->connect_request));
        close_ws(rt);
        return term_cancelled(rt->context) ? TERM_AUTH_CANCELLED : TERM_AUTH_UNREACHABLE;
    }
    wipe(rt->connect_request, sizeof(rt->connect_request));
    status = next_message(rt, 30UL);
    if (status != OC_AMIGA_WS_MESSAGE) {
        close_ws(rt);
        return term_cancelled(rt->context) ? TERM_AUTH_CANCELLED : TERM_AUTH_UNREACHABLE;
    }
    if (!oc_term_hello_decode((const char *)rt->ws.reader.message, rt->ws.reader.message_length, "1",
            rt->tokens, TERM_TOKENS, &rt->hello)) {
        close_ws(rt);
        copy_text(rt->hello.error_message, sizeof(rt->hello.error_message), "hello");
        return TERM_AUTH_REFUSED;
    }
    if (!rt->hello.ok) {
        close_ws(rt);
        return TERM_AUTH_REFUSED;
    }
    rt->quiet_since = now_seconds(rt);
    rt->ping_out = 0;
    if (admin) rt->shared->admin_logins++;
    return TERM_AUTH_OK;
}

/* The answer to request id within the timeout (events in between are
 * skipped, and do not extend the timeout: #61); 0 on timeout or a broken
 * connection. The approval wait (watch_windows) has no timeout and lasts
 * while a window still wants it. */
static int wait_answer(term_runtime *rt, const char *id, int watch_windows)
{
    unsigned long asked = now_seconds(rt);
    unsigned long quiet = asked;
    for (;;) {
        oc_term_wait_step step;
        oc_amiga_ws_status status = oc_term_ws_next(&rt->ws, 200U, term_cancelled, rt->context);
        if (status == OC_AMIGA_WS_MESSAGE) {
            quiet = now_seconds(rt);
            rt->ping_out = 0;
            if (oc_term_decode((char *)rt->ws.reader.message, rt->ws.reader.message_length, rt->tokens,
                    TERM_TOKENS, &rt->frame) && rt->frame.kind == OC_TERM_FRAME_RESPONSE &&
                strcmp(rt->frame.id, id) == 0)
                return 1;
        } else if (status == OC_AMIGA_WS_FAILED || status == OC_AMIGA_WS_CLOSED) {
            return 0;
        } else if (status == OC_AMIGA_WS_CONTROL) {
            quiet = now_seconds(rt);
            rt->ping_out = 0;
        }
        /* Also after another message: a steady stream of events must not
         * keep the wait alive past its timeout. */
        if (term_cancelled(rt->context)) return 0;
        if (watch_windows && !any_wanted(rt)) return 0;
        step = oc_term_wait_check(now_seconds(rt), asked, quiet,
            watch_windows ? 0UL : TERM_ANSWER_TIMEOUT_S, TERM_KEEPALIVE_S, rt->ping_out);
        if (step == OC_TERM_WAIT_GIVE_UP) return 0;
        if (step == OC_TERM_WAIT_PING) {
            /* Never the blocking send (F-H3): a peer that stopped reading
             * gives the PING up after about ten seconds, a cancel at once. */
            if (!oc_term_ws_ping(&rt->ws, (const unsigned char *)"term", 4U,
                    term_cancelled, rt->context))
                return 0;
            rt->ping_out = 1;
            quiet = now_seconds(rt);
        }
    }
}

/*
 * The live scope upgrade: request, show the approval command, wait. On
 * approval the Gateway's new device token replaces the stored one and the
 * grant marker is written. Returns 1 when approved (connection closed).
 */
static int request_admin(term_runtime *rt)
{
    char request_id[OC_TERM_REQUEST_ID_CAPACITY];
    char new_token[OC_TERM_TOKEN_CAPACITY];
    size_t length;
    int stored;
    int remembered;
    length = oc_term_build_scope_request(rt->json, sizeof(rt->json), "u1");
    if (length == 0U || !send_text(rt, rt->json, length)) {
        end_wanting(rt, oc_text(MSG_TERM_UNREACHABLE));
        return 0;
    }
    rt->shared->upgrades_requested++;
    if (!wait_answer(rt, "u1", 0)) {
        end_wanting(rt, oc_text(MSG_TERM_UNREACHABLE));
        return 0;
    }
    if (!rt->frame.ok || rt->frame.request_id[0] == '\0') {
        end_wanting(rt, format_gateway(rt, MSG_TERM_UPGRADE_REFUSED, rt->frame.error_message[0] != '\0'
            ? rt->frame.error_message : rt->frame.error_code));
        return 0;
    }
    copy_text(request_id, sizeof(request_id), rt->frame.request_id);
    ObtainSemaphore(&rt->shared->lock);
    copy_text(rt->shared->request_id, sizeof(rt->shared->request_id), request_id);
    rt->shared->request_seq++;
    ReleaseSemaphore(&rt->shared->lock);
    notice_wanting(rt, oc_text(MSG_TERM_APPROVAL));
    {
        char display[OC_TERM_REQUEST_ID_CAPACITY];
        oc_term_text_for_display(request_id, display, sizeof(display));
        notice_wanting(rt, oc_text_format(rt->latin, sizeof(rt->latin), MSG_TERM_APPROVE_COMMAND, display, NULL));
    }
    notice_wanting(rt, oc_text(MSG_TERM_APPROVAL_WAIT));
    length = oc_term_build_scope_wait(rt->json, sizeof(rt->json), "u2", request_id);
    if (length == 0U || !send_text(rt, rt->json, length)) {
        end_wanting(rt, oc_text(MSG_TERM_UNREACHABLE));
        return 0;
    }
    if (!wait_answer(rt, "u2", 1)) {
        /* Every window closed (the request stays until it expires on the
         * Gateway), or the connection broke. */
        if (any_wanted(rt)) end_wanting(rt, oc_text(MSG_TERM_UNREACHABLE));
        return 0;
    }
    if (!rt->frame.ok) {
        end_wanting(rt, format_gateway(rt, MSG_TERM_UPGRADE_REFUSED, rt->frame.error_message[0] != '\0'
            ? rt->frame.error_message : rt->frame.error_code));
        return 0;
    }
    if (strcmp(rt->frame.status, "rejected") == 0) {
        end_wanting(rt, oc_text(MSG_TERM_REJECTED));
        return 0;
    }
    if (strcmp(rt->frame.status, "approved") != 0 || !rt->frame.has_device_token) {
        end_wanting(rt, oc_text(MSG_TERM_EXPIRED));
        return 0;
    }
    copy_text(new_token, sizeof(new_token), rt->frame.device_token);
    wipe(rt->frame.device_token, sizeof(rt->frame.device_token));
    wipe(rt->ws.reader.message, rt->ws.reader.message_length);
    oc_chat_amiga_files_obtain();
    stored = oc_credstore_rotate(rt->config.credential_path, rt->config.gateway_id,
        rt->credential.transport, rt->credential.token, new_token) == OC_CREDSTORE_OK;
    /* B-W16: the marker is what lets the next terminal log in with admin
     * at once; without it the owner is asked again. Said, not hidden. */
    remembered = stored && oc_term_grant_save(rt->grant_path, rt->config.gateway_id, new_token);
    oc_chat_amiga_files_release();
    wipe(new_token, sizeof(new_token));
    close_ws(rt);
    if (!stored) {
        end_wanting(rt, oc_text(MSG_TERM_SAVE_FAILED));
        return 0;
    }
    rt->shared->upgrades_approved++;
    if (!remembered) {
        rt->shared->grants_unsaved++;
        notice_wanting(rt, oc_text(MSG_TERM_GRANT_NOT_SAVED));
    }
    notice_wanting(rt, oc_text(MSG_TERM_APPROVED));
    return 1;
}

/* Puts PTY output for a slot into its ring as far as it fits. */
static void push_pending(term_runtime *rt)
{
    term_slot *slot;
    size_t room;
    size_t n;
    if (rt->pending_length == 0U) return;
    slot = &rt->shared->slots[rt->pending_slot];
    ObtainSemaphore(&rt->shared->lock);
    if (slot->generation != rt->pending_generation || !slot->in_use) {
        rt->pending_length = 0U;
    } else {
        room = ring_room(slot->output_count, TERM_OUTPUT_RING);
        room = room > TERM_NOTICE_RESERVE ? room - TERM_NOTICE_RESERVE : 0U;
        n = rt->pending_length < room ? rt->pending_length : room;
        if (n > 0U) {
            (void)ring_put(slot->output, TERM_OUTPUT_RING, slot->output_head, &slot->output_count,
                rt->pending_data, n);
            rt->pending_data += n;
            rt->pending_length -= n;
            rt->unsignalled += (unsigned long)n;
        }
    }
    ReleaseSemaphore(&rt->shared->lock);
    /* A full ring always wakes the window: only it can make room. */
    if (rt->pending_length > 0U || rt->unsignalled >= TERM_WAKE_BYTES ||
        now_ticks(rt) - rt->woken_at >= TERM_WAKE_TICKS)
        wake_window(rt);
}

static void handle_event(term_runtime *rt)
{
    oc_term_event *event = &rt->event;
    char number[12];
    switch (event->kind) {
    case OC_TERM_EVENT_OPENED:
        ObtainSemaphore(&rt->shared->lock);
        if (rt->shared->slots[event->slot].generation == event->generation)
            strcpy(rt->shared->slots[event->slot].opened_agent, event->agent_id);
        set_state_locked(rt, event->slot, event->generation, TERM_STATE_OPEN);
        ReleaseSemaphore(&rt->shared->lock);
        wake_window(rt);
        break;
    case OC_TERM_EVENT_DATA:
        rt->pending_data = event->data;
        rt->pending_length = event->length;
        rt->pending_slot = event->slot;
        rt->pending_generation = event->generation;
        push_pending(rt);
        break;
    case OC_TERM_EVENT_EXITED:
        if (event->has_exit_code) {
            oc_text_number(number, (unsigned long)(event->exit_code < 0L ? -event->exit_code : event->exit_code));
            end_slot(rt, event->slot, event->generation,
                oc_text_format(rt->latin, sizeof(rt->latin), MSG_TERM_EXITED, number, NULL));
        } else {
            end_slot(rt, event->slot, event->generation, format_gateway(rt, MSG_TERM_ENDED,
                event->message[0] != '\0' ? event->message : event->reason));
        }
        break;
    case OC_TERM_EVENT_REFUSED:
        /* B-W16: by code first (oc_term_link_refusal); unknown -> the
         * Gateway's own text. */
        switch (oc_term_link_refusal(event->code, event->detail, event->message)) {
        case OC_TERM_REFUSAL_WRONG_AGENT: {
            char reported[OC_TERM_AGENT_CAPACITY];
            oc_term_text_for_display(event->agent_id, reported, sizeof(reported));
            end_slot(rt, event->slot, event->generation, oc_text_format(rt->latin, sizeof(rt->latin),
                MSG_TERM_WRONG_AGENT, reported, rt->want[event->slot].agent_id));
            break;
        }
        case OC_TERM_REFUSAL_DISABLED:
            end_slot(rt, event->slot, event->generation, oc_text(MSG_TERM_DISABLED));
            break;
        case OC_TERM_REFUSAL_OWNER_REQUIRED:
            end_slot(rt, event->slot, event->generation, oc_text(MSG_TERM_OWNER_REQUIRED));
            break;
        default:
            end_slot(rt, event->slot, event->generation, format_gateway(rt, MSG_TERM_REFUSED,
                event->message[0] != '\0' ? event->message : event->code));
            break;
        }
        break;
    case OC_TERM_EVENT_FAILED:
        /* The Gateway refused input (B-W14): the session ended and is
         * closed; the window says why. */
        rt->shared->inputs_failed++;
        end_slot(rt, event->slot, event->generation, format_gateway(rt, MSG_TERM_ENDED,
            event->message[0] != '\0' ? event->message : event->code[0] != '\0' ? event->code : "input"));
        break;
    default:
        break;
    }
}

static void lose_sessions(term_runtime *rt)
{
    while (oc_term_link_lost(&rt->link, &rt->event))
        end_slot(rt, rt->event.slot, rt->event.generation, oc_text(MSG_TERM_LOST));
    close_ws(rt);
    rt->shared->sessions_busy = 0;
}

/* Sessions on the authenticated admin connection until no window wants
 * one (then the connection closes) or the connection breaks. */
static void run_sessions(term_runtime *rt)
{
    unsigned long idle_since = 0UL;
    unsigned int s;
    int stale;
    int overdue;
    oc_term_link_init(&rt->link);
    rt->pending_length = 0U;
    oc_term_clock_init(&rt->request_clock, 0UL);
    for (;;) {
        size_t length;
        int wanted_any = 0;
        int wake_paste = 0;
        oc_amiga_ws_status status;
        if (term_cancelled(rt->context)) {
            lose_sessions(rt);
            return;
        }
        /* An answer that never comes, or a close that found no room, must
         * not hold the sessions for good (B-W14): the connection goes, every
         * window is told, and the next one starts clean. */
        {
            /* Without the time spent not reading (M1): only while the
             * socket is read can an answer arrive. */
            unsigned long active = oc_term_clock_read(&rt->request_clock, now_ticks(rt), ~0UL);
            oc_term_link_clock(&rt->link, active);
            overdue = oc_term_link_overdue(&rt->link, active, TERM_REQUEST_TIMEOUT_S * 50UL);
        }
        if (overdue || oc_term_link_failed(&rt->link)) {
            rt->shared->requests_overdue++;
            lose_sessions(rt);
            return;
        }
        ObtainSemaphore(&rt->shared->lock);
        for (s = 0U; s < OC_TERM_SLOTS; s++) {
            term_slot *slot = &rt->shared->slots[s];
            size_t n;
            rt->want[s].in_use = slot_wanted(rt, s);
            rt->want[s].generation = slot->generation;
            rt->want[s].cols = slot->cols;
            rt->want[s].rows = slot->rows;
            memcpy(rt->want[s].agent_id, slot->agent_id, sizeof(rt->want[s].agent_id));
            if (rt->want[s].in_use) wanted_any = 1;
            /* A copy of the start of the queue (it may wrap). */
            n = slot->input_count < OC_TERM_INPUT_CHUNK ? slot->input_count : OC_TERM_INPUT_CHUNK;
            if (n > 0U) {
                size_t head = slot->input_head;
                size_t count = n;
                (void)ring_take(slot->input, TERM_INPUT_RING, &head, &count, rt->input_copy[s], n);
            }
            rt->input_view[s] = rt->input_copy[s];
            rt->input_length[s] = rt->want[s].in_use ? n : 0U;
            if (!slot->in_use) slot->input_count = 0U;
        }
        rt->shared->sessions_busy = oc_term_link_busy(&rt->link);
        /* Never a session for a window on this connection when the
         * windows now want another Gateway (#6): the windows refuse that
         * while this connection lives; should it happen anyway, the next
         * serve logs in with the new config. */
        stale = !oc_term_same_gateway(&rt->config, &rt->shared->config);
        ReleaseSemaphore(&rt->shared->lock);
        if (stale) {
            lose_sessions(rt);
            return;
        }
        length = oc_term_link_next(&rt->link, rt->want, rt->input_view, rt->input_length, rt->input_taken,
            rt->json, sizeof(rt->json));
        if (length > 0U) {
            if (!send_text(rt, rt->json, length)) {
                lose_sessions(rt);
                return;
            }
            ObtainSemaphore(&rt->shared->lock);
            for (s = 0U; s < OC_TERM_SLOTS; s++) {
                term_slot *slot = &rt->shared->slots[s];
                size_t taken = rt->input_taken[s];
                if (taken > slot->input_count) taken = slot->input_count;
                slot->input_head += taken;
                if (slot->input_head >= TERM_INPUT_RING) slot->input_head -= TERM_INPUT_RING;
                slot->input_count -= taken;
                /* Room again for a paste that waits (B-W13). */
                if (taken > 0U && slot->input_waiting) {
                    slot->input_waiting = 0;
                    wake_paste = 1;
                }
            }
            ReleaseSemaphore(&rt->shared->lock);
            wipe(rt->json, length);
            if (wake_paste) wake_window(rt);
            continue;
        }
        if (!wanted_any && !oc_term_link_busy(&rt->link)) {
            if (idle_since == 0UL) idle_since = now_seconds(rt);
            else if (now_seconds(rt) - idle_since >= TERM_IDLE_CLOSE_S) {
                close_ws(rt);
                rt->shared->sessions_busy = 0;
                return;
            }
        } else {
            idle_since = 0UL;
        }
        if (rt->pending_length > 0U) {
            push_pending(rt);
            if (rt->pending_length > 0U) {
                /* The window has not caught up: do not read meanwhile;
                 * this wait never counts against a request (M1). */
                oc_term_clock_pause(&rt->request_clock, 1);
                Delay(2UL);
                continue;
            }
        }
        oc_term_clock_pause(&rt->request_clock, 0);
        status = oc_term_ws_next(&rt->ws, TERM_SLICE_MS, term_cancelled, rt->context);
        if (status == OC_AMIGA_WS_MESSAGE) {
            unsigned long resizes_failed = rt->link.resizes_failed;
            rt->quiet_since = now_seconds(rt);
            rt->ping_out = 0;
            rt->shared->frames++;
            if (oc_term_decode((char *)rt->ws.reader.message, rt->ws.reader.message_length, rt->tokens,
                    TERM_TOKENS, &rt->frame) &&
                oc_term_link_handle(&rt->link, (const char *)rt->ws.reader.message, &rt->frame, &rt->event))
                handle_event(rt);
            /* A refused resize: counted for the log (B-W14), the PTY keeps
             * its size. */
            if (rt->link.resizes_failed != resizes_failed) rt->shared->resizes_failed++;
        } else if (status == OC_AMIGA_WS_CONTROL) {
            rt->quiet_since = now_seconds(rt);
            rt->ping_out = 0;
        } else if (status == OC_AMIGA_WS_OVERSIZED) {
            rt->shared->frames_skipped++;
            if (now_seconds(rt) - rt->skipped_notice_at > 5UL) {
                rt->skipped_notice_at = now_seconds(rt);
                ObtainSemaphore(&rt->shared->lock);
                for (s = 0U; s < OC_TERM_SLOTS; s++)
                    if (oc_term_link_open(&rt->link, s, rt->shared->slots[s].generation))
                        put_notice_locked(rt, s, oc_text(MSG_TERM_SKIPPED));
                ReleaseSemaphore(&rt->shared->lock);
                wake_window(rt);
            }
        } else if (status == OC_AMIGA_WS_IDLE) {
            /* The socket is quiet: whatever waits is drawn now, and a rest
             * the window left in a ring is offered again (every slice). */
            {
                int waiting = rt->unsignalled > 0UL;
                if (!waiting) {
                    ObtainSemaphore(&rt->shared->lock);
                    for (s = 0U; s < OC_TERM_SLOTS; s++)
                        if (rt->shared->slots[s].output_count > 0U) waiting = 1;
                    ReleaseSemaphore(&rt->shared->lock);
                }
                if (waiting) wake_window(rt);
            }
            if (now_seconds(rt) - rt->quiet_since > TERM_KEEPALIVE_S) {
                if (rt->ping_out ||
                    !oc_term_ws_ping(&rt->ws, (const unsigned char *)"term", 4U,
                        term_cancelled, rt->context)) {
                    lose_sessions(rt);
                    return;
                }
                rt->ping_out = 1;
                rt->quiet_since = now_seconds(rt);
            }
        } else {
            lose_sessions(rt);
            return;
        }
    }
}

/* One connection for the windows that wait: login, approval if needed, sessions. */
static void serve(term_runtime *rt)
{
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    struct DateStamp stamp;
    term_auth auth;
    int granted;
    ObtainSemaphore(&rt->shared->lock);
    memcpy(&rt->config, &rt->shared->config, sizeof(rt->config));
    rt->shared->serving = 1;
    if (rt->shared->has_entropy) {
        oc_drbg_mix(&rt->drbg, rt->shared->entropy, sizeof(rt->shared->entropy));
        wipe(rt->shared->entropy, sizeof(rt->shared->entropy));
        rt->shared->has_entropy = 0;
    }
    ReleaseSemaphore(&rt->shared->lock);
    DateStamp(&stamp);
    oc_drbg_mix(&rt->drbg, &stamp, sizeof(stamp));
    greet_wanting(rt);
    oc_chat_amiga_files_obtain();
    if (oc_keystore_load_seed(rt->config.identity_path, seed) != OC_KEYSTORE_OK) {
        oc_chat_amiga_files_release();
        end_wanting(rt, oc_text(MSG_TERM_NO_IDENTITY));
        return;
    }
    oc_chat_amiga_files_release();
    oc_drbg_mix(&rt->drbg, seed, sizeof(seed));
    if (oc_identity_from_seed(&rt->identity, seed) != OC_IDENTITY_OK) {
        wipe(seed, sizeof(seed));
        end_wanting(rt, oc_text(MSG_TERM_NO_IDENTITY));
        return;
    }
    wipe(seed, sizeof(seed));
    if (!oc_term_grant_path(rt->config.credential_path, rt->grant_path, sizeof(rt->grant_path)) ||
        !load_credential(rt)) {
        end_wanting(rt, oc_text(MSG_TERM_NOT_PAIRED));
        goto done;
    }
    oc_chat_amiga_files_obtain();
    granted = oc_term_grant_valid(rt->grant_path, rt->config.gateway_id, rt->credential.token);
    oc_chat_amiga_files_release();
    auth = authenticate(rt, granted);
    if (auth == TERM_AUTH_REFUSED && granted) {
        /* The approval of this token no longer holds: forget it and log
         * in like the chat, then ask again. */
        oc_chat_amiga_files_obtain();
        oc_term_grant_remove(rt->grant_path);
        oc_chat_amiga_files_release();
        notice_wanting(rt, oc_text(MSG_TERM_GRANT_VOID));
        granted = 0;
        auth = authenticate(rt, 0);
    }
    if (auth == TERM_AUTH_CANCELLED) goto done;
    if (auth == TERM_AUTH_UNREACHABLE) {
        end_wanting(rt, oc_text(MSG_TERM_UNREACHABLE));
        goto done;
    }
    if (auth == TERM_AUTH_REFUSED) {
        end_wanting(rt, format_gateway(rt, MSG_TERM_LOGIN_REFUSED, rt->hello.error_message[0] != '\0'
            ? rt->hello.error_message : rt->hello.error_code));
        goto done;
    }
    if (!rt->hello.has_terminal) {
        close_ws(rt);
        end_wanting(rt, oc_text(MSG_TERM_NO_TERMINAL));
        goto done;
    }
    if (!granted || !rt->hello.scopes_admin) {
        if (granted) {
            oc_chat_amiga_files_obtain();
            oc_term_grant_remove(rt->grant_path);
            oc_chat_amiga_files_release();
        }
        if (!rt->hello.has_upgrade) {
            close_ws(rt);
            end_wanting(rt, oc_text(MSG_TERM_NO_UPGRADE));
            goto done;
        }
        if (!request_admin(rt)) {
            close_ws(rt);
            goto done;
        }
        oc_credential_wipe(&rt->credential);
        if (!load_credential(rt)) {
            end_wanting(rt, oc_text(MSG_TERM_NOT_PAIRED));
            goto done;
        }
        auth = authenticate(rt, 1);
        if (auth != TERM_AUTH_OK || !rt->hello.scopes_admin) {
            close_ws(rt);
            if (auth != TERM_AUTH_CANCELLED)
                end_wanting(rt, format_gateway(rt, MSG_TERM_LOGIN_REFUSED, rt->hello.error_message[0] != '\0'
                    ? rt->hello.error_message : "operator.admin"));
            goto done;
        }
    }
    oc_credential_wipe(&rt->credential);
    /* hello-ok may have carried a device token (F-M7): what the login
     * left in the stream, the wire and the message goes now, not at the
     * end of the worker. Unread bytes stay. */
    oc_term_ws_wipe_spent(&rt->ws);
    run_sessions(rt);
done:
    close_ws(rt);
    /* The connection is gone: nothing in its buffers is needed any more. */
    wipe(rt->stream, sizeof(rt->stream));
    wipe(rt->wire, sizeof(rt->wire));
    if (rt->ws.reader.message != NULL && rt->ws.reader.message_length <= TERM_MESSAGE_CAPACITY)
        wipe(rt->ws.reader.message, rt->ws.reader.message_length);
    oc_credential_wipe(&rt->credential);
    oc_identity_wipe(&rt->identity);
}

static oc_worker_outcome term_worker_body(oc_amiga_worker_context *context, void *user, long *code)
{
    term_shared *shared = (term_shared *)user;
    term_runtime *rt;
    unsigned char *message;
    LONG bit;
    *code = 10L;
    if (shared == NULL) return OC_WORKER_OUTCOME_FAILED;
    rt = (term_runtime *)AllocVec((ULONG)sizeof(*rt), MEMF_PUBLIC | MEMF_CLEAR);
    message = (unsigned char *)AllocVec(TERM_MESSAGE_CAPACITY, MEMF_ANY);
    bit = AllocSignal(-1L);
    if (rt == NULL || message == NULL || bit < 0L) {
        if (rt != NULL) FreeVec(rt);
        if (message != NULL) FreeVec(message);
        if (bit >= 0L) FreeSignal(bit);
        return OC_WORKER_OUTCOME_FAILED;
    }
    rt->shared = shared;
    /* An hour in: a time left 0 (never noted, e.g. skipped_notice_at)
     * reads as long ago, like on the DateStamp clock before (M2). */
    oc_term_clock_init(&rt->clock, TERM_CLOCK_START_TICKS);
    rt->context = context;
    oc_drbg_init(&rt->drbg);
    oc_drbg_random_source(&rt->source, &rt->drbg);
    oc_term_ws_init(&rt->ws, rt->stream, sizeof(rt->stream), message, (size_t)TERM_MESSAGE_CAPACITY,
        rt->wire, sizeof(rt->wire), &rt->source);
    ObtainSemaphore(&shared->lock);
    shared->worker_task = FindTask(NULL);
    shared->worker_signal = 1UL << bit;
    ReleaseSemaphore(&shared->lock);
    for (;;) {
        if (term_cancelled(context)) break;
        if (any_wanted(rt)) {
            serve(rt);
            ObtainSemaphore(&shared->lock);
            shared->serving = 0;
            ReleaseSemaphore(&shared->lock);
            continue;
        }
        (void)Wait(shared->worker_signal | OC_AMIGA_WORKER_CANCEL_SIGNALS);
    }
    close_ws(rt);
    ObtainSemaphore(&shared->lock);
    shared->worker_task = NULL;
    shared->worker_signal = 0UL;
    ReleaseSemaphore(&shared->lock);
    FreeSignal(bit);
    oc_drbg_wipe(&rt->drbg);
    wipe(rt, sizeof(*rt));
    FreeVec(rt);
    /* Every message ever received may have left bytes here, a hello-ok
     * with a device token too (F-M7). */
    wipe_words(message, TERM_MESSAGE_CAPACITY);
    FreeVec(message);
    *code = 0L;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/* ======================================================================
 * The windows
 * ==================================================================== */

#define MENU_COPY 0U
#define MENU_PASTE 1U
#define MENU_CLEAR 3U
#define MENU_CLOSE 5U
/* Settings menu (1.0.19): Scrollback and Colours, each with sub-items;
 * since 1.0.20 for this window only, and Restore defaults below a bar. */
#define MENU_SETTINGS 1U
#define MENU_LINES 0U
#define MENU_COLOURS 1U
#define MENU_RESTORE 3U

typedef struct term_window {
    struct Window *window;
    struct Screen *screen;
    unsigned int slot;
    unsigned long generation;
    oc_term_screen text;
    oc_term_cell *cells;
    /* The history's memory (oc_term_store on it). */
    APTR pool;
    /* This window's own settings (1.0.20): scrollback lines and colour
     * scheme, from the defaults when it opened, then its Settings menu. */
    unsigned int lines;
    unsigned int scheme;
    char lines_label[OC_CONFIG_TERM_LINE_CHOICES][24];
    struct TextFont *font;
    unsigned int cell_w;
    unsigned int cell_h;
    unsigned int baseline;
    long left;
    long top;
    unsigned int cols;
    unsigned int rows;
    oc_term_pens pens;
    LONG pen_numbers[OC_TERM_PENS_MAX];
    LONG obtained[OC_TERM_PENS_MAX];
    unsigned int obtained_count;
    struct ColorMap *colormap;
    unsigned int depth;
    struct Gadget prop;
    struct PropInfo prop_info;
    struct Image prop_image;
    int prop_added;
    unsigned int prop_max;
    unsigned int prop_offset;
    unsigned int prop_rows;
    int prop_dragging;
    struct Menu *menu;
    APTR visual;
    int state;
    int cursor_drawn;
    unsigned int cursor_x;
    unsigned int cursor_y;
    int selecting;
    int selected;
    unsigned int sel_ax, sel_ay, sel_bx, sel_by;
    unsigned char *paste;
    size_t paste_length;
    size_t paste_offset;
    int paste_start;
    int paste_end;
    int paste_bracketed;
    char title[200];
    unsigned char dirty[OC_TERM_ROWS_MAX];
    unsigned char feed[TERM_FEED_CHUNK];
    unsigned long bytes_in;
    unsigned long bytes_typed;
    unsigned long keys;
    unsigned long rendered_at;
    unsigned long renders;
} term_window;

struct oc_term_amiga {
    term_shared *shared;
    oc_amiga_worker worker;
    struct MsgPort *worker_port;
    int worker_started;
    struct MsgPort *idcmp;
    term_window *windows[OC_TERM_SLOTS];
    unsigned long next_generation;
    oc_entropy_amiga *entropy;
    char log_path[512];
    int libraries;
    /* The defaults of windows opened from now on (1.0.20: the Terminal
     * page of Settings; no window's menu changes them). */
    unsigned int lines;
    unsigned int colours;
};

/* Opens a proof file, retrying briefly: another program may hold it open
 * for a moment (a proof script reading the log), and a lost line would make
 * the record incomplete. */
static FILE *open_log(const char *path, const char *mode)
{
    FILE *file;
    unsigned int tries;
    for (tries = 0U; tries < 10U; tries++) {
        file = fopen(path, mode);
        if (file != NULL) return file;
        Delay(2UL);
    }
    return NULL;
}

static void term_log(oc_term_amiga *term, const char *line)
{
    FILE *file;
    if (term->log_path[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    file = open_log(term->log_path, "a");
    if (file != NULL) {
        fputs(line, file);
        fputc('\n', file);
        fclose(file);
    }
    oc_chat_amiga_files_release();
}

static void term_logf(oc_term_amiga *term, const char *what, const term_window *w, const char *extra)
{
    char line[420];
    char number[12];
    if (term->log_path[0] == '\0') return;
    strcpy(line, what);
    if (w != NULL) {
        strcat(line, " slot=");
        strcat(line, oc_text_number(number, w->slot));
        strcat(line, " gen=");
        strcat(line, oc_text_number(number, w->generation));
        strcat(line, " cols=");
        strcat(line, oc_text_number(number, w->text.cols));
        strcat(line, " rows=");
        strcat(line, oc_text_number(number, w->text.rows));
        strcat(line, " state=");
        strcat(line, w->state == TERM_STATE_OPEN ? "open" : w->state == TERM_STATE_ENDED ? "ended" : "wait");
    }
    if (extra != NULL && extra[0] != '\0') {
        strcat(line, " ");
        strncat(line, extra, sizeof(line) - strlen(line) - 1U);
    }
    term_log(term, line);
}

/*
 * "<TERMLOG>.geo": every window's box and text area in screen coordinates
 * ("term1 L T W H", "term1text X Y W H"), rewritten whenever a window
 * opens, changes size or closes (InputInject BOXDRAG/CLICK of the proofs).
 */
static void write_geometry(oc_term_amiga *term)
{
    char path[520];
    FILE *file;
    unsigned int s;
    if (term->log_path[0] == '\0' || strlen(term->log_path) + 5U >= sizeof(path)) return;
    strcpy(path, term->log_path);
    strcat(path, ".geo");
    oc_chat_amiga_files_obtain();
    file = open_log(path, "w");
    if (file != NULL) {
        for (s = 0U; s < OC_TERM_SLOTS; s++) {
            const term_window *w = term->windows[s];
            if (w == NULL || w->window == NULL) continue;
            fprintf(file, "term%u %ld %ld %ld %ld\n", s + 1U, (long)w->window->LeftEdge,
                (long)w->window->TopEdge, (long)w->window->Width, (long)w->window->Height);
            fprintf(file, "term%utext %ld %ld %ld %ld\n", s + 1U, (long)w->window->LeftEdge + w->left,
                (long)w->window->TopEdge + w->top, (long)w->text.cols * (long)w->cell_w,
                (long)w->text.rows * (long)w->cell_h);
        }
        fclose(file);
    }
    oc_chat_amiga_files_release();
}

/* Which sub-items of a Settings menu item carry a check mark, as digits
 * ("1": the second; "-": none; "02": two), from the window's real menu
 * strip (proofs, 1.0.20). */
static void checked_subs(const struct MenuItem *item, char *output, size_t capacity)
{
    const struct MenuItem *sub;
    size_t used = 0U;
    unsigned int i;
    for (sub = item != NULL ? item->SubItem : NULL, i = 0U; sub != NULL && used + 2U < capacity;
            sub = sub->NextItem, i++)
        if (sub->Flags & CHECKED) output[used++] = (char)('0' + (int)(i % 10U));
    if (used == 0U) output[used++] = '-';
    output[used] = '\0';
}

/* The visible text of a window, row by row (proofs). */
static void term_dump(oc_term_amiga *term, term_window *w, const char *why)
{
    char row[OC_TERM_COLS_MAX + 4U];
    unsigned int y;
    char extra[300];
    char number[12];
    if (term->log_path[0] == '\0') return;
    strcpy(extra, "why=");
    strcat(extra, why);
    strcat(extra, " in=");
    strcat(extra, oc_text_number(number, w->bytes_in));
    strcat(extra, " typed=");
    strcat(extra, oc_text_number(number, w->bytes_typed));
    strcat(extra, " depth=");
    strcat(extra, oc_text_number(number, w->depth));
    strcat(extra, " pens=");
    strcat(extra, oc_text_number(number, w->pens.count));
    strcat(extra, " view=");
    strcat(extra, oc_text_number(number, w->text.view_offset));
    strcat(extra, " renders=");
    strcat(extra, oc_text_number(number, w->renders));
    /* The scrollback (1.0.19): lines held, most, bytes, shortened by low
     * memory, lost; the colour scheme. */
    strcat(extra, " lines=");
    strcat(extra, oc_text_number(number, w->text.scrollback));
    strcat(extra, " cap=");
    strcat(extra, oc_text_number(number, w->text.scrollback_capacity));
    strcat(extra, " bytes=");
    strcat(extra, oc_text_number(number, w->text.history_bytes));
    strcat(extra, " limited=");
    strcat(extra, w->text.history_limited ? "1" : "0");
    strcat(extra, " lost=");
    strcat(extra, oc_text_number(number, w->text.history_lost));
    strcat(extra, " scheme=");
    strcat(extra, oc_config_term_colour_name(w->scheme));
    /* The check marks of its own Settings menu (1.0.20). */
    if (w->menu != NULL && w->menu->NextMenu != NULL && w->menu->NextMenu->FirstItem != NULL) {
        char marks[12];
        checked_subs(w->menu->NextMenu->FirstItem, marks, sizeof(marks));
        strcat(extra, " checklines=");
        strcat(extra, marks);
        checked_subs(w->menu->NextMenu->FirstItem->NextItem, marks, sizeof(marks));
        strcat(extra, " checkcolours=");
        strcat(extra, marks);
    }
    /* The title a program set (printable, bounded), last on the line. */
    strcat(extra, " title=");
    strncat(extra, w->text.title, sizeof(extra) - strlen(extra) - 1U);
    term_logf(term, "dump", w, extra);
    for (y = 0U; y < w->text.rows; y++) {
        row[0] = '|';
        oc_term_screen_text(&w->text, 0U, y, w->text.cols - 1U, y, row + 1, sizeof(row) - 1U);
        term_log(term, row);
    }
}

/* --- The history's memory (1.0.19) --------------------------------------- */

/* Whether bytes more leave the reserves free: fast memory is taken first
 * (MEMF_ANY); a machine with chip memory only keeps more of it for the
 * screens. */
static int memory_to_spare(size_t bytes)
{
    ULONG any = AvailMem(MEMF_ANY);
    ULONG chip = AvailMem(MEMF_CHIP);
    ULONG fast = any > chip ? any - chip : 0UL;
    if (any < (ULONG)bytes + TERM_RESERVE_ANY) return 0;
    if (fast >= (ULONG)bytes + TERM_RESERVE_FAST) return 1;
    return chip >= (ULONG)bytes + TERM_RESERVE_CHIP;
}

static void *store_alloc(void *user, size_t bytes)
{
    term_window *w = (term_window *)user;
    if (w->pool == NULL || bytes == 0U || !memory_to_spare(bytes)) return NULL;
    return AllocPooled(w->pool, (ULONG)bytes);
}

static void store_release(void *user, void *block, size_t bytes)
{
    term_window *w = (term_window *)user;
    if (w->pool != NULL && block != NULL) FreePooled(w->pool, block, (ULONG)bytes);
}

/* --- Pens and font ------------------------------------------------------ */

static unsigned long pen_rgb(struct ColorMap *colormap, LONG pen)
{
    ULONG rgb32[3];
    GetRGB32(colormap, (ULONG)pen, 1UL, rgb32);
    return ((rgb32[0] >> 24) << 16) | ((rgb32[1] >> 24) << 8) | (rgb32[2] >> 24);
}

/* A shared pen of that colour (-1 when the screen has none to give). */
static LONG obtain_pen(term_window *w, unsigned long c)
{
    LONG pen;
    if (w->obtained_count >= OC_TERM_PENS_MAX) return -1L;
    pen = ObtainBestPen(w->colormap, ((c >> 16) & 0xFFUL) * 0x01010101UL,
        ((c >> 8) & 0xFFUL) * 0x01010101UL, (c & 0xFFUL) * 0x01010101UL,
        OBP_Precision, PRECISION_IMAGE, OBP_FailIfBad, FALSE, TAG_END);
    if (pen >= 0L) w->obtained[w->obtained_count++] = pen;
    return pen;
}

/*
 * The window's pens for its colour scheme (w->scheme, oc_term_pens.h).
 * Up to 16 colours: the screen's own pens, never changed. Deeper and RTG:
 * the scheme's text and background (Workbench: the screen's own), the 16
 * ANSI colours as text made readable on that background, and as
 * backgrounds as they are, all as shared pens.
 */
static void obtain_pens(term_window *w)
{
    struct DrawInfo *dri;
    unsigned long rgb[OC_TERM_PENS_MAX];
    int exact_fg[16];
    int exact_bg[16];
    LONG text_pen = 1L;
    LONG back_pen = 0L;
    unsigned long text_rgb;
    unsigned long back_rgb;
    unsigned int i;
    unsigned int count;
    unsigned int text;
    unsigned int back;
    dri = GetScreenDrawInfo(w->screen);
    if (dri != NULL) {
        text_pen = (LONG)dri->dri_Pens[TEXTPEN];
        back_pen = (LONG)dri->dri_Pens[BACKGROUNDPEN];
        FreeScreenDrawInfo(w->screen, dri);
    }
    w->colormap = w->screen->ViewPort.ColorMap;
    w->depth = (unsigned int)GetBitMapAttr(w->screen->RastPort.BitMap, BMA_DEPTH);
    w->obtained_count = 0U;
    if (w->depth <= 4U) {
        count = 1U << w->depth;
        for (i = 0U; i < count; i++) {
            rgb[i] = pen_rgb(w->colormap, (LONG)i);
            w->pen_numbers[i] = (LONG)i;
        }
        oc_term_pens_scheme_entries(rgb, count, (oc_term_scheme)w->scheme,
            (unsigned int)text_pen < count ? (unsigned int)text_pen : 1U,
            (unsigned int)back_pen < count ? (unsigned int)back_pen : 0U, &text, &back);
        if (!oc_term_pens_init(&w->pens, rgb, count, text, back, NULL, NULL))
            (void)oc_term_pens_init(&w->pens, rgb, count, 1U, 0U, NULL, NULL);
        return;
    }
    /* Entries 32 and 33: the default text and background. */
    if (oc_term_pens_scheme_rgb((oc_term_scheme)w->scheme, &text_rgb, &back_rgb)) {
        LONG pen = obtain_pen(w, back_rgb);
        w->pen_numbers[33] = pen >= 0L ? pen : back_pen;
        pen = obtain_pen(w, text_rgb);
        w->pen_numbers[32] = pen >= 0L ? pen : text_pen;
    } else {
        w->pen_numbers[32] = text_pen;
        w->pen_numbers[33] = back_pen;
    }
    rgb[32] = pen_rgb(w->colormap, w->pen_numbers[32]);
    rgb[33] = pen_rgb(w->colormap, w->pen_numbers[33]);
    for (i = 0U; i < 16U; i++) {
        unsigned long c = oc_term_pens_ansi_rgb(i);
        LONG pen = obtain_pen(w, oc_term_pens_readable_rgb(c, rgb[33], OC_TERM_CONTRAST_TENTHS));
        w->pen_numbers[i] = pen >= 0L ? pen : w->pen_numbers[32];
        rgb[i] = pen_rgb(w->colormap, w->pen_numbers[i]);
        exact_fg[i] = pen >= 0L ? (int)i : -1;
        pen = obtain_pen(w, c);
        w->pen_numbers[16U + i] = pen >= 0L ? pen : w->pen_numbers[33];
        rgb[16U + i] = pen_rgb(w->colormap, w->pen_numbers[16U + i]);
        exact_bg[i] = pen >= 0L ? (int)(16U + i) : -1;
    }
    (void)oc_term_pens_init(&w->pens, rgb, 34U, 32U, 33U, exact_fg, exact_bg);
}

static void release_pens(term_window *w)
{
    unsigned int i;
    for (i = 0U; i < w->obtained_count; i++) ReleasePen(w->colormap, (ULONG)w->obtained[i]);
    w->obtained_count = 0U;
}

/* The system default font when it is fixed-width, otherwise topaz/8. */
static struct TextFont *open_font(void)
{
    struct TextAttr attr;
    struct TextFont *font;
    struct TextFont *system = GfxBase->DefaultFont;
    if (system != NULL && !(system->tf_Flags & FPF_PROPORTIONAL) && system->tf_XSize >= 4U &&
        system->tf_YSize >= 6U && system->tf_YSize <= 32U) {
        attr.ta_Name = (STRPTR)system->tf_Message.mn_Node.ln_Name;
        attr.ta_YSize = system->tf_YSize;
        attr.ta_Style = 0;
        attr.ta_Flags = 0;
        font = OpenFont(&attr);
        if (font != NULL && !(font->tf_Flags & FPF_PROPORTIONAL)) return font;
        if (font != NULL) CloseFont(font);
    }
    attr.ta_Name = (STRPTR)"topaz.font";
    attr.ta_YSize = 8;
    attr.ta_Style = 0;
    attr.ta_Flags = FPF_ROMFONT;
    return OpenFont(&attr);
}

/* --- Geometry and drawing ---------------------------------------------- */

static void measure(term_window *w, unsigned int *cols, unsigned int *rows)
{
    struct Window *win = w->window;
    long inner_w = (long)win->Width - win->BorderLeft - win->BorderRight - 4L;
    long inner_h = (long)win->Height - win->BorderTop - win->BorderBottom - 2L;
    w->left = (long)win->BorderLeft + 2L;
    w->top = (long)win->BorderTop + 1L;
    *cols = inner_w > 0L ? (unsigned int)(inner_w / (long)w->cell_w) : 1U;
    *rows = inner_h > 0L ? (unsigned int)(inner_h / (long)w->cell_h) : 1U;
    if (*cols > w->text.stride) *cols = w->text.stride;
    if (*rows > w->text.rows_max) *rows = w->text.rows_max;
    if (*cols < OC_TERM_COLS_MIN) *cols = OC_TERM_COLS_MIN;
    if (*rows < OC_TERM_ROWS_MIN) *rows = OC_TERM_ROWS_MIN;
}

static void clear_inner(term_window *w)
{
    struct Window *win = w->window;
    struct RastPort *rp = win->RPort;
    long right = (long)win->Width - win->BorderRight - 1L;
    long bottom = (long)win->Height - win->BorderBottom - 1L;
    if (right < win->BorderLeft || bottom < win->BorderTop) return;
    SetAPen(rp, (ULONG)w->pen_numbers[w->pens.back]);
    SetDrMd(rp, JAM2);
    RectFill(rp, (LONG)win->BorderLeft, (LONG)win->BorderTop, right, bottom);
}

static int in_selection(const term_window *w, unsigned int x, unsigned int y)
{
    unsigned int ax, ay, bx, by;
    if (!w->selected && !w->selecting) return 0;
    if (w->sel_ay < w->sel_by || (w->sel_ay == w->sel_by && w->sel_ax <= w->sel_bx)) {
        ax = w->sel_ax; ay = w->sel_ay; bx = w->sel_bx; by = w->sel_by;
    } else {
        ax = w->sel_bx; ay = w->sel_by; bx = w->sel_ax; by = w->sel_ay;
    }
    if (y < ay || y > by) return 0;
    if (y == ay && x < ax) return 0;
    if (y == by && x > bx) return 0;
    return 1;
}

static void draw_row(term_window *w, unsigned int y)
{
    struct RastPort *rp = w->window->RPort;
    const oc_term_cell *cells = oc_term_screen_row(&w->text, y);
    char run[OC_TERM_COLS_MAX];
    unsigned int x;
    unsigned int start = 0U;
    unsigned int n = 0U;
    unsigned int fg = 0U, bg = 0U, style = 0U;
    long right = (long)w->window->Width - w->window->BorderRight - 1L;
    long py = w->top + (long)y * (long)w->cell_h;
    int any_selection = w->selected || w->selecting;
    unsigned int end = w->text.cols;
    if (cells == NULL) return;
    SetDrMd(rp, JAM2);
    /* Blanks on the default background at the end of the row are filled
     * with one RectFill below instead of being drawn as text. */
    if (!w->text.reverse_screen && !any_selection)
        while (end > 0U && cells[end - 1U].ch == ' ' && cells[end - 1U].bg == OC_TERM_COLOUR_DEFAULT &&
            !(cells[end - 1U].attr & (OC_TERM_ATTR_REVERSE | OC_TERM_ATTR_UNDERLINE)))
            end--;
    /* One colour lookup per cell; a run of equal colours and style is one
     * Text() call. */
    for (x = 0U; x <= end; x++) {
        unsigned int f2 = 0U, b2 = 0U, s2 = 0U;
        if (x < end) {
            int inverted = w->text.reverse_screen ^ (any_selection && in_selection(w, x, y));
            oc_term_pens_cell(&w->pens, &cells[x], inverted, &f2, &b2);
            s2 = (cells[x].attr & OC_TERM_ATTR_UNDERLINE ? FSF_UNDERLINED : 0U) |
                (cells[x].attr & OC_TERM_ATTR_BOLD ? FSF_BOLD : 0U);
            if (n > 0U && f2 == fg && b2 == bg && s2 == style) {
                run[n++] = (char)cells[x].ch;
                continue;
            }
        }
        if (n > 0U) {
            SetAPen(rp, (ULONG)w->pen_numbers[fg]);
            SetBPen(rp, (ULONG)w->pen_numbers[bg]);
            SetSoftStyle(rp, (ULONG)style, FSF_UNDERLINED | FSF_BOLD);
            Move(rp, w->left + (long)start * (long)w->cell_w, py + (long)w->baseline);
            Text(rp, (STRPTR)run, (ULONG)n);
        }
        if (x >= end) break;
        start = x;
        fg = f2;
        bg = b2;
        style = s2;
        run[0] = (char)cells[x].ch;
        n = 1U;
    }
    SetSoftStyle(rp, 0UL, FSF_UNDERLINED | FSF_BOLD);
    /* The blank rest of the line and what lies right of the last column. */
    if (w->left + (long)end * (long)w->cell_w <= right) {
        SetAPen(rp, (ULONG)w->pen_numbers[w->pens.back]);
        RectFill(rp, w->left + (long)end * (long)w->cell_w, py, right, py + (long)w->cell_h - 1L);
    }
}

static void toggle_cursor(term_window *w, unsigned int x, unsigned int y)
{
    struct RastPort *rp = w->window->RPort;
    long px = w->left + (long)x * (long)w->cell_w;
    long py = w->top + (long)y * (long)w->cell_h;
    SetDrMd(rp, COMPLEMENT);
    RectFill(rp, px, py, px + (long)w->cell_w - 1L, py + (long)w->cell_h - 1L);
    SetDrMd(rp, JAM2);
}

static void update_scroller(term_window *w)
{
    unsigned int max = oc_term_screen_view_max(&w->text);
    unsigned int offset = w->text.view_offset;
    unsigned long total;
    ULONG body;
    ULONG pot;
    if (!w->prop_added || w->prop_dragging) return;
    if (max == w->prop_max && offset == w->prop_offset && w->text.rows == w->prop_rows) return;
    w->prop_max = max;
    w->prop_offset = offset;
    w->prop_rows = w->text.rows;
    total = (unsigned long)max + w->text.rows;
    body = total > 0UL ? (ULONG)(((unsigned long)w->text.rows * (unsigned long)MAXBODY) / total) : MAXBODY;
    if (body > MAXBODY) body = MAXBODY;
    pot = max > 0U ? (ULONG)(((unsigned long)(max - offset) * (unsigned long)MAXPOT) / max) : 0UL;
    NewModifyProp(&w->prop, w->window, NULL, (ULONG)(AUTOKNOB | FREEVERT | PROPNEWLOOK | PROPBORDERLESS),
        0UL, pot, MAXBODY, body, 1L);
}

static unsigned long window_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return ((unsigned long)stamp.ds_Days * 1440UL + (unsigned long)stamp.ds_Minute) * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

static void render(term_window *w)
{
    unsigned int scroll;
    unsigned int y;
    int damaged;
    int want_cursor;
    if (w->window == NULL) return;
    w->rendered_at = window_ticks();
    w->renders++;
    damaged = oc_term_screen_take_damage(&w->text, &scroll, w->dirty);
    want_cursor = w->text.cursor_visible && w->text.view_offset == 0U && w->state == TERM_STATE_OPEN;
    if (!damaged && w->cursor_drawn == want_cursor &&
        (!want_cursor || (w->cursor_x == w->text.cx && w->cursor_y == w->text.cy))) {
        update_scroller(w);
        return;
    }
    if (w->cursor_drawn) {
        toggle_cursor(w, w->cursor_x, w->cursor_y);
        w->cursor_drawn = 0;
    }
    if (scroll > 0U && scroll < w->text.rows) {
        struct RastPort *rp = w->window->RPort;
        SetBPen(rp, (ULONG)w->pen_numbers[w->pens.back]);
        ScrollRaster(rp, 0L, (LONG)(scroll * w->cell_h), w->left, w->top,
            w->left + (long)w->text.cols * (long)w->cell_w - 1L,
            w->top + (long)w->text.rows * (long)w->cell_h - 1L);
    }
    for (y = 0U; y < w->text.rows; y++)
        if (w->dirty[y]) draw_row(w, y);
    if (want_cursor && w->text.cx < w->text.cols && w->text.cy < w->text.rows) {
        w->cursor_x = w->text.cx;
        w->cursor_y = w->text.cy;
        toggle_cursor(w, w->cursor_x, w->cursor_y);
        w->cursor_drawn = 1;
    }
    update_scroller(w);
}

static void redraw_all(term_window *w)
{
    clear_inner(w);
    w->cursor_drawn = 0;
    oc_term_screen_touch_all(&w->text);
    render(w);
}

static void set_title(oc_term_amiga *term, term_window *w)
{
    char number[12];
    const char *text;
    (void)term;
    oc_text_number(number, w->slot + 1U);
    if (w->state == TERM_STATE_WAIT) text = oc_text_format(w->title, sizeof(w->title), MSG_TERM_TITLE_WAITING, number, NULL);
    else if (w->state == TERM_STATE_ENDED) text = oc_text_format(w->title, sizeof(w->title), MSG_TERM_TITLE_ENDED, number, NULL);
    else if (w->text.title[0] != '\0') text = oc_text_format(w->title, sizeof(w->title), MSG_TERM_TITLE_NAMED, number, w->text.title);
    else text = oc_text_format(w->title, sizeof(w->title), MSG_TERM_TITLE, number, NULL);
    SetWindowTitles(w->window, (STRPTR)text, (STRPTR)~0UL);
}

/* --- Input -------------------------------------------------------------- */

static void wake_worker(oc_term_amiga *term)
{
    ObtainSemaphore(&term->shared->lock);
    if (term->shared->worker_task != NULL) Signal(term->shared->worker_task, term->shared->worker_signal);
    ReleaseSemaphore(&term->shared->lock);
}

/* Queues bytes for the PTY; all or nothing. Returns 1 when queued. */
static int queue_input(oc_term_amiga *term, term_window *w, const unsigned char *data, size_t length)
{
    term_slot *slot = &term->shared->slots[w->slot];
    int ok = 0;
    if (w->state != TERM_STATE_OPEN || length == 0U) return 0;
    ObtainSemaphore(&term->shared->lock);
    if (slot->generation == w->generation && ring_room(slot->input_count, TERM_INPUT_RING) >= length) {
        (void)ring_put(slot->input, TERM_INPUT_RING, slot->input_head, &slot->input_count, data, length);
        ok = 1;
    }
    ReleaseSemaphore(&term->shared->lock);
    if (ok) {
        w->bytes_typed += (unsigned long)length;
        wake_worker(term);
    }
    return ok;
}

static void typed(oc_term_amiga *term, term_window *w, const char *data, size_t length)
{
    if (w->state != TERM_STATE_OPEN) return;
    if (w->selected) {
        w->selected = 0;
        oc_term_screen_touch_all(&w->text);
    }
    (void)oc_term_screen_view_set(&w->text, 0U);
    (void)queue_input(term, w, (const unsigned char *)data, length);
}

static void key_pressed(oc_term_amiga *term, term_window *w, UWORD code, UWORD qualifier, APTR previous)
{
    char sequence[OC_TERM_KEY_SEQUENCE_MAX];
    unsigned char mapped[16];
    char text[40];
    unsigned int mods = 0U;
    oc_term_key key;
    int n;
    struct InputEvent event;
    if (code & IECODE_UP_PREFIX) return;
    if (qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) return;
    if (term->entropy != NULL) (void)oc_entropy_amiga_add_rawkey(term->entropy, code, qualifier);
    w->keys++;
    /* NewMouse wheel. */
    if (code == 0x7AU || code == 0x7BU) {
        (void)oc_term_screen_view_scroll(&w->text, code == 0x7AU ? 3L : -3L);
        return;
    }
    if (qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) mods |= OC_TERM_MOD_SHIFT;
    if (qualifier & IEQUALIFIER_CONTROL) mods |= OC_TERM_MOD_CTRL;
    if (qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) mods |= OC_TERM_MOD_ALT;
    key = oc_term_key_from_raw(code);
    if (key != OC_TERM_KEY_NONE) {
        n = oc_term_key_sequence(key, mods, w->text.app_cursor, sequence, sizeof(sequence));
        if (n == OC_TERM_KEY_RESULT_PAGE_UP) {
            (void)oc_term_screen_view_scroll(&w->text, (long)(w->text.rows > 1U ? w->text.rows - 1U : 1U));
        } else if (n == OC_TERM_KEY_RESULT_PAGE_DOWN) {
            (void)oc_term_screen_view_scroll(&w->text, -(long)(w->text.rows > 1U ? w->text.rows - 1U : 1U));
        } else if (n > 0) {
            typed(term, w, sequence, (size_t)n);
        }
        return;
    }
    memset(&event, 0, sizeof(event));
    event.ie_Class = IECLASS_RAWKEY;
    event.ie_Code = code;
    event.ie_Qualifier = qualifier;
    event.ie_EventAddress = previous != NULL ? *(APTR *)previous : NULL;
    n = (int)MapRawKey(&event, (STRPTR)mapped, (LONG)sizeof(mapped), NULL);
    if (n <= 0) return;
    {
        size_t length = oc_term_key_text(mapped, (size_t)n, mods, text, sizeof(text));
        if (length > 0U) typed(term, w, text, length);
    }
}

/* --- Clipboard ---------------------------------------------------------- */

#define TERM_ID_FTXT MAKE_ID('F','T','X','T')
#define TERM_ID_CHRS MAKE_ID('C','H','R','S')

/* Reads the clipboard's first text (at most TERM_PASTE_MAX bytes). */
static unsigned char *clip_read(size_t *length)
{
    struct ClipboardHandle *clipboard;
    struct IFFHandle *iff;
    unsigned char *data = NULL;
    *length = 0U;
    IFFParseBase = OpenLibrary("iffparse.library", 39UL);
    if (IFFParseBase == NULL) return NULL;
    clipboard = OpenClipboard(0UL);
    iff = AllocIFF();
    if (clipboard != NULL && iff != NULL) {
        iff->iff_Stream = (ULONG)clipboard;
        InitIFFasClip(iff);
        if (OpenIFF(iff, IFFF_READ) == 0) {
            if (StopChunk(iff, TERM_ID_FTXT, TERM_ID_CHRS) == 0 && ParseIFF(iff, IFFPARSE_SCAN) == 0) {
                struct ContextNode *node = CurrentChunk(iff);
                if (node != NULL && node->cn_Size > 0L) {
                    ULONG size = (ULONG)node->cn_Size;
                    if (size > TERM_PASTE_MAX) size = TERM_PASTE_MAX;
                    data = (unsigned char *)AllocVec(size, MEMF_ANY);
                    if (data != NULL) {
                        LONG got = ReadChunkBytes(iff, data, (LONG)size);
                        if (got > 0L) *length = (size_t)got;
                        else {
                            FreeVec(data);
                            data = NULL;
                        }
                    }
                }
            }
            CloseIFF(iff);
        }
    }
    if (iff != NULL) FreeIFF(iff);
    if (clipboard != NULL) CloseClipboard(clipboard);
    CloseLibrary(IFFParseBase);
    IFFParseBase = NULL;
    return data;
}

static void copy_selection(oc_term_amiga *term, term_window *w)
{
    unsigned int ax, ay, bx, by;
    size_t capacity = ((size_t)w->text.cols + 1U) * w->text.rows + 1U;
    char *text;
    size_t length;
    if (!w->selected) return;
    if (w->sel_ay < w->sel_by || (w->sel_ay == w->sel_by && w->sel_ax <= w->sel_bx)) {
        ax = w->sel_ax; ay = w->sel_ay; bx = w->sel_bx; by = w->sel_by;
    } else {
        ax = w->sel_bx; ay = w->sel_by; bx = w->sel_ax; by = w->sel_ay;
    }
    text = (char *)AllocVec((ULONG)capacity, MEMF_ANY);
    if (text == NULL) return;
    length = oc_term_screen_text(&w->text, ax, ay, bx, by, text, capacity);
    if (length > 0U) (void)oc_chat_input_amiga_clip_write(text, length);
    term_logf(term, "copy", w, NULL);
    FreeVec(text);
}

static void paste_clipboard(oc_term_amiga *term, term_window *w)
{
    if (w->state != TERM_STATE_OPEN || w->paste != NULL) return;
    w->paste = clip_read(&w->paste_length);
    if (w->paste == NULL) return;
    w->paste_offset = 0U;
    w->paste_start = 1;
    w->paste_end = 1;
    w->paste_bracketed = w->text.bracketed_paste;
    (void)oc_term_screen_view_set(&w->text, 0U);
    term_logf(term, "paste", w, NULL);
}

/* Moves pasted text into the input ring as room allows. Returns 1 when
 * it moved some and more is left (come back at once); with the ring full
 * it returns 0 and the worker wakes the window once it took input
 * (B-W13): a Gateway that takes nothing never makes the window spin. */
static int feed_paste(oc_term_amiga *term, term_window *w)
{
    char chunk[1024];
    term_slot *slot = &term->shared->slots[w->slot];
    size_t room;
    size_t n;
    size_t offset;
    int start;
    int end;
    size_t free_bytes;
    int again;
    if (w->paste == NULL) return 0;
    if (w->state != TERM_STATE_OPEN) {
        FreeVec(w->paste);
        w->paste = NULL;
        return 0;
    }
    ObtainSemaphore(&term->shared->lock);
    free_bytes = ring_room(slot->input_count, TERM_INPUT_RING);
    ReleaseSemaphore(&term->shared->lock);
    room = free_bytes > sizeof(chunk) ? sizeof(chunk) : free_bytes;
    offset = w->paste_offset;
    start = w->paste_start;
    end = w->paste_end;
    n = oc_term_paste_chunk(w->paste, w->paste_length, &offset, w->paste_bracketed, &start, &end, chunk, room);
    if (n > 0U && !queue_input(term, w, (const unsigned char *)chunk, n)) return 0;
    w->paste_offset = offset;
    w->paste_start = start;
    w->paste_end = end;
    if (w->paste_offset >= w->paste_length && !w->paste_end) {
        FreeVec(w->paste);
        w->paste = NULL;
        return 0;
    }
    if (n > 0U) return 1;
    /* No room (the next character or bracket did not fit): wait for the
     * worker. Checked again under the lock it takes input under, so its
     * wake cannot slip between the two. */
    again = 0;
    ObtainSemaphore(&term->shared->lock);
    if (ring_room(slot->input_count, TERM_INPUT_RING) > free_bytes) again = 1;
    else slot->input_waiting = 1;
    ReleaseSemaphore(&term->shared->lock);
    return again;
}

/* --- Window life -------------------------------------------------------- */

static void strip_messages(struct MsgPort *port, struct Window *window)
{
    struct IntuiMessage *message;
    struct Node *next;
    message = (struct IntuiMessage *)port->mp_MsgList.lh_Head;
    while ((next = message->ExecMessage.mn_Node.ln_Succ) != NULL) {
        if (message->IDCMPWindow == window) {
            Remove((struct Node *)message);
            ReplyMsg((struct Message *)message);
        }
        message = (struct IntuiMessage *)next;
    }
}

static void close_window(oc_term_amiga *term, term_window *w)
{
    term_slot *slot = &term->shared->slots[w->slot];
    term_dump(term, w, "close");
    term_logf(term, "close", w, NULL);
    ObtainSemaphore(&term->shared->lock);
    slot->in_use = 0;
    slot->input_count = 0U;
    slot->input_waiting = 0;
    slot->output_count = 0U;
    ReleaseSemaphore(&term->shared->lock);
    wake_worker(term);
    if (w->window != NULL) {
        ClearMenuStrip(w->window);
        Forbid();
        strip_messages(term->idcmp, w->window);
        w->window->UserPort = NULL;
        ModifyIDCMP(w->window, 0UL);
        Permit();
        if (w->prop_added) RemoveGList(w->window, &w->prop, 1L);
        CloseWindow(w->window);
        w->window = NULL;
    }
    if (w->menu != NULL) FreeMenus(w->menu);
    if (w->visual != NULL) FreeVisualInfo(w->visual);
    release_pens(w);
    if (w->font != NULL) CloseFont(w->font);
    if (w->paste != NULL) FreeVec(w->paste);
    oc_term_screen_free(&w->text);
    if (w->pool != NULL) DeletePool(w->pool);
    if (w->cells != NULL) FreeVec(w->cells);
    term->windows[w->slot] = NULL;
    FreeVec(w);
    write_geometry(term);
}

static int start_worker(oc_term_amiga *term)
{
    oc_worker_request request;
    if (term->worker_started && !oc_amiga_worker_finished(&term->worker)) return 1;
    oc_amiga_worker_dispatch(term->worker_port);
    oc_amiga_worker_init(&term->worker, term->worker_port, NULL, NULL);
    oc_amiga_worker_set_priority_policy(&term->worker, OC_WORKER_PRIORITY_SAME_AS_CALLER);
    oc_worker_request_init(&request, 2U, "/openclaw", 0UL);
    if (oc_amiga_worker_start(&term->worker, &request, term_worker_body, term->shared) != OC_WORKER_OK)
        return 0;
    term->worker_started = 1;
    return 1;
}

static struct Menu *make_menu(term_window *w, APTR visual)
{
    struct NewMenu layout[8 + 5 + OC_CONFIG_TERM_LINE_CHOICES + OC_CONFIG_TERM_COLOURS];
    struct Menu *menu;
    unsigned int n;
    unsigned int i;
    char number[12];
    memset(layout, 0, sizeof(layout));
    layout[0].nm_Type = NM_TITLE;
    layout[0].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU);
    layout[1].nm_Type = NM_ITEM;
    layout[1].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_COPY);
    layout[1].nm_CommKey = (STRPTR)"C";
    layout[2].nm_Type = NM_ITEM;
    layout[2].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_PASTE);
    layout[2].nm_CommKey = (STRPTR)"V";
    layout[3].nm_Type = NM_ITEM;
    layout[3].nm_Label = NM_BARLABEL;
    layout[4].nm_Type = NM_ITEM;
    layout[4].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_CLEAR);
    layout[4].nm_CommKey = (STRPTR)"K";
    layout[5].nm_Type = NM_ITEM;
    layout[5].nm_Label = NM_BARLABEL;
    layout[6].nm_Type = NM_ITEM;
    layout[6].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_CLOSE);
    layout[6].nm_CommKey = (STRPTR)"W";
    /* Settings: Scrollback > 256 .. 10000 lines, Colours > Workbench,
     * Light, Dark, one of each checked, then Restore defaults: all of it
     * this window's own (1.0.20). */
    n = 7U;
    layout[n].nm_Type = NM_TITLE;
    layout[n++].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_SETTINGS);
    layout[n].nm_Type = NM_ITEM;
    layout[n++].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_LINES);
    for (i = 0U; i < OC_CONFIG_TERM_LINE_CHOICES; i++) {
        oc_text_format(w->lines_label[i], sizeof(w->lines_label[i]), MSG_TERM_MENU_LINES_N,
            oc_text_number(number, oc_config_term_lines_choice(i)), NULL);
        layout[n].nm_Type = NM_SUB;
        layout[n].nm_Label = (STRPTR)w->lines_label[i];
        layout[n].nm_Flags = (UWORD)(CHECKIT | (oc_config_term_lines_choice(i) == w->lines ? CHECKED : 0));
        layout[n].nm_MutualExclude = (LONG)(((1UL << OC_CONFIG_TERM_LINE_CHOICES) - 1UL) & ~(1UL << i));
        n++;
    }
    layout[n].nm_Type = NM_ITEM;
    layout[n++].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_COLOURS);
    for (i = 0U; i < OC_CONFIG_TERM_COLOURS; i++) {
        layout[n].nm_Type = NM_SUB;
        layout[n].nm_Label = (STRPTR)oc_text(i == 0U ? MSG_TERM_MENU_WORKBENCH : i == 1U ? MSG_TERM_MENU_LIGHT
            : MSG_TERM_MENU_DARK);
        layout[n].nm_Flags = (UWORD)(CHECKIT | (i == w->scheme ? CHECKED : 0));
        layout[n].nm_MutualExclude = (LONG)(((1UL << OC_CONFIG_TERM_COLOURS) - 1UL) & ~(1UL << i));
        n++;
    }
    layout[n].nm_Type = NM_ITEM;
    layout[n++].nm_Label = NM_BARLABEL;
    layout[n].nm_Type = NM_ITEM;
    layout[n++].nm_Label = (STRPTR)oc_text(MSG_TERM_MENU_RESTORE);
    layout[n].nm_Type = NM_END;
    menu = CreateMenus(layout, TAG_END);
    if (menu == NULL) return NULL;
    if (!LayoutMenus(menu, visual, GTMN_NewLookMenus, TRUE, TAG_END)) {
        FreeMenus(menu);
        return NULL;
    }
    return menu;
}

/* The check marks of a window's Settings menu: its own settings. */
static void check_settings_menu(term_window *w)
{
    struct MenuItem *item;
    struct MenuItem *sub;
    unsigned int i;
    if (w->menu == NULL || w->menu->NextMenu == NULL || w->window == NULL) return;
    ClearMenuStrip(w->window);
    item = w->menu->NextMenu->FirstItem;
    for (sub = item != NULL ? item->SubItem : NULL, i = 0U; sub != NULL; sub = sub->NextItem, i++) {
        if (oc_config_term_lines_choice(i) == w->lines) sub->Flags |= CHECKED;
        else sub->Flags &= (UWORD)~CHECKED;
    }
    item = item != NULL ? item->NextItem : NULL;
    for (sub = item != NULL ? item->SubItem : NULL, i = 0U; sub != NULL; sub = sub->NextItem, i++) {
        if (i == w->scheme) sub->Flags |= CHECKED;
        else sub->Flags &= (UWORD)~CHECKED;
    }
    ResetMenuStrip(w->window, w->menu);
}

oc_term_amiga *oc_term_amiga_new(oc_entropy_amiga *entropy, const char *log_path)
{
    oc_term_amiga *term = (oc_term_amiga *)AllocVec((ULONG)sizeof(*term), MEMF_PUBLIC | MEMF_CLEAR);
    if (term == NULL) return NULL;
    term->entropy = entropy;
    if (log_path != NULL) copy_text(term->log_path, sizeof(term->log_path), log_path);
    term->next_generation = 1UL;
    term->lines = OC_CONFIG_TERM_LINES_DEFAULT;
    term->colours = 0U;
    return term;
}

static int prepare(oc_term_amiga *term)
{
    if (term->shared != NULL) return 1;
    if (!term->libraries) {
        GadToolsBase = OpenLibrary("gadtools.library", 39UL);
        KeymapBase = OpenLibrary("keymap.library", 37UL);
        if (GadToolsBase == NULL || KeymapBase == NULL) {
            if (GadToolsBase != NULL) CloseLibrary(GadToolsBase);
            if (KeymapBase != NULL) CloseLibrary(KeymapBase);
            GadToolsBase = NULL;
            KeymapBase = NULL;
            return 0;
        }
        term->libraries = 1;
    }
    term->worker_port = CreateMsgPort();
    term->idcmp = CreateMsgPort();
    term->shared = (term_shared *)AllocVec((ULONG)sizeof(*term->shared), MEMF_PUBLIC | MEMF_CLEAR);
    if (term->worker_port == NULL || term->idcmp == NULL || term->shared == NULL) {
        if (term->worker_port != NULL) DeleteMsgPort(term->worker_port);
        if (term->idcmp != NULL) DeleteMsgPort(term->idcmp);
        if (term->shared != NULL) FreeVec(term->shared);
        term->worker_port = NULL;
        term->idcmp = NULL;
        term->shared = NULL;
        return 0;
    }
    InitSemaphore(&term->shared->lock);
    term->shared->window_task = FindTask(NULL);
    term->shared->window_signal = 1UL << term->worker_port->mp_SigBit;
    return 1;
}

/* Whether a new window for config may use the terminal connection: when
 * no window is open and the worker serves none, any config may; else only
 * the same Gateway (oc_term_same_gateway). */
static int joins_connection(oc_term_amiga *term, const oc_chat_amiga_config *config)
{
    unsigned int i;
    int in_use;
    int same;
    in_use = 0;
    for (i = 0U; i < OC_TERM_SLOTS; i++)
        if (term->windows[i] != NULL) in_use = 1;
    ObtainSemaphore(&term->shared->lock);
    if (term->shared->serving) in_use = 1;
    same = oc_term_same_gateway(&term->shared->config, config);
    ReleaseSemaphore(&term->shared->lock);
    return !in_use || same;
}

oc_term_open_result oc_term_amiga_open(oc_term_amiga *term, struct Screen *screen,
    const oc_chat_amiga_config *config)
{
    term_window *w;
    unsigned int s;
    unsigned int stride;
    unsigned int rows_max;
    unsigned int cols;
    unsigned int rows;
    size_t cells;
    long width;
    long height;
    term_slot *slot;
    oc_term_store store;
    char extra[192];
    char number[12];
    char agent[OC_TERM_AGENT_CAPACITY];
    if (term == NULL || screen == NULL || config == NULL) return OC_TERM_OPEN_NO_WINDOW;
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (term->windows[s] == NULL) break;
    if (s >= OC_TERM_SLOTS) return OC_TERM_OPEN_ALL_IN_USE;
    /* The owner is the agent of this chat, fixed for the window's life. */
    if (oc_term_agent_of_session(config->session_key, agent, sizeof(agent)) == OC_TERM_AGENT_INVALID)
        return OC_TERM_OPEN_NO_AGENT;
    if (!prepare(term)) return OC_TERM_OPEN_NO_MEMORY;
    /* One connection serves every window: while it or a window lives, a
     * window for another Gateway (the chat switched profiles) is refused
     * instead of opening a shell on the old one (#6). */
    if (!joins_connection(term, config)) return OC_TERM_OPEN_OTHER_GATEWAY;
    /* A slot is free again once the worker saw its last window go. */
    w = (term_window *)AllocVec((ULONG)sizeof(*w), MEMF_PUBLIC | MEMF_CLEAR);
    if (w == NULL) return OC_TERM_OPEN_NO_MEMORY;
    w->slot = s;
    w->screen = screen;
    w->font = open_font();
    if (w->font == NULL) {
        FreeVec(w);
        return OC_TERM_OPEN_NO_WINDOW;
    }
    w->cell_w = w->font->tf_XSize;
    w->cell_h = w->font->tf_YSize;
    w->baseline = w->font->tf_Baseline;
    stride = (unsigned int)(screen->Width / (WORD)w->cell_w);
    rows_max = (unsigned int)(screen->Height / (WORD)w->cell_h);
    if (stride > OC_TERM_COLS_MAX) stride = OC_TERM_COLS_MAX;
    if (rows_max > OC_TERM_ROWS_MAX) rows_max = OC_TERM_ROWS_MAX;
    if (stride < 20U) stride = 20U;
    if (rows_max < 4U) rows_max = 4U;
    cells = oc_term_screen_cells(stride, rows_max);
    w->cells = (oc_term_cell *)AllocVec((ULONG)(cells * sizeof(oc_term_cell)), MEMF_ANY);
    /* The scrollback starts empty: its pool takes memory as lines come. */
    w->pool = CreatePool(MEMF_ANY, TERM_POOL_PUDDLE, TERM_POOL_THRESHOLD);
    store.alloc = store_alloc;
    store.release = store_release;
    store.user = w;
    /* The defaults as they are now; later changes of them never reach
     * this window (1.0.20). */
    w->lines = term->lines;
    w->scheme = term->colours;
    if (w->cells == NULL || w->pool == NULL ||
        !oc_term_screen_init(&w->text, w->cells, cells, stride, rows_max, w->lines, &store, 80U, 24U)) {
        if (w->cells != NULL) FreeVec(w->cells);
        if (w->pool != NULL) DeletePool(w->pool);
        CloseFont(w->font);
        FreeVec(w);
        return OC_TERM_OPEN_NO_MEMORY;
    }
    obtain_pens(w);
    w->visual = GetVisualInfo(screen, TAG_END);
    if (w->visual != NULL) w->menu = make_menu(w, w->visual);
    /* 80 x 24 when the screen has room, else what fits; cascaded. */
    width = 80L * (long)w->cell_w + 4L + 22L + (long)screen->WBorLeft;
    height = 24L * (long)w->cell_h + 2L + (long)screen->BarHeight + 1L + 12L + (long)screen->WBorTop;
    if (width > (long)screen->Width) width = (long)screen->Width;
    if (height > (long)screen->Height - (long)screen->BarHeight - 1L)
        height = (long)screen->Height - (long)screen->BarHeight - 1L;
    w->generation = term->next_generation++;
    oc_text_number(number, w->slot + 1U);
    oc_text_format(w->title, sizeof(w->title), MSG_TERM_TITLE_WAITING, number, NULL);
    w->window = OpenWindowTags(NULL,
        WA_CustomScreen, (ULONG)screen,
        WA_Left, (ULONG)(16L * (long)s),
        WA_Top, (ULONG)((long)screen->BarHeight + 1L + 12L * (long)s),
        WA_Width, (ULONG)width,
        WA_Height, (ULONG)height,
        WA_MinWidth, (ULONG)(20L * (long)w->cell_w + 40L),
        WA_MinHeight, (ULONG)(4L * (long)w->cell_h + 30L),
        WA_MaxWidth, (ULONG)~0UL,
        WA_MaxHeight, (ULONG)~0UL,
        WA_Title, (ULONG)w->title,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SizeBRight, TRUE,
        WA_SizeBBottom, TRUE,
        WA_Activate, TRUE,
        WA_SmartRefresh, TRUE,
        WA_NewLookMenus, TRUE,
        WA_ReportMouse, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, 0UL,
        TAG_END);
    if (w->window == NULL) {
        if (w->menu != NULL) FreeMenus(w->menu);
        if (w->visual != NULL) FreeVisualInfo(w->visual);
        release_pens(w);
        CloseFont(w->font);
        oc_term_screen_free(&w->text);
        DeletePool(w->pool);
        FreeVec(w->cells);
        FreeVec(w);
        return OC_TERM_OPEN_NO_WINDOW;
    }
    w->window->UserData = (BYTE *)w;
    w->window->UserPort = term->idcmp;
    ModifyIDCMP(w->window, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS |
        IDCMP_MOUSEMOVE | IDCMP_GADGETDOWN | IDCMP_GADGETUP | IDCMP_MENUPICK | IDCMP_REFRESHWINDOW |
        IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW);
    SetFont(w->window->RPort, w->font);
    if (w->menu != NULL) SetMenuStrip(w->window, w->menu);
    /* The scrollback's scroller in the right border, above the size gadget. */
    w->prop_info.Flags = AUTOKNOB | FREEVERT | PROPNEWLOOK | PROPBORDERLESS;
    w->prop_info.VertBody = MAXBODY;
    w->prop_info.HorizBody = MAXBODY;
    w->prop.LeftEdge = (WORD)(-(w->window->BorderRight - 4));
    w->prop.TopEdge = (WORD)(w->window->BorderTop + 2);
    w->prop.Width = (WORD)(w->window->BorderRight - 8);
    w->prop.Height = (WORD)(-(w->window->BorderTop + w->window->BorderBottom + 4));
    w->prop.Flags = GFLG_RELRIGHT | GFLG_RELHEIGHT;
    w->prop.Activation = GACT_RIGHTBORDER | GACT_RELVERIFY | GACT_IMMEDIATE | GACT_FOLLOWMOUSE;
    w->prop.GadgetType = GTYP_PROPGADGET;
    w->prop.GadgetRender = (APTR)&w->prop_image;
    w->prop.SpecialInfo = (APTR)&w->prop_info;
    w->prop.GadgetID = 1;
    if (w->prop.Width >= 4) {
        (void)AddGList(w->window, &w->prop, -1L, 1L, NULL);
        RefreshGList(&w->prop, w->window, NULL, 1L);
        w->prop_added = 1;
        w->prop_max = (unsigned int)~0U;
    }
    measure(w, &cols, &rows);
    (void)oc_term_screen_resize(&w->text, cols, rows);
    w->state = TERM_STATE_WAIT;
    term->windows[s] = w;
    /* The wish for the worker: this window, its size, the connection. */
    slot = &term->shared->slots[s];
    ObtainSemaphore(&term->shared->lock);
    memcpy(&term->shared->config, config, sizeof(*config));
    if (term->entropy != NULL &&
        oc_entropy_random_fill(&term->entropy->collector, term->shared->entropy,
            sizeof(term->shared->entropy)) == OC_ENTROPY_OK)
        term->shared->has_entropy = 1;
    slot->in_use = 1;
    slot->generation = w->generation;
    slot->cols = w->text.cols;
    slot->rows = w->text.rows;
    strcpy(slot->agent_id, agent);
    slot->opened_agent[0] = '\0';
    slot->input_head = slot->input_count = 0U;
    slot->input_waiting = 0;
    slot->output_head = slot->output_count = 0U;
    slot->state = TERM_STATE_WAIT;
    slot->state_generation = w->generation;
    ReleaseSemaphore(&term->shared->lock);
    redraw_all(w);
    strcpy(extra, "screen=");
    strcat(extra, oc_text_number(number, (unsigned long)screen->Width));
    strcat(extra, "x");
    strcat(extra, oc_text_number(number, (unsigned long)screen->Height));
    strcat(extra, " depth=");
    strcat(extra, oc_text_number(number, w->depth));
    strcat(extra, " font=");
    strcat(extra, oc_text_number(number, w->cell_w));
    strcat(extra, "x");
    strcat(extra, oc_text_number(number, w->cell_h));
    strcat(extra, " pens=");
    strcat(extra, oc_text_number(number, w->pens.count));
    strcat(extra, " lines=");
    strcat(extra, oc_text_number(number, w->lines));
    strcat(extra, " colours=");
    strcat(extra, oc_config_term_colour_name(w->scheme));
    strcat(extra, " agent=");
    strcat(extra, agent[0] != '\0' ? agent : "(gateway)");
    term_logf(term, "open", w, extra);
    write_geometry(term);
    if (!start_worker(term)) {
        close_window(term, w);
        return OC_TERM_OPEN_NO_MEMORY;
    }
    wake_worker(term);
    return OC_TERM_OPEN_OK;
}

void oc_term_amiga_set_defaults(oc_term_amiga *term, unsigned int lines, unsigned int colours)
{
    char extra[64];
    char number[12];
    if (term == NULL) return;
    if (oc_config_term_lines_index(lines) < 0) lines = OC_CONFIG_TERM_LINES_DEFAULT;
    if (colours >= OC_CONFIG_TERM_COLOURS) colours = 0U;
    /* Only windows opened from now on start with these. */
    term->lines = lines;
    term->colours = colours;
    strcpy(extra, "lines=");
    strcat(extra, oc_text_number(number, lines));
    strcat(extra, " colours=");
    strcat(extra, oc_config_term_colour_name(colours));
    term_logf(term, "defaults", NULL, extra);
}

ULONG oc_term_amiga_sigmask(const oc_term_amiga *term)
{
    ULONG mask = 0UL;
    if (term == NULL || term->shared == NULL) return 0UL;
    mask |= 1UL << term->worker_port->mp_SigBit;
    mask |= 1UL << term->idcmp->mp_SigBit;
    if (term->log_path[0] != '\0') mask |= SIGBREAKF_CTRL_E;
    return mask;
}

unsigned int oc_term_amiga_windows(const oc_term_amiga *term)
{
    unsigned int s;
    unsigned int n = 0U;
    if (term == NULL) return 0U;
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (term->windows[s] != NULL) n++;
    return n;
}

static void cell_at(const term_window *w, WORD mx, WORD my, unsigned int *x, unsigned int *y)
{
    long cx = ((long)mx - w->left) / (long)w->cell_w;
    long cy = ((long)my - w->top) / (long)w->cell_h;
    if (cx < 0L) cx = 0L;
    if (cy < 0L) cy = 0L;
    if (cx >= (long)w->text.cols) cx = (long)w->text.cols - 1L;
    if (cy >= (long)w->text.rows) cy = (long)w->text.rows - 1L;
    *x = (unsigned int)cx;
    *y = (unsigned int)cy;
}

static void prop_moved(term_window *w)
{
    unsigned int max = oc_term_screen_view_max(&w->text);
    unsigned long top = ((unsigned long)w->prop_info.VertPot * max + MAXPOT / 2UL) / MAXPOT;
    if (top > max) top = max;
    (void)oc_term_screen_view_set(&w->text, max - (unsigned int)top);
    w->prop_offset = w->text.view_offset;
}

static void resized(oc_term_amiga *term, term_window *w)
{
    unsigned int cols;
    unsigned int rows;
    term_slot *slot = &term->shared->slots[w->slot];
    measure(w, &cols, &rows);
    w->selected = 0;
    w->selecting = 0;
    if (oc_term_screen_resize(&w->text, cols, rows)) {
        ObtainSemaphore(&term->shared->lock);
        if (slot->generation == w->generation) {
            slot->cols = w->text.cols;
            slot->rows = w->text.rows;
        }
        ReleaseSemaphore(&term->shared->lock);
        wake_worker(term);
        term_logf(term, "resize", w, NULL);
    }
    write_geometry(term);
    w->prop_max = (unsigned int)~0U;
    RefreshWindowFrame(w->window);
    redraw_all(w);
}

/*
 * New settings for one window (1.0.20: its Settings menu or Restore
 * defaults; no other window and no settings file changes). A new
 * scrollback size keeps what fits (the oldest lines go first; the reader
 * stays on his lines), new colours take new pens and a full redraw. why
 * names the cause in TERMLOG ("menu", "restore").
 */
static void apply_window(oc_term_amiga *term, term_window *w, unsigned int lines, unsigned int colours,
    const char *why)
{
    char extra[80];
    char number[12];
    if (oc_config_term_lines_index(lines) < 0) lines = OC_CONFIG_TERM_LINES_DEFAULT;
    if (colours >= OC_CONFIG_TERM_COLOURS) colours = 0U;
    if (w == NULL || w->window == NULL) return;
    w->lines = lines;
    if (w->text.scrollback_capacity != lines) {
        oc_term_screen_set_scrollback(&w->text, lines);
        w->prop_max = (unsigned int)~0U;
    }
    if (w->scheme != colours) {
        release_pens(w);
        w->scheme = colours;
        obtain_pens(w);
    }
    check_settings_menu(w);
    redraw_all(w);
    update_scroller(w);
    strcpy(extra, "why=");
    strcat(extra, why);
    strcat(extra, " lines=");
    strcat(extra, oc_text_number(number, lines));
    strcat(extra, " colours=");
    strcat(extra, oc_config_term_colour_name(colours));
    term_logf(term, "prefs", w, extra);
}

static void menu_picked(oc_term_amiga *term, term_window *w, UWORD code, int *closed)
{
    if (w->menu == NULL) return;
    while (code != MENUNULL && !*closed) {
        struct MenuItem *item = ItemAddress(w->menu, (ULONG)code);
        unsigned int number = (unsigned int)ITEMNUM(code);
        if (MENUNUM(code) == MENU_SETTINGS && SUBNUM(code) != NOSUB) {
            unsigned int sub = (unsigned int)SUBNUM(code);
            unsigned int lines = w->lines;
            unsigned int colours = w->scheme;
            if (number == MENU_LINES && sub < OC_CONFIG_TERM_LINE_CHOICES) lines = oc_config_term_lines_choice(sub);
            else if (number == MENU_COLOURS && sub < OC_CONFIG_TERM_COLOURS) colours = sub;
            if (lines != w->lines || colours != w->scheme) apply_window(term, w, lines, colours, "menu");
        } else if (MENUNUM(code) == MENU_SETTINGS && number == MENU_RESTORE) {
            /* The defaults as they are now, for this window only. */
            apply_window(term, w, term->lines, term->colours, "restore");
        }
        if (MENUNUM(code) == 0U) {
            if (number == MENU_COPY) copy_selection(term, w);
            else if (number == MENU_PASTE) paste_clipboard(term, w);
            else if (number == MENU_CLEAR) {
                oc_term_screen_clear_scrollback(&w->text);
                w->prop_max = (unsigned int)~0U;
            } else if (number == MENU_CLOSE) {
                close_window(term, w);
                *closed = 1;
                return;
            }
        }
        if (item == NULL) break;
        code = item->NextSelect;
    }
}

static void handle_message(oc_term_amiga *term, term_window *w, ULONG class, UWORD code, UWORD qualifier,
    WORD mx, WORD my, APTR address)
{
    int closed = 0;
    unsigned int x;
    unsigned int y;
    switch (class) {
    case IDCMP_CLOSEWINDOW:
        close_window(term, w);
        return;
    case IDCMP_NEWSIZE:
        resized(term, w);
        break;
    case IDCMP_REFRESHWINDOW:
        BeginRefresh(w->window);
        EndRefresh(w->window, TRUE);
        break;
    case IDCMP_RAWKEY:
        key_pressed(term, w, code, qualifier, address);
        break;
    case IDCMP_MOUSEBUTTONS:
        if (code == SELECTDOWN && mx >= w->left && my >= w->top &&
            mx < w->left + (long)w->text.cols * (long)w->cell_w && my < w->top + (long)w->text.rows * (long)w->cell_h) {
            cell_at(w, mx, my, &x, &y);
            w->selecting = 1;
            w->selected = 0;
            w->sel_ax = w->sel_bx = x;
            w->sel_ay = w->sel_by = y;
            oc_term_screen_touch_all(&w->text);
        } else if (code == SELECTUP && w->selecting) {
            w->selecting = 0;
            w->selected = !(w->sel_ax == w->sel_bx && w->sel_ay == w->sel_by);
            oc_term_screen_touch_all(&w->text);
        }
        break;
    case IDCMP_MOUSEMOVE:
        if (w->prop_dragging) {
            prop_moved(w);
        } else if (w->selecting) {
            cell_at(w, mx, my, &x, &y);
            if (x != w->sel_bx || y != w->sel_by) {
                w->sel_bx = x;
                w->sel_by = y;
                oc_term_screen_touch_all(&w->text);
            }
        }
        break;
    case IDCMP_GADGETDOWN:
        w->prop_dragging = 1;
        prop_moved(w);
        break;
    case IDCMP_GADGETUP:
        prop_moved(w);
        w->prop_dragging = 0;
        break;
    case IDCMP_MENUPICK:
        menu_picked(term, w, code, &closed);
        if (closed) return;
        break;
    default:
        break;
    }
    render(w);
}

/* Output of the worker for one window; returns 1 when more is left. */
static int pump_window(oc_term_amiga *term, term_window *w)
{
    term_slot *slot = &term->shared->slots[w->slot];
    size_t n = 0U;
    size_t left;
    int state;
    int pasting;
    int was = w->state;
    char reply[OC_TERM_REPLY_CAPACITY];
    size_t reply_length;
    char agent[OC_TERM_AGENT_CAPACITY + 8U];
    ObtainSemaphore(&term->shared->lock);
    if (slot->generation == w->generation)
        n = ring_take(slot->output, TERM_OUTPUT_RING, &slot->output_head, &slot->output_count, w->feed, sizeof(w->feed));
    left = slot->output_count;
    state = slot->state_generation == w->generation ? slot->state : w->state;
    strcpy(agent, "agent=");
    strcat(agent, slot->generation == w->generation && slot->opened_agent[0] != '\0' ? slot->opened_agent : "-");
    ReleaseSemaphore(&term->shared->lock);
    if (n > 0U) {
        unsigned long top = w->text.scrolled;
        unsigned int view = w->text.view_offset;
        int alt = w->text.alt_active;
        oc_term_screen_feed(&w->text, w->feed, n);
        w->bytes_in += (unsigned long)n;
        /* A selection stays while the text under it stays: output that
         * only appends keeps it; scrolling, a view jump or the alternate
         * screen moves the text away, so the selection goes. */
        if ((w->selected || w->selecting) &&
            (w->text.scrolled != top || w->text.view_offset != view || w->text.alt_active != alt)) {
            if (!(w->text.view_offset > 0U && w->text.view_offset != view && w->text.scrolled != top)) {
                w->selected = 0;
                w->selecting = 0;
                oc_term_screen_touch_all(&w->text);
            }
        }
    }
    w->state = state;
    reply_length = oc_term_screen_take_reply(&w->text, reply, sizeof(reply));
    if (reply_length > 0U) (void)queue_input(term, w, (const unsigned char *)reply, reply_length);
    if (w->text.title_changed || was != w->state) {
        w->text.title_changed = 0;
        set_title(term, w);
    }
    if (was != w->state) {
        term_logf(term, w->state == TERM_STATE_OPEN ? "state-open" : w->state == TERM_STATE_ENDED
            ? "state-ended" : "state-wait", w, w->state == TERM_STATE_OPEN ? agent : NULL);
        if (w->state == TERM_STATE_ENDED) term_dump(term, w, "ended");
    }
    pasting = feed_paste(term, w);
    /* During a burst (a full chunk still waits) the screen is drawn at most
     * every TERM_RENDER_TICKS; the text is kept up to date meanwhile. */
    if (!(left >= sizeof(w->feed) && window_ticks() - w->rendered_at < TERM_RENDER_TICKS)) render(w);
    /* Come back at once only for a full chunk (or a paste that moved on):
     * smaller rests and a paste waiting for room wait for the worker's
     * next wake, so the window never spins on a trickle of output or a
     * Gateway that takes no input, and never starves the worker of the
     * same priority. */
    return left >= sizeof(w->feed) || pasting;
}

/* The worker has ended (F-M1): it could not start (no memory for its
 * buffers) or stopped. Every window still waiting for it ends with a
 * note instead of waiting for good; a new window starts a new worker. */
static void end_orphaned_windows(oc_term_amiga *term)
{
    char notice[256];
    unsigned int s;
    int any = 0;
    ObtainSemaphore(&term->shared->lock);
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        term_window *w = term->windows[s];
        term_slot *slot = &term->shared->slots[s];
        if (w == NULL || slot->generation != w->generation) continue;
        if (slot->state_generation == w->generation && slot->state != TERM_STATE_WAIT) continue;
        slot_notice_locked(slot, notice, sizeof(notice), oc_text(MSG_TERM_MEMORY));
        slot->state = TERM_STATE_ENDED;
        slot->state_generation = w->generation;
        slot->input_count = 0U;
        slot->input_waiting = 0;
        any = 1;
    }
    ReleaseSemaphore(&term->shared->lock);
    if (any) term_log(term, "worker ended while windows waited");
}

void oc_term_amiga_handle(oc_term_amiga *term, ULONG signals)
{
    struct IntuiMessage *message;
    unsigned int s;
    int more = 0;
    if (term == NULL || term->shared == NULL) return;
    /* The worker's lifecycle messages (STARTED, terminal). */
    oc_amiga_worker_dispatch(term->worker_port);
    if (term->worker_started && oc_amiga_worker_finished(&term->worker)) end_orphaned_windows(term);
    while ((message = (struct IntuiMessage *)GetMsg(term->idcmp)) != NULL) {
        ULONG class = message->Class;
        UWORD code = message->Code;
        UWORD qualifier = message->Qualifier;
        WORD mx = message->MouseX;
        WORD my = message->MouseY;
        APTR address = message->IAddress;
        APTR previous = NULL;
        term_window *w = (term_window *)message->IDCMPWindow->UserData;
        /* The dead-key state lives in the message; copy it before replying. */
        if (class == IDCMP_RAWKEY && address != NULL) previous = *(APTR *)address;
        ReplyMsg((struct Message *)message);
        if (w == NULL) continue;
        for (s = 0U; s < OC_TERM_SLOTS; s++)
            if (term->windows[s] == w) break;
        if (s >= OC_TERM_SLOTS) continue;
        handle_message(term, w, class, code, qualifier, mx, my, class == IDCMP_RAWKEY ? (APTR)&previous : address);
    }
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (term->windows[s] != NULL && pump_window(term, term->windows[s])) more = 1;
    if ((signals & SIGBREAKF_CTRL_E) && term->log_path[0] != '\0') {
        /* Eleven counters of up to ten digits each with their names. */
        char line[320];
        char number[12];
        for (s = 0U; s < OC_TERM_SLOTS; s++)
            if (term->windows[s] != NULL) term_dump(term, term->windows[s], "request");
        strcpy(line, "counters connects=");
        strcat(line, oc_text_number(number, term->shared->connects));
        strcat(line, " admin=");
        strcat(line, oc_text_number(number, term->shared->admin_logins));
        strcat(line, " upgrades=");
        strcat(line, oc_text_number(number, term->shared->upgrades_requested));
        strcat(line, " approved=");
        strcat(line, oc_text_number(number, term->shared->upgrades_approved));
        strcat(line, " frames=");
        strcat(line, oc_text_number(number, term->shared->frames));
        strcat(line, " skipped=");
        strcat(line, oc_text_number(number, term->shared->frames_skipped));
        strcat(line, " input-errors=");
        strcat(line, oc_text_number(number, term->shared->inputs_failed));
        strcat(line, " resize-errors=");
        strcat(line, oc_text_number(number, term->shared->resizes_failed));
        strcat(line, " overdue=");
        strcat(line, oc_text_number(number, term->shared->requests_overdue));
        strcat(line, " grants-unsaved=");
        strcat(line, oc_text_number(number, term->shared->grants_unsaved));
        strcat(line, " windows=");
        strcat(line, oc_text_number(number, oc_term_amiga_windows(term)));
        term_log(term, line);
    }
    /* More output waits: come back after the chat had its turn. */
    if (more) Signal(FindTask(NULL), 1UL << term->worker_port->mp_SigBit);
}

void oc_term_amiga_free(oc_term_amiga *term, oc_term_amiga_overdue_fn overdue, void *overdue_user)
{
    unsigned int s;
    unsigned long rounds;
    if (term == NULL) return;
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (term->windows[s] != NULL) close_window(term, term->windows[s]);
    if (term->worker_started) {
        /* The closes of the sessions go out and are answered first (at
         * most three seconds), so no PTY waits detached on the Gateway. */
        unsigned int waited;
        for (waited = 0U; waited < 60U && term->shared->sessions_busy &&
            !oc_amiga_worker_finished(&term->worker); waited++) {
            oc_amiga_worker_dispatch(term->worker_port);
            Delay(3UL);
        }
    }
    if (term->worker_started) {
        /* The caller's callback only shows the wait: no term_log there, a
         * worker stuck while it holds the file lock would hold us too. */
        rounds = oc_amiga_worker_stop(&term->worker, term->worker_port,
            OC_AMIGA_WORKER_STOP_ROUND_TICKS, overdue, overdue_user);
        if (rounds != 0UL) {
            char line[64];
            char number[12];
            /* The worker has ended: it holds no lock any more. */
            strcpy(line, "worker ended after waiting rounds=");
            strcat(line, oc_text_number(number, rounds));
            term_log(term, line);
        }
    }
    if (term->idcmp != NULL) DeleteMsgPort(term->idcmp);
    if (term->worker_port != NULL) DeleteMsgPort(term->worker_port);
    if (term->shared != NULL) {
        wipe(term->shared, sizeof(*term->shared));
        FreeVec(term->shared);
    }
    if (term->libraries) {
        CloseLibrary(GadToolsBase);
        CloseLibrary(KeymapBase);
        GadToolsBase = NULL;
        KeymapBase = NULL;
    }
    FreeVec(term);
}
