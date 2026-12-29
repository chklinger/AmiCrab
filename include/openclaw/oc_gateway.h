#ifndef OPENCLAW_OC_GATEWAY_H
#define OPENCLAW_OC_GATEWAY_H

#include <stddef.h>

#include "openclaw/oc_json.h"

#define OC_PROTOCOL_VERSION 4
#ifndef OC_CLIENT_ID_TOKEN
#define OC_CLIENT_ID_TOKEN openclaw-amiga
#endif
#define OC_GATEWAY_STRINGIFY_INNER(value) #value
#define OC_GATEWAY_STRINGIFY(value) OC_GATEWAY_STRINGIFY_INNER(value)
#define OC_CLIENT_ID OC_GATEWAY_STRINGIFY(OC_CLIENT_ID_TOKEN)
#define OC_CLIENT_MODE "ui"
#define OC_CLIENT_PLATFORM "amigaos"
#define OC_CLIENT_DEVICE_FAMILY "amiga"
#define OC_DEVICE_ROLE "operator"
#define OC_DEVICE_SCOPES_CSV "operator.read,operator.write"
#define OC_DEVICE_SCOPES_JSON "[\"operator.read\",\"operator.write\"]"

typedef enum oc_result {
    OC_OK = 0,
    OC_INVALID_ARGUMENT = 1,
    OC_BUFFER_TOO_SMALL = 2,
    OC_INVALID_STATE = 3,
    OC_SEQUENCE_GAP = 4
} oc_result;

typedef enum oc_gateway_state {
    OC_GATEWAY_DISCONNECTED = 0,
    OC_GATEWAY_WAIT_CHALLENGE = 1,
    OC_GATEWAY_CONNECTING = 2,
    OC_GATEWAY_READY = 3,
    OC_GATEWAY_BACKOFF = 4
} oc_gateway_state;

typedef struct oc_gateway {
    oc_gateway_state state;
    unsigned long next_request_id;
    unsigned long last_event_sequence;
    int has_event_sequence;
} oc_gateway;

typedef struct oc_connect_request {
    const char *request_id;
    const char *client_version;
    const char *auth_token;
    const char *device_id;
    const char *public_key;
    const char *signature;
    const char *signed_at_ms;
    const char *nonce;
    /* Optional UTF-8 client.deviceLabel; negotiated via connect.challenge. */
    const char *display_name;
} oc_connect_request;

typedef enum oc_gateway_frame_kind {
    OC_GATEWAY_FRAME_UNKNOWN = 0,
    OC_GATEWAY_FRAME_RESPONSE = 1,
    OC_GATEWAY_FRAME_EVENT = 2
} oc_gateway_frame_kind;

#define OC_GATEWAY_FRAME_TEXT_CAPACITY 96

typedef struct oc_gateway_frame {
    oc_gateway_frame_kind kind;
    char id[OC_GATEWAY_FRAME_TEXT_CAPACITY];
    char event[OC_GATEWAY_FRAME_TEXT_CAPACITY];
    char nonce[OC_GATEWAY_FRAME_TEXT_CAPACITY];
    char timestamp_ms[OC_GATEWAY_FRAME_TEXT_CAPACITY];
    int supports_device_label;
    int response_ok;
    int has_sequence;
    unsigned long sequence;
} oc_gateway_frame;

void oc_gateway_init(oc_gateway *gateway);
oc_result oc_gateway_socket_opened(oc_gateway *gateway);
oc_result oc_gateway_challenge_received(oc_gateway *gateway);
oc_result oc_gateway_hello_received(oc_gateway *gateway);
oc_result oc_gateway_accept_event_sequence(oc_gateway *gateway, unsigned long sequence);

oc_result oc_build_device_auth_payload_v3(
    char *output,
    size_t output_capacity,
    const char *device_id,
    const char *scopes,
    const char *signed_at_ms,
    const char *token,
    const char *nonce);

oc_result oc_build_connect_request(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request);

oc_result oc_build_connect_request_with_auth_field(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request,
    const char *auth_field);

/* The same with an explicit scopes array (a JSON array; the terminal
 * connection asks for operator.admin besides read and write, 1.0.17). */
oc_result oc_build_connect_request_scoped(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request,
    const char *auth_field,
    const char *scopes_json);

oc_result oc_build_chat_send_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key);

/*
 * The start of a chat.send request that carries one PNG: everything up to
 * and including the opening quote of the attachment's base64 "content".
 * The base64 text and OC_CHAT_ATTACH_TAIL follow (oc_chat_attach.h). The
 * message may be empty: the picture alone is sent. width and height are
 * the picture's size in pixels.
 */
oc_result oc_build_chat_send_attachment_head(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key,
    const char *file_name,
    unsigned long width,
    unsigned long height);

/*
 * One attachment of a chat.send request (oc_build_chat_send_pictures): a
 * screenshot (file 0: "type":"image", image/png, width and height) or,
 * since 0.9.35, a file (file 1: "type":"file", mime_type, "origin":"file"
 * and its size_bytes; width and height are not sent).
 */
typedef struct oc_chat_send_picture {
    const char *file_name;
    unsigned long width;
    unsigned long height;
    int file;
    const char *mime_type;
    unsigned long size_bytes;
} oc_chat_send_picture;

/*
 * The text of a chat.send request that carries `count` attachments (1 to 4) in
 * this order, with cuts[i] the offset where picture i's base64 content
 * goes (oc_chat_attach_stream_init_many): the request up to the first
 * "content":", every next picture's head, and OC_CHAT_ATTACH_TAIL. *length
 * gets the text's length. The message may be empty. For one picture the
 * text is the attachment head followed by the tail.
 */
oc_result oc_build_chat_send_pictures(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key,
    const oc_chat_send_picture *pictures,
    unsigned int count,
    size_t *cuts,
    size_t *length);

oc_result oc_decode_gateway_frame(
    const char *json,
    size_t json_length,
    oc_gateway_frame *frame);

oc_result oc_decode_gateway_frame_with_tokens(
    const char *json,
    size_t json_length,
    oc_gateway_frame *frame,
    oc_json_token *tokens,
    unsigned int token_capacity);

#endif
