/*
 * #117: a pairing of AmiCrab/OpenClawNode 1.0.20 (a version-1 credential
 * record) stays usable after the upgrade and after a restart, without a
 * token or a new pairing, over only what its stored configuration named;
 * an undecidable one waits for the owner's local confirmation and sends
 * nothing. Fixtures: real 1.0.20 files and 1.0.20 parser results with
 * synthetic data (tests/cred117_fixtures.h, tests/gen_cred117_fixtures.sh).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_cred_adopt.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_token_file.h"

#include "cred117_fixtures.h"

static int failures = 0;
static char prefix[256];

#define GW1 "192.0.2.10:18789"
#define GW2 "gw.example.test:18790"
#define PIN_UPPER "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
#define WSS "wss:" PIN_UPPER
#define WSS_OTHER "wss:F123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void path_of(char *out, const char *name)
{
    strcpy(out, prefix);
    strcat(out, name);
}

static void put(const char *path, const void *data, size_t length)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL) { expect_true(0, "fixture write"); return; }
    if (fwrite(data, 1U, length, file) != length) expect_true(0, "fixture write length");
    fclose(file);
}

static size_t get(const char *path, unsigned char *buffer, size_t capacity)
{
    size_t got;
    FILE *file = fopen(path, "rb");
    if (file == NULL) return 0U;
    got = fread(buffer, 1U, capacity, file);
    fclose(file);
    return got;
}

static int same_bytes(const char *path, const void *data, size_t length)
{
    unsigned char buffer[2048];
    size_t got = get(path, buffer, sizeof(buffer));
    return got == length && memcmp(buffer, data, length) == 0;
}

static int exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static void sibling(char *out, const char *path, const char *suffix)
{
    strcpy(out, path);
    strcat(out, suffix);
}

static void clean(const char *path)
{
    static const char *const suffixes[] = {
        "", ".adp", ".adt", ".adc", ".act", ".bak", ".old", ".tmp"
    };
    char other[600];
    char inner[620];
    unsigned int i;
    for (i = 0U; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        sibling(other, path, suffixes[i]);
        sibling(inner, other, "/x");
        (void)remove(inner);
        (void)rmdir(other);
        (void)remove(other);
    }
}

static oc_credstore_result load(const char *path, const char *gw, const char *transport)
{
    oc_credential c;
    oc_credstore_result r = oc_credstore_load_for(path, gw, transport, &c);
    oc_credential_wipe(&c);
    return r;
}

static oc_credstore_result adopt1(const char *path, const char *gw, const char *t, int automatic)
{
    const char *list[1];
    list[0] = t;
    return oc_credstore_adopt(path, gw, list, 1U, automatic);
}

static oc_credstore_result adopt2(const char *path, const char *gw, const char *a, const char *b)
{
    const char *list[2];
    list[0] = a;
    list[1] = b;
    return oc_credstore_adopt(path, gw, list, 2U, 0);
}

/* --- texts --------------------------------------------------------------- */

static char text_a[4096];
static char text_b[4096];

static size_t fixture_text(char *out, const unsigned char *data, size_t length)
{
    memcpy(out, data, length);
    out[length] = '\0';
    return length;
}

static size_t edit_text(char *text, const char *from, const char *to)
{
    char rest[4096];
    char *at;
    if (from[0] == '\0') return strlen(text);
    at = strstr(text, from);
    if (at == NULL) { expect_true(0, "edit_text anchor"); return strlen(text); }
    strcpy(rest, at + strlen(from));
    strcpy(at, to);
    strcat(at, rest);
    return strlen(text);
}

static size_t base_text(char *out)
{
    return fixture_text(out, fx_companion_prefs, sizeof(fx_companion_prefs));
}

/* --- the 1.0.20 parser oracle ---------------------------------------------- */

static void test_v20_oracle(void)
{
    oc_app_config config;
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    char expected[OC_CREDSTORE_TRANSPORT_CAPACITY];
    unsigned int i;
    unsigned int k;
    size_t a;
    for (i = 0U; i < FX_ORACLE_COUNT; i++) {
        const fx_oracle *o = &fx_oracles[i];
        base_text(text_a);
        a = edit_text(text_a, o->from, o->to);
        expect_true(oc_config_v20_accepts(text_a, a) == o->accepted,
            "1.0.20 accepts exactly what 1.0.20 accepted");
        if (!o->accepted) continue;
        expect_true(oc_config_parse(&config, text_a, a, NULL, 0U) == OC_CONFIG_OK &&
            config.profile_count == o->count, "same profile count as 1.0.20");
        for (k = 0U; k < 2U && k < config.profile_count; k++) {
            expect_true(strcmp(config.profiles[k].host, o->profile[k].host) == 0 &&
                config.profiles[k].port == o->profile[k].port &&
                (config.profiles[k].tls != 0) == (o->profile[k].tls != 0),
                "same host, port, TLS as 1.0.20 (defaults, last line wins)");
            expect_true(oc_token_transport_of(config.profiles[k].tls,
                config.profiles[k].tls_fingerprint, transport, sizeof(transport)) ==
                oc_token_transport_of(o->profile[k].tls, o->profile[k].pin, expected,
                    sizeof(expected)) && strcmp(transport, expected) == 0,
                "same transport as 1.0.20");
        }
    }
}

/* --- the planner ----------------------------------------------------------- */

static oc_cred_adopt_entry entries[OC_CRED_ADOPT_ENTRIES_MAX];
static char chosen[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY];

static unsigned int choose(unsigned int n, unsigned int slot, const char *gw, int *automatic)
{
    return oc_cred_adopt_choose(entries, n, slot, gw, chosen, automatic);
}

