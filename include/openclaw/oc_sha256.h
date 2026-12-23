#ifndef OPENCLAW_OC_SHA256_H
#define OPENCLAW_OC_SHA256_H

#include <stddef.h>

#define OC_SHA256_DIGEST_BYTES 32U
#define OC_SHA256_BLOCK_BYTES 64U

/* Streaming SHA-256 without heap allocation; all state lives in this struct. */
typedef struct oc_sha256 {
    unsigned long state[8];
    unsigned long bytes_high;
    unsigned long bytes_low;
    unsigned char block[OC_SHA256_BLOCK_BYTES];
    unsigned int used;
} oc_sha256;

void oc_sha256_init(oc_sha256 *sha);
void oc_sha256_update(oc_sha256 *sha, const unsigned char *data, size_t length);
void oc_sha256_final(oc_sha256 *sha, unsigned char digest[OC_SHA256_DIGEST_BYTES]);

/* One-shot convenience over init/update/final. */
void oc_sha256_digest(
    const unsigned char *data,
    size_t length,
    unsigned char digest[OC_SHA256_DIGEST_BYTES]);

#endif
