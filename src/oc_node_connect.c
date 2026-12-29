#include <string.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_connect.h"

#define OC_NODE_COMMANDS_JSON "[\"device.info\",\"device.status\",\"fs.listDir\",\"fs.readFile\",\"fs.writeFile\",\"fs.mkdir\",\"fs.rename\",\"fs.delete\",\"system.which\",\"system.run.prepare\",\"system.run\",\"screen.snapshot\",\"fs.hash\",\"app.update\"]"
#define OC_NODE_HELLO_AUTH_TOKEN_CAPACITY 128U
#define OC_NODE_HELLO_MAX_DEPTH 32U

#define OC_NODE_STRINGIFY_INNER(value) #value
#define OC_NODE_STRINGIFY(value) OC_NODE_STRINGIFY_INNER(value)

#ifdef OC_NODE_CLIENT_ID_TOKEN
#define OC_NODE_CLIENT_ID OC_NODE_STRINGIFY(OC_NODE_CLIENT_ID_TOKEN)
#else
#define OC_NODE_CLIENT_ID "openclaw-amiga"
#endif

static int required_text(const char *value)
{
    return value != NULL && value[0] != '\0';
}

static int decimal_text(const char *value)
{
    size_t length;
    if (!required_text(value)) return 0;
    length = strlen(value);
    if (length > 16U || (length > 1U && value[0] == '0')) return 0;
    while (*value != '\0') {
        if (*value < '0' || *value > '9') return 0;
        value++;
    }
    return 1;
}

static void wipe(void *secret, size_t length)
{
    volatile unsigned char *bytes;
    size_t i;
    bytes = (volatile unsigned char *)secret;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

static const char *auth_field(oc_node_auth_kind kind)
{
    if (kind == OC_NODE_AUTH_SHARED_TOKEN) return "token";
    if (kind == OC_NODE_AUTH_BOOTSTRAP_TOKEN) return "bootstrapToken";
    if (kind == OC_NODE_AUTH_DEVICE_TOKEN) return "deviceToken";
    return NULL;
}

oc_result oc_node_connect_build_request(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    oc_node_auth_kind auth_kind,
    const char *auth_token)
{
    char device_id[OC_IDENTITY_DEVICE_ID_CAPACITY];
    char public_key[OC_IDENTITY_PUBLIC_BASE64URL_CAPACITY];
    char signature_text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    char payload[OC_NODE_AUTH_PAYLOAD_CAPACITY];
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES];
    const char *field;
    oc_buffer buffer;
    field = auth_field(auth_kind);
    if (output == NULL || identity == NULL || !required_text(nonce) || !decimal_text(timestamp_ms) ||
        !required_text(request_id) || !required_text(client_version) || !required_text(display_name) ||
        field == NULL || !required_text(auth_token)) return OC_INVALID_ARGUMENT;
    if (oc_identity_device_id(identity, device_id, sizeof(device_id)) != OC_IDENTITY_OK ||
        oc_identity_public_base64url(identity, public_key, sizeof(public_key)) != OC_IDENTITY_OK)
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, payload, sizeof(payload));
    oc_buffer_append_text(&buffer, "v3|");
    oc_buffer_append_text(&buffer, device_id);
    oc_buffer_append_text(&buffer, "|" OC_NODE_CLIENT_ID "|node|node||");
    oc_buffer_append_text(&buffer, timestamp_ms);
    oc_buffer_append_char(&buffer, '|');
    oc_buffer_append_text(&buffer, auth_token);
    oc_buffer_append_char(&buffer, '|');
    oc_buffer_append_text(&buffer, nonce);
    oc_buffer_append_text(&buffer, "|amigaos|amiga");
    if (!oc_buffer_finish(&buffer)) {
        wipe(payload, sizeof(payload));
        return OC_BUFFER_TOO_SMALL;
    }
    if (oc_identity_sign(identity, (const unsigned char *)payload, strlen(payload), signature) != OC_IDENTITY_OK ||
        oc_identity_signature_base64url(signature, signature_text, sizeof(signature_text)) != OC_IDENTITY_OK) {
        wipe(payload, sizeof(payload));
        wipe(signature, sizeof(signature));
        return OC_INVALID_ARGUMENT;
    }
    wipe(payload, sizeof(payload));
    wipe(signature, sizeof(signature));
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"connect\",\"params\":{\"minProtocol\":4,\"maxProtocol\":4,\"client\":{\"id\":\"" OC_NODE_CLIENT_ID "\",\"displayName\":");
    oc_buffer_append_json_string(&buffer, display_name);
    oc_buffer_append_text(&buffer, ",\"version\":");
    oc_buffer_append_json_string(&buffer, client_version);
    oc_buffer_append_text(&buffer, ",\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"mode\":\"node\",\"instanceId\":");
    oc_buffer_append_json_string(&buffer, device_id);
    oc_buffer_append_text(&buffer, "},\"caps\":[\"file\",\"system\",\"screen\"],\"commands\":" OC_NODE_COMMANDS_JSON ",\"permissions\":{},\"role\":\"node\",\"scopes\":[],\"auth\":{");
    oc_buffer_append_json_string(&buffer, field);
    oc_buffer_append_char(&buffer, ':');
    oc_buffer_append_json_string(&buffer, auth_token);
    oc_buffer_append_text(&buffer, "},\"device\":{\"id\":");
    oc_buffer_append_json_string(&buffer, device_id);
    oc_buffer_append_text(&buffer, ",\"publicKey\":");
    oc_buffer_append_json_string(&buffer, public_key);
    oc_buffer_append_text(&buffer, ",\"signature\":");
    oc_buffer_append_json_string(&buffer, signature_text);
    oc_buffer_append_text(&buffer, ",\"signedAt\":");
    oc_buffer_append_text(&buffer, timestamp_ms);
    oc_buffer_append_text(&buffer, ",\"nonce\":");
    oc_buffer_append_json_string(&buffer, nonce);
    oc_buffer_append_text(&buffer, "}}}");
    wipe(signature_text, sizeof(signature_text));
    return oc_buffer_finish(&buffer) ? OC_OK : OC_BUFFER_TOO_SMALL;
}

