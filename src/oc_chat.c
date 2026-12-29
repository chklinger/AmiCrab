#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_chat.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_json.h"

#define OC_CHAT_TOKEN_CAPACITY 256U
/* History content may nest tool arguments deeply; depth is policy, not stack. */
#define OC_CHAT_HISTORY_DEPTH 32U

static int required_text(const char *text)
{
    return text != NULL && text[0] != '\0';
}

static oc_result finish_buffer(oc_buffer *buffer)
{
    return oc_buffer_finish(buffer) ? OC_OK : OC_BUFFER_TOO_SMALL;
}

static void append_uint(oc_buffer *buffer, unsigned int value)
{
    char digits[10];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (value % 10U));
        value /= 10U;
    } while (value != 0U && used < sizeof(digits));
    while (used != 0U) oc_buffer_append_char(buffer, digits[--used]);
}

static oc_result copy_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int object,
    const char *key,
    char *output,
    size_t capacity,
    int required)
{
    unsigned int value;
    oc_json_result result;
    result = oc_json_object_get(json, tokens, count, object, key, &value);
    if (result == OC_JSON_NOT_FOUND && !required) {
        output[0] = '\0';
        return OC_OK;
    }
    if (result != OC_JSON_OK ||
        oc_json_copy_string(json, &tokens[value], output, capacity) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

static oc_result copy_text_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int object,
    const char *key,
    char *output,
    size_t capacity,
    int *truncated)
{
    unsigned int value;
    int cut;
    oc_json_result result;
    result = oc_json_object_get(json, tokens, count, object, key, &value);
    output[0] = '\0';
    if (result == OC_JSON_NOT_FOUND) return OC_OK;
    if (result != OC_JSON_OK ||
        oc_json_copy_string_prefix(json, &tokens[value], output, capacity, &cut) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    if (cut) *truncated = 1;
    return OC_OK;
}

static int is_key_space(int c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int key_lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* Trimmed bounds; the alias "main" stands for "agent:main:main". */
static const char *normal_session_key(const char *key, size_t *length)
{
    size_t end;
    while (is_key_space((unsigned char)*key)) key++;
    end = strlen(key);
    while (end != 0U && is_key_space((unsigned char)key[end - 1U])) end--;
    if (end == 4U && strncmp(key, "main", 4U) == 0) {
        *length = 15U;
        return "agent:main:main";
    }
    *length = end;
    return key;
}

int oc_chat_session_keys_match(const char *left, const char *right)
{
    size_t left_length;
    size_t right_length;
    size_t i;
    if (left == NULL || right == NULL) return 0;
    left = normal_session_key(left, &left_length);
    right = normal_session_key(right, &right_length);
    if (left_length != right_length || left_length == 0U) return 0;
    for (i = 0U; i < left_length; i++) {
        if (key_lower((unsigned char)left[i]) != key_lower((unsigned char)right[i])) return 0;
    }
    return 1;
}

static void append_ulong(oc_buffer *buffer, unsigned long value)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    while (used != 0U) oc_buffer_append_char(buffer, digits[--used]);
}

oc_result oc_build_chat_history_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    unsigned int limit,
    unsigned int max_bytes)
{
    return oc_build_chat_history_page_request(output, output_capacity, request_id,
        session_key, limit, max_bytes, 0UL);
}

oc_result oc_build_chat_history_page_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    unsigned int limit,
    unsigned int max_bytes,
    unsigned long offset)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key) ||
        limit == 0U || limit > 200U || max_bytes < 1024U) return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"chat.history\",\"params\":{\"sessionKey\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"limit\":");
    append_uint(&buffer, limit);
    oc_buffer_append_text(&buffer, ",\"maxBytes\":");
    append_uint(&buffer, max_bytes);
    if (offset != 0UL) {
        oc_buffer_append_text(&buffer, ",\"offset\":");
        append_ulong(&buffer, offset);
    }
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_list_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit)
{
    return oc_build_sessions_list_page_request(output, output_capacity, request_id, limit, 0UL);
}

oc_result oc_build_sessions_list_page_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit,
    unsigned long offset)
{
    return oc_build_sessions_list_view_request(output, output_capacity, request_id,
        limit, offset, 0);
}

oc_result oc_build_sessions_list_view_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit,
    unsigned long offset,
    int archived)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || limit == 0U || limit > 200U)
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    /* Match the Mac Sessions window's unscoped roster. Compact changes only
     * the wire projection, not which sessions are selected, and keeps a
     * 64-row response within Amiga RAM. Do not infer agentId from the
     * selected key: that can filter the whole roster to zero rows. */
    oc_buffer_append_text(&buffer, ",\"method\":\"sessions.list\",\"params\":"
        "{\"includeGlobal\":true,\"includeUnknown\":true,\"rowMode\":\"compact\","
        "\"includeDerivedTitles\":true,\"limit\":");
    append_uint(&buffer, limit);
    if (offset != 0UL) {
        oc_buffer_append_text(&buffer, ",\"offset\":");
        append_ulong(&buffer, offset);
    }
    if (archived) oc_buffer_append_text(&buffer, ",\"archived\":true");
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_archive_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *session_id,
    const char *lifecycle,
    int archived)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key) ||
        !required_text(session_id))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"sessions.patch\",\"params\":{\"key\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"expectedSessionId\":");
    oc_buffer_append_json_string(&buffer, session_id);
    if (required_text(lifecycle)) {
        oc_buffer_append_text(&buffer, ",\"expectedLifecycleRevision\":");
        oc_buffer_append_json_string(&buffer, lifecycle);
    }
    oc_buffer_append_text(&buffer, archived
        ? ",\"expectedArchived\":false,\"archived\":true}}"
        : ",\"expectedArchived\":true,\"archived\":false}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_describe_request(char *output, size_t capacity,
    const char *request_id, const char *session_key)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"sessions.describe\",\"params\":{\"key\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_create_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *key,
    const char *parent_session_key)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(key))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"sessions.create\",\"params\":{\"key\":");
    oc_buffer_append_json_string(&buffer, key);
    if (required_text(parent_session_key)) {
        oc_buffer_append_text(&buffer, ",\"parentSessionKey\":");
        oc_buffer_append_json_string(&buffer, parent_session_key);
    }
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_rename_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *label)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key) ||
        !required_text(label))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"sessions.patch\",\"params\":{\"key\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, ",\"label\":");
    oc_buffer_append_json_string(&buffer, label);
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_chat_new_session_key(
    char *output,
    size_t output_capacity,
    const char *current_key,
    const unsigned char random[16])
{
    static const char hex[] = "0123456789abcdef";
    oc_buffer buffer;
    const char *agent;
    const char *end;
    unsigned int i;
    if (output == NULL || random == NULL) return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    agent = NULL;
    end = NULL;
    if (current_key != NULL && strncmp(current_key, "agent:", 6U) == 0) {
        agent = current_key + 6;
        end = strchr(agent, ':');
        if (end == agent) end = NULL;
    }
    if (end != NULL) {
        oc_buffer_append_text(&buffer, "agent:");
        for (; agent < end; agent++) oc_buffer_append_char(&buffer, *agent);
        oc_buffer_append_char(&buffer, ':');
    }
    oc_buffer_append_text(&buffer, "ios-amiga-");
    for (i = 0U; i < 16U; i++) {
        oc_buffer_append_char(&buffer, hex[random[i] >> 4]);
        oc_buffer_append_char(&buffer, hex[random[i] & 15U]);
    }
    return finish_buffer(&buffer);
}

oc_result oc_build_chat_abort_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *run_id)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"chat.abort\",\"params\":{\"sessionKey\":");
    oc_buffer_append_json_string(&buffer, session_key);
    if (required_text(run_id)) {
        oc_buffer_append_text(&buffer, ",\"runId\":");
        oc_buffer_append_json_string(&buffer, run_id);
    }
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_chat_decode_send_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    char *run_id,
    size_t run_id_capacity)
{
    oc_json_token tokens[OC_CHAT_TOKEN_CAPACITY];
    unsigned int count;
    unsigned int value;
    unsigned int payload;
    char type[8];
    char id[OC_CHAT_ID_CAPACITY];
    if (json == NULL || !required_text(request_id) || run_id == NULL || run_id_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    run_id[0] = '\0';
    if (oc_json_parse(json, json_length, tokens, OC_CHAT_TOKEN_CAPACITY, 12U, &count) != OC_JSON_OK ||
        tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "res") != 0 ||
        copy_field(json, tokens, count, 0U, "id", id, sizeof(id), 1) != OC_OK ||
        strcmp(id, request_id) != 0 ||
        oc_json_object_get(json, tokens, count, 0U, "ok", &value) != OC_JSON_OK ||
        !oc_json_token_equals(json, &tokens[value], "true") ||
        oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, payload, "runId", run_id, run_id_capacity, 1) != OC_OK)
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

static oc_chat_state parse_state(const char *state)
{
    if (strcmp(state, "status") == 0) return OC_CHAT_STATE_STATUS;
    if (strcmp(state, "delta") == 0) return OC_CHAT_STATE_DELTA;
    if (strcmp(state, "final") == 0) return OC_CHAT_STATE_FINAL;
    if (strcmp(state, "aborted") == 0) return OC_CHAT_STATE_ABORTED;
    if (strcmp(state, "error") == 0) return OC_CHAT_STATE_ERROR;
    return OC_CHAT_STATE_UNKNOWN;
}

static int text_block(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int block,
    unsigned int *text)
{
    unsigned int type;
    if (tokens[block].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, block, "text", text) != OC_JSON_OK ||
        tokens[*text].type != OC_JSON_STRING) return 0;
    if (oc_json_object_get(json, tokens, count, block, "type", &type) != OC_JSON_OK) return 1;
    return oc_json_token_equals(json, &tokens[type], "text") ||
        oc_json_token_equals(json, &tokens[type], "input_text") ||
        oc_json_token_equals(json, &tokens[type], "output_text");
}

