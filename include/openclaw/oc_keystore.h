#ifndef OPENCLAW_OC_KEYSTORE_H
#define OPENCLAW_OC_KEYSTORE_H

#include <stddef.h>

#include "openclaw/oc_identity.h"
#include "openclaw/oc_random.h"

typedef enum oc_keystore_result {
    OC_KEYSTORE_OK = 0,
    OC_KEYSTORE_INVALID_ARGUMENT = 1,
    OC_KEYSTORE_NOT_FOUND = 2,
    OC_KEYSTORE_CORRUPT = 3,
    OC_KEYSTORE_IO_ERROR = 4,
    OC_KEYSTORE_EXISTS = 5,
    OC_KEYSTORE_RANDOM_FAILED = 6
} oc_keystore_result;

/*
 * Identity seed file, format version 1, fixed 70 bytes:
 *   offset  0: magic "OCID" (4 bytes)
 *   offset  4: format version, 0x01 (1 byte)
 *   offset  5: seed length, 0x20 (1 byte)
 *   offset  6: Ed25519 seed (32 bytes)
 *   offset 38: SHA-256 over bytes 0..37 (32 bytes)
 * Loading rejects wrong magic/version/length, checksum mismatch, truncation,
 * and trailing bytes as OC_KEYSTORE_CORRUPT.
 */
#define OC_KEYSTORE_FILE_BYTES 70U

/* Longest accepted path including the terminator; saving also needs room for
   the ".tmp" sibling suffix inside the same capacity. */
#define OC_KEYSTORE_PATH_CAPACITY 512U
#define OC_KEYSTORE_TEMP_SUFFIX ".tmp"

/*
 * Reads and validates the seed file. OC_KEYSTORE_NOT_FOUND means the path
 * could not be opened for reading; a file that opens but does not parse as a
 * valid version-1 record is OC_KEYSTORE_CORRUPT; a read error after a
 * successful open is OC_KEYSTORE_IO_ERROR.
 */
oc_keystore_result oc_keystore_load_seed(
    const char *path,
    unsigned char seed[OC_IDENTITY_SEED_BYTES]);

/*
 * Writes the seed via a sibling "<path>.tmp" file that is fully written,
 * flushed, and closed before rename(tmp, path), so the target is never
 * observable in a partial state. An openable target (even a corrupt one)
 * fails with OC_KEYSTORE_EXISTS and is never overwritten; AmigaOS rename()
 * refuses existing targets and the POSIX overwrite case is closed by
 * re-checking the target immediately before the rename. The temp file is
 * removed on every failure path after it was created.
 */
oc_keystore_result oc_keystore_save_seed(
    const char *path,
    const unsigned char seed[OC_IDENTITY_SEED_BYTES]);

/*
 * Loads the stored seed and derives the identity, or on OC_KEYSTORE_NOT_FOUND
 * fills a fresh seed from the random source, persists it, and then derives
 * the identity. A failing random source never creates the target file.
 * Temporary seed copies are wiped before returning. created (optional) is set
 * to 1 when a new seed file was written and 0 when an existing one loaded.
 */
oc_keystore_result oc_keystore_load_or_create(
    const char *path,
    const oc_random_source *random_source,
    oc_identity *identity,
    int *created);

#endif
