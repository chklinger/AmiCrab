#include <stdio.h>
#include <string.h>

#include "openclaw/oc_update_manifest.h"

extern void crypto_ed25519_key_pair(unsigned char secret_key[64], unsigned char public_key[32], unsigned char seed[32]);
extern void crypto_ed25519_sign(unsigned char signature[64], const unsigned char secret_key[64],
    const unsigned char *message, size_t message_size);

/* Disposable keys of this test only (fixed seeds, never used elsewhere). */
static const unsigned char seed_a[32] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
    17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32
};
static const unsigned char seed_b[32] = {
    99, 98, 97, 96, 95, 94, 93, 92, 91, 90, 89, 88, 87, 86, 85, 84,
    83, 82, 81, 80, 79, 78, 77, 76, 75, 74, 73, 72, 71, 70, 69, 68
};

static int failures = 0;
static unsigned char secret_a[64];
static unsigned char public_a[32];
static unsigned char secret_b[64];
static unsigned char public_b[32];

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

#define SHA_A "1111111111111111111111111111111111111111111111111111111111111111"
#define SHA_B "2222222222222222222222222222222222222222222222222222222222222222"
#define SHA_C "3333333333333333333333333333333333333333333333333333333333333333"

/* The body with "%KEY%" replaced by the key id of `pub`. */
static size_t body_for(char *out, size_t capacity, const char *channel, const unsigned char *pub,
    const char *middle)
{
    char id[OC_UPDATE_KEY_ID_HEX];
    int n;
    oc_update_key_id(pub, id);
    n = snprintf(out, capacity,
        "AmiCrab-Update 1\nchannel %s\nkey %s\nversion 0.9.38\nbuild 2\ndate 26.12.2026\ntag v0.9.38\n"
        "archive AmiCrab-0.9.38-Workbench.lha\narchive-size 412345\narchive-sha256 " SHA_A "\n"
        "drawer AmiCrab-0.9.38-Workbench\n%s",
        channel, id, middle);
    return n > 0 ? (size_t)n : 0U;
}

#define FILES_AND_NOTES \
    "files 3\nfile AmiCrab 301234 " SHA_B "\nfile Catalogs/deutsch/OpenClaw.catalog 9000 " SHA_C "\n" \
    "file README.txt 12 " SHA_A "\nnotes 3\nnote Online-Update: \xfc" "ber GitHub, LAN oder Schublade.\nnote\n" \
    "note Second line.\n"

/* Appends "signature <hex>\n" over context + body. */
static size_t signed_manifest(char *out, size_t capacity, size_t body_length, const unsigned char *secret,
    const unsigned char *pub)
{
    static unsigned char message[16384];
    static const char digits[] = "0123456789abcdef";
    unsigned char signature[64];
    size_t context;
    size_t i;
    (void)pub;
    context = strlen(OC_UPDATE_SIGN_CONTEXT);
    memcpy(message, OC_UPDATE_SIGN_CONTEXT, context);
    memcpy(message + context, out, body_length);
    crypto_ed25519_sign(signature, secret, message, context + body_length);
    if (body_length + 10U + 129U + 1U > capacity) return 0U;
    memcpy(out + body_length, "signature ", 10U);
    for (i = 0U; i < 64U; i++) {
        out[body_length + 10U + i * 2U] = digits[signature[i] >> 4];
        out[body_length + 10U + i * 2U + 1U] = digits[signature[i] & 15U];
    }
    out[body_length + 138U] = '\n';
    out[body_length + 139U] = '\0';
    return body_length + 139U;
}

static oc_update_trust trust_of(const unsigned char *pub, const char *channel)
{
    oc_update_trust trust;
    memset(&trust, 0, sizeof(trust));
    trust.present = 1;
    trust.channel = channel;
    memcpy(trust.key, pub, 32U);
    return trust;
}

static oc_update_manifest_result check(const char *text, size_t length, const oc_update_trust *trust,
    oc_update_offer *offer)
{
    char detail[128];
    return oc_update_manifest_verify(text, length, trust, offer, detail, sizeof(detail));
}

