#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_cred_adopt.h"
#include "openclaw/oc_tls.h"
#include "openclaw/oc_token_file.h"

/* #117: the node's half (oc_cred_adopt.h): node_setup in openclaw_node.c
 * (1.0.20 and since) step by step, on the text instead of FGets. */

static int starts_nocase(const char *text, const char *prefix)
{
    for (; *prefix != '\0'; text++, prefix++) {
        char a;
        char b;
        a = *text;
        b = *prefix;
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

int oc_cred_adopt_node_transport(const char *text, size_t length,
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY])
{
    char line[OC_CONFIG_LINE_CAPACITY];
    char fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
    unsigned char parsed[OC_TLS_SHA256_BYTES];
    size_t offset;
    size_t used;
    size_t value_length;
    unsigned long port;
    int secure;
    int invalid;
    int ok;
    if (transport == NULL) return 0;
    transport[0] = '\0';
    if (text == NULL) return 0;
    secure = 0;
    invalid = 0;
    fingerprint[0] = '\0';
    offset = 0U;
    while (offset < length) {
        /* FGets: at most capacity - 1 characters, up to and with '\n'. */
        used = 0U;
        while (offset < length && used + 1U < sizeof(line)) {
            line[used++] = text[offset++];
            if (line[used - 1U] == '\n') break;
        }
        line[used] = '\0';
        if (starts_nocase(line, "HOST=")) {
            value_length = strcspn(line + 5U, "\r\n");
            if (value_length == 0U || value_length >= OC_CONFIG_HOST_CAPACITY) invalid = 1;
        } else if (starts_nocase(line, "PORT=")) {
            port = strtoul(line + 5U, NULL, 10);
            if (port < 1UL || port > 65535UL) invalid = 1;
        } else if (starts_nocase(line, "TLS=")) {
            if ((line[4] == '0' || line[4] == '1') &&
                (line[5] == '\0' || line[5] == '\n' || line[5] == '\r'))
                secure = line[4] == '1';
            else invalid = 1;
        } else if (starts_nocase(line, "TLSFINGERPRINT=")) {
            value_length = strcspn(line + 15U, "\r\n");
            if (value_length < sizeof(fingerprint)) {
                memcpy(fingerprint, line + 15U, value_length);
                fingerprint[value_length] = '\0';
            } else invalid = 1;
        }
    }
    if (fingerprint[0] != '\0' && !oc_tls_fingerprint_parse(fingerprint, parsed)) invalid = 1;
    /* The node stops on any of these: it never ran over anything. */
    ok = !invalid && oc_token_transport_of(secure, fingerprint, transport,
             OC_CREDSTORE_TRANSPORT_CAPACITY) &&
        oc_credstore_transport_valid(transport);
    if (!ok) transport[0] = '\0';
    memset(fingerprint, 0, sizeof(fingerprint));
    memset(line, 0, sizeof(line));
    return ok;
}