/* Copies a message's content (string or text blocks) into output; cut text is flagged. */
static oc_result copy_content_text(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int content,
    char *output,
    size_t capacity,
    int *truncated)
{
    unsigned int block;
    unsigned int text;
    unsigned int index;
    size_t used;
    int cut;
    output[0] = '\0';
    if (tokens[content].type == OC_JSON_STRING) {
        if (oc_json_copy_string_prefix(json, &tokens[content], output, capacity, &cut) != OC_JSON_OK)
            return OC_INVALID_ARGUMENT;
        if (cut) *truncated = 1;
        return OC_OK;
    }
    if (tokens[content].type != OC_JSON_ARRAY) return OC_OK;
    used = 0U;
    index = 0U;
    while (oc_json_array_get(tokens, count, content, index, &block) == OC_JSON_OK) {
        index++;
        if (!text_block(json, tokens, count, block, &text)) continue;
        if (used + 1U >= capacity) {
            *truncated = 1;
            break;
        }
        if (oc_json_copy_string_prefix(json, &tokens[text], output + used, capacity - used, &cut) != OC_JSON_OK)
            return OC_INVALID_ARGUMENT;
        used += strlen(output + used);
        if (cut) {
            *truncated = 1;
            break;
        }
    }
    return OC_OK;
}

static oc_result copy_final_message_text(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int payload,
    char *output,
    size_t capacity,
    int *truncated)
{
    unsigned int message;
    unsigned int content;
    output[0] = '\0';
    if (oc_json_object_get(json, tokens, count, payload, "message", &message) != OC_JSON_OK ||
        tokens[message].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, message, "content", &content) != OC_JSON_OK)
        return OC_OK;
    return copy_content_text(json, tokens, count, content, output, capacity, truncated);
}

/*
 * expected_session_key NULL: events of every session are decoded.
 * OC_BUFFER_TOO_SMALL when the frame does not fit tokens/depth, so a caller
 * can retry with a larger workspace; OC_INVALID_ARGUMENT otherwise.
 */
/* A chat event from a frame already parsed into tokens[0..count). */
static oc_result chat_event_from_tokens(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    const char *expected_session_key,
    oc_chat_event *event)
{
    unsigned int payload;
    unsigned int value;
    char type[8];
    char event_name[16];
    char state[16];
    memset(event, 0, sizeof(*event));
    if (tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "event") != 0 ||
        copy_field(json, tokens, count, 0U, "event", event_name, sizeof(event_name), 1) != OC_OK ||
        strcmp(event_name, "chat") != 0 ||
        oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, payload, "runId", event->run_id,
            sizeof(event->run_id), 1) != OC_OK ||
        copy_field(json, tokens, count, payload, "sessionKey", event->session_key,
            sizeof(event->session_key), 1) != OC_OK ||
        (expected_session_key != NULL &&
            !oc_chat_session_keys_match(event->session_key, expected_session_key)) ||
        copy_field(json, tokens, count, payload, "state", state, sizeof(state), 1) != OC_OK ||
        oc_json_object_get(json, tokens, count, payload, "seq", &value) != OC_JSON_OK ||
        oc_json_get_ulong(json, &tokens[value], &event->sequence) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    event->state = parse_state(state);
    if (event->state == OC_CHAT_STATE_UNKNOWN) return OC_INVALID_ARGUMENT;
    if (copy_text_field(json, tokens, count, payload, "deltaText", event->text,
            sizeof(event->text), &event->truncated) != OC_OK ||
        copy_text_field(json, tokens, count, payload, "errorMessage", event->error,
            sizeof(event->error), &event->truncated) != OC_OK)
        return OC_INVALID_ARGUMENT;
    event->replace = 0;
    if (oc_json_object_get(json, tokens, count, payload, "replace", &value) == OC_JSON_OK) {
        if (oc_json_token_equals(json, &tokens[value], "true")) event->replace = 1;
        else if (!oc_json_token_equals(json, &tokens[value], "false")) return OC_INVALID_ARGUMENT;
    }
    if (event->state == OC_CHAT_STATE_FINAL &&
        copy_final_message_text(json, tokens, count, payload, event->text,
            sizeof(event->text), &event->truncated) != OC_OK)
        return OC_INVALID_ARGUMENT;
    if (event->state == OC_CHAT_STATE_FINAL && event->text[0] != '\0') event->replace = 1;
    if (event->state == OC_CHAT_STATE_DELTA && event->text[0] == '\0')
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

static oc_result decode_chat_event_in(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_json_token *tokens,
    unsigned int token_capacity,
    unsigned int depth,
    oc_chat_event *event)
{
    unsigned int count;
    if (json == NULL || event == NULL || tokens == NULL || token_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    memset(event, 0, sizeof(*event));
    if (oc_json_parse(json, json_length, tokens, token_capacity, depth, &count) != OC_JSON_OK)
        return OC_BUFFER_TOO_SMALL;
    return chat_event_from_tokens(json, tokens, count, expected_session_key, event);
}

/* The small stack workspace; too large frames stay OC_INVALID_ARGUMENT. */
static oc_result decode_chat_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_event *event)
{
    oc_json_token tokens[OC_CHAT_TOKEN_CAPACITY];
    oc_result result;
    result = decode_chat_event_in(json, json_length, expected_session_key, tokens,
        OC_CHAT_TOKEN_CAPACITY, 12U, event);
    return result == OC_BUFFER_TOO_SMALL ? OC_INVALID_ARGUMENT : result;
}

oc_result oc_chat_decode_event_any_tokens(
    const char *json,
    size_t json_length,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_event *event)
{
    return decode_chat_event_in(json, json_length, NULL, tokens, token_capacity,
        OC_CHAT_HISTORY_DEPTH, event);
}

/* An agent item from a frame already parsed into tokens[0..count). */
static oc_result progress_event_from_tokens(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    const char *expected_session_key,
    oc_chat_progress_event *event)
{
    unsigned int payload;
    unsigned int data;
    unsigned int value;
    char type[8];
    char event_name[16];
    char stream[16];
    char kind[24];
    memset(event, 0, sizeof(*event));
    if (tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "event") != 0 ||
        copy_field(json, tokens, count, 0U, "event", event_name, sizeof(event_name), 1) != OC_OK ||
        strcmp(event_name, "agent") != 0 ||
        oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, payload, "runId", event->run_id,
            sizeof(event->run_id), 1) != OC_OK ||
        copy_field(json, tokens, count, payload, "sessionKey", event->session_key,
            sizeof(event->session_key), 1) != OC_OK ||
        (expected_session_key != NULL &&
            !oc_chat_session_keys_match(event->session_key, expected_session_key)) ||
        copy_field(json, tokens, count, payload, "stream", stream, sizeof(stream), 1) != OC_OK ||
        strcmp(stream, "item") != 0 ||
        oc_json_object_get(json, tokens, count, payload, "seq", &value) != OC_JSON_OK ||
        oc_json_get_ulong(json, &tokens[value], &event->sequence) != OC_JSON_OK ||
        oc_json_object_get(json, tokens, count, payload, "data", &data) != OC_JSON_OK ||
        tokens[data].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, data, "kind", kind, sizeof(kind), 1) != OC_OK ||
        (strcmp(kind, "preamble") != 0 && strcmp(kind, "answer_candidate") != 0) ||
        copy_field(json, tokens, count, data, "itemId", event->item_id,
            sizeof(event->item_id), 1) != OC_OK ||
        copy_text_field(json, tokens, count, data, "progressText", event->text,
            sizeof(event->text), &event->truncated) != OC_OK ||
        event->text[0] == '\0')
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

static oc_result decode_progress_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_progress_event *event)
{
    oc_json_token tokens[OC_CHAT_TOKEN_CAPACITY];
    unsigned int count;
    if (json == NULL || event == NULL) return OC_INVALID_ARGUMENT;
    memset(event, 0, sizeof(*event));
    if (oc_json_parse(json, json_length, tokens, OC_CHAT_TOKEN_CAPACITY, 12U, &count) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    return progress_event_from_tokens(json, tokens, count, expected_session_key, event);
}

oc_result oc_chat_decode_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_event *event)
{
    if (!required_text(expected_session_key)) return OC_INVALID_ARGUMENT;
    return decode_chat_event(json, json_length, expected_session_key, event);
}

oc_result oc_chat_decode_event_any(const char *json, size_t json_length, oc_chat_event *event)
{
    return decode_chat_event(json, json_length, NULL, event);
}

int oc_chat_event_is_reply(const oc_chat_event *event)
{
    return event != NULL && event->state == OC_CHAT_STATE_FINAL &&
        event->session_key[0] != '\0' && event->text[0] != '\0';
}

oc_result oc_chat_decode_progress_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_progress_event *event)
{
    if (!required_text(expected_session_key)) return OC_INVALID_ARGUMENT;
    return decode_progress_event(json, json_length, expected_session_key, event);
}

oc_result oc_chat_decode_progress_event_any(
    const char *json,
    size_t json_length,
    oc_chat_progress_event *event)
{
    return decode_progress_event(json, json_length, NULL, event);
}

static oc_result build_session_key_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *method,
    const char *session_key)
{
    oc_buffer buffer;
    if (output == NULL || !required_text(request_id) || !required_text(session_key))
        return OC_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(&buffer, request_id);
    oc_buffer_append_text(&buffer, ",\"method\":\"");
    oc_buffer_append_text(&buffer, method);
    oc_buffer_append_text(&buffer, "\",\"params\":{\"key\":");
    oc_buffer_append_json_string(&buffer, session_key);
    oc_buffer_append_text(&buffer, "}}");
    return finish_buffer(&buffer);
}

