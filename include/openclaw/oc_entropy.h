#ifndef OPENCLAW_OC_ENTROPY_H
#define OPENCLAW_OC_ENTROPY_H

#include <stddef.h>

#include "openclaw/oc_random.h"
#include "openclaw/oc_sha256.h"

typedef enum oc_entropy_result {
    OC_ENTROPY_OK = 0,
    OC_ENTROPY_INVALID_ARGUMENT = 1,
    OC_ENTROPY_NOT_READY = 2,
    OC_ENTROPY_FAILED = 3
} oc_entropy_result;

/*
 * Caller-fed sample sources. The portable collector never reads a clock or
 * calls rand() itself; platform adapters push events into it. On AmigaOS the
 * intended feeds are ReAction IDCMP events (RAWKEY, MOUSEMOVE) paired with
 * timer.device ReadEClock() values; OC_ENTROPY_SOURCE_TIMER covers free
 * running EClock reads taken between events.
 */
#define OC_ENTROPY_SOURCE_RAWKEY 0U
#define OC_ENTROPY_SOURCE_MOUSEMOVE 1U
#define OC_ENTROPY_SOURCE_TIMER 2U
#define OC_ENTROPY_SOURCE_OTHER 3U
#define OC_ENTROPY_SOURCE_COUNT 4U

/* Conservative readiness bar: one credited bit per healthy sample, so the
   collector only reports ready after at least 256 non-duplicate samples with
   irregular timing. */
#define OC_ENTROPY_TARGET_BITS 256UL

/* A source that produces this many consecutive uncredited samples is treated
   as stuck and never credited again; its bytes still feed the pool. */
#define OC_ENTROPY_STUCK_LIMIT 256UL

/*
 * Pool state is a 32-byte rolling SHA-256 chain: every accepted sample
 * rehashes the pool together with the sample bytes, so no raw sample data is
 * retained. Output derivation hashes the pool with a counter per 32-byte
 * block and then ratchets the pool forward.
 */
typedef struct oc_entropy_collector {
    unsigned char pool[OC_SHA256_DIGEST_BYTES];
    unsigned long credited_bits;
    unsigned long counter;
    unsigned long previous_value[OC_ENTROPY_SOURCE_COUNT];
    unsigned long previous_time_hi[OC_ENTROPY_SOURCE_COUNT];
    unsigned long previous_time_lo[OC_ENTROPY_SOURCE_COUNT];
    unsigned long previous_delta[OC_ENTROPY_SOURCE_COUNT];
    unsigned long uncredited_run[OC_ENTROPY_SOURCE_COUNT];
    unsigned char has_previous[OC_ENTROPY_SOURCE_COUNT];
    unsigned char has_delta[OC_ENTROPY_SOURCE_COUNT];
    unsigned char source_stuck[OC_ENTROPY_SOURCE_COUNT];
    unsigned char failed;
    unsigned char initialized;
} oc_entropy_collector;

/* Resets the collector to an empty, zero-credit, usable state. */
void oc_entropy_init(oc_entropy_collector *collector);

/*
 * Feeds one event sample. value carries the event payload (raw key code,
 * packed mouse coordinates, ...); time_hi/time_lo carry a high resolution
 * timestamp such as the two EClockVal words. Every well-formed sample is
 * mixed into the pool, but entropy is credited conservatively: a sample
 * identical to the previous one from the same source credits nothing
 * (duplicate check), and a sample whose time_lo delta repeats the previous
 * delta credits nothing (regular-tick health check). Healthy samples credit
 * one bit each. Returns OC_ENTROPY_FAILED once the collector was wiped.
 */
oc_entropy_result oc_entropy_add_sample(
    oc_entropy_collector *collector,
    unsigned int source_id,
    unsigned long value,
    unsigned long time_hi,
    unsigned long time_lo);

/*
 * OC_ENTROPY_OK once at least OC_ENTROPY_TARGET_BITS are credited,
 * OC_ENTROPY_NOT_READY before that, OC_ENTROPY_FAILED after a wipe.
 */
oc_entropy_result oc_entropy_status(const oc_entropy_collector *collector);

/* Credited bits so far; 0 for NULL or failed collectors. */
unsigned long oc_entropy_credited_bits(const oc_entropy_collector *collector);

/*
 * Fills output from the pool via SHA-256 in counter mode and ratchets the
 * pool afterwards so earlier outputs cannot be recomputed from later state.
 * Fails closed: before readiness it writes nothing and returns
 * OC_ENTROPY_NOT_READY; there is no rand()/clock fallback of any kind.
 */
oc_entropy_result oc_entropy_random_fill(
    oc_entropy_collector *collector,
    unsigned char *output,
    size_t length);

/*
 * Binds the collector behind the oc_random_source interface so it can drive
 * oc_keystore_load_or_create. The fill callback reports failure (nonzero)
 * whenever the collector is not ready, keeping the fail-closed contract.
 */
void oc_entropy_random_source_init(
    oc_random_source *source,
    oc_entropy_collector *collector);

/* Securely erases all state; the collector reports OC_ENTROPY_FAILED until
   oc_entropy_init() is called again. */
void oc_entropy_wipe(oc_entropy_collector *collector);

#endif
