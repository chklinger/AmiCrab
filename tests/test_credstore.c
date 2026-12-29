#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_sha256.h"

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
#define TEST_TRANSPORT "ws"
#define TEST_PIN "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
#define TEST_TLS "wss:" TEST_PIN
#define TEST_TLS_OTHER "wss:1123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"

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
    strcat(test_prefix, "oc-credstore-XXXXXX");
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

/* A credential as every writer makes it: bound to its transport. */
static oc_credstore_result set_bound(oc_credential *credential, const char *gateway_id,
    const char *token, unsigned char kind)
{
    oc_credstore_result result;
    result = oc_credential_set(credential, gateway_id, token, kind);
    if (result != OC_CREDSTORE_OK) return result;
    return oc_credential_set_transport(credential, TEST_TRANSPORT);
}

/* The record of a pairing that authenticated (oc_credstore_install). */
static oc_credstore_result install_as(const char *path, const char *gateway_id,
    const char *transport, const char *token, unsigned char kind)
{
    oc_credential credential;
    oc_credstore_result result;
    result = oc_credential_set(&credential, gateway_id, token, kind);
    if (result == OC_CREDSTORE_OK) result = oc_credential_set_transport(&credential, transport);
    if (result == OC_CREDSTORE_OK) result = oc_credstore_install(path, &credential);
    oc_credential_wipe(&credential);
    return result;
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
    expect_true(set_bound(&credential, TEST_GATEWAY,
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
    expect_true(set_bound(&credential, TEST_GATEWAY,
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
    mutated[4] = 0x03U;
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
    mutated[140] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped token byte fails the checksum");

    /* Flip one gateway id byte inside the declared length. */
    memcpy(mutated, valid, sizeof(valid));
    mutated[12] ^= 0x01U;
    expect_corrupt(mutated, sizeof(valid), "flipped gateway byte fails the checksum");

    memcpy(mutated, valid, sizeof(valid));
    mutated[OC_CREDSTORE_FILE_BYTES - 1U] ^= 0x80U;
    expect_corrupt(mutated, sizeof(valid), "flipped checksum byte is corrupt");

    /* Nonzero padding behind the token breaks canonical form even though the
       checksum region could be recomputed around it. */
    memcpy(mutated, valid, sizeof(valid));
    mutated[140U + (unsigned int)strlen(TEST_BOOTSTRAP_TOKEN)] = 0x20U;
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
    mutated[140] ^= 0x01U;
    expect_true(write_raw(path, mutated, sizeof(valid)) == 0,
        "corrupt promote fixture writes");
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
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
    expect_true(set_bound(&credential, TEST_GATEWAY,
        TEST_BOOTSTRAP_TOKEN, OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK,
        "transition fixture credential populates");
    /* Promote without a stored pairing fails cleanly. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_NOT_FOUND, "promote without a stored pairing is refused");
    expect_true(oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "bootstrap credential saves");
    /* Promotion is bound to the same exact gateway identity. */
    expect_true(oc_credstore_promote(path, TEST_OTHER_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_GATEWAY_MISMATCH, "promote for a different gateway is refused");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0,
        "refused promote leaves the bootstrap record intact");
    /* The sanctioned transition replaces bootstrap with the device token. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_OK, "bootstrap promotes to device token");
    expect_true(!path_openable(temp_path), "no temp file remains after promote");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0 &&
        strcmp(loaded.gateway_id, TEST_GATEWAY) == 0,
        "promoted record holds the device token for the same gateway");
    /* The transition happens exactly once. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, "another-token") ==
        OC_CREDSTORE_STATE_INVALID, "a device record cannot promote again");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "refused re-promotion leaves the device token intact");
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
    remove(path);
}

/* A record as AmiCrab wrote it before the transport was part of it. */
static void make_v1(unsigned char record[OC_CREDSTORE_FILE_BYTES_V1], const char *gateway,
    const char *token, unsigned char kind)
{
    memset(record, 0, OC_CREDSTORE_FILE_BYTES_V1);
    memcpy(record, "OCCR", 4U);
    record[4] = 0x01U;
    record[5] = kind;
    record[6] = (unsigned char)strlen(gateway);
    record[7] = (unsigned char)strlen(token);
    memcpy(record + 8, gateway, strlen(gateway));
    memcpy(record + 136, token, strlen(token));
    oc_sha256_digest(record, 328U, record + 328);
}

/* The record a transport v2 writer makes, with transport bytes as given. */
static void make_v2(unsigned char record[OC_CREDSTORE_FILE_BYTES], const char *transport)
{
    memset(record, 0, OC_CREDSTORE_FILE_BYTES);
    memcpy(record, "OCCR", 4U);
    record[4] = 0x02U;
    record[5] = OC_CREDSTORE_TOKEN_DEVICE;
    record[6] = (unsigned char)strlen(TEST_GATEWAY);
    record[7] = (unsigned char)strlen(TEST_DEVICE_TOKEN);
    record[8] = (unsigned char)strlen(transport);
    memcpy(record + 12, TEST_GATEWAY, strlen(TEST_GATEWAY));
    memcpy(record + 140, TEST_DEVICE_TOKEN, strlen(TEST_DEVICE_TOKEN));
    memcpy(record + 332, transport, strlen(transport));
    oc_sha256_digest(record, 400U, record + 400);
}

static int same_file(const char *path, const unsigned char *data, size_t length)
{
    unsigned char now[OC_CREDSTORE_FILE_BYTES + 8U];
    size_t got;
    return read_raw(path, now, sizeof(now), &got) == 0 && got == length &&
        memcmp(now, data, length) == 0;
}

/* Critical #5: the transport is part of the credential generation. */
static void test_transport_binding(void)
{
    char path[256];
    char old_path[256];
    char temp_path[256];
    unsigned char v1[OC_CREDSTORE_FILE_BYTES_V1];
    unsigned char v2[OC_CREDSTORE_FILE_BYTES];
    unsigned char before[OC_CREDSTORE_FILE_BYTES + 8U];
    size_t before_length;
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "bound.cred");
    test_path(old_path, "bound.cred.old");
    test_path(temp_path, "bound.cred.tmp");
    expect_true(oc_credstore_transport_valid("ws") && oc_credstore_transport_valid(TEST_TLS) &&
        !oc_credstore_transport_valid("wss") && !oc_credstore_transport_valid("") &&
        !oc_credstore_transport_valid(NULL) && !oc_credstore_transport_valid("WS") &&
        !oc_credstore_transport_valid("wss:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") &&
        !oc_credstore_transport_valid(TEST_TLS "0"), "transport forms");
    /* No unbound record is ever written. */
    expect_true(oc_credential_set(&credential, TEST_GATEWAY, TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_INVALID_ARGUMENT &&
        !path_openable(path) && !path_openable(temp_path), "save needs a transport");
    expect_true(oc_credential_set_transport(&credential, "wss") ==
        OC_CREDSTORE_INVALID_ARGUMENT, "invalid transport refused");
    /* Paired over WSS with one pin: only exactly that is accepted. */
    expect_true(oc_credential_set_transport(&credential, TEST_TLS) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK, "wss record saves");
    expect_true(read_raw(path, before, sizeof(before), &before_length) == 0 &&
        before_length == OC_CREDSTORE_FILE_BYTES, "v2 record size");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TLS, &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.transport, TEST_TLS) == 0 && strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "same transport loads");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_TRANSPORT_MISMATCH && loaded.token[0] == '\0', "wss record refused over ws");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TLS_OTHER, &loaded) ==
        OC_CREDSTORE_TRANSPORT_MISMATCH, "another pin refused");
    expect_true(oc_credstore_load_for(path, TEST_OTHER_GATEWAY, TEST_TLS, &loaded) ==
        OC_CREDSTORE_GATEWAY_MISMATCH, "another gateway refused");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "wss", &loaded) ==
        OC_CREDSTORE_INVALID_ARGUMENT, "invalid expected transport refused");
    /* Refused uses change nothing; promote and rotate need it too. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, "ws", "x") ==
        OC_CREDSTORE_TRANSPORT_MISMATCH &&
        oc_credstore_rotate(path, TEST_GATEWAY, "ws", TEST_DEVICE_TOKEN, "x") ==
        OC_CREDSTORE_TRANSPORT_MISMATCH, "promote/rotate over another transport refused");
    expect_true(same_file(path, before, before_length), "refused uses leave the record");
    expect_true(oc_credstore_bound_to(path, TEST_TLS) && !oc_credstore_bound_to(path, "ws") &&
        !oc_credstore_bound_to(old_path, TEST_TLS), "bound_to");
    /* Switching to ws, the token typed for it authenticated: one new
     * record. */
    expect_true(install_as(path, TEST_GATEWAY, "ws", TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK, "install for the new transport");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0, "new generation: ws, bootstrap");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TLS, &loaded) ==
        OC_CREDSTORE_TRANSPORT_MISMATCH, "old transport no longer reaches the new token");
    expect_true(same_file(old_path, before, before_length), "old generation kept as .old");
    expect_true(oc_credstore_load_for(old_path, TEST_GATEWAY, TEST_TLS, &loaded) ==
        OC_CREDSTORE_OK && strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        ".old keeps its own transport");
    /* Promotion keeps the generation's transport. */
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, "ws", "device-ws") == OC_CREDSTORE_OK &&
        oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.token, "device-ws") == 0, "promoted over ws stays ws");
    remove(path);
    remove(old_path);

    /* An earlier version's record: transport unknown, never used, not
     * adopted, not changed; a token typed for this connection re-pairs. */
    make_v1(v1, TEST_GATEWAY, TEST_DEVICE_TOKEN, OC_CREDSTORE_TOKEN_DEVICE);
    expect_true(write_raw(path, v1, sizeof(v1)) == 0, "v1 fixture");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.transport[0] == '\0' && strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "v1 still reads, without transport");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_TRANSPORT_UNKNOWN && loaded.token[0] == '\0', "v1 refused over ws");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TLS, &loaded) ==
        OC_CREDSTORE_TRANSPORT_UNKNOWN, "v1 refused over wss");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_TRANSPORT_UNKNOWN, "and again: no first-use adoption");
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, "ws", "x") ==
        OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        oc_credstore_rotate(path, TEST_GATEWAY, "ws", TEST_DEVICE_TOKEN, "x") ==
        OC_CREDSTORE_TRANSPORT_UNKNOWN && !oc_credstore_bound_to(path, "ws"),
        "v1 never promoted, rotated or bound");
    expect_true(same_file(path, v1, sizeof(v1)), "v1 left exactly as it was");
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_EXISTS, "v1 never overwritten by save");
    expect_true(install_as(path, TEST_GATEWAY, "ws", TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_OK && same_file(old_path, v1, sizeof(v1)),
        "explicit new token re-pairs once accepted; v1 kept as .old");
    remove(path);
    remove(old_path);

#if OC_TEST_HOST
    /* A failure between the steps of a rebind (the new record cannot be
     * written): the previous generation is back, with its own transport;
     * the new transport reaches nothing. */
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credential_set_transport(&credential, TEST_TLS) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK, "wss record for the fault");
    expect_true(read_raw(path, before, sizeof(before), &before_length) == 0, "fault fixture read");
    expect_true(mkdir(temp_path, 0700) == 0, "temp blocked");
    expect_true(install_as(path, TEST_GATEWAY, "ws", TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_IO_ERROR, "install fails at the new record");
    expect_true(rmdir(temp_path) == 0, "temp unblocked");
    expect_true(same_file(path, before, before_length), "previous generation restored");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_TRANSPORT_MISMATCH, "new transport reaches no token");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TLS, &loaded) == OC_CREDSTORE_OK,
        "switching back works");
    /* Interrupted after the old record was moved aside (power loss): no
     * record at all, so no token of either generation is used; the next
     * pairing writes a new bound record, .old stays. */
    expect_true(rename(path, old_path) == 0, "simulated interruption");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) ==
        OC_CREDSTORE_NOT_FOUND, "nothing to use after the interruption");
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK &&
        oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) == OC_CREDSTORE_OK &&
        same_file(old_path, before, before_length), "restart pairs anew, .old untouched");
    remove(path);
    remove(old_path);
