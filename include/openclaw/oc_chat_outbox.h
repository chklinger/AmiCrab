#ifndef OPENCLAW_OC_CHAT_OUTBOX_H
#define OPENCLAW_OC_CHAT_OUTBOX_H

#include <stddef.h>

/*
 * Portable send policy of the chat window (0.9.3).
 *
 * A chat.send no longer occupies the worker until the reply is complete: the
 * worker's SEND command ends with the Gateway's acknowledgement, and the
 * reply arrives afterwards as run events on the same task-owned connection.
 * Meanwhile the window stays navigable, other chats can send, and further
 * messages for a chat whose reply is still pending wait in a bounded FIFO.
 *
 * oc_chat_outbox (window side) holds every message from "Senden" until its
 * run has ended, identified by session key + run id:
 *
 *   QUEUED     typed and waiting ("Wartet"); never written to the Gateway.
 *   SENDING    the worker runs its SEND command (written at most once).
 *   WAITING    acknowledged ("Nachricht angekommen - warte auf Antwort").
 *   UNCERTAIN  written, but delivery or completion is unknown: no ACK within
 *              OC_CHAT_OUTBOX_ACK_TIMEOUT_S, the connection was lost, or no
 *              run activity for OC_CHAT_OUTBOX_REPLY_TIMEOUT_S. It is never
 *              resent. A late ACK, delta, or end of the same run resolves it.
 *   HELD       never written, but sending failed OC_CHAT_OUTBOX_UNSENT_ATTEMPTS
 *              times (Gateway unreachable); the next explicit action retries.
 *
 * Since #122 (after 1.0.23) a chat dispatches its next QUEUED message as
 * soon as none of its messages is SENDING and no older message of it is
 * still unwritten (QUEUED, or HELD without maybe_written), like the
 * WebChat: a running reply (WAITING) or an unclear earlier message
 * (UNCERTAIN) no longer holds the next message back; when the Gateway runs
 * it is its own business. Messages are still written one at a time and in
 * order. An UNCERTAIN message is never resent; it leaves only when it
 * resolves or the user decides explicitly (oc_chat_outbox_release: the
 * window sends chat.abort for that run and forgets it). Chats never block
 * each other.
 *
 * A message restored after a restart (src/oc_chat_unsent.c) is HELD with
 * `restored` set and waits for the user's explicit Senden; an automatic
 * retry (after a reconnect) never sends it. One that may already have been
 * written before the restart (`maybe_written`) is never sent again at all:
 * the user can take it into the input (and send it as a new message) or
 * leave it; it does not hold the chat's later messages back.
 *
 * oc_chat_run_table (worker side) lists the runs the worker wrote, so it can
 * route their events (from any chat, during any command or while idle) to
 * the window, including a late ACK of a send whose ACK wait timed out.
 *
 * Every bound is fixed; nothing here allocates. Times are whole seconds of
 * any monotonic-enough clock chosen by the caller.
 */

#define OC_CHAT_OUTBOX_KEY_CAPACITY 192U
#define OC_CHAT_OUTBOX_RUN_CAPACITY 96U
/* UTF-8 message text; equals OC_CHAT_AMIGA_MESSAGE_CAPACITY. */
#define OC_CHAT_OUTBOX_TEXT_CAPACITY 4096U
/* Messages of all chats from Senden until their run ended. */
#define OC_CHAT_OUTBOX_CAPACITY 8U
/* Messages of one chat (the one in flight plus the waiting ones). */
#define OC_CHAT_OUTBOX_PER_SESSION 4U
/* The worker's SEND command waits this long for the chat.send response. */
#define OC_CHAT_OUTBOX_ACK_TIMEOUT_S 60UL
/* An acknowledged run without any event of its own for this long is
 * reported as missing its completion (not as failed). */
#define OC_CHAT_OUTBOX_REPLY_TIMEOUT_S 600UL
/* Consecutive never-written send failures before the message is HELD. */
#define OC_CHAT_OUTBOX_UNSENT_ATTEMPTS 3U
/* The worker reports activity of a run at most this often. */
#define OC_CHAT_RUN_ACTIVITY_INTERVAL_S 5UL

