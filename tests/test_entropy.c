#include <stdio.h>
#include <string.h>

#include "openclaw/oc_entropy.h"
#include "openclaw/oc_random.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* Simple deterministic PRNG for synthesizing "jittery" sample streams; it
   only shapes test inputs and plays no role in the collector itself. */
static unsigned long next_lcg(unsigned long *state)
{
    *state = (*state * 1103515245UL + 12345UL) & 0x7fffffffUL;
    return *state;
}

/* Feeds count healthy samples: distinct values and irregular time deltas so
   each one earns the single conservative credit bit. */
static void feed_healthy(
    oc_entropy_collector *collector,
    unsigned int source_id,
    unsigned long seed,
    unsigned long count)
{
    unsigned long state = seed;
    unsigned long time_lo = 1000UL;
    unsigned long i;
    for (i = 0UL; i < count; i++) {
        unsigned long jitter = next_lcg(&state);
        time_lo += 17UL + (jitter & 0x3ffUL);
        expect_true(oc_entropy_add_sample(collector, source_id,
            jitter ^ (i << 4), jitter & 0xffUL, time_lo) == OC_ENTROPY_OK,
            "healthy sample is accepted");
    }
}

static void to_hex(const unsigned char *data, size_t length, char *output)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;
    for (i = 0U; i < length; i++) {
        output[i * 2U] = digits[(data[i] >> 4) & 0x0fU];
        output[i * 2U + 1U] = digits[data[i] & 0x0fU];
    }
    output[length * 2U] = '\0';
}

static void test_insufficient_entropy(void)
{
    oc_entropy_collector collector;
    oc_random_source source;
    unsigned char output[32];
    unsigned int i;
    oc_entropy_init(&collector);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_NOT_READY,
        "fresh collector is not ready");
    expect_true(oc_entropy_credited_bits(&collector) == 0UL,
        "fresh collector has zero credited bits");
    memset(output, 0xa5, sizeof(output));
    expect_true(oc_entropy_random_fill(&collector, output, sizeof(output)) ==
        OC_ENTROPY_NOT_READY, "fill before readiness fails closed");
    for (i = 0U; i < sizeof(output); i++) {
        if (output[i] != 0xa5U) break;
    }
    expect_true(i == sizeof(output), "failed fill writes no bytes");
    /* A few samples are nowhere near the 256-bit bar. */
    feed_healthy(&collector, OC_ENTROPY_SOURCE_RAWKEY, 7UL, 10UL);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_NOT_READY,
        "ten samples stay below the readiness bar");
    expect_true(oc_entropy_random_fill(&collector, output, sizeof(output)) ==
        OC_ENTROPY_NOT_READY, "fill stays closed below the bar");
    /* The oc_random_source bridge must fail just as closed, so a keystore
       create path can never run on an unseeded collector. */
    oc_entropy_random_source_init(&source, &collector);
    expect_true(oc_random_fill(&source, output, sizeof(output)) ==
        OC_RANDOM_SOURCE_FAILED, "random source bridge fails before readiness");
    oc_entropy_wipe(&collector);
}

static void test_duplicate_and_regular_samples(void)
{
    oc_entropy_collector collector;
    unsigned long i;
    oc_entropy_init(&collector);
    /* The same event replayed endlessly must never accumulate credit. */
    for (i = 0UL; i < 2000UL; i++) {
        expect_true(oc_entropy_add_sample(&collector, OC_ENTROPY_SOURCE_RAWKEY,
            0x45UL, 0UL, 12345UL) == OC_ENTROPY_OK, "duplicate sample is mixed");
    }
    expect_true(oc_entropy_credited_bits(&collector) == 0UL,
        "duplicate samples earn no credit");
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_NOT_READY,
        "duplicate flood never reaches readiness");
    oc_entropy_wipe(&collector);
    /* A perfectly regular tick (constant delta) is equally worthless even
       though every sample differs. */
    oc_entropy_init(&collector);
    for (i = 0UL; i < 2000UL; i++) {
        expect_true(oc_entropy_add_sample(&collector, OC_ENTROPY_SOURCE_TIMER,
            i, 0UL, 1000UL + i * 50UL) == OC_ENTROPY_OK, "regular tick is mixed");
    }
    expect_true(oc_entropy_credited_bits(&collector) == 0UL,
        "regular ticks earn no credit");
    oc_entropy_wipe(&collector);
}