static void test_valid(void)
{
    static char text[OC_UPDATE_MANIFEST_MAX + 512U];
    static oc_update_offer offer;
    oc_update_trust trust;
    size_t length;
    char detail[128];
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES),
        secret_a, public_a);
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_TEST);
    expect_true(oc_update_manifest_verify(text, length, &trust, &offer, detail, sizeof(detail)) == OC_UPDATE_MANIFEST_OK,
        "valid manifest verifies");
    expect_true(strcmp(detail, "manifest verified") == 0, "detail");
    expect_true(offer.version.major == 0U && offer.version.minor == 9U && offer.version.patch == 38U &&
        offer.version.build == 2U && strcmp(offer.version_text, "0.9.38") == 0, "version and build");
    expect_true(strcmp(offer.archive, "AmiCrab-0.9.38-Workbench.lha") == 0 && offer.archive_size == 412345UL &&
        strcmp(offer.archive_sha256, SHA_A) == 0 && strcmp(offer.drawer, "AmiCrab-0.9.38-Workbench") == 0 &&
        strcmp(offer.tag, "v0.9.38") == 0 && strcmp(offer.date, "26.12.2026") == 0, "archive fields");
    expect_true(offer.file_count == 3U && strcmp(offer.files[1].path, "Catalogs/deutsch/OpenClaw.catalog") == 0 &&
        offer.files[1].size == 9000UL && strcmp(offer.files[0].sha256, SHA_B) == 0, "file list");
    expect_true(offer.note_count == 3U && (unsigned char)offer.notes[0][15] == 0xfcU && offer.notes[1][0] == '\0' &&
        strcmp(offer.notes[2], "Second line.") == 0, "notes incl. Latin-1 and an empty line");
}

/* Every byte of the signed part is bound: flipping any one fails. */
static void test_every_byte_bound(void)
{
    static char text[OC_UPDATE_MANIFEST_MAX + 512U];
    static char copy[OC_UPDATE_MANIFEST_MAX + 512U];
    static oc_update_offer offer;
    oc_update_trust trust;
    size_t length;
    size_t body;
    size_t i;
    unsigned int accepted;
    body = body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES);
    length = signed_manifest(text, sizeof(text), body, secret_a, public_a);
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_TEST);
    accepted = 0U;
    for (i = 0U; i < length - 1U; i++) {
#if defined(__VBCC__) || defined(__amigaos__)
        /* On a 68020 each Ed25519 check takes seconds: every field's first
         * and last bytes, the signature's, and every 23rd byte (the host
         * run checks every byte). */
        if (i % 23U != 0U && i > 0U && text[i - 1U] != ' ' && text[i - 1U] != '\n' && text[i + 1U] != '\n')
            continue;
#endif
        memcpy(copy, text, length);
        /* A change that keeps the syntax where possible: digits and hex stay digits. */
        if (copy[i] >= '0' && copy[i] <= '8') copy[i]++;
        else if (copy[i] == '9') copy[i] = '8';
        else if (copy[i] >= 'a' && copy[i] <= 'e') copy[i]++;
        else if (copy[i] == 'f') copy[i] = 'e';
        else if (copy[i] == '\n') continue;
        else copy[i] ^= 0x01;
        if (check(copy, length, &trust, &offer) == OC_UPDATE_MANIFEST_OK) accepted++;
    }
    expect_true(accepted == 0U, "no single changed byte is accepted");
}

static void test_keys_and_channels(void)
{
    static char text[OC_UPDATE_MANIFEST_MAX + 512U];
    static oc_update_offer offer;
    oc_update_trust trust;
    size_t length;
    /* Test manifest, test key. */
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES),
        secret_a, public_a);
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_RELEASE);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_WRONG_CHANNEL && offer.file_count == 0U,
        "a release build refuses a test manifest even with the same key");
    trust = trust_of(public_b, OC_UPDATE_CHANNEL_TEST);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_WRONG_KEY, "another key is refused");
    trust.present = 0;
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_NO_KEY, "a build without a key refuses all");
    /* Claims key A, signed by B. */
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES),
        secret_b, public_b);
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_TEST);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_BAD_SIGNATURE, "forged signature refused");
    /* Release manifest with key B for a release build trusting B. */
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "release", public_b, FILES_AND_NOTES),
        secret_b, public_b);
    trust = trust_of(public_b, OC_UPDATE_CHANNEL_RELEASE);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_OK, "release channel with its key");
    trust = trust_of(public_b, OC_UPDATE_CHANNEL_TEST);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_WRONG_CHANNEL,
        "a test build refuses a release manifest");
}

