#include <string.h>

#include "openclaw/oc_entropy.h"

/* Domain separation labels for the pool chain. */
#define OC_ENTROPY_LABEL_SAMPLE 0x53U  /* 'S' */
#define OC_ENTROPY_LABEL_DERIVE 0x44U  /* 'D' */
#define OC_ENTROPY_LABEL_RATCHET 0x52U /* 'R' */

/* Secrets live in the collector only; wipe through a volatile pointer so the
   stores are not optimized away. */
static void oc_entropy_wipe_bytes(unsigned char *data, size_t length)
{
    volatile unsigned char *bytes = data;
    size_t i;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

static void oc_entropy_store_be32(unsigned char *output, unsigned long value)
{
    output[0] = (unsigned char)((value >> 24) & 0xffUL);
    output[1] = (unsigned char)((value >> 16) & 0xffUL);
    output[2] = (unsigned char)((value >> 8) & 0xffUL);
    output[3] = (unsigned char)(value & 0xffUL);
}

static int oc_entropy_usable(const oc_entropy_collector *collector)
{
    return collector != NULL && collector->initialized == 1U &&
        collector->failed == 0U;
}

void oc_entropy_init(oc_entropy_collector *collector)
{
    if (collector == NULL) return;
    memset(collector, 0, sizeof(*collector));
    collector->initialized = 1U;
}

/* pool = SHA256(pool || label || payload); all 32-bit words big-endian. */
static void oc_entropy_mix(
    oc_entropy_collector *collector,
    unsigned char label,
    const unsigned char *payload,
    size_t payload_length)
{
    oc_sha256 sha;
    oc_sha256_init(&sha);
    oc_sha256_update(&sha, collector->pool, sizeof(collector->pool));
    oc_sha256_update(&sha, &label, 1U);
    if (payload_length != 0U) oc_sha256_update(&sha, payload, payload_length);
    oc_sha256_final(&sha, collector->pool);
    oc_entropy_wipe_bytes((unsigned char *)&sha, sizeof(sha));
}

oc_entropy_result oc_entropy_add_sample(
    oc_entropy_collector *collector,
    unsigned int source_id,
    unsigned long value,
    unsigned long time_hi,
    unsigned long time_lo)
{
    unsigned char payload[16];
    unsigned long delta;
    int credit;
    if (collector == NULL || source_id >= OC_ENTROPY_SOURCE_COUNT)
        return OC_ENTROPY_INVALID_ARGUMENT;
    if (!oc_entropy_usable(collector)) return OC_ENTROPY_FAILED;
    oc_entropy_store_be32(payload, (unsigned long)source_id);
    oc_entropy_store_be32(payload + 4, value);
    oc_entropy_store_be32(payload + 8, time_hi);
    oc_entropy_store_be32(payload + 12, time_lo);
    oc_entropy_mix(collector, OC_ENTROPY_LABEL_SAMPLE, payload, sizeof(payload));
    /* Conservative crediting: a sample earns its single bit only against a
       full baseline (previous sample and previous delta) and only when it
       passes every health check; the first two samples per source earn
       nothing. */
    credit = 0;
    delta = (time_lo - collector->previous_time_lo[source_id]) & 0xffffffffUL;
    if (collector->has_previous[source_id] == 1U) {
        if (collector->has_delta[source_id] == 1U &&
            delta != collector->previous_delta[source_id] &&
            !(value == collector->previous_value[source_id] &&
                time_hi == collector->previous_time_hi[source_id] &&
                time_lo == collector->previous_time_lo[source_id])) {
            credit = 1; /* distinct event with irregular timing */
        }
        collector->previous_delta[source_id] = delta;
        collector->has_delta[source_id] = 1U;
    }
    collector->previous_value[source_id] = value;
    collector->previous_time_hi[source_id] = time_hi;
    collector->previous_time_lo[source_id] = time_lo;
    collector->has_previous[source_id] = 1U;
    if (collector->source_stuck[source_id] == 1U) credit = 0;
    if (credit == 1) {
        collector->credited_bits++;
        collector->uncredited_run[source_id] = 0UL;
    } else if (collector->source_stuck[source_id] == 0U) {
        collector->uncredited_run[source_id]++;
        if (collector->uncredited_run[source_id] >= OC_ENTROPY_STUCK_LIMIT) {
            collector->source_stuck[source_id] = 1U;
        }
    }
    return OC_ENTROPY_OK;
}

oc_entropy_result oc_entropy_status(const oc_entropy_collector *collector)
{
    if (collector == NULL) return OC_ENTROPY_INVALID_ARGUMENT;
    if (!oc_entropy_usable(collector)) return OC_ENTROPY_FAILED;
    return collector->credited_bits >= OC_ENTROPY_TARGET_BITS
        ? OC_ENTROPY_OK
        : OC_ENTROPY_NOT_READY;
}

unsigned long oc_entropy_credited_bits(const oc_entropy_collector *collector)
{
    if (collector == NULL || !oc_entropy_usable(collector)) return 0UL;
    return collector->credited_bits;
}

oc_entropy_result oc_entropy_random_fill(
    oc_entropy_collector *collector,
    unsigned char *output,
    size_t length)
{
    unsigned char counter_bytes[4];
    unsigned char block[OC_SHA256_DIGEST_BYTES];
    oc_sha256 sha;
    size_t produced;
    size_t chunk;
    oc_entropy_result status;
    if (output == NULL && length != 0U) return OC_ENTROPY_INVALID_ARGUMENT;
    status = oc_entropy_status(collector);
    if (status != OC_ENTROPY_OK) return status;
    produced = 0U;
    while (produced < length) {
        oc_entropy_store_be32(counter_bytes, collector->counter);
        collector->counter = (collector->counter + 1UL) & 0xffffffffUL;
        oc_sha256_init(&sha);
        oc_sha256_update(&sha, collector->pool, sizeof(collector->pool));
        {
            unsigned char label = OC_ENTROPY_LABEL_DERIVE;
            oc_sha256_update(&sha, &label, 1U);
        }
        oc_sha256_update(&sha, counter_bytes, sizeof(counter_bytes));
        oc_sha256_final(&sha, block);
        chunk = length - produced;
        if (chunk > sizeof(block)) chunk = sizeof(block);
        memcpy(output + produced, block, chunk);
        produced += chunk;
    }
    oc_entropy_wipe_bytes(block, sizeof(block));
    oc_entropy_wipe_bytes((unsigned char *)&sha, sizeof(sha));
    /* Forward ratchet: later state cannot reproduce the bytes just issued. */
    oc_entropy_mix(collector, OC_ENTROPY_LABEL_RATCHET, NULL, 0U);
    return OC_ENTROPY_OK;
}

static int oc_entropy_source_fill(void *context, unsigned char *output, size_t length)
{
    oc_entropy_collector *collector = (oc_entropy_collector *)context;
    return oc_entropy_random_fill(collector, output, length) == OC_ENTROPY_OK
        ? 0
        : -1;
}

void oc_entropy_random_source_init(
    oc_random_source *source,
    oc_entropy_collector *collector)
{
    oc_random_source_init(source, oc_entropy_source_fill, collector);
}

void oc_entropy_wipe(oc_entropy_collector *collector)
{
    if (collector == NULL) return;
    oc_entropy_wipe_bytes((unsigned char *)collector, sizeof(*collector));
    collector->failed = 1U;
}
