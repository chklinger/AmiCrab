#ifndef OPENCLAW_OC_CHAT_TITLE_H
#define OPENCLAW_OC_CHAT_TITLE_H

#include "openclaw/oc_chat.h"
#include "openclaw/oc_session_tree.h"

/*
 * Automatic chat titles, as the macOS app and Control UI get them.
 *
 * The Gateway names a chat itself: after the first chat.send of an
 * unnamed chat whose key is a native or dashboard chat key
 * ("agent:<id>:ios-...", "agent:<id>:node-...", "agent:<id>:dashboard:...";
 * Gateway dashboard-session-title.ts autoTitleSessionKind) it asks its
 * utility model once for a short topic title and saves it as the row's
 * displayName (for native keys a fallback name if the model gives none).
 * An explicit name (label, also displayName/subject) is never replaced,
 * and a named chat never asks the model again. The client makes no model
 * call of its own.
 *
 * The macOS app learns the new name from sessions.changed (reason
 * "chat.title"), which the Gateway sends only to sessions.subscribe
 * connections. The Amiga does not subscribe to every session's changes
 * (RAM and traffic); instead this watch reads the roster's first page a
 * few times as quiet idle work, the same sessions.list the sidebar
 * activity check uses, until the row carries a saved name:
 *
 * - oc_chat_title_sent: an own chat.send of key was acknowledged while its
 *   roster row had no saved name. Only title keys are watched. The first
 *   check is due after OC_CHAT_TITLE_FIRST_S unless the run ends sooner.
 * - oc_chat_title_run_end: the acknowledged run ended; the Gateway's title
 *   normally runs alongside the reply, so the check is due after
 *   OC_CHAT_TITLE_AFTER_END_S.
 * - oc_chat_title_due / oc_chat_title_check_started: the window posts the
 *   quiet roster read; each check counts, and the next one waits longer
 *   (oc_chat_title_retry_s). After OC_CHAT_TITLE_CHECKS checks without a
 *   name, or OC_CHAT_TITLE_LIMIT_S after the send in any case (no link),
 *   the watch is given up by oc_chat_title_tick (a Gateway without the
 *   feature, a model that never answers): nothing loops.
 * - oc_chat_title_apply: a roster's first page. A watched row with a saved
 *   name (label or displayName, OC_CHAT_SESSION_NAMED) ends its watch: the
 *   Gateway never replaces a saved name, so it is final. Its title is
 *   copied into the window's roster so the sidebar shows it. Rows without
 *   a saved name keep the window's roster untouched (no reorder, no new or
 *   removed rows), so a quiet check never moves the list under the user.
 * - oc_chat_title_forget: the user renamed the chat; the explicit name
 *   stands and nothing more is read for it.
 *
 * Bounds: OC_CHAT_TITLE_WATCHES chats at once; a further one replaces the
 * watch with the fewest checks left. Times are seconds of any monotonic
 * clock.
 */

#define OC_CHAT_TITLE_WATCHES 4U
#define OC_CHAT_TITLE_CHECKS 5U
#define OC_CHAT_TITLE_FIRST_S 20UL
#define OC_CHAT_TITLE_AFTER_END_S 2UL
/* A watch never outlives this (no link for minutes, checks that fail). */
#define OC_CHAT_TITLE_LIMIT_S 300UL

typedef struct oc_chat_title_watch {
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned long due;
    unsigned long since;
    unsigned int checks;
    /* The acknowledged run ended (only the first end moves the check). */
    int ended;
} oc_chat_title_watch;

typedef struct oc_chat_title {
    oc_chat_title_watch watches[OC_CHAT_TITLE_WATCHES];
    unsigned int count;
    /* Counters for proof markers. */
    unsigned long armed;
    unsigned long checked;
    unsigned long named;
    unsigned long given_up;
} oc_chat_title;

void oc_chat_title_init(oc_chat_title *title);

/* Drops every watch (another Gateway); counters stay. */
void oc_chat_title_reset(oc_chat_title *title);

/*
 * 1 when the Gateway names key automatically after its first message:
 * "ios-", "node-" or "dashboard:" right after "agent:<id>:" (or at the
 * start of a bare key), ASCII case-insensitive.
 */
int oc_chat_title_key(const char *key);

/*
 * An own message to key was acknowledged. row is key's roster row, NULL
 * when it is not listed. Returns 1 when a watch was started (or already
 * ran); 0 for a named row or a key the Gateway does not name.
 */
int oc_chat_title_sent(oc_chat_title *title, const char *key,
    const oc_chat_session_entry *row, unsigned long now);

void oc_chat_title_run_end(oc_chat_title *title, const char *key, unsigned long now);

/* Seconds between check n (1-based) and the next one. */
unsigned long oc_chat_title_retry_s(unsigned int checks);

/* Gives up watches whose last check passed without a name, and any older
 * than OC_CHAT_TITLE_LIMIT_S; 1 on change. */
int oc_chat_title_tick(oc_chat_title *title, unsigned long now);

/* 1 when a check is due now. */
int oc_chat_title_due(const oc_chat_title *title, unsigned long now);

/* The window posted the roster read: due watches count one check. */
void oc_chat_title_check_started(oc_chat_title *title, unsigned long now);

/*
 * A roster first page (page/count) arrived. Ends the watches of rows that
 * now carry a saved name and copies those rows' titles into roster (when
 * not NULL). Returns 1 when a title in roster changed.
 */
int oc_chat_title_apply(oc_chat_title *title, oc_session_roster *roster,
    const oc_chat_session_entry *page, unsigned int count);

/* The user named key explicitly; its watch ends. */
void oc_chat_title_forget(oc_chat_title *title, const char *key);

/* Watches held (0 when nothing needs the clock). */
unsigned int oc_chat_title_count(const oc_chat_title *title);

/* 1 while key is watched. */
int oc_chat_title_watching(const oc_chat_title *title, const char *key);

#endif