oc_result oc_build_sessions_messages_subscribe_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key)
{
    return build_session_key_request(output, output_capacity, request_id,
        "sessions.messages.subscribe", session_key);
}

oc_result oc_build_sessions_messages_unsubscribe_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key)
{
    return build_session_key_request(output, output_capacity, request_id,
        "sessions.messages.unsubscribe", session_key);
}

#define EVENT_FRAME_PREFIX "{\"type\":\"event\",\"event\":\""

/*
 * Raw span [*start, *end) of the last member named key of the frame's
 * outermost object, found in one pass without a token workspace: strings
 * are skipped with their escapes and nested values by their depth, so a
 * member of the same name inside the payload is never taken. 0 when the
 * frame has no such member at depth 1 (or is not an object).
 */
static int top_level_member(
    const char *json,
    size_t json_length,
    const char *key,
    size_t *start,
    size_t *end)
{
    size_t key_length;
    size_t i;
    size_t value;
    unsigned long depth;
    int found;
    int in_value;
    key_length = strlen(key);
    found = 0;
    in_value = 0;
    value = 0U;
    depth = 0UL;
    i = 0U;
    while (i < json_length && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' ||
            json[i] == '\n'))
        i++;
    if (i >= json_length || json[i] != '{') return 0;
    for (; i < json_length; i++) {
        char c;
        c = json[i];
        if (c == '"') {
            size_t open;
            open = i;
            for (i++; i < json_length && json[i] != '"'; i++)
                if (json[i] == '\\') i++;
            if (i >= json_length) return 0;
            if (depth == 1UL && !in_value && i - open - 1U == key_length &&
                    memcmp(json + open + 1U, key, key_length) == 0) {
                size_t colon;
                colon = i + 1U;
                while (colon < json_length && (json[colon] == ' ' || json[colon] == '\t' ||
                        json[colon] == '\r' || json[colon] == '\n'))
                    colon++;
                if (colon < json_length && json[colon] == ':') {
                    value = colon + 1U;
                    while (value < json_length && (json[value] == ' ' || json[value] == '\t' ||
                            json[value] == '\r' || json[value] == '\n'))
                        value++;
                    in_value = 1;
                    i = value - 1U;
                }
            }
            continue;
        }
        if (c == '{' || c == '[') {
            depth++;
        } else if (c == '}' || c == ']') {
            if (depth == 0UL) return 0;
            if (depth == 1UL && in_value) {
                *start = value;
                *end = i;
                found = 1;
                in_value = 0;
            }
            depth--;
            if (depth == 0UL) break;
        } else if (c == ',' && depth == 1UL && in_value) {
            *start = value;
            *end = i;
            found = 1;
            in_value = 0;
        }
    }
    if (found) {
        while (*end > *start && (json[*end - 1U] == ' ' || json[*end - 1U] == '\t' ||
                json[*end - 1U] == '\r' || json[*end - 1U] == '\n'))
            (*end)--;
    }
    return found;
}

/* 1 when the outermost member key is exactly the JSON string text. */
static int top_level_string_is(
    const char *json,
    size_t json_length,
    const char *key,
    const char *text)
{
    size_t start;
    size_t end;
    size_t length;
    if (!top_level_member(json, json_length, key, &start, &end)) return 0;
    length = strlen(text);
    return end - start == length + 2U && json[start] == '"' && json[end - 1U] == '"' &&
        memcmp(json + start + 1U, text, length) == 0;
}

int oc_chat_is_response_to(const char *json, size_t json_length, const char *request_id)
{
    if (json == NULL || !required_text(request_id)) return 0;
    return top_level_string_is(json, json_length, "type", "res") &&
        top_level_string_is(json, json_length, "id", request_id);
}

/*
 * Fast path for the usual broadcast layout: the last ,"seq": (its quotes
 * are unescaped, so it is outside any string) is the outer member when
 * the text after it closes no object or array but the outermost one. 1
 * with the seq set when that holds; 0 sends the caller to the full scan.
 */
static int outer_tail_seq(const char *json, size_t json_length, oc_chat_signal *signal)
{
    size_t i;
    size_t at;
    size_t digit;
    unsigned long depth;
    unsigned long sequence;
    for (at = json_length; at >= 7U; at--)
        if (memcmp(json + at - 7U, ",\"seq\":", 7U) == 0) break;
    if (at < 7U) return 0;
    sequence = 0UL;
    for (digit = at; digit < json_length && json[digit] >= '0' && json[digit] <= '9'; digit++)
        sequence = sequence * 10UL + (unsigned long)(json[digit] - '0');
    if (digit == at || digit >= json_length ||
            (json[digit] != ',' && json[digit] != '}'))
        return 0;
    depth = 0UL;
    for (i = digit; i < json_length; i++) {
        char c;
        c = json[i];
        if (c == '"') {
            for (i++; i < json_length && json[i] != '"'; i++)
                if (json[i] == '\\') i++;
            if (i >= json_length) return 0;
        } else if (c == '{' || c == '[') {
            depth++;
        } else if (c == '}' || c == ']') {
            if (depth == 0UL) {
                if (c != '}') return 0;
                for (i++; i < json_length; i++)
                    if (json[i] != ' ' && json[i] != '\t' && json[i] != '\r' && json[i] != '\n')
                        return 0;
                signal->has_sequence = 1;
                signal->sequence = sequence;
                return 1;
            }
            depth--;
        }
    }
    return 0;
}

/*
 * The Gateway writes every event frame as {"type":"event","event":NAME,
 * "payload":...[,"seq":N][,"stateVersion":...][,"recipientProfileId":...]}.
 * Name and outer seq are read from that layout without parsing the payload,
 * so large tick, health, or presence events cost no token workspace. Only a
 * seq of the outermost object counts: frames delivered to one client carry
 * none, and the seq inside their chat, agent or session.message payload
 * ("__openclaw":{...,"seq":N}) numbers something else (review A-01).
 * 0 when the frame has another layout.
 */
static int event_frame_head(
    const char *json,
    size_t json_length,
    char *name,
    size_t name_capacity,
    oc_chat_signal *signal)
{
    size_t prefix;
    size_t used;
    size_t start;
    size_t end;
    prefix = sizeof(EVENT_FRAME_PREFIX) - 1U;
    if (json_length <= prefix || memcmp(json, EVENT_FRAME_PREFIX, prefix) != 0) return 0;
    for (used = 0U; prefix + used < json_length && json[prefix + used] != '"'; used++) {
        if (used + 1U >= name_capacity || json[prefix + used] == '\\') return 0;
        name[used] = json[prefix + used];
    }
    name[used] = '\0';
    /* Broadcast frames end with the outer seq: checking the tail after the
     * last ,"seq": costs what the old backward search cost. */
    if (outer_tail_seq(json, json_length, signal)) return 1;
    if (top_level_member(json, json_length, "seq", &start, &end)) {
        unsigned long sequence;
        size_t digit;
        sequence = 0UL;
        for (digit = start; digit < end && json[digit] >= '0' && json[digit] <= '9'; digit++)
            sequence = sequence * 10UL + (unsigned long)(json[digit] - '0');
        if (digit != start && digit == end) {
            signal->has_sequence = 1;
            signal->sequence = sequence;
        }
    }
    return 1;
}

/* Raw substring search; needle has no NUL. */
static int raw_contains(const char *json, size_t json_length, const char *needle)
{
    size_t length;
    size_t i;
    length = strlen(needle);
    if (length == 0U || json_length < length) return 0;
    for (i = 0U; i + length <= json_length; i++)
        if (json[i] == needle[0] && memcmp(json + i, needle, length) == 0) return 1;
    return 0;
}

/*
 * A chat frame too large to parse is known not to end a run only when it
 * names the delta state and no terminal one. The Gateway writes compact
 * JSON; an unescaped "state":"final" can only be a member, never string
 * content. Any other spelling counts as possibly terminal.
 */
static int chat_frame_only_delta(const char *json, size_t json_length)
{
    return raw_contains(json, json_length, "\"state\":\"delta\"") &&
        !raw_contains(json, json_length, "\"state\":\"final\"") &&
        !raw_contains(json, json_length, "\"state\":\"aborted\"") &&
        !raw_contains(json, json_length, "\"state\":\"error\"");
}

int oc_chat_event_sequence(const char *json, size_t json_length, unsigned long *sequence)
{
    char name[24];
    oc_chat_signal signal;
    if (json == NULL || sequence == NULL) return 0;
    memset(&signal, 0, sizeof(signal));
    if (!event_frame_head(json, json_length, name, sizeof(name), &signal) || !signal.has_sequence)
        return 0;
    *sequence = signal.sequence;
    return 1;
}

/*
 * A head-classified chat, agent or transcript frame that did not fit the
 * token workspace. Live output too large to read only costs its display,
 * but a chat frame may be a run's end (final/aborted/error), which must
 * reach the tail (review A-02): unknown, like a transcript event, unless it
 * can only be a delta. signal keeps what the head gave.
 */
static oc_result session_signal_unparsed(const char *json, size_t json_length,
    const char *event_name)
{
    if (strcmp(event_name, "session.message") == 0 || strcmp(event_name, "sessions.changed") == 0)
        return OC_BUFFER_TOO_SMALL;
    if (strcmp(event_name, "chat") == 0 && !chat_frame_only_delta(json, json_length))
        return OC_BUFFER_TOO_SMALL;
    return OC_OK;
}

