#include <string.h>

#include "openclaw/oc_connect_auth.h"
#include "openclaw/oc_json.h"

#define OC_CONNECT_HELLO_TOKEN_CAPACITY 1024U

/* Mirrors the canonical decimal rule enforced by the payload builder so the
   argument check happens before any key material is touched. */
static int oc_connect_auth_decimal_text(const char *value)
{
    size_t length;
    if (value == NULL || value[0] == '\0') return 0;
    length = strlen(value);
    if (length > 16U || (length > 1U && value[0] == '0')) return 0;
    while (*value != '\0') {
        if (*value < '0' || *value > '9') return 0;
        value++;
    }
    return 1;
}

/* Volatile store keeps the clear from being optimized away under C89. */
static void oc_connect_auth_wipe(void *secret, size_t size)
{
    volatile unsigned char *bytes = (volatile unsigned char *)secret;
    size_t i;
    for (i = 0U; i < size; i++) bytes[i] = 0U;
}

oc_result oc_connect_auth_build_request(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *auth_token)
{
    return oc_connect_auth_build_request_with_field(output, output_capacity,
        identity, nonce, timestamp_ms, request_id, client_version, NULL, "token", auth_token);
}

oc_result oc_connect_auth_build_request_with_field(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    const char *auth_field,
    const char *auth_token)
{
    return oc_connect_auth_build_request_scoped(output, output_capacity, identity, nonce,
        timestamp_ms, request_id, client_version, display_name, auth_field, auth_token,
        OC_DEVICE_SCOPES_CSV, OC_DEVICE_SCOPES_JSON);
}

oc_result oc_connect_auth_build_request_scoped(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    const char *auth_field,
    const char *auth_token,
    const char *scopes_csv,
    const char *scopes_json)
{
    char device_id[OC_IDENTITY_DEVICE_ID_CAPACITY];
    char public_key[OC_IDENTITY_PUBLIC_BASE64URL_CAPACITY];
    char signature_text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    char payload[OC_CONNECT_AUTH_PAYLOAD_CAPACITY];
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES];
    oc_connect_request request;
    oc_result payload_result;
    oc_result request_result;

    if (output == NULL || identity == NULL || nonce == NULL || nonce[0] == '\0' ||
        !oc_connect_auth_decimal_text(timestamp_ms) ||
        request_id == NULL || request_id[0] == '\0' || auth_field == NULL ||
        client_version == NULL || client_version[0] == '\0' || auth_token == NULL ||
        scopes_csv == NULL || scopes_json == NULL) {
        return OC_INVALID_ARGUMENT;
    }
    if (oc_identity_device_id(identity, device_id, sizeof(device_id)) != OC_IDENTITY_OK ||
        oc_identity_public_base64url(identity, public_key, sizeof(public_key)) != OC_IDENTITY_OK) {
        return OC_INVALID_ARGUMENT;
    }
    payload_result = oc_build_device_auth_payload_v3(
        payload, sizeof(payload), device_id, scopes_csv,
        timestamp_ms, auth_token, nonce);
    if (payload_result != OC_OK) {
        oc_connect_auth_wipe(payload, sizeof(payload));
        return payload_result;
    }
    if (oc_identity_sign(identity, (const unsigned char *)payload, strlen(payload),
            signature) != OC_IDENTITY_OK ||
        oc_identity_signature_base64url(signature, signature_text,
            sizeof(signature_text)) != OC_IDENTITY_OK) {
        oc_connect_auth_wipe(payload, sizeof(payload));
        oc_connect_auth_wipe(signature, sizeof(signature));
        return OC_INVALID_ARGUMENT;
    }
    oc_connect_auth_wipe(payload, sizeof(payload));
    oc_connect_auth_wipe(signature, sizeof(signature));
    request.request_id = request_id;
    request.client_version = client_version;
    request.auth_token = auth_token;
    request.device_id = device_id;
    request.public_key = public_key;
    request.signature = signature_text;
    request.signed_at_ms = timestamp_ms;
    request.nonce = nonce;
    request.display_name = display_name;
    request_result = oc_build_connect_request_scoped(
        output, output_capacity, &request, auth_field, scopes_json);
    return request_result;
}

oc_result oc_connect_auth_parse_hello_auth_with_tokens(
    const char *json,
    size_t json_length,
    oc_connect_hello_auth *hello_auth,
    oc_json_token *tokens,
    unsigned int token_capacity)
{
    unsigned int count;
    unsigned int root;
    unsigned int payload;
    unsigned int auth;
    unsigned int token;
    unsigned int value;
    char text[16];
    oc_json_result result;
    if (json == NULL || hello_auth == NULL || tokens == NULL || token_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    hello_auth->device_token[0] = '\0';
    hello_auth->has_device_token = 0;
    if (oc_json_parse(json, json_length, tokens, token_capacity,
            12U, &count) != OC_JSON_OK || tokens[0].type != OC_JSON_OBJECT)
        return OC_INVALID_ARGUMENT;
    root = 0U;
    if (oc_json_object_get(json, tokens, count, root, "ok", &value) != OC_JSON_OK ||
        !oc_json_token_equals(json, &tokens[value], "true") ||
        oc_json_object_get(json, tokens, count, root, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT) return OC_INVALID_ARGUMENT;
    root = payload;
    if (oc_json_object_get(json, tokens, count, root, "type", &value) != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[value], text, sizeof(text)) != OC_JSON_OK ||
        strcmp(text, "hello-ok") != 0 ||
        oc_json_object_get(json, tokens, count, root, "auth", &auth) != OC_JSON_OK ||
        tokens[auth].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, auth, "role", &value) != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[value], text, sizeof(text)) != OC_JSON_OK ||
        strcmp(text, "operator") != 0) return OC_INVALID_ARGUMENT;
    result = oc_json_object_get(json, tokens, count, auth, "deviceToken", &token);
    if (result == OC_JSON_NOT_FOUND) return OC_OK;
    if (result != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[token], hello_auth->device_token,
            sizeof(hello_auth->device_token)) != OC_JSON_OK ||
        hello_auth->device_token[0] == '\0') return OC_INVALID_ARGUMENT;
    hello_auth->has_device_token = 1;
    return OC_OK;
}

oc_result oc_connect_auth_parse_hello_auth(
    const char *json,
    size_t json_length,
    oc_connect_hello_auth *hello_auth)
{
    oc_json_token tokens[OC_CONNECT_HELLO_TOKEN_CAPACITY];
    return oc_connect_auth_parse_hello_auth_with_tokens(json, json_length,
        hello_auth, tokens, OC_CONNECT_HELLO_TOKEN_CAPACITY);
}
