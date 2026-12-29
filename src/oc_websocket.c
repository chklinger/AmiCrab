#include "openclaw/oc_websocket.h"

#include <limits.h>
#include <string.h>

static int oc_ws_valid_opcode(unsigned int opcode)
{
    return opcode == OC_WS_OPCODE_TEXT || opcode == OC_WS_OPCODE_BINARY ||
        opcode == OC_WS_OPCODE_CLOSE || opcode == OC_WS_OPCODE_PING || opcode == OC_WS_OPCODE_PONG;
}

oc_ws_result oc_ws_build_client_frame(
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    const unsigned char mask[4],
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    size_t header;
    size_t i;
    if (!oc_ws_valid_opcode(opcode) || mask == NULL || output == NULL || output_length == NULL ||
        (payload == NULL && payload_length != 0U)) return OC_WS_INVALID;
    if (payload_length > 65535U) return OC_WS_TOO_LARGE;
    if (opcode >= 8U && payload_length > 125U) return OC_WS_INVALID;
    header = payload_length <= 125U ? 6U : 8U;
    if (output_capacity < header || payload_length > output_capacity - header) return OC_WS_BUFFER_TOO_SMALL;
    output[0] = (unsigned char)(0x80U | opcode);
    if (payload_length <= 125U) {
        output[1] = (unsigned char)(0x80U | payload_length);
        i = 2U;
    } else {
        output[1] = 0xfeU;
        output[2] = (unsigned char)((payload_length >> 8) & 0xffU);
        output[3] = (unsigned char)(payload_length & 0xffU);
        i = 4U;
    }
    output[i] = mask[0]; output[i + 1U] = mask[1]; output[i + 2U] = mask[2]; output[i + 3U] = mask[3];
    header = i + 4U;
    for (i = 0U; i < payload_length; i++) output[header + i] = (unsigned char)(payload[i] ^ mask[i & 3U]);
    *output_length = header + payload_length;
    return OC_WS_OK;
}

oc_ws_result oc_ws_build_client_header(
    unsigned int opcode,
    size_t payload_length,
    const unsigned char mask[4],
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    size_t i;
    if (!oc_ws_valid_opcode(opcode) || opcode >= 8U || mask == NULL || output == NULL ||
        output_length == NULL) return OC_WS_INVALID;
    if (output_capacity < OC_WS_CLIENT_HEADER_MAX) return OC_WS_BUFFER_TOO_SMALL;
    output[0] = (unsigned char)(0x80U | opcode);
    if (payload_length <= 125U) {
        output[1] = (unsigned char)(0x80U | payload_length);
        i = 2U;
    } else if (payload_length <= 65535U) {
        output[1] = 0xfeU;
        output[2] = (unsigned char)((payload_length >> 8) & 0xffU);
        output[3] = (unsigned char)(payload_length & 0xffU);
        i = 4U;
    } else {
        unsigned long length;
        length = (unsigned long)payload_length;
        if ((size_t)length != payload_length || length > 0xffffffffUL) return OC_WS_TOO_LARGE;
        output[1] = 0xffU;
        /* 64-bit length; only the low four bytes are ever used. */
        output[2] = 0U; output[3] = 0U; output[4] = 0U; output[5] = 0U;
        output[6] = (unsigned char)((length >> 24) & 0xffUL);
        output[7] = (unsigned char)((length >> 16) & 0xffUL);
        output[8] = (unsigned char)((length >> 8) & 0xffUL);
        output[9] = (unsigned char)(length & 0xffUL);
        i = 10U;
    }
    output[i] = mask[0]; output[i + 1U] = mask[1]; output[i + 2U] = mask[2]; output[i + 3U] = mask[3];
    *output_length = i + 4U;
    return OC_WS_OK;
}

void oc_ws_mask_piece(unsigned char *bytes, size_t length, const unsigned char mask[4],
    size_t offset)
{
    size_t i;
    if (bytes == NULL || mask == NULL) return;
    for (i = 0U; i < length; i++) bytes[i] = (unsigned char)(bytes[i] ^ mask[(offset + i) & 3U]);
}

void oc_ws_reader_init(oc_ws_reader *reader, unsigned char *storage, size_t capacity)
{
    if (reader == NULL) return;
    memset(reader, 0, sizeof(*reader));
    reader->message = storage;
    reader->message_capacity = storage != NULL ? capacity : 0U;
}

static unsigned long oc_ws_add_saturating(unsigned long total, size_t amount)
{
    if (amount > ULONG_MAX - total) return ULONG_MAX;
    return total + (unsigned long)amount;
}

