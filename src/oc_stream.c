#include <string.h>

#include "openclaw/oc_stream.h"

void oc_stream_init(oc_stream_buffer *stream, unsigned char *storage, size_t capacity)
{
    if (stream == NULL) return;
    stream->data = storage;
    stream->capacity = capacity;
    stream->length = 0U;
}

oc_stream_result oc_stream_append(oc_stream_buffer *stream, const unsigned char *data, size_t length)
{
    if (stream == NULL || stream->data == NULL || (data == NULL && length != 0U)) return OC_STREAM_INVALID;
    if (length > stream->capacity - stream->length) return OC_STREAM_FULL;
    if (length != 0U) memcpy(stream->data + stream->length, data, length);
    stream->length += length;
    return OC_STREAM_OK;
}

oc_stream_result oc_stream_consume(oc_stream_buffer *stream, size_t length)
{
    if (stream == NULL || stream->data == NULL || length > stream->length) return OC_STREAM_INVALID;
    if (length < stream->length) memmove(stream->data, stream->data + length, stream->length - length);
    stream->length -= length;
    return OC_STREAM_OK;
}

int oc_stream_find_http_end(const oc_stream_buffer *stream, size_t *header_length)
{
    size_t i;
    if (stream == NULL || stream->data == NULL || header_length == NULL) return 0;
    for (i = 3U; i < stream->length; i++) {
        if (stream->data[i - 3U] == '\r' && stream->data[i - 2U] == '\n' &&
            stream->data[i - 1U] == '\r' && stream->data[i] == '\n') {
            *header_length = i + 1U;
            return 1;
        }
    }
    return 0;
}