typedef enum oc_chat_outbox_state {
    OC_CHAT_OUTBOX_FREE = 0,
    OC_CHAT_OUTBOX_QUEUED = 1,
    OC_CHAT_OUTBOX_SENDING = 2,
    OC_CHAT_OUTBOX_WAITING = 3,
    OC_CHAT_OUTBOX_UNCERTAIN = 4,
    OC_CHAT_OUTBOX_HELD = 5
} oc_chat_outbox_state;

/* Why a message is UNCERTAIN. */
typedef enum oc_chat_outbox_reason {
    OC_CHAT_OUTBOX_REASON_NONE = 0,
    OC_CHAT_OUTBOX_REASON_NO_ACK = 1,     /* no chat.send response in time */
    OC_CHAT_OUTBOX_REASON_LINK = 2,       /* connection lost after writing */
    OC_CHAT_OUTBOX_REASON_NO_REPLY = 3,   /* acknowledged, run went silent */
    OC_CHAT_OUTBOX_REASON_ABORT = 4       /* Abbrechen without confirmed abort */
} oc_chat_outbox_reason;

/* Result of the worker's SEND command. */
typedef enum oc_chat_send_result {
    OC_CHAT_SEND_RESULT_ACCEPTED = 0,   /* ACK received; the run is tracked */
    OC_CHAT_SEND_RESULT_REJECTED = 1,   /* ok:false; the Gateway did not run it */
    OC_CHAT_SEND_RESULT_UNSENT = 2,     /* not a byte was written */
    OC_CHAT_SEND_RESULT_UNCERTAIN = 3,  /* written; no ACK in time or link lost */
    OC_CHAT_SEND_RESULT_CANCELLED = 4   /* aborted before the ACK; chat.abort sent */
} oc_chat_send_result;

/* Kind of a run event routed by the worker. */
typedef enum oc_chat_run_event_kind {
    OC_CHAT_RUN_EVENT_ACTIVITY = 1,   /* delta or agent item */
    OC_CHAT_RUN_EVENT_FINAL = 2,
    OC_CHAT_RUN_EVENT_ABORTED = 3,
    OC_CHAT_RUN_EVENT_ERROR = 4,
    OC_CHAT_RUN_EVENT_ACCEPTED = 5,   /* late chat.send ACK */
    OC_CHAT_RUN_EVENT_REJECTED = 6    /* late chat.send ok:false */
} oc_chat_run_event_kind;

/* What applying a run event did. */
typedef enum oc_chat_outbox_effect {
    OC_CHAT_OUTBOX_IGNORED = 0,   /* no message of that session + run */
    OC_CHAT_OUTBOX_ACTIVE = 1,    /* the run is (again) known to be running */
    OC_CHAT_OUTBOX_ENDED = 2,     /* the run ended; its message left the outbox */
    OC_CHAT_OUTBOX_DEFERRED = 3   /* the end arrived before the ACK; applied then */
} oc_chat_outbox_effect;

typedef enum oc_chat_outbox_result {
    OC_CHAT_OUTBOX_OK = 0,
    OC_CHAT_OUTBOX_INVALID = 1,
    OC_CHAT_OUTBOX_FULL = 2,          /* all OC_CHAT_OUTBOX_CAPACITY slots used */
    OC_CHAT_OUTBOX_SESSION_FULL = 3,  /* OC_CHAT_OUTBOX_PER_SESSION reached */
    OC_CHAT_OUTBOX_TOO_LONG = 4
} oc_chat_outbox_result;

