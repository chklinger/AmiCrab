#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_term_proto.h"
#include "openclaw/oc_term_screen.h"

/* --- Builders ---------------------------------------------------------- */

static int id_ok(const char *text)
{
    return text != NULL && text[0] != '\0';
}

static void begin(oc_buffer *b, const char *id, const char *method)
{
    oc_buffer_append_text(b, "{\"type\":\"req\",\"id\":");
    oc_buffer_append_json_string(b, id);
    oc_buffer_append_text(b, ",\"method\":\"");
    oc_buffer_append_text(b, method);
    oc_buffer_append_text(b, "\",\"params\":{");
}

static size_t finish(oc_buffer *b)
{
    oc_buffer_append_text(b, "}}");
    return oc_buffer_finish(b) ? b->length : 0U;
}

static int dimension_ok(unsigned int value)
{
    return value >= 1U && value <= 2000U;
}

static int agent_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* The Gateway's strict agent id: [a-z0-9][a-z0-9_-]{0,63}, any case. */
int oc_term_agent_id_valid(const char *agent_id)
{
    size_t n;
    if (agent_id == NULL || agent_id[0] == '\0' || agent_id[0] == '_' || agent_id[0] == '-') return 0;
    for (n = 0U; agent_id[n] != '\0'; n++)
        if (n >= OC_TERM_AGENT_CAPACITY - 1U || !agent_char(lower(agent_id[n]))) return 0;
    return 1;
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

oc_term_agent_result oc_term_agent_of_session(const char *session_key, char *agent_id, size_t capacity)
{
    const char *start;
    const char *end;
    const char *colon;
    size_t n;
    size_t i;
    if (agent_id != NULL && capacity > 0U) agent_id[0] = '\0';
    if (agent_id == NULL || capacity < OC_TERM_AGENT_CAPACITY || session_key == NULL)
        return OC_TERM_AGENT_INVALID;
    while (is_space(*session_key)) session_key++;
    for (i = 0U; i < 6U; i++)
        if (session_key[i] == '\0' || lower(session_key[i]) != "agent:"[i]) return OC_TERM_AGENT_NONE;
    start = session_key + 6;
    colon = strchr(start, ':');
    /* "agent:<id>" without a rest is not an agent key for the Gateway. */
    if (colon == NULL) return OC_TERM_AGENT_NONE;
    end = colon;
    while (start < end && is_space(*start)) start++;
    while (end > start && is_space(end[-1])) end--;
    if (start == end || colon[1] == '\0' || colon[1] == ':' || is_space(colon[1])) return OC_TERM_AGENT_INVALID;
    n = (size_t)(end - start);
    if (n >= OC_TERM_AGENT_CAPACITY) return OC_TERM_AGENT_INVALID;
    for (i = 0U; i < n; i++) agent_id[i] = lower(start[i]);
    agent_id[n] = '\0';
    if (!oc_term_agent_id_valid(agent_id)) {
        agent_id[0] = '\0';
        return OC_TERM_AGENT_INVALID;
    }
    return OC_TERM_AGENT_FOUND;
}

size_t oc_term_build_open(char *output, size_t capacity, const char *id, const char *agent_id,
    unsigned int cols, unsigned int rows)
{
    oc_buffer b;
    if (!id_ok(id) || !dimension_ok(cols) || !dimension_ok(rows)) return 0U;
    if (agent_id != NULL && agent_id[0] != '\0' && !oc_term_agent_id_valid(agent_id)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "terminal.open");
    if (agent_id != NULL && agent_id[0] != '\0') {
        oc_buffer_append_text(&b, "\"agentId\":");
        oc_buffer_append_json_string(&b, agent_id);
        oc_buffer_append_char(&b, ',');
    }
    oc_buffer_append_text(&b, "\"cols\":");
    oc_buffer_append_ulong(&b, cols);
    oc_buffer_append_text(&b, ",\"rows\":");
    oc_buffer_append_ulong(&b, rows);
    return finish(&b);
}

/* Length of a valid UTF-8 sequence at data[0..available), 0 if invalid. */
static size_t utf8_sequence(const unsigned char *data, size_t available)
{
    unsigned long code;
    size_t need;
    size_t i;
    unsigned char b = data[0];
    if (b < 0x80U) return 1U;
    if (b >= 0xC2U && b <= 0xDFU) { need = 1U; code = b & 0x1FU; }
    else if (b >= 0xE0U && b <= 0xEFU) { need = 2U; code = b & 0x0FU; }
    else if (b >= 0xF0U && b <= 0xF4U) { need = 3U; code = b & 0x07U; }
    else return 0U;
    if (need >= available) return 0U;
    for (i = 1U; i <= need; i++) {
        if ((data[i] & 0xC0U) != 0x80U) return 0U;
        code = (code << 6) | (unsigned long)(data[i] & 0x3FU);
    }
    if ((need == 2U && code < 0x800UL) || (need == 3U && code < 0x10000UL) ||
        (code >= 0xD800UL && code <= 0xDFFFUL) || code > 0x10FFFFUL)
        return 0U;
    return need + 1U;
}

size_t oc_term_build_input(char *output, size_t capacity, const char *id, const char *session_id,
    const unsigned char *data, size_t length)
{
    static const char hex[] = "0123456789abcdef";
    oc_buffer b;
    size_t i;
    if (!id_ok(id) || !id_ok(session_id) || (data == NULL && length != 0U)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "terminal.input");
    oc_buffer_append_text(&b, "\"sessionId\":");
    oc_buffer_append_json_string(&b, session_id);
    oc_buffer_append_text(&b, ",\"data\":\"");
    i = 0U;
    while (i < length && !b.failed) {
        unsigned char c = data[i];
        size_t n;
        if (c == '"' || c == '\\') {
            oc_buffer_append_char(&b, '\\');
            oc_buffer_append_char(&b, (char)c);
            i++;
        } else if (c < 0x20U || c == 0x7FU) {
            oc_buffer_append_text(&b, "\\u00");
            oc_buffer_append_char(&b, hex[(c >> 4) & 0x0FU]);
            oc_buffer_append_char(&b, hex[c & 0x0FU]);
            i++;
        } else if (c < 0x80U) {
            oc_buffer_append_char(&b, (char)c);
            i++;
        } else {
            n = utf8_sequence(data + i, length - i);
            if (n == 0U) {
                oc_buffer_append_text(&b, "\\ufffd");
                i++;
            } else {
                size_t k;
                for (k = 0U; k < n; k++) oc_buffer_append_char(&b, (char)data[i + k]);
                i += n;
            }
        }
    }
    oc_buffer_append_char(&b, '"');
    return finish(&b);
}

size_t oc_term_build_resize(char *output, size_t capacity, const char *id, const char *session_id,
    unsigned int cols, unsigned int rows)
{
    oc_buffer b;
    if (!id_ok(id) || !id_ok(session_id) || !dimension_ok(cols) || !dimension_ok(rows)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "terminal.resize");
    oc_buffer_append_text(&b, "\"sessionId\":");
    oc_buffer_append_json_string(&b, session_id);
    oc_buffer_append_text(&b, ",\"cols\":");
    oc_buffer_append_ulong(&b, cols);
    oc_buffer_append_text(&b, ",\"rows\":");
    oc_buffer_append_ulong(&b, rows);
    return finish(&b);
}

size_t oc_term_build_close(char *output, size_t capacity, const char *id, const char *session_id)
{
    oc_buffer b;
    if (!id_ok(id) || !id_ok(session_id)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "terminal.close");
    oc_buffer_append_text(&b, "\"sessionId\":");
    oc_buffer_append_json_string(&b, session_id);
    return finish(&b);
}

size_t oc_term_build_scope_request(char *output, size_t capacity, const char *id)
{
    oc_buffer b;
    if (!id_ok(id)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "device.scopes.requestUpgrade");
    oc_buffer_append_text(&b, "\"scopes\":" OC_TERM_SCOPES_JSON);
    return finish(&b);
}

size_t oc_term_build_scope_wait(char *output, size_t capacity, const char *id, const char *request_id)
{
    oc_buffer b;
    if (!id_ok(id) || !id_ok(request_id)) return 0U;
    oc_buffer_init(&b, output, capacity);
    begin(&b, id, "device.scopes.waitUpgrade");
    oc_buffer_append_text(&b, "\"requestId\":");
    oc_buffer_append_json_string(&b, request_id);
    return finish(&b);
}

/* --- Strings ----------------------------------------------------------- */

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int read_hex4(const char *text, size_t length, size_t at, unsigned long *value)
{
    size_t i;
    unsigned long v = 0UL;
    if (at + 4U > length) return 0;
    for (i = 0U; i < 4U; i++) {
        int h = hex_value(text[at + i]);
        if (h < 0) return 0;
        v = (v << 4) | (unsigned long)h;
    }
    *value = v;
    return 1;
}

static size_t put_utf8(char *output, unsigned long code)
{
    if (code < 0x80UL) {
        output[0] = (char)code;
        return 1U;
    }
    if (code < 0x800UL) {
        output[0] = (char)(0xC0UL | (code >> 6));
        output[1] = (char)(0x80UL | (code & 0x3FUL));
        return 2U;
    }
    if (code < 0x10000UL) {
        output[0] = (char)(0xE0UL | (code >> 12));
        output[1] = (char)(0x80UL | ((code >> 6) & 0x3FUL));
        output[2] = (char)(0x80UL | (code & 0x3FUL));
        return 3U;
    }
    output[0] = (char)(0xF0UL | (code >> 18));
    output[1] = (char)(0x80UL | ((code >> 12) & 0x3FUL));
    output[2] = (char)(0x80UL | ((code >> 6) & 0x3FUL));
    output[3] = (char)(0x80UL | (code & 0x3FUL));
    return 4U;
}

size_t oc_term_json_unescape(char *text, size_t length)
{
    size_t in = 0U;
    size_t out = 0U;
    if (text == NULL) return 0U;
    while (in < length) {
        char c = text[in];
        if (c != '\\') {
            text[out++] = c;
            in++;
            continue;
        }
        if (in + 1U >= length) break;
        c = text[in + 1U];
        in += 2U;
        switch (c) {
        case 'n': text[out++] = '\n'; break;
        case 'r': text[out++] = '\r'; break;
        case 't': text[out++] = '\t'; break;
        case 'b': text[out++] = '\b'; break;
        case 'f': text[out++] = '\f'; break;
        case 'u': {
            unsigned long code;
            char bytes[4];
            size_t n;
            /* An escape is six bytes and decodes to at most three (or
             * twelve to four), so out stays behind in. */
            if (!read_hex4(text, length, in, &code)) {
                /* Never longer than what was read (two bytes). */
                text[out++] = '?';
                break;
            } else {
                in += 4U;
                if (code >= 0xD800UL && code <= 0xDBFFUL) {
                    unsigned long low;
                    if (in + 6U <= length && text[in] == '\\' && text[in + 1U] == 'u' &&
                        read_hex4(text, length, in + 2U, &low) && low >= 0xDC00UL && low <= 0xDFFFUL) {
                        in += 6U;
                        code = 0x10000UL + ((code - 0xD800UL) << 10) + (low - 0xDC00UL);
                    } else {
                        code = 0xFFFDUL;
                    }
                } else if (code >= 0xDC00UL && code <= 0xDFFFUL) {
                    code = 0xFFFDUL;
                }
            }
            n = put_utf8(bytes, code);
            memcpy(text + out, bytes, n);
            out += n;
            break;
        }
        default:
            text[out++] = c;
            break;
        }
    }
    return out;
}

size_t oc_term_text_for_display(const char *utf8, char *output, size_t capacity)
{
    const unsigned char *p = (const unsigned char *)utf8;
    size_t out = 0U;
    if (output == NULL || capacity == 0U) return 0U;
    output[0] = '\0';
    if (utf8 == NULL) return 0U;
    while (*p != 0U && out + 1U < capacity) {
        unsigned long code;
        unsigned int width;
        unsigned char g;
        size_t n = utf8_sequence(p, strlen((const char *)p));
        if (n == 0U) {
            code = 0xFFFDUL;
            n = 1U;
        } else if (n == 1U) {
            code = p[0];
        } else if (n == 2U) {
            code = ((unsigned long)(p[0] & 0x1FU) << 6) | (p[1] & 0x3FU);
        } else if (n == 3U) {
            code = ((unsigned long)(p[0] & 0x0FU) << 12) | ((unsigned long)(p[1] & 0x3FU) << 6) | (p[2] & 0x3FU);
        } else {
            code = ((unsigned long)(p[0] & 0x07U) << 18) | ((unsigned long)(p[1] & 0x3FU) << 12) |
                ((unsigned long)(p[2] & 0x3FU) << 6) | (p[3] & 0x3FU);
        }
        p += n;
        g = oc_term_glyph(code, &width);
        if (width == 0U) continue;
        output[out++] = (char)g;
    }
    output[out] = '\0';
    return out;
}

/* --- Decoding ---------------------------------------------------------- */

static void copy_token(const char *json, const oc_json_token *token, char *output, size_t capacity)
{
    int truncated;
    output[0] = '\0';
    if (token->type != OC_JSON_STRING) return;
    if (oc_json_copy_string_prefix(json, token, output, capacity, &truncated) != OC_JSON_OK)
        output[0] = '\0';
}

static int member(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int object, const char *key, unsigned int *value)
{
    return oc_json_object_get(json, tokens, count, object, key, value) == OC_JSON_OK;
}

static int primitive_is(const char *json, const oc_json_token *token, const char *text)
{
    return token->type == OC_JSON_PRIMITIVE && oc_json_token_equals(json, token, text);
}

static int read_long(const char *json, const oc_json_token *token, long *value)
{
    int i;
    int negative = 0;
    unsigned long v = 0UL;
    if (token->type != OC_JSON_PRIMITIVE || token->start >= token->end) return 0;
    i = token->start;
    if (json[i] == '-') {
        negative = 1;
        i++;
    }
    if (i >= token->end) return 0;
    for (; i < token->end; i++) {
        if (json[i] < '0' || json[i] > '9') return 0;
        v = v * 10UL + (unsigned long)(json[i] - '0');
        if (v > 0x7FFFFFFFUL) return 0;
    }
    *value = negative ? -(long)v : (long)v;
    return 1;
}

static void decode_error(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int error, char *code, char *detail, char *message)
{
    unsigned int value;
    unsigned int details;
    if (tokens[error].type != OC_JSON_OBJECT) return;
    if (member(json, tokens, count, error, "code", &value))
        copy_token(json, &tokens[value], code, OC_TERM_CODE_CAPACITY);
    if (member(json, tokens, count, error, "message", &value))
        copy_token(json, &tokens[value], message, OC_TERM_TEXT_CAPACITY);
    if (member(json, tokens, count, error, "details", &details) && tokens[details].type == OC_JSON_OBJECT &&
        member(json, tokens, count, details, "code", &value))
        copy_token(json, &tokens[value], detail, OC_TERM_CODE_CAPACITY);
}

static int array_has(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int array, const char *text)
{
    unsigned int i;
    unsigned int element;
    if (tokens[array].type != OC_JSON_ARRAY) return 0;
    for (i = 0U; oc_json_array_get(tokens, count, array, i, &element) == OC_JSON_OK; i++)
        if (tokens[element].type == OC_JSON_STRING && oc_json_token_equals(json, &tokens[element], text))
            return 1;
    return 0;
}

int oc_term_decode(char *message, size_t length, oc_json_token *tokens, unsigned int capacity,
    oc_term_frame *frame)
{
    unsigned int count;
    unsigned int value;
    unsigned int payload;
    if (message == NULL || tokens == NULL || frame == NULL) return 0;
    memset(frame, 0, sizeof(*frame));
    if (oc_json_parse(message, length, tokens, capacity, 16U, &count) != OC_JSON_OK || count == 0U ||
        tokens[0].type != OC_JSON_OBJECT)
        return 0;
    if (!member(message, tokens, count, 0U, "type", &value)) return 1;
    if (oc_json_token_equals(message, &tokens[value], "res")) {
        frame->kind = OC_TERM_FRAME_RESPONSE;
        if (member(message, tokens, count, 0U, "id", &value))
            copy_token(message, &tokens[value], frame->id, sizeof(frame->id));
        frame->ok = member(message, tokens, count, 0U, "ok", &value) &&
            primitive_is(message, &tokens[value], "true");
        if (member(message, tokens, count, 0U, "error", &value))
            decode_error(message, tokens, count, value, frame->error_code, frame->detail_code,
                frame->error_message);
        if (member(message, tokens, count, 0U, "payload", &payload) && tokens[payload].type == OC_JSON_OBJECT) {
            if (member(message, tokens, count, payload, "ok", &value) && tokens[value].type == OC_JSON_PRIMITIVE) {
                frame->has_payload_ok = 1;
                frame->payload_ok = primitive_is(message, &tokens[value], "true");
            }
            if (member(message, tokens, count, payload, "sessionId", &value))
                copy_token(message, &tokens[value], frame->session_id, sizeof(frame->session_id));
            if (member(message, tokens, count, payload, "requestId", &value))
                copy_token(message, &tokens[value], frame->request_id, sizeof(frame->request_id));
            if (member(message, tokens, count, payload, "status", &value))
                copy_token(message, &tokens[value], frame->status, sizeof(frame->status));
            if (member(message, tokens, count, payload, "shell", &value))
                copy_token(message, &tokens[value], frame->shell, sizeof(frame->shell));
            if (member(message, tokens, count, payload, "agentId", &value))
                copy_token(message, &tokens[value], frame->agent_id, sizeof(frame->agent_id));
            if (member(message, tokens, count, payload, "deviceToken", &value) &&
                tokens[value].type == OC_JSON_STRING &&
                (size_t)(tokens[value].end - tokens[value].start) < sizeof(frame->device_token)) {
                copy_token(message, &tokens[value], frame->device_token, sizeof(frame->device_token));
                frame->has_device_token = frame->device_token[0] != '\0';
            }
            if (member(message, tokens, count, payload, "scopes", &value))
                frame->scopes_admin = array_has(message, tokens, count, value, "operator.admin");
        }
        return 1;
    }
    if (!oc_json_token_equals(message, &tokens[value], "event")) return 1;
    if (member(message, tokens, count, 0U, "event", &value))
        copy_token(message, &tokens[value], frame->event, sizeof(frame->event));
    if (!member(message, tokens, count, 0U, "payload", &payload) || tokens[payload].type != OC_JSON_OBJECT)
        return 1;
    if (strcmp(frame->event, "terminal.data") == 0) {
        if (!member(message, tokens, count, payload, "sessionId", &value)) return 1;
        copy_token(message, &tokens[value], frame->session_id, sizeof(frame->session_id));
        if (!member(message, tokens, count, payload, "data", &value) || tokens[value].type != OC_JSON_STRING)
            return 1;
        frame->kind = OC_TERM_FRAME_DATA;
        frame->data_start = (size_t)tokens[value].start;
        frame->data_length = oc_term_json_unescape(message + tokens[value].start,
            (size_t)(tokens[value].end - tokens[value].start));
        return 1;
    }
    if (strcmp(frame->event, "terminal.exit") == 0) {
        if (!member(message, tokens, count, payload, "sessionId", &value)) return 1;
        copy_token(message, &tokens[value], frame->session_id, sizeof(frame->session_id));
        frame->kind = OC_TERM_FRAME_EXIT;
        if (member(message, tokens, count, payload, "exitCode", &value))
            frame->has_exit_code = read_long(message, &tokens[value], &frame->exit_code);
        if (member(message, tokens, count, payload, "reason", &value))
            copy_token(message, &tokens[value], frame->reason, sizeof(frame->reason));
        if (member(message, tokens, count, payload, "error", &value))
            copy_token(message, &tokens[value], frame->error_message, sizeof(frame->error_message));
    }
    return 1;
}

/* Finds `"text"` inside value[0..length): the quoted string as a whole. */
static int span_has_string(const char *value, size_t length, const char *text)
{
    size_t n = strlen(text);
    size_t i;
    if (n + 2U > length) return 0;
    for (i = 0U; i + n + 2U <= length; i++) {
        if (value[i] == '"' && memcmp(value + i + 1U, text, n) == 0 && value[i + n + 1U] == '"' &&
            (i == 0U || value[i - 1U] != '\\'))
            return 1;
    }
    return 0;
}

int oc_term_hello_decode(const char *message, size_t length, const char *request_id,
    oc_json_token *tokens, unsigned int capacity, oc_term_hello *hello)
{
    const char *value;
    size_t value_length;
    const char *payload;
    size_t payload_length;
    unsigned int count;
    unsigned int index;
    if (message == NULL || request_id == NULL || tokens == NULL || hello == NULL) return 0;
    memset(hello, 0, sizeof(*hello));
    if (oc_json_find_member(message, length, "type", 32U, &value, &value_length) != OC_JSON_OK ||
        value_length != 5U || memcmp(value, "\"res\"", 5U) != 0)
        return 0;
    if (oc_json_find_member(message, length, "id", 32U, &value, &value_length) != OC_JSON_OK ||
        value_length != strlen(request_id) + 2U || value[0] != '"' ||
        memcmp(value + 1U, request_id, value_length - 2U) != 0)
        return 0;
    if (oc_json_find_member(message, length, "ok", 32U, &value, &value_length) == OC_JSON_OK &&
        value_length == 4U && memcmp(value, "true", 4U) == 0)
        hello->ok = 1;
    if (!hello->ok) {
        if (oc_json_find_member(message, length, "error", 32U, &value, &value_length) == OC_JSON_OK &&
            oc_json_parse(value, value_length, tokens, capacity, 16U, &count) == OC_JSON_OK && count > 0U)
            decode_error(value, tokens, count, 0U, hello->error_code, hello->detail_code,
                hello->error_message);
        return 1;
    }
    if (oc_json_find_member(message, length, "payload", 32U, &payload, &payload_length) != OC_JSON_OK)
        return 1;
    if (oc_json_find_member(payload, payload_length, "auth", 32U, &value, &value_length) == OC_JSON_OK &&
        oc_json_parse(value, value_length, tokens, capacity, 16U, &count) == OC_JSON_OK && count > 0U &&
        member(value, tokens, count, 0U, "scopes", &index))
        hello->scopes_admin = array_has(value, tokens, count, index, "operator.admin");
    if (oc_json_find_member(payload, payload_length, "features", 32U, &value, &value_length) == OC_JSON_OK) {
        const char *methods;
        size_t methods_length;
        if (oc_json_find_member(value, value_length, "methods", 32U, &methods, &methods_length) == OC_JSON_OK) {
            hello->has_terminal = span_has_string(methods, methods_length, "terminal.open") &&
                span_has_string(methods, methods_length, "terminal.input") &&
                span_has_string(methods, methods_length, "terminal.resize") &&
                span_has_string(methods, methods_length, "terminal.close");
            hello->has_upgrade = span_has_string(methods, methods_length, "device.scopes.requestUpgrade") &&
                span_has_string(methods, methods_length, "device.scopes.waitUpgrade");
        }
    }
    return 1;
}