static int chosen_has(unsigned int count, const char *t)
{
    unsigned int i;
    for (i = 0U; i < count; i++)
        if (strcmp(chosen[i], t) == 0) return 1;
    return 0;
}

static void tooltypes_conn(oc_cred_adopt_conn *conn, const char *gateway_id, int tls,
    const char *pin)
{
    memset(conn, 0, sizeof(*conn));
    strcpy(conn->host, "192.0.2.20");
    conn->port = 18789U;
    conn->tls = tls;
    strcpy(conn->tls_fingerprint, pin);
    strcpy(conn->gateway_id, gateway_id);
}

static void test_chat_plan(void)
{
    oc_cred_adopt_conn tt;
    unsigned int n;
    unsigned int c;
    int automatic;
    size_t a;
    size_t b;

    /* A plain 1.0.20 installation: both profiles decided. */
    a = base_text(text_a);
    n = oc_cred_adopt_chat_plan(text_a, a, text_a, a, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0, "slot 1: WS, automatic");
    c = choose(n, 1U, GW2, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], WSS) == 0, "slot 2: WSS, automatic");
    c = choose(n, 1U, GW1, &automatic);
    expect_true(c == 1U && !automatic,
        "file 2 holding gateway 1's record (1.0.20 refused it): only with confirmation");
    n = oc_cred_adopt_chat_plan(NULL, 0U, text_a, a, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(choose(n, 1U, GW2, &automatic) == 1U && automatic, "ENVARC: only");

    /* Use without Save: ENV: names WS, ENVARC: WSS for the same gateway. */
    b = base_text(text_b);
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\n");
    n = oc_cred_adopt_chat_plan(text_a, a, text_b, b, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 1U, GW2, &automatic);
    expect_true(c == 2U && !automatic && chosen_has(c, "ws") && chosen_has(c, WSS),
        "ENV:/ENVARC: disagree on the transport: pending, both listed");
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic, "the profile they agree on: automatic");

    /* Use without Save that moved the port: the record's gateway id decides. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY1.PORT=18789\n", "GATEWAY1.PORT=18780\n");
    n = oc_cred_adopt_chat_plan(text_a, a, text_b, b, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0,
        "the profile of the record's gateway id decides");
    expect_true(choose(n, 0U, "192.0.2.10:18780", &automatic) == 1U && automatic,
        "the other one only for a record of its own id");

    /* Missing optional fields: the 1.0.20 defaults. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY1.PORT=18789\nGATEWAY1.TLS=0\nGATEWAY1.TLSFINGERPRINT=\n", "");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0,
        "no PORT/TLS/pin lines: port 18789 over WS as 1.0.20");
    /* Doubled lines: the last one, as 1.0.20. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\nGATEWAY2.TLS=1\n");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 1U, GW2, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], WSS) == 0, "doubled TLS: last wins");

    /* Profiles reordered between ENV: and ENVARC: (positional files). */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY1.HOST=192.0.2.10\nGATEWAY1.PORT=18789\nGATEWAY1.TLS=0\n",
        "GATEWAY1.HOST=gw.example.test\nGATEWAY1.PORT=18790\nGATEWAY1.TLS=1\n");
    a = edit_text(text_a, "GATEWAY1.TLSFINGERPRINT=\n",
        "GATEWAY1.TLSFINGERPRINT=" FX_PIN_TEXT "\n");
    a = edit_text(text_a, "GATEWAY2.HOST=gw.example.test\nGATEWAY2.PORT=18790\nGATEWAY2.TLS=1\n",
        "GATEWAY2.HOST=192.0.2.10\nGATEWAY2.PORT=18789\nGATEWAY2.TLS=0\n");
    a = edit_text(text_a, "GATEWAY2.TLSFINGERPRINT=" FX_PIN_TEXT "\n", "GATEWAY2.TLSFINGERPRINT=\n");
    n = oc_cred_adopt_chat_plan(text_a, a, text_b, b, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0,
        "reordered: file 1 of gateway 1 still WS");
    c = choose(n, 0U, GW2, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], WSS) == 0,
        "reordered: file 1 holding gateway 2's record: WSS");

    /* A record in a file no stored profile used for its gateway: only
     * with confirmation (another profile of the same gateway id). */
    a = base_text(text_a);
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 2U, GW2, &automatic);
    expect_true(c == 1U && !automatic && strcmp(chosen[0], WSS) == 0,
        "file 3 with gateway 2's record: pending, never automatic");
    expect_true(choose(n, 2U, "198.51.100.1:1", &automatic) == 0U, "unknown gateway: nothing");

    /* TLS without a pin: never WS instead. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.TLSFINGERPRINT=" FX_PIN_TEXT "\n", "GATEWAY2.TLSFINGERPRINT=\n");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(choose(n, 1U, GW2, &automatic) == 0U, "TLS=1 without pin: no candidate");

    /* ToolTypes without Companion.prefs. */
    tooltypes_conn(&tt, "tt-gateway", 1, FX_PIN_TEXT);
    n = oc_cred_adopt_chat_plan(NULL, 0U, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, "tt-gateway", &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], WSS) == 0,
        "ToolTypes only: GATEWAY_ID over their TLS and pin");
    expect_true(choose(n, 1U, "tt-gateway", &automatic) == 0U, "ToolTypes: the base file only");
    tooltypes_conn(&tt, "", 0, "");
    n = oc_cred_adopt_chat_plan(NULL, 0U, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(n == 0U, "ToolTypes without GATEWAY_ID: 1.0.20 used no record");
    tooltypes_conn(&tt, "tt-gateway", 1, "");
    n = oc_cred_adopt_chat_plan(NULL, 0U, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(n == 0U, "ToolTypes TLS without pin: nothing");

    /* Settings 1.0.20 refused: it used the ToolTypes on the base file. */
    tooltypes_conn(&tt, GW1, 1, FX_PIN_TEXT);
    a = base_text(text_a);
    a = edit_text(text_a, "HISTORY=200\n", "HISTORY=abc\n");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], WSS) == 0,
        "refused file: 1.0.20 used the ToolTypes, they decide");
    c = choose(n, 1U, GW2, &automatic);
    expect_true(c == 1U && !automatic, "refused file: its profiles only with confirmation");
    /* ENV: refused, ENVARC: fine and naming the same: both were used. */
    tooltypes_conn(&tt, GW1, 0, "");
    n = oc_cred_adopt_chat_plan(text_a, a, text_b, b, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, GW1, &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0,
        "ToolTypes and ENVARC: agree: automatic");
    /* An unconfigured profile (no host): 1.0.20 kept the ToolTypes. */
    strcpy(text_a, "FORMAT=1\nACTIVE=1\nGATEWAY1.NAME=Home\nGATEWAY1.HOST=\n");
    a = strlen(text_a);
    expect_true(oc_config_v20_accepts(text_a, a), "an unconfigured profile is accepted");
    tooltypes_conn(&tt, "tt-gateway", 0, "");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    c = choose(n, 0U, "tt-gateway", &automatic);
    expect_true(c == 1U && automatic && strcmp(chosen[0], "ws") == 0,
        "profile without host: the ToolTypes on its file");
    /* A host left empty beside other profiles: 1.0.20 refused the file. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.HOST=gw.example.test\n", "GATEWAY2.HOST=\n");
    expect_true(!oc_config_v20_accepts(text_a, a), "empty host beside others: refused");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, &tt, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(choose(n, 0U, "tt-gateway", &automatic) == 1U && automatic,
        "then the ToolTypes on the base file");

    /* Unknown format: no profile, no ToolTypes either (1.0.20 refused it
     * and used the ToolTypes, which are then the only candidate). */
    a = base_text(text_a);
    a = edit_text(text_a, "FORMAT=1\n", "FORMAT=2\n");
    n = oc_cred_adopt_chat_plan(text_a, a, NULL, 0U, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    expect_true(n == 0U, "FORMAT=2 without ToolTypes: nothing");
    expect_true(oc_cred_adopt_chat_plan("garbage", 7U, NULL, 0U, NULL, entries,
        OC_CRED_ADOPT_ENTRIES_MAX) == 0U, "garbage: nothing");
}

