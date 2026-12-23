#ifndef OPENCLAW_OC_LIVE_REPLY_H
#define OPENCLAW_OC_LIVE_REPLY_H

#include <stddef.h>

/*
 * The streamed (live) reply of the open chat, platform-free. Every delta
 * the worker reports replaces the stored text; drawing is coalesced: a
 * reply is drawn at most every OC_LIVE_INTERVAL_TICKS, deltas in between
 * only update the text, and the window timer draws the last one. Each draw
 * changes only the end of the transcript (oc_chat_transcript's live entry).
 *
 * The state owns the stored UTF-8 text (malloc'd, freed by oc_live_free).
 * Times are DOS ticks (1/50 s). tests/test_chat_live.c pins the rules.
 */

/* At most about three draws per second. */
#define OC_LIVE_INTERVAL_TICKS 15UL
/* The stored text starts at this capacity and doubles. */
#define OC_LIVE_INITIAL 1024U

typedef struct oc_live_reply {
    char *text;
    size_t capacity;
    /* Text arrived that was not drawn yet. */
    int dirty;
    /* Tick of the last draw; 0 after a clear. */
    unsigned long drawn_at;
    /* Proof counters: deltas stored and draws made. */
    unsigned long events;
    unsigned long draws;
} oc_live_reply;

typedef enum oc_live_when {
    OC_LIVE_DRAW_NOW = 0,
    /* Arm the window timer for the returned delay instead. */
    OC_LIVE_DRAW_LATER = 1
} oc_live_when;

void oc_live_init(oc_live_reply *live);
void oc_live_free(oc_live_reply *live);

/*
 * Stores the newest text (UTF-8, the whole reply so far). Returns 0 when
 * memory is short: the previous text, the counters and the dirty flag
 * stay. Otherwise counts the event and marks the text as not drawn.
 */
int oc_live_store(oc_live_reply *live, const char *utf8);
/* The stored text ("" before the first delta). */
const char *oc_live_text(const oc_live_reply *live);
/*
 * When to draw a stored delta: at once for the first delta of a reply
 * (nothing shown yet), when the interval since the last draw passed (a
 * clock that went back counts as passed), or without a timer; otherwise
 * later, *delay ticks from now (the rest of the interval, at least 1).
 */
oc_live_when oc_live_plan(const oc_live_reply *live, int shown, unsigned long now,
    int timer_open, unsigned long *delay);
/* A draw starts: the text counts as taken even if it cannot be shown. */
void oc_live_taken(oc_live_reply *live);
/* The draw succeeded at now. */
void oc_live_drawn(oc_live_reply *live, unsigned long now);
/* The window timer fired: a shown reply with newer text is drawn. */
int oc_live_due(const oc_live_reply *live, int shown);
/* The reply ended or gave way: nothing is pending, the interval restarts. */
void oc_live_clear(oc_live_reply *live);

#endif
