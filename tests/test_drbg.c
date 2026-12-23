#include <stdio.h>
#include <string.h>

#include "openclaw/oc_drbg.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    oc_drbg first;
    oc_drbg second;
    oc_random_source source;
    unsigned char a[48];
    unsigned char b[48];
    unsigned char state[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    int nonzero;
    oc_drbg_init(&first);
    oc_drbg_random_source(&source, &first);
    expect_true(oc_random_fill(&source, a, sizeof(a)) == OC_RANDOM_SOURCE_FAILED,
        "unseeded generator fails closed");
    oc_drbg_mix(&first, "device-seed", 11U);
    oc_drbg_mix(&first, "run-unique", 10U);
    oc_drbg_init(&second);
    oc_drbg_mix(&second, "device-seed", 11U);
    oc_drbg_mix(&second, "run-unique", 10U);
    memcpy(state, first.state, sizeof(state));
    expect_true(oc_random_fill(&source, a, sizeof(a)) == OC_RANDOM_OK, "seeded generator fills");
    expect_true(memcmp(state, first.state, sizeof(state)) != 0, "every fill ratchets the state");
    expect_true(oc_drbg_fill(&second, b, sizeof(b)) == 0 && memcmp(a, b, sizeof(a)) == 0,
        "identical mixes give identical output");
    expect_true(memcmp(a, a + 32, 16U) != 0, "consecutive blocks differ");
    expect_true(oc_drbg_fill(&second, b, sizeof(b)) == 0 && memcmp(a, b, sizeof(a)) != 0,
        "later output never repeats earlier output");
    oc_drbg_init(&second);
    oc_drbg_mix(&second, "device-seed", 11U);
    oc_drbg_mix(&second, "run-unique!", 11U);
    expect_true(oc_drbg_fill(&second, b, sizeof(b)) == 0 && memcmp(a, b, sizeof(a)) != 0,
        "different run state gives different output");
    oc_drbg_wipe(&first);
    nonzero = first.seeded;
    for (i = 0U; i < sizeof(first.state); i++) nonzero |= first.state[i];
    expect_true(nonzero == 0 && oc_drbg_fill(&first, a, 4U) != 0, "wipe erases and disables the generator");
    if (failures != 0U) return 1;
    printf("drbg tests passed\n");
    return 0;
}
