#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_identity.h"
#include "openclaw/oc_keystore.h"
#include "openclaw/oc_random.h"

#if defined(__VBCC__) || defined(AMIGA)
#define OC_TEST_HOST 0
#else
#define OC_TEST_HOST 1
#include <sys/stat.h>
#include <unistd.h>
#endif

static int failures = 0;

/* Every test file lives under this prefix: a fresh mkdtemp directory on the
   host, the standard T: temporary volume on AmigaOS. */
static char test_prefix[128];

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static int test_prefix_setup(void)
{
#if OC_TEST_HOST
    /* Never a fixed /tmp: the caller's $TMPDIR (the build's scratch). */
    const char *base = getenv("TMPDIR");
    if (base == NULL || base[0] == '\0' || strlen(base) + 32U > sizeof(test_prefix)) return -1;
    strcpy(test_prefix, base);
    if (test_prefix[strlen(test_prefix) - 1U] != '/') strcat(test_prefix, "/");
    strcat(test_prefix, "oc-keystore-XXXXXX");
    if (mkdtemp(test_prefix) == NULL) return -1;
    strcat(test_prefix, "/");
#else
    strcpy(test_prefix, "T:oc-keystore-");
#endif
    return 0;
}

static void test_prefix_teardown(void)
{
#if OC_TEST_HOST
    size_t length = strlen(test_prefix);
    if (length > 0U) {
        test_prefix[length - 1U] = '\0';
        rmdir(test_prefix);
    }
#endif
}

static void test_path(char *output, const char *name)
{
    strcpy(output, test_prefix);
    strcat(output, name);
}

/* Deterministic counter fill standing in for a real entropy source. */
static int fill_counter(void *context, unsigned char *output, size_t length)
{
    size_t i;
    if (context != NULL) return -1;
    for (i = 0U; i < length; i++) output[i] = (unsigned char)i;
    return 0;
}

/* Fails outright; the call counter proves whether it was consulted. */
static int fill_fail(void *context, unsigned char *output, size_t length)
{
    int *calls = (int *)context;
    if (output == NULL && length != 0U) return -1;
    if (calls != NULL) (*calls)++;
    return -1;
}

/* Writes a short prefix and then reports failure, like an entropy source
   dying mid-fill; the partial bytes must never reach a seed file. */
static int fill_short_then_fail(void *context, unsigned char *output, size_t length)
{
    size_t i;
    size_t partial = length < 5U ? length : 5U;
    if (context != NULL) return -1;
    for (i = 0U; i < partial; i++) output[i] = 0xabU;
    return 1;
}

static int write_raw(const char *path, const unsigned char *data, size_t length)
{
    FILE *file = fopen(path, "wb");
    size_t written;
    if (file == NULL) return -1;
    written = fwrite(data, 1U, length, file);
    if (fclose(file) != 0) return -1;
    return written == length ? 0 : -1;
}

static int read_raw(const char *path, unsigned char *data, size_t capacity, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return -1;
    *length = fread(data, 1U, capacity, file);
    if (ferror(file)) {
        fclose(file);
        return -1;
    }
    fclose(file);
    return 0;
}

static int path_openable(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0;
    fclose(file);
    return 1;
}

