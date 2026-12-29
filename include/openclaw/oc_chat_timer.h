#ifndef OPENCLAW_OC_CHAT_TIMER_H
#define OPENCLAW_OC_CHAT_TIMER_H

/*
 * The chat window's one timer, platform-free rules. A single timer.device
 * request serves every timed duty of the window: the live reply's next
 * draw (oc_live_reply.h), the outbox's reply-timeout poll, the automatic
 * reconnect after a start without a connection, the Einstellungen
 * connection test's time limit, and the sidebar activity/title checks.
 * The request fires at the earliest time any duty wished (1.0.20, #28): a
 * wish that ends sooner than the pending request replaces it, a later one
 * leaves it. Every duty runs again at each wakeup and wishes again what it
 * still needs, so firing early only costs one look, and no wish is lost.
 *
 * oc_chat_timer_amiga owns the request; the window decides what to arm.
 * Times are DOS ticks (1/50 s). tests/test_chat_live.c pins the rules.
 */

#define OC_CHAT_TIMER_TICKS_PER_SECOND 50UL
/* Reply-timeout checks while messages are in the outbox. */
#define OC_CHAT_TIMER_OUTBOX_POLL_TICKS (5UL * 50UL)
/* "Verbindung testen" gives up after this long (TLS on a 68030 alone can
 * take half a minute), polled every few seconds; the same poll waits for
 * the next reconnect attempt. */
#define OC_CHAT_TIMER_TEST_LIMIT_TICKS (150UL * 50UL)
#define OC_CHAT_TIMER_POLL_TICKS (5UL * 50UL)
/* The window keeps trying to load a conversation it never reached: after
 * 10 s, then doubling up to a minute. */
#define OC_CHAT_TIMER_RECONNECT_FIRST_TICKS (10UL * 50UL)
#define OC_CHAT_TIMER_RECONNECT_MAX_TICKS (60UL * 50UL)

/* A request pending until tick due: a wish at now for ticks must replace
 * it (1) because it ends sooner, or not (0). The clock may wrap. */
int oc_chat_timer_sooner(unsigned long due, unsigned long now, unsigned long ticks);
/* Ticks left from now until tick at; 0 when at is 0 (none) or has come. */
unsigned long oc_chat_timer_left(unsigned long at, unsigned long now);

/* timer.device TR_ADDREQUEST time of a delay in ticks. */
void oc_chat_timer_split(unsigned long ticks, unsigned long *seconds, unsigned long *micros);

/* Delay before the next automatic attempt, given how many attempts had
 * already failed in a row before this failure: 10, 20, 40, then 60 s. */
unsigned long oc_chat_reconnect_delay(unsigned int failures);

typedef enum oc_chat_timer_step {
    /* Nothing scheduled. */
    OC_CHAT_TIMER_IDLE = 0,
    /* Not yet (or not possible now): poll again. */
    OC_CHAT_TIMER_WAIT = 1,
    /* Due: act now (reconnect: start the job; test: give up). */
    OC_CHAT_TIMER_ACT = 2
} oc_chat_timer_step;

/*
 * The automatic reconnect at tick at (0 = none): due once now reached it,
 * but only while the window could start a job (not blocked: no command or
 * closing worker, an identity exists); otherwise it waits.
 */
oc_chat_timer_step oc_chat_reconnect_tick(unsigned long at, unsigned long now, int blocked);

/* The connection test's deadline (0 = none) while its worker runs. */
oc_chat_timer_step oc_chat_test_tick(unsigned long deadline, unsigned long now, int running);

/* --- The automatic reconnect ---------------------------------------------- */

/*
 * The window keeps trying to load a conversation it never reached (a
 * command that ended with OC_CE_ACTION_RECONNECT): the next attempt's
 * time, the failures in a row, and whether the running command is that
 * automatic attempt (it does not repeat the error in the transcript).
 * A completed command ends the backoff. While an attempt is scheduled the
 * idle session does not start by itself. Times are the caller's ticks;
 * nothing here reads a clock. The fields are private to
 * src/oc_chat_timer.c.
 */
typedef struct oc_chat_retry {
    unsigned long at;
    unsigned int failures;
    int attempt;
} oc_chat_retry;

void oc_chat_retry_init(oc_chat_retry *retry);
/* An attempt is scheduled (no idle session start meanwhile). */
int oc_chat_retry_pending(const oc_chat_retry *retry);
/* The scheduled attempt's time has come: only now does the window ask
 * whether it is blocked (asking may end a lost worker locally). */
int oc_chat_retry_due(const oc_chat_retry *retry, unsigned long now);
/*
 * The timer fired (oc_chat_reconnect_tick): ACT makes the scheduled
 * attempt the running one (nothing scheduled any more); the window then
 * posts the NAVIGATE command. WAIT: poll again; IDLE: nothing scheduled.
 */
oc_chat_timer_step oc_chat_retry_tick(oc_chat_retry *retry, unsigned long now, int blocked);
/* The window could not post the attempt: try again in 10 s, polled. */
void oc_chat_retry_not_started(oc_chat_retry *retry, unsigned long now);
/* The running command is the automatic attempt. */
int oc_chat_retry_attempt(const oc_chat_retry *retry);
/* The command that was (or was not) the attempt ended. */
void oc_chat_retry_attempt_done(oc_chat_retry *retry);
/* A command could not reach the Gateway: the next attempt is due after
 * oc_chat_reconnect_delay(failures so far); returns that delay. */
unsigned long oc_chat_retry_failed(oc_chat_retry *retry, unsigned long now);
/* A command completed: no attempt scheduled, the backoff starts over. */
void oc_chat_retry_reset(oc_chat_retry *retry);

/* --- The connection test's time limit ------------------------------------ */

/*
 * "Verbindung testen" runs a one-shot worker; the window gives up after
 * OC_CHAT_TIMER_TEST_LIMIT_TICKS by cancelling it, and the result then
 * says so (oc_ce_test_text). Fields private to src/oc_chat_timer.c.
 */
typedef struct oc_chat_test_limit {
    unsigned long deadline;
    int timed_out;
} oc_chat_test_limit;

void oc_chat_test_limit_init(oc_chat_test_limit *limit);
/* The test worker started at now. */
void oc_chat_test_limit_start(oc_chat_test_limit *limit, unsigned long now);
/* A deadline is set (the window then asks whether the test still runs). */
int oc_chat_test_limit_armed(const oc_chat_test_limit *limit);
/* The timer fired (oc_chat_test_tick): ACT marks the test timed out and
 * drops the deadline; the window cancels the worker. */
oc_chat_timer_step oc_chat_test_limit_tick(oc_chat_test_limit *limit, unsigned long now,
    int running);
/* The test's terminal event: whether the limit ended it; the limit is
 * cleared for the next test. */
int oc_chat_test_limit_end(oc_chat_test_limit *limit);

#endif