#endif

    /* Damaged transports in a v2 record are corrupt, never a transport. */
    make_v2(v2, "ws");
    expect_true(write_raw(path, v2, sizeof(v2)) == 0 &&
        oc_credstore_load_for(path, TEST_GATEWAY, "ws", &loaded) == OC_CREDSTORE_OK,
        "hand-made v2 loads");
    make_v2(v2, "wss");
    expect_corrupt(v2, sizeof(v2), "invalid transport with valid checksum is corrupt");
    make_v2(v2, "ws");
    v2[8] = 0U;
    oc_sha256_digest(v2, 400U, v2 + 400);
    expect_corrupt(v2, sizeof(v2), "zero transport length is corrupt");
    make_v2(v2, "ws");
    v2[9] = 1U;
    oc_sha256_digest(v2, 400U, v2 + 400);
    expect_corrupt(v2, sizeof(v2), "nonzero reserved byte is corrupt");
    make_v2(v2, "ws");
    v2[334] = 'x';
    oc_sha256_digest(v2, 400U, v2 + 400);
    expect_corrupt(v2, sizeof(v2), "nonzero transport padding is corrupt");
    make_v2(v2, "ws");
    v2[332] ^= 0x01U;
    expect_corrupt(v2, sizeof(v2), "flipped transport byte fails the checksum");
    make_v2(v2, "ws");
    v2[4] = 0x01U;
    oc_sha256_digest(v2, 400U, v2 + 400);
    expect_corrupt(v2, sizeof(v2), "v1 header in a v2-sized file is corrupt");
    make_v1(v1, TEST_GATEWAY, TEST_DEVICE_TOKEN, OC_CREDSTORE_TOKEN_DEVICE);
    v1[4] = 0x02U;
    oc_sha256_digest(v1, 328U, v1 + 328);
    expect_corrupt(v1, sizeof(v1), "v2 header in a v1-sized file is corrupt");
    remove(path);
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
}