static void test_create_and_reload(void)
{
    /* Seed bytes 0..31; vectors shared with test_crypto. */
    static const char expected_public[] = "A6EHv_POEL4dcN0Y50vAmWfk1jCbpQ1fHdyGZBJVMbg";
    static const char expected_device_id[] =
        "56475aa75463474c0285df5dbf2bcab73da651358839e9b77481b2eab107708c";
    char path[256];
    char temp_path[256];
    char text[OC_IDENTITY_DEVICE_ID_CAPACITY];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    unsigned char first_file[OC_KEYSTORE_FILE_BYTES + 1U];
    unsigned char second_file[OC_KEYSTORE_FILE_BYTES + 1U];
    size_t first_length;
    size_t second_length;
    oc_identity identity;
    oc_random_source source;
    int created;
    int fail_calls = 0;
    unsigned int i;
    test_path(path, "identity.key");
    test_path(temp_path, "identity.key.tmp");
    expect_true(oc_keystore_load_seed(path, seed) == OC_KEYSTORE_NOT_FOUND,
        "missing file reports not found");
    oc_random_source_init(&source, fill_counter, NULL);
    created = -1;
    expect_true(oc_keystore_load_or_create(path, &source, &identity, &created) == OC_KEYSTORE_OK &&
        created == 1, "first load_or_create creates the seed file");
    expect_true(oc_identity_public_base64url(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_public) == 0, "created identity public key matches seed vector");
    expect_true(oc_identity_device_id(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_device_id) == 0, "created identity device id matches seed vector");
    expect_true(!path_openable(temp_path), "no temp file remains after create");
    expect_true(read_raw(path, first_file, sizeof(first_file), &first_length) == 0 &&
        first_length == (size_t)OC_KEYSTORE_FILE_BYTES, "seed file has the exact record size");
    expect_true(oc_keystore_load_seed(path, seed) == OC_KEYSTORE_OK, "stored seed loads back");
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) {
        if (seed[i] != (unsigned char)i) break;
    }
    expect_true(i == OC_IDENTITY_SEED_BYTES, "stored seed bytes round-trip");
    oc_identity_wipe(&identity);
    /* Reload must come from disk: a failing random source may not be asked. */
    oc_random_source_init(&source, fill_fail, &fail_calls);
    created = -1;
    expect_true(oc_keystore_load_or_create(path, &source, &identity, &created) == OC_KEYSTORE_OK &&
        created == 0, "second load_or_create loads the existing seed");
    expect_true(fail_calls == 0, "existing seed load never consults the random source");
    expect_true(oc_identity_public_base64url(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_public) == 0, "reloaded public key is stable");
    expect_true(oc_identity_device_id(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_device_id) == 0, "reloaded device id is stable");
    expect_true(oc_keystore_load_or_create(path, &source, &identity, NULL) == OC_KEYSTORE_OK,
        "created flag is optional");
    expect_true(oc_keystore_save_seed(path, seed) == OC_KEYSTORE_EXISTS,
        "save refuses to overwrite an existing identity");
    expect_true(read_raw(path, second_file, sizeof(second_file), &second_length) == 0 &&
        second_length == first_length &&
        memcmp(first_file, second_file, first_length) == 0,
        "refused save leaves the file byte-identical");
    oc_identity_wipe(&identity);
    remove(path);
}

static void expect_corrupt(const unsigned char *record, size_t length, const char *name)
{
    char path[256];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    test_path(path, "mutated.key");
    expect_true(write_raw(path, record, length) == 0, "corruption fixture writes");
    expect_true(oc_keystore_load_seed(path, seed) == OC_KEYSTORE_CORRUPT, name);
    remove(path);
}

