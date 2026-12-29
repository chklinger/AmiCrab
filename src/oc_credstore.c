#include <errno.h>
#include <stdio.h>
#include <string.h>

/* AmigaOS: rename() never replaces an existing target and errno says
   nothing reliable about fopen(). The host tests may build this file with
   the same semantics (OC_CREDSTORE_AMIGA_SEMANTICS, a rename shim). */
#if defined(__VBCC__) || defined(AMIGA) || defined(OC_CREDSTORE_AMIGA_SEMANTICS)
#define OC_CREDSTORE_POSIX 0
#if defined(OC_CREDSTORE_AMIGA_SEMANTICS)
/* The host shim answers what Lock()/IoErr() would (tests only). */
int oc_credstore_amiga_missing(const char *path);
#else
#include <dos/dos.h>
#include <proto/dos.h>
#endif
#else
#define OC_CREDSTORE_POSIX 1
#include <unistd.h>
#endif

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_sha256.h"

#define OC_CREDSTORE_MAGIC_0 'O'
#define OC_CREDSTORE_MAGIC_1 'C'
#define OC_CREDSTORE_MAGIC_2 'C'
#define OC_CREDSTORE_MAGIC_3 'R'
#define OC_CREDSTORE_VERSION_1 0x01U
#define OC_CREDSTORE_VERSION_2 0x02U

#define OC_CREDSTORE_VERSION_OFFSET 4U
#define OC_CREDSTORE_KIND_OFFSET 5U
#define OC_CREDSTORE_GATEWAY_LENGTH_OFFSET 6U
#define OC_CREDSTORE_TOKEN_LENGTH_OFFSET 7U
/* Version 1 (read only). */
#define OC_CREDSTORE_GATEWAY_OFFSET 8U
#define OC_CREDSTORE_TOKEN_OFFSET 136U
#define OC_CREDSTORE_CHECKSUM_OFFSET 328U
/* Version 2 (oc_credstore.h). */
#define OC_CREDSTORE_V2_TRANSPORT_LENGTH_OFFSET 8U
#define OC_CREDSTORE_V2_GATEWAY_OFFSET 12U
#define OC_CREDSTORE_V2_TOKEN_OFFSET 140U
#define OC_CREDSTORE_V2_TRANSPORT_OFFSET 332U
#define OC_CREDSTORE_V2_CHECKSUM_OFFSET 400U

/* Tokens pass through stack buffers only; wipe through a volatile pointer so
   the stores are not optimized away. */
static void oc_credstore_wipe_bytes(unsigned char *data, size_t length)
{
    volatile unsigned char *bytes = data;
    size_t i;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

static int oc_credstore_path_ok(const char *path)
{
    size_t length;
    if (path == NULL || path[0] == '\0') return 0;
    length = strlen(path);
    /* Room for path + ".tmp" + terminator inside one fixed buffer. */
    if (length + sizeof(OC_CREDSTORE_TEMP_SUFFIX) > OC_CREDSTORE_PATH_CAPACITY) return 0;
    return 1;
}

static int oc_credstore_kind_ok(unsigned char token_kind)
{
    return token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP ||
        token_kind == OC_CREDSTORE_TOKEN_DEVICE;
}

static int oc_credstore_string_ok(const char *text, size_t max_length)
{
    size_t length;
    if (text == NULL || text[0] == '\0') return 0;
    length = strlen(text);
    return length <= max_length;
}

int oc_credstore_transport_valid(const char *transport)
{
    size_t i;
    if (transport == NULL) return 0;
    if (strcmp(transport, "ws") == 0) return 1;
    if (strncmp(transport, "wss:", 4U) != 0 || strlen(transport) != OC_CREDSTORE_TRANSPORT_MAX)
        return 0;
    for (i = 4U; i < OC_CREDSTORE_TRANSPORT_MAX; i++)
        if (!((transport[i] >= '0' && transport[i] <= '9') ||
                (transport[i] >= 'A' && transport[i] <= 'F')))
            return 0;
    return 1;
}

oc_credstore_result oc_credential_set_transport(oc_credential *credential,
    const char *transport)
{
    if (credential == NULL || !oc_credstore_transport_valid(transport))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    memset(credential->transport, 0, sizeof(credential->transport));
    strcpy(credential->transport, transport);
    return OC_CREDSTORE_OK;
}

oc_credstore_result oc_credential_set(
    oc_credential *credential,
    const char *gateway_id,
    const char *token,
    unsigned char token_kind)
{
    if (credential == NULL ||
        !oc_credstore_string_ok(gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_string_ok(token, (size_t)OC_CREDSTORE_TOKEN_MAX) ||
        !oc_credstore_kind_ok(token_kind)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    memset(credential, 0, sizeof(*credential));
    strcpy(credential->gateway_id, gateway_id);
    strcpy(credential->token, token);
    credential->token_kind = token_kind;
    return OC_CREDSTORE_OK;
}

void oc_credential_wipe(oc_credential *credential)
{
    if (credential == NULL) return;
    oc_credstore_wipe_bytes((unsigned char *)credential, sizeof(*credential));
}

/* Only bound records are written: every credential carries its transport. */
static int oc_credential_ok(const oc_credential *credential)
{
    return credential != NULL &&
        oc_credstore_string_ok(credential->gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) &&
        oc_credstore_string_ok(credential->token, (size_t)OC_CREDSTORE_TOKEN_MAX) &&
        oc_credstore_kind_ok(credential->token_kind) &&
        oc_credstore_transport_valid(credential->transport);
}

static void oc_credstore_build_record(
    unsigned char record[OC_CREDSTORE_FILE_BYTES],
    const oc_credential *credential)
{
    size_t gateway_length = strlen(credential->gateway_id);
    size_t token_length = strlen(credential->token);
    size_t transport_length = strlen(credential->transport);
    memset(record, 0, (size_t)OC_CREDSTORE_FILE_BYTES);
    record[0] = OC_CREDSTORE_MAGIC_0;
    record[1] = OC_CREDSTORE_MAGIC_1;
    record[2] = OC_CREDSTORE_MAGIC_2;
    record[3] = OC_CREDSTORE_MAGIC_3;
    record[OC_CREDSTORE_VERSION_OFFSET] = OC_CREDSTORE_VERSION_2;
    record[OC_CREDSTORE_KIND_OFFSET] = credential->token_kind;
    record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET] = (unsigned char)gateway_length;
    record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET] = (unsigned char)token_length;
    record[OC_CREDSTORE_V2_TRANSPORT_LENGTH_OFFSET] = (unsigned char)transport_length;
    memcpy(record + OC_CREDSTORE_V2_GATEWAY_OFFSET, credential->gateway_id, gateway_length);
    memcpy(record + OC_CREDSTORE_V2_TOKEN_OFFSET, credential->token, token_length);
    memcpy(record + OC_CREDSTORE_V2_TRANSPORT_OFFSET, credential->transport, transport_length);
    oc_sha256_digest(record, (size_t)OC_CREDSTORE_V2_CHECKSUM_OFFSET,
        record + OC_CREDSTORE_V2_CHECKSUM_OFFSET);
}

/* length bytes at field: the first used ones non-NUL, the rest zero. */
static int oc_credstore_field_ok(const unsigned char *field, unsigned int used,
    unsigned int size)
{
    unsigned int i;
    for (i = 0U; i < size; i++)
        if (i < used ? field[i] == 0U : field[i] != 0U) return 0;
    return 1;
}

/* Canonical form: declared lengths in range, no interior NULs, and strictly
   zero padding behind every field, so one logical credential has exactly one
   file image. size selects the version (360: 1, 432: 2). 1 when valid. */
static int oc_credstore_record_ok(const unsigned char *record, size_t size)
{
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int difference;
    unsigned int gateway_length;
    unsigned int token_length;
    unsigned int transport_length;
    unsigned int checksum_offset;
    unsigned int i;
    int v2;
    if (record[0] != OC_CREDSTORE_MAGIC_0 ||
        record[1] != OC_CREDSTORE_MAGIC_1 ||
        record[2] != OC_CREDSTORE_MAGIC_2 ||
        record[3] != OC_CREDSTORE_MAGIC_3 ||
        !oc_credstore_kind_ok(record[OC_CREDSTORE_KIND_OFFSET])) {
        return 0;
    }
    if (size == (size_t)OC_CREDSTORE_FILE_BYTES &&
        record[OC_CREDSTORE_VERSION_OFFSET] == OC_CREDSTORE_VERSION_2) v2 = 1;
    else if (size == (size_t)OC_CREDSTORE_FILE_BYTES_V1 &&
             record[OC_CREDSTORE_VERSION_OFFSET] == OC_CREDSTORE_VERSION_1) v2 = 0;
    else return 0;
    gateway_length = record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET];
    token_length = record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET];
    if (gateway_length == 0U || gateway_length > OC_CREDSTORE_GATEWAY_ID_MAX) return 0;
    if (token_length == 0U || token_length > OC_CREDSTORE_TOKEN_MAX) return 0;
    if (v2) {
        transport_length = record[OC_CREDSTORE_V2_TRANSPORT_LENGTH_OFFSET];
        if (transport_length == 0U || transport_length > OC_CREDSTORE_TRANSPORT_MAX ||
            record[9] != 0U || record[10] != 0U || record[11] != 0U ||
            !oc_credstore_field_ok(record + OC_CREDSTORE_V2_GATEWAY_OFFSET, gateway_length,
                OC_CREDSTORE_GATEWAY_ID_MAX) ||
            !oc_credstore_field_ok(record + OC_CREDSTORE_V2_TOKEN_OFFSET, token_length,
                OC_CREDSTORE_TOKEN_MAX) ||
            !oc_credstore_field_ok(record + OC_CREDSTORE_V2_TRANSPORT_OFFSET, transport_length,
                OC_CREDSTORE_TRANSPORT_MAX))
            return 0;
        checksum_offset = OC_CREDSTORE_V2_CHECKSUM_OFFSET;
    } else {
        if (!oc_credstore_field_ok(record + OC_CREDSTORE_GATEWAY_OFFSET, gateway_length,
                OC_CREDSTORE_GATEWAY_ID_MAX) ||
            !oc_credstore_field_ok(record + OC_CREDSTORE_TOKEN_OFFSET, token_length,
                OC_CREDSTORE_TOKEN_MAX))
            return 0;
        checksum_offset = OC_CREDSTORE_CHECKSUM_OFFSET;
    }
    oc_sha256_digest(record, (size_t)checksum_offset, digest);
    difference = 0U;
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        difference |= (unsigned int)(digest[i] ^ record[checksum_offset + i]);
    }
    return difference == 0U;
}