/* The transcript signal of a frame already parsed into tokens[0..count). */
static oc_result session_signal_from_tokens(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    const char *expected_session_key,
    oc_chat_signal *signal)
{
    unsigned int payload;
    unsigned int value;
    char type[8];
    char event_name[24];
    char key[OC_CHAT_SESSION_CAPACITY];
    char state[16];
    memset(signal, 0, sizeof(*signal));
    if (tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "event") != 0 ||
        copy_field(json, tokens, count, 0U, "event", event_name, sizeof(event_name), 1) != OC_OK)
        return OC_INVALID_ARGUMENT;
    if (oc_json_object_get(json, tokens, count, 0U, "seq", &value) == OC_JSON_OK &&
        oc_json_get_ulong(json, &tokens[value], &signal->sequence) == OC_JSON_OK)
        signal->has_sequence = 1;
    if (oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, payload, "sessionKey", key, sizeof(key), 0) != OC_OK ||
        !oc_chat_session_keys_match(key, expected_session_key))
        return OC_OK;
    if (strcmp(event_name, "session.message") == 0) {
        signal->kind = OC_CHAT_SIGNAL_MESSAGE;
        if (oc_json_object_get(json, tokens, count, payload, "messageSeq", &value) == OC_JSON_OK)
            (void)oc_json_get_ulong(json, &tokens[value], &signal->message_seq);
    } else if (strcmp(event_name, "sessions.changed") == 0) {
        if (copy_field(json, tokens, count, payload, "phase", state, sizeof(state), 0) == OC_OK &&
            strcmp(state, "message") == 0)
            signal->kind = OC_CHAT_SIGNAL_MESSAGE;
    } else if (strcmp(event_name, "chat") == 0) {
        if (copy_field(json, tokens, count, payload, "state", state, sizeof(state), 0) == OC_OK) {
            oc_chat_state parsed;
            parsed = parse_state(state);
            if (parsed == OC_CHAT_STATE_FINAL || parsed == OC_CHAT_STATE_ABORTED ||
                parsed == OC_CHAT_STATE_ERROR)
                signal->kind = OC_CHAT_SIGNAL_RUN_END;
            else if (parsed == OC_CHAT_STATE_DELTA)
                signal->kind = OC_CHAT_SIGNAL_LIVE;
        }
    } else if (strcmp(event_name, "agent") == 0) {
        signal->kind = OC_CHAT_SIGNAL_LIVE;
    }
    if (signal->kind != OC_CHAT_SIGNAL_NONE &&
        copy_field(json, tokens, count, payload, "runId", signal->run_id,
            sizeof(signal->run_id), 0) != OC_OK)
        signal->run_id[0] = '\0';
    return OC_OK;
}

oc_result oc_chat_decode_session_signal(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_signal *signal)
{
    unsigned int count;
    char event_name[24];
    if (json == NULL || !required_text(expected_session_key) || tokens == NULL ||
        token_capacity == 0U || signal == NULL)
        return OC_INVALID_ARGUMENT;
    memset(signal, 0, sizeof(*signal));
    if (event_frame_head(json, json_length, event_name, sizeof(event_name), signal)) {
        if (strcmp(event_name, "session.message") != 0 &&
            strcmp(event_name, "sessions.changed") != 0 &&
            strcmp(event_name, "chat") != 0 && strcmp(event_name, "agent") != 0)
            return OC_OK;
        if (oc_json_parse(json, json_length, tokens, token_capacity, OC_CHAT_HISTORY_DEPTH,
                &count) != OC_JSON_OK)
            return session_signal_unparsed(json, json_length, event_name);
    } else if (oc_json_parse(json, json_length, tokens, token_capacity, OC_CHAT_HISTORY_DEPTH,
            &count) != OC_JSON_OK) {
        return OC_BUFFER_TOO_SMALL;
    }
    return session_signal_from_tokens(json, tokens, count, expected_session_key, signal);
}

/* Agent streams that only flow while a run executes. */
static int run_activity_stream(const char *stream)
{
    return strcmp(stream, "assistant") == 0 || strcmp(stream, "item") == 0 ||
        strcmp(stream, "thinking") == 0 || strcmp(stream, "tool") == 0 ||
        strcmp(stream, "plan") == 0;
}

/* The run signal of a chat (chat 1) or agent frame already parsed into
 * tokens[0..count). */
static oc_result run_signal_from_tokens(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    int chat,
    oc_chat_run_signal *signal)
{
    unsigned int payload;
    unsigned int data;
    char word[24];
    memset(signal, 0, sizeof(*signal));
    if (tokens[0].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, payload, "runId", signal->run_id,
            sizeof(signal->run_id), 1) != OC_OK ||
        copy_field(json, tokens, count, payload, "sessionKey", signal->session_key,
            sizeof(signal->session_key), 1) != OC_OK ||
        signal->run_id[0] == '\0' || signal->session_key[0] == '\0') {
        memset(signal, 0, sizeof(*signal));
        return OC_OK;
    }
    signal->chat_event = chat;
    if (chat) {
        if (copy_field(json, tokens, count, payload, "state", word, sizeof(word), 1) == OC_OK) {
            oc_chat_state state;
            state = parse_state(word);
            if (state == OC_CHAT_STATE_DELTA) signal->kind = OC_CHAT_RUN_SIGNAL_ACTIVE;
            else if (state == OC_CHAT_STATE_FINAL || state == OC_CHAT_STATE_ABORTED ||
                state == OC_CHAT_STATE_ERROR)
                signal->kind = OC_CHAT_RUN_SIGNAL_END;
        }
    } else if (copy_field(json, tokens, count, payload, "stream", word, sizeof(word), 1) == OC_OK) {
        if (strcmp(word, "lifecycle") == 0) {
            char phase[16];
            /* error may be retried by the Gateway: the run's terminal chat
             * event (or a later lifecycle end) decides, not this one. */
            if (oc_json_object_get(json, tokens, count, payload, "data", &data) == OC_JSON_OK &&
                tokens[data].type == OC_JSON_OBJECT &&
                copy_field(json, tokens, count, data, "phase", phase, sizeof(phase), 1) == OC_OK) {
                if (strcmp(phase, "start") == 0) signal->kind = OC_CHAT_RUN_SIGNAL_ACTIVE;
                else if (strcmp(phase, "end") == 0) signal->kind = OC_CHAT_RUN_SIGNAL_END;
            }
        } else if (run_activity_stream(word)) {
            signal->kind = OC_CHAT_RUN_SIGNAL_ACTIVE;
        }
    }
    if (signal->kind == OC_CHAT_RUN_SIGNAL_NONE) memset(signal, 0, sizeof(*signal));
    return OC_OK;
}

oc_result oc_chat_decode_run_signal(
    const char *json,
    size_t json_length,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_run_signal *signal)
{
    oc_chat_signal head;
    unsigned int count;
    char event_name[24];
    int chat;
    if (json == NULL || tokens == NULL || token_capacity == 0U || signal == NULL)
        return OC_INVALID_ARGUMENT;
    memset(signal, 0, sizeof(*signal));
    memset(&head, 0, sizeof(head));
    /* Only chat and agent frames are parsed; everything else is NONE. */
    if (!event_frame_head(json, json_length, event_name, sizeof(event_name), &head))
        return OC_INVALID_ARGUMENT;
    chat = strcmp(event_name, "chat") == 0;
    if (!chat && strcmp(event_name, "agent") != 0) return OC_OK;
    if (oc_json_parse(json, json_length, tokens, token_capacity, OC_CHAT_HISTORY_DEPTH,
            &count) != OC_JSON_OK)
        return OC_BUFFER_TOO_SMALL;
    return run_signal_from_tokens(json, tokens, count, chat, signal);
}

/*
 * One classification of a chat or agent frame for every reader of the
 * worker (review A-06): the head and one token parse, then each decoder's
 * fields from the same tokens.
 */
oc_result oc_chat_classify_stream_frame(
    const char *json,
    size_t json_length,
    const char *session_key,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_stream_frame *frame)
{
    oc_chat_signal head;
    unsigned int count;
    char event_name[24];
    int chat;
    if (json == NULL || tokens == NULL || token_capacity == 0U || frame == NULL)
        return OC_INVALID_ARGUMENT;
    memset(frame, 0, sizeof(*frame));
    memset(&head, 0, sizeof(head));
    if (!event_frame_head(json, json_length, event_name, sizeof(event_name), &head))
        return OC_INVALID_ARGUMENT;
    chat = strcmp(event_name, "chat") == 0;
    if (!chat && strcmp(event_name, "agent") != 0) return OC_INVALID_ARGUMENT;
    frame->chat_frame = chat;
    frame->has_sequence = head.has_sequence;
    frame->sequence = head.sequence;
    frame->chat_result = OC_INVALID_ARGUMENT;
    frame->progress_result = OC_INVALID_ARGUMENT;
    frame->session_result = OC_INVALID_ARGUMENT;
    frame->parses = 1U;
    if (oc_json_parse(json, json_length, tokens, token_capacity, OC_CHAT_HISTORY_DEPTH,
            &count) != OC_JSON_OK) {
        /* As each decoder reports a frame its workspace cannot hold. */
        if (chat) frame->chat_result = OC_BUFFER_TOO_SMALL;
        frame->run_result = OC_BUFFER_TOO_SMALL;
        if (required_text(session_key)) {
            frame->session = head;
            frame->session_result = session_signal_unparsed(json, json_length, event_name);
        }
        return OC_OK;
    }
    if (chat)
        frame->chat_result = chat_event_from_tokens(json, tokens, count, NULL, &frame->event);
    else
        frame->progress_result = progress_event_from_tokens(json, tokens, count, NULL,
            &frame->progress);
    frame->run_result = run_signal_from_tokens(json, tokens, count, chat, &frame->run);
    if (required_text(session_key))
        frame->session_result = session_signal_from_tokens(json, tokens, count, session_key,
            &frame->session);
    return OC_OK;
}

