#ifndef OPENCLAW_OC_TERM_LINK_H
#define OPENCLAW_OC_TERM_LINK_H

#include <stddef.h>

#include "openclaw/oc_term_proto.h"

/*
 * The terminal sessions of one authenticated Gateway connection (1.0.17):
 * which request opens, resizes, feeds and closes which window's PTY, and
 * what an answer or event means for which window. Plain C without I/O
 * (tests/test_term_link.c); the worker (oc_term_amiga.c) sends what
 * oc_term_link_next writes and feeds every frame to oc_term_link_handle.
 *
 * Every window is a slot with a generation: a window that closes and a
 * new one in the same slot never share a session. A slot asks for one
 * session per generation; once that session ended (exit, failure, lost
 * connection) the window shows it and gets no new one by itself.
 *
 * Input is sent once. Bytes are handed over only while the slot's
 * session is open; whatever was not sent when the connection breaks is
 * dropped by the caller (oc_term_link_lost), never sent again on a later
 * connection.
 *
 * A session whose window went away (closed, or a new generation in its
 * slot) is closed with terminal.close, also when its terminal.open is
 * still unanswered: the answer's session is closed then.
 *
 * Owner (1.0.18). Every window carries the agent of the chat it was
 * opened from (want.agent_id, "" when that chat names none); its
 * terminal.open names that agent, so windows of different agents run side
 * by side on the one connection. An opened PTY the Gateway reports for a
 * different agent is closed at once and the window is told so
 * (OC_TERM_EVENT_REFUSED, code OC_TERM_CODE_WRONG_AGENT): a terminal never
 * runs silently in another agent's workspace.
 *
 * Answers (B-W14). Every request carries the time it was sent
 * (oc_term_link_clock); oc_term_link_overdue says when one has waited
 * longer than the caller's limit, and the caller then drops the
 * connection (oc_term_link_lost), so unanswered requests never hold the
 * pending table for good. An error answer to terminal.input ends that
 * session (OC_TERM_EVENT_FAILED; it is closed on the Gateway): typed
 * bytes are lost, so the shell is never fed on silently. An error answer
 * to terminal.resize is counted (resizes_failed); the session keeps its
 * size. At most one resize per session is in flight. A close that finds
 * the close queue full is never dropped silently: oc_term_link_failed
 * reports it and the caller drops the connection.
 */

#define OC_TERM_SLOTS 4U
#define OC_TERM_PENDING 24U
/* Every unanswered terminal.open can leave at most one orphan to close. */
#define OC_TERM_CLOSE_QUEUE (OC_TERM_PENDING + OC_TERM_SLOTS)
/* Most input bytes in one terminal.input. */
#define OC_TERM_INPUT_CHUNK 1024U
/* event.code of an opened PTY that belongs to another agent. */
#define OC_TERM_CODE_WRONG_AGENT "AMICRAB_WRONG_AGENT"

/* What the window wants (copied under the lock before each step). */
typedef struct oc_term_want {
    int in_use;
    unsigned long generation;
    unsigned int cols;
    unsigned int rows;
    /* The owner agent for this generation's terminal.open ("" = none). */
    char agent_id[OC_TERM_AGENT_CAPACITY];
} oc_term_want;

typedef enum oc_term_session_state {
    OC_TERM_SESSION_NONE = 0,
    OC_TERM_SESSION_OPENING = 1,
    OC_TERM_SESSION_OPEN = 2,
    OC_TERM_SESSION_DONE = 3
} oc_term_session_state;

typedef enum oc_term_pending_kind {
    OC_TERM_PENDING_FREE = 0,
    OC_TERM_PENDING_OPEN = 1,
    OC_TERM_PENDING_INPUT = 2,
    OC_TERM_PENDING_RESIZE = 3,
    OC_TERM_PENDING_CLOSE = 4
} oc_term_pending_kind;

typedef struct oc_term_session {
    oc_term_session_state state;
    unsigned long generation;
    char session_id[OC_TERM_SESSION_ID_CAPACITY];
    unsigned int cols_sent;
    unsigned int rows_sent;
    unsigned int inputs_in_flight;
    /* 1 while a terminal.resize of this session is unanswered. */
    int resize_in_flight;
    /* The agent named in terminal.open ("" = the Gateway's choice). */
    char agent_id[OC_TERM_AGENT_CAPACITY];
} oc_term_session;

