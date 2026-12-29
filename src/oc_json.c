#include <limits.h>
#include <string.h>

#include "openclaw/oc_json.h"

static int oc_json_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int oc_json_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static oc_json_result oc_json_add_token(
    oc_json_token *tokens,
    unsigned int capacity,
    unsigned int *count,
    oc_json_type type,
    int start,
    int parent,
    unsigned int *index)
{
    oc_json_token *token;
    if (*count >= capacity) return OC_JSON_TOO_MANY_TOKENS;
    *index = *count;
    token = &tokens[*count];
    token->type = type;
    token->start = start;
    token->end = -1;
    token->parent = parent;
    token->children = 0U;
    (*count)++;
    if (parent >= 0) tokens[parent].children++;
    return OC_JSON_OK;
}

static oc_json_result oc_json_scan_string(const char *json, size_t length, size_t *position)
{
    size_t i;
    int h;
    i = *position + 1U;
    while (i < length) {
        unsigned char c;
        c = (unsigned char)json[i];
        if (c == '"') {
            *position = i;
            return OC_JSON_OK;
        }
        if (c < 0x20U) return OC_JSON_INVALID;
        if (c == '\\') {
            i++;
            if (i >= length) return OC_JSON_INVALID;
            if (json[i] == 'u') {
                size_t j;
                if (i + 4U >= length) return OC_JSON_INVALID;
                for (j = 1U; j <= 4U; j++) {
                    h = oc_json_hex(json[i + j]);
                    if (h < 0) return OC_JSON_INVALID;
                }
                i += 4U;
            } else if (strchr("\"\\/bfnrt", json[i]) == NULL) {
                return OC_JSON_INVALID;
            }
        }
        i++;
    }
    return OC_JSON_INVALID;
}

static int oc_json_is_delimiter(char c)
{
    return oc_json_space(c) || c == ',' || c == ']' || c == '}';
}

static int oc_json_valid_number(const char *text, size_t length)
{
    size_t i;
    i = 0U;
    if (i < length && text[i] == '-') i++;
    if (i >= length) return 0;
    if (text[i] == '0') {
        i++;
    } else {
        if (text[i] < '1' || text[i] > '9') return 0;
        while (i < length && text[i] >= '0' && text[i] <= '9') i++;
    }
    if (i < length && text[i] == '.') {
        i++;
        if (i >= length || text[i] < '0' || text[i] > '9') return 0;
        while (i < length && text[i] >= '0' && text[i] <= '9') i++;
    }
    if (i < length && (text[i] == 'e' || text[i] == 'E')) {
        i++;
        if (i < length && (text[i] == '+' || text[i] == '-')) i++;
        if (i >= length || text[i] < '0' || text[i] > '9') return 0;
        while (i < length && text[i] >= '0' && text[i] <= '9') i++;
    }
    return i == length;
}

static int oc_json_valid_primitive(const char *text, size_t length)
{
    if (length == 4U && memcmp(text, "true", 4U) == 0) return 1;
    if (length == 5U && memcmp(text, "false", 5U) == 0) return 1;
    if (length == 4U && memcmp(text, "null", 4U) == 0) return 1;
    return oc_json_valid_number(text, length);
}

static void oc_json_skip_space(const char *json, size_t length, size_t *position)
{
    while (*position < length && oc_json_space(json[*position])) (*position)++;
}

