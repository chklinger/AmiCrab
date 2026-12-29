#include <string.h>

#include "openclaw/oc_http.h"
#include "openclaw/oc_ws_amiga.h"

#define OC_AMIGA_WS_CLOSE_WAIT_MS 1000U
/* A peer that accepted the connection but never answers the HTTP Upgrade
 * (for example a non-OpenClaw service) must not hold a job forever. */
#define OC_AMIGA_WS_UPGRADE_WAIT_MS 30000U

void oc_amiga_ws_init(
    oc_amiga_ws *ws,
    unsigned char *stream_storage,
    size_t stream_capacity,
    unsigned char *message_storage,
    size_t message_capacity,
    unsigned char *wire,
    size_t wire_capacity,
    const oc_random_source *random)
{
    if (ws == NULL) return;
    memset(ws, 0, sizeof(*ws));
    oc_amiga_socket_init(&ws->socket);
    oc_stream_init(&ws->stream, stream_storage, stream_capacity);
    ws->message_storage = message_storage;
    ws->message_capacity = message_capacity;
    oc_ws_reader_init(&ws->reader, message_storage, message_capacity);
    oc_ws_session_init(&ws->session, random);
    ws->wire = wire;
    ws->wire_capacity = wire_capacity;
    ws->close_send_ms = OC_AMIGA_WS_CLOSE_SEND_MS;
    ws->control_send_ms = OC_AMIGA_WS_CONTROL_SEND_MS;
}

static void append_port(char *output, unsigned int port)
{
    char digits[6];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(port % 10U));
        port /= 10U;
    } while (port != 0U && used < sizeof(digits));
    output += strlen(output);
    while (used != 0U) *output++ = digits[--used];
    *output = '\0';
}

int oc_amiga_ws_open(
    oc_amiga_ws *ws,
    const char *host,
    unsigned int port,
    const char *path,
    int secure,
    const char *tls_fingerprint,
    const oc_random_source *random,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    char key[OC_HTTP_WEBSOCKET_KEY_CAPACITY];
    char host_header[320];
    char request[512];
    size_t header_length;
    size_t received;
    unsigned int quiet_ms;
    oc_socket_result socket_result;
    if (ws == NULL || host == NULL || strlen(host) > 300U || path == NULL) return 0;
    oc_amiga_socket_close(&ws->socket);
    oc_amiga_socket_init(&ws->socket);
    ws->stream.length = 0U;
    ws->pending = 0U;
    ws->consumed = 0U;
    ws->last_control = 0U;
    ws->last_socket_result = OC_SOCKET_OK;
    ws->send_failed = 0;
    /* A state not set up by oc_amiga_ws_init would give every control
     * frame up at once: take the normal limits then. */
    if (ws->close_send_ms == 0UL) ws->close_send_ms = OC_AMIGA_WS_CLOSE_SEND_MS;
    if (ws->control_send_ms == 0UL) ws->control_send_ms = OC_AMIGA_WS_CONTROL_SEND_MS;
    oc_ws_reader_init(&ws->reader, ws->message_storage, ws->message_capacity);
    oc_ws_session_init(&ws->session, random);
    if (oc_http_generate_websocket_key(random, key, sizeof(key)) != OC_HTTP_OK) return 0;
    /* After NetShutdown/NetStartup (WHDLoad) the break signal that ended the
     * previous connection is still set on this task; the worker's own
     * cancellation is a flag, checked by the predicate just before. */
    if (cancelled != NULL && !cancelled(cancel_context) && oc_amiga_socket_take_break())
        ws->breaks_cleared++;
    ws->last_socket_result = oc_amiga_socket_open(&ws->socket);
    if (ws->last_socket_result == OC_SOCKET_OK)
        ws->last_socket_result = oc_amiga_socket_connect_cancellable(&ws->socket,
            host, port, cancelled, cancel_context);
    if (ws->last_socket_result == OC_SOCKET_OK && secure)
        ws->last_socket_result = oc_amiga_socket_enable_tls(&ws->socket,
            host, tls_fingerprint, cancelled, cancel_context);
    if (ws->last_socket_result != OC_SOCKET_OK) {
        oc_amiga_socket_close(&ws->socket);
        return 0;
    }
    strcpy(host_header, host);
    strcat(host_header, ":");
    append_port(host_header, port);
    if (oc_http_build_websocket_upgrade(request, sizeof(request), host_header, path, key) != OC_HTTP_OK ||
        oc_amiga_socket_send_all_cancellable(&ws->socket, request, strlen(request),
        cancelled, cancel_context) != OC_SOCKET_OK) {
        ws->last_socket_result = OC_SOCKET_IO_FAILED;
        oc_amiga_socket_close(&ws->socket);
        return 0;
    }
    quiet_ms = 0U;
    while (!oc_stream_find_http_end(&ws->stream, &header_length)) {
        if (ws->stream.length == ws->stream.capacity) {
            oc_amiga_socket_close(&ws->socket);
            return 0;
        }
        socket_result = oc_amiga_socket_receive_wait(&ws->socket,
            ws->stream.data + ws->stream.length, ws->stream.capacity - ws->stream.length,
            &received, 500U, cancelled, cancel_context);
        if (socket_result == OC_SOCKET_TIMEOUT) {
            quiet_ms += 500U;
            if (quiet_ms < OC_AMIGA_WS_UPGRADE_WAIT_MS) continue;
            ws->last_socket_result = OC_SOCKET_TIMEOUT;
            oc_amiga_socket_close(&ws->socket);
            return 0;
        }
        quiet_ms = 0U;
        if (socket_result != OC_SOCKET_OK) {
            ws->last_socket_result = socket_result;
            oc_amiga_socket_close(&ws->socket);
            return 0;
        }
        ws->stream.length += received;
    }
    if (oc_http_validate_websocket_upgrade((const char *)ws->stream.data,
            ws->stream.length, key, &header_length) != OC_HTTP_OK ||
        oc_stream_consume(&ws->stream, header_length) != OC_STREAM_OK) {
        oc_amiga_socket_close(&ws->socket);
        return 0;
    }
    return 1;
}