/*
 * Review #4/#5 failure sequence, as chat and node run it
 * (oc_credstore_pairing_for, install only after authentication): the start
 * token T for X is used, but removing it fails (repeatedly); Y is paired
 * with U; going back to X finds the spent T again. It must not displace
 * Y's working record - not on retry, not after a restart, not after an
 * abort between login and install.
 */
#define SIM_PENDING 4

typedef struct sim_pending {
    const char *transport;
    char token[32];
} sim_pending;

typedef struct sim_world {
    /* Tokens the Gateway still accepts as start tokens. */
    char valid[4][32];
    sim_pending pending[SIM_PENDING];
    int consume_fails;
    int abort_before_install;
    int logins;
} sim_world;

static int sim_accept(sim_world *world, const char *token)
{
    unsigned int i;
    world->logins++;
    for (i = 0U; i < 4U; i++)
        if (world->valid[i][0] != '\0' && strcmp(world->valid[i], token) == 0) {
            world->valid[i][0] = '\0'; /* one-shot */
            return 1;
        }
    return 0;
}

static const char *sim_find(sim_world *world, const char *transport)
{
    unsigned int i;
    for (i = 0U; i < SIM_PENDING; i++)
        if (world->pending[i].transport != NULL && world->pending[i].token[0] != '\0' &&
            strcmp(world->pending[i].transport, transport) == 0)
            return world->pending[i].token;
    return NULL;
}

