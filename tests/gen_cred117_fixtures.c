/*
 * #117 fixture generator. Built ONLY against the AmiCrab 1.0.20 sources
 * (git tag forgejo-amiga-v1.0.20) by tests/gen_cred117_fixtures.sh, so the
 * files are exactly what 1.0.20 wrote: version-1 credential records
 * (oc_credstore_save), Companion.prefs (oc_config_write) and
 * OpenClawNode.prefs (the oc_config_set_prefs_line chain of 1.0.20's
 * oc_config_amiga_set_node_settings). All tokens, hosts and pins are
 * synthetic. Output: a C header on stdout (tests/cred117_fixtures.h).
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_credstore.h"

#define PIN_TEXT "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

static int dump(const char *name, const unsigned char *data, size_t length)
{
    size_t i;
    printf("static const unsigned char %s[%lu] = {", name, (unsigned long)length);
    for (i = 0U; i < length; i++)
        printf("%s0x%02x", i == 0U ? "\n    " : i % 12U == 0U ? ",\n    " : ", ", data[i]);
    printf("\n};\n\n");
    return 1;
}

static int dump_record(const char *dir, const char *name, const char *gateway_id,
    const char *token, unsigned char kind)
{
    char path[512];
    unsigned char data[1024];
    oc_credential credential;
    FILE *file;
    size_t length;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    (void)unlink(path);
    if (oc_credential_set(&credential, gateway_id, token, kind) != OC_CREDSTORE_OK ||
        oc_credstore_save(path, &credential) != OC_CREDSTORE_OK)
        return 0;
    file = fopen(path, "rb");
    if (file == NULL) return 0;
    length = fread(data, 1U, sizeof(data), file);
    fclose(file);
    (void)unlink(path);
    return dump(name, data, length);
}

static int node_prefs(const char *name, const oc_config_profile *profile)
{
    char first[2048];
    char second[2048];
    char port[12];
    first[0] = '\0';
    sprintf(port, "%u", profile->port);
    if (oc_config_set_prefs_line(first, 0U, "EXEC", "SAFE", second, sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), "HOST", profile->host, first,
            sizeof(first)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(first, strlen(first), "PORT", port, second,
            sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), "TLS", profile->tls ? "1" : "0",
            first, sizeof(first)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(first, strlen(first), "TLSFINGERPRINT",
            profile->tls_fingerprint, second, sizeof(second)) != OC_CONFIG_OK ||
        oc_config_set_prefs_line(second, strlen(second), "DEVICENAME", "Synthetic A1200",
            first, sizeof(first)) != OC_CONFIG_OK)
        return 0;
    return dump(name, (const unsigned char *)first, strlen(first));
}

/* "from" replaced by "to" once in base (both may be "" to keep it). */
static int variant(char *out, size_t capacity, const char *base, const char *from, const char *to)
{
    const char *at;
    size_t head;
    if (from[0] == '\0') {
        if (strlen(base) >= capacity) return 0;
        strcpy(out, base);
        return 1;
    }
    at = strstr(base, from);
    if (at == NULL) return 0;
    head = (size_t)(at - base);
    if (strlen(base) - strlen(from) + strlen(to) >= capacity) return 0;
    memcpy(out, base, head);
    strcpy(out + head, to);
    strcat(out, at + strlen(from));
    return 1;
}

/* How 1.0.20's parser reads edited settings: the oracle the 1.0.21
 * planner is held to (tests/test_cred_adopt.c, test_v20_oracle). */
