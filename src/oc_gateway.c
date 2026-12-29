#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_json.h"

static oc_result oc_buffer_result(oc_buffer *buffer)
{
    return oc_buffer_finish(buffer) ? OC_OK : OC_BUFFER_TOO_SMALL;
}

static int oc_required_text(const char *value)
{
    return value != NULL && value[0] != '\0';
}

static int oc_decimal_text(const char *value)
{
    size_t length;
    if (!oc_required_text(value)) {
        return 0;
    }
    length = strlen(value);
    if (length > 16U || (length > 1U && value[0] == '0')) return 0;
    while (*value != '\0') {
        if (*value < '0' || *value > '9') {
            return 0;
        }
        value++;
    }
    return 1;
}

void oc_gateway_init(oc_gateway *gateway)
{
    if (gateway == NULL) {
        return;
    }
    gateway->state = OC_GATEWAY_DISCONNECTED;
    gateway->next_request_id = 1UL;
    gateway->last_event_sequence = 0UL;
    gateway->has_event_sequence = 0;
}

oc_result oc_gateway_socket_opened(oc_gateway *gateway)
{
    if (gateway == NULL || gateway->state != OC_GATEWAY_DISCONNECTED) {
        return OC_INVALID_STATE;
    }
    gateway->state = OC_GATEWAY_WAIT_CHALLENGE;
    gateway->has_event_sequence = 0;
    return OC_OK;
}

oc_result oc_gateway_challenge_received(oc_gateway *gateway)
{
    if (gateway == NULL || gateway->state != OC_GATEWAY_WAIT_CHALLENGE) {
        return OC_INVALID_STATE;
    }
    gateway->state = OC_GATEWAY_CONNECTING;
    return OC_OK;
}

oc_result oc_gateway_hello_received(oc_gateway *gateway)
{
    if (gateway == NULL || gateway->state != OC_GATEWAY_CONNECTING) {
        return OC_INVALID_STATE;
    }
    gateway->state = OC_GATEWAY_READY;
    return OC_OK;
}

oc_result oc_gateway_accept_event_sequence(oc_gateway *gateway, unsigned long sequence)
{
    if (gateway == NULL || gateway->state != OC_GATEWAY_READY) {
        return OC_INVALID_STATE;
    }
    if (gateway->has_event_sequence && sequence != gateway->last_event_sequence + 1UL) {
        gateway->state = OC_GATEWAY_BACKOFF;
        return OC_SEQUENCE_GAP;
    }
    gateway->last_event_sequence = sequence;
    gateway->has_event_sequence = 1;
    return OC_OK;
}

oc_result oc_build_device_auth_payload_v3(
    char *output,
    size_t output_capacity,
    const char *device_id,
    const char *scopes,
    const char *signed_at_ms,
    const char *token,
    const char *nonce)
{
    oc_buffer buffer;

    if (!oc_required_text(device_id) || scopes == NULL || !oc_decimal_text(signed_at_ms) ||
        token == NULL || !oc_required_text(nonce)) {
        return OC_INVALID_ARGUMENT;
    }
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "v3|");
    oc_buffer_append_text(&buffer, device_id);
    oc_buffer_append_text(&buffer, "|" OC_CLIENT_ID "|" OC_CLIENT_MODE "|" OC_DEVICE_ROLE "|");
    oc_buffer_append_text(&buffer, scopes);
    oc_buffer_append_char(&buffer, '|');
    oc_buffer_append_text(&buffer, signed_at_ms);
    oc_buffer_append_char(&buffer, '|');
    oc_buffer_append_text(&buffer, token);
    oc_buffer_append_char(&buffer, '|');
    oc_buffer_append_text(&buffer, nonce);
    oc_buffer_append_text(&buffer, "|" OC_CLIENT_PLATFORM "|" OC_CLIENT_DEVICE_FAMILY);
    return oc_buffer_result(&buffer);
}

oc_result oc_build_connect_request(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request)
{
    return oc_build_connect_request_with_auth_field(
        output, output_capacity, request, "token");
}

oc_result oc_build_connect_request_with_auth_field(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request,
    const char *auth_field)
{
    return oc_build_connect_request_scoped(output, output_capacity, request, auth_field,
        OC_DEVICE_SCOPES_JSON);
}

