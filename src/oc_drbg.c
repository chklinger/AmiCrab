#include <string.h>

#include "openclaw/oc_drbg.h"

static void wipe(void *data, size_t length)
{
    volatile unsigned char *bytes;
    size_t i;
    bytes = (volatile unsigned char *)data;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

void oc_drbg_init(oc_drbg *drbg)
{
    if (drbg == NULL) return;
    memset(drbg, 0, sizeof(*drbg));
}

void oc_drbg_mix(oc_drbg *drbg, const void *data, size_t length)
{
    oc_sha256 sha;
    if (drbg == NULL || (data == NULL && length != 0U)) return;
    oc_sha256_init(&sha);
    oc_sha256_update(&sha, drbg->state, sizeof(drbg->state));
    if (length != 0U) oc_sha256_update(&sha, (const unsigned char *)data, length);
    oc_sha256_final(&sha, drbg->state);
    wipe(&sha, sizeof(sha));
    drbg->seeded = 1;
}

int oc_drbg_fill(void *context, unsigned char *output, size_t length)
{
    oc_drbg *drbg;
    size_t used;
    drbg = (oc_drbg *)context;
    if (drbg == NULL || !drbg->seeded || (output == NULL && length != 0U)) return 1;
    used = 0U;
    while (used < length) {
        oc_sha256 sha;
        unsigned char block[OC_SHA256_DIGEST_BYTES];
        unsigned char counter[4];
        size_t count;
        drbg->counter++;
        counter[0] = (unsigned char)(drbg->counter >> 24);
        counter[1] = (unsigned char)(drbg->counter >> 16);
        counter[2] = (unsigned char)(drbg->counter >> 8);
        counter[3] = (unsigned char)drbg->counter;
        oc_sha256_init(&sha);
        oc_sha256_update(&sha, drbg->state, sizeof(drbg->state));
        oc_sha256_update(&sha, counter, sizeof(counter));
        oc_sha256_final(&sha, block);
        count = length - used;
        if (count > sizeof(block)) count = sizeof(block);
        memcpy(output + used, block, count);
        used += count;
        oc_sha256_init(&sha);
        oc_sha256_update(&sha, drbg->state, sizeof(drbg->state));
        oc_sha256_update(&sha, block, sizeof(block));
        oc_sha256_final(&sha, drbg->state);
        wipe(block, sizeof(block));
        wipe(&sha, sizeof(sha));
    }
    return 0;
}

void oc_drbg_random_source(oc_random_source *source, oc_drbg *drbg)
{
    oc_random_source_init(source, oc_drbg_fill, drbg);
}

void oc_drbg_wipe(oc_drbg *drbg)
{
    if (drbg == NULL) return;
    wipe(drbg, sizeof(*drbg));
}
