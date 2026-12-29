#include <string.h>

#include "openclaw/oc_update_keys.h"

#ifdef OC_UPDATE_TEST_BUILD
/* Generated under build/: OC_UPDATE_TEST_KEY_BYTES (32 values), never
 * committed. Named through a macro: it is no dependency of a release build. */
#define OC_UPDATE_TEST_KEY_FILE "oc_update_test_key.h"
#include OC_UPDATE_TEST_KEY_FILE
#ifndef OC_UPDATE_TEST_KEY_BYTES
#error "oc_update_test_key.h must define OC_UPDATE_TEST_KEY_BYTES"
#endif
#ifdef OC_UPDATE_RELEASE_KEY_PRESENT
#error "a test build must not see the release key"
#endif
static const unsigned char oc_update_key_bytes[OC_UPDATE_KEY_BYTES] = { OC_UPDATE_TEST_KEY_BYTES };
/* Keeps the mark in the binary (stage-workbench-package.sh refuses it). */
const char oc_update_test_mark[] = OC_UPDATE_TEST_MARK;
#else
static const unsigned char oc_update_key_bytes[OC_UPDATE_KEY_BYTES] = { OC_UPDATE_RELEASE_KEY_BYTES };
#endif

void oc_update_trust_get(oc_update_trust *trust)
{
    if (trust == NULL) return;
    memset(trust, 0, sizeof(*trust));
#ifdef OC_UPDATE_TEST_BUILD
    trust->present = 1;
    trust->channel = OC_UPDATE_CHANNEL_TEST;
#else
    trust->present = OC_UPDATE_RELEASE_KEY_PRESENT;
    trust->channel = OC_UPDATE_CHANNEL_RELEASE;
#endif
    memcpy(trust->key, oc_update_key_bytes, OC_UPDATE_KEY_BYTES);
}

int oc_update_is_test_build(void)
{
#ifdef OC_UPDATE_TEST_BUILD
    return 1;
#else
    return 0;
#endif
}