oc_result oc_build_connect_request_scoped(
    char *output,
    size_t output_capacity,
    const oc_connect_request *request,
    const char *auth_field,
    const char *scopes_json)
{
    oc_buffer buffer;

    if (scopes_json == NULL || scopes_json[0] != '[') return OC_INVALID_ARGUMENT;
    if (request == NULL || !oc_required_text(request->request_id) ||
        !oc_required_text(request->client_version) || request->auth_token == NULL ||
        !oc_required_text(request->device_id) || !oc_required_text(request->public_key) ||
        !oc_required_text(request->signature) || !oc_decimal_text(request->signed_at_ms) ||
        !oc_required_text(request->nonce) ||
        (strcmp(auth_field, "token") != 0 && strcmp(auth_field, "deviceToken") != 0 &&
         strcmp(auth_field, "bootstrapToken") != 0)) {
        return OC_INVALID_ARGUMENT;
    }
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request->request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"connect\",\"params\":{\"minProtocol\":4,\"maxProtocol\":4,\"client\":{\"id\":\"" OC_CLIENT_ID "\",\"displayName\":\"OpenClaw Amiga\"");
    if (request->display_name != NULL && request->display_name[0] != '\0') {
        oc_buffer_append_text(&buffer, ",\"deviceLabel\":");
        oc_buffer_append_json_string(&buffer, request->display_name);
    }
    oc_buffer_append_text(&buffer, ",\"version\":");
    oc_buffer_append_json_string(&buffer, request->client_version);
    oc_buffer_append_text(&buffer, ",\"platform\":\"" OC_CLIENT_PLATFORM "\",\"deviceFamily\":\"" OC_CLIENT_DEVICE_FAMILY "\",\"mode\":\"" OC_CLIENT_MODE "\"},\"caps\":[],\"role\":\"" OC_DEVICE_ROLE "\",\"scopes\":");
    oc_buffer_append_text(&buffer, scopes_json);
    oc_buffer_append_text(&buffer, ",\"auth\":{");
    oc_buffer_append_json_string(&buffer, auth_field);
    oc_buffer_append_char(&buffer, ':');
    oc_buffer_append_json_string(&buffer, request->auth_token);
    oc_buffer_append_text(&buffer, "},\"device\":{\"id\":");
    oc_buffer_append_json_string(&buffer, request->device_id);
    oc_buffer_append_text(&buffer, ",\"publicKey\":");
    oc_buffer_append_json_string(&buffer, request->public_key);
    oc_buffer_append_text(&buffer, ",\"signature\":");
    oc_buffer_append_json_string(&buffer, request->signature);
    oc_buffer_append_text(&buffer, ",\"signedAt\":");
    oc_buffer_append_text(&buffer, request->signed_at_ms);
    oc_buffer_append_text(&buffer, ",\"nonce\":");
    oc_buffer_append_json_string(&buffer, request->nonce);
    oc_buffer_append_text(&buffer, "}}}");
    return oc_buffer_result(&buffer);
}

oc_result oc_build_chat_send_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key)
{
    oc_buffer buffer;

    if (!oc_required_text(request_id) || !oc_required_text(session_key) ||
        message == NULL || !oc_required_text(idempotency_key)) {
        return OC_INVALID_ARGUMENT;
    }
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"chat.send\",\"params\":{\"sessionKey\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"message\":");
    oc_buffer_append_json_string(&buffer, message);
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, idempotency_key);
    oc_buffer_append_text(&buffer, "}}");
    return oc_buffer_result(&buffer);
}

oc_result oc_build_chat_send_attachment_head(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *message,
    const char *idempotency_key,
    const char *file_name,
    unsigned long width,
    unsigned long height)
{
    oc_buffer buffer;

    if (!oc_required_text(request_id) || !oc_required_text(session_key) ||
        message == NULL || !oc_required_text(idempotency_key) ||
        !oc_required_text(file_name) || width == 0UL || height == 0UL) {
        return OC_INVALID_ARGUMENT;
    }
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"chat.send\",\"params\":{\"sessionKey\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"message\":");
    oc_buffer_append_json_string(&buffer, message);
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, idempotency_key);
    oc_buffer_append_text(&buffer,
        ",\"attachments\":[{\"type\":\"image\",\"mimeType\":\"image/png\",\"fileName\":");
    oc_buffer_append_json_string(&buffer, file_name);
    oc_buffer_append_text(&buffer, ",\"width\":");
    oc_buffer_append_ulong(&buffer, width);
    oc_buffer_append_text(&buffer, ",\"height\":");
    oc_buffer_append_ulong(&buffer, height);
    oc_buffer_append_text(&buffer, ",\"content\":\"");
    return oc_buffer_result(&buffer);
}

