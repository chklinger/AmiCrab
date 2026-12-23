#include <stdio.h>
#include <string.h>

#include "openclaw/oc_keystore.h"
#include "openclaw/oc_sha256.h"

#define OC_KEYSTORE_MAGIC_0 'O'
#define OC_KEYSTORE_MAGIC_1 'C'
#define OC_KEYSTORE_MAGIC_2 'I'
#define OC_KEYSTORE_MAGIC_3 'D'
#define OC_KEYSTORE_VERSION 0x01U

#define OC_KEYSTORE_VERSION_OFFSET 4U
#define OC_KEYSTORE_LENGTH_OFFSET 5U
#define OC_KEYSTORE_SEED_OFFSET 6U
#define OC_KEYSTORE_CHECKSUM_OFFSET 38U

/* Secrets pass through stack buffers only; wipe through a volatile pointer so
   the stores are not optimized away. */
static void oc_keystore_wipe_bytes(unsigned char *data, size_t length)
{
    volatile unsigned char *bytes = data;
    size_t i;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

static int oc_keystore_path_ok(const char *path)
{
    size_t length;
    if (path == NULL || path[0] == '\0') return 0;
    length = strlen(path);
    /* Room for path + ".tmp" + terminator inside one fixed buffer. */
    if (length + sizeof(OC_KEYSTORE_TEMP_SUFFIX) > OC_KEYSTORE_PATH_CAPACITY) return 0;
    return 1;
}

static void oc_keystore_build_record(
    unsigned char record[OC_KEYSTORE_FILE_BYTES],
    const unsigned char seed[OC_IDENTITY_SEED_BYTES])
{
    record[0] = OC_KEYSTORE_MAGIC_0;
    record[1] = OC_KEYSTORE_MAGIC_1;
    record[2] = OC_KEYSTORE_MAGIC_2;
    record[3] = OC_KEYSTORE_MAGIC_3;
    record[OC_KEYSTORE_VERSION_OFFSET] = OC_KEYSTORE_VERSION;
    record[OC_KEYSTORE_LENGTH_OFFSET] = (unsigned char)OC_IDENTITY_SEED_BYTES;
    memcpy(record + OC_KEYSTORE_SEED_OFFSET, seed, OC_IDENTITY_SEED_BYTES);
    oc_sha256_digest(record, (size_t)OC_KEYSTORE_CHECKSUM_OFFSET,
        record + OC_KEYSTORE_CHECKSUM_OFFSET);
}

oc_keystore_result oc_keystore_load_seed(
    const char *path,
    unsigned char seed[OC_IDENTITY_SEED_BYTES])
{
    /* One extra byte detects trailing data behind a valid record. */
    unsigned char record[OC_KEYSTORE_FILE_BYTES + 1U];
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    FILE *file;
    size_t bytes_read;
    int read_failed;
    unsigned int difference;
    unsigned int i;
    if (seed == NULL || !oc_keystore_path_ok(path)) return OC_KEYSTORE_INVALID_ARGUMENT;
    file = fopen(path, "rb");
    if (file == NULL) return OC_KEYSTORE_NOT_FOUND;
    bytes_read = fread(record, 1U, sizeof(record), file);
    read_failed = ferror(file);
    fclose(file);
    if (read_failed) {
        oc_keystore_wipe_bytes(record, sizeof(record));
        return OC_KEYSTORE_IO_ERROR;
    }
    if (bytes_read != (size_t)OC_KEYSTORE_FILE_BYTES ||
        record[0] != OC_KEYSTORE_MAGIC_0 ||
        record[1] != OC_KEYSTORE_MAGIC_1 ||
        record[2] != OC_KEYSTORE_MAGIC_2 ||
        record[3] != OC_KEYSTORE_MAGIC_3 ||
        record[OC_KEYSTORE_VERSION_OFFSET] != OC_KEYSTORE_VERSION ||
        record[OC_KEYSTORE_LENGTH_OFFSET] != (unsigned char)OC_IDENTITY_SEED_BYTES) {
        oc_keystore_wipe_bytes(record, sizeof(record));
        return OC_KEYSTORE_CORRUPT;
    }
    oc_sha256_digest(record, (size_t)OC_KEYSTORE_CHECKSUM_OFFSET, digest);
    difference = 0U;
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        difference |= (unsigned int)(digest[i] ^ record[OC_KEYSTORE_CHECKSUM_OFFSET + i]);
    }
    if (difference != 0U) {
        oc_keystore_wipe_bytes(record, sizeof(record));
        return OC_KEYSTORE_CORRUPT;
    }
    memcpy(seed, record + OC_KEYSTORE_SEED_OFFSET, OC_IDENTITY_SEED_BYTES);
    oc_keystore_wipe_bytes(record, sizeof(record));
    return OC_KEYSTORE_OK;
}

