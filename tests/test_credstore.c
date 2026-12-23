#include <stdio.h>
#include <string.h>

#include "openclaw/oc_credstore.h"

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

#define TEST_GATEWAY "wss://gateway.example.net:18789#ab12cd34"
#define TEST_OTHER_GATEWAY "wss://other.example.net:18789#ff00ff00"
#define TEST_BOOTSTRAP_TOKEN "bootstrap-9f8e7d6c5b4a"
#define TEST_DEVICE_TOKEN "device-0011223344556677-long-lived"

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
    strcpy(test_prefix, "/tmp/oc-credstore-XXXXXX");
    if (mkdtemp(test_prefix) == NULL) return -1;
    strcat(test_prefix, "/");
#else
    strcpy(test_prefix, "T:oc-credstore-");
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

static void test_create_load_no_overwrite(void)
{
    char path[256];
    char temp_path[256];
    unsigned char first_file[OC_CREDSTORE_FILE_BYTES + 1U];
    unsigned char second_file[OC_CREDSTORE_FILE_BYTES + 1U];
    size_t first_length;
    size_t second_length;
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "pairing.cred");
    test_path(temp_path, "pairing.cred.tmp");
    expect_true(oc_credential_set(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "credential populates from strings");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) ==
        OC_CREDSTORE_NOT_FOUND, "missing file reports not found");
    expect_true(oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "first save creates the credential file");
    expect_true(!path_openable(temp_path), "no temp file remains after create");
    expect_true(read_raw(path, first_file, sizeof(first_file), &first_length) == 0 &&
        first_length == (size_t)OC_CREDSTORE_FILE_BYTES,
        "credential file has the exact record size");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK,
        "stored credential loads back");
    expect_true(strcmp(loaded.gateway_id, TEST_GATEWAY) == 0 &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0 &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP,
        "loaded credential round-trips all fields");
    /* The credential is bound to its exact gateway identity. */
    expect_true(oc_credstore_load(path, TEST_OTHER_GATEWAY, &loaded) ==
        OC_CREDSTORE_GATEWAY_MISMATCH, "different gateway identity is refused");
    expect_true(loaded.token[0] == '\0' && loaded.gateway_id[0] == '\0',
        "mismatch load wipes the output credential");
    /* A second save must never replace the stored pairing. */
    expect_true(oc_credstore_save(path, &credential) == OC_CREDSTORE_EXISTS,
        "save refuses to overwrite an existing credential");
    expect_true(read_raw(path, second_file, sizeof(second_file), &second_length) == 0 &&
        second_length == first_length &&
        memcmp(first_file, second_file, first_length) == 0,
        "refused save leaves the file byte-identical");
    expect_true(!path_openable(temp_path), "refused save leaves no temp file");
    oc_credential_wipe(&credential);
    expect_true(credential.token[0] == '\0' && credential.gateway_id[0] == '\0' &&
        credential.token_kind == 0U, "credential wipe clears all fields");
    oc_credential_wipe(&loaded);
    remove(path);
}

static void expect_corrupt(const unsigned char *record, size_t length, const char *name)
{
    char path[256];
    oc_credential loaded;
    test_path(path, "mutated.cred");
    expect_true(write_raw(path, record, length) == 0, "corruption fixture writes");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) ==
        OC_CREDSTORE_CORRUPT, name);
    remove(path);
}