static void sim_consume(sim_world *world, const char *transport, const char *token)
{
    unsigned int i;
    if (world->consume_fails) return;
    for (i = 0U; i < SIM_PENDING; i++)
        if (world->pending[i].transport != NULL &&
            strcmp(world->pending[i].transport, transport) == 0 &&
            strcmp(world->pending[i].token, token) == 0)
            world->pending[i].token[0] = '\0';
}

/* One connection: 1 authenticated, 0 not. Device tokens are "dev-" token. */
static int sim_connect(sim_world *world, const char *path, const char *transport)
{
    oc_credential credential;
    char device[40];
    const char *pending;
    int ok;
    ok = 0;
    switch (oc_credstore_pairing_for(oc_credstore_load_for(path, TEST_GATEWAY, transport,
                &credential))) {
    case OC_CREDSTORE_USE_RECORD:
        ok = credential.token_kind == OC_CREDSTORE_TOKEN_DEVICE;
        break;
    case OC_CREDSTORE_PEND_BOUND:
    case OC_CREDSTORE_PEND_ANY:
        pending = sim_find(world, transport);
        if (pending == NULL || !sim_accept(world, pending)) break;
        if (world->abort_before_install) break;
        strcpy(device, "dev-");
        strcat(device, pending);
        if (install_as(path, TEST_GATEWAY, transport, device, OC_CREDSTORE_TOKEN_DEVICE) !=
            OC_CREDSTORE_OK)
            break;
        sim_consume(world, transport, pending);
        ok = 1;
        break;
    default:
        break;
    }
    oc_credential_wipe(&credential);
    return ok;
}