/* Copies data payload bytes into the message, or counts them once the message no longer fits. */
static void oc_ws_reader_store(oc_ws_reader *reader, const unsigned char *bytes, size_t length)
{
    if (!reader->oversized && length <= reader->message_capacity - reader->message_length) {
        memcpy(reader->message + reader->message_length, bytes, length);
        reader->message_length += length;
        return;
    }
    if (!reader->oversized) {
        reader->oversized = 1;
        reader->discarded_length = oc_ws_add_saturating(0UL, reader->message_length);
    }
    reader->discarded_length = oc_ws_add_saturating(reader->discarded_length, length);
}

oc_ws_result oc_ws_reader_next(
    oc_ws_reader *reader,
    const unsigned char *input,
    size_t input_length,
    size_t *consumed,
    oc_ws_reader_event *event,
    oc_ws_frame *control)
{
    size_t pos = 0U;
    size_t available;
    size_t header;
    size_t take;
    unsigned long length;
    unsigned int opcode;
    const unsigned char *bytes;
    if (consumed != NULL) *consumed = 0U;
    if (event != NULL) *event = OC_WS_READER_NONE;
    if (reader == NULL || consumed == NULL || event == NULL || control == NULL ||
        (input == NULL && input_length != 0U)) return OC_WS_INVALID;
    for (;;) {
        available = input_length - pos;
        if (reader->in_frame) {
            take = reader->frame_remaining < available ? (size_t)reader->frame_remaining : available;
            if (take != 0U) oc_ws_reader_store(reader, input + pos, take);
            pos += take;
            reader->frame_remaining -= (unsigned long)take;
            *consumed = pos;
            if (reader->frame_remaining != 0UL) return OC_WS_NEED_MORE;
            reader->in_frame = 0;
            if (!reader->frame_fin) continue;
            reader->in_message = 0;
            if (reader->oversized) {
                reader->message_length = 0U;
                *event = OC_WS_READER_OVERSIZED;
            } else {
                *event = OC_WS_READER_MESSAGE;
            }
            return OC_WS_OK;
        }
        if (available < 2U) return OC_WS_NEED_MORE;
        bytes = input + pos;
        if ((bytes[0] & 0x70U) != 0U || (bytes[1] & 0x80U) != 0U) return OC_WS_INVALID;
        opcode = bytes[0] & 0x0fU;
        if (opcode != OC_WS_OPCODE_CONTINUATION && !oc_ws_valid_opcode(opcode)) return OC_WS_INVALID;
        length = bytes[1] & 0x7fU;
        header = 2U;
        if (opcode >= 8U) {
            if ((bytes[0] & 0x80U) == 0U || length > OC_WS_CONTROL_MAX_PAYLOAD) return OC_WS_INVALID;
            if ((size_t)length > available - header) return OC_WS_NEED_MORE;
            control->opcode = opcode;
            control->payload = bytes + header;
            control->payload_length = (size_t)length;
            control->frame_length = header + (size_t)length;
            *consumed = pos + control->frame_length;
            *event = OC_WS_READER_CONTROL;
            return OC_WS_OK;
        }
        if (length == 126U) {
            if (available < 4U) return OC_WS_NEED_MORE;
            length = ((unsigned long)bytes[2] << 8) | (unsigned long)bytes[3];
            if (length < 126UL) return OC_WS_INVALID;
            header = 4U;
        } else if (length == 127U) {
            /* 64-bit length without a 64-bit type: bytes 2..5 are the high word, 6..9 the low word. */
            if (available < 10U) return OC_WS_NEED_MORE;
            if ((bytes[2] & 0x80U) != 0U) return OC_WS_INVALID;
            if ((bytes[2] | bytes[3] | bytes[4] | bytes[5]) != 0) return OC_WS_TOO_LARGE;
            length = ((unsigned long)bytes[6] << 24) | ((unsigned long)bytes[7] << 16) |
                ((unsigned long)bytes[8] << 8) | (unsigned long)bytes[9];
            if (length < 65536UL) return OC_WS_INVALID;
            header = 10U;
        }
        if (opcode == OC_WS_OPCODE_CONTINUATION) {
            if (!reader->in_message) return OC_WS_INVALID;
        } else {
            if (reader->in_message) return OC_WS_INVALID;
            reader->in_message = 1;
            reader->oversized = 0;
            reader->message_opcode = opcode;
            reader->message_length = 0U;
        }
        pos += header;
        *consumed = pos;
        reader->in_frame = 1;
        reader->frame_fin = (bytes[0] & 0x80U) != 0U;
        reader->frame_remaining = length;
    }
}

