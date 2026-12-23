#include <stdio.h>
#include <string.h>

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_sha256.h"

#define OC_CREDSTORE_MAGIC_0 'O'
#define OC_CREDSTORE_MAGIC_1 'C'
#define OC_CREDSTORE_MAGIC_2 'C'
#define OC_CREDSTORE_MAGIC_3 'R'
#define OC_CREDSTORE_VERSION 0x01U

#define OC_CREDSTORE_VERSION_OFFSET 4U
#define OC_CREDSTORE_KIND_OFFSET 5U
#define OC_CREDSTORE_GATEWAY_LENGTH_OFFSET 6U
#define OC_CREDSTORE_TOKEN_LENGTH_OFFSET 7U
#define OC_CREDSTORE_GATEWAY_OFFSET 8U
#define OC_CREDSTORE_TOKEN_OFFSET 136U
#define OC_CREDSTORE_CHECKSUM_OFFSET 328U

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

static int oc_credential_ok(const oc_credential *credential)
{
    return credential != NULL &&
        oc_credstore_string_ok(credential->gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) &&
        oc_credstore_string_ok(credential->token, (size_t)OC_CREDSTORE_TOKEN_MAX) &&
        oc_credstore_kind_ok(credential->token_kind);
}

static void oc_credstore_build_record(
    unsigned char record[OC_CREDSTORE_FILE_BYTES],
    const oc_credential *credential)
{
    size_t gateway_length = strlen(credential->gateway_id);
    size_t token_length = strlen(credential->token);
    memset(record, 0, (size_t)OC_CREDSTORE_FILE_BYTES);
    record[0] = OC_CREDSTORE_MAGIC_0;
    record[1] = OC_CREDSTORE_MAGIC_1;
    record[2] = OC_CREDSTORE_MAGIC_2;
    record[3] = OC_CREDSTORE_MAGIC_3;
    record[OC_CREDSTORE_VERSION_OFFSET] = OC_CREDSTORE_VERSION;
    record[OC_CREDSTORE_KIND_OFFSET] = credential->token_kind;
    record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET] = (unsigned char)gateway_length;
    record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET] = (unsigned char)token_length;
    memcpy(record + OC_CREDSTORE_GATEWAY_OFFSET, credential->gateway_id, gateway_length);
    memcpy(record + OC_CREDSTORE_TOKEN_OFFSET, credential->token, token_length);
    oc_sha256_digest(record, (size_t)OC_CREDSTORE_CHECKSUM_OFFSET,
        record + OC_CREDSTORE_CHECKSUM_OFFSET);
}

/* Canonical form: declared lengths in range, no interior NULs, and strictly
   zero padding behind both fields, so one logical credential has exactly one
   file image. */
static int oc_credstore_record_ok(const unsigned char record[OC_CREDSTORE_FILE_BYTES])
{
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int difference;
    unsigned int gateway_length;
    unsigned int token_length;
    unsigned int i;
    if (record[0] != OC_CREDSTORE_MAGIC_0 ||
        record[1] != OC_CREDSTORE_MAGIC_1 ||
        record[2] != OC_CREDSTORE_MAGIC_2 ||
        record[3] != OC_CREDSTORE_MAGIC_3 ||
        record[OC_CREDSTORE_VERSION_OFFSET] != OC_CREDSTORE_VERSION ||
        !oc_credstore_kind_ok(record[OC_CREDSTORE_KIND_OFFSET])) {
        return 0;
    }
    gateway_length = record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET];
    token_length = record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET];
    if (gateway_length == 0U || gateway_length > OC_CREDSTORE_GATEWAY_ID_MAX) return 0;
    if (token_length == 0U || token_length > OC_CREDSTORE_TOKEN_MAX) return 0;
    for (i = 0U; i < OC_CREDSTORE_GATEWAY_ID_MAX; i++) {
        unsigned char byte = record[OC_CREDSTORE_GATEWAY_OFFSET + i];
        if (i < gateway_length ? byte == 0U : byte != 0U) return 0;
    }
    for (i = 0U; i < OC_CREDSTORE_TOKEN_MAX; i++) {
        unsigned char byte = record[OC_CREDSTORE_TOKEN_OFFSET + i];
        if (i < token_length ? byte == 0U : byte != 0U) return 0;
    }
    oc_sha256_digest(record, (size_t)OC_CREDSTORE_CHECKSUM_OFFSET, digest);
    difference = 0U;
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        difference |= (unsigned int)(digest[i] ^ record[OC_CREDSTORE_CHECKSUM_OFFSET + i]);
    }
    return difference == 0U;
}