/* An openable path counts as existing, including directories on hosts whose
   fopen accepts them; validity is deliberately not required so a damaged
   identity is never replaced silently. */
static int oc_keystore_target_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0;
    fclose(file);
    return 1;
}

oc_keystore_result oc_keystore_save_seed(
    const char *path,
    const unsigned char seed[OC_IDENTITY_SEED_BYTES])
{
    unsigned char record[OC_KEYSTORE_FILE_BYTES];
    char temp_path[OC_KEYSTORE_PATH_CAPACITY];
    FILE *file;
    size_t bytes_written;
    if (seed == NULL || !oc_keystore_path_ok(path)) return OC_KEYSTORE_INVALID_ARGUMENT;
    if (oc_keystore_target_exists(path)) return OC_KEYSTORE_EXISTS;
    strcpy(temp_path, path);
    strcat(temp_path, OC_KEYSTORE_TEMP_SUFFIX);
    oc_keystore_build_record(record, seed);
    file = fopen(temp_path, "wb");
    if (file == NULL) {
        oc_keystore_wipe_bytes(record, sizeof(record));
        return OC_KEYSTORE_IO_ERROR;
    }
    bytes_written = fwrite(record, 1U, sizeof(record), file);
    oc_keystore_wipe_bytes(record, sizeof(record));
    if (bytes_written != sizeof(record) || fflush(file) != 0) {
        fclose(file);
        remove(temp_path);
        return OC_KEYSTORE_IO_ERROR;
    }
    if (fclose(file) != 0) {
        remove(temp_path);
        return OC_KEYSTORE_IO_ERROR;
    }
    /* AmigaOS rename() refuses an existing target; POSIX rename() would
       silently replace one. Re-checking here keeps the never-overwrite
       contract identical on both before the single commit step. */
    if (oc_keystore_target_exists(path)) {
        remove(temp_path);
        return OC_KEYSTORE_EXISTS;
    }
    if (rename(temp_path, path) != 0) {
        remove(temp_path);
        return OC_KEYSTORE_IO_ERROR;
    }
    return OC_KEYSTORE_OK;
}

oc_keystore_result oc_keystore_load_or_create(
    const char *path,
    const oc_random_source *random_source,
    oc_identity *identity,
    int *created)
{
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_keystore_result result;
    oc_random_result random_result;
    if (identity == NULL || random_source == NULL || !oc_keystore_path_ok(path))
        return OC_KEYSTORE_INVALID_ARGUMENT;
    if (created != NULL) *created = 0;
    result = oc_keystore_load_seed(path, seed);
    if (result == OC_KEYSTORE_OK) {
        if (oc_identity_from_seed(identity, seed) != OC_IDENTITY_OK) {
            oc_keystore_wipe_bytes(seed, sizeof(seed));
            return OC_KEYSTORE_INVALID_ARGUMENT;
        }
        oc_keystore_wipe_bytes(seed, sizeof(seed));
        return OC_KEYSTORE_OK;
    }
    if (result != OC_KEYSTORE_NOT_FOUND) return result;
    random_result = oc_random_fill(random_source, seed, OC_IDENTITY_SEED_BYTES);
    if (random_result != OC_RANDOM_OK) {
        oc_keystore_wipe_bytes(seed, sizeof(seed));
        return random_result == OC_RANDOM_INVALID_ARGUMENT
            ? OC_KEYSTORE_INVALID_ARGUMENT
            : OC_KEYSTORE_RANDOM_FAILED;
    }
    result = oc_keystore_save_seed(path, seed);
    if (result != OC_KEYSTORE_OK) {
        oc_keystore_wipe_bytes(seed, sizeof(seed));
        return result;
    }
    if (oc_identity_from_seed(identity, seed) != OC_IDENTITY_OK) {
        oc_keystore_wipe_bytes(seed, sizeof(seed));
        return OC_KEYSTORE_INVALID_ARGUMENT;
    }
    oc_keystore_wipe_bytes(seed, sizeof(seed));
    if (created != NULL) *created = 1;
    return OC_KEYSTORE_OK;
}