static void test_corruption(void)
{
    char path[256];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    unsigned char valid[OC_KEYSTORE_FILE_BYTES];
    unsigned char mutated[OC_KEYSTORE_FILE_BYTES + 1U];
    size_t length;
    oc_random_source source;
    oc_identity identity;
    int fail_calls = 0;
    unsigned int i;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) seed[i] = (unsigned char)(0x40U + i);
    test_path(path, "valid.key");
    expect_true(oc_keystore_save_seed(path, seed) == OC_KEYSTORE_OK, "valid fixture saves");
    expect_true(read_raw(path, valid, sizeof(valid), &length) == 0 &&
        length == (size_t)OC_KEYSTORE_FILE_BYTES, "valid fixture reads back");
    remove(path);

    memcpy(mutated, valid, sizeof(valid));
    mutated[0] ^= 0x01U;
    expect_corrupt(mutated, sizeof(valid), "wrong magic is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[4] = 0x02U;
    expect_corrupt(mutated, sizeof(valid), "unknown version is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[5] = 0x1fU;
    expect_corrupt(mutated, sizeof(valid), "wrong seed length is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[6] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped seed byte fails the checksum");

    memcpy(mutated, valid, sizeof(valid));
    mutated[OC_KEYSTORE_FILE_BYTES - 1U] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped checksum byte is corrupt");

    expect_corrupt(valid, sizeof(valid) - 1U, "truncated record is corrupt");
    expect_corrupt(valid, 0U, "empty file is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[OC_KEYSTORE_FILE_BYTES] = 0x00U;
    expect_corrupt(mutated, sizeof(mutated), "trailing byte is corrupt");

    /* A corrupt file must surface, never be replaced with a fresh identity. */
    test_path(path, "mutated2.key");
    memcpy(mutated, valid, sizeof(valid));
    mutated[6] ^= 0x01U;
    expect_true(write_raw(path, mutated, sizeof(valid)) == 0, "corrupt fixture writes");
    oc_random_source_init(&source, fill_fail, &fail_calls);
    expect_true(oc_keystore_load_or_create(path, &source, &identity, NULL) == OC_KEYSTORE_CORRUPT,
        "load_or_create propagates corruption");
    expect_true(fail_calls == 0, "corrupt file never triggers reseeding");
    remove(path);
}

static void test_random_failures(void)
{
    char path[256];
    char temp_path[256];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_random_source source;
    oc_identity identity;
    int created;
    int fail_calls = 0;
    test_path(path, "never-created.key");
    test_path(temp_path, "never-created.key.tmp");
    oc_random_source_init(&source, fill_fail, &fail_calls);
    created = -1;
    expect_true(oc_keystore_load_or_create(path, &source, &identity, &created) ==
        OC_KEYSTORE_RANDOM_FAILED && created == 0, "failing random source reports failure");
    expect_true(fail_calls == 1, "failing random source was consulted once");
    expect_true(oc_keystore_load_seed(path, seed) == OC_KEYSTORE_NOT_FOUND,
        "failed randomness creates no target file");
    expect_true(!path_openable(temp_path), "failed randomness leaves no temp file");
    oc_random_source_init(&source, fill_short_then_fail, NULL);
    expect_true(oc_keystore_load_or_create(path, &source, &identity, &created) ==
        OC_KEYSTORE_RANDOM_FAILED, "short fill plus failure reports failure");
    expect_true(oc_keystore_load_seed(path, seed) == OC_KEYSTORE_NOT_FOUND,
        "short random fill creates no target file");
    expect_true(!path_openable(temp_path), "short random fill leaves no temp file");
}

static void test_invalid_arguments(void)
{
    char long_path[OC_KEYSTORE_PATH_CAPACITY + 8U];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_random_source source;
    oc_identity identity;
    unsigned int i;
    memset(seed, 0x11, sizeof(seed));
    oc_random_source_init(&source, fill_counter, NULL);
    expect_true(oc_keystore_load_seed(NULL, seed) == OC_KEYSTORE_INVALID_ARGUMENT &&
        oc_keystore_load_seed("x", NULL) == OC_KEYSTORE_INVALID_ARGUMENT &&
        oc_keystore_load_seed("", seed) == OC_KEYSTORE_INVALID_ARGUMENT,
        "load rejects NULL and empty arguments");
    expect_true(oc_keystore_save_seed(NULL, seed) == OC_KEYSTORE_INVALID_ARGUMENT &&
        oc_keystore_save_seed("x", NULL) == OC_KEYSTORE_INVALID_ARGUMENT,
        "save rejects NULL arguments");
    expect_true(oc_keystore_load_or_create(NULL, &source, &identity, NULL) ==
        OC_KEYSTORE_INVALID_ARGUMENT &&
        oc_keystore_load_or_create("x", NULL, &identity, NULL) == OC_KEYSTORE_INVALID_ARGUMENT &&
        oc_keystore_load_or_create("x", &source, NULL, NULL) == OC_KEYSTORE_INVALID_ARGUMENT,
        "load_or_create rejects NULL arguments");
    for (i = 0U; i < sizeof(long_path) - 1U; i++) long_path[i] = 'a';
    long_path[sizeof(long_path) - 1U] = '\0';
    expect_true(oc_keystore_save_seed(long_path, seed) == OC_KEYSTORE_INVALID_ARGUMENT,
        "save rejects a path without room for the temp suffix");
    /* Exactly at the limit there is no room left for ".tmp". */
    long_path[OC_KEYSTORE_PATH_CAPACITY - 1U] = '\0';
    expect_true(oc_keystore_save_seed(long_path, seed) == OC_KEYSTORE_INVALID_ARGUMENT,
        "save rejects a maximum-length path");
}

#if OC_TEST_HOST
static void test_host_filesystem_failures(void)
{
    char target[256];
    char temp_path[256];
    char dir_target[256];
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    memset(seed, 0x22, sizeof(seed));
    /* A directory squatting on the temp path makes temp creation fail. */
    test_path(target, "blocked.key");
    test_path(temp_path, "blocked.key.tmp");
    expect_true(mkdir(temp_path, 0700) == 0, "temp-path directory fixture creates");
    expect_true(oc_keystore_save_seed(target, seed) == OC_KEYSTORE_IO_ERROR,
        "unwritable temp path reports io error");
    expect_true(oc_keystore_load_seed(target, seed) == OC_KEYSTORE_NOT_FOUND,
        "failed temp write creates no target");
    expect_true(rmdir(temp_path) == 0, "temp-path directory fixture is untouched");
    /* A directory at the target path is an existing, non-replaceable entry. */
    test_path(dir_target, "dir-target.key");
    expect_true(mkdir(dir_target, 0700) == 0, "target directory fixture creates");
    expect_true(oc_keystore_save_seed(dir_target, seed) == OC_KEYSTORE_EXISTS,
        "directory at target is treated as existing");
    expect_true(rmdir(dir_target) == 0, "target directory fixture is untouched");
}
#endif

int main(void)
{
    if (test_prefix_setup() != 0) {
        fprintf(stderr, "FAIL: could not create test directory\n");
        return 1;
    }
    test_create_and_reload();
    test_corruption();
    test_random_failures();
    test_invalid_arguments();
#if OC_TEST_HOST
    test_host_filesystem_failures();
#endif
    test_prefix_teardown();
    if (failures != 0) {
        fprintf(stderr, "%d keystore test failure(s)\n", failures);
        return 1;
    }
    printf("keystore tests passed\n");
    return 0;
}