static oc_credstore_result oc_credstore_read(const char *path, oc_credential *credential);

/* --- #117: the adoption of a version-1 record -------------------------------
 *
 * "<path>.adp", fixed 476 bytes (oc_credstore.h): magic "OCCA", version 2,
 * gateway id length, transport count (0..4), state (1 active, exactly one;
 * 2 pending, 1..4; 3 none, 0),
 * four transport lengths, gateway id (128), four transports (68 each), the
 * SHA-256 of the exact version-1 record image it belongs to (32), SHA-256
 * over bytes 0..443 (32). "<path>.adc", fixed 300 bytes: the local
 * confirmation of one transport of a pending adoption: magic "OCCK",
 * version 1, gateway id length, transport length, one zero byte, gateway
 * id (128), transport (68), record digest (32), SHA-256 of the whole .adp
 * image (32), SHA-256 over bytes 0..267 (32). Neither ever applies to a
 * version-2 record, another record image or another gateway id, and an
 * existing one is never replaced. */
#define OC_CREDSTORE_ADOPT_SUFFIX ".adp"
#define OC_CREDSTORE_ADOPT_TEMP_SUFFIX ".adt"
#define OC_CREDSTORE_CONFIRM_SUFFIX ".adc"
#define OC_CREDSTORE_CONFIRM_TEMP_SUFFIX ".act"
#define OC_CREDSTORE_ADOPT_BYTES 476U
#define OC_CREDSTORE_ADOPT_VERSION 0x02U
#define OC_CREDSTORE_ADOPT_STATE_ACTIVE 0x01U
#define OC_CREDSTORE_ADOPT_STATE_PENDING 0x02U
/* Decided: nothing the stored configuration named fits; never used. */
#define OC_CREDSTORE_ADOPT_STATE_NONE 0x03U
#define OC_CREDSTORE_ADOPT_LENGTHS_OFFSET 8U
#define OC_CREDSTORE_ADOPT_GATEWAY_OFFSET 12U
#define OC_CREDSTORE_ADOPT_TRANSPORT_OFFSET 140U
#define OC_CREDSTORE_ADOPT_RECORD_OFFSET 412U
#define OC_CREDSTORE_ADOPT_CHECKSUM_OFFSET 444U
#define OC_CREDSTORE_CONFIRM_BYTES 300U
#define OC_CREDSTORE_CONFIRM_GATEWAY_OFFSET 8U
#define OC_CREDSTORE_CONFIRM_TRANSPORT_OFFSET 136U
#define OC_CREDSTORE_CONFIRM_RECORD_OFFSET 204U
#define OC_CREDSTORE_CONFIRM_ADOPT_OFFSET 236U
#define OC_CREDSTORE_CONFIRM_CHECKSUM_OFFSET 268U

static int oc_credstore_target_exists(const char *path);
static int oc_credstore_move_noreplace(const char *from, const char *to);
static FILE *oc_credstore_open_read(const char *path, int *missing);
static int oc_credstore_field_ok(const unsigned char *field, unsigned int used,
    unsigned int size);

/* "<path><suffix>"; 0 (out "") when it does not fit. */
static int oc_credstore_sibling(char out[OC_CREDSTORE_PATH_CAPACITY], const char *path,
    const char *suffix)
{
    out[0] = '\0';
    if (strlen(path) + strlen(suffix) >= OC_CREDSTORE_PATH_CAPACITY) return 0;
    strcpy(out, path);
    strcat(out, suffix);
    return 1;
}

/* What a read of an adoption found. */
typedef struct oc_credstore_adoption {
    unsigned int count;
    unsigned int state;
    char transport[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY];
    unsigned char image_digest[OC_SHA256_DIGEST_BYTES];
} oc_credstore_adoption;

#define OC_CREDSTORE_ADOPTION_NONE 0     /* no such file */
#define OC_CREDSTORE_ADOPTION_VALID 1    /* for exactly this record and gateway */
#define OC_CREDSTORE_ADOPTION_OTHER 2    /* there, but damaged, unreadable or not for it */

static int oc_credstore_digest_same(const unsigned char *a, const unsigned char *b)
{
    unsigned int difference;
    unsigned int i;
    difference = 0U;
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) difference |= (unsigned int)(a[i] ^ b[i]);
    return difference == 0U;
}

/* Reads a fixed-size sibling: 1 exactly size bytes, 0 missing, -1 there but
 * not readable as such (also a wrong size). */