static void test_node_plan(void)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    size_t a;
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, WSS) == 0, "1.0.20 OpenClawNode.prefs WSS");
    a = fixture_text(text_a, fx_node_prefs_ws, sizeof(fx_node_prefs_ws));
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, "ws") == 0, "1.0.20 OpenClawNode.prefs WS");
    a = edit_text(text_a, "TLS=0\n", "tls=0\r\n");
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, "ws") == 0, "any case and CRLF");
    a = fixture_text(text_a, fx_node_prefs_ws, sizeof(fx_node_prefs_ws));
    a = edit_text(text_a, "TLS=0\nTLSFINGERPRINT=\n", "");
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, "ws") == 0, "no TLS= line: WS as the node always did");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    a = edit_text(text_a, "TLS=1\n", "TLS=0\nTLS=1\n");
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, WSS) == 0, "doubled TLS=: the last one");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    a = edit_text(text_a, "TLS=1\n", "TLS=yes\n");
    expect_true(!oc_cred_adopt_node_transport(text_a, a, transport) && transport[0] == '\0',
        "invalid TLS=: the node never ran");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    a = edit_text(text_a, "TLSFINGERPRINT=" FX_PIN_TEXT "\n", "");
    expect_true(!oc_cred_adopt_node_transport(text_a, a, transport),
        "TLS=1 without pin: never WS");
    a = fixture_text(text_a, fx_node_prefs_ws, sizeof(fx_node_prefs_ws));
    a = edit_text(text_a, "TLSFINGERPRINT=\n", "TLSFINGERPRINT=0123\n");
    expect_true(!oc_cred_adopt_node_transport(text_a, a, transport),
        "an invalid pin stops the node also without TLS");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    a = edit_text(text_a, "HOST=gw.example.test\n", "HOST=\n");
    expect_true(!oc_cred_adopt_node_transport(text_a, a, transport), "empty HOST=");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    a = edit_text(text_a, "PORT=18790\n", "PORT=0\n");
    expect_true(!oc_cred_adopt_node_transport(text_a, a, transport), "PORT=0");
    /* A line FGets splits: its second part starts a new "line". */
    memset(text_a, 'x', 383U);
    strcpy(text_a + 383, "TLS=1\nTLSFINGERPRINT=" FX_PIN_TEXT "\n");
    a = strlen(text_a);
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        strcmp(transport, WSS) == 0, "FGets split as the node reads it");
    expect_true(!oc_cred_adopt_node_transport(NULL, 0U, transport), "no prefs");
}

/* --- the record: automatic ------------------------------------------------- */

