#include "openclaw/oc_sha256.h"

#define OC_SHA256_MASK 0xffffffffUL

/* A macro, not a call: hashing an update on a 68020 is dominated by the
 * 64 rounds. On 32-bit unsigned long the mask is free; it keeps 64-bit
 * hosts exact. */
#define OC_SHA256_ROTR(value, bits) \
    ((((value) >> (bits)) | ((value) << (32U - (bits)))) & OC_SHA256_MASK)

static const unsigned long oc_sha256_k[64] = {
    0x428a2f98UL, 0x71374491UL, 0xb5c0fbcfUL, 0xe9b5dba5UL,
    0x3956c25bUL, 0x59f111f1UL, 0x923f82a4UL, 0xab1c5ed5UL,
    0xd807aa98UL, 0x12835b01UL, 0x243185beUL, 0x550c7dc3UL,
    0x72be5d74UL, 0x80deb1feUL, 0x9bdc06a7UL, 0xc19bf174UL,
    0xe49b69c1UL, 0xefbe4786UL, 0x0fc19dc6UL, 0x240ca1ccUL,
    0x2de92c6fUL, 0x4a7484aaUL, 0x5cb0a9dcUL, 0x76f988daUL,
    0x983e5152UL, 0xa831c66dUL, 0xb00327c8UL, 0xbf597fc7UL,
    0xc6e00bf3UL, 0xd5a79147UL, 0x06ca6351UL, 0x14292967UL,
    0x27b70a85UL, 0x2e1b2138UL, 0x4d2c6dfcUL, 0x53380d13UL,
    0x650a7354UL, 0x766a0abbUL, 0x81c2c92eUL, 0x92722c85UL,
    0xa2bfe8a1UL, 0xa81a664bUL, 0xc24b8b70UL, 0xc76c51a3UL,
    0xd192e819UL, 0xd6990624UL, 0xf40e3585UL, 0x106aa070UL,
    0x19a4c116UL, 0x1e376c08UL, 0x2748774cUL, 0x34b0bcb5UL,
    0x391c0cb3UL, 0x4ed8aa4aUL, 0x5b9cca4fUL, 0x682e6ff3UL,
    0x748f82eeUL, 0x78a5636fUL, 0x84c87814UL, 0x8cc70208UL,
    0x90befffaUL, 0xa4506cebUL, 0xbef9a3f7UL, 0xc67178f2UL
};

static void oc_sha256_transform(oc_sha256 *sha, const unsigned char block[OC_SHA256_BLOCK_BYTES])
{
    unsigned long words[64];
    unsigned long a;
    unsigned long b;
    unsigned long c;
    unsigned long d;
    unsigned long e;
    unsigned long f;
    unsigned long g;
    unsigned long h;
    unsigned int i;
    for (i = 0U; i < 16U; i++) {
        unsigned int p;
        p = i * 4U;
        words[i] = ((unsigned long)block[p] << 24) | ((unsigned long)block[p + 1U] << 16) |
            ((unsigned long)block[p + 2U] << 8) | (unsigned long)block[p + 3U];
    }
    for (i = 16U; i < 64U; i++) {
        unsigned long s0;
        unsigned long s1;
        s0 = OC_SHA256_ROTR(words[i - 15U], 7U) ^ OC_SHA256_ROTR(words[i - 15U], 18U) ^
            ((words[i - 15U] & OC_SHA256_MASK) >> 3);
        s1 = OC_SHA256_ROTR(words[i - 2U], 17U) ^ OC_SHA256_ROTR(words[i - 2U], 19U) ^
            ((words[i - 2U] & OC_SHA256_MASK) >> 10);
        words[i] = (words[i - 16U] + s0 + words[i - 7U] + s1) & OC_SHA256_MASK;
    }
    a = sha->state[0]; b = sha->state[1]; c = sha->state[2]; d = sha->state[3];
    e = sha->state[4]; f = sha->state[5]; g = sha->state[6]; h = sha->state[7];
    for (i = 0U; i < 64U; i++) {
        unsigned long s1;
        unsigned long ch;
        unsigned long temp1;
        unsigned long s0;
        unsigned long maj;
        unsigned long temp2;
        s1 = OC_SHA256_ROTR(e, 6U) ^ OC_SHA256_ROTR(e, 11U) ^ OC_SHA256_ROTR(e, 25U);
        ch = (e & f) ^ ((~e) & g);
        temp1 = (h + s1 + ch + oc_sha256_k[i] + words[i]) & OC_SHA256_MASK;
        s0 = OC_SHA256_ROTR(a, 2U) ^ OC_SHA256_ROTR(a, 13U) ^ OC_SHA256_ROTR(a, 22U);
        maj = (a & b) ^ (a & c) ^ (b & c);
        temp2 = (s0 + maj) & OC_SHA256_MASK;
        h = g; g = f; f = e; e = (d + temp1) & OC_SHA256_MASK;
        d = c; c = b; b = a; a = (temp1 + temp2) & OC_SHA256_MASK;
    }
    sha->state[0] = (sha->state[0] + a) & OC_SHA256_MASK;
    sha->state[1] = (sha->state[1] + b) & OC_SHA256_MASK;
    sha->state[2] = (sha->state[2] + c) & OC_SHA256_MASK;
    sha->state[3] = (sha->state[3] + d) & OC_SHA256_MASK;
    sha->state[4] = (sha->state[4] + e) & OC_SHA256_MASK;
    sha->state[5] = (sha->state[5] + f) & OC_SHA256_MASK;
    sha->state[6] = (sha->state[6] + g) & OC_SHA256_MASK;
    sha->state[7] = (sha->state[7] + h) & OC_SHA256_MASK;
}

