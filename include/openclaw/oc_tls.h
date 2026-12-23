#ifndef OPENCLAW_OC_TLS_H
#define OPENCLAW_OC_TLS_H

#include <stddef.h>

#define OC_TLS_SHA256_BYTES 32U
#define OC_TLS_FINGERPRINT_HEX_LENGTH 64U
#define OC_TLS_FINGERPRINT_COLON_LENGTH 95U
#define OC_TLS_FINGERPRINT_CAPACITY 96U

/* Accepts 64 hex digits, optionally separated by ':' after every byte. */
int oc_tls_fingerprint_parse(
    const char *text,
    unsigned char output[OC_TLS_SHA256_BYTES]);

/* Canonical uppercase hex without separators; output needs 65 bytes. */
int oc_tls_fingerprint_canonical(
    const char *text,
    char *output,
    size_t capacity);

#endif
