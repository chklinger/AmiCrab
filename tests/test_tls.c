#include <stdio.h>
#include <string.h>

#include "openclaw/oc_tls.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    unsigned char bytes[OC_TLS_SHA256_BYTES];
    char canonical[OC_TLS_FINGERPRINT_HEX_LENGTH + 1U];
    const char *plain =
        "00112233445566778899aabbccddeeff"
        "ffeeddccbbaa99887766554433221100";
    const char *colonized =
        "00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:"
        "FF:EE:DD:CC:BB:AA:99:88:77:66:55:44:33:22:11:00";
    const char *expected =
        "00112233445566778899AABBCCDDEEFF"
        "FFEEDDCCBBAA99887766554433221100";

    expect_true(oc_tls_fingerprint_parse(plain, bytes), "plain SHA-256 parses");
    expect_true(bytes[0] == 0x00U && bytes[15] == 0xffU && bytes[31] == 0x00U,
        "parsed bytes match");
    expect_true(oc_tls_fingerprint_parse(colonized, bytes),
        "colonized SHA-256 parses");
    expect_true(oc_tls_fingerprint_canonical(colonized, canonical,
        sizeof(canonical)) && strcmp(canonical, expected) == 0,
        "fingerprint canonicalizes");
    expect_true(!oc_tls_fingerprint_parse("0011", bytes),
        "short fingerprint rejected");
    expect_true(!oc_tls_fingerprint_parse(
        "00-11-22-33-44-55-66-77-88-99-AA-BB-CC-DD-EE-FF-"
        "FF-EE-DD-CC-BB-AA-99-88-77-66-55-44-33-22-11-00", bytes),
        "wrong separators rejected");
    expect_true(!oc_tls_fingerprint_parse(
        "00112233445566778899AABBCCDDEEFG"
        "FFEEDDCCBBAA99887766554433221100", bytes),
        "non-hex digit rejected");
    expect_true(!oc_tls_fingerprint_canonical(plain, canonical, 64U),
        "short canonical output rejected");

    if (failures != 0U) return 1;
    printf("tls fingerprint tests passed\n");
    return 0;
}