static void test_upgrade_and_restart(void)
{
    char path[512];
    char adp[512];
    unsigned char image[600];
    size_t image_length;
    path_of(path, "OpenClawChat.credentials");
    sibling(adp, path, ".adp");
    clean(path);
    put(path, fx_chat1_v1, sizeof(fx_chat1_v1));

    expect_true(load(path, GW1, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN, "before: refused");
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "upgrade: adopted");
    expect_true(same_bytes(path, fx_chat1_v1, sizeof(fx_chat1_v1)), "1.0.20 record unchanged");
    expect_true(load(path, GW1, "ws") == OC_CREDSTORE_OK, "used without a token");
    expect_true(oc_credstore_bound_to(path, "ws") && !oc_credstore_bound_to(path, WSS),
        "Settings: paired for WS only");
    image_length = get(adp, image, sizeof(image));
    expect_true(image_length == 476U, "adoption 476 bytes");

    /* Restart with the same settings: unchanged. */
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "restart: same decision");
    expect_true(load(path, GW1, "ws") == OC_CREDSTORE_OK, "restart: used");
    /* Restart after the settings changed: the first decision stays. */
    expect_true(adopt1(path, GW1, WSS, 1) == OC_CREDSTORE_STATE_INVALID, "no rebinding");
    expect_true(adopt2(path, GW1, "ws", WSS) == OC_CREDSTORE_STATE_INVALID,
        "no later widening to pending");
    expect_true(same_bytes(adp, image, image_length), "adoption untouched");
    expect_true(load(path, GW1, WSS) == OC_CREDSTORE_TRANSPORT_MISMATCH, "WSS refused");
    expect_true(load(path, GW2, "ws") == OC_CREDSTORE_GATEWAY_MISMATCH, "other gateway refused");
    expect_true(same_bytes(path, fx_chat1_v1, sizeof(fx_chat1_v1)), "still unchanged");
    clean(path);
}

/* Review of 2a02196: a damaged or unreadable adoption is never replaced,
 * also when the settings meanwhile name another transport. */
static void test_damaged_never_rebound(void)
{
    char path[512];
    char adp[512];
    char inner[600];
    unsigned char image[600];
    size_t length;
    path_of(path, "dmg.credentials");
    sibling(adp, path, ".adp");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt1(path, GW2, WSS, 1) == OC_CREDSTORE_OK, "adopted WSS");
    length = get(adp, image, sizeof(image));
    image[200] ^= 0x01U;
    put(adp, image, length);
    expect_true(load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN, "damaged: not used");
    expect_true(adopt1(path, GW2, "ws", 1) == OC_CREDSTORE_STATE_INVALID,
        "damaged + now WS: refused, not rebound");
    expect_true(adopt1(path, GW2, WSS, 1) == OC_CREDSTORE_STATE_INVALID,
        "damaged + same WSS: refused too");
    expect_true(same_bytes(adp, image, length), "damaged adoption left as it is");
    expect_true(load(path, GW2, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN, "nothing sent either way");
    put(adp, image, 100U);
    expect_true(adopt1(path, GW2, "ws", 1) == OC_CREDSTORE_STATE_INVALID, "truncated: refused");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(mkdir(adp, 0700) == 0, "unreadable adoption");
    sibling(inner, adp, "/x");
    put(inner, "x", 1U);
    expect_true(adopt1(path, GW2, "ws", 1) == OC_CREDSTORE_STATE_INVALID &&
        exists(inner), "unreadable: refused, not removed");
    clean(path);
    /* An adoption of another record image (copied) is never used nor replaced. */
    put(path, fx_chat1_v1, sizeof(fx_chat1_v1));
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "adopt 1");
    length = get(adp, image, sizeof(image));
    put(path, fx_chat1_bootstrap_v1, sizeof(fx_chat1_bootstrap_v1));
    expect_true(load(path, GW1, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN, "stale: not used");
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_STATE_INVALID &&
        same_bytes(adp, image, length), "stale: not replaced");
    clean(path);
}

static void test_wss_no_downgrade_and_targets(void)
{
    char path[512];
    char adp[512];
    path_of(path, "OpenClawChat.credentials.2");
    sibling(adp, path, ".adp");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_GATEWAY_MISMATCH && !exists(adp),
        "never for another gateway, nothing written");
    expect_true(adopt1(path, GW2, "wss:bad", 1) == OC_CREDSTORE_INVALID_ARGUMENT &&
        adopt1(path, GW2, "", 1) == OC_CREDSTORE_INVALID_ARGUMENT &&
        adopt2(path, GW2, WSS, WSS) == OC_CREDSTORE_INVALID_ARGUMENT && !exists(adp),
        "no unknown, empty or doubled transport");
    expect_true(adopt1(path, GW2, WSS, 1) == OC_CREDSTORE_OK, "WSS adopted");
    expect_true(load(path, GW2, "ws") == OC_CREDSTORE_TRANSPORT_MISMATCH &&
        load(path, GW2, WSS_OTHER) == OC_CREDSTORE_TRANSPORT_MISMATCH &&
        load(path, GW2, WSS) == OC_CREDSTORE_OK, "no downgrade, no other pin");
    clean(path);
}

/* --- the record: pending, local confirmation ----------------------------- */