/*
 * Every write goes through here. A failed or cancelled write may have left
 * part of a frame on the wire (or, with TLS, an unfinished record), so the
 * connection takes no further frame: `send_failed` latches until the next
 * oc_amiga_ws_open. That also keeps oc_amiga_ws_close from writing a CLOSE
 * behind a half frame (F-H3).
 */
static int send_raw(oc_amiga_ws *ws, size_t length, oc_socket_cancel_fn cancelled, void *cancel_context)
{
    oc_socket_result result;
    if (ws->send_failed) return 0;
    if (cancelled == NULL) result = oc_amiga_socket_send_all(&ws->socket, ws->wire, length);
    else result = oc_amiga_socket_send_all_cancellable(&ws->socket, ws->wire, length,
        cancelled, cancel_context);
    if (result != OC_SOCKET_OK) {
        ws->send_failed = 1;
        ws->last_socket_result = result;
        return 0;
    }
    return 1;
}

/* The cancel predicate of a control frame: fires once its time is up, on
 * the clock and not by the number of calls (the socket layer asks more
 * than once per wait on TLS), or when the caller's own cancellation of a
 * PING fires. */
static int control_send_expired(void *context)
{
    oc_amiga_ws *ws;
    ws = (oc_amiga_ws *)context;
    if (oc_amiga_socket_clock_ms() - ws->control_started >= ws->control_limit_ms) return 1;
    return ws->control_cancelled != NULL && ws->control_cancelled(ws->control_cancel_context);
}

/* CLOSE, PONG and PING: never the blocking send, never longer than
 * `limit_ms`. CLOSE and PONG ignore the caller's own cancellation (which
 * may only mean "stop this command", not "drop the connection"); a PING
 * passes its caller's. */
static int send_control(oc_amiga_ws *ws, size_t length, unsigned long limit_ms,
    oc_socket_cancel_fn cancelled, void *cancel_context)
{
    int sent;
    ws->control_started = oc_amiga_socket_clock_ms();
    ws->control_limit_ms = limit_ms;
    ws->control_cancelled = cancelled;
    ws->control_cancel_context = cancel_context;
    sent = send_raw(ws, length, control_send_expired, ws);
    ws->control_cancelled = NULL;
    ws->control_cancel_context = NULL;
    return sent;
}