/* A file's type: "type/subtype" of RFC 6838 restricted-name characters. */
static int valid_mime_type(const char *text)
{
    size_t length;
    int slash;
    if (text == NULL || text[0] == '\0') return 0;
    slash = 0;
    for (length = 0U; text[length] != '\0'; length++) {
        char c;
        c = text[length];
        if (length >= 127U) return 0;
        if (c == '/') {
            if (slash || length == 0U || text[length + 1U] == '\0') return 0;
            slash = 1;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                       c == '.' || c == '+' || c == '-' || c == '_')) {
            return 0;
        }
    }
    return slash;
}

/* One attachment's head: {"type":"image",...,"content":" or, for a file,
 * {"type":"file","mimeType":...,"fileName":...,"origin":"file",
 * "sizeBytes":N,"content":" */
static void append_picture_head(oc_buffer *buffer, const oc_chat_send_picture *picture)
{
    if (picture->file) {
        oc_buffer_append_text(buffer, "{\"type\":\"file\",\"mimeType\":");
        oc_buffer_append_json_string(buffer, picture->mime_type);
        oc_buffer_append_text(buffer, ",\"fileName\":");
        oc_buffer_append_json_string(buffer, picture->file_name);
        oc_buffer_append_text(buffer, ",\"origin\":\"file\",\"sizeBytes\":");
        oc_buffer_append_ulong(buffer, picture->size_bytes);
        oc_buffer_append_text(buffer, ",\"content\":\"");
        return;
    }
    oc_buffer_append_text(buffer, "{\"type\":\"image\",\"mimeType\":\"image/png\",\"fileName\":");
    oc_buffer_append_json_string(buffer, picture->file_name);
    oc_buffer_append_text(buffer, ",\"width\":");
    oc_buffer_append_ulong(buffer, picture->width);
    oc_buffer_append_text(buffer, ",\"height\":");
    oc_buffer_append_ulong(buffer, picture->height);
    oc_buffer_append_text(buffer, ",\"content\":\"");
}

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
    size_t *length)
{
    oc_buffer buffer;
    oc_result result;
    unsigned int i;

    if (length != NULL) *length = 0U;
    if (!oc_required_text(request_id) || !oc_required_text(session_key) ||
        message == NULL || !oc_required_text(idempotency_key) || pictures == NULL ||
        cuts == NULL || length == NULL || count == 0U || count > 4U) {
        return OC_INVALID_ARGUMENT;
    }
    for (i = 0U; i < count; i++)
        if (!oc_required_text(pictures[i].file_name) ||
            (pictures[i].file ? (!valid_mime_type(pictures[i].mime_type) || pictures[i].size_bytes == 0UL)
                              : (pictures[i].width == 0UL || pictures[i].height == 0UL)))
            return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"chat.send\",\"params\":{\"sessionKey\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"message\":");
    oc_buffer_append_json_string(&buffer, message);
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, idempotency_key);
    oc_buffer_append_text(&buffer, ",\"attachments\":[");
    for (i = 0U; i < count; i++) {
        /* The previous picture's content ends here. */
        if (i != 0U) oc_buffer_append_text(&buffer, "\"},");
        append_picture_head(&buffer, &pictures[i]);
        cuts[i] = buffer.length;
    }
    oc_buffer_append_text(&buffer, "\"}]}}");
    result = oc_buffer_result(&buffer);
    if (result == OC_OK) *length = buffer.length;
    return result;
}