typedef struct oc_term_pending {
    oc_term_pending_kind kind;
    unsigned long number;
    unsigned int slot;
    unsigned long generation;
    /* oc_term_link_clock's time when it was sent. */
    unsigned long sent_at;
} oc_term_pending;

typedef struct oc_term_link {
    oc_term_session sessions[OC_TERM_SLOTS];
    oc_term_pending pending[OC_TERM_PENDING];
    char close_queue[OC_TERM_CLOSE_QUEUE][OC_TERM_SESSION_ID_CAPACITY];
    unsigned int close_count;
    unsigned long next_number;
    /* The caller's clock for sent_at (never going back). */
    unsigned long now;
    /* 1 once a close could not be queued: the connection must go. */
    int close_overflow;
    /* Counters for proofs. */
    unsigned long opens_sent;
    unsigned long inputs_sent;
    unsigned long input_bytes_sent;
    unsigned long resizes_sent;
    unsigned long closes_sent;
    unsigned long orphans_closed;
    unsigned long inputs_failed;
    unsigned long resizes_failed;
} oc_term_link;

typedef enum oc_term_event_kind {
    OC_TERM_EVENT_NONE = 0,
    /* The session of the slot runs (shell names the Gateway's shell). */
    OC_TERM_EVENT_OPENED = 1,
    /* Output for the slot: data/length point into the frame's message. */
    OC_TERM_EVENT_DATA = 2,
    /* The PTY ended: exit_code (when known) and reason. */
    OC_TERM_EVENT_EXITED = 3,
    /* terminal.open was refused: code/detail/message say why. */
    OC_TERM_EVENT_REFUSED = 4,
    /* The connection broke while the session ran or opened. */
    OC_TERM_EVENT_LOST = 5,
    /* The Gateway refused input for the running session: it ended and
     * is closed (code/message say why). */
    OC_TERM_EVENT_FAILED = 6
} oc_term_event_kind;

typedef struct oc_term_event {
    oc_term_event_kind kind;
    unsigned int slot;
    unsigned long generation;
    const unsigned char *data;
    size_t length;
    long exit_code;
    int has_exit_code;
    char reason[24];
    char shell[96];
    /* OPENED: the owner agent the Gateway reports (may be ""). REFUSED
     * with OC_TERM_CODE_WRONG_AGENT: the agent the PTY belonged to. */
    char agent_id[OC_TERM_AGENT_CAPACITY];
    char code[OC_TERM_CODE_CAPACITY];
    char detail[OC_TERM_CODE_CAPACITY];
    char message[OC_TERM_TEXT_CAPACITY];
} oc_term_event;

void oc_term_link_init(oc_term_link *link);

/*
 * The next request to send for the wanted state, written to output:
 * first closes of sessions nobody wants, then opens, then resizes, then
 * input. input_length[slot] bytes of input[slot] are offered for each
 * open slot; *input_taken[slot] reports how many went into the request
 * (the caller removes them from its queue). Returns the request length,
 * 0 when there is nothing to send (or no room in the pending table).
 */
size_t oc_term_link_next(oc_term_link *link, const oc_term_want want[OC_TERM_SLOTS],
    const unsigned char *const input[OC_TERM_SLOTS], const size_t input_length[OC_TERM_SLOTS],
    size_t input_taken[OC_TERM_SLOTS], char *output, size_t capacity);

/*
 * Applies a decoded frame. Returns 1 and fills *event when the frame
 * concerns a window (event->kind != NONE), 0 otherwise.
 */
int oc_term_link_handle(oc_term_link *link, const char *message, const oc_term_frame *frame,
    oc_term_event *event);

/*
 * The connection is gone: reports the next slot whose session was
 * opening or open (OC_TERM_EVENT_LOST), one per call, then 0. After the
 * last one every request is forgotten; the next connection starts clean.
 */
