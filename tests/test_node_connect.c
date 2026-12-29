#include <stdio.h>
#include <string.h>

#include "openclaw/oc_node_connect.h"

static int contains(const char *text, const char *needle)
{
    if (strstr(text, needle) == NULL) {
        fprintf(stderr, "missing: %s\n", needle);
        return 0;
    }
    return 1;
}

static int excludes(const char *text, const char *needle)
{
    if (strstr(text, needle) != NULL) {
        fprintf(stderr, "unexpected: %s\n", needle);
        return 0;
    }
    return 1;
}

/*
 * Gateway 2026.10 hello-ok frames exceed 1600 JSON elements and 26 KiB, with
 * auth after the snapshot. 0.8.4 rejected them because it tokenized the whole
 * frame into 1024 tokens; the node must accept any snapshot size.
 */
static char large_hello[65536];
static size_t large_used;

static void append(const char *text)
{
    size_t length;
    length = strlen(text);
    memcpy(large_hello + large_used, text, length);
    large_used += length;
    large_hello[large_used] = '\0';
}

static void append_number(unsigned long value)
{
    char digits[16];
    unsigned int count;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL);
    while (count > 0U) large_hello[large_used++] = digits[--count];
    large_hello[large_used] = '\0';
}

static int large_snapshot_hello(void)
{
    unsigned int i;
    oc_node_hello_auth auth;
    large_used = 0U;
    append("{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\","
        "\"protocol\":4,\"features\":{\"methods\":[");
    for (i = 0U; i < 600U; i++) {
        append(i == 0U ? "\"method." : ",\"method.");
        append_number(i);
        append("\"");
    }
    append("]},\"snapshot\":{\"presence\":[");
    for (i = 0U; i < 150U; i++) {
        append(i == 0U ? "{\"host\":\"client-" : ",{\"host\":\"client-");
        append_number(i);
        append("\",\"ts\":");
        append_number((unsigned long)i * 1000UL);
        append(",\"tags\":[\"a\",\"b\\\"}\"],"
            "\"deep\":{\"a\":{\"b\":{\"c\":{\"d\":[1,2.5e3,-0,null,false]}}}}}");
    }
    append("],\"health\":{\"ok\":true}},\"auth\":{\"method\":\"device-token\",\"role\":\"node\","
        "\"scopes\":[],\"deviceToken\":\"after-snapshot-token\",\"issuedAtMs\":1793200000000},"
        "\"policy\":{\"maxPayload\":26214400}}}\n");
    if (large_used < 20000U) {
        fprintf(stderr, "large hello fixture too small: %lu\n", (unsigned long)large_used);
        return 0;
    }
    if (oc_node_connect_parse_hello_auth(large_hello, large_used, &auth) != OC_OK ||
        !auth.has_device_token || strcmp(auth.device_token, "after-snapshot-token") != 0) {
        fprintf(stderr, "large hello rejected\n");
        return 0;
    }
    return 1;
}

static int rejects(const char *hello)
{
    oc_node_hello_auth auth;
    if (oc_node_connect_parse_hello_auth(hello, strlen(hello), &auth) != OC_INVALID_ARGUMENT ||
        auth.has_device_token) {
        fprintf(stderr, "accepted: %s\n", hello);
        return 0;
    }
    return 1;
}

static int malformed_hellos(void)
{
    return
        rejects("{\"ok\":false,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"},\"auth\":{\"role\":\"node\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"},\"x\":[1,}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"x\":tru,\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}} trailing") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"x\":\"\001\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"x\":[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]],\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}}}") &&
        rejects("{\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"deviceToken\":\"t\"}") &&
        rejects("[{\"type\":\"hello-ok\"}]");
}

/* #52: a later login with a stored device token needs no deviceToken in
   hello-ok, and a different one is rotated, not dropped. */