static int oc_json_validate_value(
    const char *json,
    size_t length,
    const oc_json_token *tokens,
    unsigned int count,
    unsigned int index,
    size_t *position,
    unsigned int *next_index)
{
    const oc_json_token *token;
    unsigned int child;
    oc_json_skip_space(json, length, position);
    if (index >= count) return 0;
    token = &tokens[index];
    if (token->type == OC_JSON_STRING) {
        if (*position >= length || json[*position] != '"' || (int)(*position + 1U) != token->start) return 0;
        *position = (size_t)token->end + 1U;
        *next_index = index + 1U;
        return 1;
    }
    if (token->type == OC_JSON_PRIMITIVE) {
        if ((int)*position != token->start) return 0;
        *position = (size_t)token->end;
        *next_index = index + 1U;
        return 1;
    }
    if (token->type != OC_JSON_OBJECT && token->type != OC_JSON_ARRAY) return 0;
    if (*position >= length || json[*position] != (token->type == OC_JSON_OBJECT ? '{' : '[')) return 0;
    (*position)++;
    child = index + 1U;
    oc_json_skip_space(json, length, position);
    if (*position < length && json[*position] == (token->type == OC_JSON_OBJECT ? '}' : ']')) {
        (*position)++;
        *next_index = child;
        return token->children == 0U;
    }
    if (token->type == OC_JSON_OBJECT) {
        unsigned int pairs;
        pairs = 0U;
        while (child < count && tokens[child].parent == (int)index) {
            unsigned int after_key;
            if (pairs != 0U) {
                oc_json_skip_space(json, length, position);
                if (*position >= length || json[*position] != ',') return 0;
                (*position)++;
            }
            if (tokens[child].type != OC_JSON_STRING || !oc_json_validate_value(json, length, tokens, count, child, position, &after_key)) return 0;
            oc_json_skip_space(json, length, position);
            if (*position >= length || json[*position] != ':') return 0;
            (*position)++;
            child = after_key;
            if (child >= count || tokens[child].parent != (int)index || !oc_json_validate_value(json, length, tokens, count, child, position, &child)) return 0;
            pairs++;
        }
    } else {
        unsigned int values;
        values = 0U;
        while (child < count && tokens[child].parent == (int)index) {
            if (values != 0U) {
                oc_json_skip_space(json, length, position);
                if (*position >= length || json[*position] != ',') return 0;
                (*position)++;
            }
            if (!oc_json_validate_value(json, length, tokens, count, child, position, &child)) return 0;
            values++;
        }
    }
    oc_json_skip_space(json, length, position);
    if (*position >= length || json[*position] != (token->type == OC_JSON_OBJECT ? '}' : ']')) return 0;
    (*position)++;
    *next_index = child;
    return 1;
}

oc_json_result oc_json_parse(
    const char *json,
    size_t length,
    oc_json_token *tokens,
    unsigned int capacity,
    unsigned int max_depth,
    unsigned int *token_count)
{
    unsigned int count;
    unsigned int index;
    unsigned int depth;
    int parent;
    size_t i;
    oc_json_result result;
    if (json == NULL || tokens == NULL || capacity == 0U || token_count == NULL || max_depth == 0U)
        return OC_JSON_INVALID;
    count = 0U;
    depth = 0U;
    parent = -1;
    i = 0U;
    while (i < length) {
        char c;
        c = json[i];
        if (oc_json_space(c) || c == ',' || c == ':') { i++; continue; }
        if (c == '{' || c == '[') {
            if (depth >= max_depth) return OC_JSON_TOO_DEEP;
            result = oc_json_add_token(tokens, capacity, &count,
                c == '{' ? OC_JSON_OBJECT : OC_JSON_ARRAY, (int)i, parent, &index);
            if (result != OC_JSON_OK) return result;
            parent = (int)index;
            depth++;
            i++;
            continue;
        }
        if (c == '}' || c == ']') {
            if (parent < 0) return OC_JSON_INVALID;
            if ((c == '}' && tokens[parent].type != OC_JSON_OBJECT) ||
                (c == ']' && tokens[parent].type != OC_JSON_ARRAY)) return OC_JSON_INVALID;
            tokens[parent].end = (int)i + 1;
            parent = tokens[parent].parent;
            depth--;
            i++;
            continue;
        }
        if (c == '"') {
            size_t start;
            start = i + 1U;
            result = oc_json_scan_string(json, length, &i);
            if (result != OC_JSON_OK) return result;
            result = oc_json_add_token(tokens, capacity, &count, OC_JSON_STRING, (int)start, parent, &index);
            if (result != OC_JSON_OK) return result;
            tokens[index].end = (int)i;
            i++;
            continue;
        }
        {
            size_t start;
            start = i;
            while (i < length && !oc_json_is_delimiter(json[i]) && json[i] != ':') i++;
            if (i == start || !oc_json_valid_primitive(json + start, i - start)) return OC_JSON_INVALID;
            result = oc_json_add_token(tokens, capacity, &count, OC_JSON_PRIMITIVE, (int)start, parent, &index);
            if (result != OC_JSON_OK) return result;
            tokens[index].end = (int)i;
        }
    }
    if (parent >= 0 || count == 0U || tokens[0].end < 0) return OC_JSON_INVALID;
    {
        size_t position;
        unsigned int next;
        position = 0U;
        if (!oc_json_validate_value(json, length, tokens, count, 0U, &position, &next)) return OC_JSON_INVALID;
        oc_json_skip_space(json, length, &position);
        if (position != length || next != count) return OC_JSON_INVALID;
    }
    *token_count = count;
    return OC_JSON_OK;
}