static int oracle(const char *base)
{
    static const char *const edits[][2] = {
        { "", "" },
        { "GATEWAY1.PORT=18789\nGATEWAY1.TLS=0\nGATEWAY1.TLSFINGERPRINT=\n", "" },
        { "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\nGATEWAY2.TLS=1\n" },
        { "GATEWAY2.PORT=18790\n", "GATEWAY2.PORT=18790\nGATEWAY2.PORT=18791\n" },
        { "HISTORY=200\n", "HISTORY=abc\n" },
        { "LIVE=1\n", "LIVE=yes\n" },
        { "USERBOLD=0\n", "USERBOLD=2\n" },
        { "USERCOLOR=00B020\n", "USERCOLOR=green\n" },
        { "SCREEN=WORKBENCH\n", "WINDOW=1,2\nSCREEN=WORKBENCH\n" },
        { "GATEWAY2.NAME=Office\n", "GATEWAY2.NAME=Office\nGATEWAY2.FILES=1\n" },
        { "GATEWAY1.TLS=0\n", "GATEWAY1.TLS=1\n" },
        { "FORMAT=1\n", "FORMAT=2\n" },
        { "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\n" }
    };
    char text[OC_CONFIG_FILE_CAPACITY];
    oc_app_config config;
    unsigned int n;
    unsigned int i;
    int accepted;
    n = (unsigned int)(sizeof(edits) / sizeof(edits[0]));
    printf("#define FX_ORACLE_COUNT %uU\n", n);
    printf("typedef struct fx_oracle_profile { const char *host; unsigned int port; int tls;"
           " const char *pin; } fx_oracle_profile;\n");
    printf("typedef struct fx_oracle { const char *from; const char *to; int accepted;"
           " unsigned int count; fx_oracle_profile profile[2]; } fx_oracle;\n");
    printf("static const fx_oracle fx_oracles[%u] = {\n", n);
    for (i = 0U; i < n; i++) {
        if (!variant(text, sizeof(text), base, edits[i][0], edits[i][1])) return 0;
        accepted = oc_config_parse(&config, text, strlen(text), NULL, 0U) == OC_CONFIG_OK;
        printf("    { \"");
        { const char *c; for (c = edits[i][0]; *c; c++) printf(*c == '\n' ? "\\n" : "%c", *c); }
        printf("\", \"");
        { const char *c; for (c = edits[i][1]; *c; c++) printf(*c == '\n' ? "\\n" : "%c", *c); }
        printf("\", %d, %u, {", accepted, accepted ? config.profile_count : 0U);
        if (accepted && config.profile_count >= 2U) {
            unsigned int k;
            for (k = 0U; k < 2U; k++)
                printf("%s{ \"%s\", %uU, %d, \"%s\" }", k ? ", " : " ", config.profiles[k].host,
                    config.profiles[k].port, config.profiles[k].tls,
                    config.profiles[k].tls_fingerprint);
        } else printf(" { 0, 0U, 0, 0 }, { 0, 0U, 0, 0 }");
        printf(" } },\n");
    }
    printf("};\n\n");
    return 1;
}

int main(int argc, char **argv)
{
    oc_app_config config;
    char text[OC_CONFIG_FILE_CAPACITY];
    const char *dir;
    if (argc != 2) return 2;
    dir = argv[1];
    printf("/* Generated by tests/gen_cred117_fixtures.sh from AmiCrab 1.0.20\n"
           " * (forgejo-amiga-v1.0.20); synthetic data only. Do not edit. */\n\n");
    if (!dump_record(dir, "fx_chat1_v1", "192.0.2.10:18789", "synthetic-device-token-chat-one",
            OC_CREDSTORE_TOKEN_DEVICE) ||
        !dump_record(dir, "fx_chat2_v1", "gw.example.test:18790",
            "synthetic-device-token-chat-two", OC_CREDSTORE_TOKEN_DEVICE) ||
        !dump_record(dir, "fx_chat1_bootstrap_v1", "192.0.2.10:18789",
            "synthetic-bootstrap-token-one", OC_CREDSTORE_TOKEN_BOOTSTRAP) ||
        !dump_record(dir, "fx_node_v1", "local-gateway", "synthetic-device-token-node",
            OC_CREDSTORE_TOKEN_DEVICE))
        return 1;
    oc_config_defaults(&config);
    while (config.profile_count < 2U)
        if (oc_config_add_profile(&config) < 0) return 1;
    strcpy(config.profiles[0].name, "Home");
    strcpy(config.profiles[0].host, "192.0.2.10");
    config.profiles[0].port = 18789U;
    config.profiles[0].tls = 0;
    config.profiles[0].tls_fingerprint[0] = '\0';
    strcpy(config.profiles[1].name, "Office");
    strcpy(config.profiles[1].host, "gw.example.test");
    config.profiles[1].port = 18790U;
    config.profiles[1].tls = 1;
    strcpy(config.profiles[1].tls_fingerprint, PIN_TEXT);
    config.active = 1U;
    if (oc_config_write(&config, text, sizeof(text)) != OC_CONFIG_OK) return 1;
    dump("fx_companion_prefs", (const unsigned char *)text, strlen(text));
    if (!oracle(text)) return 1;
    if (!node_prefs("fx_node_prefs_wss", &config.profiles[1]) ||
        !node_prefs("fx_node_prefs_ws", &config.profiles[0]))
        return 1;
    printf("#define FX_PIN_TEXT \"%s\"\n", PIN_TEXT);
    return 0;
}
