#ifndef OPENCLAW_OC_NODE_SESSION_AMIGA_H
#define OPENCLAW_OC_NODE_SESSION_AMIGA_H

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_node_platform_amiga.h"
#include "openclaw/oc_pairing.h"
#include "openclaw/oc_random.h"
#include "openclaw/oc_tls.h"
#include "openclaw/oc_worker_amiga.h"
#include "openclaw/oc_ws_amiga.h"

/*
 * One authenticated Gateway session of the background node: connect, answer
 * connect.challenge, promote a bootstrap credential, then serve node.invoke
 * until the connection ends. Reconnect policy belongs to the caller; the
 * session only reports why it ended.
 */

#define OC_NODE_SESSION_STREAM_CAPACITY 8192U
#define OC_NODE_SESSION_MESSAGE_CAPACITY 65536U
#define OC_NODE_SESSION_WIRE_CAPACITY 16384U
#define OC_NODE_SESSION_JSON_CAPACITY 12288U

typedef struct oc_node_session_runtime {
    unsigned char stream[OC_NODE_SESSION_STREAM_CAPACITY];
    unsigned char message[OC_NODE_SESSION_MESSAGE_CAPACITY];
    unsigned char wire[OC_NODE_SESSION_WIRE_CAPACITY];
    char json[OC_NODE_SESSION_JSON_CAPACITY];
    char connect_request[4096];
    char audit[OC_NI_AUDIT_MAX];
    /* Large (data, params); kept off the 64 KiB process stack. */
    oc_ni_request request;
    oc_amiga_ws ws;
    /* Lives across sessions so idempotency records survive a reconnect. */
    oc_ni_dispatcher dispatcher;
    /* The dispatcher's monotonic clock (#47), also across sessions. */
    oc_ni_clock clock;
    oc_node_platform_amiga native;
} oc_node_session_runtime;

typedef struct oc_node_session_config {
    const char *host;
    unsigned int port;
    int secure;
    const char *tls_fingerprint;
    const char *gateway_id;
    const char *credential_path;
    const char *client_version;
    const char *display_name;
    /* A stored bootstrap credential is the Gateway's shared token. */
    int bootstrap_is_shared_token;
    unsigned long ping_interval_ms;
    unsigned long pong_timeout_ms;
    /* 0 = serve until the connection ends; otherwise close after N results. */
    unsigned long max_results;
    /* Optional hooks (NULL = unused): one audit line per executed command
     * or mutation, and a successful app.update that asks for a restart,
     * called after its result has been sent. */
    void (*audit)(void *user, const char *line);
    void (*update_applied)(void *user, const oc_update_manifest *manifest);
    /* Optional: the Gateway accepted this connection's hello (an
     * authenticated node session now exists). */
    void (*online)(void *user);
    /* Optional: polled about once a second while the authenticated session
     * is idle - no request being served, no partial frame or message
     * buffered - with the milliseconds since the last request or answer.
     * Nonzero ends the session normally (close 1000) as
     * OC_NODE_SESSION_RELOGIN so the caller logs in again at once. */
    int (*relogin_wanted)(void *user, unsigned long quiet_ms);
    /* Optional (#4/#5, oc_pairing.h): the start's choice. Every session
     * refreshes it before logging in (a token forgotten or replaced
     * meanwhile is never sent again; the record or a new token is used
     * instead). A pending token is logged in with from memory; once the
     * Gateway issued a device token, oc_pairing_finish installs the record
     * - only if the token is still the one pending and the record
     * unchanged - and paired is called (consume_failed: the spent token
     * stayed in the file). A login that fails or is stale changes nothing
     * on disk. NULL: the stored record only. */
    oc_pairing *pairing;
    void (*paired)(void *user, int consume_failed);
    void *hook_user;
} oc_node_session_config;

typedef enum oc_node_session_end {
    OC_NODE_SESSION_CANCELLED = 0,
    OC_NODE_SESSION_CONNECT_FAILED = 1,
    OC_NODE_SESSION_REJECTED = 2,
    OC_NODE_SESSION_DISCONNECTED = 3,
    OC_NODE_SESSION_COMPLETED = 4,
    OC_NODE_SESSION_CREDENTIALS_FAILED = 5,
    /* relogin_wanted asked for a fresh login while idle (0.9.13). */
    OC_NODE_SESSION_RELOGIN = 6,
    /* The start token was forgotten or replaced while the login waited, or
     * the token lock was busy: nothing written; the next session chooses
     * anew (#4/#5). */
    OC_NODE_SESSION_PAIRING_CHANGED = 7
} oc_node_session_end;

typedef struct oc_node_session_stats {
    unsigned long results;
    unsigned long skipped_requests;
    unsigned long oversized_messages;
    unsigned long pongs;
    unsigned long hello_bytes;
    unsigned long last_snapshot_bytes;
    unsigned long last_snapshot_ticks;
    unsigned long last_snapshot_width;
    unsigned long last_snapshot_height;
    int was_online;
} oc_node_session_stats;

void oc_node_session_runtime_init(oc_node_session_runtime *runtime, const oc_random_source *random);

oc_node_session_end oc_node_session_run(
    oc_amiga_worker_context *context,
    const oc_node_session_config *config,
    const oc_identity *identity,
    oc_node_session_runtime *runtime,
    const oc_random_source *random,
    oc_node_session_stats *stats);

#endif
