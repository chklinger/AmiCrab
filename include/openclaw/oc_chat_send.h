#ifndef OPENCLAW_OC_CHAT_SEND_H
#define OPENCLAW_OC_CHAT_SEND_H

#include <stddef.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_outbox.h"

/*
 * Senden, Abbrechen and the send queue of the chat window: the outbox
 * (oc_chat_outbox.h) plus what the window kept beside it up to 0.9.18 in
 * src/openclaw_app.c: which message the running SEND command carries,
 * which run the running ABORT command ends, released runs whose
 * chat.abort (forgetting) is still to be posted, the retry pause after a
 * message could not be written, and the client run ids.
 *
 * Platform-free and host-tested (tests/test_chat_send.c). The window owns
 * the composer gadget, the transcript and the worker: it asks this module
 * what is due and tells it what happened. Times are seconds (outbox time).
 */

/* After a send that could not even be written (Gateway unreachable). */
#define OC_CHAT_SEND_UNSENT_RETRY_S 10UL

typedef struct oc_chat_send {
    oc_chat_outbox outbox;
    /* The message whose SEND command runs (-1 = none). */
    int send_slot;
    /* The message whose ABORT command runs (-1 = none or a released run). */
    int abort_slot;
    /* Client run ids made so far (part of each id). */
    unsigned long run_counter;
    /* Connection losses already applied to the outbox. */
    unsigned long seen_link_drops;
    /* No SEND before this time (0 = no pause). */
    unsigned long unsent_until;
    /* Released uncertain runs: chat.abort (forgetting) still to post. */
    char forget_key[OC_CHAT_OUTBOX_CAPACITY][OC_CHAT_SESSION_CAPACITY];
    char forget_run[OC_CHAT_OUTBOX_CAPACITY][OC_CHAT_ID_CAPACITY];
    unsigned int forget_count;
} oc_chat_send;

void oc_chat_send_init(oc_chat_send *send);

/* Whether anything is pending: messages in any state or released runs to
 * forget (a profile switch must wait for them). */
int oc_chat_send_pending(const oc_chat_send *send);

/* --- Senden ------------------------------------------------------------- */

/* Why Senden keeps the composer's text, before it is even read. */
typedef enum oc_chat_compose_check {
    OC_CHAT_COMPOSE_OK = 0,
    /* No identity: nothing can authenticate; no status text. */
    OC_CHAT_COMPOSE_SILENT = 1,
    /* The restored chat is not confirmed yet (MSG_DRAFT_KEPT_CHECK). */
    OC_CHAT_COMPOSE_KEPT_CHECK = 2,
    /* A selected chat opens after the running command (MSG_DRAFT_KEPT_SWITCH). */
    OC_CHAT_COMPOSE_KEPT_SWITCH = 3,
    /* No Gateway address configured yet (MSG_NO_GATEWAY_STATUS). */
    OC_CHAT_COMPOSE_NO_GATEWAY = 4
} oc_chat_compose_check;

oc_chat_compose_check oc_chat_send_compose_check(int need_identity, int check_restored_chat,
    int switch_pending, int gateway_missing);

/* Status text id when a typed message could not be queued (the text stays
 * in the composer); 0 for OC_CHAT_OUTBOX_OK. */
unsigned long oc_chat_send_queue_refusal(oc_chat_outbox_result result);

/* A chat's never-written messages are tried again (also every chat's, for
 * a NULL key); any retry ends the pause. Returns how many. */
unsigned int oc_chat_send_retry_held(oc_chat_send *send, const char *session_key);

/* The client run id (chat.send idempotencyKey) "amiga-<ticks>-<mix>-<n>",
 * unique per message; output holds OC_CHAT_ID_CAPACITY bytes. */
void oc_chat_send_run_id(oc_chat_send *send, unsigned long ticks, unsigned long mix,
    char *output);

/* The next message to send (any chat), once the pause is over; the pause
 * ends when due. 1 with its slot. */
int oc_chat_send_next(oc_chat_send *send, unsigned long now, unsigned int *slot);

/* The message at slot becomes the running SEND with run id run. */
int oc_chat_send_begin(oc_chat_send *send, unsigned int slot, const char *run, unsigned long now);

/* The SEND command could not be started: the message was not written and
 * waits for the pause. */
void oc_chat_send_not_started(oc_chat_send *send, unsigned int slot, unsigned long now);

/* The SEND command ended: its slot (and 1), or 0 when none ran. */
int oc_chat_send_take(oc_chat_send *send, unsigned int *slot);

/* The SEND's result for its message; an unwritten one starts the pause.
 * Returns the message's state afterwards. */
oc_chat_outbox_state oc_chat_send_finished(oc_chat_send *send, unsigned int slot,
    oc_chat_send_result result, const char *run_id, unsigned long now);

/* The worker's count of lost connections: acknowledged runs may have lost
 * events, so they become uncertain (never resent). 1 when it changed. */