static void expect_malformed(const char *middle, const char *name)
{
    static char text[OC_UPDATE_MANIFEST_MAX + 512U];
    static oc_update_offer offer;
    oc_update_trust trust;
    size_t length;
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, middle),
        secret_a, public_a);
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_TEST);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_MALFORMED, name);
}

static void test_malformed(void)
{
    static char text[OC_UPDATE_MANIFEST_MAX + 512U];
    static char big[OC_UPDATE_MANIFEST_MAX + 600U];
    static oc_update_offer offer;
    oc_update_trust trust;
    size_t length;
    expect_malformed("files 1\nfile ../AmiCrab 10 " SHA_B "\nnotes 0\n", "parent path refused");
    expect_malformed("files 1\nfile Work:AmiCrab 10 " SHA_B "\nnotes 0\n", "volume path refused");
    expect_malformed("files 1\nfile /AmiCrab 10 " SHA_B "\nnotes 0\n", "leading slash refused");
    expect_malformed("files 1\nfile Help//AmiCrab 10 " SHA_B "\nnotes 0\n", "empty part refused");
    expect_malformed("files 1\nfile ./AmiCrab 10 " SHA_B "\nnotes 0\n", "dot part refused");
    expect_malformed("files 1\nfile Ami#?Crab 10 " SHA_B "\nnotes 0\n", "pattern characters refused");
    expect_malformed("files 2\nfile AmiCrab 10 " SHA_B "\nfile AmiCrab 10 " SHA_B "\nnotes 0\n", "duplicate file refused");
    expect_malformed("files 1\nfile AmiCrab 0 " SHA_B "\nnotes 0\n", "zero size refused");
    expect_malformed("files 1\nfile AmiCrab 010 " SHA_B "\nnotes 0\n", "leading zero refused");
    expect_malformed("files 1\nfile AmiCrab 10 " "ABCDEF1111111111111111111111111111111111111111111111111111111111" "\nnotes 0\n",
        "uppercase digest refused");
    expect_malformed("files 1\nfile AmiCrab 10 " SHA_B " \nnotes 0\n", "trailing blank refused");
    expect_malformed("files 1\nfile AmiCrab 10 " SHA_B "\r\nnotes 0\n", "CR refused");
    expect_malformed("files 2\nfile AmiCrab 10 " SHA_B "\nnotes 0\n", "too few file lines");
    expect_malformed("files 1\nfile AmiCrab 10 " SHA_B "\nnotes 1\nnote a\x07z\n", "control byte in a note refused");
    expect_malformed("files 1\nfile AmiCrab 10 " SHA_B "\nnotes 0\nextra line\n", "unknown line refused");
    expect_malformed("files 0\nnotes 0\n", "no files refused");
    expect_malformed("files 13\n", "too many files refused");
    expect_malformed("files 1\nfile AmiCrab 4194305 " SHA_B "\nnotes 0\n", "file above the size limit refused");
    /* Wrong order, wrong format line, bad version, bad archive name. */
    trust = trust_of(public_a, OC_UPDATE_CHANNEL_TEST);
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES),
        secret_a, public_a);
    text[length - 1U] = 'x';
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_MALFORMED, "no final LF refused");
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "test", public_a, FILES_AND_NOTES),
        secret_a, public_a);
    memcpy(text + length, "x\n", 3U);
    expect_true(check(text, length + 2U, &trust, &offer) == OC_UPDATE_MANIFEST_MALFORMED, "text after signature refused");
    length = signed_manifest(text, sizeof(text), body_for(text, sizeof(text), "beta", public_a, FILES_AND_NOTES),
        secret_a, public_a);
    expect_true(check(text, length, &trust, &offer) == OC_UPDATE_MANIFEST_MALFORMED, "unknown channel refused");
    memset(big, 'a', sizeof(big));
    expect_true(check(big, OC_UPDATE_MANIFEST_MAX + 1U, &trust, &offer) == OC_UPDATE_MANIFEST_TOO_LARGE, "size limit");
    expect_true(check("", 0U, &trust, &offer) == OC_UPDATE_MANIFEST_MALFORMED, "empty refused");
    expect_true(oc_update_manifest_verify(NULL, 0U, &trust, &offer, NULL, 0U) == OC_UPDATE_MANIFEST_INVALID_ARGUMENT,
        "null text");
}