static int record_is(const char *path, const char *transport, const char *token)
{
    oc_credential loaded;
    int same;
    same = oc_credstore_load_for(path, TEST_GATEWAY, transport, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE && strcmp(loaded.token, token) == 0;
    oc_credential_wipe(&loaded);
    return same;
}

static void test_spent_token_never_displaces(void)
{
    char path[256];
    char old_path[256];
    sim_world world;
    unsigned int round;
    test_path(path, "sequence.cred");
    test_path(old_path, "sequence.cred.old");
    remove(path);
    remove(old_path);
    memset(&world, 0, sizeof(world));
    strcpy(world.valid[0], "T");
    strcpy(world.valid[1], "U");
    world.pending[0].transport = "ws";
    strcpy(world.pending[0].token, "T");
    world.pending[1].transport = TEST_TLS;
    strcpy(world.pending[1].token, "U");
    /* X pairs with T; removing T fails, now and every time after. */
    world.consume_fails = 1;
    expect_true(sim_connect(&world, path, "ws") && record_is(path, "ws", "dev-T"),
        "X paired with T");
    expect_true(sim_find(&world, "ws") != NULL, "T left behind");
    /* Y pairs with U (its removal fails too). */
    expect_true(sim_connect(&world, path, TEST_TLS) && record_is(path, TEST_TLS, "dev-U"),
        "Y paired with U");
    /* Back to X, again and again (retries, restarts): T is spent, the
     * Gateway refuses it, Y's record stays. */
    for (round = 0U; round < 5U; round++) {
        expect_true(!sim_connect(&world, path, "ws"), "spent T refused");
        expect_true(record_is(path, TEST_TLS, "dev-U"), "Y record never displaced");
        expect_true(path_openable(old_path), "previous generation still kept as .old");
    }
    expect_true(sim_connect(&world, path, TEST_TLS), "switching back to Y works");
    /* Abort between an accepted login and the install: nothing changed;
     * the next start installs once the (new) token is accepted. */
    strcpy(world.valid[2], "V");
    strcpy(world.pending[0].token, "V");
    world.consume_fails = 0;
    world.abort_before_install = 1;
    expect_true(!sim_connect(&world, path, "ws") && record_is(path, TEST_TLS, "dev-U"),
        "abort before install changes nothing");
    world.abort_before_install = 0;
    strcpy(world.valid[2], "V2");
    strcpy(world.pending[0].token, "V2");
    expect_true(sim_connect(&world, path, "ws") && record_is(path, "ws", "dev-V2") &&
        sim_find(&world, "ws") == NULL, "a token that authenticates re-pairs and is spent");
    expect_true(oc_credstore_load_for(old_path, TEST_GATEWAY, TEST_TLS, NULL) ==
        OC_CREDSTORE_INVALID_ARGUMENT, "argument check");
    remove(path);
    remove(old_path);
    /* The rule itself. */
    expect_true(oc_credstore_pairing_for(OC_CREDSTORE_OK) == OC_CREDSTORE_USE_RECORD &&
        oc_credstore_pairing_for(OC_CREDSTORE_GATEWAY_MISMATCH) == OC_CREDSTORE_PEND_BOUND &&
        oc_credstore_pairing_for(OC_CREDSTORE_TRANSPORT_MISMATCH) == OC_CREDSTORE_PEND_BOUND &&
        oc_credstore_pairing_for(OC_CREDSTORE_TRANSPORT_UNKNOWN) == OC_CREDSTORE_PEND_BOUND &&
        oc_credstore_pairing_for(OC_CREDSTORE_NOT_FOUND) == OC_CREDSTORE_PEND_ANY &&
        oc_credstore_pairing_for(OC_CREDSTORE_CORRUPT) == OC_CREDSTORE_REFUSE &&
        oc_credstore_pairing_for(OC_CREDSTORE_IO_ERROR) == OC_CREDSTORE_REFUSE,
        "pairing rule");
}

static void test_rebind_after_address_change(void)
{
    char path[256];
    char old_path[256];
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "rebind.cred");
    test_path(old_path, "rebind.cred.old");
    /* No record yet: the authenticated pairing creates it. */
    expect_true(install_as(path, TEST_OTHER_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK && !path_openable(old_path),
        "install without a record creates it");
    remove(path);
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_DEVICE_TOKEN,
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "device record for the old address saves");
    /* New address: its record, the old one kept as .old. */
    expect_true(install_as(path, TEST_OTHER_GATEWAY, TEST_TRANSPORT, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK, "install after an address change");
    expect_true(oc_credstore_load(path, TEST_OTHER_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        strcmp(loaded.token, TEST_BOOTSTRAP_TOKEN) == 0,
        "installed record holds the new pairing");
    expect_true(oc_credstore_load(old_path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0,
        "old device record survives as .old");
    /* A second change replaces the earlier .old copy. */
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK, "install back to the first address");
    expect_true(oc_credstore_load(old_path, TEST_OTHER_GATEWAY, &loaded) == OC_CREDSTORE_OK,
        "the newer previous record replaced .old");
    /* Invalid records are never installed; damaged files never replaced. */
    expect_true(oc_credstore_install(path, NULL) == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credential_set(&credential, TEST_GATEWAY, TEST_DEVICE_TOKEN,
            OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        oc_credstore_install(path, &credential) == OC_CREDSTORE_INVALID_ARGUMENT,
        "install refuses an unbound credential");
    {
        unsigned char junk[16];
        memset(junk, 'x', sizeof(junk));
        remove(path);
        expect_true(write_raw(path, junk, sizeof(junk)) == 0 &&
            install_as(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN,
                OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_CORRUPT &&
            same_file(path, junk, sizeof(junk)), "a damaged file is never replaced");
    }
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
    expect_true(set_bound(&credential, TEST_GATEWAY,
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
    expect_true(oc_credstore_promote(NULL, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", NULL, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
            OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", TEST_GATEWAY, TEST_TRANSPORT, NULL) ==
            OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_promote("x", TEST_GATEWAY, TEST_TRANSPORT, "") ==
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
    expect_true(set_bound(&credential, TEST_GATEWAY,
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

#if OC_TEST_HOST
/* Review of #49 (POSIX): only ENOENT is missing. A record that exists but
   cannot be read is never overwritten by a restore or a save, and is
   IO_ERROR, so no pairing proceeds as if nothing were stored. */
static void test_host_unreadable_record(void)
{
    char path[256];
    char backup_path[256];
    unsigned char before[OC_CREDSTORE_FILE_BYTES + 1U];
    unsigned char after[OC_CREDSTORE_FILE_BYTES + 1U];
    size_t before_length;
    size_t after_length;
    oc_credential credential;
    oc_credential loaded;
    oc_credstore_snapshot snapshot;
    if (geteuid() == 0) return; /* root reads mode 000 files */
    test_path(path, "unreadable.cred");
    test_path(backup_path, "unreadable.cred.bak");
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "older-device",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        read_raw(path, after, sizeof(after), &after_length) == 0 &&
        oc_credstore_forget(path) == OC_CREDSTORE_OK &&
        install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "newer-device",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        write_raw(backup_path, after, after_length) == 0 &&
        read_raw(path, before, sizeof(before), &before_length) == 0,
        "unreadable fixture: newer record, older backup");
    expect_true(chmod(path, 0) == 0, "record made unreadable");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_IO_ERROR,
        "an unreadable record is io error, not missing");
    oc_credstore_snapshot_take(path, &snapshot);
    expect_true(snapshot.state == OC_CREDSTORE_SNAPSHOT_UNKNOWN, "its snapshot is unknown");
    expect_true(set_bound(&credential, TEST_GATEWAY, "intruder", OC_CREDSTORE_TOKEN_DEVICE) ==
        OC_CREDSTORE_OK && oc_credstore_save(path, &credential) == OC_CREDSTORE_EXISTS &&
        oc_credstore_install(path, &credential) == OC_CREDSTORE_IO_ERROR,
        "save and install never replace an unreadable record");
    expect_true(chmod(path, 0600) == 0 &&
        read_raw(path, after, sizeof(after), &after_length) == 0 &&
        after_length == before_length && memcmp(before, after, before_length) == 0 &&
        path_openable(backup_path), "the unreadable record and its backup are untouched");
    /* A backup that cannot be read is no proof of absence either. */
    remove(path);
    expect_true(chmod(backup_path, 0) == 0 &&
        oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_IO_ERROR &&
        !path_openable(path), "an unreadable backup is io error, nothing restored");
    expect_true(chmod(backup_path, 0600) == 0 &&
        oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.token, "older-device") == 0 && !path_openable(backup_path),
        "readable again, the backup is restored by link, not left beside");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK, "fixture cleanup");
    test_path(path, "unreadable.cred.old");
    remove(path);
    memset(before, 0, sizeof(before));
    memset(after, 0, sizeof(after));
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
}
#endif

/* #49: an interrupted AmigaOS commit leaves the last committed record in
   ".bak"; it is restored, a stale one never blocks a promotion, an invalid
   one is never used, and an install leaves none that could be restored
   over the new pairing. Runs on both platforms; on AmigaOS the promotion
   goes through the ".bak" commit itself. */
static void test_backup_recovery(void)
{
    char path[256];
    char backup_path[256];
    char temp_path[256];
    oc_credential credential;
    oc_credential loaded;
    unsigned char record[OC_CREDSTORE_FILE_BYTES + 1U];
    size_t length;
    test_path(path, "recover.cred");
    test_path(backup_path, "recover.cred.bak");
    test_path(temp_path, "recover.cred.tmp");
    /* A stale ".bak" (an older valid generation) beside a valid record. */
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "older-bootstrap",
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        read_raw(path, record, sizeof(record), &length) == 0 &&
        length == (size_t)OC_CREDSTORE_FILE_BYTES &&
        write_raw(backup_path, record, length) == 0, "stale backup fixture writes");
    remove(path);
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK,
        "bootstrap record saves beside a stale backup");
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) ==
        OC_CREDSTORE_OK, "a stale backup does not block the promotion");
    expect_true(oc_credstore_load_for(path, TEST_GATEWAY, TEST_TRANSPORT, &loaded) ==
        OC_CREDSTORE_OK && loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0, "promoted past a stale backup");
    expect_true(!path_openable(temp_path), "no temp file after promoting past a backup");
#if !OC_TEST_HOST
    expect_true(!path_openable(backup_path), "the AmigaOS commit removed the stale backup");
#endif
    remove(backup_path);

    /* Interrupted between the two renames: the record is missing, ".bak"
       holds the committed one and ".tmp" the uncommitted one. */
    expect_true(rename(path, backup_path) == 0, "simulated interrupted commit");
    expect_true(read_raw(backup_path, record, sizeof(record), &length) == 0 &&
        write_raw(temp_path, record, length) == 0, "uncommitted temp fixture writes");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0, "load restores the committed backup");
    expect_true(path_openable(path) && !path_openable(backup_path),
        "the backup took the record's name again");
    remove(temp_path);
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN,
        "device-rotated") == OC_CREDSTORE_OK, "a restored record rotates again");

    /* The probe restores as well, and bound_to then sees the record. */
    expect_true(rename(path, backup_path) == 0, "second simulated interruption");
    expect_true(oc_credstore_bound_to(path, TEST_TRANSPORT) && path_openable(path) &&
        !path_openable(backup_path), "bound_to restores the backup");

    /* An invalid ".bak" is never used and left for inspection. */
    expect_true(rename(path, backup_path) == 0, "third simulated interruption");
    expect_true(read_raw(backup_path, record, sizeof(record), &length) == 0,
        "backup readable for damage");
    record[140] ^= 0x01U; /* first token byte of a version-2 record */
    expect_true(write_raw(backup_path, record, length) == 0, "damaged backup writes");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_NOT_FOUND &&
        !path_openable(path) && path_openable(backup_path),
        "a damaged backup is not restored");
    remove(backup_path);

    /* Install removes a stale ".bak": interrupted after it moved the record
       aside, nothing older comes back in place of the new pairing. */
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "generation-one",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        read_raw(path, record, sizeof(record), &length) == 0 &&
        write_raw(backup_path, record, length) == 0, "stale backup before install");
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "generation-two",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK && !path_openable(backup_path),
        "install removes a stale backup");
    remove(path);
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "no stale generation is restored after install");
    test_path(temp_path, "recover.cred.old");
    remove(temp_path);

    /* Review of #49: an explicit forget must not leave a .bak that the
       next read restores - also when only the .bak is left. */
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "forget-me",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK && rename(path, backup_path) == 0,
        "backup-only before forget");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !path_openable(path) &&
        !path_openable(backup_path), "forget removes a lone backup");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "a forgotten pairing is not restored");
    expect_true(install_as(path, TEST_GATEWAY, TEST_TRANSPORT, "forget-me-too",
        OC_CREDSTORE_TOKEN_DEVICE) == OC_CREDSTORE_OK &&
        read_raw(path, record, sizeof(record), &length) == 0 &&
        write_raw(backup_path, record, length) == 0 &&
        write_raw(temp_path, record, length) == 0, "record, backup and old before forget");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !path_openable(path) &&
        !path_openable(backup_path) && !path_openable(temp_path) &&
        oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_NOT_FOUND,
        "forget removes record, backup and old");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK, "forget of nothing is ok");
    memset(record, 0, sizeof(record));
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
}

