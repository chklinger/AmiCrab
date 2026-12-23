#ifndef OPENCLAW_OC_NODE_CONNECT_H
#define OPENCLAW_OC_NODE_CONNECT_H

#include <stddef.h>

#include "openclaw/oc_gateway.h"
#include "openclaw/oc_identity.h"

#define OC_NODE_AUTH_PAYLOAD_CAPACITY 512U
#define OC_NODE_DEVICE_TOKEN_CAPACITY 256U

typedef enum oc_node_auth_kind {
    OC_NODE_AUTH_SHARED_TOKEN = 0,
    OC_NODE_AUTH_BOOTSTRAP_TOKEN = 1,
    OC_NODE_AUTH_DEVICE_TOKEN = 2
} oc_node_auth_kind;

typedef struct oc_node_hello_auth {
    char device_token[OC_NODE_DEVICE_TOKEN_CAPACITY];
    int has_device_token;
} oc_node_hello_auth;

oc_result oc_node_connect_build_request(
    char *output,
    size_t output_capacity,
    const oc_identity *identity,
    const char *nonce,
    const char *timestamp_ms,
    const char *request_id,
    const char *client_version,
    const char *display_name,
    oc_node_auth_kind auth_kind,
    const char *auth_token);

oc_result oc_node_connect_parse_hello_auth(
    const char *json,
    size_t json_length,
    oc_node_hello_auth *hello_auth);

#endif
