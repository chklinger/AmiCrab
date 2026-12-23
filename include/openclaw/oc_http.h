#ifndef OPENCLAW_OC_HTTP_H
#define OPENCLAW_OC_HTTP_H

#include <stddef.h>

#include "openclaw/oc_random.h"

typedef enum oc_http_result {
    OC_HTTP_OK = 0,
    OC_HTTP_INVALID_ARGUMENT = 1,
    OC_HTTP_BUFFER_TOO_SMALL = 2,
    OC_HTTP_INCOMPLETE = 3,
    OC_HTTP_BAD_STATUS = 4,
    OC_HTTP_MISSING_HEADER = 5,
    OC_HTTP_BAD_ACCEPT = 6,
    OC_HTTP_RANDOM_FAILED = 7
} oc_http_result;

/* 16 random bytes encode to 24 Base64 characters plus the terminator. */
#define OC_HTTP_WEBSOCKET_KEY_BYTES 16U
#define OC_HTTP_WEBSOCKET_KEY_CAPACITY 25U

oc_http_result oc_http_generate_websocket_key(
    const oc_random_source *source,
    char *output,
    size_t output_capacity);

oc_http_result oc_http_build_websocket_upgrade(
    char *output,
    size_t output_capacity,
    const char *host,
    const char *path,
    const char *websocket_key);

oc_http_result oc_http_websocket_accept(
    const char *websocket_key,
    char *output,
    size_t output_capacity);

oc_http_result oc_http_validate_websocket_upgrade(
    const char *response,
    size_t response_length,
    const char *websocket_key,
    size_t *header_length);

#endif