oc_amiga_ws_status oc_amiga_ws_next(
    oc_amiga_ws *ws,
    unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    oc_ws_reader_event event;
    oc_ws_frame control;
    oc_ws_result decoded;
    oc_socket_result socket_result;
    size_t consumed;
    size_t received;
    size_t reply_length;
    if (ws == NULL || ws->socket.descriptor < 0L) return OC_AMIGA_WS_FAILED;
    for (;;) {
#ifdef OC_WS_DEFER_CONSUME
        /* The terminal's copy (1.0.17): a decoded frame's bytes are only
         * skipped here; the rest moves to the front once, when more must be
         * read. A shell printing line by line sends many small frames, and
         * moving the whole stream buffer for each one dominated on a 68020. */
        ws->consumed += ws->pending;
        ws->pending = 0U;
        decoded = oc_ws_reader_next(&ws->reader, ws->stream.data + ws->consumed,
            ws->stream.length - ws->consumed, &consumed, &event, &control);
#else
        /* The previous event's bytes stay buffered until the caller is done with it. */
        if (ws->pending != 0U) {
            if (oc_stream_consume(&ws->stream, ws->pending) != OC_STREAM_OK) return OC_AMIGA_WS_FAILED;
            ws->pending = 0U;
        }
        decoded = oc_ws_reader_next(&ws->reader, ws->stream.data, ws->stream.length,
            &consumed, &event, &control);
#endif
        ws->pending = consumed;
        if (decoded == OC_WS_OK) {
            if (event == OC_WS_READER_MESSAGE) return OC_AMIGA_WS_MESSAGE;
            if (event == OC_WS_READER_OVERSIZED) return OC_AMIGA_WS_OVERSIZED;
            if (oc_ws_session_closed(&ws->session) && control.opcode != OC_WS_OPCODE_CLOSE) continue;
            if (oc_ws_session_closed(&ws->session)) return OC_AMIGA_WS_CLOSED;
            if (oc_ws_session_handle_frame(&ws->session, &control, ws->wire,
                    ws->wire_capacity, &reply_length) != OC_WS_OK ||
                (reply_length != 0U && !send_control(ws, reply_length, ws->control_send_ms, NULL, NULL)))
                return OC_AMIGA_WS_FAILED;
            if (control.opcode == OC_WS_OPCODE_CLOSE) return OC_AMIGA_WS_CLOSED;
            ws->last_control = control.opcode;
            return OC_AMIGA_WS_CONTROL;
        }
        if (decoded != OC_WS_NEED_MORE) return OC_AMIGA_WS_FAILED;
#ifdef OC_WS_DEFER_CONSUME
        ws->consumed += ws->pending;
        ws->pending = 0U;
        if (oc_stream_consume(&ws->stream, ws->consumed) != OC_STREAM_OK) return OC_AMIGA_WS_FAILED;
        ws->consumed = 0U;
#else
        if (oc_stream_consume(&ws->stream, ws->pending) != OC_STREAM_OK) return OC_AMIGA_WS_FAILED;
        ws->pending = 0U;
#endif
        /* Only a partial header or control frame remains, so space always exists. */
        if (ws->stream.length == ws->stream.capacity) return OC_AMIGA_WS_FAILED;
        socket_result = oc_amiga_socket_receive_wait(&ws->socket,
            ws->stream.data + ws->stream.length, ws->stream.capacity - ws->stream.length,
            &received, timeout_ms, cancelled, cancel_context);
        if (socket_result == OC_SOCKET_TIMEOUT) return OC_AMIGA_WS_IDLE;
        if (socket_result != OC_SOCKET_OK) return OC_AMIGA_WS_FAILED;
        ws->stream.length += received;
    }
}

int oc_amiga_ws_send(
    oc_amiga_ws *ws,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned char mask[4];
    size_t wire_length;
    if (ws == NULL || ws->socket.descriptor < 0L) return 0;
    return oc_ws_generate_mask(&ws->session.random, mask) == OC_WS_OK &&
        oc_ws_build_client_frame(opcode, payload, payload_length, mask,
            ws->wire, ws->wire_capacity, &wire_length) == OC_WS_OK &&
        send_raw(ws, wire_length, cancelled, cancel_context);
}

int oc_amiga_ws_ping(
    oc_amiga_ws *ws,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned char mask[4];
    size_t wire_length;
    if (ws == NULL || ws->socket.descriptor < 0L || payload_length > 125U ||
        (payload == NULL && payload_length != 0U)) return 0;
    return oc_ws_generate_mask(&ws->session.random, mask) == OC_WS_OK &&
        oc_ws_build_client_frame(OC_WS_OPCODE_PING, payload, payload_length, mask,
            ws->wire, ws->wire_capacity, &wire_length) == OC_WS_OK &&
        send_control(ws, wire_length, ws->control_send_ms, cancelled, cancel_context);
}