static void test_stuck_source_detection(void)
{
    oc_entropy_collector collector;
    unsigned long i;
    unsigned long before;
    oc_entropy_init(&collector);
    /* Push the rawkey source past the stuck limit with duplicates. */
    for (i = 0UL; i < OC_ENTROPY_STUCK_LIMIT + 10UL; i++) {
        oc_entropy_add_sample(&collector, OC_ENTROPY_SOURCE_RAWKEY,
            0x10UL, 0UL, 777UL);
    }
    before = oc_entropy_credited_bits(&collector);
    expect_true(before == 0UL, "stuck source earned nothing");
    /* Even healthy-looking samples from a stuck source stay uncredited. */
    feed_healthy(&collector, OC_ENTROPY_SOURCE_RAWKEY, 99UL, 50UL);
    expect_true(oc_entropy_credited_bits(&collector) == 0UL,
        "a stuck source is never credited again");
    /* Other sources are unaffected and can still reach readiness. */
    feed_healthy(&collector, OC_ENTROPY_SOURCE_MOUSEMOVE, 5UL, 400UL);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_OK,
        "healthy second source still reaches readiness");
    oc_entropy_wipe(&collector);
}

static void test_readiness_and_output(void)
{
    oc_entropy_collector collector;
    oc_random_source source;
    unsigned char first[64];
    unsigned char second[64];
    unsigned int i;
    oc_entropy_init(&collector);
    feed_healthy(&collector, OC_ENTROPY_SOURCE_RAWKEY, 11UL, 150UL);
    feed_healthy(&collector, OC_ENTROPY_SOURCE_MOUSEMOVE, 22UL, 150UL);
    expect_true(oc_entropy_credited_bits(&collector) >= OC_ENTROPY_TARGET_BITS,
        "mixed healthy sources reach the credit target");
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_OK,
        "collector reports ready");
    expect_true(oc_entropy_random_fill(&collector, first, sizeof(first)) ==
        OC_ENTROPY_OK, "fill succeeds once ready");
    expect_true(oc_entropy_random_fill(&collector, second, sizeof(second)) ==
        OC_ENTROPY_OK, "second fill succeeds");
    expect_true(memcmp(first, second, sizeof(first)) != 0,
        "ratchet makes consecutive outputs differ");
    for (i = 0U; i < sizeof(first); i++) {
        if (first[i] != first[0]) break;
    }
    expect_true(i != sizeof(first), "output is not a constant byte");
    /* The bridge works once ready. */
    oc_entropy_random_source_init(&source, &collector);
    expect_true(oc_random_fill(&source, first, sizeof(first)) == OC_RANDOM_OK,
        "random source bridge delivers once ready");
    oc_entropy_wipe(&collector);
}

static void test_deterministic_vector(void)
{
    /* Pinned output of the fixed construction below; a change here means the
       derivation (hash framing, crediting, ratchet) changed incompatibly. */
    static const char expected_hex[] =
        "ab8a34a7d6893ef15476d3b83e5784120bb286ac6de9065c313e372810c5cccb";
    oc_entropy_collector one;
    oc_entropy_collector two;
    unsigned char output_one[32];
    unsigned char output_two[32];
    char hex[65];
    unsigned long i;
    oc_entropy_init(&one);
    oc_entropy_init(&two);
    /* 300 fixed samples with quadratic timestamps: distinct values and a
       changing delta, so every sample after the baseline earns credit. */
    for (i = 0UL; i < 300UL; i++) {
        oc_entropy_add_sample(&one, OC_ENTROPY_SOURCE_RAWKEY,
            i * 3UL + 1UL, i >> 8, 1000UL + i * i);
        oc_entropy_add_sample(&two, OC_ENTROPY_SOURCE_RAWKEY,
            i * 3UL + 1UL, i >> 8, 1000UL + i * i);
    }
    expect_true(oc_entropy_credited_bits(&one) == 298UL,
        "fixed stream credits every sample after the two-sample baseline");
    expect_true(oc_entropy_random_fill(&one, output_one, sizeof(output_one)) ==
        OC_ENTROPY_OK, "deterministic fill succeeds");
    expect_true(oc_entropy_random_fill(&two, output_two, sizeof(output_two)) ==
        OC_ENTROPY_OK, "second collector fill succeeds");
    expect_true(memcmp(output_one, output_two, sizeof(output_one)) == 0,
        "identical sample streams derive identical bytes");
    to_hex(output_one, sizeof(output_one), hex);
    expect_true(strcmp(hex, expected_hex) == 0,
        "derived bytes match the pinned vector");
    oc_entropy_wipe(&one);
    oc_entropy_wipe(&two);
}

