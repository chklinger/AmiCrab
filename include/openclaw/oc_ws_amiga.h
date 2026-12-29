#ifndef OPENCLAW_OC_WS_AMIGA_H
#define OPENCLAW_OC_WS_AMIGA_H

#include <stddef.h>

#include "openclaw/oc_random.h"
#include "openclaw/oc_socket_amiga.h"
#include "openclaw/oc_stream.h"
#include "openclaw/oc_websocket.h"

/*
 * One client WebSocket over bsdsocket.library, shared by the chat worker and
 * the background node. The caller owns every buffer: `stream` receives raw
 * socket bytes (any size >= 256), `message` holds one reassembled message of
 * up to its capacity (larger ones are discarded and reported, the connection
 * stays usable), and `wire` holds one outgoing masked frame.
 */
typedef struct oc_amiga_ws {
    oc_amiga_socket socket;
    oc_stream_buffer stream;
    oc_ws_reader reader;
    oc_ws_session session;
    unsigned char *message_storage;
    size_t message_capacity;
    unsigned char *wire;
    size_t wire_capacity;
    size_t pending;
    unsigned int last_control;
    oc_socket_result last_socket_result;
    /* Stale break signals cleared before a connection (see oc_amiga_ws_open). */
    unsigned long breaks_cleared;
    /* Bytes at the front of `stream` already decoded but not yet moved out
     * (only a copy compiled with OC_WS_DEFER_CONSUME uses it: the terminal
     * worker, 1.0.17; it stays 0 everywhere else). */
    size_t consumed;
    /* 1 after a write failed or was cancelled (F-H3): the wire may hold part
     * of a frame, so no further frame, not even CLOSE, is sent. Reset by
     * oc_amiga_ws_open. */
    int send_failed;
    /* Time limits of the control frames written without blocking (F-H3), in
     * milliseconds of oc_amiga_socket_clock_ms. oc_amiga_ws_init sets
     * OC_AMIGA_WS_CLOSE_SEND_MS and OC_AMIGA_WS_CONTROL_SEND_MS; only host
     * tests shorten them. */
    unsigned long close_send_ms;
    unsigned long control_send_ms;
    /* The control frame being written (internal): its start and limit on
     * the clock and the caller's own cancellation (PING only). A deadline,
     * not a count of predicate calls: the TLS path asks once per SSL_write
     * and once per 100 ms wait, the plain path once per wait. */
    unsigned long control_started;
    unsigned long control_limit_ms;
    oc_socket_cancel_fn control_cancelled;
    void *control_cancel_context;
} oc_amiga_ws;

/* CLOSE ends the connection anyway: about two seconds for a peer that no
 * longer reads. A PONG or keepalive PING may queue behind a large upload
 * still draining over a slow link, and giving it up drops a healthy
 * connection: about ten seconds. */
#define OC_AMIGA_WS_CLOSE_SEND_MS 2000UL
#define OC_AMIGA_WS_CONTROL_SEND_MS 10000UL

typedef enum oc_amiga_ws_status {
    OC_AMIGA_WS_FAILED = 0,     /* socket error, protocol violation, or cancellation */
    OC_AMIGA_WS_MESSAGE = 1,    /* ws->reader.message[0..message_length) is complete */
    OC_AMIGA_WS_IDLE = 2,       /* timeout without a complete event */
    OC_AMIGA_WS_CONTROL = 3,    /* PING answered or PONG recorded; see last_control */
    OC_AMIGA_WS_OVERSIZED = 4,  /* a message above message_capacity was discarded */
    OC_AMIGA_WS_CLOSED = 5      /* the peer closed; the handshake reply was sent */
} oc_amiga_ws_status;

void oc_amiga_ws_init(
    oc_amiga_ws *ws,
    unsigned char *stream_storage,
    size_t stream_capacity,
    unsigned char *message_storage,
    size_t message_capacity,
    unsigned char *wire,
    size_t wire_capacity,
    const oc_random_source *random);

/*
 * TCP connect plus validated HTTP Upgrade; resets all per-connection state.
 * With a cancel predicate that does not fire, a break signal left pending
 * on the calling task by an earlier connection or a stack shutdown is
 * cleared first (oc_amiga_socket_take_break), so the new connection does
 * not fail at once with EINTR. Without a predicate the signal is kept.
 */
int oc_amiga_ws_open(
    oc_amiga_ws *ws,
    const char *host,
    unsigned int port,
    const char *path,
    int secure,
    const char *tls_fingerprint,
    const oc_random_source *random,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

oc_amiga_ws_status oc_amiga_ws_next(
    oc_amiga_ws *ws,
    unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

/* Sends one masked frame; a NULL cancel function makes the send uninterruptible.
 * Fails at once after an earlier failed write (send_failed). */
/*
 * A keepalive PING (payload at most 125 bytes): never the blocking send. It
 * is given up after control_send_ms (about ten seconds) when the peer does
 * not read, or earlier when `cancelled` (may be NULL) fires; a PING given
 * up latches send_failed, so the connection is finished then.
 */
int oc_amiga_ws_ping(
    oc_amiga_ws *ws,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

int oc_amiga_ws_send(
    oc_amiga_ws *ws,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

/*
 * Sends one masked frame of any size: the header goes first, then the payload
 * is masked into the wire buffer piece by piece. Used for results larger
 * than the wire buffer (screen snapshots).
 */
int oc_amiga_ws_send_large(
    oc_amiga_ws *ws,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

/* Fills output with exactly length payload bytes; anything else fails. */
typedef size_t (*oc_amiga_ws_read_fn)(void *user, unsigned char *output, size_t length);

/*
 * Sends one masked frame whose payload_length bytes come from `read` in
 * pieces of at most the wire buffer, so the payload never exists as one
 * block (a chat.send with a picture). A failure after the header leaves a
 * partial frame: the connection is unusable then.
 */
int oc_amiga_ws_send_stream(
    oc_amiga_ws *ws,
    unsigned int opcode,
    size_t payload_length,
    oc_amiga_ws_read_fn read,
    void *read_user,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);

/*
 * Best-effort orderly shutdown: sends CLOSE with `code` unless the session is
 * already closed or an earlier write failed (send_failed), waits at most
 * about one second for the peer's CLOSE or EOF, then closes the socket.
 * CLOSE is written without blocking and given up after close_send_ms
 * (about two seconds) when the peer does not read; nothing else is
 * written during the wait (no PONG follows our CLOSE), so the whole call
 * ends after about three seconds at most. Safe to call after a cancel
 * request. (A PONG, sent by oc_amiga_ws_next, is given up after
 * control_send_ms, about ten seconds; it then fails the connection.)
 */
void oc_amiga_ws_close(oc_amiga_ws *ws, unsigned int code);

/*
 * Wipes what earlier frames left behind (F-M7): the bytes of `stream`
 * already decoded, the unused rest of it, the whole `wire` buffer and the
 * last message. Bytes still unread stay, so the connection goes on; call
 * it between frames (the terminal after its login, when hello-ok may have
 * carried a device token).
 */
void oc_amiga_ws_wipe_spent(oc_amiga_ws *ws);

#endif
