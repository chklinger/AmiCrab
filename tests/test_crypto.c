#include <stdio.h>
#include <string.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_sha256.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void digest_hex(const unsigned char digest[OC_SHA256_DIGEST_BYTES], char output[65])
{
    static const char hex[] = "0123456789abcdef";
    unsigned int i;
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        output[i * 2U] = hex[digest[i] >> 4];
        output[i * 2U + 1U] = hex[digest[i] & 0x0fU];
    }
    output[64] = '\0';
}

static void test_base64(void)
{
    char output[64];
    unsigned char binary[3];
    /* RFC 4648 test vectors, standard alphabet with padding. */
    expect_true(oc_base64_encode((const unsigned char *)"", 0U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "") == 0, "base64 encodes empty input");
    expect_true(oc_base64_encode((const unsigned char *)"f", 1U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "Zg==") == 0, "base64 encodes one byte with double padding");
    expect_true(oc_base64_encode((const unsigned char *)"fo", 2U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "Zm8=") == 0, "base64 encodes two bytes with single padding");
    expect_true(oc_base64_encode((const unsigned char *)"foobar", 6U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "Zm9vYmFy") == 0, "base64 encodes six bytes without padding");
    /* 0xfb 0xff 0xbf exercises the characters that differ between alphabets. */
    binary[0] = 0xfbU; binary[1] = 0xffU; binary[2] = 0xbfU;
    expect_true(oc_base64_encode(binary, 3U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "+/+/") == 0, "base64 standard alphabet uses + and /");
    expect_true(oc_base64url_encode(binary, 3U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "-_-_") == 0, "base64url alphabet uses - and _");
    expect_true(oc_base64url_encode((const unsigned char *)"f", 1U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "Zg") == 0, "base64url omits padding for one byte");
    expect_true(oc_base64url_encode((const unsigned char *)"fo", 2U, output, sizeof(output)) == OC_BASE64_OK &&
        strcmp(output, "Zm8") == 0, "base64url omits padding for two bytes");
    expect_true(oc_base64url_encoded_length(0U) == 0U && oc_base64url_encoded_length(1U) == 2U &&
        oc_base64url_encoded_length(2U) == 3U && oc_base64url_encoded_length(3U) == 4U &&
        oc_base64url_encoded_length(32U) == 43U && oc_base64url_encoded_length(64U) == 86U,
        "base64url length formula matches unpadded sizes");
    expect_true(oc_base64_encode((const unsigned char *)"f", 1U, output, 4U) == OC_BASE64_BUFFER_TOO_SMALL,
        "base64 rejects capacity without terminator room");
    expect_true(oc_base64url_encode((const unsigned char *)"f", 1U, output, 2U) == OC_BASE64_BUFFER_TOO_SMALL,
        "base64url rejects capacity without terminator room");
    expect_true(oc_base64_encode(NULL, 1U, output, sizeof(output)) == OC_BASE64_INVALID_ARGUMENT,
        "base64 rejects NULL data with nonzero length");
    expect_true(oc_base64_encode(binary, 3U, NULL, sizeof(output)) == OC_BASE64_INVALID_ARGUMENT,
        "base64 rejects NULL output");
}

static void test_sha256(void)
{
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    char hex[65];
    oc_sha256 sha;
    unsigned char chunk[64];
    unsigned int i;
    oc_sha256_digest((const unsigned char *)"", 0U, digest);
    digest_hex(digest, hex);
    expect_true(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
        "sha256 of empty input matches FIPS vector");
    oc_sha256_digest((const unsigned char *)"abc", 3U, digest);
    digest_hex(digest, hex);
    expect_true(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
        "sha256 of abc matches FIPS vector");
    oc_sha256_digest((const unsigned char *)
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56U, digest);
    digest_hex(digest, hex);
    expect_true(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
        "sha256 two-block message matches FIPS vector");
    /* One million 'a' bytes streamed in 64-byte chunks across block borders. */
    memset(chunk, 'a', sizeof(chunk));
    oc_sha256_init(&sha);
    for (i = 0U; i < 1000000U / 64U; i++) oc_sha256_update(&sha, chunk, sizeof(chunk));
    oc_sha256_update(&sha, chunk, 1000000U % 64U);
    oc_sha256_final(&sha, digest);
    digest_hex(digest, hex);
    expect_true(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0,
        "sha256 of one million a bytes matches FIPS vector");
    /* The same million bytes in uneven pieces: block-aligned fast path and
     * the byte path must agree. */
    {
        static unsigned char many[1000000];
        static const size_t pieces[] = { 1U, 63U, 64U, 65U, 127U, 128U, 4096U, 7U, 8192U, 200000U };
        size_t offset;
        unsigned int piece;
        memset(many, 'a', sizeof(many));
        oc_sha256_init(&sha);
        offset = 0U;
        piece = 0U;
        while (offset < sizeof(many)) {
            size_t take;
            take = pieces[piece++ % (sizeof(pieces) / sizeof(pieces[0]))];
            if (take > sizeof(many) - offset) take = sizeof(many) - offset;
            oc_sha256_update(&sha, many + offset, take);
            offset += take;
        }
        oc_sha256_final(&sha, digest);
        digest_hex(digest, hex);
        expect_true(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0,
            "sha256 of one million a bytes in uneven pieces");
        oc_sha256_digest(many, sizeof(many), digest);
        digest_hex(digest, hex);
        expect_true(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0,
            "sha256 of one million a bytes in one call");
    }
}