static void test_pending_and_confirm(void)
{
    char path[512];
    char adc[512];
    unsigned char image[600];
    size_t length;
    path_of(path, "pend.credentials");
    sibling(adc, path, ".adc");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK, "pending written");
    expect_true(load(path, GW2, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN, "pending: nothing sent");
    expect_true(!oc_credstore_bound_to(path, "ws") && !oc_credstore_bound_to(path, WSS),
        "pending: not paired");
    expect_true(oc_credstore_adopt_pending(path, GW2, WSS) &&
        oc_credstore_adopt_pending(path, GW2, "ws") &&
        !oc_credstore_adopt_pending(path, GW2, WSS_OTHER) &&
        !oc_credstore_adopt_pending(path, GW1, "ws"), "asked only for a listed connection");
    expect_true(oc_credstore_confirm(path, GW2, WSS_OTHER) == OC_CREDSTORE_STATE_INVALID &&
        !exists(adc), "an unlisted transport is never confirmed");
    /* Restart before the answer: same pending decision; other settings
     * do not change it. */
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK, "restart: pending again");
    expect_true(adopt1(path, GW2, "ws", 1) == OC_CREDSTORE_STATE_INVALID,
        "restart with changed settings: not made automatic");
    expect_true(oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK, "owner confirms WSS");
    expect_true(load(path, GW2, WSS) == OC_CREDSTORE_OK &&
        load(path, GW2, "ws") == OC_CREDSTORE_TRANSPORT_MISMATCH, "used over WSS only");
    expect_true(!oc_credstore_adopt_pending(path, GW2, WSS), "not asked again");
    expect_true(oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK &&
        oc_credstore_confirm(path, GW2, "ws") == OC_CREDSTORE_STATE_INVALID,
        "a confirmation is never changed");
    expect_true(same_bytes(path, fx_chat2_v1, sizeof(fx_chat2_v1)), "record unchanged");
    /* Restart after confirming. */
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK &&
        load(path, GW2, WSS) == OC_CREDSTORE_OK, "restart: still confirmed");

    /* A damaged confirmation: unused and never replaced. */
    length = get(adc, image, sizeof(image));
    image[150] ^= 0x01U;
    put(adc, image, length);
    expect_true(load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN, "damaged: unused");
    expect_true(!oc_credstore_adopt_pending(path, GW2, WSS), "damaged: no new question");
    expect_true(oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_STATE_INVALID &&
        same_bytes(adc, image, length), "damaged confirmation not replaced");
    clean(path);

    /* A confirmation belongs to its adoption image. */
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK &&
        oc_credstore_confirm(path, GW2, "ws") == OC_CREDSTORE_OK, "confirm ws");
    length = get(adc, image, sizeof(image));
    {
        char adp[512];
        sibling(adp, path, ".adp");
        (void)remove(adp);
        expect_true(adopt2(path, GW2, "ws", WSS_OTHER) == OC_CREDSTORE_OK, "other adoption");
        expect_true(load(path, GW2, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN,
            "old confirmation does not apply to another adoption");
    }
    clean(path);

    /* One confirm-only candidate (another profile of the gateway): asked. */
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt1(path, GW2, WSS, 0) == OC_CREDSTORE_OK &&
        load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        oc_credstore_adopt_pending(path, GW2, WSS), "single non-automatic: pending");
    expect_true(oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK &&
        load(path, GW2, WSS) == OC_CREDSTORE_OK, "confirmed");
    clean(path);
}

/* --- failures, writes, v2 --------------------------------------------------- */

static void test_failures(void)
{
    char path[512];
    char adt[512];
    char act[512];
    char adp[512];
    char inner[600];
    path_of(path, "fail.credentials");
    sibling(adt, path, ".adt");
    sibling(act, path, ".act");
    sibling(adp, path, ".adp");
    clean(path);
    put(path, fx_chat1_v1, sizeof(fx_chat1_v1));
    expect_true(mkdir(adt, 0700) == 0, "block temp");
    sibling(inner, adt, "/x");
    put(inner, "x", 1U);
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_IO_ERROR, "write fails");
    expect_true(same_bytes(path, fx_chat1_v1, sizeof(fx_chat1_v1)) && !exists(adp),
        "record kept, no adoption");
    expect_true(load(path, GW1, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN, "nothing sent");
    (void)remove(inner);
    (void)rmdir(adt);
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "the retry adopts");
    clean(path);

    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK, "pending");
    expect_true(mkdir(act, 0700) == 0, "block confirm temp");
    sibling(inner, act, "/x");
    put(inner, "x", 1U);
    expect_true(oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_IO_ERROR &&
        load(path, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        oc_credstore_adopt_pending(path, GW2, WSS), "failed confirm: still pending, nothing sent");
    (void)remove(inner);
    (void)rmdir(act);
    clean(path);

    /* Missing, damaged, version 2. */
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_NOT_FOUND && !exists(adp), "missing");
    put(path, fx_chat1_v1, sizeof(fx_chat1_v1) - 1U);
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_CORRUPT && !exists(adp), "corrupt");
    clean(path);
    {
        oc_credential c;
        expect_true(oc_credential_set(&c, GW1, "v2-token", OC_CREDSTORE_TOKEN_DEVICE) ==
            OC_CREDSTORE_OK && oc_credential_set_transport(&c, WSS) == OC_CREDSTORE_OK &&
            oc_credstore_save(path, &c) == OC_CREDSTORE_OK, "v2 saved");
        oc_credential_wipe(&c);
    }
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_STATE_INVALID && !exists(adp),
        "v2 never adopted");
    expect_true(oc_credstore_confirm(path, GW1, "ws") == OC_CREDSTORE_STATE_INVALID,
        "v2 never confirmed");
    clean(path);

    /* ".bak" of an interrupted AmigaOS commit (#49). */
    {
        char bak[512];
        sibling(bak, path, ".bak");
        put(bak, fx_chat1_v1, sizeof(fx_chat1_v1));
        expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK && !exists(bak) &&
            same_bytes(path, fx_chat1_v1, sizeof(fx_chat1_v1)), ".bak restored, adopted");
    }
    clean(path);
}