static int oc_credstore_read_sibling(const char *path, const char *suffix, unsigned char *image,
    size_t size)
{
    char sibling_path[OC_CREDSTORE_PATH_CAPACITY];
    FILE *file;
    size_t bytes_read;
    int failed;
    int missing;
    if (!oc_credstore_sibling(sibling_path, path, suffix)) return -1;
    file = oc_credstore_open_read(sibling_path, &missing);
    if (file == NULL) return missing ? 0 : -1;
    bytes_read = fread(image, 1U, size + 1U, file);
    failed = ferror(file);
    fclose(file);
    return !failed && bytes_read == size ? 1 : -1;
}

static int oc_credstore_transport_listed(const oc_credstore_adoption *adoption,
    const char *transport)
{
    unsigned int i;
    for (i = 0U; i < adoption->count; i++)
        if (strcmp(adoption->transport[i], transport) == 0) return 1;
    return 0;
}

static int oc_credstore_adopt_read(const char *path, const char *gateway_id,
    const unsigned char record_digest[OC_SHA256_DIGEST_BYTES], oc_credstore_adoption *adoption)
{
    unsigned char image[OC_CREDSTORE_ADOPT_BYTES + 1U];
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int gateway_length;
    unsigned int count;
    unsigned int length;
    unsigned int i;
    unsigned int j;
    int read;
    memset(adoption, 0, sizeof(*adoption));
    read = oc_credstore_read_sibling(path, OC_CREDSTORE_ADOPT_SUFFIX, image,
        (size_t)OC_CREDSTORE_ADOPT_BYTES);
    if (read == 0) return OC_CREDSTORE_ADOPTION_NONE;
    if (read < 0) return OC_CREDSTORE_ADOPTION_OTHER;
    gateway_length = image[5];
    count = image[6];
    if (image[0] != 'O' || image[1] != 'C' || image[2] != 'C' || image[3] != 'A' ||
        image[4] != OC_CREDSTORE_ADOPT_VERSION ||
        gateway_length == 0U || gateway_length > OC_CREDSTORE_GATEWAY_ID_MAX ||
        count > OC_CREDSTORE_ADOPT_MAX ||
        (image[7] == OC_CREDSTORE_ADOPT_STATE_ACTIVE ? count != 1U
            : image[7] == OC_CREDSTORE_ADOPT_STATE_PENDING ? count == 0U
            : image[7] == OC_CREDSTORE_ADOPT_STATE_NONE ? count != 0U : 1) ||
        !oc_credstore_field_ok(image + OC_CREDSTORE_ADOPT_GATEWAY_OFFSET, gateway_length,
            OC_CREDSTORE_GATEWAY_ID_MAX))
        return OC_CREDSTORE_ADOPTION_OTHER;
    oc_sha256_digest(image, (size_t)OC_CREDSTORE_ADOPT_CHECKSUM_OFFSET, digest);
    if (!oc_credstore_digest_same(digest, image + OC_CREDSTORE_ADOPT_CHECKSUM_OFFSET) ||
        !oc_credstore_digest_same(record_digest, image + OC_CREDSTORE_ADOPT_RECORD_OFFSET) ||
        strlen(gateway_id) != gateway_length ||
        memcmp(image + OC_CREDSTORE_ADOPT_GATEWAY_OFFSET, gateway_id, gateway_length) != 0)
        return OC_CREDSTORE_ADOPTION_OTHER;
    for (i = 0U; i < OC_CREDSTORE_ADOPT_MAX; i++) {
        const unsigned char *field;
        length = image[OC_CREDSTORE_ADOPT_LENGTHS_OFFSET + i];
        field = image + OC_CREDSTORE_ADOPT_TRANSPORT_OFFSET + i * OC_CREDSTORE_TRANSPORT_MAX;
        if (i < count ? (length == 0U || length > OC_CREDSTORE_TRANSPORT_MAX) : length != 0U)
            return OC_CREDSTORE_ADOPTION_OTHER;
        if (!oc_credstore_field_ok(field, length, OC_CREDSTORE_TRANSPORT_MAX))
            return OC_CREDSTORE_ADOPTION_OTHER;
        if (i < count) {
            memcpy(adoption->transport[i], field, length);
            adoption->transport[i][length] = '\0';
            if (!oc_credstore_transport_valid(adoption->transport[i]))
                return OC_CREDSTORE_ADOPTION_OTHER;
            for (j = 0U; j < i; j++)
                if (strcmp(adoption->transport[j], adoption->transport[i]) == 0)
                    return OC_CREDSTORE_ADOPTION_OTHER;
        }
    }
    adoption->count = count;
    adoption->state = image[7];
    oc_sha256_digest(image, (size_t)OC_CREDSTORE_ADOPT_BYTES, adoption->image_digest);
    return OC_CREDSTORE_ADOPTION_VALID;
}

/* The confirmed transport of a valid pending adoption: 1 and transport
 * when "<path>.adc" is valid for exactly this record, gateway id and .adp
 * image and names one of its transports; 0 missing; -1 anything else. */
static int oc_credstore_confirm_read(const char *path, const char *gateway_id,
    const unsigned char record_digest[OC_SHA256_DIGEST_BYTES],
    const oc_credstore_adoption *adoption, char transport[OC_CREDSTORE_TRANSPORT_CAPACITY])
{
    unsigned char image[OC_CREDSTORE_CONFIRM_BYTES + 1U];
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int gateway_length;
    unsigned int transport_length;
    int read;
    transport[0] = '\0';
    read = oc_credstore_read_sibling(path, OC_CREDSTORE_CONFIRM_SUFFIX, image,
        (size_t)OC_CREDSTORE_CONFIRM_BYTES);
    if (read <= 0) return read;
    gateway_length = image[5];
    transport_length = image[6];
    if (image[0] != 'O' || image[1] != 'C' || image[2] != 'C' || image[3] != 'K' ||
        image[4] != 0x01U || image[7] != 0U ||
        gateway_length == 0U || gateway_length > OC_CREDSTORE_GATEWAY_ID_MAX ||
        transport_length == 0U || transport_length > OC_CREDSTORE_TRANSPORT_MAX ||
        !oc_credstore_field_ok(image + OC_CREDSTORE_CONFIRM_GATEWAY_OFFSET, gateway_length,
            OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_field_ok(image + OC_CREDSTORE_CONFIRM_TRANSPORT_OFFSET, transport_length,
            OC_CREDSTORE_TRANSPORT_MAX))
        return -1;
    oc_sha256_digest(image, (size_t)OC_CREDSTORE_CONFIRM_CHECKSUM_OFFSET, digest);
    if (!oc_credstore_digest_same(digest, image + OC_CREDSTORE_CONFIRM_CHECKSUM_OFFSET) ||
        !oc_credstore_digest_same(record_digest, image + OC_CREDSTORE_CONFIRM_RECORD_OFFSET) ||
        !oc_credstore_digest_same(adoption->image_digest,
            image + OC_CREDSTORE_CONFIRM_ADOPT_OFFSET) ||
        strlen(gateway_id) != gateway_length ||
        memcmp(image + OC_CREDSTORE_CONFIRM_GATEWAY_OFFSET, gateway_id, gateway_length) != 0)
        return -1;
    memcpy(transport, image + OC_CREDSTORE_CONFIRM_TRANSPORT_OFFSET, transport_length);
    transport[transport_length] = '\0';
    if (!oc_credstore_transport_valid(transport) ||
        !oc_credstore_transport_listed(adoption, transport)) {
        transport[0] = '\0';
        return -1;
    }
    return 1;
}

/* The transport a version-1 record is used over: its active adoption, or
 * the confirmed one of a pending adoption; otherwise "" (not used). */
static void oc_credstore_adopt_resolve(const char *path, const char *gateway_id,
    const unsigned char record_digest[OC_SHA256_DIGEST_BYTES],
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY])
{
    oc_credstore_adoption adoption;
    transport[0] = '\0';
    if (oc_credstore_adopt_read(path, gateway_id, record_digest, &adoption) ==
        OC_CREDSTORE_ADOPTION_VALID) {
        if (adoption.state == OC_CREDSTORE_ADOPT_STATE_ACTIVE)
            strcpy(transport, adoption.transport[0]);
        else if (oc_credstore_confirm_read(path, gateway_id, record_digest, &adoption,
                     transport) != 1)
            transport[0] = '\0';
    }
    memset(&adoption, 0, sizeof(adoption));
}