static int hello_steps(void)
{
    const char *without = "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"scopes\":[]}}}";
    const char *with = "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"scopes\":[],\"deviceToken\":\"dev-B\"}}}";
    oc_node_hello_auth none;
    oc_node_hello_auth issued;
    if (oc_node_connect_parse_hello_auth(without, strlen(without), &none) != OC_OK ||
        none.has_device_token) return 0;
    if (oc_node_connect_parse_hello_auth(with, strlen(with), &issued) != OC_OK ||
        !issued.has_device_token) return 0;
    /* Bootstrap or pending: the device token is required. */
    if (oc_node_connect_hello_step(0, "boot", &none) != OC_NODE_HELLO_REJECT ||
        oc_node_connect_hello_step(0, "boot", &issued) != OC_NODE_HELLO_STORE ||
        oc_node_connect_hello_step(0, NULL, &issued) != OC_NODE_HELLO_STORE) return 0;
    /* Stored device token: absent or same keeps, a new one rotates. */
    if (oc_node_connect_hello_step(1, "dev-A", &none) != OC_NODE_HELLO_KEEP ||
        oc_node_connect_hello_step(1, "dev-B", &issued) != OC_NODE_HELLO_KEEP ||
        oc_node_connect_hello_step(1, "dev-A", &issued) != OC_NODE_HELLO_ROTATE) return 0;
    if (oc_node_connect_hello_step(1, NULL, &issued) != OC_NODE_HELLO_REJECT ||
        oc_node_connect_hello_step(1, "dev-A", NULL) != OC_NODE_HELLO_REJECT) return 0;
    return 1;
}

int main(void)
{
    static const unsigned char seed[OC_IDENTITY_SEED_BYTES] = {
        0U,1U,2U,3U,4U,5U,6U,7U,8U,9U,10U,11U,12U,13U,14U,15U,
        16U,17U,18U,19U,20U,21U,22U,23U,24U,25U,26U,27U,28U,29U,30U,31U
    };
    const char *hello = "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"scopes\":[],\"deviceToken\":\"rotated-node-token\"}}}";
    char output[8192];
    size_t used;
    unsigned int i;
    oc_identity identity;
    oc_node_hello_auth auth;
    if (oc_identity_from_seed(&identity, seed) != OC_IDENTITY_OK) return 1;
    if (oc_node_connect_build_request(output, sizeof(output), &identity, "nonce-1", "1234567890", "1", "1.0.0", "Workbench Amiga", OC_NODE_AUTH_BOOTSTRAP_TOKEN, "setup-code") != OC_OK) return 1;
    if (!contains(output, "\"mode\":\"node\"") || !contains(output, "\"role\":\"node\"") ||
        !contains(output, "\"scopes\":[]") || !contains(output, "\"bootstrapToken\":\"setup-code\"") ||
        !contains(output, "\"caps\":[\"file\",\"system\",\"screen\"]") ||
        !excludes(output, "\"file.fetch\"") || !excludes(output, "\"file.write\"") ||
        !contains(output, "\"fs.readFile\"") || !contains(output, "\"fs.writeFile\"") ||
        !contains(output, "\"system.run\"") || !contains(output, "\"screen.snapshot\"")) return 1;
    if (oc_node_connect_parse_hello_auth(hello, strlen(hello), &auth) != OC_OK ||
        !auth.has_device_token || strcmp(auth.device_token, "rotated-node-token") != 0) return 1;
    strcpy(output, "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"node\",\"scopes\":[],\"deviceToken\":\"large-snapshot-token\"},\"snapshot\":[");
    used = strlen(output);
    for (i = 0U; i < 300U; i++) {
        if (i != 0U) output[used++] = ',';
        memcpy(output + used, "{\"value\":true}", 14U);
        used += 14U;
    }
    memcpy(output + used, "]}}", 3U);
    used += 3U;
    output[used] = '\0';
    if (oc_node_connect_parse_hello_auth(output, used, &auth) != OC_OK ||
        !auth.has_device_token || strcmp(auth.device_token, "large-snapshot-token") != 0) return 1;
    if (!large_snapshot_hello() || !malformed_hellos()) return 1;
    hello = "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"auth\":{\"role\":\"operator\",\"scopes\":[],\"deviceToken\":\"wrong-role-token\"}}}";
    if (oc_node_connect_parse_hello_auth(hello, strlen(hello), &auth) != OC_INVALID_ARGUMENT) return 1;
    if (oc_node_connect_build_request(output, 32U, &identity, "nonce-1", "1234567890", "1", "1.0.0", "Workbench Amiga", OC_NODE_AUTH_DEVICE_TOKEN, "paired-token") != OC_BUFFER_TOO_SMALL) return 1;
    if (!hello_steps()) return 1;
    printf("node connect, capability surface and token rotation parse: OK\n");
    return 0;
}