/* Validates a successful `res` envelope for request_id and finds its payload. */
static oc_result response_payload(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    unsigned int *count,
    unsigned int *payload)
{
    unsigned int value;
    char type[8];
    char id[OC_CHAT_ID_CAPACITY];
    if (json == NULL || !required_text(request_id) || tokens == NULL || token_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    if (oc_json_parse(json, json_length, tokens, token_capacity, OC_CHAT_HISTORY_DEPTH, count) != OC_JSON_OK)
        return OC_BUFFER_TOO_SMALL;
    if (tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, *count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "res") != 0 ||
        copy_field(json, tokens, *count, 0U, "id", id, sizeof(id), 1) != OC_OK ||
        strcmp(id, request_id) != 0 ||
        oc_json_object_get(json, tokens, *count, 0U, "ok", &value) != OC_JSON_OK ||
        !oc_json_token_equals(json, &tokens[value], "true") ||
        oc_json_object_get(json, tokens, *count, 0U, "payload", payload) != OC_JSON_OK ||
        tokens[*payload].type != OC_JSON_OBJECT)
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

/* Raw span of every text in a message: decoding never grows a JSON string. */
static size_t message_text_bound(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int content)
{
    unsigned int block;
    unsigned int text;
    unsigned int index;
    size_t bound;
    if (tokens[content].type == OC_JSON_STRING)
        return (size_t)(tokens[content].end - tokens[content].start);
    if (tokens[content].type != OC_JSON_ARRAY) return 0U;
    bound = 0U;
    index = 0U;
    while (oc_json_array_get(tokens, count, content, index, &block) == OC_JSON_OK) {
        index++;
        if (text_block(json, tokens, count, block, &text))
            bound += (size_t)(tokens[text].end - tokens[text].start);
    }
    return bound;
}

/* Images of a message: image blocks in a content array (their data is
 * never read; the Gateway's history leaves it out). */
typedef struct history_images {
    unsigned int count;
    unsigned long width;
    unsigned long height;
} history_images;

/* A media fact or content block that is an image: type/kind "image" or a
 * contentType/mimeType "image/...". */
static int is_image_object(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int object, const char *kind_name)
{
    unsigned int value;
    static const char *const types[2] = { "contentType", "mimeType" };
    unsigned int i;
    if (tokens[object].type != OC_JSON_OBJECT) return 0;
    if (oc_json_object_get(json, tokens, count, object, kind_name, &value) == OC_JSON_OK)
        return oc_json_token_equals(json, &tokens[value], "image");
    for (i = 0U; i < 2U; i++) {
        if (oc_json_object_get(json, tokens, count, object, types[i], &value) == OC_JSON_OK &&
            tokens[value].type == OC_JSON_STRING && tokens[value].end - tokens[value].start > 6 &&
            memcmp(json + tokens[value].start, "image/", 6U) == 0)
            return 1;
    }
    return 0;
}

/* Images in an array of objects (content blocks or media facts). */
static void count_image_array(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int array,
    const char *kind_name,
    history_images *images)
{
    unsigned int block;
    unsigned int index;
    images->count = 0U;
    images->width = 0UL;
    images->height = 0UL;
    if (tokens[array].type != OC_JSON_ARRAY) return;
    index = 0U;
    while (oc_json_array_get(tokens, count, array, index, &block) == OC_JSON_OK) {
        unsigned int value;
        index++;
        if (!is_image_object(json, tokens, count, block, kind_name)) continue;
        if (images->count == 0U) {
            unsigned long width;
            unsigned long height;
            width = 0UL;
            height = 0UL;
            if (oc_json_object_get(json, tokens, count, block, "width", &value) == OC_JSON_OK)
                (void)oc_json_get_ulong(json, &tokens[value], &width);
            if (oc_json_object_get(json, tokens, count, block, "height", &value) == OC_JSON_OK)
                (void)oc_json_get_ulong(json, &tokens[value], &height);
            /* Both or none: half a size cannot be compared. */
            if (width != 0UL && height != 0UL) {
                images->width = width;
                images->height = height;
            }
        }
        if (images->count < 0xFFFFU) images->count++;
    }
}

/* __openclaw of a message, or 0 (token 0 is the response object itself). */
static unsigned int message_meta(const char *json, const oc_json_token *tokens,
    unsigned int count, unsigned int message)
{
    unsigned int meta;
    if (oc_json_object_get(json, tokens, count, message, "__openclaw", &meta) != OC_JSON_OK ||
        tokens[meta].type != OC_JSON_OBJECT)
        return 0U;
    return meta;
}

/*
 * The images of a user message: its content's image blocks or its media
 * facts (__openclaw.media), whichever names more. The installed Gateway
 * keeps a sent picture as a media fact and may also project it into the
 * content; adding both would count it twice.
 */
static void count_images(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int message,
    unsigned int content,
    history_images *images)
{
    history_images media;
    unsigned int meta;
    unsigned int array;
    count_image_array(json, tokens, count, content, "type", images);
    meta = message_meta(json, tokens, count, message);
    if (meta == 0U ||
        oc_json_object_get(json, tokens, count, meta, "media", &array) != OC_JSON_OK)
        return;
    count_image_array(json, tokens, count, array, "kind", &media);
    if (media.count > images->count) {
        if (images->width == 0UL) {
            images->width = media.width;
            images->height = media.height;
        }
        images->count = media.count;
    } else if (images->width == 0UL && media.width != 0UL) {
        images->width = media.width;
        images->height = media.height;
    }
}

/* Copies a JSON string token into output when it fits; "" otherwise. */
static int copy_whole(const char *json, const oc_json_token *token, char *output, size_t capacity)
{
    int cut;
    output[0] = '\0';
    if (token->type != OC_JSON_STRING) return 0;
    cut = 0;
    if (oc_json_copy_string_prefix(json, token, output, capacity, &cut) != OC_JSON_OK || cut) {
        output[0] = '\0';
        return 0;
    }
    return 1;
}

static int id_byte(char c, int colon)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '.' || c == '_' || c == '-' || (colon && c == ':');
}

int oc_chat_media_source_valid(const char *source)
{
    static const char prefix[] = "media://inbound/";
    const char *id;
    size_t length;
    if (source == NULL || strncmp(source, prefix, sizeof(prefix) - 1U) != 0) return 0;
    id = source + sizeof(prefix) - 1U;
    length = strlen(id);
    if (length == 0U || length > 96U || strcmp(id, ".") == 0 || strcmp(id, "..") == 0) return 0;
    for (; *id != '\0'; id++)
        if (!id_byte(*id, 0)) return 0;
    return 1;
}

int oc_chat_message_id_valid(const char *id)
{
    size_t length;
    if (id == NULL) return 0;
    length = strlen(id);
    if (length == 0U || length >= OC_CHAT_MESSAGE_ID_CAPACITY) return 0;
    for (; *id != '\0'; id++)
        if (!id_byte(*id, 1)) return 0;
    return 1;
}

const char *oc_chat_media_at(const char *list, unsigned int count, unsigned int index)
{
    unsigned int i;
    if (list == NULL || index >= count) return "";
    for (i = 0U; i < index; i++) list += strlen(list) + 1U;
    return list;
}

/* One image media fact's loadable source into source, or "". */
static void fact_source(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int fact, char *source)
{
    unsigned int type;
    unsigned int value;
    source[0] = '\0';
    /* Only pictures the Amiga decodes. */
    if (oc_json_object_get(json, tokens, count, fact, "contentType", &type) != OC_JSON_OK ||
        !(oc_json_token_equals(json, &tokens[type], "image/png") ||
          oc_json_token_equals(json, &tokens[type], "image/jpeg") ||
          oc_json_token_equals(json, &tokens[type], "image/jpg")))
        return;
    if (oc_json_object_get(json, tokens, count, fact, "url", &value) != OC_JSON_OK ||
        !copy_whole(json, &tokens[value], source, OC_CHAT_MEDIA_SOURCE_CAPACITY) ||
        !oc_chat_media_source_valid(source))
        source[0] = '\0';
}

/*
 * Every image media fact of the message, in order, as the entry's media
 * list in the page's pool (oc_chat_history_entry), with the message id.
 * A list that does not fit the pool is not kept at all.
 */
static void message_media(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int message, oc_chat_history_page *page, oc_chat_history_entry *entry)
{
    char source[OC_CHAT_MEDIA_SOURCE_CAPACITY];
    unsigned int meta;
    unsigned int array;
    unsigned int fact;
    unsigned int value;
    unsigned int index;
    unsigned int listed;
    unsigned int loadable;
    size_t start;
    size_t used;
    entry->media_count = 0U;
    entry->media_offset = 0U;
    entry->media_bytes = 0U;
    entry->message_id[0] = '\0';
    meta = message_meta(json, tokens, count, message);
    if (meta == 0U ||
        oc_json_object_get(json, tokens, count, meta, "id", &value) != OC_JSON_OK ||
        !copy_whole(json, &tokens[value], entry->message_id, OC_CHAT_MESSAGE_ID_CAPACITY) ||
        !oc_chat_message_id_valid(entry->message_id) ||
        oc_json_object_get(json, tokens, count, meta, "media", &array) != OC_JSON_OK ||
        tokens[array].type != OC_JSON_ARRAY) {
        entry->message_id[0] = '\0';
        return;
    }
    start = page->media_used;
    used = start;
    listed = 0U;
    loadable = 0U;
    for (index = 0U; listed < OC_CHAT_MEDIA_PER_MESSAGE &&
            oc_json_array_get(tokens, count, array, index, &fact) == OC_JSON_OK; index++) {
        size_t length;
        if (!is_image_object(json, tokens, count, fact, "kind")) continue;
        fact_source(json, tokens, count, fact, source);
        length = strlen(source);
        if (used + length + 1U > sizeof(page->media)) {
            /* No room: the message keeps no list (its pictures their mark). */
            loadable = 0U;
            break;
        }
        memcpy(page->media + used, source, length + 1U);
        used += length + 1U;
        listed++;
        if (length != 0U) loadable++;
    }
    if (loadable == 0U) {
        entry->message_id[0] = '\0';
        return;
    }
    entry->media_count = listed;
    entry->media_offset = start;
    entry->media_bytes = used - start;
    page->media_used = used;
}