static void test_versions(void)
{
    oc_update_version a;
    oc_update_version b;
    char text[32];
    expect_true(oc_update_version_parse("0.9.38", &a) && a.major == 0U && a.minor == 9U && a.patch == 38U &&
        a.build == 0U, "parse");
    expect_true(!oc_update_version_parse("0.9", &a) && !oc_update_version_parse("0.9.38.1", &a) &&
        !oc_update_version_parse("0.09.38", &a) && !oc_update_version_parse("0.9.x", &a) &&
        !oc_update_version_parse("0.9.10000", &a) && !oc_update_version_parse("-1.9.38", &a) &&
        !oc_update_version_parse("0..38", &a) && !oc_update_version_parse("", &a), "parse refusals");
    expect_true(oc_update_version_parse_full("0.9.38+2", &a) && a.build == 2U, "full parse");
    expect_true(!oc_update_version_parse_full("0.9.38+", &a) && !oc_update_version_parse_full("0.9.38+65536", &a) &&
        !oc_update_version_parse_full("0.9.38+1+2", &a), "full parse refusals");
    (void)oc_update_version_parse_full("0.9.38+1", &a);
    (void)oc_update_version_parse_full("0.9.38+2", &b);
    expect_true(oc_update_version_compare(&a, &b) < 0 && oc_update_version_compare(&b, &a) > 0 &&
        oc_update_version_compare(&a, &a) == 0, "build counts");
    (void)oc_update_version_parse_full("0.9.39", &b);
    expect_true(oc_update_version_compare(&a, &b) < 0, "patch over build");
    (void)oc_update_version_parse_full("0.10.0", &b);
    expect_true(oc_update_version_compare(&a, &b) < 0, "numeric, not text");
    /* 1.0.16 (27.12.2026): the development cycle after 0.9.25 counts on as
     * 1.0.x. An installed 0.9.40 (or any test build of it) sees 1.0.16 as
     * newer, and 1.1.0 follows 1.0.x. */
    (void)oc_update_version_parse_full("0.9.40+7", &a);
    (void)oc_update_version_parse_full("1.0.16", &b);
    expect_true(oc_update_version_compare(&a, &b) < 0 && oc_update_version_compare(&b, &a) > 0,
        "1.0.16 after 0.9.40");
    (void)oc_update_version_parse_full("1.1.0", &a);
    expect_true(oc_update_version_compare(&b, &a) < 0, "1.1.0 after 1.0.16");
    (void)oc_update_version_parse_full("0.9.38+1", &a);
    expect_true(oc_update_version_format(&a, 1, text, sizeof(text)) && strcmp(text, "0.9.38+1") == 0 &&
        oc_update_version_format(&a, 0, text, sizeof(text)) && strcmp(text, "0.9.38") == 0 &&
        !oc_update_version_format(&a, 1, text, 4U), "format");
}

static void test_names_and_key_id(void)
{
    char id[OC_UPDATE_KEY_ID_HEX];
    expect_true(oc_update_name_safe("AmiCrab-0.9.38-Workbench.lha", 0) && !oc_update_name_safe("a/b", 0) &&
        oc_update_name_safe("a/b", 1) && !oc_update_name_safe("..", 1) && !oc_update_name_safe("a b", 1) &&
        !oc_update_name_safe("a:b", 1) && !oc_update_name_safe("", 1) && !oc_update_name_safe("a/", 1),
        "name rules");
    oc_update_key_id(public_a, id);
    expect_true(strlen(id) == 16U && strspn(id, "0123456789abcdef") == 16U, "key id is 16 hex digits");
}

int main(void)
{
    unsigned char seed[32];
    /* key_pair wipes the seed it is given. */
    memcpy(seed, seed_a, sizeof(seed));
    crypto_ed25519_key_pair(secret_a, public_a, seed);
    memcpy(seed, seed_b, sizeof(seed));
    crypto_ed25519_key_pair(secret_b, public_b, seed);
    test_valid();
    test_every_byte_bound();
    test_keys_and_channels();
    test_malformed();
    test_versions();
    test_names_and_key_id();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_update_manifest: all tests passed\n");
    return 0;
}