static void test_identity(void)
{
    static const char expected_public[] = "A6EHv_POEL4dcN0Y50vAmWfk1jCbpQ1fHdyGZBJVMbg";
    static const char expected_device_id[] =
        "56475aa75463474c0285df5dbf2bcab73da651358839e9b77481b2eab107708c";
    static const char payload[] =
        "v3|56475aa75463474c0285df5dbf2bcab73da651358839e9b77481b2eab107708c|openclaw-amiga|ui"
        "|operator|operator.read,operator.write|1712345678901|test-token|test-nonce|amigaos|amiga";
    static const char expected_signature[] =
        "LNVoovjVOfOKxOURlYdJPpbmXWLA8uSuXHWOtRp1hscIIxDeUm0192FFPfovcGSjuhcdzxGfGTBnzUMHKApdBQ";
    oc_identity identity;
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES];
    char text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    unsigned int i;
    int all_zero;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) seed[i] = (unsigned char)i;
    expect_true(oc_identity_from_seed(&identity, seed) == OC_IDENTITY_OK, "identity derives from seed");
    expect_true(memcmp(identity.seed, seed, OC_IDENTITY_SEED_BYTES) == 0,
        "identity keeps the caller seed intact");
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) {
        if (seed[i] != (unsigned char)i) break;
    }
    expect_true(i == OC_IDENTITY_SEED_BYTES, "caller seed buffer is not clobbered");
    expect_true(oc_identity_public_base64url(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_public) == 0, "public key base64url matches vector");
    expect_true(oc_identity_device_id(&identity, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_device_id) == 0, "device id matches vector");
    expect_true(oc_identity_sign(&identity, (const unsigned char *)payload, strlen(payload),
        signature) == OC_IDENTITY_OK, "payload signs");
    expect_true(oc_identity_signature_base64url(signature, text, sizeof(text)) == OC_IDENTITY_OK &&
        strcmp(text, expected_signature) == 0, "payload signature base64url matches vector");
    expect_true(oc_identity_verify(&identity, (const unsigned char *)payload, strlen(payload), signature),
        "signature verifies against the public key");
    signature[0] ^= 0x01U;
    expect_true(!oc_identity_verify(&identity, (const unsigned char *)payload, strlen(payload), signature),
        "tampered signature fails verification");
    signature[0] ^= 0x01U;
    expect_true(!oc_identity_verify(&identity, (const unsigned char *)payload, strlen(payload) - 1U, signature),
        "tampered payload fails verification");
    expect_true(oc_identity_device_id(&identity, text, OC_IDENTITY_DEVICE_ID_CAPACITY - 1U) ==
        OC_IDENTITY_BUFFER_TOO_SMALL, "device id rejects short buffer");
    expect_true(oc_identity_public_base64url(&identity, text, OC_IDENTITY_PUBLIC_BASE64URL_CAPACITY - 1U) ==
        OC_IDENTITY_BUFFER_TOO_SMALL, "public base64url rejects short buffer");
    expect_true(oc_identity_signature_base64url(signature, text,
        OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY - 1U) == OC_IDENTITY_BUFFER_TOO_SMALL,
        "signature base64url rejects short buffer");
    expect_true(oc_identity_from_seed(NULL, seed) == OC_IDENTITY_INVALID_ARGUMENT &&
        oc_identity_from_seed(&identity, NULL) == OC_IDENTITY_INVALID_ARGUMENT,
        "identity rejects NULL arguments");
    oc_identity_wipe(&identity);
    all_zero = 1;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) {
        if (identity.seed[i] != 0U || identity.public_key[i] != 0U) all_zero = 0;
    }
    expect_true(all_zero, "wipe zeroes seed and public key");
}

int main(void)
{
    test_base64();
    test_sha256();
    test_identity();
    if (failures != 0) {
        fprintf(stderr, "%d crypto test failure(s)\n", failures);
        return 1;
    }
    printf("crypto tests passed\n");
    return 0;
}
