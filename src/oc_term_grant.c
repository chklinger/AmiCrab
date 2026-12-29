#include <stdio.h>
#include <string.h>

#include "openclaw/oc_sha256.h"
#include "openclaw/oc_term_grant.h"

#define GRANT_HEADER "AmiCrab terminal grant 1"
#define GRANT_LABEL "amicrab-terminal-grant-v1|"

int oc_term_grant_path(const char *credential_path, char *output, size_t capacity)
{
    size_t length;
    if (credential_path == NULL || output == NULL || credential_path[0] == '\0') return 0;
    length = strlen(credential_path);
    if (length + sizeof(OC_TERM_GRANT_SUFFIX) > capacity) return 0;
    memcpy(output, credential_path, length);
    memcpy(output + length, OC_TERM_GRANT_SUFFIX, sizeof(OC_TERM_GRANT_SUFFIX));
    return 1;
}

static void wipe(void *data, size_t length)
{
    volatile unsigned char *p = (volatile unsigned char *)data;
    while (length-- > 0U) *p++ = 0U;
}

static void grant_digest(const char *gateway_id, const char *token, char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    oc_sha256 sha;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    oc_sha256_init(&sha);
    oc_sha256_update(&sha, (const unsigned char *)GRANT_LABEL, strlen(GRANT_LABEL));
    oc_sha256_update(&sha, (const unsigned char *)gateway_id, strlen(gateway_id));
    oc_sha256_update(&sha, (const unsigned char *)"|", 1U);
    oc_sha256_update(&sha, (const unsigned char *)token, strlen(token));
    oc_sha256_final(&sha, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        hex[i * 2U] = digits[(digest[i] >> 4) & 0x0FU];
        hex[i * 2U + 1U] = digits[digest[i] & 0x0FU];
    }
    hex[64] = '\0';
    wipe(&sha, sizeof(sha));
    wipe(digest, sizeof(digest));
}

static int text_ok(const char *text)
{
    const char *p;
    if (text == NULL || text[0] == '\0' || strlen(text) > 255U) return 0;
    for (p = text; *p != '\0'; p++)
        if ((unsigned char)*p < 0x20U) return 0;
    return 1;
}

int oc_term_grant_save(const char *path, const char *gateway_id, const char *token)
{
    char hex[65];
    FILE *file;
    int ok;
    if (path == NULL || !text_ok(gateway_id) || !text_ok(token)) return 0;
    grant_digest(gateway_id, token, hex);
    remove(path);
    file = fopen(path, "wb");
    if (file == NULL) return 0;
    ok = fprintf(file, "%s\n%s\n%s\n", GRANT_HEADER, gateway_id, hex) > 0;
    if (fclose(file) != 0) ok = 0;
    if (!ok) remove(path);
    return ok;
}

static int read_line(FILE *file, char *line, size_t capacity)
{
    size_t length;
    if (fgets(line, (int)capacity, file) == NULL) return 0;
    length = strlen(line);
    if (length == 0U || line[length - 1U] != '\n') return 0;
    line[length - 1U] = '\0';
    return 1;
}

int oc_term_grant_valid(const char *path, const char *gateway_id, const char *token)
{
    char line[300];
    char hex[65];
    FILE *file;
    int ok;
    if (path == NULL || !text_ok(gateway_id) || !text_ok(token)) return 0;
    file = fopen(path, "rb");
    if (file == NULL) return 0;
    ok = read_line(file, line, sizeof(line)) && strcmp(line, GRANT_HEADER) == 0 &&
        read_line(file, line, sizeof(line)) && strcmp(line, gateway_id) == 0 &&
        read_line(file, line, sizeof(line));
    if (ok) {
        grant_digest(gateway_id, token, hex);
        ok = strcmp(line, hex) == 0;
        /* Nothing may follow. */
        if (ok && fgetc(file) != EOF) ok = 0;
    }
    fclose(file);
    wipe(hex, sizeof(hex));
    return ok;
}

void oc_term_grant_remove(const char *path)
{
    if (path != NULL) remove(path);
}

int oc_term_same_gateway(const oc_chat_amiga_config *a, const oc_chat_amiga_config *b)
{
    if (a == NULL || b == NULL) return 0;
    return strcmp(a->host, b->host) == 0 && a->port == b->port &&
        (a->secure != 0) == (b->secure != 0) &&
        strcmp(a->tls_fingerprint, b->tls_fingerprint) == 0 &&
        strcmp(a->gateway_id, b->gateway_id) == 0 &&
        strcmp(a->identity_path, b->identity_path) == 0 &&
        strcmp(a->credential_path, b->credential_path) == 0;
}