static oc_result oc_gateway_copy_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object,
    const char *key,
    char *output,
    size_t capacity,
    int required)
{
    unsigned int value;
    oc_json_result result;
    result = oc_json_object_get(json, tokens, token_count, object, key, &value);
    if (result == OC_JSON_NOT_FOUND && !required) {
        output[0] = '\0';
        return OC_OK;
    }
    if (result != OC_JSON_OK || oc_json_copy_string(json, &tokens[value], output, capacity) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

oc_result oc_decode_gateway_frame_with_tokens(
    const char *json,
    size_t json_length,
    oc_gateway_frame *frame,
    oc_json_token *tokens,
    unsigned int token_capacity)
{
    unsigned int count;
    unsigned int type;
    unsigned int value;
    unsigned int payload;
    oc_json_result json_result;
    char frame_type[8];
    if (json == NULL || frame == NULL || tokens == NULL || token_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    memset(frame, 0, sizeof(*frame));
    json_result = oc_json_parse(json, json_length, tokens, token_capacity, 12U, &count);
    if (json_result != OC_JSON_OK || tokens[0].type != OC_JSON_OBJECT) return OC_INVALID_ARGUMENT;
    if (oc_json_object_get(json, tokens, count, 0U, "type", &type) != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[type], frame_type, sizeof(frame_type)) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    if (strcmp(frame_type, "res") == 0) {
        frame->kind = OC_GATEWAY_FRAME_RESPONSE;
        if (oc_gateway_copy_field(json, tokens, count, 0U, "id", frame->id, sizeof(frame->id), 1) != OC_OK)
            return OC_INVALID_ARGUMENT;
        if (oc_json_object_get(json, tokens, count, 0U, "ok", &value) != OC_JSON_OK ||
            tokens[value].type != OC_JSON_PRIMITIVE) return OC_INVALID_ARGUMENT;
        if (oc_json_token_equals(json, &tokens[value], "true")) frame->response_ok = 1;
        else if (oc_json_token_equals(json, &tokens[value], "false")) frame->response_ok = 0;
        else return OC_INVALID_ARGUMENT;
        return OC_OK;
    }
    if (strcmp(frame_type, "event") != 0) return OC_INVALID_ARGUMENT;
    frame->kind = OC_GATEWAY_FRAME_EVENT;
    if (oc_gateway_copy_field(json, tokens, count, 0U, "event", frame->event, sizeof(frame->event), 1) != OC_OK)
        return OC_INVALID_ARGUMENT;
    json_result = oc_json_object_get(json, tokens, count, 0U, "seq", &value);
    if (json_result == OC_JSON_OK) {
        if (oc_json_get_ulong(json, &tokens[value], &frame->sequence) != OC_JSON_OK) return OC_INVALID_ARGUMENT;
        frame->has_sequence = 1;
    } else if (json_result != OC_JSON_NOT_FOUND) {
        return OC_INVALID_ARGUMENT;
    }
    if (strcmp(frame->event, "connect.challenge") == 0) {
        if (oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
            tokens[payload].type != OC_JSON_OBJECT) return OC_INVALID_ARGUMENT;
        if (oc_gateway_copy_field(json, tokens, count, payload, "nonce", frame->nonce, sizeof(frame->nonce), 1) != OC_OK)
            return OC_INVALID_ARGUMENT;
        if (oc_json_object_get(json, tokens, count, payload, "ts", &value) != OC_JSON_OK)
            return OC_INVALID_ARGUMENT;
        if (tokens[value].type == OC_JSON_STRING) {
            if (oc_json_copy_string(json, &tokens[value], frame->timestamp_ms, sizeof(frame->timestamp_ms)) != OC_JSON_OK)
                return OC_INVALID_ARGUMENT;
        } else if (tokens[value].type == OC_JSON_PRIMITIVE) {
            int length;
            length = tokens[value].end - tokens[value].start;
            if (length <= 0 || (size_t)length >= sizeof(frame->timestamp_ms)) return OC_INVALID_ARGUMENT;
            memcpy(frame->timestamp_ms, json + tokens[value].start, (size_t)length);
            frame->timestamp_ms[length] = '\0';
        } else return OC_INVALID_ARGUMENT;
        if (!oc_decimal_text(frame->timestamp_ms)) return OC_INVALID_ARGUMENT;
        if (oc_json_object_get(json, tokens, count, payload, "capabilities", &value) == OC_JSON_OK &&
            tokens[value].type == OC_JSON_ARRAY) {
            unsigned int index;
            unsigned int item;
            for (index = 0U; oc_json_array_get(tokens, count, value, index, &item) == OC_JSON_OK; index++) {
                if (tokens[item].type == OC_JSON_STRING &&
                    oc_json_token_equals(json, &tokens[item], "chat-device-label-v1")) {
                    frame->supports_device_label = 1;
                    break;
                }
            }
        }
    }
    return OC_OK;
}

oc_result oc_decode_gateway_frame(const char *json, size_t json_length, oc_gateway_frame *frame)
{
    oc_json_token tokens[1024];
    return oc_decode_gateway_frame_with_tokens(json, json_length, frame, tokens, 1024U);
}