/* The adoption belongs to one record image only: once a version-2 record
 * replaced it (or it was forgotten), it goes with its confirmation and
 * temps (best effort; a stale one never applies). */
static void oc_credstore_adopt_drop(const char *path)
{
    static const char *const suffixes[4] = {
        OC_CREDSTORE_CONFIRM_SUFFIX, OC_CREDSTORE_ADOPT_SUFFIX,
        OC_CREDSTORE_CONFIRM_TEMP_SUFFIX, OC_CREDSTORE_ADOPT_TEMP_SUFFIX
    };
    char sibling_path[OC_CREDSTORE_PATH_CAPACITY];
    unsigned int i;
    for (i = 0U; i < 4U; i++)
        if (oc_credstore_sibling(sibling_path, path, suffixes[i])) (void)remove(sibling_path);
}

oc_credstore_result oc_credstore_load(
    const char *path,
    const char *expected_gateway_id,
    oc_credential *credential)
{
    oc_credstore_result result;
    if (credential == NULL || !oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    result = oc_credstore_read(path, credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (strcmp(credential->gateway_id, expected_gateway_id) != 0) {
        oc_credential_wipe(credential);
        return OC_CREDSTORE_GATEWAY_MISMATCH;
    }
    return OC_CREDSTORE_OK;
}

int oc_credstore_bound_to(const char *path, const char *transport)
{
    oc_credential credential;
    int bound;
    if (!oc_credstore_path_ok(path) || !oc_credstore_transport_valid(transport)) return 0;
    bound = oc_credstore_read(path, &credential) == OC_CREDSTORE_OK &&
        strcmp(credential.transport, transport) == 0;
    oc_credential_wipe(&credential);
    return bound;
}

#if !OC_CREDSTORE_POSIX && !defined(OC_CREDSTORE_AMIGA_SEMANTICS)
/* 1 only when AmigaDOS proves the object absent. An exclusive lock
   (ERROR_OBJECT_IN_USE), a device or read error, anything else: 0, so the
   caller fails closed. DOSBase is the C library's (vbcc startup). IoErr()
   is read right after the failed Lock(). */
static int oc_credstore_amiga_missing(const char *path)
{
    BPTR lock;
    LONG error;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock != (BPTR)0) {
        UnLock(lock);
        return 0;
    }
    error = IoErr();
    return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND;
}
#endif

/* fopen(path, "rb"); *missing is set only when it failed because nothing
   is there: on POSIX ENOENT, on AmigaOS a Lock() that fails with
   ERROR_OBJECT_NOT_FOUND/ERROR_DIR_NOT_FOUND. An unreadable, locked or
   otherwise unopenable object is not missing (fail closed). */
static FILE *oc_credstore_open_read(const char *path, int *missing)
{
    FILE *file;
    errno = 0;
    file = fopen(path, "rb");
#if OC_CREDSTORE_POSIX
    *missing = file == NULL && errno == ENOENT;
#else
    *missing = file == NULL && oc_credstore_amiga_missing(path);
#endif
    return file;
}

static oc_credstore_result oc_credstore_read_image(const char *path, oc_credential *credential,
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES]);

/* The record as stored. A version-1 record carries its transport only
 * through its adoption (#117), otherwise "". */
static oc_credstore_result oc_credstore_read_file(const char *path, oc_credential *credential)
{
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES];
    oc_credstore_result result;
    result = oc_credstore_read_image(path, credential, record_digest);
    if (result == OC_CREDSTORE_OK && credential->transport[0] == '\0')
        oc_credstore_adopt_resolve(path, credential->gateway_id, record_digest,
            credential->transport);
    oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
    return result;
}

/* The stored record and the SHA-256 of its whole image; never consults an
 * adoption. */
static oc_credstore_result oc_credstore_read_image(const char *path, oc_credential *credential,
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES])
{
    /* One extra byte detects trailing data behind a valid record. */
    unsigned char record[OC_CREDSTORE_FILE_BYTES + 1U];
    FILE *file;
    size_t bytes_read;
    int read_failed;
    int missing;
    unsigned int gateway_length;
    unsigned int token_length;
    unsigned int transport_length;
    int v2;
    memset(credential, 0, sizeof(*credential));
    file = oc_credstore_open_read(path, &missing);
    if (file == NULL) return missing ? OC_CREDSTORE_NOT_FOUND : OC_CREDSTORE_IO_ERROR;
    bytes_read = fread(record, 1U, sizeof(record), file);
    read_failed = ferror(file);
    fclose(file);
    if (read_failed) {
        oc_credstore_wipe_bytes(record, sizeof(record));
        return OC_CREDSTORE_IO_ERROR;
    }
    if (!oc_credstore_record_ok(record, bytes_read)) {
        oc_credstore_wipe_bytes(record, sizeof(record));
        return OC_CREDSTORE_CORRUPT;
    }
    v2 = bytes_read == (size_t)OC_CREDSTORE_FILE_BYTES;
    oc_sha256_digest(record, bytes_read, record_digest);
    gateway_length = record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET];
    token_length = record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET];
    memset(credential, 0, sizeof(*credential));
    memcpy(credential->gateway_id,
        record + (v2 ? OC_CREDSTORE_V2_GATEWAY_OFFSET : OC_CREDSTORE_GATEWAY_OFFSET),
        gateway_length);
    memcpy(credential->token,
        record + (v2 ? OC_CREDSTORE_V2_TOKEN_OFFSET : OC_CREDSTORE_TOKEN_OFFSET), token_length);
    if (v2) {
        transport_length = record[OC_CREDSTORE_V2_TRANSPORT_LENGTH_OFFSET];
        memcpy(credential->transport, record + OC_CREDSTORE_V2_TRANSPORT_OFFSET,
            transport_length);
    }
    credential->token_kind = record[OC_CREDSTORE_KIND_OFFSET];
    oc_credstore_wipe_bytes(record, sizeof(record));
    /* A version-2 record names a valid transport, or it is not one. */
    if (v2 && !oc_credstore_transport_valid(credential->transport)) {
        oc_credential_wipe(credential);
        return OC_CREDSTORE_CORRUPT;
    }
    return OC_CREDSTORE_OK;
}

static int oc_credstore_target_exists(const char *path);

/* "<path>.bak"; path_ok already left room for the four-byte suffix. */
static void oc_credstore_backup_path(char backup_path[OC_CREDSTORE_PATH_CAPACITY],
    const char *path)
{
    strcpy(backup_path, path);
    strcat(backup_path, OC_CREDSTORE_BACKUP_SUFFIX);
}