static void test_tamper_truncation_trailing(void)
{
    char path[256];
    unsigned char valid[OC_CREDSTORE_FILE_BYTES];
    unsigned char mutated[OC_CREDSTORE_FILE_BYTES + 1U];
    size_t length;
    oc_credential credential;
    oc_credential loaded;
    expect_true(oc_credential_set(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "tamper fixture credential populates");
    test_path(path, "valid.cred");
    expect_true(oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "valid fixture saves");
    expect_true(read_raw(path, valid, sizeof(valid), &length) == 0 &&
        length == (size_t)OC_CREDSTORE_FILE_BYTES, "valid fixture reads back");
    remove(path);

    memcpy(mutated, valid, sizeof(valid));
    mutated[0] ^= 0x01U;
    expect_corrupt(mutated, sizeof(valid), "wrong magic is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[4] = 0x02U;
    expect_corrupt(mutated, sizeof(valid), "unknown version is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[5] = 0x07U;
    expect_corrupt(mutated, sizeof(valid), "unknown token kind is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[6] = 0x00U;
    expect_corrupt(mutated, sizeof(valid), "zero gateway length is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[7] = 0xffU;
    expect_corrupt(mutated, sizeof(valid), "oversize token length is corrupt");

    /* Flip one token byte inside the declared length. */
    memcpy(mutated, valid, sizeof(valid));
    mutated[136] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped token byte fails the checksum");

    /* Flip one gateway id byte inside the declared length. */
    memcpy(mutated, valid, sizeof(valid));
    mutated[8] ^= 0x01U;
    expect_corrupt(mutated, sizeof(valid), "flipped gateway byte fails the checksum");

    memcpy(mutated, valid, sizeof(valid));
    mutated[OC_CREDSTORE_FILE_BYTES - 1U] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped checksum byte is corrupt");

    /* Nonzero padding behind the token breaks canonical form even though the
       checksum region could be recomputed around it. */
    memcpy(mutated, valid, sizeof(valid));
    mutated[136U + (unsigned int)strlen(TEST_BOOTSTRAP_TOKEN)] = 0x20U;
    expect_corrupt(mutated, sizeof(valid), "nonzero token padding is corrupt");

    expect_corrupt(valid, sizeof(valid) - 1U, "truncated record is corrupt");
    expect_corrupt(valid, 1U, "single-byte file is corrupt");
    expect_corrupt(valid, 0U, "empty file is corrupt");

    memcpy(mutated, valid, sizeof(valid));
    mutated[OC_CREDSTORE_FILE_BYTES] = 0x00U;
    expect_corrupt(mutated, sizeof(mutated), "trailing byte is corrupt");

    /* A tampered record must also never promote. */
    test_path(path, "mutated2.cred");
    memcpy(mutated, valid, sizeof(valid));
    mutated[136] ^= 0x01U;
    expect_true(write_raw(path, mutated, sizeof(valid)) == 0,
        "corrupt promote fixture writes");
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_CORRUPT, "promote refuses a corrupt record");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) ==
        OC_CREDSTORE_CORRUPT, "corrupt record stays corrupt after promote attempt");
    remove(path);
    oc_credential_wipe(&credential);
}

static void test_bootstrap_to_device_transition(void)
{
    char path[256];
    char temp_path[256];
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "transition.cred");
    test_path(temp_path, "transition.cred.tmp");
    expect_true(oc_credential_set(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "transition fixture credential populates");
    /* Promote without a stored pairing fails cleanly. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_NOT_FOUND, "promote without a stored pairing is refused");
    expect_true(oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "bootstrap credential saves");
    /* Promotion is bound to the same exact gateway identity. */
    expect_true(oc_credstore_promote(path, TEST_OTHER_GATEWAY, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_GATEWAY_MISMATCH, "promote for a different gateway is refused");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0,
        "refused promote leaves the bootstrap record intact");
    /* The sanctioned transition replaces bootstrap with the device token. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_OK, "bootstrap promotes to device token");
    expect_true(!path_openable(temp_path), "no temp file remains after promote");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0 &&
        strcmp(loaded.gateway_id, TEST_GATEWAY) == 0,
        "promoted record holds the device token for the same gateway");
    /* The transition happens exactly once. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, "another-token") ==
        OC_CREDSTORE_STATE_INVALID, "a device record cannot promote again");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "refused re-promotion leaves the device token intact");
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
    remove(path);
}

static void test_rebind_after_address_change(void)
{
    char path[256];
    char old_path[256];
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "rebind.cred");
    test_path(old_path, "rebind.cred.old");
    expect_true(oc_credstore_rebind_bootstrap(path, TEST_OTHER_GATEWAY, TEST_BOOTSTRAP_TOKEN) ==
        OC_CREDSTORE_NOT_FOUND, "rebind without a stored pairing is refused");
    expect_true(oc_credential_set(&credential, TEST_GATEWAY, TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "device record for the old address saves");
    /* Same gateway: nothing to rebind, the device token stays. */
    expect_true(oc_credstore_rebind_bootstrap(path, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN) ==
        OC_CREDSTORE_STATE_INVALID, "rebind for the same gateway is refused");
    expect_true(!path_openable(old_path), "refused rebind keeps no .old copy");
    /* New address: bootstrap record for it, the old record kept as .old. */
    expect_true(oc_credstore_rebind_bootstrap(path, TEST_OTHER_GATEWAY, TEST_BOOTSTRAP_TOKEN) ==
        OC_CREDSTORE_OK, "rebind after an address change succeeds");
    expect_true(oc_credstore_load(path, TEST_OTHER_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0,
        "rebound record holds the bootstrap token for the new gateway");
    expect_true(oc_credstore_load(old_path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "old device record survives as .old");
    /* A second change replaces the earlier .old copy. */
    expect_true(oc_credstore_rebind_bootstrap(path, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN) ==
        OC_CREDSTORE_OK, "rebind back to the first address succeeds");
    expect_true(oc_credstore_load(old_path, TEST_OTHER_GATEWAY, &loaded) == OC_CREDSTORE_OK,
        "the newer previous record replaced .old");
    expect_true(oc_credstore_rebind_bootstrap(path, TEST_OTHER_GATEWAY, "") ==
        OC_CREDSTORE_INVALID_ARGUMENT, "empty bootstrap token is refused");
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
    remove(path);
    remove(old_path);
}

static void test_invalid_arguments(void)
{
    char long_path[OC_CREDSTORE_PATH_CAPACITY + 8U];
    char long_gateway[OC_CREDSTORE_GATEWAY_ID_CAPACITY + 8U];
    char long_token[OC_CREDSTORE_TOKEN_CAPACITY + 8U];
    oc_credential credential;
    oc_credential loaded;
    unsigned int i;
    expect_true(oc_credential_set(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "argument fixture credential populates");
    expect_true(oc_credential_set(NULL, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, NULL, TEST_BOOTSTRAP_TOKEN,
            OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, "", TEST_BOOTSTRAP_TOKEN,
            OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, TEST_GATEWAY, NULL,
            OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, TEST_GATEWAY, "",
            OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
            0x09U) == OC_CREDSTORE_INVALID_ARGUMENT,
        "credential set rejects NULL, empty, and unknown-kind arguments");
    for (i = 0U; i < sizeof(long_gateway) - 1U; i++) long_gateway[i] = 'g';
    long_gateway[sizeof(long_gateway) - 1U] = '\0';
    for (i = 0U; i < sizeof(long_token) - 1U; i++) long_token[i] = 't';
    long_token[sizeof(long_token) - 1U] = '\0';
    expect_true(oc_credential_set(&credential, long_gateway, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, TEST_GATEWAY, long_token,
            OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_INVALID_ARGUMENT,
        "credential set rejects oversize strings");
    expect_true(oc_credstore_load(NULL, TEST_GATEWAY, &loaded) ==
        OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_load("x", NULL, &loaded) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_load("x", TEST_GATEWAY, NULL) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_load("", TEST_GATEWAY, &loaded) == OC_CREDSTORE_INVALID_ARGUMENT,
        "load rejects NULL and empty arguments");
    expect_true(oc_credstore_save(NULL, &credential) ==
        OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_save("x", NULL) == OC_CREDSTORE_INVALID_ARGUMENT,
        "save rejects NULL arguments");
    expect_true(oc_credstore_promote(NULL, TEST_GATEWAY, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", NULL, TEST_DEVICE_TOKEN) ==
            OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", TEST_GATEWAY, NULL) ==
            OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", TEST_GATEWAY, "") ==
            OC_CREDSTORE_INVALID_ARGUMENT,
        "promote rejects NULL and empty arguments");
    for (i = 0U; i < sizeof(long_path) - 1U; i++) long_path[i] = 'a';
    long_path[sizeof(long_path) - 1U] = '\0';
    expect_true(oc_credstore_save(long_path, &credential) ==
        OC_CREDSTORE_INVALID_ARGUMENT,
        "save rejects a path without room for the temp suffix");
    /* Exactly at the limit there is no room left for ".tmp". */
    long_path[OC_CREDSTORE_PATH_CAPACITY - 1U] = '\0';
    expect_true(oc_credstore_save(long_path, &credential) ==
        OC_CREDSTORE_INVALID_ARGUMENT, "save rejects a maximum-length path");
    oc_credential_wipe(&credential);
}

#if OC_TEST_HOST
static void test_host_filesystem_failures(void)
{
    char target[256];
    char temp_path[256];
    char dir_target[256];
    oc_credential credential;
    oc_credential loaded;
    expect_true(oc_credential_set(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "host fixture credential populates");
    /* A directory squatting on the temp path makes temp creation fail. */
    test_path(target, "blocked.cred");
    test_path(temp_path, "blocked.cred.tmp");
    expect_true(mkdir(temp_path, 0700) == 0, "temp-path directory fixture creates");
    expect_true(oc_credstore_save(target, &credential) == OC_CREDSTORE_IO_ERROR,
        "unwritable temp path reports io error");
    expect_true(oc_credstore_load(target, TEST_GATEWAY, &loaded) ==
        OC_CREDSTORE_NOT_FOUND, "failed temp write creates no target");
    expect_true(rmdir(temp_path) == 0, "temp-path directory fixture is untouched");
    /* A directory at the target path is an existing, non-replaceable entry. */
    test_path(dir_target, "dir-target.cred");
    expect_true(mkdir(dir_target, 0700) == 0, "target directory fixture creates");
    expect_true(oc_credstore_save(dir_target, &credential) == OC_CREDSTORE_EXISTS,
        "directory at target is treated as existing");
    expect_true(rmdir(dir_target) == 0, "target directory fixture is untouched");
    oc_credential_wipe(&credential);
}
#endif

int main(void)
{
    if (test_prefix_setup() != 0) {
        fprintf(stderr, "FAIL: could not create test directory\n");
        return 1;
    }
    test_create_load_no_overwrite();
    test_tamper_truncation_trailing();
    test_bootstrap_to_device_transition();
    test_rebind_after_address_change();
    test_invalid_arguments();
#if OC_TEST_HOST
    test_host_filesystem_failures();
#endif
    test_prefix_teardown();
    if (failures != 0) {
        fprintf(stderr, "%d credstore test failure(s)\n", failures);
        return 1;
    }
    printf("credstore tests passed\n");
    return 0;
}