void oc_sha256_init(oc_sha256 *sha)
{
    sha->state[0] = 0x6a09e667UL; sha->state[1] = 0xbb67ae85UL;
    sha->state[2] = 0x3c6ef372UL; sha->state[3] = 0xa54ff53aUL;
    sha->state[4] = 0x510e527fUL; sha->state[5] = 0x9b05688cUL;
    sha->state[6] = 0x1f83d9abUL; sha->state[7] = 0x5be0cd19UL;
    sha->bytes_high = 0UL;
    sha->bytes_low = 0UL;
    sha->used = 0U;
}

void oc_sha256_update(oc_sha256 *sha, const unsigned char *data, size_t length)
{
    unsigned long added;
    added = (unsigned long)length & OC_SHA256_MASK;
    sha->bytes_low = (sha->bytes_low + added) & OC_SHA256_MASK;
    if (sha->bytes_low < added) sha->bytes_high = (sha->bytes_high + 1UL) & OC_SHA256_MASK;
    /* size_t wider than 32 bits: count the high part too. */
    if (sizeof(size_t) > 4U) {
        size_t high;
        high = length >> 16;
        high >>= 16;
        sha->bytes_high = (sha->bytes_high + (unsigned long)high) & OC_SHA256_MASK;
    }
    while (length > 0U) {
        if (sha->used == 0U && length >= OC_SHA256_BLOCK_BYTES) {
            /* Whole blocks straight from the caller's buffer. */
            oc_sha256_transform(sha, data);
            data += OC_SHA256_BLOCK_BYTES;
            length -= OC_SHA256_BLOCK_BYTES;
            continue;
        }
        sha->block[sha->used++] = *data++;
        length--;
        if (sha->used == OC_SHA256_BLOCK_BYTES) {
            oc_sha256_transform(sha, sha->block);
            sha->used = 0U;
        }
    }
}

void oc_sha256_final(oc_sha256 *sha, unsigned char digest[OC_SHA256_DIGEST_BYTES])
{
    unsigned long high;
    unsigned long low;
    unsigned int i;
    /* Message length in bits across the 64-bit counter split in two words. */
    high = ((sha->bytes_high << 3) | (sha->bytes_low >> 29)) & OC_SHA256_MASK;
    low = (sha->bytes_low << 3) & OC_SHA256_MASK;
    sha->block[sha->used++] = 0x80U;
    if (sha->used > 56U) {
        while (sha->used < 64U) sha->block[sha->used++] = 0U;
        oc_sha256_transform(sha, sha->block);
        sha->used = 0U;
    }
    while (sha->used < 56U) sha->block[sha->used++] = 0U;
    for (i = 0U; i < 4U; i++) sha->block[56U + i] = (unsigned char)(high >> (24U - i * 8U));
    for (i = 0U; i < 4U; i++) sha->block[60U + i] = (unsigned char)(low >> (24U - i * 8U));
    oc_sha256_transform(sha, sha->block);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++)
        digest[i] = (unsigned char)(sha->state[i / 4U] >> (24U - (i & 3U) * 8U));
}

void oc_sha256_digest(
    const unsigned char *data,
    size_t length,
    unsigned char digest[OC_SHA256_DIGEST_BYTES])
{
    oc_sha256 sha;
    oc_sha256_init(&sha);
    oc_sha256_update(&sha, data, length);
    oc_sha256_final(&sha, digest);
}