/* Moves from to to, never replacing an existing to, also not one that
   appears meanwhile. AmigaOS rename() refuses existing targets; POSIX
   rename() would replace, so there a hard link is made (fails with EEXIST
   atomically) and from removed. 0 on success. */
static int oc_credstore_move_noreplace(const char *from, const char *to)
{
#if OC_CREDSTORE_POSIX
    if (link(from, to) != 0) return -1;
    /* A ".bak" that stays beside the restored record is older than it and
       dropped by the next commit or forget. */
    (void)remove(from);
    return 0;
#else
    return rename(from, to);
#endif
}

typedef enum oc_credstore_recovery {
    OC_CREDSTORE_RECOVERY_NONE = 0,     /* no usable ".bak": truly missing */
    OC_CREDSTORE_RECOVERY_RESTORED = 1,
    OC_CREDSTORE_RECOVERY_BLOCKED = 2   /* a record exists but is unavailable */
} oc_credstore_recovery;

/* #49: the AmigaOS commit in oc_credstore_replace moves the old record to
   ".bak" before the new one takes its name. Interrupted there, the record
   is missing and ".bak" holds the last committed generation: it is put
   back. Only a valid ".bak" is restored, never over an existing (also an
   unreadable or concurrently created) record. A damaged ".bak" is never
   used (NONE); the uncommitted ".tmp" is never promoted. A valid ".bak"
   that cannot be put back, or one that cannot be read, is BLOCKED. */
static oc_credstore_recovery oc_credstore_recover(const char *path)
{
    char backup_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credential backup;
    oc_credstore_result result;
    unsigned char backup_digest[OC_SHA256_DIGEST_BYTES];
    oc_credstore_backup_path(backup_path, path);
    /* Only its validity counts: no adoption is looked up for it (#117). */
    result = oc_credstore_read_image(backup_path, &backup, backup_digest);
    oc_credential_wipe(&backup);
    oc_credstore_wipe_bytes(backup_digest, sizeof(backup_digest));
    if (result == OC_CREDSTORE_NOT_FOUND || result == OC_CREDSTORE_CORRUPT)
        return OC_CREDSTORE_RECOVERY_NONE;
    if (result != OC_CREDSTORE_OK) return OC_CREDSTORE_RECOVERY_BLOCKED;
    if (oc_credstore_target_exists(path) ||
        oc_credstore_move_noreplace(backup_path, path) != 0)
        return OC_CREDSTORE_RECOVERY_BLOCKED;
    return OC_CREDSTORE_RECOVERY_RESTORED;
}

/* The record at path, restored from ".bak" first when it is missing.
   NOT_FOUND only when there is truly nothing to use; a record that exists
   but cannot be read or restored is IO_ERROR (never paired over). */
static oc_credstore_result oc_credstore_read(const char *path, oc_credential *credential)
{
    oc_credstore_result result;
    oc_credstore_recovery recovery;
    result = oc_credstore_read_file(path, credential);
    if (result != OC_CREDSTORE_NOT_FOUND) return result;
    recovery = oc_credstore_recover(path);
    if (recovery == OC_CREDSTORE_RECOVERY_RESTORED)
        return oc_credstore_read_file(path, credential);
    return recovery == OC_CREDSTORE_RECOVERY_BLOCKED ? OC_CREDSTORE_IO_ERROR
                                                     : OC_CREDSTORE_NOT_FOUND;
}

/* Removes path; 1 when nothing remains there (it was absent or is gone). */
static int oc_credstore_remove_checked(const char *path)
{
    if (remove(path) == 0) return 1;
    return !oc_credstore_target_exists(path);
}

/* #49: called only while path holds a validated record, so any ".bak" is
   an older generation (a removal that failed, or an interruption after the
   commit). Left in place it would block every AmigaOS commit and could be
   restored over a newer state later. 1 when no ".bak" remains. */
static int oc_credstore_drop_backup(const char *path)
{
    char backup_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credstore_backup_path(backup_path, path);
    if (!oc_credstore_target_exists(backup_path)) return 1;
    return oc_credstore_remove_checked(backup_path);
}

oc_credstore_result oc_credstore_forget(const char *path)
{
    char other_path[OC_CREDSTORE_PATH_CAPACITY];
    if (!oc_credstore_path_ok(path) ||
        strlen(path) + strlen(OC_CREDSTORE_OLD_SUFFIX) >= sizeof(other_path))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    /* The backup first: once the record is gone, a ".bak" left behind
       would be restored by the next read. Not removable: nothing else is
       touched, the pairing stays as it was. */
    oc_credstore_backup_path(other_path, path);
    if (!oc_credstore_remove_checked(other_path)) return OC_CREDSTORE_IO_ERROR;
    if (!oc_credstore_remove_checked(path)) return OC_CREDSTORE_IO_ERROR;
    /* Never read again, but they hold tokens: best effort. */
    strcpy(other_path, path);
    strcat(other_path, OC_CREDSTORE_TEMP_SUFFIX);
    (void)remove(other_path);
    strcpy(other_path, path);
    strcat(other_path, OC_CREDSTORE_OLD_SUFFIX);
    (void)remove(other_path);
    /* #117: the adoption and confirmation of the forgotten record. */
    oc_credstore_adopt_drop(path);
    return OC_CREDSTORE_OK;
}

