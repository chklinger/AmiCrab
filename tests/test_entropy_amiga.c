#include <stdio.h>

#include "openclaw/oc_entropy_amiga.h"

int main(void)
{
    oc_entropy_amiga entropy;
    oc_random_source source;
    unsigned char output[16];
    if (oc_entropy_amiga_init(&entropy) != OC_ENTROPY_OK) {
        printf("timer.device entropy adapter unavailable\n");
        return 1;
    }
    if (oc_entropy_amiga_add_rawkey(&entropy, 0x20U, 0U) != OC_ENTROPY_OK ||
        oc_entropy_amiga_add_mousemove(&entropy, 10, 20, 0U) != OC_ENTROPY_OK) {
        oc_entropy_amiga_dispose(&entropy);
        return 1;
    }
    oc_entropy_amiga_random_source(&entropy, &source);
    if (oc_random_fill(&source, output, sizeof(output)) != OC_RANDOM_SOURCE_FAILED) {
        oc_entropy_amiga_dispose(&entropy);
        return 1;
    }
    printf("timer.device EClock event entropy and fail-closed readiness: OK\n");
    oc_entropy_amiga_dispose(&entropy);
    return 0;
}
