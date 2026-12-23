#include "openclaw/oc_base64.h"

static const char oc_base64_std_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char oc_base64_url_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

size_t oc_base64url_encoded_length(size_t length)
{
    return (length / 3U) * 4U + (length % 3U != 0U ? length % 3U + 1U : 0U);
}

static oc_base64_result oc_base64_encode_with(
    const unsigned char *data,
    size_t length,
    char *output,
    size_t output_capacity,
    const char *alphabet,
    int pad)
{
    size_t required;
    size_t i;
    size_t out;
    if (output == NULL || (data == NULL && length != 0U)) return OC_BASE64_INVALID_ARGUMENT;
    required = pad ? OC_BASE64_ENCODED_LENGTH(length) : oc_base64url_encoded_length(length);
    if (output_capacity <= required) return OC_BASE64_BUFFER_TOO_SMALL;
    out = 0U;
    for (i = 0U; i < length; i += 3U) {
        unsigned long value;
        size_t remaining;
        remaining = length - i;
        value = (unsigned long)data[i] << 16;
        if (remaining > 1U) value |= (unsigned long)data[i + 1U] << 8;
        if (remaining > 2U) value |= data[i + 2U];
        output[out++] = alphabet[(value >> 18) & 63U];
        output[out++] = alphabet[(value >> 12) & 63U];
        if (remaining > 1U) output[out++] = alphabet[(value >> 6) & 63U];
        else if (pad) output[out++] = '=';
        if (remaining > 2U) output[out++] = alphabet[value & 63U];
        else if (pad) output[out++] = '=';
    }
    output[out] = '\0';
    return OC_BASE64_OK;
}

oc_base64_result oc_base64_encode(
    const unsigned char *data,
    size_t length,
    char *output,
    size_t output_capacity)
{
    return oc_base64_encode_with(data, length, output, output_capacity, oc_base64_std_alphabet, 1);
}

oc_base64_result oc_base64url_encode(
    const unsigned char *data,
    size_t length,
    char *output,
    size_t output_capacity)
{
    return oc_base64_encode_with(data, length, output, output_capacity, oc_base64_url_alphabet, 0);
}

static int oc_base64_value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 26;
    if (c >= '0' && c <= '9') return (int)(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

oc_base64_result oc_base64_decode(
    const char *input,
    size_t input_length,
    unsigned char *output,
    size_t output_capacity,
    size_t *output_length)
{
    size_t i;
    size_t used;
    if (input == NULL || output == NULL || output_length == NULL || input_length % 4U != 0U)
        return OC_BASE64_INVALID_ARGUMENT;
    used = 0U;
    for (i = 0U; i < input_length; i += 4U) {
        int a;
        int b;
        int c;
        int d;
        int pad;
        unsigned long value;
        a = oc_base64_value((unsigned char)input[i]);
        b = oc_base64_value((unsigned char)input[i + 1U]);
        c = input[i + 2U] == '=' ? 0 : oc_base64_value((unsigned char)input[i + 2U]);
        d = input[i + 3U] == '=' ? 0 : oc_base64_value((unsigned char)input[i + 3U]);
        pad = input[i + 3U] == '=' ? 1 : 0;
        if (input[i + 2U] == '=') pad = 2;
        if (a < 0 || b < 0 || c < 0 || d < 0 ||
            (pad != 0 && i + 4U != input_length) ||
            (pad == 2 && input[i + 3U] != '=') ||
            (pad == 1 && input[i + 2U] == '=') ||
            (pad == 2 && (b & 15) != 0) || (pad == 1 && (c & 3) != 0))
            return OC_BASE64_INVALID_DATA;
        if (used + (size_t)(3 - pad) > output_capacity) return OC_BASE64_BUFFER_TOO_SMALL;
        value = ((unsigned long)a << 18) | ((unsigned long)b << 12) |
            ((unsigned long)c << 6) | (unsigned long)d;
        output[used++] = (unsigned char)(value >> 16);
        if (pad < 2) output[used++] = (unsigned char)(value >> 8);
        if (pad == 0) output[used++] = (unsigned char)value;
    }
    *output_length = used;
    return OC_BASE64_OK;
}
