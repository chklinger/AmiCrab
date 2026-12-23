#ifndef OPENCLAW_OC_CHAT_CONFIG_H
#define OPENCLAW_OC_CHAT_CONFIG_H

#include "openclaw/oc_device_name.h"
#include "openclaw/oc_tls.h"

/*
 * The connection a chat worker uses, as the window fills it and the worker
 * (oc_chat_amiga.h, which includes this) reads it. Platform-free, so the
 * window's start options (oc_app_options.h) are host-tested on the same
 * structure.
 */

/* Most bytes of the composer's native text (and of a MESSAGE= argument). */
#define OC_CHAT_AMIGA_INPUT_CAPACITY 2048U

typedef struct oc_chat_amiga_config {
    char host[256];
    unsigned int port;
    int secure;
    char tls_fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
    char session_key[192];
    char gateway_id[129];
    char identity_path[512];
    char credential_path[512];
    char token_path[512];
    /* Most messages per history page (1-200); the byte bound applies too. */
    unsigned int history_limit;
    /* UTF-8 connect client.displayName ("" = historical default). */
    char display_name[OC_DEVICE_NAME_UTF8_CAPACITY];
} oc_chat_amiga_config;

#endif