int oc_json_token_equals(const char *json, const oc_json_token *token, const char *text)
{
    size_t length;
    if (json == NULL || token == NULL || text == NULL || token->start < 0 || token->end < token->start) return 0;
    length = strlen(text);
    return (size_t)(token->end - token->start) == length && memcmp(json + token->start, text, length) == 0;
}

static unsigned int oc_json_after(const oc_json_token *tokens, unsigned int count, unsigned int index)
{
    int end;
    unsigned int i;
    end = tokens[index].end;
    i = index + 1U;
    while (i < count && tokens[i].start < end) i++;
    return i;
}

oc_json_result oc_json_object_get(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    unsigned int *value_index)
{
    unsigned int i;
    if (json == NULL || tokens == NULL || key == NULL || value_index == NULL ||
        object_index >= token_count || tokens[object_index].type != OC_JSON_OBJECT) return OC_JSON_WRONG_TYPE;
    i = object_index + 1U;
    while (i < token_count && tokens[i].start < tokens[object_index].end) {
        unsigned int value;
        if (tokens[i].parent != (int)object_index || tokens[i].type != OC_JSON_STRING) return OC_JSON_INVALID;
        value = i + 1U;
        if (value >= token_count || tokens[value].parent != (int)object_index) return OC_JSON_INVALID;
        if (oc_json_token_equals(json, &tokens[i], key)) {
            *value_index = value;
            return OC_JSON_OK;
        }
        i = oc_json_after(tokens, token_count, value);
    }
    return OC_JSON_NOT_FOUND;
}

oc_json_result oc_json_array_get(
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int array_index,
    unsigned int element_index,
    unsigned int *value_index)
{
    unsigned int i;
    unsigned int element;
    if (tokens == NULL || value_index == NULL || array_index >= token_count ||
        tokens[array_index].type != OC_JSON_ARRAY) return OC_JSON_WRONG_TYPE;
    i = array_index + 1U;
    element = 0U;
    while (i < token_count && tokens[i].start < tokens[array_index].end) {
        if (tokens[i].parent != (int)array_index) return OC_JSON_INVALID;
        if (element == element_index) {
            *value_index = i;
            return OC_JSON_OK;
        }
        i = oc_json_after(tokens, token_count, i);
        element++;
    }
    return OC_JSON_NOT_FOUND;
}

static unsigned int oc_json_hex4(const char *text)
{
    unsigned int value;
    int j;
    value = 0U;
    for (j = 0; j < 4; j++) value = value * 16U + (unsigned int)oc_json_hex(text[j]);
    return value;
}

/* Decodes one escape-free byte run or escape at json[*i]; writes UTF-8 to bytes. */
static size_t oc_json_decode_unit(const char *json, int end, int *i, unsigned char bytes[4])
{
    unsigned int value;
    unsigned char c;
    c = (unsigned char)json[(*i)++];
    if (c != '\\') {
        bytes[0] = c;
        return 1U;
    }
    c = (unsigned char)json[(*i)++];
    if (c == 'b') value = 8U;
    else if (c == 'f') value = 12U;
    else if (c == 'n') value = 10U;
    else if (c == 'r') value = 13U;
    else if (c == 't') value = 9U;
    else if (c != 'u') value = c;
    else {
        value = oc_json_hex4(json + *i);
        *i += 4;
        if (value >= 0xd800U && value <= 0xdbffU && *i + 6 <= end &&
            json[*i] == '\\' && json[*i + 1] == 'u') {
            unsigned int low;
            low = oc_json_hex4(json + *i + 2);
            if (low >= 0xdc00U && low <= 0xdfffU) {
                *i += 6;
                value = 0x10000U + ((value - 0xd800U) << 10) + (low - 0xdc00U);
            }
        }
        /* A lone surrogate has no UTF-8 form; show the replacement character. */
        if (value >= 0xd800U && value <= 0xdfffU) value = 0xfffdU;
    }
    if (value < 0x80U) {
        bytes[0] = (unsigned char)value;
        return 1U;
    }
    if (value < 0x800U) {
        bytes[0] = (unsigned char)(0xc0U | (value >> 6));
        bytes[1] = (unsigned char)(0x80U | (value & 0x3fU));
        return 2U;
    }
    if (value < 0x10000U) {
        bytes[0] = (unsigned char)(0xe0U | (value >> 12));
        bytes[1] = (unsigned char)(0x80U | ((value >> 6) & 0x3fU));
        bytes[2] = (unsigned char)(0x80U | (value & 0x3fU));
        return 3U;
    }
    bytes[0] = (unsigned char)(0xf0U | (value >> 18));
    bytes[1] = (unsigned char)(0x80U | ((value >> 12) & 0x3fU));
    bytes[2] = (unsigned char)(0x80U | ((value >> 6) & 0x3fU));
    bytes[3] = (unsigned char)(0x80U | (value & 0x3fU));
    return 4U;
}

