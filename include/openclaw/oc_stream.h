#ifndef OPENCLAW_OC_STREAM_H
#define OPENCLAW_OC_STREAM_H

#include <stddef.h>

typedef enum oc_stream_result {
    OC_STREAM_OK = 0,
    OC_STREAM_FULL = 1,
    OC_STREAM_INVALID = 2
} oc_stream_result;

typedef struct oc_stream_buffer {
    unsigned char *data;
    size_t capacity;
    size_t length;
} oc_stream_buffer;

void oc_stream_init(oc_stream_buffer *stream, unsigned char *storage, size_t capacity);
oc_stream_result oc_stream_append(oc_stream_buffer *stream, const unsigned char *data, size_t length);
oc_stream_result oc_stream_consume(oc_stream_buffer *stream, size_t length);
int oc_stream_find_http_end(const oc_stream_buffer *stream, size_t *header_length);

#endif
