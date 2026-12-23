#ifndef OPENCLAW_OC_CREDSTORE_H
#define OPENCLAW_OC_CREDSTORE_H

#include <stddef.h>

typedef enum oc_credstore_result {
    OC_CREDSTORE_OK = 0,
    OC_CREDSTORE_INVALID_ARGUMENT = 1,
    OC_CREDSTORE_NOT_FOUND = 2,
    OC_CREDSTORE_CORRUPT = 3,
    OC_CREDSTORE_IO_ERROR = 4,
    OC_CREDSTORE_EXISTS = 5,
    OC_CREDSTORE_GATEWAY_MISMATCH = 6,
    OC_CREDSTORE_STATE_INVALID = 7
} oc_credstore_result;

/* Pairing starts with a short-lived bootstrap token and transitions exactly
   once to the durable device token issued by the gateway. */
#define OC_CREDSTORE_TOKEN_BOOTSTRAP 0x01U
#define OC_CREDSTORE_TOKEN_DEVICE 0x02U

/* Longest stored strings, excluding the terminator. */
#define OC_CREDSTORE_GATEWAY_ID_MAX 128U
#define OC_CREDSTORE_TOKEN_MAX 192U
#define OC_CREDSTORE_GATEWAY_ID_CAPACITY (OC_CREDSTORE_GATEWAY_ID_MAX + 1U)
#define OC_CREDSTORE_TOKEN_CAPACITY (OC_CREDSTORE_TOKEN_MAX + 1U)

/*
 * Credential file, format version 1, fixed 360 bytes:
 *   offset   0: magic "OCCR" (4 bytes)
 *   offset   4: format version, 0x01 (1 byte)
 *   offset   5: token kind, bootstrap/device (1 byte)
 *   offset   6: gateway id length, 1..128 (1 byte)
 *   offset   7: token length, 1..192 (1 byte)
 *   offset   8: gateway id, zero padded to 128 bytes
 *   offset 136: token, zero padded to 192 bytes
 *   offset 328: SHA-256 over bytes 0..327 (32 bytes)
 * Loading rejects wrong magic/version/kind, out-of-range lengths, embedded
 * NULs, nonzero padding, checksum mismatch, truncation, and trailing bytes
 * as OC_CREDSTORE_CORRUPT.
 */
#define OC_CREDSTORE_FILE_BYTES 360U

/* Longest accepted path including the terminator; saving also needs room for
   the ".tmp" sibling suffix inside the same capacity. */
#define OC_CREDSTORE_PATH_CAPACITY 512U
#define OC_CREDSTORE_TEMP_SUFFIX ".tmp"
#define OC_CREDSTORE_BACKUP_SUFFIX ".bak"

/* In-memory credential; both strings are NUL terminated. */
typedef struct oc_credential {
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    char token[OC_CREDSTORE_TOKEN_CAPACITY];
    unsigned char token_kind;
} oc_credential;

/* Fills the credential from caller strings and validates lengths and kind. */
oc_credstore_result oc_credential_set(
    oc_credential *credential,
    const char *gateway_id,
    const char *token,
    unsigned char token_kind);

/* Securely erases the credential, including the token. */
void oc_credential_wipe(oc_credential *credential);

/*
 * Reads and validates the credential file, then requires the stored gateway
 * id to match expected_gateway_id exactly; on mismatch the output is wiped
 * and OC_CREDSTORE_GATEWAY_MISMATCH returned, so a credential can never be
 * presented to a different gateway. OC_CREDSTORE_NOT_FOUND means the path
 * could not be opened for reading; a file that opens but does not parse as a
 * valid version-1 record is OC_CREDSTORE_CORRUPT; a read error after a
 * successful open is OC_CREDSTORE_IO_ERROR.
 */
oc_credstore_result oc_credstore_load(
    const char *path,
    const char *expected_gateway_id,
    oc_credential *credential);

/*
 * Writes the credential via a sibling "<path>.tmp" file that is fully
 * written, flushed, and closed before rename(tmp, path), so the target is
 * never observable in a partial state. An openable target (even a corrupt
 * one) fails with OC_CREDSTORE_EXISTS and is never overwritten; AmigaOS
 * rename() refuses existing targets and the POSIX overwrite case is closed by
 * re-checking the target immediately before the rename. The temp file is
 * removed on every failure path after it was created.
 */
oc_credstore_result oc_credstore_save(
    const char *path,
    const oc_credential *credential);

/*
 * The one sanctioned replacement: upgrades a stored bootstrap credential to
 * the device token issued by the same gateway. Loads and validates the
 * existing record, requires an exact gateway id match and bootstrap kind,
 * then commits the device record through a fully flushed "<path>.tmp"
 * sibling. On POSIX the rename replaces the target atomically; AmigaOS
 * rename() refuses existing targets, so only there the commit falls back to
 * old-to-".bak", temp-to-target, then backup removal. A failed second rename
 * restores the old target while retaining the complete new temp record if
 * rollback itself fails. A record already
 * holding a device token is OC_CREDSTORE_STATE_INVALID and stays untouched.
 */
oc_credstore_result oc_credstore_promote(
    const char *path,
    const char *expected_gateway_id,
    const char *device_token);

#define OC_CREDSTORE_OLD_SUFFIX ".old"

/*
 * Re-pairing after the profile's gateway address changed: the record at path
 * must be valid and bound to a different gateway id (otherwise the load
 * result is returned and nothing changes). That record is kept as
 * "<path>.old" (replacing an earlier one) and a bootstrap record for
 * gateway_id with the user's bootstrap token takes its place. The old token is
 * never presented to the new gateway. If the new record cannot be written,
 * the old record is moved back.
 */
oc_credstore_result oc_credstore_rebind_bootstrap(
    const char *path,
    const char *gateway_id,
    const char *bootstrap_token);

#endif