typedef struct oc_chat_outbox_entry {
    oc_chat_outbox_state state;
    oc_chat_outbox_reason reason;
    unsigned long order;
    char session_key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    char run_id[OC_CHAT_OUTBOX_RUN_CAPACITY];
    char text[OC_CHAT_OUTBOX_TEXT_CAPACITY];
    unsigned long since;
    unsigned long activity;
    unsigned int attempts;
    /* The run ended (event) while the SEND command still waited for its ACK. */
    int ended_early;
    /* Abbrechen was requested for this run (1); the window sets 2 once its
     * chat.abort is posted. */
    int abort_requested;
    /* The picture sent with the text (an oc_chat_attach id; 0 = none). It
     * is needed only until the message was written. */
    unsigned long attachment;
    /* HELD only: restored after a restart (#122); never sent without the
     * user's explicit Senden of that chat. */
    int restored;
    /* HELD only: it may have been written before the restart (no receipt
     * arrived). Never sent again, never holds the chat's queue. */
    int maybe_written;
} oc_chat_outbox_entry;

typedef struct oc_chat_outbox {
    oc_chat_outbox_entry entries[OC_CHAT_OUTBOX_CAPACITY];
    unsigned long next_order;
} oc_chat_outbox;

void oc_chat_outbox_init(oc_chat_outbox *box);

/* Appends a message to the chat's FIFO; *index receives its slot. */
oc_chat_outbox_result oc_chat_outbox_enqueue(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long now,
    unsigned int *index);

/*
 * The same with a picture (an oc_chat_attach id). The text may then be
 * empty: a picture alone is a message. attachment 0 is
 * oc_chat_outbox_enqueue.
 */
oc_chat_outbox_result oc_chat_outbox_enqueue_with(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long attachment,
    unsigned long now,
    unsigned int *index);

/*
 * A message restored after a restart (#122): HELD, `restored`, with its
 * pictures' group (0 = none) and whether it may have been written. The
 * bounds of oc_chat_outbox_enqueue_with apply.
 */
oc_chat_outbox_result oc_chat_outbox_restore(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long attachment,
    int maybe_written,
    unsigned long now,
    unsigned int *index);

/*
 * The message to send next: the oldest QUEUED one whose chat has no
 * message SENDING and no older unwritten message (QUEUED, or HELD without
 * maybe_written). A WAITING or UNCERTAIN message of the chat does not hold
 * it back (#122). Returns 1 and the slot, else 0.
 */
int oc_chat_outbox_next(const oc_chat_outbox *box, unsigned int *index);

/* The worker starts writing it as run_id: QUEUED -> SENDING. */
int oc_chat_outbox_begin_send(oc_chat_outbox *box, unsigned int index, const char *run_id, unsigned long now);

/*
 * The SEND command ended. ACCEPTED: WAITING (or the message leaves when its
 * run already ended); ack_run_id, when non-empty, replaces the client run id.
 * REJECTED and CANCELLED remove it. UNSENT returns it to the head of the
 * chat's queue (HELD after OC_CHAT_OUTBOX_UNSENT_ATTEMPTS). UNCERTAIN keeps
 * it without ever resending. Returns the effect for the caller's display.
 */
oc_chat_outbox_effect oc_chat_outbox_send_result(
    oc_chat_outbox *box,
    unsigned int index,
    oc_chat_send_result result,
    const char *ack_run_id,
    unsigned long now);

/* A run event for session_key + run_id; see oc_chat_outbox_effect. */
oc_chat_outbox_effect oc_chat_outbox_run_event(
    oc_chat_outbox *box,
    const char *session_key,
    const char *run_id,
    oc_chat_run_event_kind kind,
    unsigned long now,
    unsigned int *index);

/* Reply timeout check: WAITING runs silent too long become UNCERTAIN.
 * Returns how many changed. */
unsigned int oc_chat_outbox_tick(oc_chat_outbox *box, unsigned long now);

/* The connection dropped: acknowledged runs may have lost events. */
unsigned int oc_chat_outbox_link_lost(oc_chat_outbox *box, unsigned long now);

/*
 * Whether a chat has a message in flight (SENDING, WAITING, UNCERTAIN, or
 * HELD); 1 and the oldest one's slot, else 0. Since #122 a chat may have
 * several; Abbrechen chooses with oc_chat_outbox_oldest.
 */
int oc_chat_outbox_active(const oc_chat_outbox *box, const char *session_key, unsigned int *index);