/* The idempotency key a history message names: 1 when it names one; key
 * gets it, or "" when it does not fit. */
static int message_key(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int message, char *key, size_t capacity)
{
    unsigned int meta;
    unsigned int value;
    int cut;
    key[0] = '\0';
    meta = message_meta(json, tokens, count, message);
    if ((meta == 0U ||
            oc_json_object_get(json, tokens, count, meta, "idempotencyKey", &value) != OC_JSON_OK) &&
        oc_json_object_get(json, tokens, count, message, "idempotencyKey", &value) != OC_JSON_OK)
        return 0;
    if (tokens[value].type != OC_JSON_STRING) return 0;
    cut = 0;
    if (oc_json_copy_string_prefix(json, &tokens[value], key, capacity, &cut) != OC_JSON_OK || cut)
        key[0] = '\0';
    return 1;
}

/*
 * Returns the label for a displayable message and its content token, else
 * NULL. With images (the window's history pages), a user message that has
 * pictures is displayable without text too and its pictures are counted.
 */
static const char *history_entry(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int message,
    const char *user_label,
    const char *assistant_label,
    unsigned int *content,
    history_images *images)
{
    unsigned int role;
    const char *label;
    if (images != NULL) {
        images->count = 0U;
        images->width = 0UL;
        images->height = 0UL;
    }
    if (tokens[message].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, message, "role", &role) != OC_JSON_OK ||
        oc_json_object_get(json, tokens, count, message, "content", content) != OC_JSON_OK)
        return NULL;
    if (oc_json_token_equals(json, &tokens[role], "user")) label = user_label;
    else if (oc_json_token_equals(json, &tokens[role], "assistant")) label = assistant_label;
    else return NULL;
    if (images != NULL && label == user_label) {
        count_images(json, tokens, count, message, *content, images);
        if (images->count != 0U) return label;
    }
    return message_text_bound(json, tokens, count, *content) != 0U ? label : NULL;
}

static int append_text(char *output, size_t capacity, size_t *used, const char *text)
{
    size_t length;
    length = strlen(text);
    if (*used + length >= capacity) return 0;
    memcpy(output + *used, text, length + 1U);
    *used += length;
    return 1;
}

oc_result oc_chat_format_history(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    const char *user_label,
    const char *assistant_label,
    char *output,
    size_t output_capacity,
    unsigned int *included,
    int *truncated)
{
    unsigned int count;
    unsigned int payload;
    unsigned int messages;
    unsigned int has_more;
    unsigned int message;
    unsigned int content;
    unsigned int total;
    unsigned int first;
    unsigned int index;
    size_t budget;
    size_t used;
    oc_result result;
    const char *label;
    if (!required_text(user_label) || !required_text(assistant_label) || output == NULL ||
        output_capacity < 64U || included == NULL || truncated == NULL)
        return OC_INVALID_ARGUMENT;
    output[0] = '\0';
    *included = 0U;
    *truncated = 0;
    result = response_payload(json, json_length, request_id, tokens, token_capacity, &count, &payload);
    if (result != OC_OK) return result;
    if (oc_json_object_get(json, tokens, count, payload, "hasMore", &has_more) == OC_JSON_OK &&
        oc_json_token_equals(json, &tokens[has_more], "true"))
        *truncated = 1;
    if (oc_json_object_get(json, tokens, count, payload, "messages", &messages) != OC_JSON_OK ||
        tokens[messages].type != OC_JSON_ARRAY)
        return OC_INVALID_ARGUMENT;
    total = tokens[messages].children;
    /* Walk back from the newest message to find how many fit. */
    first = total;
    budget = 0U;
    for (index = total; index > 0U; index--) {
        size_t block;
        if (oc_json_array_get(tokens, count, messages, index - 1U, &message) != OC_JSON_OK)
            return OC_INVALID_ARGUMENT;
        label = history_entry(json, tokens, count, message, user_label, assistant_label, &content,
            NULL);
        if (label == NULL) continue;
        block = strlen(label) + 4U + message_text_bound(json, tokens, count, content);
        if (budget + block >= output_capacity) {
            if (first == total) first = index - 1U;
            else *truncated = 1;
            break;
        }
        budget += block;
        first = index - 1U;
    }
    used = 0U;
    for (index = first; index < total; index++) {
        int cut;
        if (oc_json_array_get(tokens, count, messages, index, &message) != OC_JSON_OK)
            return OC_INVALID_ARGUMENT;
        label = history_entry(json, tokens, count, message, user_label, assistant_label, &content,
            NULL);
        if (label == NULL) continue;
        if (!append_text(output, output_capacity, &used, label) ||
            !append_text(output, output_capacity, &used, ":\n")) {
            *truncated = 1;
            break;
        }
        cut = 0;
        if (output_capacity - used < 3U) {
            *truncated = 1;
            break;
        }
        /* Leave room for the separator so a cut message still ends cleanly. */
        if (copy_content_text(json, tokens, count, content, output + used,
                output_capacity - used - 2U, &cut) != OC_OK)
            return OC_INVALID_ARGUMENT;
        used += strlen(output + used);
        (void)append_text(output, output_capacity, &used, "\n\n");
        (*included)++;
        if (cut) {
            *truncated = 1;
            break;
        }
    }
    return OC_OK;
}

/* __openclaw.seq of a history message, 0 when absent. */
static unsigned long message_seq(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int message)
{
    unsigned int meta;
    unsigned int value;
    unsigned long seq;
    if (tokens[message].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, message, "__openclaw", &meta) != OC_JSON_OK ||
        tokens[meta].type != OC_JSON_OBJECT ||
        oc_json_object_get(json, tokens, count, meta, "seq", &value) != OC_JSON_OK ||
        oc_json_get_ulong(json, &tokens[value], &seq) != OC_JSON_OK)
        return 0UL;
    return seq;
}

oc_result oc_chat_decode_history_page(
    const char *json,
    size_t json_length,
    const char *request_id,
    unsigned long request_offset,
    oc_json_token *tokens,
    unsigned int token_capacity,
    const char *user_label,
    const char *assistant_label,
    char *text,
    size_t text_capacity,
    oc_chat_history_page *page)
{
    unsigned int count;
    history_images images;
    unsigned int payload;
    unsigned int messages;
    unsigned int value;
    unsigned int message;
    unsigned int content;
    unsigned int index;
    size_t used;
    oc_result result;
    const char *label;
    if (!required_text(user_label) || !required_text(assistant_label) || text == NULL ||
        text_capacity == 0U || page == NULL)
        return OC_INVALID_ARGUMENT;
    memset(page, 0, sizeof(*page));
    text[0] = '\0';
    result = response_payload(json, json_length, request_id, tokens, token_capacity, &count, &payload);
    if (result != OC_OK) return result;
    if (oc_json_object_get(json, tokens, count, payload, "messages", &messages) != OC_JSON_OK ||
        tokens[messages].type != OC_JSON_ARRAY)
        return OC_INVALID_ARGUMENT;
    if (oc_json_object_get(json, tokens, count, payload, "hasMore", &value) == OC_JSON_OK &&
        oc_json_token_equals(json, &tokens[value], "true"))
        page->has_more = 1;
    if (oc_json_object_get(json, tokens, count, payload, "totalMessages", &value) == OC_JSON_OK)
        (void)oc_json_get_ulong(json, &tokens[value], &page->total_messages);
    page->messages = tokens[messages].children;
    if (page->has_more) {
        if (oc_json_object_get(json, tokens, count, payload, "nextOffset", &value) != OC_JSON_OK ||
            oc_json_get_ulong(json, &tokens[value], &page->next_offset) != OC_JSON_OK)
            page->next_offset = request_offset + page->messages;
        /* A page that does not move back would be requested forever. */
        if (page->next_offset <= request_offset) page->has_more = 0;
    }
    if (!page->has_more) page->next_offset = 0UL;
    used = 0U;
    for (index = 0U; oc_json_array_get(tokens, count, messages, index, &message) == OC_JSON_OK; index++) {
        unsigned long seq;
        size_t start;
        int cut;
        seq = message_seq(json, tokens, count, message);
        if (seq != 0UL) {
            if (page->oldest_seq == 0UL || seq < page->oldest_seq) page->oldest_seq = seq;
            if (seq > page->newest_seq) page->newest_seq = seq;
        }
        label = history_entry(json, tokens, count, message, user_label, assistant_label, &content,
            &images);
        if (label == NULL) continue;
        if (page->count >= OC_CHAT_HISTORY_PAGE_ENTRIES || page->truncated) {
            page->truncated = 1;
            continue;
        }
        start = used;
        if (!append_text(text, text_capacity, &used, label) ||
            !append_text(text, text_capacity, &used, ":\n") ||
            text_capacity - used < 3U) {
            text[start] = '\0';
            used = start;
            page->truncated = 1;
            continue;
        }
        cut = 0;
        if (copy_content_text(json, tokens, count, content, text + used,
                text_capacity - used - 2U, &cut) != OC_OK)
            return OC_INVALID_ARGUMENT;
        used += strlen(text + used);
        (void)append_text(text, text_capacity, &used, "\n\n");
        if (cut) page->truncated = 1;
        page->entries[page->count].seq = seq;
        page->entries[page->count].offset = start;
        page->entries[page->count].length = used - start;
        page->entries[page->count].user = label == user_label;
        page->entries[page->count].images = images.count;
        page->entries[page->count].image_width = images.width;
        page->entries[page->count].image_height = images.height;
        page->entries[page->count].has_key = label == user_label &&
            message_key(json, tokens, count, message, page->entries[page->count].key,
                sizeof(page->entries[page->count].key));
        page->entries[page->count].media_count = 0U;
        page->entries[page->count].message_id[0] = '\0';
        if (label == user_label && images.count != 0U)
            message_media(json, tokens, count, message, page, &page->entries[page->count]);
        page->count++;
    }
    return OC_OK;
}

