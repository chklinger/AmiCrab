#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_token_file.h"

/*
 * #4/#5: the pending bootstrap token files. A token reaches only
 * the Gateway it was typed for: not a profile that takes the slot later,
 * not the same profile after its address changed, also not after a
 * reboot that brings back the ENVARC: list. Benutzen never loses another
 * Gateway's pending token; only Speichern prunes.
 */

#define A "a:1#ws"
#define B "b:2#ws"
#define C "c:3#ws"
#define X "x:1#ws"
#define Z "z:9#ws"
#define PIN "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
#define A_TLS "a:1#wss:" PIN

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static char file[OC_TOKEN_FILE_CAPACITY];
static char next[OC_TOKEN_FILE_CAPACITY];
static char token[OC_CREDSTORE_TOKEN_CAPACITY];

/* file = next (what a rewrite would store). */
static void store(void)
{
    memcpy(file, next, sizeof(file));
}

static oc_token_match find(const char *gateway, int allow_legacy)
{
    return oc_token_file_find(file, strlen(file), gateway, allow_legacy, token, sizeof(token));
}

static int found(const char *gateway, int allow_legacy, const char *expected)
{
    oc_token_match match;
    match = find(gateway, allow_legacy);
    if (expected == NULL) return match == OC_TOKEN_NONE && token[0] == '\0';
    return match != OC_TOKEN_NONE && strcmp(token, expected) == 0;
}