/* The chat's oldest message in `state`; 1 and its slot, else 0. */
int oc_chat_outbox_oldest(const oc_chat_outbox *box, const char *session_key,
    oc_chat_outbox_state state, unsigned int *index);

/* Abbrechen pressed for this run: remembered, nothing else changes. */
void oc_chat_outbox_abort_requested(oc_chat_outbox *box, unsigned int index);

/*
 * Explicit user decision for the chat's oldest UNCERTAIN message
 * (Abbrechen): it leaves the outbox and run_out receives its run id, so the caller sends
 * chat.abort for it and stops tracking it. It is never resent; the chat's
 * queue continues afterwards. Returns 1 when something was released.
 */
int oc_chat_outbox_release(
    oc_chat_outbox *box,
    const char *session_key,
    char *run_out,
    size_t run_capacity);

/*
 * HELD messages (never written) of a chat are queued again: the user's
 * explicit Senden, restored ones included. session_key NULL is the
 * automatic retry of every chat after a reconnect: restored messages keep
 * waiting for the user. A maybe_written message is never queued again.
 * Returns how many.
 */
unsigned int oc_chat_outbox_retry_held(oc_chat_outbox *box, const char *session_key);

/* Removes a QUEUED or HELD message (never written, or restored as maybe
 * written: the user took it); 1 when removed. */
int oc_chat_outbox_discard(oc_chat_outbox *box, unsigned int index);

/* 1 when every message is QUEUED or HELD: none is on the Gateway's side,
 * so all of them may be parked (oc_chat_unsent_park) for a profile switch. */
int oc_chat_outbox_parkable(const oc_chat_outbox *box);

/* Messages of a chat in FIFO order (slots into indexes); returns the count. */
unsigned int oc_chat_outbox_list(
    const oc_chat_outbox *box,
    const char *session_key,
    unsigned int *indexes,
    unsigned int capacity);

/* QUEUED messages of a chat. */
unsigned int oc_chat_outbox_queued(const oc_chat_outbox *box, const char *session_key);

/* Every message in any state (0 when idle). */
unsigned int oc_chat_outbox_used(const oc_chat_outbox *box);

/* Slot of session_key + run_id; 1 when found. */
int oc_chat_outbox_find_run(
    const oc_chat_outbox *box,
    const char *session_key,
    const char *run_id,
    unsigned int *index);

/* --- worker side --------------------------------------------------------- */

typedef struct oc_chat_run_entry {
    int used;
    int acked;
    char session_key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    char run_id[OC_CHAT_OUTBOX_RUN_CAPACITY];
    /* Request id of the chat.send ("" once answered). */
    char request_id[12];
    int reported_valid;
    unsigned long reported;
} oc_chat_run_entry;

typedef struct oc_chat_run_table {
    oc_chat_run_entry entries[OC_CHAT_OUTBOX_CAPACITY];
} oc_chat_run_table;

void oc_chat_run_table_init(oc_chat_run_table *table);
/* 0 when full or the values do not fit. */
int oc_chat_run_table_add(
    oc_chat_run_table *table,
    const char *session_key,
    const char *run_id,
    const char *request_id);
/* Slot of session_key + run_id (keys compare like the Gateway's), or -1. */
int oc_chat_run_table_find(const oc_chat_run_table *table, const char *session_key, const char *run_id);
/* Slot whose chat.send request_id is still unanswered, or -1. */
int oc_chat_run_table_find_request(const oc_chat_run_table *table, const char *request_id);
/* The chat.send was answered: ACK (with the Gateway run id, may be "") or not. */
void oc_chat_run_table_answered(oc_chat_run_table *table, int slot, const char *ack_run_id);
void oc_chat_run_table_remove(oc_chat_run_table *table, int slot);
/* 1 when activity of the run should be reported now (throttled). */
int oc_chat_run_table_activity_due(oc_chat_run_table *table, int slot, unsigned long now);
unsigned int oc_chat_run_table_count(const oc_chat_run_table *table);

#endif