void oc_chat_history_attempt_start(oc_chat_history_attempt *attempt, unsigned int limit)
{
    if (attempt == NULL) return;
    attempt->max_bytes = OC_CHAT_HISTORY_PAGE_BYTES;
    attempt->limit = limit == 0U || limit > 200U ? 200U : limit;
}

int oc_chat_history_attempt_shrink(oc_chat_history_attempt *attempt)
{
    if (attempt == NULL) return 0;
    if (attempt->max_bytes / 2U >= OC_CHAT_HISTORY_MIN_PAGE_BYTES) {
        attempt->max_bytes /= 2U;
        return 1;
    }
    if (attempt->limit > 1U) {
        attempt->limit = 1U;
        return 1;
    }
    return 0;
}

oc_result oc_chat_history_placeholder_page(
    char *text,
    size_t text_capacity,
    unsigned long request_offset,
    oc_chat_history_page *page)
{
    /* The page is UTF-8: the catalog text is converted, then a blank line. */
    char placeholder[OC_CHAT_PLACEHOLDER_CAPACITY];
    size_t length;
    length = oc_text_latin1_to_utf8(placeholder, sizeof(placeholder) - 2U,
        oc_text(MSG_HISTORY_SKIPPED));
    placeholder[length++] = '\n';
    placeholder[length++] = '\n';
    placeholder[length] = '\0';
    if (text == NULL || page == NULL || text_capacity < length + 1U) return OC_INVALID_ARGUMENT;
    memset(page, 0, sizeof(*page));
    memcpy(text, placeholder, length + 1U);
    page->count = 1U;
    page->messages = 1U;
    page->entries[0].length = length;
    page->skipped = 1U;
    /* The next older page starts behind the skipped message. */
    page->has_more = 1;
    page->next_offset = request_offset + 1UL;
    return OC_OK;
}

static void trim_text(char *text)
{
    size_t start;
    size_t length;
    start = 0U;
    while (text[start] == ' ' || text[start] == '\t' || text[start] == '\n' || text[start] == '\r')
        start++;
    length = strlen(text + start);
    while (length != 0U && (text[start + length - 1U] == ' ' || text[start + length - 1U] == '\t' ||
            text[start + length - 1U] == '\n' || text[start + length - 1U] == '\r'))
        length--;
    memmove(text, text + start, length);
    text[length] = '\0';
}

/* 1 when key holds a non-empty string that fits whole; output is "" otherwise. */
static int optional_string(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int object,
    const char *key,
    char *output,
    size_t capacity)
{
    unsigned int value;
    output[0] = '\0';
    if (oc_json_object_get(json, tokens, count, object, key, &value) != OC_JSON_OK ||
        tokens[value].type != OC_JSON_STRING ||
        oc_json_copy_string(json, &tokens[value], output, capacity) != OC_JSON_OK) {
        output[0] = '\0';
        return 0;
    }
    trim_text(output);
    return output[0] != '\0';
}

/* Present and not null. */
static int present(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int object,
    const char *key)
{
    unsigned int value;
    return oc_json_object_get(json, tokens, count, object, key, &value) == OC_JSON_OK &&
        !oc_json_token_equals(json, &tokens[value], "null");
}

static int find_entry(const oc_chat_session_entry *entries, unsigned int count, const char *key)
{
    unsigned int i;
    for (i = 0U; i < count; i++) {
        if (strcmp(entries[i].key, key) == 0) return (int)i;
    }
    return -1;
}

/* "subagent:..." or "agent:<id>:subagent:...": a transient run, not a chat. */
static int child_is_run(const char *key)
{
    const char *rest;
    if (strncmp(key, "subagent:", 9U) == 0) return 1;
    if (strncmp(key, "agent:", 6U) != 0) return 0;
    rest = strchr(key + 6, ':');
    return rest != NULL && rest != key + 6 && strncmp(rest + 1, "subagent:", 9U) == 0;
}

static int true_member(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int object,
    const char *key)
{
    unsigned int value;
    return oc_json_object_get(json, tokens, count, object, key, &value) == OC_JSON_OK &&
        oc_json_token_equals(json, &tokens[value], "true");
}

/* Non-run childSessions keys of one row, capped at 255. */
static unsigned int count_chat_children(
    const char *json,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int row)
{
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned int children;
    unsigned int child;
    unsigned int k;
    unsigned int found;
    found = 0U;
    if (oc_json_object_get(json, tokens, count, row, "childSessions", &children) != OC_JSON_OK ||
        tokens[children].type != OC_JSON_ARRAY)
        return 0U;
    for (k = 0U; found < 255U &&
            oc_json_array_get(tokens, count, children, k, &child) == OC_JSON_OK; k++) {
        /* A key that does not fit is still a child: count it. */
        if (tokens[child].type != OC_JSON_STRING) continue;
        if (oc_json_copy_string(json, &tokens[child], key, sizeof(key)) == OC_JSON_OK) {
            trim_text(key);
            if (key[0] == '\0' || child_is_run(key)) continue;
        }
        found++;
    }
    return found;
}

/*
 * The Gateway also links children from the parent's side (childSessions).
 * Like the macOS sidebarChildKeys, such a link applies only when the child
 * names no parent of its own (or names this one).
 */
static void link_listed_children(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int sessions,
    oc_chat_session_entry *entries,
    unsigned int count)
{
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned int index;
    unsigned int row;
    for (index = 0U; oc_json_array_get(tokens, token_count, sessions, index, &row) == OC_JSON_OK; index++) {
        unsigned int children;
        unsigned int child;
        unsigned int k;
        int parent;
        if (tokens[row].type != OC_JSON_OBJECT ||
            !optional_string(json, tokens, token_count, row, "key", key, sizeof(key)) ||
            (parent = find_entry(entries, count, key)) < 0 ||
            oc_json_object_get(json, tokens, token_count, row, "childSessions", &children) != OC_JSON_OK ||
            tokens[children].type != OC_JSON_ARRAY)
            continue;
        for (k = 0U; oc_json_array_get(tokens, token_count, children, k, &child) == OC_JSON_OK; k++) {
            int found;
            if (tokens[child].type != OC_JSON_STRING ||
                oc_json_copy_string(json, &tokens[child], key, sizeof(key)) != OC_JSON_OK)
                continue;
            trim_text(key);
            found = find_entry(entries, count, key);
            if (found < 0 || found == parent || entries[found].parent[0] != '\0') continue;
            strcpy(entries[found].parent, entries[parent].key);
            entries[found].flags |= OC_CHAT_SESSION_LISTED_CHILD;
        }
    }
}

oc_result oc_chat_decode_sessions(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_session_entry *entries,
    unsigned int entry_capacity,
    unsigned int *count)
{
    return oc_chat_decode_sessions_page(json, json_length, request_id, tokens,
        token_capacity, entries, entry_capacity, count, NULL);
}