oc_credstore_result oc_credstore_load(
    const char *path,
    const char *expected_gateway_id,
    oc_credential *credential)
{
    /* One extra byte detects trailing data behind a valid record. */
    unsigned char record[OC_CREDSTORE_FILE_BYTES + 1U];
    FILE *file;
    size_t bytes_read;
    int read_failed;
    unsigned int gateway_length;
    unsigned int token_length;
    if (credential == NULL || !oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    file = fopen(path, "rb");
    if (file == NULL) return OC_CREDSTORE_NOT_FOUND;
    bytes_read = fread(record, 1U, sizeof(record), file);
    read_failed = ferror(file);
    fclose(file);
    if (read_failed) {
        oc_credstore_wipe_bytes(record, sizeof(record));
        return OC_CREDSTORE_IO_ERROR;
    }
    if (bytes_read != (size_t)OC_CREDSTORE_FILE_BYTES ||
        !oc_credstore_record_ok(record)) {
        oc_credstore_wipe_bytes(record, sizeof(record));
        return OC_CREDSTORE_CORRUPT;
    }
    gateway_length = record[OC_CREDSTORE_GATEWAY_LENGTH_OFFSET];
    token_length = record[OC_CREDSTORE_TOKEN_LENGTH_OFFSET];
    memset(credential, 0, sizeof(*credential));
    memcpy(credential->gateway_id, record + OC_CREDSTORE_GATEWAY_OFFSET, gateway_length);
    memcpy(credential->token, record + OC_CREDSTORE_TOKEN_OFFSET, token_length);
    credential->token_kind = record[OC_CREDSTORE_KIND_OFFSET];
    oc_credstore_wipe_bytes(record, sizeof(record));
    if (strcmp(credential->gateway_id, expected_gateway_id) != 0) {
        oc_credential_wipe(credential);
        return OC_CREDSTORE_GATEWAY_MISMATCH;
    }
    return OC_CREDSTORE_OK;
}

/* An openable path counts as existing, including directories on hosts whose
   fopen accepts them; validity is deliberately not required so a damaged
   credential is never replaced silently. */
static int oc_credstore_target_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0;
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

oc_credstore_result oc_credstore_promote(
    const char *path,
    const char *expected_gateway_id,
    const char *device_token)
{
    char temp_path[OC_CREDSTORE_PATH_CAPACITY];
    char backup_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credential credential;
    oc_credstore_result result;
    if (!oc_credstore_path_ok(path) ||
        !oc_credstore_string_ok(expected_gateway_id, (size_t)OC_CREDSTORE_GATEWAY_ID_MAX) ||
        !oc_credstore_string_ok(device_token, (size_t)OC_CREDSTORE_TOKEN_MAX)) {
        return OC_CREDSTORE_INVALID_ARGUMENT;
    }
    result = oc_credstore_load(path, expected_gateway_id, &credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (credential.token_kind != OC_CREDSTORE_TOKEN_BOOTSTRAP) {
        oc_credential_wipe(&credential);
        return OC_CREDSTORE_STATE_INVALID;
    }
    strcpy(credential.token, device_token);
    credential.token_kind = OC_CREDSTORE_TOKEN_DEVICE;
    strcpy(temp_path, path);
    strcat(temp_path, OC_CREDSTORE_TEMP_SUFFIX);
    result = oc_credstore_write_temp(temp_path, &credential);
    oc_credential_wipe(&credential);
    if (result != OC_CREDSTORE_OK) return result;
    if (rename(temp_path, path) != 0) {
        /* POSIX rename replaces atomically, so reaching here normally means a
           filesystem error. AmigaOS rename() refuses existing targets. Move
           the validated old record aside before committing the complete new
           record, so either version remains recoverable at every step. */
        strcpy(backup_path, path);
        strcat(backup_path, OC_CREDSTORE_BACKUP_SUFFIX);
        if (oc_credstore_target_exists(backup_path) || rename(path, backup_path) != 0) {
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

oc_credstore_result oc_credstore_rebind_bootstrap(
    const char *path,
    const char *gateway_id,
    const char *bootstrap_token)
{
    char old_path[OC_CREDSTORE_PATH_CAPACITY];
    oc_credential credential;
    oc_credstore_result result;
    if (!oc_credstore_path_ok(path) ||
        strlen(path) + strlen(OC_CREDSTORE_OLD_SUFFIX) >= sizeof(old_path))
        return OC_CREDSTORE_INVALID_ARGUMENT;
    result = oc_credential_set(&credential, gateway_id, bootstrap_token,
        OC_CREDSTORE_TOKEN_BOOTSTRAP);
    if (result != OC_CREDSTORE_OK) return result;
    {
        oc_credential existing;
        result = oc_credstore_load(path, gateway_id, &existing);
        oc_credential_wipe(&existing);
    }
    if (result != OC_CREDSTORE_GATEWAY_MISMATCH) {
        oc_credential_wipe(&credential);
        return result == OC_CREDSTORE_OK ? OC_CREDSTORE_STATE_INVALID : result;
    }
    strcpy(old_path, path);
    strcat(old_path, OC_CREDSTORE_OLD_SUFFIX);
    remove(old_path);
    if (rename(path, old_path) != 0) {
        oc_credential_wipe(&credential);
        return OC_CREDSTORE_IO_ERROR;
    }
    result = oc_credstore_save(path, &credential);
    oc_credential_wipe(&credential);
    if (result != OC_CREDSTORE_OK) (void)rename(old_path, path);
    return result;
}
