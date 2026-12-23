#include "openclaw/oc_buffer.h"

void oc_buffer_init(oc_buffer *buffer, char *storage, size_t capacity)
{
    if (buffer == NULL) {
        return;
    }
    buffer->data = storage;
    buffer->capacity = capacity;
    buffer->length = 0;
    buffer->failed = storage == NULL || capacity == 0;
    if (!buffer->failed) {
        storage[0] = '\0';
    }
}
int oc_buffer_append_char(oc_buffer *buffer, char value)
{
    if (buffer == NULL || buffer->failed || buffer->length + 1 >= buffer->capacity) {
        if (buffer != NULL) {
            buffer->failed = 1;
        }
        return 0;
    }
    buffer->data[buffer->length++] = value;
    buffer->data[buffer->length] = '\0';
    return 1;
}

int oc_buffer_append_text(oc_buffer *buffer, const char *value)
{
    if (value == NULL) {
        if (buffer != NULL) {
            buffer->failed = 1;
        }
        return 0;
    }
    while (*value != '\0') {
        if (!oc_buffer_append_char(buffer, *value++)) {
            return 0;
        }
    }
    return 1;
}

int oc_buffer_append_ulong(oc_buffer *buffer, unsigned long value)
{
    char digits[32];
    size_t count;

    count = 0;
    do {
        digits[count++] = (char)('0' + (value % 10UL));
        value /= 10UL;
    } while (value != 0UL && count < sizeof(digits));
    while (count > 0) {
        if (!oc_buffer_append_char(buffer, digits[--count])) {
            return 0;
        }
    }
    return 1;
}

int oc_buffer_append_json_string(oc_buffer *buffer, const char *value)
{
    const unsigned char *cursor;
    static const char hex[] = "0123456789abcdef";

    if (value == NULL || !oc_buffer_append_char(buffer, '"')) {
        return 0;
    }
    cursor = (const unsigned char *)value;
    while (*cursor != 0) {
        unsigned char current;

        current = *cursor++;
        if (current == '"' || current == '\\') {
            if (!oc_buffer_append_char(buffer, '\\') ||
                !oc_buffer_append_char(buffer, (char)current)) {
                return 0;
            }
        } else if (current == '\b') {
            if (!oc_buffer_append_text(buffer, "\\b")) return 0;
        } else if (current == '\f') {
            if (!oc_buffer_append_text(buffer, "\\f")) return 0;
        } else if (current == '\n') {
            if (!oc_buffer_append_text(buffer, "\\n")) return 0;
        } else if (current == '\r') {
            if (!oc_buffer_append_text(buffer, "\\r")) return 0;
        } else if (current == '\t') {
            if (!oc_buffer_append_text(buffer, "\\t")) return 0;
        } else if (current < 0x20U) {
            if (!oc_buffer_append_text(buffer, "\\u00") ||
                !oc_buffer_append_char(buffer, hex[(current >> 4) & 0x0fU]) ||
                !oc_buffer_append_char(buffer, hex[current & 0x0fU])) {
                return 0;
            }
        } else if (!oc_buffer_append_char(buffer, (char)current)) {
            return 0;
        }
    }
    return oc_buffer_append_char(buffer, '"');
}

int oc_buffer_finish(oc_buffer *buffer)
{
    if (buffer == NULL || buffer->failed || buffer->data == NULL || buffer->capacity == 0) {
        return 0;
    }
    buffer->data[buffer->length] = '\0';
    return 1;
}