static void test_writes_drop_adoption(void)
{
    char path[512];
    char adp[512];
    char adc[512];
    char old[512];
    oc_credential c;
    path_of(path, "w.credentials");
    sibling(adp, path, ".adp");
    sibling(adc, path, ".adc");
    sibling(old, path, ".old");
    clean(path);
    put(path, fx_chat1_bootstrap_v1, sizeof(fx_chat1_bootstrap_v1));
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "bootstrap adopted");
    expect_true(oc_credstore_promote(path, GW1, WSS, "x") == OC_CREDSTORE_TRANSPORT_MISMATCH,
        "promote never over another transport");
    expect_true(oc_credstore_promote(path, GW1, "ws", "promoted") == OC_CREDSTORE_OK &&
        !exists(adp) && load(path, GW1, "ws") == OC_CREDSTORE_OK, "promote: v2, adoption gone");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK &&
        oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK, "confirmed");
    expect_true(oc_credstore_rotate(path, GW2, "ws", "synthetic-device-token-chat-two", "r") ==
        OC_CREDSTORE_TRANSPORT_MISMATCH, "rotate never over the other candidate");
    expect_true(oc_credstore_rotate(path, GW2, WSS, "synthetic-device-token-chat-two",
        "rotated") == OC_CREDSTORE_OK && !exists(adp) && !exists(adc), "rotate: v2, both gone");
    clean(path);
    put(path, fx_chat1_v1, sizeof(fx_chat1_v1));
    expect_true(adopt1(path, GW1, "ws", 1) == OC_CREDSTORE_OK, "adopted");
    expect_true(oc_credential_set(&c, GW1, "new", OC_CREDSTORE_TOKEN_BOOTSTRAP) ==
        OC_CREDSTORE_OK && oc_credential_set_transport(&c, WSS) == OC_CREDSTORE_OK &&
        oc_credstore_install(path, &c) == OC_CREDSTORE_OK, "install");
    oc_credential_wipe(&c);
    expect_true(same_bytes(old, fx_chat1_v1, sizeof(fx_chat1_v1)) && !exists(adp),
        "old record kept as .old, adoption gone");
    clean(path);
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK &&
        oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK, "confirmed");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK && !exists(path) &&
        !exists(adp) && !exists(adc), "Re-pair removes record, adoption, confirmation");
    clean(path);
}

/* --- end to end: an old installation, upgrade, restart -------------------- */

static void adopt_plan(const char *base, unsigned int n)
{
    char transports[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY];
    const char *list[OC_CREDSTORE_ADOPT_MAX];
    char path[512];
    unsigned int slot;
    unsigned int i;
    unsigned int k;
    unsigned int c;
    int automatic;
    for (slot = 0U; slot < 2U; slot++) {
        strcpy(path, base);
        if (slot == 1U) strcat(path, ".2");
        for (i = 0U; i < n; i++) {
            if (entries[i].file_slot != slot) continue;
            c = oc_cred_adopt_choose(entries, n, slot, entries[i].gateway_id, transports,
                &automatic);
            for (k = 0U; k < c; k++) list[k] = transports[k];
            if (c != 0U)
                (void)oc_credstore_adopt(path, entries[i].gateway_id, list, c, automatic);
        }
    }
}

static void test_installation_restart(void)
{
    char base[512];
    char slot2[512];
    char node[512];
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    const char *list[1];
    unsigned int n;
    size_t a;
    size_t b;
    path_of(base, "OpenClawChat.credentials");
    sibling(slot2, base, ".2");
    path_of(node, "credentials.occr");
    clean(base);
    clean(slot2);
    clean(node);
    put(base, fx_chat1_v1, sizeof(fx_chat1_v1));
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1));
    put(node, fx_node_v1, sizeof(fx_node_v1));

    /* First start: ENV: holds a Use without Save (profile 2 over WS). */
    b = base_text(text_b);
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\n");
    n = oc_cred_adopt_chat_plan(text_a, a, text_b, b, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    adopt_plan(base, n);
    expect_true(load(base, GW1, "ws") == OC_CREDSTORE_OK, "profile 1 used at once");
    expect_true(load(slot2, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        load(slot2, GW2, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN, "profile 2: nothing sent");
    expect_true(oc_credstore_adopt_pending(slot2, GW2, "ws"), "profile 2: asked");
    a = fixture_text(text_a, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport), "node transport");
    list[0] = transport;
    expect_true(oc_credstore_adopt(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, list, 1U, 1) ==
        OC_CREDSTORE_OK && load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, WSS) == OC_CREDSTORE_OK,
        "node used over WSS");

    /* Restart after Save switched everything to WS: nothing rebinds. */
    a = base_text(text_a);
    a = edit_text(text_a, "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\n");
    n = oc_cred_adopt_chat_plan(text_a, a, text_a, a, NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    adopt_plan(base, n);
    expect_true(load(slot2, GW2, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN,
        "restart: the saved change does not decide the pending one");
    a = fixture_text(text_a, fx_node_prefs_ws, sizeof(fx_node_prefs_ws));
    a = edit_text(text_a, "HOST=192.0.2.10\nPORT=18789\n", "HOST=gw.example.test\nPORT=18790\n");
    expect_true(oc_cred_adopt_node_transport(text_a, a, transport) &&
        oc_credstore_adopt(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, list, 1U, 1) ==
            OC_CREDSTORE_STATE_INVALID &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, "ws") == OC_CREDSTORE_TRANSPORT_MISMATCH,
        "node: prefs switched to WS later, token not sent over it");
    expect_true(oc_credstore_confirm(slot2, GW2, "ws") == OC_CREDSTORE_OK &&
        load(slot2, GW2, "ws") == OC_CREDSTORE_OK, "owner keeps profile 2 for WS");
    expect_true(load(base, GW1, "ws") == OC_CREDSTORE_OK &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, WSS) == OC_CREDSTORE_OK,
        "after restart: still used");
    expect_true(same_bytes(base, fx_chat1_v1, sizeof(fx_chat1_v1)) &&
        same_bytes(slot2, fx_chat2_v1, sizeof(fx_chat2_v1)) &&
        same_bytes(node, fx_node_v1, sizeof(fx_node_v1)), "all 1.0.20 records unchanged");
    clean(base);
    clean(slot2);
    clean(node);
}