int oc_amiga_ws_send_stream(
    oc_amiga_ws *ws,
    unsigned int opcode,
    size_t payload_length,
    oc_amiga_ws_read_fn read,
    void *read_user,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned char mask[4];
    size_t header;
    size_t sent;
    if (ws == NULL || ws->socket.descriptor < 0L || read == NULL || ws->wire_capacity < 64U) return 0;
    if (oc_ws_generate_mask(&ws->session.random, mask) != OC_WS_OK ||
        oc_ws_build_client_header(opcode, payload_length, mask, ws->wire, ws->wire_capacity,
            &header) != OC_WS_OK ||
        !send_raw(ws, header, cancelled, cancel_context))
        return 0;
    sent = 0U;
    while (sent < payload_length) {
        size_t piece;
        piece = payload_length - sent;
        if (piece > ws->wire_capacity) piece = ws->wire_capacity;
        /* A source that ends early would leave a half frame on the wire. */
        if (read(read_user, ws->wire, piece) != piece) {
            ws->send_failed = 1;
            return 0;
        }
        oc_ws_mask_piece(ws->wire, piece, mask, sent);
        if (!send_raw(ws, piece, cancelled, cancel_context)) return 0;
        sent += piece;
    }
    return 1;
}

/* oc_amiga_ws_send_large's source: a block of memory. */
typedef struct memory_source {
    const unsigned char *bytes;
    size_t position;
} memory_source;

static size_t read_memory(void *user, unsigned char *output, size_t length)
{
    memory_source *source;
    source = (memory_source *)user;
    memcpy(output, source->bytes + source->position, length);
    source->position += length;
    return length;
}

int oc_amiga_ws_send_large(
    oc_amiga_ws *ws,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    memory_source source;
    if (ws == NULL || ws->socket.descriptor < 0L || payload == NULL || ws->wire_capacity < 64U) return 0;
    if (payload_length + 14U <= ws->wire_capacity)
        return oc_amiga_ws_send(ws, opcode, payload, payload_length, cancelled, cancel_context);
    source.bytes = payload;
    source.position = 0U;
    return oc_amiga_ws_send_stream(ws, opcode, payload_length, read_memory, &source,
        cancelled, cancel_context);
}

void oc_amiga_ws_close(oc_amiga_ws *ws, unsigned int code)
{
    size_t length;
    unsigned int waited;
    oc_amiga_ws_status status;
    if (ws == NULL) return;
    /* After a failed write the wire may hold half a frame: no handshake then,
     * the socket just goes (F-H3). */
    if (ws->socket.descriptor >= 0L && !ws->send_failed && !oc_ws_session_closed(&ws->session) &&
        oc_ws_session_close(&ws->session, code, ws->wire, ws->wire_capacity, &length) == OC_WS_OK &&
        send_control(ws, length, ws->close_send_ms, NULL, NULL)) {
        /* The peer answers CLOSE and then drops TCP; either ends the wait.
         * Nothing is written meanwhile: with our CLOSE sent the session
         * answers no PING (oc_ws_session_closed). */
        for (waited = 0U; waited < OC_AMIGA_WS_CLOSE_WAIT_MS; waited += 100U) {
            status = oc_amiga_ws_next(ws, 100U, NULL, NULL);
            if (status == OC_AMIGA_WS_CLOSED || status == OC_AMIGA_WS_FAILED) break;
        }
    }
    oc_amiga_socket_close(&ws->socket);
}

static void wipe_bytes(unsigned char *data, size_t length)
{
    volatile unsigned char *p = (volatile unsigned char *)data;
    while (length-- > 0U) *p++ = 0U;
}

void oc_amiga_ws_wipe_spent(oc_amiga_ws *ws)
{
    size_t spent;
    if (ws == NULL) return;
    if (ws->stream.data != NULL && ws->stream.length <= ws->stream.capacity) {
        /* Decoded but not yet moved out: only the offsets still count. */
        spent = ws->consumed + ws->pending;
        if (spent > ws->stream.length) spent = ws->stream.length;
        wipe_bytes(ws->stream.data, spent);
        wipe_bytes(ws->stream.data + ws->stream.length, ws->stream.capacity - ws->stream.length);
    }
    if (ws->wire != NULL) wipe_bytes(ws->wire, ws->wire_capacity);
    if (ws->reader.message != NULL && ws->reader.message_length <= ws->message_capacity)
        wipe_bytes(ws->reader.message, ws->reader.message_length);
}
