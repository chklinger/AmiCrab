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
    OC_CREDSTORE_STATE_INVALID = 7,
    /* oc_credstore_load_for: paired over another transport or pin. */
    OC_CREDSTORE_TRANSPORT_MISMATCH = 8,
    /* oc_credstore_load_for: a version-1 record (an earlier AmiCrab) that
     * was not adopted (oc_credstore_adopt, #117): its transport is not
     * known, it is not used; adoption or a new token re-pairs. */
    OC_CREDSTORE_TRANSPORT_UNKNOWN = 9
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
/* A pending token's binding (oc_token_file.h): the gateway id's
 * "host:port", then "#ws" or "#wss:" and the 64-digit certificate pin. */
#define OC_TOKEN_BINDING_MAX (OC_CREDSTORE_GATEWAY_ID_MAX + 5U + 64U)
#define OC_TOKEN_BINDING_CAPACITY (OC_TOKEN_BINDING_MAX + 1U)

/* The transport a credential was paired over (review #5): "ws", or "wss:"
 * and the canonical (upper-case hex) SHA-256 certificate pin. */
#define OC_CREDSTORE_TRANSPORT_MAX 68U
#define OC_CREDSTORE_TRANSPORT_CAPACITY (OC_CREDSTORE_TRANSPORT_MAX + 1U)

/*
 * Credential file, format version 2 (written), fixed 432 bytes:
 *   offset   0: magic "OCCR" (4 bytes)
 *   offset   4: format version, 0x02 (1 byte)
 *   offset   5: token kind, bootstrap/device (1 byte)
 *   offset   6: gateway id length, 1..128 (1 byte)
 *   offset   7: token length, 1..192 (1 byte)
 *   offset   8: transport length, 2..68 (1 byte), then 3 zero bytes
 *   offset  12: gateway id, zero padded to 128 bytes
 *   offset 140: token, zero padded to 192 bytes
 *   offset 332: transport, zero padded to 68 bytes
 *   offset 400: SHA-256 over bytes 0..399 (32 bytes)
 * The transport is part of the same checksummed record as the token, so a
 * credential generation and its transport are written, replaced and
 * recovered together; nothing outside the record says which transport a
 * token belongs to.
 *
 * Version 1 (AmiCrab up to 1.0.20; 360 bytes: header as above without
 * the transport, gateway id at 8, token at 136, SHA-256 at 328) is still
 * read. It is never written again and never changed: an earlier version
 * (also after an update rollback) keeps reading it. Its transport is ""
 * (oc_credstore_load_for: OC_CREDSTORE_TRANSPORT_UNKNOWN) unless it was
 * adopted (#117, oc_credstore_adopt): "<path>.adp" (476 bytes, "OCCA"
 * version 2, checksummed) holds the candidate transports (1..4) the
 * stored configuration of the earlier version names for exactly this
 * record image (SHA-256) and gateway id, and a state: active (exactly one,
 * decided automatically) or pending (needs the owner's local confirmation
 * of one of them, "<path>.adc", 300 bytes, "OCCK", bound to the record
 * image and the .adp image). Damaged, unreadable or stale ones never
 * apply and are never replaced; nothing applies beside a version-2
 * record. Every write of the record (promote, rotate, install) writes
 * version 2 with the transport and drops both; forget removes them too.
 *
 * Loading rejects wrong magic/version/kind, a size that is not the
 * version's, out-of-range lengths, embedded NULs, nonzero padding, an
 * invalid transport, checksum mismatch, truncation, and trailing bytes as
 * OC_CREDSTORE_CORRUPT.
 */
#define OC_CREDSTORE_FILE_BYTES 432U
#define OC_CREDSTORE_FILE_BYTES_V1 360U

/* Longest accepted path including the terminator; saving also needs room for
   the ".tmp" sibling suffix inside the same capacity. */
#define OC_CREDSTORE_PATH_CAPACITY 512U
#define OC_CREDSTORE_TEMP_SUFFIX ".tmp"
#define OC_CREDSTORE_BACKUP_SUFFIX ".bak"

/* In-memory credential; all strings are NUL terminated. transport is ""
 * for a version-1 record. */
typedef struct oc_credential {
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    char token[OC_CREDSTORE_TOKEN_CAPACITY];
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    unsigned char token_kind;
} oc_credential;

/* 1 when transport has the form above. */
int oc_credstore_transport_valid(const char *transport);

/* Fills the credential from caller strings and validates lengths and kind
 * (transport ""; oc_credential_set_transport sets it, which saving
 * requires). */
oc_credstore_result oc_credential_set(
    oc_credential *credential,
    const char *gateway_id,
    const char *token,
    unsigned char token_kind);