int oc_term_link_lost(oc_term_link *link, oc_term_event *event);

/* 1 while a slot's session is open (input may be offered). */
int oc_term_link_open(const oc_term_link *link, unsigned int slot, unsigned long generation);

/* 1 while any session is opening or open, or a close is outstanding. */
int oc_term_link_busy(const oc_term_link *link);

/*
 * Elapsed time from a raw clock that can be set (DateStamp): each reading
 * adds the step since the previous one, nothing for a step back, at most
 * max_step for a step forward; the raw value may wrap (modular steps). So
 * the result never goes back and a clock set forward adds at most
 * max_step, set back nothing: a timeout is never cut short by a clock
 * change, only lengthened by at most one step. While paused (the caller's
 * own wait, e.g. the terminal link not reading while a window catches up)
 * the steps up to the next reading are not added either.
 */
typedef struct oc_term_clock {
    int started;
    int paused;
    unsigned long last;
    unsigned long elapsed;
} oc_term_clock;

/* Starts at elapsed (the first reading adds nothing). */
void oc_term_clock_init(oc_term_clock *clock, unsigned long elapsed);
unsigned long oc_term_clock_read(oc_term_clock *clock, unsigned long raw, unsigned long max_step);
/* Readings after this add nothing until it is cleared again. */
void oc_term_clock_pause(oc_term_clock *clock, int paused);

/*
 * One check while waiting for the answer to a single request (#61), on an
 * oc_term_clock in seconds: `asked` is when the request went out, `quiet`
 * when the line last carried anything (message or control frame). With
 * answer_timeout_s nonzero the answer must come within it after `asked`,
 * however many other messages (events, ticks) arrive meanwhile; 0 waits
 * without that limit (the caller bounds the wait otherwise). A line quiet
 * for more than keepalive_s needs a PING, or, with one already out
 * (ping_out), is given up.
 */
typedef enum oc_term_wait_step {
    OC_TERM_WAIT_GO_ON = 0,
    OC_TERM_WAIT_PING = 1,
    OC_TERM_WAIT_GIVE_UP = 2
} oc_term_wait_step;

oc_term_wait_step oc_term_wait_check(unsigned long now, unsigned long asked, unsigned long quiet,
    unsigned long answer_timeout_s, unsigned long keepalive_s, int ping_out);

/* The caller's time (any unit, never going back: an oc_term_clock);
 * requests sent from now on carry it. */
void oc_term_link_clock(oc_term_link *link, unsigned long now);

/* 1 when a request has waited more than limit (oc_term_link_clock's
 * unit) for its answer. */
int oc_term_link_overdue(const oc_term_link *link, unsigned long now, unsigned long limit);

/* 1 when the link can no longer keep its sessions in order (a close
 * found no room): the caller drops the connection. */
int oc_term_link_failed(const oc_term_link *link);

/*
 * Why a terminal.open was refused (B-W16, 1.0.20). Decided on the error's
 * code first: AMICRAB_WRONG_AGENT is the link's own; AGENT_SELECTION_REQUIRED
 * (error or details code) is the Gateway's code for a missing owner. The
 * installed Gateway (2026.12.14, respondLaunchBlocked) sends no specific
 * code for these refusals, only UNAVAILABLE "terminal is disabled" and
 * INVALID_REQUEST "... has no explicit owner ..." (a failure hint may
 * follow after "; "), so its fixed protocol text is read as well, but only
 * together with the code it comes with. Anything else, also changed
 * wording, is OC_TERM_REFUSAL_OTHER: the window then shows the Gateway's
 * own text, never a wrong explanation.
 */
typedef enum oc_term_refusal {
    OC_TERM_REFUSAL_OTHER = 0,
    OC_TERM_REFUSAL_WRONG_AGENT = 1,
    OC_TERM_REFUSAL_DISABLED = 2,
    OC_TERM_REFUSAL_OWNER_REQUIRED = 3
} oc_term_refusal;

#define OC_TERM_CODE_AGENT_SELECTION "AGENT_SELECTION_REQUIRED"

oc_term_refusal oc_term_link_refusal(const char *code, const char *detail, const char *message);

#endif