/* 1.0.17: an approved scope upgrade replaces the device token, but only the
   exact token it was approved for (compare and swap). */
static void test_rotate_after_scope_upgrade(void)
{
    char path[256];
    char temp_path[256];
    oc_credential credential;
    oc_credential loaded;
    test_path(path, "rotate.cred");
    test_path(temp_path, "rotate.cred.tmp");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN, "device-new") ==
        OC_CREDSTORE_NOT_FOUND, "rotate without a record is refused");
    expect_true(set_bound(&credential, TEST_GATEWAY, TEST_BOOTSTRAP_TOKEN,
        OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        oc_credstore_save(path, &credential) == OC_CREDSTORE_OK, "bootstrap record for rotate");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_BOOTSTRAP_TOKEN, "device-new") ==
        OC_CREDSTORE_STATE_INVALID, "a bootstrap record is never rotated");
    expect_true(oc_credstore_promote(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN) == OC_CREDSTORE_OK,
        "promoted before rotate");
    expect_true(oc_credstore_rotate(path, TEST_OTHER_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN, "device-new") ==
        OC_CREDSTORE_GATEWAY_MISMATCH, "rotate for another gateway is refused");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, "device-stale", "device-new") ==
        OC_CREDSTORE_STATE_INVALID, "rotate of a token changed meanwhile is refused");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        strcmp(loaded.token, TEST_DEVICE_TOKEN) == 0, "refused rotate keeps the token");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, TEST_DEVICE_TOKEN, "device-after-upgrade") ==
        OC_CREDSTORE_OK, "rotate of the exact token succeeds");
    expect_true(!path_openable(temp_path), "no temp file after rotate");
    expect_true(oc_credstore_load(path, TEST_GATEWAY, &loaded) == OC_CREDSTORE_OK &&
        loaded.token_kind == OC_CREDSTORE_TOKEN_DEVICE &&
        strcmp(loaded.token, "device-after-upgrade") == 0, "rotated record holds the new token");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, "device-after-upgrade", "device-after-upgrade") ==
        OC_CREDSTORE_OK, "rotating to the same token is a no-op");
    expect_true(oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, NULL, "x") == OC_CREDSTORE_INVALID_ARGUMENT &&
        oc_credstore_rotate(path, TEST_GATEWAY, TEST_TRANSPORT, "device-after-upgrade", "") == OC_CREDSTORE_INVALID_ARGUMENT,
        "rotate rejects missing tokens");
    oc_credential_wipe(&credential);
    oc_credential_wipe(&loaded);
    remove(path);
}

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
    test_transport_binding();
    test_spent_token_never_displaces();
    test_rotate_after_scope_upgrade();
    test_backup_recovery();
    test_invalid_arguments();
#if OC_TEST_HOST
    test_host_filesystem_failures();
    test_host_unreadable_record();
#endif
    test_prefix_teardown();
    if (failures != 0) {
        fprintf(stderr, "%d credstore test failure(s)\n", failures);
        return 1;
    }
    printf("credstore tests passed\n");
    return 0;
}