oc_credstore_result oc_credential_set_transport(oc_credential *credential,
    const char *transport);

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
 *
 * Every read (load, load_for, bound_to, install) first restores a missing
 * record from a valid "<path>.bak" (#49): the AmigaOS commit below leaves
 * the last committed record there when interrupted between its two
 * renames. The restore never replaces an existing file, also not an
 * unreadable or concurrently created one (AmigaOS rename(); on POSIX a hard
 * link, then the ".bak" is removed). An invalid ".bak" and "<path>.tmp"
 * are never used. A record that exists but cannot be read, or a valid
 * ".bak" that cannot be put back or read, is OC_CREDSTORE_IO_ERROR, not
 * OC_CREDSTORE_NOT_FOUND. Only proven absence counts as missing: on POSIX
 * ENOENT, on AmigaOS a Lock() failing with ERROR_OBJECT_NOT_FOUND or
 * ERROR_DIR_NOT_FOUND; a locked object (ERROR_OBJECT_IN_USE) or any other
 * error is not missing, so forget, load, snapshot and install fail closed.
 */
oc_credstore_result oc_credstore_load(
    const char *path,
    const char *expected_gateway_id,
    oc_credential *credential);

/* 1 when path holds a valid record (any gateway id) paired over exactly
 * transport; 0 otherwise (none, version 1, another transport, damaged). */
int oc_credstore_bound_to(const char *path, const char *transport);

/*
 * The load every user of the token goes through (chat, terminal, media,
 * node): as oc_credstore_load, and the record must have been paired over
 * exactly transport. Another one is OC_CREDSTORE_TRANSPORT_MISMATCH, a
 * version-1 record OC_CREDSTORE_TRANSPORT_UNKNOWN; the output is wiped and
 * the file left as it is in both cases.
 */
oc_credstore_result oc_credstore_load_for(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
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
 * old-to-".bak", temp-to-target, then backup removal. A ".bak" left from an
 * earlier commit is older than the validated record and is removed first; one
 * that cannot be removed refuses the commit (OC_CREDSTORE_IO_ERROR, #49).
 * A failed second rename
 * restores the old target while retaining the complete new temp record if
 * rollback itself fails. A record already
 * holding a device token is OC_CREDSTORE_STATE_INVALID and stays untouched.
 * The record must be bound to transport (oc_credstore_load_for) and keeps it.
 */
/* (oc_credstore_snapshot_take: a missing record is first restored from
 * ".bak" as by every read; a ".bak" that cannot be put back, or a record
 * that exists but cannot be opened, is OC_CREDSTORE_SNAPSHOT_UNKNOWN, so
 * oc_credstore_install_if never installs on a stale "absent".) */
oc_credstore_result oc_credstore_promote(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
    const char *device_token);

/*
 * The second sanctioned replacement (1.0.17): after the Gateway owner
 * approved a scope upgrade of this device (device.scopes.waitUpgrade), the
 * Gateway issued a new device token and the old one no longer
 * authenticates. Compare and swap: the record must be a device record of
 * expected_gateway_id still holding exactly expected_token, otherwise it
 * stays untouched (OC_CREDSTORE_STATE_INVALID); the commit is the one of
 * oc_credstore_promote.
 */
oc_credstore_result oc_credstore_rotate(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
    const char *expected_token,
    const char *device_token);

#define OC_CREDSTORE_OLD_SUFFIX ".old"

/*
 * The record of a pairing that has just authenticated (review #4/#5): only
 * then is a pending token's pairing written, so a token that was spent or
 * typed for another generation never displaces a record that works. With
 * no file the record is created; a valid record of any gateway id,
 * transport or version is kept as "<path>.old" (replacing an earlier one)
 * and the new one takes its place, or is moved back when that cannot be
 * written. A damaged or unreadable file is left alone (its load result).
 * A stale "<path>.bak" is removed before the record moves aside, so it can
 * never be restored in place of the new pairing (IO_ERROR if it stays).
 */
oc_credstore_result oc_credstore_install(
    const char *path,
    const oc_credential *credential);

/* Most candidate transports one adoption keeps (#117). */
#define OC_CREDSTORE_ADOPT_MAX 4U

/*
 * #117: the take-over of a version-1 record (AmiCrab and OpenClawNode up
 * to 1.0.20) without a new pairing. transports are the distinct ones the
 * caller derived from the stored configuration the earlier version used
 * for this record (oc_cred_adopt.h), never from Settings edits or
 * command-line overrides. automatic with exactly one makes the adoption
 * active (the record is used over it at once); count 0 decides "none"
 * (nothing the stored configuration named fits: never used, never
 * decided again); otherwise it is pending and nothing is sent until
 * oc_credstore_confirm. The record must be version 1
 * and name exactly expected_gateway_id (else OC_CREDSTORE_GATEWAY_MISMATCH;
 * version 2: OC_CREDSTORE_STATE_INVALID); it is left byte for byte as it
 * is. "<path>.adp" is created (fully written "<path>.adt", then a move
 * that never replaces) only while the record is still exactly the image
 * read. The decision is taken once: an existing adoption is never
 * changed or replaced - the same decision again is OC_CREDSTORE_OK, any
 * other, and any damaged, unreadable or stale ".adp", is
 * OC_CREDSTORE_STATE_INVALID with nothing written. A failure leaves the
 * record as it was and no adoption behind.
 */
oc_credstore_result oc_credstore_adopt(
    const char *path,
    const char *expected_gateway_id,
    const char *const *transports,
    unsigned int count,
    int automatic);
/* (count 0: transports may be NULL.) */

/*
 * #117: 1 when path holds a valid version-1 record without any adoption
 * file yet (gateway_id: the record's); 0 when there is nothing to decide
 * (no record, version 2, damaged, or decided - also by an unreadable or
 * damaged ".adp", which is never replaced); -1 when the record exists but
 * cannot be read now. Writers of connection settings wait for 0 (the
 * stored configuration it was used with would be lost otherwise).
 */
int oc_credstore_adopt_state(const char *path,
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY]);

/* 1 when the version-1 record at path (of expected_gateway_id) has a valid
 * pending adoption that lists transport and no confirmation file at all:
 * the owner may confirm it (oc_credstore_confirm). */
int oc_credstore_adopt_pending(const char *path, const char *expected_gateway_id,
    const char *transport);

/*
 * The owner's local confirmation of a pending adoption: transport must be
 * one it lists. Writes "<path>.adc" ("<path>.act", then a move that never
 * replaces) only while the record is unchanged; from then on the record
 * is used over exactly transport. Once confirmed, the same transport is
 * OC_CREDSTORE_OK and every other OC_CREDSTORE_STATE_INVALID; a damaged
 * confirmation is never replaced (STATE_INVALID).
 */
oc_credstore_result oc_credstore_confirm(
    const char *path,
    const char *expected_gateway_id,
    const char *transport);

/*
 * The explicit forget of a pairing (#49): removes "<path>.bak" first, then
 * the record, so no read restores a forgotten pairing - also when only the
 * ".bak" is left. If either stays, OC_CREDSTORE_IO_ERROR (fail closed; when
 * the ".bak" stays, the record is left as it was). "<path>.tmp" and
 * "<path>.old" are never read but hold tokens: removed best effort, as
 * are the adoption ".adp"/".adt" and confirmation ".adc"/".act" (#117). OK also
 * when nothing was there.
 */
oc_credstore_result oc_credstore_forget(const char *path);

/*
 * What the credential file looked like when a pending token was chosen
 * (review #4/#5): absent, or present with its length and the SHA-256 of
 * its whole image, or unknown (unreadable: never "the same"). Kept in
 * memory only and wiped with the pairing; it names no secret by itself
 * but is derived from one.
 */
#define OC_CREDSTORE_SNAPSHOT_UNKNOWN 0U
#define OC_CREDSTORE_SNAPSHOT_ABSENT 1U
#define OC_CREDSTORE_SNAPSHOT_PRESENT 2U
typedef struct oc_credstore_snapshot {
    unsigned int state;
    unsigned int length;
    unsigned char digest[32];
} oc_credstore_snapshot;

void oc_credstore_snapshot_take(const char *path, oc_credstore_snapshot *snapshot);
/* 1 when path still looks exactly as when snapshot was taken. */
int oc_credstore_snapshot_same(const char *path, const oc_credstore_snapshot *expected);
void oc_credstore_snapshot_wipe(oc_credstore_snapshot *snapshot);

/*
 * Compare and install: oc_credstore_install only while path still looks as
 * expected says; otherwise (Neu koppeln removed it, another pairing
 * replaced it, it was damaged meanwhile) nothing is written and
 * OC_CREDSTORE_STATE_INVALID returned. The caller holds the locks every
 * writer of path takes, so nothing can change between the comparison and
 * the install.
 */
oc_credstore_result oc_credstore_install_if(
    const char *path,
    const oc_credential *credential,
    const oc_credstore_snapshot *expected);

/*
 * What a connection does with the result of oc_credstore_load_for (chat
 * and node share it, #4/#5): use the record; or log in with a pending
 * token from memory (bound to exactly this connection, or with no record
 * at all also the installer's unbound one) and install its record only
 * after the Gateway accepted it; or refuse (damaged, unreadable).
 */
typedef enum oc_credstore_pairing {
    OC_CREDSTORE_USE_RECORD = 0,
    OC_CREDSTORE_PEND_BOUND = 1,
    OC_CREDSTORE_PEND_ANY = 2,
    OC_CREDSTORE_REFUSE = 3
} oc_credstore_pairing;

oc_credstore_pairing oc_credstore_pairing_for(oc_credstore_result loaded);

#endif
