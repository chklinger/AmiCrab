#ifndef OPENCLAW_OC_TOKEN_FILE_H
#define OPENCLAW_OC_TOKEN_FILE_H

#include <stddef.h>

#include "openclaw/oc_credstore.h"

/*
 * The text of a pending one-shot bootstrap token store (#4/#5): the chat's
 * OpenClaw.token[.n].bind and the node's gateway-token.bind, read and
 * written by oc_token_store (locking, migration, atomic files). Platform-
 * free and host-tested (tests/test_token_file.c).
 *
 * Every token is bound to the Gateway connection it was typed for:
 *
 *     BIND <binding> <token>
 *
 * one line per binding. A binding names the endpoint and its transport
 * (oc_token_binding_of):
 *
 *     <host>:<port>#ws                     plain WebSocket
 *     <host>:<port>#wss:<64 hex digits>    TLS with this certificate pin
 *
 * so a token is never handed to another address, port, transport or
 * certificate pin than the one it was typed for (review #5: a profile
 * whose address changes, plain instead of TLS, another pin).
 *
 * A "PAIRED ..." line (the transport record of an unreleased build,
 * fed2579; the transport is now part of the credential record) is never a
 * token, never counted toward the entries and dropped by every rewrite.
 * Any other non-empty line is an unbound token: migrated from a file of
 * an older version or from the installer's copy of a package's
 * gateway-token. It is used only for a first pairing (allow_legacy) and
 * is bound to its owner as soon as the owner is known
 * (oc_token_file_bind_legacy). A token bound to OC_TOKEN_FILE_ORPHAN, or
 * to a binding without a transport (the "host:port" entries of an
 * unreleased interim build), belongs to no connection: it is kept (nothing
 * is lost before Speichern) but never used.
 *
 * All functions write a complete new text to output (NUL-terminated, ""
 * when nothing is left: the file is then removed) and never read past
 * length. Bindings and tokens contain no blanks or control characters.
 */

/* OC_TOKEN_BINDING_MAX/_CAPACITY: oc_credstore.h (the window's headers
 * stay within amake's name budget without this one). */
#define OC_TOKEN_FILE_ENTRIES_MAX 8U
#define OC_TOKEN_FILE_LINE_MAX (5U + OC_TOKEN_BINDING_MAX + 1U + OC_CREDSTORE_TOKEN_MAX)
#define OC_TOKEN_FILE_CAPACITY (OC_TOKEN_FILE_ENTRIES_MAX * (OC_TOKEN_FILE_LINE_MAX + 1U) + 1U)
/* "ws" or "wss:" and the canonical pin (oc_token_transport_of). */
#define OC_TOKEN_TRANSPORT_MAX OC_CREDSTORE_TRANSPORT_MAX
#define OC_TOKEN_TRANSPORT_CAPACITY OC_CREDSTORE_TRANSPORT_CAPACITY
#define OC_TOKEN_FILE_ORPHAN "-"

typedef enum oc_token_match {
    OC_TOKEN_NONE = 0,
    /* An entry bound to the binding asked for. */
    OC_TOKEN_BOUND = 1,
    /* An unbound token (only with allow_legacy). */
    OC_TOKEN_LEGACY = 2
} oc_token_match;

/*
 * The binding of a connection: host, port 1..65535, and for tls a valid
 * fingerprint (hex or colon form, any case; stored canonical). 1 when
 * output holds it; 0 (output "") when there is no host, the fingerprint is
 * missing or invalid with tls, the host has blanks or '#', or it does not
 * fit. Without a binding no token is written or read.
 */
int oc_token_binding_of(const char *host, unsigned int port, int tls, const char *fingerprint,
    char *output, size_t capacity);

/*
 * The transport of a connection as the credential record keeps it
 * (oc_credstore.h, review #5): "ws", or "wss:" and the canonical pin; 0
 * (output "") for TLS without a valid pin.
 */
int oc_token_transport_of(int tls, const char *fingerprint, char *output, size_t capacity);
int oc_token_transport_valid(const char *transport);

/* 1 when id has the form oc_token_binding_of makes. */
int oc_token_binding_valid(const char *id);
int oc_token_file_valid_token(const char *token);

/* The token for binding (a bound entry first, then with allow_legacy the
 * first unbound line). token is "" unless a match was found; it is wiped
 * when it does not fit. */
oc_token_match oc_token_file_find(const char *text, size_t length, const char *binding,
    int allow_legacy, char *token, size_t capacity);

/* text with binding's token set (replaced, else appended; duplicates of
 * the binding collapse; every other line kept). 0 when an argument is
 * invalid or the file would be full. */
int oc_token_file_put(const char *text, size_t length, const char *binding,
    const char *token, char *output, size_t capacity);

/*
 * text without the token a connection used: every line bound to binding
 * or unbound whose token is exactly token. A token typed meanwhile (put
 * between the read and the consumption) is another token and stays. 1
 * when something was dropped, 0 when nothing matched (output = text), -1
 * on error.
 */
int oc_token_file_consume(const char *text, size_t length, const char *binding,
    const char *token, char *output, size_t capacity);

/* Neu koppeln, or a node that is already paired: binding's entries and
 * every unbound token go (a first pairing would take those). 1 when
 * something was dropped, 0 when not, -1 on error. */
int oc_token_file_forget(const char *text, size_t length, const char *binding,
    char *output, size_t capacity);

/*
 * text with its unbound line(s) bound (#5): the first to owner when owner
 * has no entry yet, every other one to OC_TOKEN_FILE_ORPHAN (kept, never
 * used: which of two unbound tokens was meant is unknown, and a typed
 * entry wins). owner NULL or "" binds all to the orphan. An unbound token
 * that already appears in the text (a duplicate left by an interrupted
 * migration or a second installer copy) is dropped, not bound twice.
 * 1 when something changed, 0 when there was no unbound line, -1 on error.
 */
int oc_token_file_bind_legacy(const char *text, size_t length, const char *owner,
    char *output, size_t capacity);

/* Speichern: only owner's entry (and, when keep_legacy, the unbound line)
 * remains; owner NULL or "" keeps no bound entry. 1 changed, 0 unchanged,
 * -1 on error. */
int oc_token_file_keep(const char *text, size_t length, const char *owner, int keep_legacy,
    char *output, size_t capacity);

/*
 * Migration (review: rollback): the lines of a file of the old name
 * (legacy, which older versions read as a single token) joined to the
 * store's text. A line whose token is already in the store, or that
 * appeared before in legacy, is a duplicate and is skipped, so a migration
 * interrupted after the store was written is redone without duplicates.
 * Returns the number of lines added (>= 0), -1 when the result would be
 * full (nothing is merged then: the old file stays).
 */
int oc_token_file_merge(const char *text, size_t length, const char *legacy,
    size_t legacy_length, char *output, size_t capacity);

#endif
