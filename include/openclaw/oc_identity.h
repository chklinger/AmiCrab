#ifndef OPENCLAW_OC_IDENTITY_H
#define OPENCLAW_OC_IDENTITY_H

#include <stddef.h>

typedef enum oc_identity_result {
    OC_IDENTITY_OK = 0,
    OC_IDENTITY_INVALID_ARGUMENT = 1,
    OC_IDENTITY_BUFFER_TOO_SMALL = 2
} oc_identity_result;

#define OC_IDENTITY_SEED_BYTES 32U
#define OC_IDENTITY_PUBLIC_BYTES 32U
#define OC_IDENTITY_SIGNATURE_BYTES 64U

/* 64 lowercase hex characters plus the terminator. */
#define OC_IDENTITY_DEVICE_ID_CAPACITY 65U
/* 32 bytes encode to 43 unpadded base64url characters plus the terminator. */
#define OC_IDENTITY_PUBLIC_BASE64URL_CAPACITY 44U
/* 64 bytes encode to 86 unpadded base64url characters plus the terminator. */
#define OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY 87U

/* Raw key material; the seed is the only secret and stays in this struct. */
typedef struct oc_identity {
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    unsigned char public_key[OC_IDENTITY_PUBLIC_BYTES];
} oc_identity;

/* Derives the Ed25519 public key from the caller's 32-byte seed. */
oc_identity_result oc_identity_from_seed(
    oc_identity *identity,
    const unsigned char seed[OC_IDENTITY_SEED_BYTES]);

/* Lowercase hex SHA-256 of the raw public key. */
oc_identity_result oc_identity_device_id(
    const oc_identity *identity,
    char *output,
    size_t output_capacity);

/* Unpadded base64url of the raw public key. */
oc_identity_result oc_identity_public_base64url(
    const oc_identity *identity,
    char *output,
    size_t output_capacity);

/* Detached Ed25519 signature over the message bytes. */
oc_identity_result oc_identity_sign(
    const oc_identity *identity,
    const unsigned char *message,
    size_t message_length,
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES]);

/* Unpadded base64url of a raw 64-byte signature. */
oc_identity_result oc_identity_signature_base64url(
    const unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES],
    char *output,
    size_t output_capacity);

/* Returns 1 when the signature matches the identity's public key. */
int oc_identity_verify(
    const oc_identity *identity,
    const unsigned char *message,
    size_t message_length,
    const unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES]);

/* Securely erases the seed and public key. */
void oc_identity_wipe(oc_identity *identity);

#endif