/* Decodes a string token; *nul (when given) reports a decoded U+0000. */
static oc_json_result oc_json_copy_decoded(
    const char *json,
    const oc_json_token *token,
    char *output,
    size_t output_capacity,
    int *truncated,
    int *nul)
{
    size_t used;
    size_t lead;
    size_t sequence;
    int i;
    if (truncated != NULL) *truncated = 0;
    if (json == NULL || token == NULL || output == NULL || output_capacity == 0U || token->type != OC_JSON_STRING)
        return OC_JSON_WRONG_TYPE;
    used = 0U;
    i = token->start;
    while (i < token->end) {
        unsigned char bytes[4];
        size_t count;
        size_t k;
        count = oc_json_decode_unit(json, token->end, &i, bytes);
        if (count == 1U && bytes[0] == 0U && nul != NULL) *nul = 1;
        if (used + count >= output_capacity) {
            if (truncated != NULL) *truncated = 1;
            break;
        }
        for (k = 0U; k < count; k++) output[used++] = (char)bytes[k];
    }
    if (truncated != NULL && *truncated && used != 0U) {
        /* Raw input bytes may end mid-character; never leave a partial sequence. */
        lead = used;
        while (lead > 0U && ((unsigned char)output[lead - 1U] & 0xc0U) == 0x80U) lead--;
        if (lead > 0U) {
            unsigned char first;
            first = (unsigned char)output[lead - 1U];
            sequence = first >= 0xf0U ? 4U : first >= 0xe0U ? 3U : first >= 0xc0U ? 2U : 1U;
            if (lead - 1U + sequence > used) used = lead - 1U;
        }
    }
    output[used] = '\0';
    return OC_JSON_OK;
}

oc_json_result oc_json_copy_string_prefix(
    const char *json,
    const oc_json_token *token,
    char *output,
    size_t output_capacity,
    int *truncated)
{
    return oc_json_copy_decoded(json, token, output, output_capacity, truncated, NULL);
}

oc_json_result oc_json_copy_string(
    const char *json,
    const oc_json_token *token,
    char *output,
    size_t output_capacity)
{
    oc_json_result result;
    int truncated;
    int nul;
    nul = 0;
    result = oc_json_copy_decoded(json, token, output, output_capacity, &truncated, &nul);
    if (result == OC_JSON_OK && nul) {
        /* A C string would silently end at \u0000: a path, command line,
         * token or data field must not mean less than was sent (C-W3). */
        output[0] = '\0';
        return OC_JSON_INVALID;
    }
    if (result == OC_JSON_OK && truncated) {
        output[0] = '\0';
        return OC_JSON_BUFFER_TOO_SMALL;
    }
    return result;
}

oc_json_result oc_json_get_ulong(const char *json, const oc_json_token *token, unsigned long *value)
{
    unsigned long result;
    int i;
    if (json == NULL || token == NULL || value == NULL || token->type != OC_JSON_PRIMITIVE || token->start >= token->end)
        return OC_JSON_WRONG_TYPE;
    result = 0UL;
    for (i = token->start; i < token->end; i++) {
        unsigned int digit;
        if (json[i] < '0' || json[i] > '9') return OC_JSON_WRONG_TYPE;
        digit = (unsigned int)(json[i] - '0');
        if (result > (ULONG_MAX - digit) / 10UL) return OC_JSON_NUMBER_RANGE;
        result = result * 10UL + digit;
    }
    *value = result;
    return OC_JSON_OK;
}

