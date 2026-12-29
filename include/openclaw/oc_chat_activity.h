#ifndef OPENCLAW_OC_CHAT_ACTIVITY_H
#define OPENCLAW_OC_CHAT_ACTIVITY_H

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_outbox.h"

/*
 * Portable policy of the sidebar activity symbol (unreleased): a small glyph
 * before a chat's name (after its indentation) while a run of that chat is confirmed to
 * execute, whichever chat is open and whichever client started the run.
 * Bold stays reserved for unread replies (oc_chat_unread.h); Abbrechen is
 * not involved.
 *
 * Evidence, keyed on the canonical session key (compared like the sidebar,
 * "main" = "agent:main:main"), never on a tree row:
 *
 * - Own runs come from the outbox: only WAITING (the Gateway acknowledged
 *   the chat.send and the run is not in doubt) counts. QUEUED, SENDING,
 *   UNCERTAIN (no ACK, lost connection, silent too long, unconfirmed
 *   abort), and HELD never show the symbol.
 * - Runs of other clients (Mac app, Control UI, channels, heartbeats) come
 *   from the worker's run signals (oc_chat_decode_run_signal): ACTIVE adds
 *   or refreshes session key + run id, END removes exactly that run.
 *   Several runs of one chat are tracked separately; the symbol stays until
 *   the last one ended.
 * - A fresh sessions.list row with OC_CHAT_SESSION_RUNNING (live owner,
 *   status running) shows a run whose events started before this
 *   connection, and confirms (refreshes) every fact of that chat. A row
 *   with OC_CHAT_SESSION_IDLE clears what was observed before the list
 *   request was sent (report numbers, see below). A queued or ambiguous
 *   row (neither flag) changes nothing.
 * - Linked children: a roster row with OC_CHAT_SESSION_CHILDREN_ACTIVE
 *   (hasActiveSubagentRun, live Gateway aggregate) adds or refreshes a
 *   separate children fact of that chat, so a parent that yielded or
 *   finished its own turn keeps the symbol while one or more of its
 *   helpers work. The chat's own END, own ACTIVE, and an IDLE row never
 *   touch it; only a fresh roster row without the flag (observed after the
 *   fact) removes it. Every END (also a subagent's, which is never stored)
 *   asks for a roster check soon while a children fact exists, so the
 *   symbol clears promptly after the last helper finished; otherwise the
 *   regular 45 s check confirms or ends it. The first ACTIVE of a new
 *   subagent run asks for one check while no children fact is known, so a
 *   parent that yields right after spawning still gets its symbol. Queued
 *   or ambiguous own state is unaffected; the Gateway's aggregate itself
 *   also counts a helper that is queued or paused for continuation.
 *
 * Silence is not an end. A run may go quiet for minutes (a long tool call
 * sends one item at its start and one at its end). Once a fact has had no
 * evidence for OC_CHAT_ACTIVITY_CHECK_S, oc_chat_activity_check_due asks the
 * window to read the roster again (a quiet sessions.list, at most every
 * OC_CHAT_ACTIVITY_CHECK_S), which confirms or ends it.
 *
 * What removes evidence, so nothing sticks:
 * - END of the run; an END that arrived after a roster request also clears
 *   that roster's run-less fact for the chat.
 * - A roster row that says the chat is idle.
 * - Last resort, OC_CHAT_ACTIVITY_STALE_S without any event and without
 *   any confirming roster (checks keep failing, or the chat is beyond the
 *   roster's first page).
 * - A lost or ended connection: every foreign fact is unknown and dropped
 *   (not shown as running); the window checks the roster again once the
 *   link is back, which restores the runs that are still active. Own runs
 *   became UNCERTAIN in the outbox anyway.
 * - Another Gateway: reset.
 * A late ACTIVE of a run whose END was already seen is ignored (bounded
 * ring of recent ends), so reordered frames cannot resurrect it.
 *
 * 1.0.22 #116: the Gateway's hasActiveRun is an aggregate of every runtime
 * owner of the chat (its turns, background continuations, other owners);
 * sessions.list does not say which runs it counts. A concrete run that
 * replaced a run-less roster fact, or was confirmed by a RUNNING row,
 * carries that aggregate (aggregate=1): when it ends, another owner of the
 * same chat may still work. Its END therefore leaves a run-less fact for
 * that chat (counted as held) and asks for a roster check at once; the
 * check's IDLE row ends it, a RUNNING row keeps it. Only that chat's own
 * row decides, so no other chat or process lights it. Work the Gateway
 * does not attribute to a chat (sessionless/internal runs, sessions it
 * created independently, rows beyond the first page) cannot be shown.
 * oc_chat_activity_state tells a chat whose activity rests only on the
 * Gateway's aggregate, with no run identity known (UNIDENTIFIED), from one
 * with a known run, an own WAITING run, or working children (KNOWN).
 *
 * Report numbers: the worker numbers every signal it reports and every
 * end of an own run (1, 2, ...) and records the count when it sends a
 * sessions.list request; facts observed up to that count are older than
 * the roster snapshot, ends numbered above it are newer.
 *
 * Bounds: OC_CHAT_ACTIVITY_RUNS facts (the oldest gives way and is
 * counted), OC_CHAT_ACTIVITY_ENDED recent ends. Subagent run keys are never
 * sidebar rows and are not stored. Nothing allocates. Times are whole
 * seconds of the caller's clock.
 */

#define OC_CHAT_ACTIVITY_RUNS 16U
#define OC_CHAT_ACTIVITY_ENDED 16U
#define OC_CHAT_ACTIVITY_CHECK_S 45UL
#define OC_CHAT_ACTIVITY_STALE_S 900UL

