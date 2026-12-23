#ifndef OPENCLAW_OC_RANDOM_H
#define OPENCLAW_OC_RANDOM_H

#include <stddef.h>

typedef enum oc_random_result {
    OC_RANDOM_OK = 0,
    OC_RANDOM_INVALID_ARGUMENT = 1,
    OC_RANDOM_SOURCE_FAILED = 2
} oc_random_result;

/*
 * Fills output[0..length) with entropy and returns 0 on success, nonzero on
 * failure. Platform adapters own the entropy source; the portable core only
 * forwards requests to the injected callback and never guesses entropy itself.
 */
typedef int (*oc_random_fill_fn)(void *context, unsigned char *output, size_t length);

typedef struct oc_random_source {
    oc_random_fill_fn fill;
    void *context;
} oc_random_source;

void oc_random_source_init(oc_random_source *source, oc_random_fill_fn fill, void *context);

oc_random_result oc_random_fill(const oc_random_source *source, unsigned char *output, size_t length);

#endif