/* --- review of 4a11b38: a decision that fails holds every Save back ------- */

static char stored_env[4096];
static char stored_arc[4096];

/* One start or the retry before a Save, as oc_app_settings_amiga does it:
 * 1 when no record is left open. */
static int start_or_retry(const char *base, const char *slot2, const char *node,
    const char *node_prefs, int node_known)
{
    unsigned int n;
    int settled;
    n = oc_cred_adopt_chat_plan(stored_env, strlen(stored_env), stored_arc, strlen(stored_arc),
        NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
    settled = oc_cred_adopt_decide(base, 0U, entries, n, 1);
    settled = oc_cred_adopt_decide(slot2, 1U, entries, n, 1) && settled;
    settled = oc_cred_adopt_decide_node(node, node_prefs,
        node_prefs != NULL ? strlen(node_prefs) : 0U, node_known) && settled;
    return settled;
}

/* A Save that switches profile 2 and the node to WS, written only when
 * the guard lets it (oc_app_settings_amiga_write). */
static int save_ws(int settled, char *node_prefs)
{
    size_t a;
    if (!settled) return 0;
    a = base_text(stored_env);
    a = edit_text(stored_env, "GATEWAY2.TLS=1\n", "GATEWAY2.TLS=0\n");
    (void)a;
    strcpy(stored_arc, stored_env);
    a = fixture_text(node_prefs, fx_node_prefs_ws, sizeof(fx_node_prefs_ws));
    (void)edit_text(node_prefs, "HOST=192.0.2.10\nPORT=18789\n",
        "HOST=gw.example.test\nPORT=18790\n");
    return 1;
}

static void block(const char *path, const char *suffix)
{
    char dir[600];
    char inner[620];
    sibling(dir, path, suffix);
    expect_true(mkdir(dir, 0700) == 0, "block a temp");
    sibling(inner, dir, "/x");
    put(inner, "x", 1U);
}

static void unblock(const char *path, const char *suffix)
{
    char dir[600];
    char inner[620];
    sibling(dir, path, suffix);
    sibling(inner, dir, "/x");
    (void)remove(inner);
    (void)rmdir(dir);
}

static void test_save_guard(void)
{
    char base[512];
    char slot2[512];
    char node[512];
    char node_prefs[4096];
    int settled;
    path_of(base, "g.credentials");
    sibling(slot2, base, ".2");
    path_of(node, "g.occr");
    clean(base);
    clean(slot2);
    clean(node);
    put(base, fx_chat1_v1, sizeof(fx_chat1_v1));
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1));
    put(node, fx_node_v1, sizeof(fx_node_v1));
    base_text(stored_env);
    base_text(stored_arc);
    fixture_text(node_prefs, fx_node_prefs_wss, sizeof(fx_node_prefs_wss));

    /* Start: the decisions for profile 2 and the node cannot be written. */
    block(slot2, ".adt");
    block(node, ".adt");
    settled = start_or_retry(base, slot2, node, node_prefs, 1);
    expect_true(!settled, "start: two records left open");
    {
        unsigned int n = oc_cred_adopt_chat_plan(stored_env, strlen(stored_env), stored_arc,
            strlen(stored_arc), NULL, entries, OC_CRED_ADOPT_ENTRIES_MAX);
        expect_true(!oc_cred_adopt_decide(slot2, 1U, entries, n, 1),
            "the chat record alone reports open");
        expect_true(!oc_cred_adopt_decide_node(node, node_prefs, strlen(node_prefs), 1),
            "the node record alone reports open");
    }
    expect_true(load(base, GW1, "ws") == OC_CREDSTORE_OK, "profile 1 decided anyway");
    expect_true(load(slot2, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN,
        "open records: nothing sent");
    /* Save: the retry fails again, so nothing is written. */
    settled = start_or_retry(base, slot2, node, node_prefs, 1);
    expect_true(!save_ws(settled, node_prefs), "Save refused while a record is open");
    expect_true(strstr(stored_env, "GATEWAY2.TLS=1\n") != NULL &&
        strstr(node_prefs, "TLS=1\n") != NULL, "Companion.prefs and node prefs unchanged");
    /* Restart, the files writable again: decided from the original files. */
    unblock(slot2, ".adt");
    unblock(node, ".adt");
    settled = start_or_retry(base, slot2, node, node_prefs, 1);
    expect_true(settled, "restart: the retry decides everything");
    expect_true(load(slot2, GW2, WSS) == OC_CREDSTORE_OK &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, WSS) == OC_CREDSTORE_OK,
        "the earlier WSS pairings are used");
    /* Now the Save goes through; the next start never rebinds. */
    expect_true(save_ws(settled, node_prefs), "Save written once settled");
    settled = start_or_retry(base, slot2, node, node_prefs, 1);
    expect_true(settled, "start after the Save: settled");
    expect_true(load(slot2, GW2, "ws") == OC_CREDSTORE_TRANSPORT_MISMATCH &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, "ws") == OC_CREDSTORE_TRANSPORT_MISMATCH,
        "the WSS token is never bound to WS");
    expect_true(same_bytes(slot2, fx_chat2_v1, sizeof(fx_chat2_v1)) &&
        same_bytes(node, fx_node_v1, sizeof(fx_node_v1)), "records unchanged");
    clean(base);
    clean(slot2);
    clean(node);

    /* Unreadable settings or node prefs (busy): open, never guessed. */
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1));
    put(node, fx_node_v1, sizeof(fx_node_v1));
    expect_true(!oc_cred_adopt_decide(slot2, 1U, entries, 0U, 0), "settings busy: open");
    expect_true(!oc_cred_adopt_decide_node(node, NULL, 0U, 0), "node prefs busy: open");
    clean(slot2);
    clean(node);

    /* Nothing named for it: decided "none", so a later configuration can
     * never adopt it (and it never holds a Save back). */
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1));
    strcpy(stored_env, "FORMAT=1\nACTIVE=1\nGATEWAY1.NAME=Home\nGATEWAY1.HOST=192.0.2.10\n");
    {
        unsigned int n = oc_cred_adopt_chat_plan(stored_env, strlen(stored_env), NULL, 0U, NULL,
            entries, OC_CRED_ADOPT_ENTRIES_MAX);
        expect_true(oc_cred_adopt_decide(slot2, 1U, entries, n, 1), "none: settled");
        expect_true(load(slot2, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN &&
            !oc_credstore_adopt_pending(slot2, GW2, WSS), "none: not used, not asked");
        base_text(stored_env);
        n = oc_cred_adopt_chat_plan(stored_env, strlen(stored_env), NULL, 0U, NULL, entries,
            OC_CRED_ADOPT_ENTRIES_MAX);
        expect_true(oc_cred_adopt_decide(slot2, 1U, entries, n, 1) &&
            load(slot2, GW2, WSS) == OC_CREDSTORE_TRANSPORT_UNKNOWN,
            "a profile added later does not adopt it");
        expect_true(oc_credstore_confirm(slot2, GW2, WSS) == OC_CREDSTORE_STATE_INVALID,
            "none is never confirmed");
    }
    clean(slot2);
    /* Node prefs missing or unusable: none. */
    put(node, fx_node_v1, sizeof(fx_node_v1));
    expect_true(oc_cred_adopt_decide_node(node, NULL, 0U, 1) &&
        load(node, OC_CRED_ADOPT_NODE_GATEWAY_ID, "ws") == OC_CREDSTORE_TRANSPORT_UNKNOWN,
        "no node prefs: none");
    clean(node);

    /* Never held back: no credentials, version 2, damaged. */
    expect_true(oc_cred_adopt_decide(slot2, 1U, entries, 0U, 0) &&
        oc_cred_adopt_decide_node(node, NULL, 0U, 0), "missing records: settled");
    {
        oc_credential c;
        expect_true(oc_credential_set(&c, GW2, "v2", OC_CREDSTORE_TOKEN_DEVICE) ==
            OC_CREDSTORE_OK && oc_credential_set_transport(&c, WSS) == OC_CREDSTORE_OK &&
            oc_credstore_save(slot2, &c) == OC_CREDSTORE_OK, "v2");
        oc_credential_wipe(&c);
    }
    expect_true(oc_cred_adopt_decide(slot2, 1U, entries, 0U, 0), "version 2: settled");
    clean(slot2);
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1) - 3U);
    expect_true(oc_cred_adopt_decide(slot2, 1U, entries, 0U, 0), "damaged record: settled");
    clean(slot2);
    /* An unreadable adoption counts as a decision (never replaced). */
    put(slot2, fx_chat2_v1, sizeof(fx_chat2_v1));
    block(slot2, ".adp");
    expect_true(oc_cred_adopt_decide(slot2, 1U, entries, 0U, 0), "unreadable .adp: settled");
    unblock(slot2, ".adp");
    clean(slot2);
}

