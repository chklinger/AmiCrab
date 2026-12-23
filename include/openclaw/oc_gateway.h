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
void oc_gateway_disconnected(oc_gateway *gateway);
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

oc_result oc_build_chat_send_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key);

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