oc_result oc_chat_decode_sessions_page(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_session_entry *entries,
    unsigned int entry_capacity,
    unsigned int *count,
    oc_chat_sessions_page *page)
{
    static const char *const label_keys[] = { "label", "displayName", "derivedTitle" };
    unsigned int token_count;
    unsigned int payload;
    unsigned int sessions;
    unsigned int row;
    unsigned int value;
    unsigned int index;
    unsigned int k;
    oc_result result;
    char spawned_by[OC_CHAT_SESSION_CAPACITY];
    char word[16];
    if (entries == NULL || entry_capacity == 0U || count == NULL) return OC_INVALID_ARGUMENT;
    *count = 0U;
    result = response_payload(json, json_length, request_id, tokens, token_capacity, &token_count, &payload);
    if (result != OC_OK) return result;
    if (oc_json_object_get(json, tokens, token_count, payload, "sessions", &sessions) != OC_JSON_OK ||
        tokens[sessions].type != OC_JSON_ARRAY)
        return OC_INVALID_ARGUMENT;
    if (page != NULL) {
        unsigned long number;
        page->has_more = oc_json_object_get(json, tokens, token_count, payload, "hasMore",
            &value) == OC_JSON_OK && oc_json_token_equals(json, &tokens[value], "true");
        page->next_offset = 0UL;
        page->total = 0UL;
        if (oc_json_object_get(json, tokens, token_count, payload, "nextOffset", &value) == OC_JSON_OK &&
            oc_json_get_ulong(json, &tokens[value], &number) == OC_JSON_OK)
            page->next_offset = number;
        else page->has_more = 0;
        if (oc_json_object_get(json, tokens, token_count, payload, "totalCount", &value) == OC_JSON_OK &&
            oc_json_get_ulong(json, &tokens[value], &number) == OC_JSON_OK)
            page->total = number;
    }
    for (index = 0U; *count < entry_capacity &&
            oc_json_array_get(tokens, token_count, sessions, index, &row) == OC_JSON_OK; index++) {
        oc_chat_session_entry *entry;
        int cut;
        entry = &entries[*count];
        if (tokens[row].type != OC_JSON_OBJECT ||
            copy_field(json, tokens, token_count, row, "key", entry->key, sizeof(entry->key), 1) != OC_OK ||
            entry->key[0] == '\0')
            continue;
        entry->label[0] = '\0';
        entry->flags = 0U;
        /* Like the macOS sidebar, a name that merely repeats the key is no title. */
        for (k = 0U; k < sizeof(label_keys) / sizeof(label_keys[0]) && entry->label[0] == '\0'; k++) {
            if (oc_json_object_get(json, tokens, token_count, row, label_keys[k], &value) == OC_JSON_OK &&
                tokens[value].type == OC_JSON_STRING) {
                (void)oc_json_copy_string_prefix(json, &tokens[value], entry->label,
                    sizeof(entry->label), &cut);
                trim_text(entry->label);
                if (strcmp(entry->label, entry->key) == 0) entry->label[0] = '\0';
                /* label and displayName are saved names; derivedTitle is a preview. */
                if (entry->label[0] != '\0' && k < 2U) entry->flags |= OC_CHAT_SESSION_NAMED;
            }
        }
        if (entry->label[0] != '\0') {
            entry->flags |= OC_CHAT_SESSION_TITLED;
        } else {
            /* Session keys are ASCII identifiers, so a byte cut is safe. */
            strncpy(entry->label, entry->key, sizeof(entry->label) - 1U);
            entry->label[sizeof(entry->label) - 1U] = '\0';
        }
        optional_string(json, tokens, token_count, row, "parentSessionKey",
            entry->parent, sizeof(entry->parent));
        if (optional_string(json, tokens, token_count, row, "spawnedBy",
                spawned_by, sizeof(spawned_by))) {
            entry->flags |= OC_CHAT_SESSION_SPAWNED;
            if (entry->parent[0] == '\0') strcpy(entry->parent, spawned_by);
        }
        optional_string(json, tokens, token_count, row, "category",
            entry->category, sizeof(entry->category));
        if (optional_string(json, tokens, token_count, row, "kind", word, sizeof(word)) &&
            strcmp(word, "group") == 0)
            entry->flags |= OC_CHAT_SESSION_GROUP_KIND;
        if (optional_string(json, tokens, token_count, row, "createdVia", word, sizeof(word)) &&
            strcmp(word, "operator") == 0)
            entry->flags |= OC_CHAT_SESSION_OPERATOR;
        if (oc_json_object_get(json, tokens, token_count, row, "pinned", &value) == OC_JSON_OK &&
            oc_json_token_equals(json, &tokens[value], "true"))
            entry->flags |= OC_CHAT_SESSION_PINNED;
        if (present(json, tokens, token_count, row, "worktree") ||
            present(json, tokens, token_count, row, "repository") ||
            present(json, tokens, token_count, row, "execNode"))
            entry->flags |= OC_CHAT_SESSION_CODING;
        /* Lifecycle identity and state for archive/restore. */
        optional_string(json, tokens, token_count, row, "sessionId",
            entry->session_id, sizeof(entry->session_id));
        optional_string(json, tokens, token_count, row, "lifecycleRevision",
            entry->lifecycle, sizeof(entry->lifecycle));
        if (true_member(json, tokens, token_count, row, "archived"))
            entry->flags |= OC_CHAT_SESSION_ARCHIVED;
        if (true_member(json, tokens, token_count, row, "isMain"))
            entry->flags |= OC_CHAT_SESSION_MAIN;
        if (true_member(json, tokens, token_count, row, "hasActiveRun") ||
            true_member(json, tokens, token_count, row, "hasActiveSubagentRun") ||
            (optional_string(json, tokens, token_count, row, "status", word, sizeof(word)) &&
             (strcmp(word, "running") == 0 || strcmp(word, "queued") == 0)))
            entry->flags |= OC_CHAT_SESSION_ACTIVE;
        /* Confirmed running: the Gateway's live owner reports an active run
         * of this chat itself (hasActiveRun) in state running. A queued run,
         * a subagent's run, or a persisted status without a live owner is
         * not this chat running now. */
        if (true_member(json, tokens, token_count, row, "hasActiveRun") &&
            optional_string(json, tokens, token_count, row, "status", word, sizeof(word)) &&
            strcmp(word, "running") == 0)
            entry->flags |= OC_CHAT_SESSION_RUNNING;
        /* Linked children working now (live Gateway aggregate); the chat's
         * own run state above is unaffected. */
        if (true_member(json, tokens, token_count, row, "hasActiveSubagentRun"))
            entry->flags |= OC_CHAT_SESSION_CHILDREN_ACTIVE;
        if (oc_json_object_get(json, tokens, token_count, row, "hasActiveRun", &value) == OC_JSON_OK) {
            if (oc_json_token_equals(json, &tokens[value], "false"))
                entry->flags |= OC_CHAT_SESSION_IDLE;
        } else if (!(optional_string(json, tokens, token_count, row, "status", word, sizeof(word)) &&
                (strcmp(word, "running") == 0 || strcmp(word, "queued") == 0))) {
            entry->flags |= OC_CHAT_SESSION_IDLE;
        }
        entry->child_count = count_chat_children(json, tokens, token_count, row);
        (*count)++;
    }
    link_listed_children(json, tokens, token_count, sessions, entries, *count);
    return OC_OK;
}

oc_result oc_chat_decode_session_available(const char *json, size_t length,
    const char *request_id, oc_json_token *tokens, unsigned int capacity,
    const char *session_key, int *available)
{
    unsigned int count, payload, row, archived;
    char key[OC_CHAT_SESSION_CAPACITY];
    oc_result result;
    if (available == NULL || !required_text(session_key)) return OC_INVALID_ARGUMENT;
    result = response_payload(json, length, request_id, tokens, capacity, &count, &payload);
    if (result != OC_OK) return result;
    if (oc_json_object_get(json, tokens, count, payload, "session", &row) != OC_JSON_OK)
        return OC_INVALID_ARGUMENT;
    if (tokens[row].type == OC_JSON_PRIMITIVE &&
            oc_json_token_equals(json, &tokens[row], "null")) {
        *available = 0;
        return OC_OK;
    }
    /* The Gateway answers with the canonical key (review A-03). */
    if (tokens[row].type != OC_JSON_OBJECT ||
            !optional_string(json, tokens, count, row, "key", key, sizeof(key)) ||
            !oc_chat_session_keys_match(key, session_key)) return OC_INVALID_ARGUMENT;
    *available = 1;
    if (oc_json_object_get(json, tokens, count, row, "archived", &archived) == OC_JSON_OK) {
        if (tokens[archived].type != OC_JSON_PRIMITIVE) return OC_INVALID_ARGUMENT;
        if (oc_json_token_equals(json, &tokens[archived], "true")) *available = 0;
        else if (!oc_json_token_equals(json, &tokens[archived], "false")) return OC_INVALID_ARGUMENT;
    }
    return OC_OK;
}

oc_result oc_chat_decode_create_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    char *key,
    size_t key_capacity)
{
    unsigned int count;
    unsigned int payload;
    oc_result result;
    if (key == NULL || key_capacity == 0U) return OC_INVALID_ARGUMENT;
    key[0] = '\0';
    result = response_payload(json, json_length, request_id, tokens, token_capacity, &count, &payload);
    if (result != OC_OK) return result;
    if (!optional_string(json, tokens, count, payload, "key", key, key_capacity))
        return OC_INVALID_ARGUMENT;
    return OC_OK;
}

oc_result oc_chat_decode_success_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity)
{
    unsigned int count;
    unsigned int payload;
    return response_payload(json, json_length, request_id, tokens, token_capacity,
        &count, &payload);
}

oc_result oc_chat_decode_response_error(
    const char *json,
    size_t json_length,
    const char *request_id,
    char *message,
    size_t message_capacity)
{
    oc_json_token tokens[OC_CHAT_TOKEN_CAPACITY];
    unsigned int count;
    unsigned int value;
    unsigned int error;
    char type[8];
    char id[OC_CHAT_ID_CAPACITY];
    int cut;
    if (json == NULL || !required_text(request_id) || message == NULL || message_capacity == 0U)
        return OC_INVALID_ARGUMENT;
    message[0] = '\0';
    if (oc_json_parse(json, json_length, tokens, OC_CHAT_TOKEN_CAPACITY, OC_CHAT_HISTORY_DEPTH, &count) != OC_JSON_OK ||
        tokens[0].type != OC_JSON_OBJECT ||
        copy_field(json, tokens, count, 0U, "type", type, sizeof(type), 1) != OC_OK ||
        strcmp(type, "res") != 0 ||
        copy_field(json, tokens, count, 0U, "id", id, sizeof(id), 1) != OC_OK ||
        strcmp(id, request_id) != 0 ||
        oc_json_object_get(json, tokens, count, 0U, "ok", &value) != OC_JSON_OK ||
        !oc_json_token_equals(json, &tokens[value], "false"))
        return OC_INVALID_ARGUMENT;
    if (oc_json_object_get(json, tokens, count, 0U, "error", &error) == OC_JSON_OK &&
        tokens[error].type == OC_JSON_OBJECT &&
        oc_json_object_get(json, tokens, count, error, "message", &value) == OC_JSON_OK &&
        tokens[value].type == OC_JSON_STRING)
        (void)oc_json_copy_string_prefix(json, &tokens[value], message, message_capacity, &cut);
    return OC_OK;
}