static void test_validity(void)
{
    char longest[OC_TOKEN_BINDING_CAPACITY + 8U];
    CHECK(oc_token_binding_valid("a:18789#ws"));
    CHECK(oc_token_binding_valid(A_TLS));
    CHECK(oc_token_binding_valid("[fe80::1]:1#ws"));
    /* Not a binding: the interim build's "host:port", the orphan, wrong
     * transports or pins, no port, blanks. */
    CHECK(!oc_token_binding_valid("a:18789"));
    CHECK(!oc_token_binding_valid(OC_TOKEN_FILE_ORPHAN));
    CHECK(!oc_token_binding_valid(""));
    CHECK(!oc_token_binding_valid(NULL));
    CHECK(!oc_token_binding_valid("a:1#tls"));
    CHECK(!oc_token_binding_valid("a:1#wss:"));
    CHECK(!oc_token_binding_valid("a:1#wss:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CHECK(!oc_token_binding_valid("a:1#wss:" PIN "0"));
    CHECK(!oc_token_binding_valid("a#ws"));
    CHECK(!oc_token_binding_valid(":1#ws"));
    CHECK(!oc_token_binding_valid("a:#ws"));
    CHECK(!oc_token_binding_valid("a:123456#ws"));
    CHECK(!oc_token_binding_valid("a:1x#ws"));
    CHECK(!oc_token_binding_valid("a#b:1#ws"));
    CHECK(!oc_token_binding_valid("a b:1#ws"));
    CHECK(!oc_token_binding_valid("a\t:1#ws"));
    memset(longest, 'h', sizeof(longest));
    strcpy(longest + OC_TOKEN_BINDING_MAX - 8U, ":1#ws");
    CHECK(strlen(longest) == OC_TOKEN_BINDING_MAX - 3U);
    CHECK(oc_token_binding_valid(longest));
    memset(longest, 'h', sizeof(longest));
    strcpy(longest + OC_TOKEN_BINDING_MAX - 4U, ":1#ws");
    CHECK(!oc_token_binding_valid(longest));
    CHECK(oc_token_file_valid_token("abc-DEF_123"));
    CHECK(!oc_token_file_valid_token("abc def"));
    CHECK(!oc_token_file_valid_token("abc\n"));
    CHECK(!oc_token_file_valid_token(""));
}

/* Review #5: the binding carries transport and pin. */
static void test_binding_of(void)
{
    char id[OC_TOKEN_BINDING_CAPACITY];
    char host[OC_CREDSTORE_GATEWAY_ID_MAX + 2U];
    CHECK(oc_token_binding_of("gw.local", 18789U, 0, "", id, sizeof(id)));
    CHECK(strcmp(id, "gw.local:18789#ws") == 0);
    /* A pin of a plain connection is not part of it. */
    CHECK(oc_token_binding_of("gw.local", 18789U, 0, PIN, id, sizeof(id)));
    CHECK(strcmp(id, "gw.local:18789#ws") == 0);
    /* TLS: the canonical pin, whatever the spelling. */
    CHECK(oc_token_binding_of("gw.local", 443U, 1,
        "01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef",
        id, sizeof(id)));
    CHECK(strcmp(id, "gw.local:443#wss:" PIN) == 0);
    CHECK(oc_token_binding_valid(id));
    /* TLS without a valid pin, no host, bad port: none (id ""). */
    CHECK(!oc_token_binding_of("gw.local", 443U, 1, "", id, sizeof(id)));
    CHECK(id[0] == '\0');
    CHECK(!oc_token_binding_of("gw.local", 443U, 1, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("gw.local", 443U, 1, "0123", id, sizeof(id)));
    CHECK(!oc_token_binding_of("", 1U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of(NULL, 1U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("gw", 0U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("gw", 65536U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("g w", 1U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("g#w", 1U, 0, NULL, id, sizeof(id)));
    CHECK(!oc_token_binding_of("gw", 1U, 0, NULL, id, 6U));
    CHECK(id[0] == '\0');
    CHECK(oc_token_binding_of("gw", 65535U, 0, NULL, id, sizeof(id)));
    CHECK(strcmp(id, "gw:65535#ws") == 0);
    /* The longest host still fits with a pin. */
    memset(host, 'h', sizeof(host));
    host[OC_CREDSTORE_GATEWAY_ID_MAX - 6U] = '\0';
    CHECK(oc_token_binding_of(host, 65535U, 1, PIN, id, sizeof(id)));
    CHECK(strlen(id) == OC_CREDSTORE_GATEWAY_ID_MAX + 5U + 64U);
    /* Another transport or pin is another binding. */
    strcpy(file, "BIND " A_TLS " tok-tls\n");
    CHECK(found(A_TLS, 0, "tok-tls"));
    CHECK(found(A, 1, NULL));
    CHECK(found("a:1#wss:1123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF", 1,
        NULL));
    /* Entries of the unreleased interim build ("host:port", no
     * transport) are kept but never found. */
    strcpy(file, "BIND a:1 interim\n");
    CHECK(found(A, 1, NULL));
    CHECK(found(A_TLS, 1, NULL));
    CHECK(oc_token_file_keep(file, strlen(file), A, 1, next, sizeof(next)) == 1);
    CHECK(next[0] == '\0');
}

static void test_find(void)
{
    /* An older file or the installer's copy: one unbound line. */
    strcpy(file, "legacy-token\r\n");
    CHECK(found(A, 1, "legacy-token"));
    CHECK(find(A, 1) == OC_TOKEN_LEGACY);
    /* Never for a Gateway switch (rebinding needs a bound token). */
    CHECK(found(A, 0, NULL));
    /* Bound entries: only their Gateway, before any unbound line. */
    strcpy(file, "legacy\nBIND a:1#ws tok-a\nBIND b:2#ws tok-b\n");
    CHECK(found(A, 0, "tok-a"));
    CHECK(find(A, 1) == OC_TOKEN_BOUND);
    CHECK(found(B, 1, "tok-b"));
    CHECK(found(C, 0, NULL));
    CHECK(found(C, 1, "legacy"));
    /* Prefixes are not matches. */
    CHECK(found("a:#ws", 0, NULL));
    CHECK(found("a:11#ws", 0, NULL));
    /* No terminating newline; a line cut off by length. */
    strcpy(file, "BIND a:1#ws tok-a");
    CHECK(found(A, 0, "tok-a"));
    /* Cut before its token: a malformed binding, not a token. */
    CHECK(oc_token_file_find(file, 11U, A, 1, token, sizeof(token)) == OC_TOKEN_NONE);
    CHECK(oc_token_file_find(file, 13U, A, 1, token, sizeof(token)) == OC_TOKEN_BOUND);
    CHECK(strcmp(token, "t") == 0);
    /* Malformed bindings are never tokens, not even unbound ones. */
    strcpy(file, "BIND a:1#ws\nBIND  tok\nBIND a:1#ws two words\n");
    CHECK(found(A, 1, NULL));
    /* A token that does not fit the caller's buffer is not half-returned. */
    strcpy(file, "BIND a:1#ws 0123456789\n");
    CHECK(oc_token_file_find(file, strlen(file), A, 1, token, 5U) == OC_TOKEN_NONE);
    CHECK(token[0] == '\0');
    /* No file. */
    CHECK(oc_token_file_find(NULL, 0U, A, 1, token, sizeof(token)) == OC_TOKEN_NONE);
    CHECK(oc_token_file_find("", 0U, "", 1, token, sizeof(token)) == OC_TOKEN_NONE);
}

static void test_put(void)
{
    unsigned int i;
    char gateway[12];
    /* Into no file. */
    CHECK(oc_token_file_put(NULL, 0U, A, "tok-a", next, sizeof(next)));
    CHECK(strcmp(next, "BIND a:1#ws tok-a\n") == 0);
    store();
    /* Another Gateway is added, the same one replaced; the rest stays. */
    CHECK(oc_token_file_put(file, strlen(file), B, "tok-b", next, sizeof(next)));
    store();
    CHECK(oc_token_file_put(file, strlen(file), A, "tok-a2", next, sizeof(next)));
    store();
    CHECK(strcmp(file, "BIND a:1#ws tok-a2\nBIND b:2#ws tok-b\n") == 0);
    /* An unbound line stays as it is (its owner decides). */
    strcpy(file, "legacy\r\n\n");
    CHECK(oc_token_file_put(file, strlen(file), A, "tok-a", next, sizeof(next)));
    CHECK(strcmp(next, "legacy\nBIND a:1#ws tok-a\n") == 0);
    /* Duplicates of one Gateway collapse into the new entry. */
    strcpy(file, "BIND a:1#ws x\nBIND a:1#ws y\n");
    CHECK(oc_token_file_put(file, strlen(file), A, "z", next, sizeof(next)));
    CHECK(strcmp(next, "BIND a:1#ws z\n") == 0);
    /* Refused: no Gateway, a token with blanks, no room. */
    CHECK(!oc_token_file_put(file, strlen(file), "", "z", next, sizeof(next)));
    CHECK(next[0] == '\0');
    CHECK(!oc_token_file_put(file, strlen(file), A, "z z", next, sizeof(next)));
    CHECK(!oc_token_file_put(file, strlen(file), A, "z", next, 8U));
    CHECK(next[0] == '\0');
    /* Bounded: a full file takes no further Gateway (nothing is pushed
     * out), but an existing entry can still be replaced. */
    file[0] = '\0';
    for (i = 0U; i < OC_TOKEN_FILE_ENTRIES_MAX; i++) {
        strcpy(gateway, "g0:1#ws");
        gateway[1] = (char)('0' + i);
        CHECK(oc_token_file_put(file, strlen(file), gateway, "t", next, sizeof(next)));
        store();
    }
    CHECK(!oc_token_file_put(file, strlen(file), "new:1#ws", "t", next, sizeof(next)));
    CHECK(oc_token_file_put(file, strlen(file), "g3:1#ws", "t2", next, sizeof(next)));
    store();
    CHECK(found("g3:1#ws", 0, "t2"));
    CHECK(found("g0:1#ws", 0, "t"));
}

static void test_largest(void)
{
    char gateway[OC_TOKEN_BINDING_CAPACITY];
    char value[OC_CREDSTORE_TOKEN_CAPACITY];
    char host[OC_CREDSTORE_GATEWAY_ID_MAX];
    unsigned int i;
    memset(value, 't', OC_CREDSTORE_TOKEN_MAX);
    value[OC_CREDSTORE_TOKEN_MAX] = '\0';
    file[0] = '\0';
    for (i = 0U; i < OC_TOKEN_FILE_ENTRIES_MAX; i++) {
        memset(host, 'h', sizeof(host));
        host[OC_CREDSTORE_GATEWAY_ID_MAX - 6U] = '\0';
        host[0] = (char)('0' + i);
        CHECK(oc_token_binding_of(host, 65535U, 1, PIN, gateway, sizeof(gateway)));
        CHECK(strlen(gateway) == OC_TOKEN_BINDING_MAX);
        CHECK(oc_token_file_put(file, strlen(file), gateway, value, next, sizeof(next)));
        store();
    }
    /* The fullest file fits the capacity the readers use. */
    CHECK(strlen(file) < OC_TOKEN_FILE_CAPACITY);
    gateway[0] = '5';
    CHECK(found(gateway, 0, value));
}

static void test_consume_and_forget(void)
{
    /* After pairing: only the token it used goes. */
    strcpy(file, "legacy\nBIND a:1#ws tok-a\nBIND b:2#ws tok-b\n");
    CHECK(oc_token_file_consume(file, strlen(file), A, "tok-a", next, sizeof(next)) == 1);
    CHECK(strcmp(next, "legacy\nBIND b:2#ws tok-b\n") == 0);
    store();
    /* A first pairing used the unbound one. */
    CHECK(oc_token_file_consume(file, strlen(file), C, "legacy", next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND b:2#ws tok-b\n") == 0);
    store();
    /* Nothing matched: unchanged. Another binding's token is not ours. */
    CHECK(oc_token_file_consume(file, strlen(file), C, "legacy", next, sizeof(next)) == 0);
    CHECK(strcmp(next, file) == 0);
    CHECK(oc_token_file_consume(file, strlen(file), C, "tok-b", next, sizeof(next)) == 0);
    CHECK(oc_token_file_consume(file, strlen(file), B, "tok-b", next, sizeof(next)) == 1);
    CHECK(next[0] == '\0');
    /* Review: a token typed for the same binding between the read and
     * the promotion is another token and stays. */
    strcpy(file, "BIND a:1#ws newer\nlegacy\n");
    CHECK(oc_token_file_consume(file, strlen(file), A, "legacy", next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND a:1#ws newer\n") == 0);
    CHECK(oc_token_file_consume(file, strlen(file), A, "older", next, sizeof(next)) == 0);
    CHECK(found(A, 0, "newer"));
    CHECK(oc_token_file_consume(file, strlen(file), "", "x", next, sizeof(next)) == -1);
    CHECK(oc_token_file_consume(file, strlen(file), A, "", next, sizeof(next)) == -1);
    /* Neu koppeln: the binding's entries and unbound tokens go, other
     * bindings (and the orphan) stay. */
    strcpy(file, "legacy\nBIND a:1#ws tok-a\nBIND a:1#ws dup\nBIND b:2#ws tok-b\nBIND - old\n");
    CHECK(oc_token_file_forget(file, strlen(file), A, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND b:2#ws tok-b\nBIND - old\n") == 0);
    store();
    CHECK(oc_token_file_forget(file, strlen(file), A, next, sizeof(next)) == 0);
    CHECK(strcmp(next, file) == 0);
    CHECK(oc_token_file_forget(file, strlen(file), "a:1", next, sizeof(next)) == -1);
}

/* Review: rollback and legacy duplicates. */
static void test_merge(void)
{
    char legacy_text[OC_TOKEN_FILE_CAPACITY];
    unsigned int i;
    /* The installer's file into no store. */
    CHECK(oc_token_file_merge(NULL, 0U, "pkg-token\r\n", 11U, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "pkg-token\n") == 0);
    /* The interim build's lines come along (unused, kept). */
    strcpy(file, "BIND a:1#ws tok-a\n");
    strcpy(legacy_text, "BIND a:1 interim\nplain\n");
    CHECK(oc_token_file_merge(file, strlen(file), legacy_text, strlen(legacy_text), next,
        sizeof(next)) == 2);
    CHECK(strcmp(next, "BIND a:1#ws tok-a\nBIND a:1 interim\nplain\n") == 0);
    store();
    /* Interrupted after the store was written: redone, no duplicates,
     * also when the token was bound meanwhile. */
    CHECK(oc_token_file_merge(file, strlen(file), legacy_text, strlen(legacy_text), next,
        sizeof(next)) == 0);
    CHECK(strcmp(next, file) == 0);
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 1);
    store();
    CHECK(strcmp(file, "BIND a:1#ws tok-a\nBIND a:1 interim\nBIND - plain\n") == 0);
    CHECK(oc_token_file_merge(file, strlen(file), "plain\n", 6U, next, sizeof(next)) == 0);
    /* Duplicates inside the old file, also the same token bound and not. */
    strcpy(legacy_text, "t\nt\nBIND z:9#ws t\n\nBIND x y z\nBIND x y z\n");
    CHECK(oc_token_file_merge(NULL, 0U, legacy_text, strlen(legacy_text), next,
        sizeof(next)) == 2);
    CHECK(strcmp(next, "t\nBIND x y z\n") == 0);
    /* Full: nothing is merged, the caller keeps the old file. */
    file[0] = '\0';
    for (i = 0U; i < OC_TOKEN_FILE_ENTRIES_MAX; i++) {
        char gateway[12];
        strcpy(gateway, "g0:1#ws");
        gateway[1] = (char)('0' + i);
        CHECK(oc_token_file_put(file, strlen(file), gateway, gateway, next, sizeof(next)));
        store();
    }
    CHECK(oc_token_file_merge(file, strlen(file), "more\n", 5U, next, sizeof(next)) == -1);
    CHECK(next[0] == '\0');
    CHECK(oc_token_file_merge(file, strlen(file), "g3:1#ws\n", 8U, next, sizeof(next)) == 0);
}

static void test_bind_and_keep(void)
{
    strcpy(file, "legacy\nBIND b:2#ws tok-b\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND a:1#ws legacy\nBIND b:2#ws tok-b\n") == 0);
    store();
    CHECK(oc_token_file_bind_legacy(file, strlen(file), C, next, sizeof(next)) == 0);
    CHECK(strcmp(next, file) == 0);
    /* Review: legacy duplicates. A typed entry of the owner wins (the
     * unbound one is kept, unused); of two unbound tokens only the first
     * is the owner's; a token already there is not bound twice. */
    strcpy(file, "BIND a:1#ws typed\nold\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND a:1#ws typed\nBIND - old\n") == 0);
    strcpy(file, "first\nsecond\nfirst\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND a:1#ws first\nBIND - second\n") == 0);
    strcpy(file, "same\nBIND b:2#ws same\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND b:2#ws same\n") == 0);
    CHECK(oc_token_file_bind_legacy(file, strlen(file), "a:1", next, sizeof(next)) == -1);
    /* To no Gateway: kept, never found. */
    strcpy(file, "legacy\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), NULL, next, sizeof(next)) == 1);
    store();
    CHECK(strcmp(file, "BIND - legacy\n") == 0);
    CHECK(found(A, 1, NULL));
    /* Speichern: only the owner's entry, the unbound line on request. */
    strcpy(file, "legacy\nBIND a:1#ws tok-a\nBIND b:2#ws tok-b\nBIND - old\n");
    CHECK(oc_token_file_keep(file, strlen(file), A, 1, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "legacy\nBIND a:1#ws tok-a\n") == 0);
    CHECK(oc_token_file_keep(file, strlen(file), A, 0, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "BIND a:1#ws tok-a\n") == 0);
    CHECK(oc_token_file_keep(file, strlen(file), NULL, 0, next, sizeof(next)) == 1);
    CHECK(next[0] == '\0');
    strcpy(file, "BIND a:1#ws tok-a\n");
    CHECK(oc_token_file_keep(file, strlen(file), A, 1, next, sizeof(next)) == 0);
}

/* Review gaps of #4/#5 as file histories. */
static void test_scenarios(void)
{
    /* Benutzen removes B (slot 1, b:2) and a new C (z:9) takes the slot in
     * the same copy; C's token is typed. B's pending token survives for a
     * reboot into the ENVARC: list, C's never reaches B and vice versa. */
    strcpy(file, "BIND b:2#ws tok-b\n");
    CHECK(oc_token_file_put(file, strlen(file), Z, "tok-c", next, sizeof(next)));
    store();
    CHECK(found(Z, 1, "tok-c"));
    CHECK(found(B, 1, "tok-b"));
    /* The same from an older, unbound file: bound to B before adoption,
     * C's first pairing does not get it. */
    strcpy(file, "tok-b\n");
    CHECK(oc_token_file_bind_legacy(file, strlen(file), B, next, sizeof(next)) == 1);
    store();
    CHECK(found(Z, 1, NULL));
    CHECK(found(B, 0, "tok-b"));
    /* A's address changes from a:1 to x:1: its pending token stays a:1's,
     * neither the first pairing nor a rebind at x:1 sees it; switching
     * back finds it again. */
    strcpy(file, "BIND a:1#ws tok-a\n");
    CHECK(found(X, 1, NULL));
    CHECK(found(X, 0, NULL));
    CHECK(found(A, 1, "tok-a"));
    /* A failed save is retried with the token typed again for x:1: both
     * Gateways' tokens are there, each only for its own. */
    CHECK(oc_token_file_put(file, strlen(file), X, "tok-x", next, sizeof(next)));
    store();
    CHECK(oc_token_file_put(file, strlen(file), X, "tok-x", next, sizeof(next)));
    store();
    CHECK(strcmp(file, "BIND a:1#ws tok-a\nBIND x:1#ws tok-x\n") == 0);
    /* x:1 pairs: only its token goes, a:1's stays for the ENVARC: list. */
    CHECK(oc_token_file_consume(file, strlen(file), X, "tok-x", next, sizeof(next)) == 1);
    store();
    CHECK(found(A, 0, "tok-a"));
    /* Speichern with x:1 makes the list permanent: a:1's token goes. */
    CHECK(oc_token_file_keep(file, strlen(file), X, 1, next, sizeof(next)) == 1);
    CHECK(next[0] == '\0');
}

/* Review #5: the transport the credential record keeps. */
static void test_transport(void)
{
    char transport[OC_TOKEN_TRANSPORT_CAPACITY];
    CHECK(oc_token_transport_of(0, PIN, transport, sizeof(transport)));
    CHECK(strcmp(transport, "ws") == 0);
    CHECK(oc_token_transport_of(1,
        "01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef",
        transport, sizeof(transport)));
    CHECK(strcmp(transport, "wss:" PIN) == 0);
    CHECK(oc_token_transport_valid(transport));
    CHECK(!oc_token_transport_of(1, "", transport, sizeof(transport)) && transport[0] == '\0');
    CHECK(!oc_token_transport_of(1, NULL, transport, sizeof(transport)));
    CHECK(!oc_token_transport_of(1, PIN, transport, 10U));
    CHECK(oc_token_transport_valid("ws"));
    CHECK(!oc_token_transport_valid("wss"));
    CHECK(!oc_token_transport_valid(NULL));
}

/* Review: the unreleased build's "PAIRED ..." lines are never a token and
 * never count; every rewrite drops them. */
static void test_retired_lines(void)
{
    unsigned int i;
    strcpy(file, "PAIRED ws\nPAIRED wss:" PIN "\n");
    CHECK(found(A, 1, NULL));
    CHECK(oc_token_file_bind_legacy(file, strlen(file), A, next, sizeof(next)) == 0);
    CHECK(oc_token_file_keep(file, strlen(file), A, 1, next, sizeof(next)) == 1);
    CHECK(next[0] == '\0');
    CHECK(oc_token_file_put(file, strlen(file), A, "tok-a", next, sizeof(next)));
    CHECK(strcmp(next, "BIND a:1#ws tok-a\n") == 0);
    /* Not migrated from an old file either. */
    CHECK(oc_token_file_merge(NULL, 0U, "PAIRED ws\nlegacy\n", 17U, next, sizeof(next)) == 1);
    CHECK(strcmp(next, "legacy\n") == 0);
    /* Eight entries next to them still take a replacement. */
    strcpy(file, "PAIRED ws\n");
    for (i = 0U; i < OC_TOKEN_FILE_ENTRIES_MAX; i++) {
        char gateway[12];
        strcpy(gateway, "g0:1#ws");
        gateway[1] = (char)('0' + i);
        CHECK(oc_token_file_put(file, strlen(file), gateway, "t", next, sizeof(next)));
        store();
    }
    CHECK(strncmp(file, "PAIRED", 6U) != 0);
    strcpy(next, "PAIRED ws\nPAIRED ws\n");
    strcat(next, file);
    strcpy(file, next);
    CHECK(oc_token_file_put(file, strlen(file), "g7:1#ws", "t2", next, sizeof(next)));
    CHECK(strstr(next, "PAIRED") == NULL);
    CHECK(oc_token_file_consume(file, strlen(file), "g0:1#ws", "t", next, sizeof(next)) == 1);
    CHECK(strstr(next, "PAIRED") == NULL);
    CHECK(oc_token_file_forget(file, strlen(file), "g1:1#ws", next, sizeof(next)) == 1);
    CHECK(strstr(next, "PAIRED") == NULL);
    /* A plain "PAIRED" without a blank is an ordinary unbound token. */
    strcpy(file, "PAIRED\n");
    CHECK(found(A, 1, "PAIRED"));
}

/* Arbitrary bytes never crash the parser or produce an invalid file. */
static void test_noise(void)
{
    unsigned int round;
    unsigned int i;
    size_t length;
    char *heap;
    srand(20261228U);
    for (round = 0U; round < 2000U; round++) {
        length = (size_t)(rand() % 600);
        heap = (char *)malloc(length + 1U);
        if (heap == NULL) return;
        for (i = 0U; i < length; i++) {
            int pick;
            pick = rand() % 8;
            heap[i] = pick == 0 ? '\n' : pick == 1 ? ' ' : pick == 2 ? 'B'
                : pick == 3 ? (char)(rand() % 256) : "BIND a:1"[rand() % 8];
        }
        /* Not NUL-terminated within length on purpose. */
        (void)oc_token_file_find(heap, length, A, 1, token, sizeof(token));
        if (oc_token_file_put(heap, length, A, "t", next, sizeof(next)))
            CHECK(oc_token_file_find(next, strlen(next), A, 0, token, sizeof(token)) ==
                OC_TOKEN_BOUND && strcmp(token, "t") == 0);
        (void)oc_token_file_consume(heap, length, A, "t", next, sizeof(next));
        (void)oc_token_file_forget(heap, length, A, next, sizeof(next));
        (void)oc_token_file_merge(heap, length, heap, length, next, sizeof(next));
        (void)oc_token_file_bind_legacy(heap, length, A, next, sizeof(next));
        if (oc_token_file_keep(heap, length, A, 0, next, sizeof(next)) >= 0)
            CHECK(oc_token_file_find(next, strlen(next), "b:1", 1, token, sizeof(token)) ==
                OC_TOKEN_NONE);
        free(heap);
    }
}

static void test_profile_gateway(void)
{
    oc_app_config config;
    char id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    oc_config_defaults(&config);
    CHECK(oc_config_profile_gateway_id(&config.profiles[0], id, sizeof(id)) ==
        OC_CONFIG_INVALID_VALUE);
    strcpy(config.profiles[0].host, "gw.local");
    config.profiles[0].port = 18789U;
    CHECK(oc_config_profile_gateway_id(&config.profiles[0], id, sizeof(id)) == OC_CONFIG_OK);
    CHECK(strcmp(id, "gw.local:18789") == 0);
    CHECK(oc_config_gateway_id(&config, id, sizeof(id)) == OC_CONFIG_OK);
    CHECK(strcmp(id, "gw.local:18789") == 0);
    /* The credential's id stays "host:port"; the token binding adds the
     * transport (oc_app_profile_token_binding). */
    CHECK(!oc_token_binding_valid(id));
}

int main(void)
{
    test_validity();
    test_binding_of();
    test_find();
    test_put();
    test_largest();
    test_consume_and_forget();
    test_merge();
    test_transport();
    test_retired_lines();
    test_bind_and_keep();
    test_scenarios();
    test_noise();
    test_profile_gateway();
    if (failures != 0U) {
        printf("test_token_file: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_token_file: %u checks passed\n", checks);
    return 0;
}
