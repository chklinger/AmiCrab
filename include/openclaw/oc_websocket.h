#ifndef OPENCLAW_OC_WEBSOCKET_H
#define OPENCLAW_OC_WEBSOCKET_H

#include <stddef.h>

#include "openclaw/oc_random.h"

#define OC_WS_OPCODE_CONTINUATION 0U
#define OC_WS_OPCODE_TEXT 1U
#define OC_WS_OPCODE_BINARY 2U
#define OC_WS_OPCODE_CLOSE 8U
#define OC_WS_OPCODE_PING 9U
#define OC_WS_OPCODE_PONG 10U

#define OC_WS_CONTROL_MAX_PAYLOAD 125U

/* Reserved pseudo-code reported when the peer's CLOSE carried no status. */
#define OC_WS_CLOSE_NO_STATUS 1005U

typedef enum oc_ws_result {
    OC_WS_OK = 0,
    OC_WS_NEED_MORE = 1,
    OC_WS_INVALID = 2,
    OC_WS_TOO_LARGE = 3,
    OC_WS_BUFFER_TOO_SMALL = 4,
    OC_WS_CLOSED = 5,
    OC_WS_RANDOM_FAILED = 6
} oc_ws_result;

/* One complete frame; the reader reports control frames in this shape. */
typedef struct oc_ws_frame {
    unsigned int opcode;
    const unsigned char *payload;
    size_t payload_length;
    size_t frame_length;
} oc_ws_frame;

oc_ws_result oc_ws_build_client_frame(
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    const unsigned char mask[4],
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length);

/* Longest client frame header: 2 + 8 length bytes + 4 mask bytes. */
#define OC_WS_CLIENT_HEADER_MAX 14U

/*
 * The header of one masked, final data frame of any payload length (the
 * 64-bit form above 65535 bytes). The payload follows in pieces, each
 * masked with oc_ws_mask_piece at its offset, so a message larger than
 * any buffer can be sent (screenshots).
 */
oc_ws_result oc_ws_build_client_header(
    unsigned int opcode,
    size_t payload_length,
    const unsigned char mask[4],
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length);

/* Masks length payload bytes in place; offset is their position in the
 * frame's payload. */
void oc_ws_mask_piece(unsigned char *bytes, size_t length, const unsigned char mask[4],
    size_t offset);

typedef enum oc_ws_reader_event {
    OC_WS_READER_NONE = 0,
    /* Complete text/binary message in reader->message[0..message_length). */
    OC_WS_READER_MESSAGE = 1,
    /* Complete control frame in *control; its payload points into the caller's input. */
    OC_WS_READER_CONTROL = 2,
    /* A complete message exceeded message_capacity and was discarded. */
    OC_WS_READER_OVERSIZED = 3
} oc_ws_reader_event;

/*
 * Incremental RFC 6455 server-to-client message reader. Data payload bytes
 * are copied into caller-owned storage as they arrive, so a message may be
 * much larger than the caller's input buffer. Fields are read-only for callers.
 */
typedef struct oc_ws_reader {
    unsigned char *message;
    size_t message_capacity;
    size_t message_length;
    unsigned long discarded_length;  /* total payload bytes of the last OVERSIZED message (saturating) */
    unsigned int message_opcode;     /* TEXT or BINARY of the current/last message */
    int in_message;
    int oversized;
    int in_frame;
    int frame_fin;
    unsigned long frame_remaining;
} oc_ws_reader;

void oc_ws_reader_init(oc_ws_reader *reader, unsigned char *storage, size_t capacity);

/*
 * Decodes from input[0..input_length). Returns OC_WS_OK with *event set when
 * exactly one event completed, or OC_WS_NEED_MORE with *event NONE when the
 * input is exhausted. In both cases *consumed bytes must be dropped from the
 * front of the caller's buffer; after OC_WS_OK drop them only once the event
 * is handled, because a CONTROL payload points into input.
 *
 * Partial data payloads are consumed (already copied); partial frame headers
 * and partial control frames are not, so the caller's buffer must hold at
 * least 2 + 125 bytes. Control frames may arrive between data fragments.
 * message_length stays valid until the next call that starts a new message;
 * it is 0 after OVERSIZED, and the next message decodes normally.
 *
 * Fatal results (OC_WS_INVALID for protocol violations, OC_WS_TOO_LARGE for
 * 64-bit lengths beyond 32 bits) leave the reader unusable; close the
 * connection. Text payloads are not UTF-8 validated.
 */
oc_ws_result oc_ws_reader_next(
    oc_ws_reader *reader,
    const unsigned char *input,
    size_t input_length,
    size_t *consumed,
    oc_ws_reader_event *event,
    oc_ws_frame *control);

oc_ws_result oc_ws_generate_mask(const oc_random_source *source, unsigned char mask[4]);

/*
 * Control-frame bookkeeping for one client connection. The session owns the
 * closing handshake state; data frames pass through untouched for the caller.
 */
typedef struct oc_ws_session {
    oc_random_source random;
    int close_sent;
    int close_received;
    unsigned int close_code;
    unsigned long pong_count;
    size_t pong_length;
    unsigned char pong_payload[OC_WS_CONTROL_MAX_PAYLOAD];
} oc_ws_session;

void oc_ws_session_init(oc_ws_session *session, const oc_random_source *random);

int oc_ws_session_closed(const oc_ws_session *session);

/*
 * Consumes one parsed server frame. PING writes a masked PONG echoing the
 * payload into output; PONG is recorded; the first CLOSE writes one masked
 * CLOSE reply and marks the session closed. Text and binary frames produce
 * no output. After the session is closed every frame returns OC_WS_CLOSED.
 * *output_length is 0 whenever no reply was produced.
 */
oc_ws_result oc_ws_session_handle_frame(
    oc_ws_session *session,
    const oc_ws_frame *frame,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length);

/* Client-initiated close; code must be a valid wire status code. */
oc_ws_result oc_ws_session_close(
    oc_ws_session *session,
    unsigned int code,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length);

#endif
