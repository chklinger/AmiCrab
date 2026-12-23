#ifndef OPENCLAW_OC_DRBG_H
#define OPENCLAW_OC_DRBG_H

#include <stddef.h>

#include "openclaw/oc_random.h"
#include "openclaw/oc_sha256.h"

/*
 * SHA-256 hash-chain generator for per-connection material (WebSocket keys
 * and masks). Callers mix in secret seed material (the device seed, collected
 * input-event entropy) plus anything unique to the run; output block i is
 * H(state || counter) and every block ratchets the state forward, so earlier
 * outputs cannot be recomputed from a later state. It reports failure until
 * something was mixed in; it is never used to create long-term keys, which
 * stay with the fail-closed oc_entropy collector.
 */
typedef struct oc_drbg {
    unsigned char state[OC_SHA256_DIGEST_BYTES];
    unsigned long counter;
    int seeded;
} oc_drbg;

void oc_drbg_init(oc_drbg *drbg);
void oc_drbg_mix(oc_drbg *drbg, const void *data, size_t length);
/* oc_random_fill_fn contract: 0 on success, nonzero before any mix. */
int oc_drbg_fill(void *drbg, unsigned char *output, size_t length);
void oc_drbg_random_source(oc_random_source *source, oc_drbg *drbg);
void oc_drbg_wipe(oc_drbg *drbg);

#endif
