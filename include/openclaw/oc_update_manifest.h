#ifndef OPENCLAW_OC_UPDATE_MANIFEST_H
#define OPENCLAW_OC_UPDATE_MANIFEST_H

#include <stddef.h>

/*
 * The signed update manifest of the online update (0.9.38). Platform-free,
 * host-tested (tests/test_update_manifest.c); scripts/update-manifest.mjs
 * writes and signs it, the C code here is the only reader.
 *
 * The file is plain text, LF line endings only, at most
 * OC_UPDATE_MANIFEST_MAX bytes, every line in exactly this order, every
 * key exactly once, nothing else (no comments, no blank lines, no CR, no
 * trailing blanks):
 *
 *   AmiCrab-Update 1
 *   channel test                    (release or test)
 *   key 0123456789abcdef            (first 8 bytes of SHA-256(public key))
 *   version 0.9.38                  (three numbers 0..9999)
 *   build 2                         (0..65535)
 *   date 26.12.2026                 (shown only)
 *   tag v0.9.38                     (the GitHub release of the archive)
 *   archive AmiCrab-0.9.38-Workbench.lha
 *   archive-size 412345
 *   archive-sha256 <64 lowercase hex>
 *   drawer AmiCrab-0.9.38-Workbench (the archive's one top-level drawer)
 *   files 7
 *   file AmiCrab 301234 <sha256>    (path in the drawer, '/' separated)
 *   ...
 *   notes 3
 *   note <one line of release notes, may be empty>
 *   ...
 *   signature <128 lowercase hex>   (Ed25519, RFC 8032)
 *
 * The signature covers OC_UPDATE_SIGN_CONTEXT followed by every byte of
 * the file before the "signature " line, so every field (version, build,
 * archive name, size and digest, the file list and the notes) is bound;
 * nothing is read from an unsigned place. The key line and the channel
 * must be the ones of the key this program trusts; a release program
 * trusts only the release key and the channel "release", a test build
 * only its own disposable test key and "test" (oc_update_keys.h). There is
 * no unsigned or "unknown key" fallback: whatever fails, nothing is
 * offered.
 *
 * Names (archive, drawer, tag, file paths) are restricted to
 * A-Z a-z 0-9 . _ - (file paths: plus '/' between parts); no part may be
 * empty, "." or "..", and a name never contains ':' (an AmigaDOS volume)
 * or starts with '/' (the parent drawer). Notes are printable ISO-8859-1
 * (the Amiga's own charset), at most OC_UPDATE_NOTE_MAX bytes per line.
 */

#define OC_UPDATE_MANIFEST_MAX 8192U
#define OC_UPDATE_MANIFEST_FORMAT "AmiCrab-Update 1"
#define OC_UPDATE_SIGN_CONTEXT "AmiCrab-Update-Signature-1\n"
#define OC_UPDATE_CHANNEL_RELEASE "release"
#define OC_UPDATE_CHANNEL_TEST "test"
#define OC_UPDATE_KEY_BYTES 32U
#define OC_UPDATE_KEY_ID_HEX 17U        /* 16 hex digits + NUL */
#define OC_UPDATE_SIGNATURE_BYTES 64U
#define OC_UPDATE_VERSION_TEXT 16U      /* "9999.9999.9999" + NUL */
#define OC_UPDATE_LABEL_MAX 48U         /* tag, archive, drawer, date (+ NUL) */
#define OC_UPDATE_PATH_PART_MAX 48U     /* one manifest file path (+ NUL) */
#define OC_UPDATE_MANIFEST_FILES_MAX 12U
#define OC_UPDATE_NOTES_MAX 24U
#define OC_UPDATE_NOTE_MAX 96U          /* bytes per note line (+ NUL) */
/* Largest archive and largest single file accepted (an LhA of the package
 * is about 0.5 MB). */
#define OC_UPDATE_ARCHIVE_SIZE_MAX (4UL * 1024UL * 1024UL)
#define OC_UPDATE_FILE_SIZE_MAX (4UL * 1024UL * 1024UL)

typedef struct oc_update_version {
    unsigned int major;
    unsigned int minor;
    unsigned int patch;
    unsigned int build;
} oc_update_version;

typedef struct oc_update_manifest_file {
    char path[OC_UPDATE_PATH_PART_MAX];
    unsigned long size;
    char sha256[65];
} oc_update_manifest_file;

typedef struct oc_update_offer {
    char channel[8];
    char key_id[OC_UPDATE_KEY_ID_HEX];
    oc_update_version version;
    char version_text[OC_UPDATE_VERSION_TEXT];
    char date[OC_UPDATE_LABEL_MAX];
    char tag[OC_UPDATE_LABEL_MAX];
    char archive[OC_UPDATE_LABEL_MAX];
    unsigned long archive_size;
    char archive_sha256[65];
    char drawer[OC_UPDATE_LABEL_MAX];
    unsigned int file_count;
    oc_update_manifest_file files[OC_UPDATE_MANIFEST_FILES_MAX];
    unsigned int note_count;
    char notes[OC_UPDATE_NOTES_MAX][OC_UPDATE_NOTE_MAX];
} oc_update_offer;

/* The key a program trusts (oc_update_keys.h builds it). */
typedef struct oc_update_trust {
    int present;                               /* 0: this build has no key */
    const char *channel;                       /* "release" or "test" */
    unsigned char key[OC_UPDATE_KEY_BYTES];
} oc_update_trust;

typedef enum oc_update_manifest_result {
    OC_UPDATE_MANIFEST_OK = 0,
    OC_UPDATE_MANIFEST_INVALID_ARGUMENT = 1,
    OC_UPDATE_MANIFEST_TOO_LARGE = 2,
    OC_UPDATE_MANIFEST_MALFORMED = 3,      /* syntax, order, value */
    OC_UPDATE_MANIFEST_NO_KEY = 4,         /* this build trusts no key */
    OC_UPDATE_MANIFEST_WRONG_KEY = 5,      /* key line is not the trusted key */
    OC_UPDATE_MANIFEST_WRONG_CHANNEL = 6,  /* e.g. a test manifest for a release build */
    OC_UPDATE_MANIFEST_BAD_SIGNATURE = 7
} oc_update_manifest_result;

/* "a.b.c" with numbers 0..9999, no sign, no leading zeros except "0". */
int oc_update_version_parse(const char *text, oc_update_version *version);
/* <0, 0, >0 like strcmp; the build counts after the three numbers. */
int oc_update_version_compare(const oc_update_version *a, const oc_update_version *b);
/* "0.9.38" or, with a build, "0.9.38+2"; 0 when it does not fit. */
int oc_update_version_format(const oc_update_version *version, int with_build, char *out, size_t capacity);
/* "0.9.38+2" (or "0.9.38" = build 0): the IGNORE= value. */
int oc_update_version_parse_full(const char *text, oc_update_version *version);

/* The key id of a public key: 16 lowercase hex digits. */
void oc_update_key_id(const unsigned char key[OC_UPDATE_KEY_BYTES], char out[OC_UPDATE_KEY_ID_HEX]);

/* A safe relative name (see above); allow_slash for manifest file paths. */
int oc_update_name_safe(const char *name, int allow_slash);

/*
 * Parses and verifies text[0..length): syntax first, then the key id and
 * channel against trust, then the signature. *offer is filled only on OK
 * (otherwise it is cleared). detail receives a short English reason.
 */
oc_update_manifest_result oc_update_manifest_verify(
    const char *text,
    size_t length,
    const oc_update_trust *trust,
    oc_update_offer *offer,
    char *detail,
    size_t detail_capacity);

#endif
