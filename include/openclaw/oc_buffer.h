#ifndef OPENCLAW_OC_BUFFER_H
#define OPENCLAW_OC_BUFFER_H

#include <stddef.h>

typedef struct oc_buffer {
    char *data;
    size_t capacity;
    size_t length;
    int failed;
} oc_buffer;

void oc_buffer_init(oc_buffer *buffer, char *storage, size_t capacity);
int oc_buffer_append_char(oc_buffer *buffer, char value);
int oc_buffer_append_text(oc_buffer *buffer, const char *value);
int oc_buffer_append_ulong(oc_buffer *buffer, unsigned long value);
int oc_buffer_append_json_string(oc_buffer *buffer, const char *value);
int oc_buffer_finish(oc_buffer *buffer);

#endif
