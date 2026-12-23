#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_connect.h"

/*
 * Audit of every hand-built Gateway request outside node.invoke: each
 * builder gets values with quotes, backslashes, control characters and
 * multi-byte UTF-8, and its output must be one strictly valid JSON document
 * whose fields decode back to the inputs. With OC_JSON_BUILDER_DUMP set each
 * document is also appended there, for scripts/check-json-builders.mjs
 * (Node's JSON.parse).
 */

static int failures = 0;
static unsigned int documents = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static const char *tricky = "Zitat \"x\" \\ Backslash\n\tTab \x01 \xc3\xa4\xc3\xb6\xc3\xbc\xc3\x9f \xf0\x9f\x98\x80 }]";

/* Decoded string at a dotted path ("params.message"), or NULL. */
static int field_equals(const char *json, const char *path, const char *want)
{
    static oc_json_token tokens[512];
    static char value[4096];
    char key[64];
    unsigned int count;
    unsigned int object;
    unsigned int index;
    const char *cursor;
    if (oc_json_parse(json, strlen(json), tokens, 512U, 16U, &count) != OC_JSON_OK) return 0;
    object = 0U;
    cursor = path;
    for (;;) {
        const char *dot;
        size_t length;
        dot = strchr(cursor, '.');
        length = dot != NULL ? (size_t)(dot - cursor) : strlen(cursor);
        memcpy(key, cursor, length);
        key[length] = '\0';
        if (oc_json_object_get(json, tokens, count, object, key, &index) != OC_JSON_OK) return 0;
        if (dot == NULL) break;
        object = index;
        cursor = dot + 1;
    }
    if (tokens[index].type != OC_JSON_STRING) return 0;
    if (oc_json_copy_string(json, &tokens[index], value, sizeof(value)) != OC_JSON_OK) return 0;
    return strcmp(value, want) == 0;
}

static void check(const char *name, oc_result built, const char *json)
{
    static oc_json_token tokens[512];
    unsigned int count;
    const char *dump_path;
    documents++;
    expect_true(built == OC_OK, name);
    if (built != OC_OK) return;
    expect_true(oc_json_parse(json, strlen(json), tokens, 512U, 16U, &count) == OC_JSON_OK &&
        tokens[0].type == OC_JSON_OBJECT && tokens[0].end == (int)strlen(json), name);
    dump_path = getenv("OC_JSON_BUILDER_DUMP");
    if (dump_path != NULL && dump_path[0] != '\0') {
        FILE *dump;
        dump = fopen(dump_path, "ab");
        if (dump != NULL) {
            fprintf(dump, "%s\t%s\n", name, json);
            fclose(dump);
        }
    }
}

int main(void)
{
    static char out[16384];
    static unsigned char seed[32];
    oc_identity identity;
    oc_connect_request connect;
    unsigned int i;

    check("chat.send", oc_build_chat_send_request(out, sizeof(out), "2", "agent:main:main", tricky, "idem-1"), out);
    expect_true(field_equals(out, "params.message", tricky), "chat.send message round-trips");
    check("chat.history", oc_build_chat_history_request(out, sizeof(out), "3", "agent:\"main\":main", 200U, 32768U), out);
    expect_true(field_equals(out, "params.sessionKey", "agent:\"main\":main"), "chat.history key round-trips");
    check("chat.history page", oc_build_chat_history_page_request(out, sizeof(out), "4", "main", 50U, 16384U, 196UL), out);
    check("sessions.list", oc_build_sessions_list_request(out, sizeof(out), "5", 64U), out);
    expect_true(strstr(out, "\"agentId\"") == NULL,
        "sessions.list stays unscoped like the Mac roster");
    check("sessions.create", oc_build_sessions_create_request(out, sizeof(out), "6", "agent:main:amiga-0123", tricky), out);
    expect_true(field_equals(out, "params.parentSessionKey", tricky), "sessions.create parent round-trips");
    check("sessions.create root", oc_build_sessions_create_request(out, sizeof(out), "7", "amiga-0123", ""), out);
    check("sessions.rename", oc_build_sessions_rename_request(out, sizeof(out), "8", "main", tricky), out);
    expect_true(field_equals(out, "params.label", tricky), "sessions.patch label round-trips");
    check("chat.abort", oc_build_chat_abort_request(out, sizeof(out), "9", "main", "run\\\"1"), out);
    expect_true(field_equals(out, "params.runId", "run\\\"1"), "chat.abort run id round-trips");
    check("sessions.messages.subscribe", oc_build_sessions_messages_subscribe_request(out, sizeof(out), "10", tricky), out);

    memset(&connect, 0, sizeof(connect));
    connect.request_id = "1";
    connect.client_version = "0.6.13";
    connect.auth_token = "tok\"en";
    connect.device_id = "abc";
    connect.public_key = "pk";
    connect.signature = "sig";
    connect.signed_at_ms = "1712345678901";
    connect.nonce = "n\\once";
    check("connect", oc_build_connect_request(out, sizeof(out), &connect), out);
    check("connect device token", oc_build_connect_request_with_auth_field(out, sizeof(out), &connect, "deviceToken"), out);

    for (i = 0U; i < sizeof(seed); i++) seed[i] = (unsigned char)i;
    expect_true(oc_identity_from_seed(&identity, seed) == OC_IDENTITY_OK, "identity");
    check("node connect bootstrap", oc_node_connect_build_request(out, sizeof(out), &identity, "nonce-1",
        "1234567890", "1", "0.6.13", "Workbench \"Amiga\" \xc3\xa4", OC_NODE_AUTH_BOOTSTRAP_TOKEN, "setup-code"), out);
    expect_true(field_equals(out, "params.client.displayName", "Workbench \"Amiga\" \xc3\xa4"),
        "node display name round-trips");
    check("node connect shared", oc_node_connect_build_request(out, sizeof(out), &identity, "nonce-1",
        "1234567890", "1", "0.6.13", "Workbench Amiga", OC_NODE_AUTH_SHARED_TOKEN, "shared"), out);
    check("node connect device", oc_node_connect_build_request(out, sizeof(out), &identity, "nonce-1",
        "1234567890", "1", "0.6.13", "Workbench Amiga", OC_NODE_AUTH_DEVICE_TOKEN, "device"), out);

    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_json_builders: all tests passed (%u documents)\n", documents);
    return 0;
}