oc_credstore_result oc_credstore_load_for(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
    oc_credential *credential)
{
    oc_credstore_result result;
    if (credential == NULL || !oc_credstore_transport_valid(transport))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    result = oc_credstore_load(path, expected_gateway_id, credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (credential->transport[0] == '\0') {
        oc_credential_wipe(credential);
        return OC_CREDSTORE_TRANSPORT_UNKNOWN;
    }
    if (strcmp(credential->transport, transport) != 0) {
        oc_credential_wipe(credential);
        return OC_CREDSTORE_TRANSPORT_MISMATCH;
    }
    return OC_CREDSTORE_OK;
}

/* An openable path counts as existing, including directories on hosts whose
   fopen accepts them; validity is deliberately not required so a damaged
   credential is never replaced silently. */
static int oc_credstore_target_exists(const char *path)
{
    int missing;
    FILE *file = oc_credstore_open_read(path, &missing);
    /* POSIX: an entry that exists but cannot be opened still exists. */
    if (file == NULL) return !missing;
    fclose(file);
    return 1;
}

/* Writes the record to "<path>.tmp", fully flushed and closed. */
static oc_credstore_result oc_credstore_write_temp(
    const char *temp_path,
    const oc_credential *credential)
{
    unsigned char record[OC_CREDSTORE_FILE_BYTES];
    FILE *file;
    size_t bytes_written;
    oc_credstore_build_record(record, credential);
    file = fopen(temp_path, "wb");
    if (file == NULL) {
        oc_credstore_wipe_bytes(record, sizeof(record));
        return OC_CREDSTORE_IO_ERROR;
    }
    bytes_written = fwrite(record, 1U, sizeof(record), file);
    oc_credstore_wipe_bytes(record, sizeof(record));
    if (bytes_written != sizeof(record) || fflush(file) != 0) {
        fclose(file);
        remove(temp_path);
        return OC_CREDSTORE_IO_ERROR;
    }
    if (fclose(file) != 0) {
        remove(temp_path);
        return OC_CREDSTORE_IO_ERROR;
    }
    return OC_CREDSTORE_OK;
}

oc_credstore_result oc_credstore_save(
    const char *path,
    const oc_credential *credential)
{
    char temp_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credstore_result result;
    if (!oc_credential_ok(credential) || !oc_credstore_path_ok(path))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    if (oc_credstore_target_exists(path)) return OC_CREDSTORE_EXISTS;
    strcpy(temp_path, path);
    strcat(temp_path, OC_CREDSTORE_TEMP_SUFFIX);
    result = oc_credstore_write_temp(temp_path, credential);
    if (result != OC_CREDSTORE_OK) return result;
    /* AmigaOS rename() refuses an existing target; POSIX rename() would
       silently replace one. Re-checking here keeps the never-overwrite
       contract identical on both before the single commit step. */
    if (oc_credstore_target_exists(path)) {
        remove(temp_path);
        return OC_CREDSTORE_EXISTS;
    }
    if (rename(temp_path, path) != 0) {
        remove(temp_path);
        return OC_CREDSTORE_IO_ERROR;
    }
    return OC_CREDSTORE_OK;
}

/* Commits a complete record over an existing valid one (promote and
   rotate share it): a fully flushed "<path>.tmp" sibling, then rename. On
   POSIX the rename replaces the target atomically; AmigaOS rename() refuses
   existing targets, so only there old-to-".bak", temp-to-target, then
   backup removal. */
static oc_credstore_result oc_credstore_replace(const char *path, oc_credential *credential)
{
    char temp_path[OC_CREDSTORE_PATH_CAPACITY];
    char backup_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credstore_result result;
    strcpy(temp_path, path);
    strcat(temp_path, OC_CREDSTORE_TEMP_SUFFIX);
    result = oc_credstore_write_temp(temp_path, credential);
    oc_credential_wipe(credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (rename(temp_path, path) != 0) {
        /* POSIX rename replaces atomically, so reaching here normally means a
           filesystem error. AmigaOS rename() refuses existing targets. Move
           the validated old record aside before committing the complete new
           record, so either version remains recoverable at every step. A
           stale ".bak" is older than the validated record and goes first
           (#49); one that cannot be removed still refuses the commit. */
        oc_credstore_backup_path(backup_path, path);
        if (!oc_credstore_drop_backup(path) || rename(path, backup_path) != 0) {
            remove(temp_path);
            return OC_CREDSTORE_IO_ERROR;
        }
        if (rename(temp_path, path) != 0) {
            /* Restore best-effort. If that also fails, retain both complete
               files (.bak old, .tmp new) for explicit recovery. */
            if (rename(backup_path, path) == 0) remove(temp_path);
            return OC_CREDSTORE_IO_ERROR;
        }
        remove(backup_path);
    }
    return OC_CREDSTORE_OK;
}

oc_credstore_result oc_credstore_promote(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
    const char *device_token)
{
    oc_credential credential;
    oc_credstore_result result;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_string_ok(device_token, (size_t)OC_CREDSTORE_TOKEN_MAX)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    result = oc_credstore_load_for(path, expected_gateway_id, transport, &credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (credential.token_kind != OC_CREDSTORE_TOKEN_BOOTSTRAP) {
        oc_credential_wipe(&credential);
        return OC_CREDSTORE_STATE_INVALID;
    }
    strcpy(credential.token, device_token);
    credential.token_kind = OC_CREDSTORE_TOKEN_DEVICE;
    /* An adopted version-1 record (#117) is written as version 2 with its
     * adopted transport; its adoption then applies to nothing. */
    result = oc_credstore_replace(path, &credential);
    if (result == OC_CREDSTORE_OK) oc_credstore_adopt_drop(path);
    return result;
}

oc_credstore_result oc_credstore_rotate(
    const char *path,
    const char *expected_gateway_id,
    const char *transport,
    const char *expected_token,
    const char *device_token)
{
    oc_credential credential;
    oc_credstore_result result;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_string_ok(expected_token, (size_t)OC_CREDSTORE_TOKEN_MAX) ||
        !oc_credstore_string_ok(device_token, (size_t)OC_CREDSTORE_TOKEN_MAX)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    result = oc_credstore_load_for(path, expected_gateway_id, transport, &credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (credential.token_kind != OC_CREDSTORE_TOKEN_DEVICE ||
        strcmp(credential.token, expected_token) != 0) {
        oc_credential_wipe(&credential);
        return OC_CREDSTORE_STATE_INVALID;
    }
    if (strcmp(credential.token, device_token) == 0) {
        oc_credential_wipe(&credential);
        return OC_CREDSTORE_OK;
    }
    strcpy(credential.token, device_token);
    result = oc_credstore_replace(path, &credential);
    if (result == OC_CREDSTORE_OK) oc_credstore_adopt_drop(path);
    return result;
}

oc_credstore_result oc_credstore_install(
    const char *path,
    const oc_credential *credential)
{
    char old_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credential existing;
    oc_credstore_result result;
    if (!oc_credential_ok(credential) || !oc_credstore_path_ok(path) ||
        strlen(path) + strlen(OC_CREDSTORE_OLD_SUFFIX) >= sizeof(old_path))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    result = oc_credstore_read(path, &existing);
    oc_credential_wipe(&existing);
    if (result == OC_CREDSTORE_NOT_FOUND) return oc_credstore_save(path, credential);
    /* A damaged or unreadable record is never replaced silently. */
    if (result != OC_CREDSTORE_OK) return result;
    /* Interrupted below, no stale ".bak" may stand in for the new pairing
       (#49): the record is still valid, so a ".bak" is older and goes. */
    if (!oc_credstore_drop_backup(path)) return OC_CREDSTORE_IO_ERROR;
    strcpy(old_path, path);
    strcat(old_path, OC_CREDSTORE_OLD_SUFFIX);
    remove(old_path);
    if (rename(path, old_path) != 0) return OC_CREDSTORE_IO_ERROR;
    /* Interrupted here, path is missing and .old holds the previous
     * generation (never read again): nothing is used until the next
     * pairing authenticates. */
    result = oc_credstore_save(path, credential);
    if (result != OC_CREDSTORE_OK) (void)rename(old_path, path);
    else oc_credstore_adopt_drop(path);
    return result;
}

/* The file's whole image (at most one byte beyond a v2 record: anything
 * longer is damaged anyway and still told apart by its length). */
void oc_credstore_snapshot_take(const char *path, oc_credstore_snapshot *snapshot)
{
    unsigned char image[OC_CREDSTORE_FILE_BYTES + 1U];
    FILE *file;
    size_t bytes_read;
    int failed;
    int missing;
    oc_credstore_recovery recovery;
    if (snapshot == NULL) return;
    memset(snapshot, 0, sizeof(*snapshot));
    if (!oc_credstore_path_ok(path)) {
        snapshot->state = OC_CREDSTORE_SNAPSHOT_UNKNOWN;
        return;
    }
    file = oc_credstore_open_read(path, &missing);
    if (file == NULL && missing) {
        /* As every read sees it (#49): a committed ".bak" is the record.
           One that cannot be put back makes the state unknown, so no
           install_if decides on "absent" while it could reappear. */
        recovery = oc_credstore_recover(path);
        if (recovery == OC_CREDSTORE_RECOVERY_NONE) {
            snapshot->state = OC_CREDSTORE_SNAPSHOT_ABSENT;
            return;
        }
        if (recovery == OC_CREDSTORE_RECOVERY_RESTORED)
            file = oc_credstore_open_read(path, &missing);
    }
    if (file == NULL) {
        snapshot->state = OC_CREDSTORE_SNAPSHOT_UNKNOWN;
        return;
    }
    bytes_read = fread(image, 1U, sizeof(image), file);
    failed = ferror(file);
    fclose(file);
    if (failed) {
        oc_credstore_wipe_bytes(image, sizeof(image));
        snapshot->state = OC_CREDSTORE_SNAPSHOT_UNKNOWN;
        return;
    }
    snapshot->state = OC_CREDSTORE_SNAPSHOT_PRESENT;
    snapshot->length = (unsigned int)bytes_read;
    oc_sha256_digest(image, bytes_read, snapshot->digest);
    oc_credstore_wipe_bytes(image, sizeof(image));
}

int oc_credstore_snapshot_same(const char *path, const oc_credstore_snapshot *expected)
{
    oc_credstore_snapshot now;
    unsigned int difference;
    unsigned int i;
    if (expected == NULL || expected->state == OC_CREDSTORE_SNAPSHOT_UNKNOWN) return 0;
    oc_credstore_snapshot_take(path, &now);
    difference = (unsigned int)(now.state ^ expected->state) | (now.length ^ expected->length);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++)
        difference |= (unsigned int)(now.digest[i] ^ expected->digest[i]);
    oc_credstore_snapshot_wipe(&now);
    return difference == 0U;
}

void oc_credstore_snapshot_wipe(oc_credstore_snapshot *snapshot)
{
    if (snapshot != NULL)
        oc_credstore_wipe_bytes((unsigned char *)snapshot, sizeof(*snapshot));
}

oc_credstore_result oc_credstore_install_if(
    const char *path,
    const oc_credential *credential,
    const oc_credstore_snapshot *expected)
{
    if (!oc_credential_ok(credential) || !oc_credstore_path_ok(path) || expected == NULL)
        return OC_CREDSTORE_INVALID_ARGUMENT;
    if (!oc_credstore_snapshot_same(path, expected)) return OC_CREDSTORE_STATE_INVALID;
    return oc_credstore_install(path, credential);
}

oc_credstore_pairing oc_credstore_pairing_for(oc_credstore_result loaded)
{
    switch (loaded) {
    case OC_CREDSTORE_OK:
        return OC_CREDSTORE_USE_RECORD;
    case OC_CREDSTORE_GATEWAY_MISMATCH:
    case OC_CREDSTORE_TRANSPORT_MISMATCH:
    case OC_CREDSTORE_TRANSPORT_UNKNOWN:
        return OC_CREDSTORE_PEND_BOUND;
    case OC_CREDSTORE_NOT_FOUND:
        return OC_CREDSTORE_PEND_ANY;
    default:
        return OC_CREDSTORE_REFUSE;
    }
}

/* --- #117: adoption, confirmation ------------------------------------------ */

/* The record at path (".bak" restored first) as a version-1 record of
 * gateway_id and the digest of its image; OK only then. */
static oc_credstore_result oc_credstore_v1_of(const char *path, const char *gateway_id,
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES])
{
    oc_credential credential;
    oc_credstore_result result;
    result = oc_credstore_read(path, &credential);
    oc_credential_wipe(&credential);
    if (result != OC_CREDSTORE_OK) return result;
    result = oc_credstore_read_image(path, &credential, record_digest);
    if (result == OC_CREDSTORE_OK) {
        if (strcmp(credential.gateway_id, gateway_id) != 0) result = OC_CREDSTORE_GATEWAY_MISMATCH;
        else if (credential.transport[0] != '\0') result = OC_CREDSTORE_STATE_INVALID;
    }
    oc_credential_wipe(&credential);
    if (result != OC_CREDSTORE_OK) oc_credstore_wipe_bytes(record_digest, OC_SHA256_DIGEST_BYTES);
    return result;
}

/* Writes image to "<path><temp>", then moves it to "<path><final>" without
 * ever replacing, only while the record still has exactly record_digest. */
static oc_credstore_result oc_credstore_commit_sibling(const char *path, const char *temp_suffix,
    const char *final_suffix, const unsigned char *image, size_t size,
    const unsigned char record_digest[OC_SHA256_DIGEST_BYTES])
{
    char temp_path[OC_CREDSTORE_PATH_CAPACITY];
    char final_path[OC_CREDSTORE_PATH_CAPACITY];
    unsigned char again[OC_SHA256_DIGEST_BYTES];
    oc_credential credential;
    FILE *file;
    size_t written;
    int same;
    if (!oc_credstore_sibling(temp_path, path, temp_suffix) ||
        !oc_credstore_sibling(final_path, path, final_suffix))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    (void)remove(temp_path);
    file = fopen(temp_path, "wb");
    if (file == NULL) return OC_CREDSTORE_IO_ERROR;
    written = fwrite(image, 1U, size, file);
    if (written != size || fflush(file) != 0) {
        fclose(file);
        (void)remove(temp_path);
        return OC_CREDSTORE_IO_ERROR;
    }
    if (fclose(file) != 0) {
        (void)remove(temp_path);
        return OC_CREDSTORE_IO_ERROR;
    }
    same = oc_credstore_read_image(path, &credential, again) == OC_CREDSTORE_OK &&
        oc_credstore_digest_same(again, record_digest);
    oc_credential_wipe(&credential);
    oc_credstore_wipe_bytes(again, sizeof(again));
    if (!same) {
        (void)remove(temp_path);
        return OC_CREDSTORE_STATE_INVALID;
    }
    if (oc_credstore_move_noreplace(temp_path, final_path) != 0) {
        (void)remove(temp_path);
        return OC_CREDSTORE_STATE_INVALID;
    }
    return OC_CREDSTORE_OK;
}

static int oc_credstore_same_set(const oc_credstore_adoption *adoption,
    const char *const *transports, unsigned int count, unsigned int state)
{
    unsigned int i;
    if (adoption->count != count || adoption->state != state) return 0;
    for (i = 0U; i < count; i++)
        if (!oc_credstore_transport_listed(adoption, transports[i])) return 0;
    return 1;
}

oc_credstore_result oc_credstore_adopt(
    const char *path,
    const char *expected_gateway_id,
    const char *const *transports,
    unsigned int count,
    int automatic)
{
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES];
    unsigned char image[OC_CREDSTORE_ADOPT_BYTES];
    oc_credstore_adoption existing;
    oc_credstore_result result;
    unsigned int state;
    unsigned int i;
    unsigned int j;
    size_t length;
    int found;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        (transports == NULL && count != 0U) || count > OC_CREDSTORE_ADOPT_MAX)
        return OC_CREDSTORE_INVALID_ARGUMENT;
    for (i = 0U; i < count; i++) {
        if (!oc_credstore_transport_valid(transports[i])) return OC_CREDSTORE_INVALID_ARGUMENT;
        for (j = 0U; j < i; j++)
            if (strcmp(transports[i], transports[j]) == 0) return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    state = count == 0U ? OC_CREDSTORE_ADOPT_STATE_NONE
        : automatic && count == 1U ? OC_CREDSTORE_ADOPT_STATE_ACTIVE
        : OC_CREDSTORE_ADOPT_STATE_PENDING;
    result = oc_credstore_v1_of(path, expected_gateway_id, record_digest);
    if (result != OC_CREDSTORE_OK) return result;
    /* Fixed at first sight: an existing adoption is never replaced, also
     * not a damaged, unreadable or stale one (no rebinding to settings
     * changed meanwhile). The same decision again is OK. */
    found = oc_credstore_adopt_read(path, expected_gateway_id, record_digest, &existing);
    if (found != OC_CREDSTORE_ADOPTION_NONE) {
        result = found == OC_CREDSTORE_ADOPTION_VALID &&
                oc_credstore_same_set(&existing, transports, count, state)
            ? OC_CREDSTORE_OK : OC_CREDSTORE_STATE_INVALID;
        memset(&existing, 0, sizeof(existing));
        oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
        return result;
    }
    memset(image, 0, sizeof(image));
    length = strlen(expected_gateway_id);
    image[0] = 'O';
    image[1] = 'C';
    image[2] = 'C';
    image[3] = 'A';
    image[4] = OC_CREDSTORE_ADOPT_VERSION;
    image[5] = (unsigned char)length;
    image[6] = (unsigned char)count;
    image[7] = (unsigned char)state;
    memcpy(image + OC_CREDSTORE_ADOPT_GATEWAY_OFFSET, expected_gateway_id, length);
    for (i = 0U; i < count; i++) {
        length = strlen(transports[i]);
        image[OC_CREDSTORE_ADOPT_LENGTHS_OFFSET + i] = (unsigned char)length;
        memcpy(image + OC_CREDSTORE_ADOPT_TRANSPORT_OFFSET + i * OC_CREDSTORE_TRANSPORT_MAX,
            transports[i], length);
    }
    memcpy(image + OC_CREDSTORE_ADOPT_RECORD_OFFSET, record_digest, sizeof(record_digest));
    oc_sha256_digest(image, (size_t)OC_CREDSTORE_ADOPT_CHECKSUM_OFFSET,
        image + OC_CREDSTORE_ADOPT_CHECKSUM_OFFSET);
    result = oc_credstore_commit_sibling(path, OC_CREDSTORE_ADOPT_TEMP_SUFFIX,
        OC_CREDSTORE_ADOPT_SUFFIX, image, sizeof(image), record_digest);
    if (result == OC_CREDSTORE_STATE_INVALID) {
        /* Created concurrently: OK only when it is this very decision. */
        found = oc_credstore_adopt_read(path, expected_gateway_id, record_digest, &existing);
        if (found == OC_CREDSTORE_ADOPTION_VALID &&
            oc_credstore_same_set(&existing, transports, count, state))
            result = OC_CREDSTORE_OK;
        memset(&existing, 0, sizeof(existing));
    }
    oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
    return result;
}

int oc_credstore_adopt_pending(const char *path, const char *expected_gateway_id,
    const char *transport)
{
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES];
    char confirmed[OC_CREDSTORE_TRANSPORT_CAPACITY];
    oc_credstore_adoption adoption;
    int pending;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_transport_valid(transport))
        return 0;
    if (oc_credstore_v1_of(path, expected_gateway_id, record_digest) != OC_CREDSTORE_OK)
        return 0;
    pending = oc_credstore_adopt_read(path, expected_gateway_id, record_digest, &adoption) ==
            OC_CREDSTORE_ADOPTION_VALID &&
        adoption.state == OC_CREDSTORE_ADOPT_STATE_PENDING &&
        oc_credstore_transport_listed(&adoption, transport) &&
        oc_credstore_confirm_read(path, expected_gateway_id, record_digest, &adoption,
            confirmed) == 0;
    memset(&adoption, 0, sizeof(adoption));
    oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
    return pending;
}

