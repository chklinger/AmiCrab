#ifndef OPENCLAW_OC_CHAT_SEND_H
#define OPENCLAW_OC_CHAT_SEND_H

#include <stddef.h>
#include <stdio.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"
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
    /* Released uncertain runs: chat.abort (forgetting) still to post, the
     * oldest first, each key + run once (#71). */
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
 * ends when due. 1 with its slot. None while released runs still wait to
 * be forgotten (#71): every run the worker may hold is then either an
 * outbox message or a queued forget, so at most OC_CHAT_OUTBOX_CAPACITY
 * forgets are ever needed and none is dropped. */
int oc_chat_send_next(oc_chat_send *send, unsigned long now, unsigned int *slot);

/* The message at slot becomes the running SEND with run id run. */
int oc_chat_send_begin(oc_chat_send *send, unsigned int slot, const char *run, unsigned long now);

/* The SEND command could not be started: the message was not written and
 * waits for the pause. */
void oc_chat_send_not_started(oc_chat_send *send, unsigned int slot, unsigned long now);

/* The SEND command ended: its slot (and 1), or 0 when none ran. */
int oc_chat_send_take(oc_chat_send *send, unsigned int *slot);

/* Whether something pending is not parkable (oc_chat_outbox_parkable):
 * a message on the Gateway's side or a released run still to forget. */
int oc_chat_send_busy_pending(const oc_chat_send *send);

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

/*
 * What Abbrechen does (the open chat's running work first, else the
 * command). Since #122 Abbrechen only stops: it never takes a message's
 * text or attachments back into the input, and never touches the draft.
 * An unsent (HELD) message stays where it is; Edit > "Unsent message to
 * input" (oc_chat_send_unsent_pick) is the explicit way to edit it.
 */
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
    /* 5 was "held message back into the composer" up to 1.0.23 (#122). */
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

/*
 * slot: the open chat's message (for the own actions). Order: the oldest
 * acknowledged run (its reply is what runs; OWN_NOTHING while its abort is
 * already requested), else the message the running SEND writes, else the
 * oldest uncertain message. Without any, the running non-send command.
 */
oc_chat_abort_action oc_chat_send_abort_plan(const oc_chat_send *send,
    const oc_chat_abort_input *input, unsigned int *slot);

/*
 * Whether the chat has a message on the Gateway's side (SENDING, WAITING,
 * UNCERTAIN): what Abbrechen can stop or release, and what counts as the
 * chat's own run. A QUEUED or HELD message is not running (#122).
 */
int oc_chat_send_own_running(const oc_chat_send *send, const char *open_key);

/*
 * An own run of the chat ended: whether its history refresh may come now.
 * Not while another own message of that chat is SENDING or WAITING (#122):
 * the refresh replaces the local entries, and a follow-up the Gateway has
 * not run yet would vanish from the transcript until the next refresh. The
 * last of them to end refreshes. An UNCERTAIN one does not wait (it may
 * never end).
 */
int oc_chat_send_refresh_now(const oc_chat_send *send, const char *session_key);

/*
 * Edit > "Unsent message to input" (#122): the open chat's oldest HELD
 * message (never written, restored, or restored as maybe written). 1 and
 * its slot, else 0. Taking it follows the rules below.
 */
int oc_chat_send_unsent_pick(const oc_chat_send *send, const char *open_key, unsigned int *slot);

/*
 * An unsent message goes back into the composer only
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

/* OC_CHAT_ABORT_RELEASE: release the chat's uncertain message; its run is
 * remembered for chat.abort, which also frees its worker place. 1 when
 * released; 0 (the message stays uncertain) when there is none, or when
 * the forget could not be remembered (#71: never released silently). */
int oc_chat_send_release(oc_chat_send *send, const char *session_key);

/* The next ABORT to post: the oldest released run first, else the first
 * requested reply abort (marked as posted). 1 with the target. */
typedef struct oc_chat_abort_request {
    char session_key[OC_CHAT_SESSION_CAPACITY];
    char run_id[OC_CHAT_ID_CAPACITY];
    int forget;
    /* The message (-1 for a released run). */
    int slot;
} oc_chat_abort_request;

int oc_chat_send_next_abort(oc_chat_send *send, oc_chat_abort_request *request);

/* The ABORT command could not be started: a reply abort is requested
 * again, a released run is first in line again (#71; up to 1.0.23 it was
 * lost, and its worker place stayed taken until a restart). */
void oc_chat_send_abort_not_started(oc_chat_send *send, const oc_chat_abort_request *request);

/* The ABORT command ended; delivered = completed. An undelivered abort of
 * a still running reply may be requested again. */
void oc_chat_send_abort_finished(oc_chat_send *send, int delivered);

/* --- Unsent messages across a restart (#122; src/oc_chat_unsent.c) ---- */

/*
 * Unsent messages across a restart (#122, after 1.0.23).
 *
 * Up to 1.0.23 closing AmiCrab kept only the composer's text; a message
 * already in the outbox ("You (waiting)") and its attachments were lost.
 * Now every message that the Gateway has not confirmed is saved at exit
 * with its attachments, one file each, and restored at the next start in
 * the same profile and chat:
 *
 *   QUEUED, HELD            never written: restored HELD and `restored`;
 *                           the chat's Senden sends it, an automatic retry
 *                           never does.
 *   SENDING, UNCERTAIN      written, but no receipt (reason NO_ACK): it
 *                           may have arrived. Restored HELD, `restored`
 *                           and `maybe_written`: never sent again by
 *                           AmiCrab; the user may take it into the input.
 *   WAITING, UNCERTAIN      acknowledged: it arrived, nothing is saved.
 *   (LINK, NO_REPLY)
 *
 * Profiles never see each other's messages: every record carries the
 * profile scope (oc_app_last_chat_scope: slot, address, Gateway id and
 * certificate) and is restored only into the same scope; another
 * profile's record stays untouched. A record that cannot be restored now
 * (the outbox or the picture table is full) also stays on disk for the
 * next start, so nothing is dropped silently.
 *
 * The files are named <base><n> for n < OC_CHAT_UNSENT_FILES (no drawer
 * scan is needed) and written through <base><n>.tmp and a rename to a
 * name that does not exist, so a record is either complete or absent; a
 * SHA-256 over the record rejects anything else.
 *
 * Two AmiCrab processes may run at once. A record is used by at most one
 * of them: before reading, writing or removing record n a process claims
 * it (oc_chat_unsent_io.claim; on AmigaOS an exclusive lock on the side
 * file <base><n>.own) and keeps the claim while the message is its own. A
 * record claimed by another process is left alone (report->in_use), so a
 * message is never restored, and thus never sent, by two processes; the
 * second AmiCrab is not locked out otherwise. Without claim callbacks
 * every claim succeeds (one process).
 *
 * The saved order (FIFO) is unique per profile: a save picks the orders
 * of new messages, and writes their records, only while it holds the
 * store's order lock (claim of <base>order.own), so two AmiCrab saving at
 * once never give two messages one order. While another holds it, the
 * new messages count as failed (the window stays open, Quit retries);
 * records already claimed are still rewritten (they keep their order).
 * Two records with one order are treated as the same message (a crash
 * twin) only when both checksums hold and both carry the same chat, text
 * and attachments; then the one that may have been written stays. A
 * damaged record is never removed and never removes an intact one; when
 * it says "may have been written" the intact message is restored as
 * such. Two different messages with one order (left by a build without
 * the order lock) are both restored.
 *
 * Limits: T: is RAM: the records cost RAM until restored, sent, taken or
 * the machine restarts; up to OC_CHAT_UNSENT_FILES records of at most
 * OC_CHAT_ATTACH_PER_MESSAGE attachments each (the attachment size
 * limits of oc_chat_attach.h). A full T: or no memory fails the save
 * (report->failed: nothing is lost, the window stays open). Restore
 * allocates a record's attachment bytes only to hand them to the picture
 * table; checking a twin streams them through a 128-byte buffer and
 * allocates nothing. Damaged records stay on T: until a restart.
 *
 * Before a restored message is written to the Gateway its record is
 * rewritten as maybe written, or removed (oc_chat_unsent_before_write);
 * when neither is possible it must not be written, so an old record never
 * offers a message that was sent as unsent again. The base used by the
 * window lies on T: like the composer draft: it bridges closing and the
 * updater's restart, not a reboot, and never makes private text durable
 * (src/openclaw_app.c). The records hold the message text and the
 * attachment bytes and nothing else: no token, no credential. Nothing
 * here logs a text.
 *
 * Platform-free (C stdio: fopen, remove, rename) and host-tested
 * (tests/test_chat_unsent.c). Declared here rather than in a header of
 * its own: openclaw_app.c is at the amake V1.0 limit of file names per
 * rule (scripts/gen-amake.mjs, MAX_NAMES).
 */

/* Files of all profiles together (8 messages per profile at a time). */
#define OC_CHAT_UNSENT_FILES 24U
#define OC_CHAT_UNSENT_BASE_CAPACITY 96U
#define OC_CHAT_UNSENT_PATH_CAPACITY (OC_CHAT_UNSENT_BASE_CAPACITY + 12U)
/* oc_app_last_chat_scope's OC_APP_LAST_CHAT_SCOPE_CAPACITY. */
#define OC_CHAT_UNSENT_SCOPE_CAPACITY 640U

/* The bytes of restored attachments: AllocVec/FreeVec on AmigaOS, so the
 * picture table's release gives them back the usual way. */
typedef unsigned char *(*oc_chat_unsent_alloc)(void *user, size_t length);
typedef void (*oc_chat_unsent_free)(void *user, unsigned char *data, size_t length);

/* Claims path (a record's side file) for this process: 1 and a handle, or
 * 0 when another process holds it or it cannot be claimed now. */
typedef int (*oc_chat_unsent_claim)(void *user, const char *path, unsigned long *handle);
/* Gives a claim back (the side file may go). */
typedef void (*oc_chat_unsent_unclaim)(void *user, const char *path, unsigned long handle);

typedef struct oc_chat_unsent_io {
    oc_chat_unsent_alloc alloc;
    oc_chat_unsent_free release;
    /* Both NULL: one process, every claim succeeds. */
    oc_chat_unsent_claim claim;
    oc_chat_unsent_unclaim unclaim;
    void *user;
} oc_chat_unsent_io;

typedef struct oc_chat_unsent_store {
    char base[OC_CHAT_UNSENT_BASE_CAPACITY];
    /* The outbox order of the message file n holds; 0 = not one of this
     * run's messages (free, another profile's, or not restored). */
    unsigned long claim[OC_CHAT_UNSENT_FILES];
    /* What file n says: the message may have been written. */
    int claim_written[OC_CHAT_UNSENT_FILES];
    /* The FIFO order file n holds: a restored message keeps the order it
     * was saved with; a new one is saved after every record of its
     * profile already on disk, so the order holds across restarts. */
    unsigned long claim_saved[OC_CHAT_UNSENT_FILES];
    /* This process holds the claim of record n (and its handle). */
    int locked[OC_CHAT_UNSENT_FILES];
    unsigned long lock_handle[OC_CHAT_UNSENT_FILES];
    /* The order lock (<base>order.own) during a save. */
    int order_locked;
    unsigned long order_handle;
    oc_chat_unsent_io io;
} oc_chat_unsent_store;

typedef struct oc_chat_unsent_report {
    /* restore */
    unsigned int restored;
    unsigned int restored_unconfirmed;
    /* This profile's records that stay on disk for later (no room). */
    unsigned int kept;
    /* Damaged or foreign files (left alone, never read again as text). */
    unsigned int unreadable;
    /* Records another AmiCrab holds (left alone). */
    unsigned int in_use;
    /* save / park */
    unsigned int saved;
    unsigned int failed;
} oc_chat_unsent_report;

/* base: e.g. "T:AmiCrabUnsent." (files "T:AmiCrabUnsent.0" ...); 0 when
 * it does not fit. io (may be NULL: no allocation, one process) is kept. */
int oc_chat_unsent_init(oc_chat_unsent_store *store, const char *base);
void oc_chat_unsent_set_io(oc_chat_unsent_store *store, const oc_chat_unsent_io *io);

/* The path of record n (n < OC_CHAT_UNSENT_FILES). */
void oc_chat_unsent_path(const oc_chat_unsent_store *store, unsigned int n, char *output);
/* Its side file (claim) and its temporary file. */
void oc_chat_unsent_own_path(const oc_chat_unsent_store *store, unsigned int n, char *output);
void oc_chat_unsent_temp_path(const oc_chat_unsent_store *store, unsigned int n, char *output);

/* Whether the message must survive a restart, and whether it may already
 * have been written (see the table above). */
int oc_chat_unsent_persistable(const oc_chat_outbox_entry *entry, int *maybe_written);

/* --- One record -------------------------------------------------------- */

typedef struct oc_chat_unsent_record {
    char scope[OC_CHAT_UNSENT_SCOPE_CAPACITY];
    char session_key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    char text[OC_CHAT_OUTBOX_TEXT_CAPACITY];
    unsigned long order;
    int maybe_written;
    unsigned int count;
    oc_chat_attach_restored items[OC_CHAT_ATTACH_PER_MESSAGE];
} oc_chat_unsent_record;

/* Writes the record (items[i].data of items[i].length bytes); 1 when every
 * byte was written. */
int oc_chat_unsent_write(FILE *file, const oc_chat_unsent_record *record);

typedef enum oc_chat_unsent_read_result {
    OC_CHAT_UNSENT_READ_OK = 0,
    /* A valid record of another profile: nothing allocated. */
    OC_CHAT_UNSENT_READ_OTHER = 1,
    /* Not a complete, intact record: nothing kept allocated. */
    OC_CHAT_UNSENT_READ_BAD = 2,
    /* The bytes of an attachment could not be allocated. */
    OC_CHAT_UNSENT_READ_NO_MEMORY = 3
} oc_chat_unsent_read_result;

/*
 * Reads a record. expected_scope NULL accepts any; with_items 0 reads the
 * header only (scope, chat, order, written, count; no allocation, no
 * checksum). On OK with items the caller owns items[0..count).data
 * (io->release, or hand them to oc_chat_attach_restore).
 */
oc_chat_unsent_read_result oc_chat_unsent_read(FILE *file, const char *expected_scope,
    int with_items, const oc_chat_unsent_io *io, oc_chat_unsent_record *record);

/* --- The store -------------------------------------------------------- */

/*
 * Start (and after a profile switch): this scope's records become HELD
 * outbox messages in their saved order, with their attachments as their
 * own group, and the files are claimed for them. Records that do not fit
 * stay on disk unclaimed (report->kept); other profiles' are not touched.
 * record is scratch storage (large: keep it off a small stack).
 */
void oc_chat_unsent_restore(oc_chat_unsent_store *store, const char *scope,
    oc_chat_outbox *box, oc_chat_attach *table, const oc_chat_unsent_io *io,
    unsigned long now, oc_chat_unsent_record *record, oc_chat_unsent_report *report);

/*
 * Exit: every persistable message of the outbox is written to a new file
 * (with the attachments its group still has) and its earlier file, if
 * any, is removed afterwards. report->failed counts messages that could
 * not be written (an earlier file of one stays).
 */
void oc_chat_unsent_save(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, oc_chat_unsent_record *record,
    oc_chat_unsent_report *report);

/*
 * After every outbox change: a claimed file whose message left (sent,
 * acknowledged, released, taken into the input) is removed, and one whose
 * message may now have been written is rewritten to say so (a crash then
 * never offers it as unwritten). Returns how many files changed.
 */
unsigned int oc_chat_unsent_sync(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, oc_chat_unsent_record *record);

/*
 * Profile switch: only when every message is parkable
 * (oc_chat_outbox_parkable), all of them are saved under the old scope
 * and leave the outbox (their pictures go with the next attach sync); the
 * files stay for that profile. 1 when the outbox is empty afterwards;
 * 0 (nothing left the outbox) when one could not be written.
 */
int oc_chat_unsent_park(oc_chat_unsent_store *store, const char *scope, oc_chat_outbox *box,
    const oc_chat_attach *table, oc_chat_unsent_record *record, oc_chat_unsent_report *report);

/* How many of this run's messages have a file. */
unsigned int oc_chat_unsent_claimed(const oc_chat_unsent_store *store);

/*
 * The message at slot is about to be written to the Gateway: a record of
 * it saying "unwritten" is rewritten as maybe written, else removed. 1
 * when no record can offer it as unsent any more (also: it has none);
 * 0 when the record could be neither rewritten nor removed: then the
 * message must not be written now.
 */
int oc_chat_unsent_before_write(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, unsigned int slot,
    oc_chat_unsent_record *record);

/* How many messages a save would have to keep (oc_chat_unsent_persistable). */
unsigned int oc_chat_unsent_pending(const oc_chat_outbox *box);

/* Exit: every claim of this process is given back; the records stay. */
void oc_chat_unsent_release_claims(oc_chat_unsent_store *store);

#endif