/* Validates one value starting at *position and leaves *position after it. */
static oc_json_result oc_json_skip_value(
    const char *json,
    size_t length,
    size_t *position,
    unsigned int depth,
    unsigned int max_depth)
{
    size_t start;
    oc_json_skip_space(json, length, position);
    if (*position >= length) return OC_JSON_INVALID;
    if (json[*position] == '"') {
        if (oc_json_scan_string(json, length, position) != OC_JSON_OK) return OC_JSON_INVALID;
        (*position)++;
        return OC_JSON_OK;
    }
    if (json[*position] == '{' || json[*position] == '[') {
        char close;
        int first;
        if (depth >= max_depth) return OC_JSON_TOO_DEEP;
        close = json[*position] == '{' ? '}' : ']';
        (*position)++;
        first = 1;
        for (;;) {
            oc_json_result result;
            oc_json_skip_space(json, length, position);
            if (*position >= length) return OC_JSON_INVALID;
            if (json[*position] == close && first) {
                (*position)++;
                return OC_JSON_OK;
            }
            if (!first) {
                if (json[*position] == close) {
                    (*position)++;
                    return OC_JSON_OK;
                }
                if (json[*position] != ',') return OC_JSON_INVALID;
                (*position)++;
                oc_json_skip_space(json, length, position);
            }
            if (close == '}') {
                if (*position >= length || json[*position] != '"' ||
                    oc_json_scan_string(json, length, position) != OC_JSON_OK) return OC_JSON_INVALID;
                (*position)++;
                oc_json_skip_space(json, length, position);
                if (*position >= length || json[*position] != ':') return OC_JSON_INVALID;
                (*position)++;
            }
            result = oc_json_skip_value(json, length, position, depth + 1U, max_depth);
            if (result != OC_JSON_OK) return result;
            first = 0;
        }
    }
    start = *position;
    while (*position < length && !oc_json_is_delimiter(json[*position])) (*position)++;
    if (!oc_json_valid_primitive(json + start, *position - start)) return OC_JSON_INVALID;
    return OC_JSON_OK;
}

oc_json_result oc_json_find_member(
    const char *object,
    size_t length,
    const char *key,
    unsigned int max_depth,
    const char **value,
    size_t *value_length)
{
    size_t position;
    size_t key_length;
    int first;
    int found;
    if (object == NULL || key == NULL || value == NULL || value_length == NULL || max_depth == 0U)
        return OC_JSON_INVALID;
    *value = NULL;
    *value_length = 0U;
    key_length = strlen(key);
    found = 0;
    position = 0U;
    oc_json_skip_space(object, length, &position);
    if (position >= length || object[position] != '{') return OC_JSON_WRONG_TYPE;
    position++;
    first = 1;
    for (;;) {
        size_t key_start;
        size_t value_start;
        oc_json_result result;
        int match;
        oc_json_skip_space(object, length, &position);
        if (position >= length) return OC_JSON_INVALID;
        if (object[position] == '}') {
            position++;
            break;
        }
        if (!first) {
            if (object[position] != ',') return OC_JSON_INVALID;
            position++;
            oc_json_skip_space(object, length, &position);
        }
        if (position >= length || object[position] != '"') return OC_JSON_INVALID;
        key_start = position + 1U;
        if (oc_json_scan_string(object, length, &position) != OC_JSON_OK) return OC_JSON_INVALID;
        /* Escaped keys never match: the keys looked up here are plain ASCII. */
        match = position - key_start == key_length &&
            memcmp(object + key_start, key, key_length) == 0;
        position++;
        oc_json_skip_space(object, length, &position);
        if (position >= length || object[position] != ':') return OC_JSON_INVALID;
        position++;
        oc_json_skip_space(object, length, &position);
        value_start = position;
        result = oc_json_skip_value(object, length, &position, 1U, max_depth);
        if (result != OC_JSON_OK) return result;
        if (match) {
            if (found) return OC_JSON_INVALID;
            found = 1;
            *value = object + value_start;
            *value_length = position - value_start;
        }
        first = 0;
    }
    oc_json_skip_space(object, length, &position);
    if (position != length) return OC_JSON_INVALID;
    return found ? OC_JSON_OK : OC_JSON_NOT_FOUND;
}