static void test_longest_path(void)
{
    char dir[512];
    char path[512];
    size_t length;
    strcpy(dir, prefix);
    strcat(dir, "d");
    while (strlen(dir) < 300U) strcat(dir, "d");
    if (mkdir(dir, 0700) != 0) { expect_true(0, "long dir"); return; }
    strcpy(path, dir);
    strcat(path, "/");
    length = strlen(path);
    while (length < 507U) path[length++] = 'p';
    path[length] = '\0';
    put(path, fx_chat2_v1, sizeof(fx_chat2_v1));
    expect_true(adopt2(path, GW2, WSS, "ws") == OC_CREDSTORE_OK &&
        oc_credstore_confirm(path, GW2, WSS) == OC_CREDSTORE_OK &&
        load(path, GW2, WSS) == OC_CREDSTORE_OK, "longest path: adopt and confirm");
    expect_true(oc_credstore_forget(path) == OC_CREDSTORE_OK, "forget at the longest path");
    clean(path);
    (void)rmdir(dir);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0' || strlen(tmp) + 40U > sizeof(prefix)) {
        fprintf(stderr, "FAIL: TMPDIR\n");
        return 1;
    }
    strcpy(prefix, tmp);
    if (prefix[strlen(prefix) - 1U] != '/') strcat(prefix, "/");
    strcat(prefix, "oc-cred117-XXXXXX");
    if (mkdtemp(prefix) == NULL) {
        fprintf(stderr, "FAIL: mkdtemp\n");
        return 1;
    }
    strcat(prefix, "/");
    test_v20_oracle();
    test_chat_plan();
    test_node_plan();
    test_upgrade_and_restart();
    test_damaged_never_rebound();
    test_wss_no_downgrade_and_targets();
    test_pending_and_confirm();
    test_failures();
    test_writes_drop_adoption();
    test_installation_restart();
    test_save_guard();
    test_longest_path();
    prefix[strlen(prefix) - 1U] = '\0';
    if (rmdir(prefix) != 0) {
        fprintf(stderr, "FAIL: scratch not empty\n");
        failures++;
    }
    if (failures != 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_cred_adopt: ok\n");
    return 0;
}