typedef struct oc_chat_activity_run {
    int used;
    /* 1: a roster children fact (CHILDREN_ACTIVE), never a run of the chat. */
    int children;
    /* #116: the Gateway's aggregate for the chat backed this run too. */
    int aggregate;
    char key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    /* "" for a roster fact without a known run id. */
    char run[OC_CHAT_OUTBOX_RUN_CAPACITY];
    /* Last evidence: clock seconds and report number. */
    unsigned long seen;
    unsigned long report;
} oc_chat_activity_run;

typedef struct oc_chat_activity_end {
    int used;
    char key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    char run[OC_CHAT_OUTBOX_RUN_CAPACITY];
    unsigned long report;
} oc_chat_activity_end;

typedef struct oc_chat_activity {
    oc_chat_activity_run runs[OC_CHAT_ACTIVITY_RUNS];
    oc_chat_activity_end ended[OC_CHAT_ACTIVITY_ENDED];
    unsigned int ended_next;
    /* Clock seconds of the last roster check request (0 = none yet). */
    unsigned long checked;
    int check_pending;
    /* Proof counters. */
    unsigned long checks;
    unsigned long started;
    unsigned long finished;
    unsigned long expired;
    unsigned long dropped;
    unsigned long evicted;
    unsigned long ignored;
    /* #116: ends that left a run-less fact for the aggregate's check. */
    unsigned long held;
} oc_chat_activity;

void oc_chat_activity_init(oc_chat_activity *activity);

/* Another Gateway: everything is forgotten. */
void oc_chat_activity_reset(oc_chat_activity *activity);

/*
 * A foreign run signal (ACTIVE or END) with its report number. Returns 1
 * when the set of facts changed (rows may need a redraw).
 */
int oc_chat_activity_signal(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    oc_chat_run_signal_kind kind,
    unsigned long report,
    unsigned long now);

/* An own run ended (STAGE_RUN FINAL/ABORTED/ERROR): remembered, so a late
 * frame of it can never show it as a foreign run. */
void oc_chat_activity_own_end(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    unsigned long report);

/*
 * A freshly read sessions.list page of the active roster; stamp is the
 * report count when its request was sent. Returns 1 when facts changed.
 */
int oc_chat_activity_roster(
    oc_chat_activity *activity,
    const oc_chat_session_entry *entries,
    unsigned int count,
    unsigned long stamp,
    unsigned long now);

/*
 * 1 when a fact has been silent for OC_CHAT_ACTIVITY_CHECK_S and no check
 * was requested within that time: the window should read the roster.
 */
int oc_chat_activity_check_due(const oc_chat_activity *activity, unsigned long now);

/* The window posted that check (counted; the next waits a full interval). */
void oc_chat_activity_check_started(oc_chat_activity *activity, unsigned long now);

/* Asks for a check as soon as possible (after a reconnect). */
void oc_chat_activity_check_soon(oc_chat_activity *activity);

/* 1 while a check was asked for with oc_chat_activity_check_soon. */
int oc_chat_activity_check_wanted(const oc_chat_activity *activity);

/* Drops facts without evidence for OC_CHAT_ACTIVITY_STALE_S; 1 on change. */
int oc_chat_activity_tick(oc_chat_activity *activity, unsigned long now);

/* The connection was lost or ended: every foreign fact is dropped. */
int oc_chat_activity_link_lost(oc_chat_activity *activity);

/* Facts held (0 when nothing needs the clock). */
unsigned int oc_chat_activity_count(const oc_chat_activity *activity);

/* A foreign or roster fact for key. */
int oc_chat_activity_foreign(const oc_chat_activity *activity, const char *key);

/* An acknowledged own run (WAITING) of key. */
int oc_chat_activity_own(const oc_chat_outbox *box, const char *key);

/* #116: what the symbol of key rests on. */
typedef enum oc_chat_activity_shown {
    OC_CHAT_ACTIVITY_NONE = 0,
    /* An own WAITING run, a run with a known id, or working children. */
    OC_CHAT_ACTIVITY_KNOWN = 1,
    /* Only the Gateway's aggregate (hasActiveRun) without a run identity,
     * or an end whose aggregate check is pending. */
    OC_CHAT_ACTIVITY_UNIDENTIFIED = 2
} oc_chat_activity_shown;

oc_chat_activity_shown oc_chat_activity_state(
    const oc_chat_activity *activity,
    const oc_chat_outbox *box,
    const char *key);

/* The symbol: own WAITING run or a foreign fact. box may be NULL. */
int oc_chat_activity_running(
    const oc_chat_activity *activity,
    const oc_chat_outbox *box,
    const char *key);

/* --- worker side --------------------------------------------------------- */

/*
 * Rate limit of the worker's reports: ACTIVE of a run is passed when it is
 * new or OC_CHAT_RUN_ACTIVITY_INTERVAL_S passed since its last report; END
 * always passes and forgets the run. A subagent run key (never stored by
 * the window, only a hint to re-read the roster) passes its first ACTIVE
 * and its END, never its ongoing activity. Reset on every new connection.
 */
typedef struct oc_chat_activity_gate_entry {
    int used;
    char key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    char run[OC_CHAT_OUTBOX_RUN_CAPACITY];
    unsigned long reported;
} oc_chat_activity_gate_entry;

typedef struct oc_chat_activity_gate {
    oc_chat_activity_gate_entry entries[OC_CHAT_ACTIVITY_RUNS];
} oc_chat_activity_gate;

void oc_chat_activity_gate_reset(oc_chat_activity_gate *gate);

int oc_chat_activity_gate_pass(
    oc_chat_activity_gate *gate,
    const char *key,
    const char *run,
    oc_chat_run_signal_kind kind,
    unsigned long now);

#endif
