#ifndef OPENCLAW_OC_CHAT_UNREAD_H
#define OPENCLAW_OC_CHAT_UNREAD_H

/*
 * Portable unread policy of the chat sidebar (0.9.8): a chat whose new
 * reply has not been shown yet is drawn in bold.
 *
 * Markers are keyed on the canonical session key (compared like the
 * sidebar, "main" = "agent:main:main"), never on a tree row, so search
 * filtering, folding, roster pages, and rebuilds keep them.
 *
 * What marks a chat. The worker counts every Gateway `chat` event with
 * state "final" that carries display text (oc_chat_event_is_reply): the
 * Gateway sets `message` only for a visible reply, never for a silent run,
 * a send acknowledgement, live deltas, agent items, aborts, or errors. Each
 * such event gets the next report number (seq) at the moment the worker
 * receives it and is handed to the window together with whether the worker
 * tracks that run as one of its own sends. The window then calls
 * oc_chat_unread_note with its own view of the open chat:
 *
 * - The open chat is not marked while its history is shown (settled) and
 *   the reply is shown anyway: the window draws its own tracked run's
 *   reply at once, and the idle live view merges other clients' replies.
 * - Everything else is marked: another chat, the open chat while it is
 *   still loading (navigation), or the open chat without live view.
 *
 * What clears a chat. Only a newest history page that was successfully
 * loaded and shown for that chat clears it, and only when the page's
 * request was sent after the marking event arrived (mark seq <= the
 * report count the worker had reached when it sent the request). A click,
 * a failed load, an older page, or a page requested before a later reply
 * arrived leaves the marker; the Gateway publishes a run's terminal chat
 * event after the run's transcript write, so a page requested later shows
 * the reply.
 *
 * Bounds: OC_CHAT_UNREAD_CAPACITY chats; when full, the oldest marker
 * (lowest seq) gives way and evictions are counted. Subagent run keys are
 * never sidebar rows and are not stored. Nothing allocates.
 */

#define OC_CHAT_UNREAD_CAPACITY 32U
#define OC_CHAT_UNREAD_KEY_CAPACITY 192U

typedef struct oc_chat_unread_entry {
    char key[OC_CHAT_UNREAD_KEY_CAPACITY];
    /* Report number of the newest reply that marked it. */
    unsigned long seq;
} oc_chat_unread_entry;

typedef struct oc_chat_unread {
    oc_chat_unread_entry entries[OC_CHAT_UNREAD_CAPACITY];
    unsigned int count;
    /* Proof counters. */
    unsigned long marked;
    unsigned long cleared;
    unsigned long evicted;
} oc_chat_unread;

/* The window's view of its open chat when a reply is reported. */
typedef struct oc_chat_unread_view {
    /* The chat the window shows or is loading ("" = none). */
    const char *open_key;
    /* Its history is shown and no load of it is in flight. */
    int open_settled;
    /* The idle live view merges new messages of the open chat. */
    int live_view;
} oc_chat_unread_view;

void oc_chat_unread_init(oc_chat_unread *unread);

/*
 * A reply arrived in key (seq = its report number; tracked = a run this
 * client sent). Returns 1 when the chat was not marked before and is now
 * (the sidebar must redraw); a marked chat only keeps the newer seq.
 */
int oc_chat_unread_note(
    oc_chat_unread *unread,
    const char *key,
    unsigned long seq,
    int tracked,
    const oc_chat_unread_view *view);

/*
 * The newest history page of key was loaded and shown; request_seq is the
 * report count when its request was sent. Returns 1 when the marker was
 * cleared.
 */
int oc_chat_unread_shown(oc_chat_unread *unread, const char *key, unsigned long request_seq);

/* 1 when key is marked. */
int oc_chat_unread_is(const oc_chat_unread *unread, const char *key);

/* Another Gateway: every marker is forgotten. */
void oc_chat_unread_reset(oc_chat_unread *unread);

#endif
