#ifndef OPENCLAW_OC_CHAT_LINK_H
#define OPENCLAW_OC_CHAT_LINK_H

#include <stddef.h>

/*
 * Portable policy of the chat worker's persistent Gateway connection.
 *
 * The chat window keeps one authenticated WebSocket for its whole lifetime:
 * sends, aborts, history and session queries, and the idle live receive all
 * use it. This module holds every decision about that connection that does
 * not need a socket, so the host tests can prove it:
 *
 * - Request ids are unique per connection ("1" is the connect request), so a
 *   late answer to an aborted or timed-out request can never be taken for
 *   the answer of a later one.
 * - A connection that saw a transport error is "broken" and must be closed
 *   before anything else is sent on it.
 * - A chat.send is written at most once. Only a send that was never started
 *   (the link was down or failed its liveness probe before the first byte)
 *   may connect and send; once bytes may have left, a lost connection ends
 *   the command without replay ("Verlauf" shows what arrived).
 * - Background reconnects back off (5 s per failure, at most 60 s); a
 *   refused login stops background attempts until the next user command.
 * - The idle connection is probed with PING after a quiet period and
 *   declared dead when the probe stays unanswered.
 * - The live subscription follows the open session: a switch unsubscribes
 *   the previous key before subscribing the new one.
 *
 * Times are whole seconds of any monotonic-enough clock chosen by the caller.
 */

#define OC_CHAT_LINK_KEY_CAPACITY 192U
#define OC_CHAT_LINK_RETRY_STEP_S 5UL
#define OC_CHAT_LINK_RETRY_MAX_S 60UL
/* Idle: PING after this much silence; dead after as much again. */
#define OC_CHAT_LINK_KEEPALIVE_S 30UL
/* Before a chat.send: a link quiet this long is probed first. */
#define OC_CHAT_LINK_PROBE_AFTER_S 20UL
#define OC_CHAT_LINK_PROBE_WAIT_S 6UL

typedef struct oc_chat_link {
    int up;
    int broken;
    int refused;
    unsigned long next_request;
    /* Proof counters. */
    unsigned long authentications;
    unsigned long drops;
    unsigned long requests;
    /* Background reconnect. */
    unsigned long failures;
    unsigned long retry_at;
    /* Keepalive. */
    unsigned long quiet_since;
    int probing;
    /* Live subscription on the current connection ("" = none). */
    char subscribed_key[OC_CHAT_LINK_KEY_CAPACITY];
} oc_chat_link;

typedef enum oc_chat_link_keepalive {
    OC_CHAT_LINK_KEEP = 0,
    OC_CHAT_LINK_PING = 1,
    OC_CHAT_LINK_DEAD = 2
} oc_chat_link_keepalive;

typedef enum oc_chat_link_subscription {
    OC_CHAT_LINK_SUBSCRIBED = 0,   /* nothing to do */
    OC_CHAT_LINK_SUBSCRIBE = 1,    /* subscribe the wanted key */
    OC_CHAT_LINK_SWITCH = 2,       /* unsubscribe subscribed_key, then subscribe */
    OC_CHAT_LINK_UNSUBSCRIBE = 3   /* live updates off: drop the subscription */
} oc_chat_link_subscription;

/* Phase of one chat.send, for the replay rule. */
typedef enum oc_chat_send_phase {
    OC_CHAT_SEND_UNSENT = 0,   /* no byte of the request was handed to the socket */
    OC_CHAT_SEND_WRITTEN = 1,  /* the request may have reached the Gateway */
    OC_CHAT_SEND_ACCEPTED = 2  /* the Gateway acknowledged it */
} oc_chat_send_phase;

void oc_chat_link_init(oc_chat_link *link);

/* hello-ok accepted on a fresh connection. */
void oc_chat_link_authenticated(oc_chat_link *link, unsigned long now);
/* A connect/login attempt failed; refused = the Gateway rejected the login. */
void oc_chat_link_connect_failed(oc_chat_link *link, unsigned long now, int refused);
/* The connection was closed (after a break or on purpose). */
void oc_chat_link_closed(oc_chat_link *link, unsigned long now);
/* A transport error: the link must be closed before further use. */
void oc_chat_link_mark_broken(oc_chat_link *link);
/* A user command arrived: a refused login may be tried again once. */
void oc_chat_link_command(oc_chat_link *link);
/* 1 when the link is up and not broken. */
int oc_chat_link_usable(const oc_chat_link *link);
/* 1 when an idle worker should try to connect now. */
int oc_chat_link_background_due(const oc_chat_link *link, unsigned long now);

/* Writes the next request id ("2", "3", ...); 0 when it does not fit. */
int oc_chat_link_take_id(oc_chat_link *link, char *output, size_t capacity);

/* Any received frame (data or control) proves the link alive. */
void oc_chat_link_traffic(oc_chat_link *link, unsigned long now);
/* Idle check: PING once after the quiet period, DEAD when it stays unanswered. */
oc_chat_link_keepalive oc_chat_link_idle(oc_chat_link *link, unsigned long now);
/* Before a chat.send: 1 when the link should prove itself alive first. */
int oc_chat_link_needs_probe(const oc_chat_link *link, unsigned long now);

/* 1 only for a send that never started; never for a written one. */
int oc_chat_send_may_retry(oc_chat_send_phase phase);

/* What the idle link must do for the wanted live state. */
oc_chat_link_subscription oc_chat_link_subscription_for(
    const oc_chat_link *link,
    int live_updates,
    const char *session_key);
/* The subscribe answer arrived (ok or refused): remember the key. */
void oc_chat_link_subscribed(oc_chat_link *link, const char *session_key);
void oc_chat_link_unsubscribed(oc_chat_link *link);

#endif