oc_credstore_result oc_credstore_confirm(
    const char *path,
    const char *expected_gateway_id,
    const char *transport)
{
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES];
    unsigned char image[OC_CREDSTORE_CONFIRM_BYTES];
    char confirmed[OC_CREDSTORE_TRANSPORT_CAPACITY];
    oc_credstore_adoption adoption;
    oc_credstore_result result;
    size_t length;
    int read;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_transport_valid(transport))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    result = oc_credstore_v1_of(path, expected_gateway_id, record_digest);
    if (result != OC_CREDSTORE_OK) return result;
    if (oc_credstore_adopt_read(path, expected_gateway_id, record_digest, &adoption) !=
            OC_CREDSTORE_ADOPTION_VALID ||
        adoption.state != OC_CREDSTORE_ADOPT_STATE_PENDING ||
        !oc_credstore_transport_listed(&adoption, transport)) {
        memset(&adoption, 0, sizeof(adoption));
        oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
        return OC_CREDSTORE_STATE_INVALID;
    }
    read = oc_credstore_confirm_read(path, expected_gateway_id, record_digest, &adoption,
        confirmed);
    if (read != 0) {
        /* Decided once: the same answer is OK, nothing is ever replaced. */
        result = read == 1 && strcmp(confirmed, transport) == 0 ? OC_CREDSTORE_OK
                                                                 : OC_CREDSTORE_STATE_INVALID;
        memset(&adoption, 0, sizeof(adoption));
        oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
        return result;
    }
    memset(image, 0, sizeof(image));
    image[0] = 'O';
    image[1] = 'C';
    image[2] = 'C';
    image[3] = 'K';
    image[4] = 0x01U;
    length = strlen(expected_gateway_id);
    image[5] = (unsigned char)length;
    memcpy(image + OC_CREDSTORE_CONFIRM_GATEWAY_OFFSET, expected_gateway_id, length);
    length = strlen(transport);
    image[6] = (unsigned char)length;
    memcpy(image + OC_CREDSTORE_CONFIRM_TRANSPORT_OFFSET, transport, length);
    memcpy(image + OC_CREDSTORE_CONFIRM_RECORD_OFFSET, record_digest, sizeof(record_digest));
    memcpy(image + OC_CREDSTORE_CONFIRM_ADOPT_OFFSET, adoption.image_digest,
        sizeof(adoption.image_digest));
    oc_sha256_digest(image, (size_t)OC_CREDSTORE_CONFIRM_CHECKSUM_OFFSET,
        image + OC_CREDSTORE_CONFIRM_CHECKSUM_OFFSET);
    memset(&adoption, 0, sizeof(adoption));
    result = oc_credstore_commit_sibling(path, OC_CREDSTORE_CONFIRM_TEMP_SUFFIX,
        OC_CREDSTORE_CONFIRM_SUFFIX, image, sizeof(image), record_digest);
    oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
    return result;
}

