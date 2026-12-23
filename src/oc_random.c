#include "openclaw/oc_random.h"

void oc_random_source_init(oc_random_source *source, oc_random_fill_fn fill, void *context)
{
    if (source == NULL) return;
    source->fill = fill;
    source->context = context;
}

oc_random_result oc_random_fill(const oc_random_source *source, unsigned char *output, size_t length)
{
    if (source == NULL || source->fill == NULL || (output == NULL && length != 0U)) return OC_RANDOM_INVALID_ARGUMENT;
    if (length == 0U) return OC_RANDOM_OK;
    if (source->fill(source->context, output, length) != 0) return OC_RANDOM_SOURCE_FAILED;
    return OC_RANDOM_OK;
}
