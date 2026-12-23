#ifndef OPENCLAW_OC_BASE64_H
#define OPENCLAW_OC_BASE64_H

#include <stddef.h>

typedef enum oc_base64_result {
    OC_BASE64_OK = 0,
    OC_BASE64_INVALID_ARGUMENT = 1,
    OC_BASE64_BUFFER_TOO_SMALL = 2,
    OC_BASE64_INVALID_DATA = 3
} oc_base64_result;

/* Padded standard-alphabet length (without the terminator). */
#define OC_BASE64_ENCODED_LENGTH(n) ((((n) + 2U) / 3U) * 4U)

/* Unpadded url-safe length (without the terminator). */
size_t oc_base64url_encoded_length(size_t length);

/* Standard alphabet (+ /) with '=' padding; writes a terminated string. */
oc_base64_result oc_base64_encode(
    const unsigned char *data,
    size_t length,
    char *output,
    size_t output_capacity);

/* Url-safe alphabet (- _) without padding; writes a terminated string. */
oc_base64_result oc_base64url_encode(
    const unsigned char *data,
    size_t length,
    char *output,
    size_t output_capacity);

/* Strict standard-alphabet decoder. Requires canonical '=' padding. */
oc_base64_result oc_base64_decode(
    const char *input,
    size_t input_length,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length);

#endif
