#ifndef OPENCLAW_OC_UPDATE_KEYS_H
#define OPENCLAW_OC_UPDATE_KEYS_H

#include "openclaw/oc_update_manifest.h"

/*
 * The one update key a program trusts.
 *
 * A normal (release) build trusts exactly the release public key below and
 * only manifests of the channel "release". As long as no release key has
 * been made (OC_UPDATE_RELEASE_KEY_PRESENT 0, the state of this tree) such
 * a build refuses every manifest with "this program has no update key";
 * there is no fallback to an unsigned manifest or another key. The
 * release key pair is made once in the Keychain of the build machine;
 * only its public half is entered here, by scripts/release-sign.mjs init,
 * which rewrites only the block below (docs/RELEASE.md).
 *
 * An internal test build is made with -DOC_UPDATE_TEST_BUILD and the
 * include path of a generated oc_update_test_key.h (make amiga-update-test,
 * scripts/update-manifest.mjs keygen/header: a disposable key that exists
 * only under build/). It trusts only that key and only the channel "test",
 * the release key is not compiled into it at all, and its version text
 * carries OC_UPDATE_TEST_MARK so that the package script refuses it.
 */

#define OC_UPDATE_TEST_MARK "AmiCrab-Update-Test-Build"

#ifndef OC_UPDATE_TEST_BUILD
/* The release key, id b22bc1144608fd20 (scripts/release-sign.mjs init; private half in the Keychain). */
#define OC_UPDATE_RELEASE_KEY_PRESENT 1
#define OC_UPDATE_RELEASE_KEY_BYTES \
    0xd9, 0x80, 0x47, 0x27, 0x80, 0x32, 0x2d, 0x43, 0xfe, 0xce, 0xfb, 0x67, 0xfb, 0xfc, 0x5f, 0x00, \
    0xa0, 0xe1, 0x37, 0x3d, 0xb9, 0x1b, 0xf2, 0x14, 0xe1, 0x3f, 0x13, 0xa0, 0xcf, 0x23, 0xe4, 0x59
#endif

/* Fills *trust with this build's key (present 0 when it has none). */
void oc_update_trust_get(oc_update_trust *trust);

/* 1 in a test build. */
int oc_update_is_test_build(void);

#endif
