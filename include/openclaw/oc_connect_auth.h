#ifndef OPENCLAW_OC_CONNECT_AUTH_H
#define OPENCLAW_OC_CONNECT_AUTH_H

#include <stddef.h>

#include "openclaw/oc_gateway.h"
#include "openclaw/oc_identity.h"

/* Upper bound for the canonical v3 auth payload assembled internally from the
   device id, shared client constants, timestamp, token, and nonce. Tokens or
   nonces that push the payload past this bound are rejected. */
#define OC_CONNECT_AUTH_PAYLOAD_CAPACITY 512U
#define OC_CONNECT_DEVICE_TOKEN_CAPACITY 256U

typedef struct oc_connect_hello_auth {
    char device_token[OC_CONNECT_DEVICE_TOKEN_CAPACITY];
    int has_device_token;
} oc_connect_hello_auth;

/* Builds the complete authenticated connect request for a decoded
   connect.challenge. Derives the device id and base64url public key from the
   identity, assembles the canonical v3 auth payload, signs it with Ed25519,
   and emits the bounded connect request JSON into output.

   Result mapping:
   - OC_OK: output holds the complete NUL-terminated request JSON.
   - OC_INVALID_ARGUMENT: NULL output/identity, empty nonce, noncanonical
     decimal timestamp, empty request id or client version, or NULL token
     (an empty token is allowed).
   - OC_BUFFER_TOO_SMALL: output too small for the request, or the payload
     exceeds OC_CONNECT_AUTH_PAYLOAD_CAPACITY.
   Temporary payload and raw signature buffers are wiped before returning. */
oc_result oc_connect_auth_build_request(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *auth_token);

/* Like oc_connect_auth_build_request with an explicit auth field and the
   UTF-8 client.displayName (NULL or "" keeps the historical label). The
   display name is not part of the signed device payload. */
oc_result oc_connect_auth_build_request_with_field(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    const char *auth_field,
    const char *auth_token);

/* The same for an explicit scope set: scopes_csv is signed in the v3
   payload, scopes_json is the request's array; both list the same scopes
   in the same order (the Gateway rebuilds the payload from the array). */
oc_result oc_connect_auth_build_request_scoped(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    const char *auth_field,
    const char *auth_token,
    const char *scopes_csv,
    const char *scopes_json);

oc_result oc_connect_auth_parse_hello_auth(
    const char *json,
    size_t json_length,
    oc_connect_hello_auth *hello_auth);

oc_result oc_connect_auth_parse_hello_auth_with_tokens(
    const char *json,
    size_t json_length,
    oc_connect_hello_auth *hello_auth,
    oc_json_token *tokens,
    unsigned int token_capacity);

#endif
