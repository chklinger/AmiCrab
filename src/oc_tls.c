#include "openclaw/oc_tls.h"

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'F') return (int)(c - 'A') + 10;
    return -1;
}

int oc_tls_fingerprint_parse(
    const char *text,
    unsigned char output[OC_TLS_SHA256_BYTES])
{
    size_t length;
    size_t input;
    size_t byte;
    int colonized;
    if (text == NULL || output == NULL) return 0;
    length = 0U;
    while (text[length] != '\0') length++;
    colonized = length == OC_TLS_FINGERPRINT_COLON_LENGTH;
    if (!colonized && length != OC_TLS_FINGERPRINT_HEX_LENGTH) return 0;
    input = 0U;
    for (byte = 0U; byte < OC_TLS_SHA256_BYTES; byte++) {
        int high;
        int low;
        high = hex_value(text[input++]);
        low = hex_value(text[input++]);
        if (high < 0 || low < 0) return 0;
        output[byte] = (unsigned char)((unsigned int)(high << 4) | (unsigned int)low);
        if (colonized && byte + 1U < OC_TLS_SHA256_BYTES && text[input++] != ':') return 0;
    }
    return text[input] == '\0';
}

int oc_tls_fingerprint_canonical(
    const char *text,
    char *output,
    size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    unsigned char bytes[OC_TLS_SHA256_BYTES];
    size_t i;
    if (output == NULL || capacity < OC_TLS_FINGERPRINT_HEX_LENGTH + 1U ||
        !oc_tls_fingerprint_parse(text, bytes)) return 0;
    for (i = 0U; i < OC_TLS_SHA256_BYTES; i++) {
        output[i * 2U] = hex[bytes[i] >> 4];
        output[i * 2U + 1U] = hex[bytes[i] & 15U];
    }
    output[OC_TLS_FINGERPRINT_HEX_LENGTH] = '\0';
    return 1;
}
