#include <limits.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_sha256.h"

/* Vendored Monocypher entry points, built separately as C99. Its headers are
   not C89-clean, so the prototypes are restated here with unsigned char,
   which is the same type as uint8_t on every supported target. */
extern void crypto_ed25519_key_pair(
    unsigned char secret_key[64],
    unsigned char public_key[32],
    unsigned char seed[32]);
extern void crypto_ed25519_sign(
    unsigned char signature[64],
    const unsigned char secret_key[64],
    const unsigned char *message,
    size_t message_size);
extern int crypto_ed25519_check(
    const unsigned char signature[64],
    const unsigned char public_key[32],
    const unsigned char *message,
    size_t message_size);
extern void crypto_wipe(void *secret, size_t size);

/* The prototype restatement above requires 8-bit chars. */
typedef char oc_identity_requires_8_bit_char[CHAR_BIT == 8 ? 1 : -1];

static const char oc_identity_hex[] = "0123456789abcdef";

oc_identity_result oc_identity_from_seed(
    oc_identity *identity,
    const unsigned char seed[OC_IDENTITY_SEED_BYTES])
{
    unsigned char seed_copy[OC_IDENTITY_SEED_BYTES];
    unsigned char secret_key[64];
    unsigned int i;
    if (identity == NULL || seed == NULL) return OC_IDENTITY_INVALID_ARGUMENT;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) {
        identity->seed[i] = seed[i];
        seed_copy[i] = seed[i];
    }
    /* Monocypher wipes seed_copy itself; the expanded secret key is wiped
       here so no temporary secret material survives this call. */
    crypto_ed25519_key_pair(secret_key, identity->public_key, seed_copy);
    crypto_wipe(secret_key, sizeof(secret_key));
    return OC_IDENTITY_OK;
}

oc_identity_result oc_identity_device_id(
    const oc_identity *identity,
    char *output,
    size_t output_capacity)
{
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    if (identity == NULL || output == NULL) return OC_IDENTITY_INVALID_ARGUMENT;
    if (output_capacity < OC_IDENTITY_DEVICE_ID_CAPACITY) return OC_IDENTITY_BUFFER_TOO_SMALL;
    oc_sha256_digest(identity->public_key, OC_IDENTITY_PUBLIC_BYTES, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        output[i * 2U] = oc_identity_hex[digest[i] >> 4];
        output[i * 2U + 1U] = oc_identity_hex[digest[i] & 0x0fU];
    }
    output[OC_SHA256_DIGEST_BYTES * 2U] = '\0';
    return OC_IDENTITY_OK;
}

oc_identity_result oc_identity_public_base64url(
    const oc_identity *identity,
    char *output,
    size_t output_capacity)
{
    if (identity == NULL) return OC_IDENTITY_INVALID_ARGUMENT;
    switch (oc_base64url_encode(identity->public_key, OC_IDENTITY_PUBLIC_BYTES, output, output_capacity)) {
    case OC_BASE64_OK: return OC_IDENTITY_OK;
    case OC_BASE64_BUFFER_TOO_SMALL: return OC_IDENTITY_BUFFER_TOO_SMALL;
    default: return OC_IDENTITY_INVALID_ARGUMENT;
    }
}

oc_identity_result oc_identity_sign(
    const oc_identity *identity,
    const unsigned char *message,
    size_t message_length,
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES])
{
    unsigned char seed_copy[OC_IDENTITY_SEED_BYTES];
    unsigned char secret_key[64];
    unsigned char public_copy[OC_IDENTITY_PUBLIC_BYTES];
    unsigned int i;
    if (identity == NULL || signature == NULL || (message == NULL && message_length != 0U))
        return OC_IDENTITY_INVALID_ARGUMENT;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) seed_copy[i] = identity->seed[i];
    /* Re-expand the secret key for this signature only, then wipe it. */
    crypto_ed25519_key_pair(secret_key, public_copy, seed_copy);
    crypto_ed25519_sign(signature, secret_key, message, message_length);
    crypto_wipe(secret_key, sizeof(secret_key));
    crypto_wipe(public_copy, sizeof(public_copy));
    return OC_IDENTITY_OK;
}

oc_identity_result oc_identity_signature_base64url(
    const unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES],
    char *output,
    size_t output_capacity)
{
    switch (oc_base64url_encode(signature, OC_IDENTITY_SIGNATURE_BYTES, output, output_capacity)) {
    case OC_BASE64_OK: return OC_IDENTITY_OK;
    case OC_BASE64_BUFFER_TOO_SMALL: return OC_IDENTITY_BUFFER_TOO_SMALL;
    default: return OC_IDENTITY_INVALID_ARGUMENT;
    }
}

int oc_identity_verify(
    const oc_identity *identity,
    const unsigned char *message,
    size_t message_length,
    const unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES])
{
    if (identity == NULL || signature == NULL || (message == NULL && message_length != 0U)) return 0;
    return crypto_ed25519_check(signature, identity->public_key, message, message_length) == 0;
}

void oc_identity_wipe(oc_identity *identity)
{
    if (identity == NULL) return;
    crypto_wipe(identity->seed, sizeof(identity->seed));
    crypto_wipe(identity->public_key, sizeof(identity->public_key));
}