static void test_wipe_and_failure(void)
{
    oc_entropy_collector collector;
    unsigned char output[16];
    unsigned char zero[sizeof(oc_entropy_collector)];
    oc_entropy_init(&collector);
    feed_healthy(&collector, OC_ENTROPY_SOURCE_RAWKEY, 3UL, 300UL);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_OK,
        "collector is ready before the wipe");
    oc_entropy_wipe(&collector);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_FAILED,
        "wiped collector reports failure");
    expect_true(oc_entropy_credited_bits(&collector) == 0UL,
        "wiped collector reports zero credit");
    expect_true(oc_entropy_random_fill(&collector, output, sizeof(output)) ==
        OC_ENTROPY_FAILED, "wiped collector refuses to fill");
    expect_true(oc_entropy_add_sample(&collector, OC_ENTROPY_SOURCE_RAWKEY,
        1UL, 2UL, 3UL) == OC_ENTROPY_FAILED, "wiped collector refuses samples");
    /* Everything except the failure marker is zero after the wipe. */
    memset(zero, 0, sizeof(zero));
    collector.failed = 0U;
    expect_true(memcmp(&collector, zero, sizeof(zero)) == 0,
        "wipe clears the pool and bookkeeping");
    /* Re-initialization restores a usable, empty collector. */
    oc_entropy_init(&collector);
    expect_true(oc_entropy_status(&collector) == OC_ENTROPY_NOT_READY,
        "re-initialized collector starts over at not ready");
    oc_entropy_wipe(&collector);
}

static void test_invalid_arguments(void)
{
    oc_entropy_collector collector;
    unsigned char output[8];
    oc_entropy_init(&collector);
    expect_true(oc_entropy_add_sample(NULL, OC_ENTROPY_SOURCE_RAWKEY,
        1UL, 2UL, 3UL) == OC_ENTROPY_INVALID_ARGUMENT,
        "NULL collector is rejected");
    expect_true(oc_entropy_add_sample(&collector, OC_ENTROPY_SOURCE_COUNT,
        1UL, 2UL, 3UL) == OC_ENTROPY_INVALID_ARGUMENT,
        "out-of-range source id is rejected");
    expect_true(oc_entropy_status(NULL) == OC_ENTROPY_INVALID_ARGUMENT,
        "NULL status query is rejected");
    expect_true(oc_entropy_credited_bits(NULL) == 0UL,
        "NULL credit query reports zero");
    expect_true(oc_entropy_random_fill(NULL, output, sizeof(output)) ==
        OC_ENTROPY_INVALID_ARGUMENT, "NULL collector cannot fill");
    expect_true(oc_entropy_random_fill(&collector, NULL, 4U) ==
        OC_ENTROPY_INVALID_ARGUMENT, "NULL output with length is rejected");
    oc_entropy_wipe(&collector);
}

int main(void)
{
    test_insufficient_entropy();
    test_duplicate_and_regular_samples();
    test_stuck_source_detection();
    test_readiness_and_output();
    test_deterministic_vector();
    test_wipe_and_failure();
    test_invalid_arguments();
    if (failures != 0) {
        fprintf(stderr, "%d entropy test failure(s)\n", failures);
        return 1;
    }
    printf("entropy tests passed\n");
    return 0;
}
