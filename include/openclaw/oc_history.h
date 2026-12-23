#ifndef OPENCLAW_OC_HISTORY_H
#define OPENCLAW_OC_HISTORY_H

#include <stddef.h>

#include "openclaw/oc_chat.h"

/*
 * The loaded part of one session's conversation, assembled from chat.history
 * pages. Older pages are prepended as the user scrolls up; a refreshed newest
 * page replaces only the tail it covers. Messages are identified by the
 * Gateway's __openclaw.seq, so a page that overlaps already loaded messages
 * (because newer messages moved the Gateway's tail-relative offsets) never
 * shows a message twice or out of order. The document is limited only by
 * free memory; every operation either completes or leaves it unchanged.
 */

typedef enum oc_history_result {
    OC_HISTORY_OK = 0,
    /* set_tail could not connect the page and replaced the whole document. */
    OC_HISTORY_RESET = 1,
    OC_HISTORY_NO_MEMORY = 2,
    OC_HISTORY_INVALID = 3
} oc_history_result;

typedef struct oc_history_item {
    unsigned long seq;
    char *text;
    size_t length;
} oc_history_item;

/*
 * Converts one NUL-terminated UTF-8 message into output, which holds
 * strlen(input) + 1 bytes. NULL copies the text unchanged.
 */
typedef int (*oc_history_convert)(const char *input, char *output, size_t capacity);

typedef struct oc_history_doc {
    oc_history_item *items;
    size_t count;
    size_t capacity;
    size_t text_bytes;
    /* Seq range covered by the loaded pages, including hidden messages. */
    unsigned long oldest_seq;
    unsigned long newest_seq;
    unsigned long total_messages;
    /* Older messages exist; next_offset requests the next older page. */
    int has_more;
    unsigned long next_offset;
    /* Pages merged so far (newest page counts as one). */
    unsigned int pages;
} oc_history_doc;

void oc_history_init(oc_history_doc *doc);
void oc_history_free(oc_history_doc *doc);

/*
 * Merges the newest page: messages from the page's oldest seq onward are
 * replaced, older loaded pages stay. Without seq information or when the page
 * does not reach the loaded messages (a gap), the page replaces everything
 * and OC_HISTORY_RESET is returned.
 */
oc_history_result oc_history_set_tail(
    oc_history_doc *doc,
    const oc_chat_history_page *page,
    const char *text,
    oc_history_convert convert);

/* Prepends an older page, dropping messages that are already loaded. */
oc_history_result oc_history_prepend(
    oc_history_doc *doc,
    const oc_chat_history_page *page,
    const char *text,
    oc_history_convert convert);

/*
 * Keeping an open session current while other clients write to it. Live
 * events only say that the transcript changed; the newest page, merged by
 * seq through oc_history_set_tail, is the content. Whenever an event could
 * have been missed (a gap in the connection's event seq, an oversized or
 * undecodable event, events that arrived while another request was
 * waiting), a bounded tail refresh restores consistency.
 */
typedef enum oc_history_live_action {
    OC_HISTORY_LIVE_IGNORE = 0,
    /* The tail changed or may have changed: load the newest page. */
    OC_HISTORY_LIVE_REFRESH = 1,
    /* Live output of a run (of any client) for a temporary display. */
    OC_HISTORY_LIVE_TEXT = 2
} oc_history_live_action;

typedef struct oc_history_live {
    /* Newest message seq the document holds; 0 when unknown. */
    unsigned long known_newest_seq;
    int has_sequence;
    unsigned long last_sequence;
    /* A tail refresh is due. */
    int refresh;
    /* Statistics for proofs: refreshes requested, and why. */
    unsigned long gaps;
    unsigned long lost;
} oc_history_live;

/* Call after hello-ok: the connection's first event must carry seq 1. */
void oc_history_live_init(oc_history_live *live, unsigned long known_newest_seq);

/*
 * Feeds one event: decoded is the result of oc_chat_decode_session_signal.
 * A message the document already holds (messageSeq at or below the known
 * newest seq) needs no refresh; every run end and every unknown message
 * does. Returns the action for this event; live->refresh stays set until
 * oc_history_live_take_refresh.
 */
oc_history_live_action oc_history_live_feed(
    oc_history_live *live,
    oc_result decoded,
    const oc_chat_signal *signal);

/* An event was dropped unread (oversized frame). */
void oc_history_live_lost(oc_history_live *live);

/* 1 once when a refresh is due, then clears it. */
int oc_history_live_take_refresh(oc_history_live *live);

/* After a tail merge: the document now holds messages up to newest_seq. */
void oc_history_live_merged(oc_history_live *live, unsigned long newest_seq);

/* Bytes of all item texts, without a terminator. */
size_t oc_history_text_bytes(const oc_history_doc *doc);

/* Writes prefix, every item, and suffix into output (NUL-terminated). */
int oc_history_render(
    const oc_history_doc *doc,
    const char *prefix,
    const char *suffix,
    char *output,
    size_t capacity);

#endif