int oc_chat_send_link_drops(oc_chat_send *send, unsigned long drops, unsigned long now);

/* Status line of the open chat's send state ("" and 0 when it has none). */
int oc_chat_send_status(const oc_chat_send *send, const char *open_key, char *text,
    size_t capacity);

/* --- Abbrechen ---------------------------------------------------------- */

/* What Abbrechen does (the open chat's message first, else the command). */
typedef enum oc_chat_abort_action {
    /* Nothing to do. */
    OC_CHAT_ABORT_NONE = 0,
    /* The open chat has a message, but nothing to do for it now (a send
     * that is not the running command, an abort already requested). */
    OC_CHAT_ABORT_OWN_NOTHING = 1,
    /* Its message is the running SEND: abort it before the ACK. */
    OC_CHAT_ABORT_SENDING = 2,
    /* Its acknowledged run: request chat.abort (posted when free). */
    OC_CHAT_ABORT_REPLY = 3,
    /* Its uncertain message: the user releases it (forgotten, never resent). */
    OC_CHAT_ABORT_RELEASE = 4,
    /* Its never-written message: back into an empty composer; refused
     * while the composer holds text (oc_chat_send_held_admit). */
    OC_CHAT_ABORT_HELD = 5,
    /* No own message: end the running non-send command; the connection stays. */
    OC_CHAT_ABORT_COMMAND = 6,
    /* No session, a one-shot worker runs (the connection test): cancel it. */
    OC_CHAT_ABORT_WORKER = 7
} oc_chat_abort_action;

typedef struct oc_chat_abort_input {
    const char *open_key;
    int command_active;
    int session_running;
    /* The running command is a SEND or an ABORT (another chat's business). */
    int command_is_send_or_abort;
    /* app_busy: a command, a one-shot worker or a closing session. */
    int busy;
} oc_chat_abort_input;

/* slot: the open chat's message (for the own actions). */
oc_chat_abort_action oc_chat_send_abort_plan(const oc_chat_send *send,
    const oc_chat_abort_input *input, unsigned int *slot);

/*
 * OC_CHAT_ABORT_HELD: the held message goes back into the composer only
 * when that loses nothing. Neither text is ever dropped: the composer is
 * read first and must be empty; the message leaves the queue only after
 * the composer was read back holding it. Nothing is sent.
 */
typedef enum oc_chat_held_outcome {
    /* In the composer and gone from the queue. */
    OC_CHAT_HELD_RETURNED = 0,
    /* The composer holds text: refused, both texts stay as they are. */
    OC_CHAT_HELD_KEPT_INPUT = 1,
    /* The composer could not be read, the text not converted (no memory),
     * or it did not arrive intact: the message stays held. */
    OC_CHAT_HELD_KEPT_ERROR = 2
} oc_chat_held_outcome;

/* Before: the composer's export (NULL: it could not be read). RETURNED when
 * it is empty; line breaks alone (an empty editor's line) count as empty,
 * anything else, spaces included, is the user's text. */
oc_chat_held_outcome oc_chat_send_held_admit(const char *composer);

/* After placing: RETURNED only when the composer (read back; NULL: could
 * not be read) holds exactly expected, trailing line breaks aside. */
oc_chat_held_outcome oc_chat_send_held_verify(const char *expected, const char *composer);

/* The status line for an outcome (a text id). */
unsigned long oc_chat_send_held_text(oc_chat_held_outcome outcome);

/* RETURNED takes the message out of the queue (it must still be the HELD
 * message in slot); any other outcome keeps it. 1 when removed. */
int oc_chat_send_held_take(oc_chat_send *send, unsigned int slot, oc_chat_held_outcome outcome);

/* OC_CHAT_ABORT_REPLY: mark the run; pump_work posts the ABORT. */
void oc_chat_send_request_abort(oc_chat_send *send, unsigned int slot);

/* OC_CHAT_ABORT_RELEASE: release the chat's uncertain message; a run the
 * Gateway knows is remembered for chat.abort (while there is room).
 * 1 when released. */
int oc_chat_send_release(oc_chat_send *send, const char *session_key);

/* The next ABORT to post: a released run first (forgotten, popped even if
 * the command then cannot start), else the first requested reply abort
 * (marked as posted). 1 with the target. */
typedef struct oc_chat_abort_request {
    char session_key[OC_CHAT_SESSION_CAPACITY];
    char run_id[OC_CHAT_ID_CAPACITY];
    int forget;
    /* The message (-1 for a released run). */
    int slot;
} oc_chat_abort_request;

int oc_chat_send_next_abort(oc_chat_send *send, oc_chat_abort_request *request);

/* The ABORT command could not be started: a reply abort is requested again. */
void oc_chat_send_abort_not_started(oc_chat_send *send, const oc_chat_abort_request *request);

/* The ABORT command ended; delivered = completed. An undelivered abort of
 * a still running reply may be requested again. */
void oc_chat_send_abort_finished(oc_chat_send *send, int delivered);

#endif
