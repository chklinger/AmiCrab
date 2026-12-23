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
} oc_amiga_ws;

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

/* TCP connect plus validated HTTP Upgrade; resets all per-connection state. */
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

/* Sends one masked frame; a NULL cancel function makes the send uninterruptible. */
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

/*
 * Best-effort orderly shutdown: sends CLOSE with `code` unless the session is
 * already closed, waits at most about one second for the peer's CLOSE or EOF,
 * then closes the socket. Never blocks on cancellation, so it is safe to call
 * after a cancel request.
 */
void oc_amiga_ws_close(oc_amiga_ws *ws, unsigned int code);

#endif