/* Copies one small JSON string value found by oc_json_find_member. */
static int member_string(const char *value, size_t value_length, char *text, size_t capacity)
{
    oc_json_token token[1];
    unsigned int count;
    return oc_json_parse(value, value_length, token, 1U, 1U, &count) == OC_JSON_OK &&
        count == 1U && token[0].type == OC_JSON_STRING &&
        oc_json_copy_string(value, &token[0], text, capacity) == OC_JSON_OK;
}

/*
 * hello-ok carries the Gateway snapshot (presence, health, features), which
 * grows with every connected client. Only type and auth are needed here, so
 * the frame is walked token-free and only the small auth object is tokenized;
 * a larger snapshot must never turn a valid login into a rejection.
 */
oc_result oc_node_connect_parse_hello_auth(
    const char *json,
    size_t json_length,
    oc_node_hello_auth *hello_auth)
{
    oc_json_token tokens[OC_NODE_HELLO_AUTH_TOKEN_CAPACITY];
    unsigned int count;
    unsigned int auth;
    unsigned int token;
    unsigned int value;
    const char *root;
    size_t root_length;
    const char *member;
    size_t member_length;
    char text[16];
    oc_json_result result;
    if (json == NULL || hello_auth == NULL) return OC_INVALID_ARGUMENT;
    hello_auth->device_token[0] = '\0';
    hello_auth->has_device_token = 0;
    root = json;
    root_length = json_length;
    result = oc_json_find_member(json, json_length, "ok", OC_NODE_HELLO_MAX_DEPTH, &member, &member_length);
    if (result == OC_JSON_OK && !(member_length == 4U && memcmp(member, "true", 4U) == 0))
        return OC_INVALID_ARGUMENT;
    if (result != OC_JSON_OK && result != OC_JSON_NOT_FOUND) return OC_INVALID_ARGUMENT;
    result = oc_json_find_member(json, json_length, "payload", OC_NODE_HELLO_MAX_DEPTH, &member, &member_length);
    if (result == OC_JSON_OK) {
        root = member;
        root_length = member_length;
    } else if (result != OC_JSON_NOT_FOUND) {
        return OC_INVALID_ARGUMENT;
    }
    if (oc_json_find_member(root, root_length, "type", OC_NODE_HELLO_MAX_DEPTH, &member, &member_length) != OC_JSON_OK ||
        !member_string(member, member_length, text, sizeof(text)) ||
        strcmp(text, "hello-ok") != 0 ||
        oc_json_find_member(root, root_length, "auth", OC_NODE_HELLO_MAX_DEPTH, &member, &member_length) != OC_JSON_OK ||
        oc_json_parse(member, member_length, tokens, OC_NODE_HELLO_AUTH_TOKEN_CAPACITY, 4U, &count) != OC_JSON_OK ||
        count == 0U || tokens[0].type != OC_JSON_OBJECT) return OC_INVALID_ARGUMENT;
    json = member;
    auth = 0U;
    if (oc_json_object_get(json, tokens, count, auth, "role", &value) != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[value], text, sizeof(text)) != OC_JSON_OK ||
        strcmp(text, "node") != 0) return OC_INVALID_ARGUMENT;
    result = oc_json_object_get(json, tokens, count, auth, "deviceToken", &token);
    if (result == OC_JSON_NOT_FOUND) return OC_OK;
    if (result != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[token], hello_auth->device_token,
            sizeof(hello_auth->device_token)) != OC_JSON_OK ||
        hello_auth->device_token[0] == '\0') return OC_INVALID_ARGUMENT;
    hello_auth->has_device_token = 1;
    return OC_OK;
}

oc_node_hello_step oc_node_connect_hello_step(
    int device_record,
    const char *stored_token,
    const oc_node_hello_auth *hello_auth)
{
    if (hello_auth == NULL) return OC_NODE_HELLO_REJECT;
    if (!device_record) return hello_auth->has_device_token ? OC_NODE_HELLO_STORE : OC_NODE_HELLO_REJECT;
    if (!hello_auth->has_device_token) return OC_NODE_HELLO_KEEP;
    if (stored_token == NULL) return OC_NODE_HELLO_REJECT;
    return strcmp(stored_token, hello_auth->device_token) == 0 ? OC_NODE_HELLO_KEEP
                                                               : OC_NODE_HELLO_ROTATE;
}
