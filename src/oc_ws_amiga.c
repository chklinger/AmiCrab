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
    ws->last_control = 0U;
    ws->last_socket_result = OC_SOCKET_OK;
    oc_ws_reader_init(&ws->reader, ws->message_storage, ws->message_capacity);
    oc_ws_session_init(&ws->session, random);
    if (oc_http_generate_websocket_key(random, key, sizeof(key)) != OC_HTTP_OK) return 0;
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

static int send_raw(oc_amiga_ws *ws, size_t length, oc_socket_cancel_fn cancelled, void *cancel_context)
{
    if (cancelled == NULL) return oc_amiga_socket_send_all(&ws->socket, ws->wire, length) == OC_SOCKET_OK;
    return oc_amiga_socket_send_all_cancellable(&ws->socket, ws->wire, length,
        cancelled, cancel_context) == OC_SOCKET_OK;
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
        /* The previous event's bytes stay buffered until the caller is done with it. */
        if (ws->pending != 0U) {
            if (oc_stream_consume(&ws->stream, ws->pending) != OC_STREAM_OK) return OC_AMIGA_WS_FAILED;
            ws->pending = 0U;
        }
        decoded = oc_ws_reader_next(&ws->reader, ws->stream.data, ws->stream.length,
            &consumed, &event, &control);
        ws->pending = consumed;
        if (decoded == OC_WS_OK) {
            if (event == OC_WS_READER_MESSAGE) return OC_AMIGA_WS_MESSAGE;
            if (event == OC_WS_READER_OVERSIZED) return OC_AMIGA_WS_OVERSIZED;
            if (oc_ws_session_closed(&ws->session) && control.opcode != OC_WS_OPCODE_CLOSE) continue;
            if (oc_ws_session_closed(&ws->session)) return OC_AMIGA_WS_CLOSED;
            if (oc_ws_session_handle_frame(&ws->session, &control, ws->wire,
                    ws->wire_capacity, &reply_length) != OC_WS_OK ||
                (reply_length != 0U && !send_raw(ws, reply_length, NULL, NULL)))
                return OC_AMIGA_WS_FAILED;
            if (control.opcode == OC_WS_OPCODE_CLOSE) return OC_AMIGA_WS_CLOSED;
            ws->last_control = control.opcode;
            return OC_AMIGA_WS_CONTROL;
        }
        if (decoded != OC_WS_NEED_MORE) return OC_AMIGA_WS_FAILED;
        if (oc_stream_consume(&ws->stream, ws->pending) != OC_STREAM_OK) return OC_AMIGA_WS_FAILED;
        ws->pending = 0U;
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

int oc_amiga_ws_send_large(
    oc_amiga_ws *ws,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned char mask[4];
    size_t header;
    size_t sent;
    if (ws == NULL || ws->socket.descriptor < 0L || payload == NULL || ws->wire_capacity < 64U) return 0;
    if (payload_length + 14U <= ws->wire_capacity)
        return oc_amiga_ws_send(ws, opcode, payload, payload_length, cancelled, cancel_context);
    if (opcode >= 8U || oc_ws_generate_mask(&ws->session.random, mask) != OC_WS_OK) return 0;
    ws->wire[0] = (unsigned char)(0x80U | opcode);
    if (payload_length <= 65535U) {
        ws->wire[1] = 0xfeU;
        ws->wire[2] = (unsigned char)((payload_length >> 8) & 0xffU);
        ws->wire[3] = (unsigned char)(payload_length & 0xffU);
        header = 4U;
    } else {
        unsigned long length;
        length = (unsigned long)payload_length;
        ws->wire[1] = 0xffU;
        /* 64-bit length; a 32-bit size_t fills only the low four bytes. */
        ws->wire[2] = 0U; ws->wire[3] = 0U; ws->wire[4] = 0U; ws->wire[5] = 0U;
        ws->wire[6] = (unsigned char)((length >> 24) & 0xffUL);
        ws->wire[7] = (unsigned char)((length >> 16) & 0xffUL);
        ws->wire[8] = (unsigned char)((length >> 8) & 0xffUL);
        ws->wire[9] = (unsigned char)(length & 0xffUL);
        header = 10U;
    }
    ws->wire[header] = mask[0];
    ws->wire[header + 1U] = mask[1];
    ws->wire[header + 2U] = mask[2];
    ws->wire[header + 3U] = mask[3];
    if (!send_raw(ws, header + 4U, cancelled, cancel_context)) return 0;
    sent = 0U;
    while (sent < payload_length) {
        size_t piece;
        size_t i;
        piece = payload_length - sent;
        if (piece > ws->wire_capacity) piece = ws->wire_capacity;
        for (i = 0U; i < piece; i++) ws->wire[i] = (unsigned char)(payload[sent + i] ^ mask[(sent + i) & 3U]);
        if (!send_raw(ws, piece, cancelled, cancel_context)) return 0;
        sent += piece;
    }
    return 1;
}

void oc_amiga_ws_close(oc_amiga_ws *ws, unsigned int code)
{
    size_t length;
    unsigned int waited;
    oc_amiga_ws_status status;
    if (ws == NULL) return;
    if (ws->socket.descriptor >= 0L && !oc_ws_session_closed(&ws->session) &&
        oc_ws_session_close(&ws->session, code, ws->wire, ws->wire_capacity, &length) == OC_WS_OK &&
        send_raw(ws, length, NULL, NULL)) {
        /* The peer answers CLOSE and then drops TCP; either ends the wait. */
        for (waited = 0U; waited < OC_AMIGA_WS_CLOSE_WAIT_MS; waited += 100U) {
            status = oc_amiga_ws_next(ws, 100U, NULL, NULL);
            if (status == OC_AMIGA_WS_CLOSED || status == OC_AMIGA_WS_FAILED) break;
        }
    }
    oc_amiga_socket_close(&ws->socket);
}