oc_ws_result oc_ws_generate_mask(const oc_random_source *source, unsigned char mask[4])
{
    oc_random_result filled;
    if (mask == NULL) return OC_WS_INVALID;
    filled = oc_random_fill(source, mask, 4U);
    if (filled == OC_RANDOM_INVALID_ARGUMENT) return OC_WS_INVALID;
    if (filled != OC_RANDOM_OK) return OC_WS_RANDOM_FAILED;
    return OC_WS_OK;
}

/* RFC 6455 section 7.4: codes allowed on the wire. 1004-1006 and 1015 are reserved. */
static int oc_ws_valid_close_code(unsigned int code)
{
    if (code >= 1000U && code <= 1003U) return 1;
    if (code >= 1007U && code <= 1014U) return 1;
    return code >= 3000U && code <= 4999U;
}

static oc_ws_result oc_ws_build_masked(
    oc_ws_session *session,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    unsigned char mask[4];
    oc_ws_result result;
    result = oc_ws_generate_mask(&session->random, mask);
    if (result != OC_WS_OK) return result;
    return oc_ws_build_client_frame(opcode, payload, payload_length, mask, output, output_capacity, output_length);
}

void oc_ws_session_init(oc_ws_session *session, const oc_random_source *random)
{
    if (session == NULL) return;
    memset(session, 0, sizeof(*session));
    if (random != NULL) session->random = *random;
}

int oc_ws_session_closed(const oc_ws_session *session)
{
    return session != NULL && (session->close_sent || session->close_received);
}

oc_ws_result oc_ws_session_handle_frame(
    oc_ws_session *session,
    const oc_ws_frame *frame,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    unsigned char code_bytes[2];
    unsigned int code;
    oc_ws_result result;
    if (session == NULL || frame == NULL || output_length == NULL) return OC_WS_INVALID;
    *output_length = 0U;
    if (!oc_ws_valid_opcode(frame->opcode) || (frame->payload == NULL && frame->payload_length != 0U)) return OC_WS_INVALID;
    if (frame->opcode >= 8U && frame->payload_length > OC_WS_CONTROL_MAX_PAYLOAD) return OC_WS_INVALID;
    if (oc_ws_session_closed(session)) return OC_WS_CLOSED;
    switch (frame->opcode) {
    case OC_WS_OPCODE_PING:
        return oc_ws_build_masked(session, OC_WS_OPCODE_PONG, frame->payload, frame->payload_length, output, output_capacity, output_length);
    case OC_WS_OPCODE_PONG:
        session->pong_count++;
        session->pong_length = frame->payload_length;
        if (frame->payload_length != 0U) memcpy(session->pong_payload, frame->payload, frame->payload_length);
        return OC_WS_OK;
    case OC_WS_OPCODE_CLOSE:
        /* A reason text after the code is accepted without UTF-8 validation. */
        if (frame->payload_length == 1U) return OC_WS_INVALID;
        code = OC_WS_CLOSE_NO_STATUS;
        code_bytes[0] = 0U;
        code_bytes[1] = 0U;
        if (frame->payload_length >= 2U) {
            code = ((unsigned int)frame->payload[0] << 8) | (unsigned int)frame->payload[1];
            if (!oc_ws_valid_close_code(code)) return OC_WS_INVALID;
            code_bytes[0] = frame->payload[0];
            code_bytes[1] = frame->payload[1];
        }
        /* State changes only after the reply exists, so a too-small buffer can be retried. */
        result = oc_ws_build_masked(
            session, OC_WS_OPCODE_CLOSE, code_bytes, frame->payload_length >= 2U ? 2U : 0U, output, output_capacity, output_length);
        if (result != OC_WS_OK) {
            *output_length = 0U;
            return result;
        }
        session->close_received = 1;
        session->close_sent = 1;
        session->close_code = code;
        return OC_WS_OK;
    default:
        return OC_WS_OK;
    }
}

oc_ws_result oc_ws_session_close(
    oc_ws_session *session,
    unsigned int code,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    unsigned char code_bytes[2];
    oc_ws_result result;
    if (session == NULL || output_length == NULL) return OC_WS_INVALID;
    *output_length = 0U;
    if (!oc_ws_valid_close_code(code)) return OC_WS_INVALID;
    if (oc_ws_session_closed(session)) return OC_WS_CLOSED;
    code_bytes[0] = (unsigned char)((code >> 8) & 0xffU);
    code_bytes[1] = (unsigned char)(code & 0xffU);
    result = oc_ws_build_masked(session, OC_WS_OPCODE_CLOSE, code_bytes, 2U, output, output_capacity, output_length);
    if (result != OC_WS_OK) {
        *output_length = 0U;
        return result;
    }
    session->close_sent = 1;
    session->close_code = code;
    return OC_WS_OK;
}