int oc_credstore_adopt_state(const char *path,
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY])
{
    unsigned char record_digest[OC_SHA256_DIGEST_BYTES];
    unsigned char image[OC_CREDSTORE_ADOPT_BYTES + 1U];
    oc_credential credential;
    oc_credstore_result result;
    int undecided;
    if (gateway_id != NULL) gateway_id[0] = '\0';
    if (!oc_credstore_path_ok(path)) return 0;
    /* Every read restores a committed ".bak" first (#49). */
    result = oc_credstore_read(path, &credential);
    oc_credential_wipe(&credential);
    /* A record that is there but cannot be read: unknown. */
    if (result == OC_CREDSTORE_IO_ERROR) return -1;
    if (result != OC_CREDSTORE_OK) return 0;
    result = oc_credstore_read_image(path, &credential, record_digest);
    oc_credstore_wipe_bytes(record_digest, sizeof(record_digest));
    if (result == OC_CREDSTORE_IO_ERROR) {
        oc_credential_wipe(&credential);
        return -1;
    }
    /* Version 2 (or damaged): nothing to decide. */
    if (result != OC_CREDSTORE_OK || credential.transport[0] != '\0') {
        oc_credential_wipe(&credential);
        return 0;
    }
    /* Any ".adp" there, also an unreadable one, is a decision (never
     * replaced); only a certainly missing one leaves it open. */
    undecided = oc_credstore_read_sibling(path, OC_CREDSTORE_ADOPT_SUFFIX, image,
        (size_t)OC_CREDSTORE_ADOPT_BYTES) == 0;
    if (undecided && gateway_id != NULL) strcpy(gateway_id, credential.gateway_id);
    oc_credential_wipe(&credential);
    return undecided ? 1 : 0;
}
