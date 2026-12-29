#ifndef OPENCLAW_OC_CRED_ADOPT_H
#define OPENCLAW_OC_CRED_ADOPT_H

#include <stddef.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_tls.h"

/*
 * #117: which transports a version-1 credential record (AmiCrab and
 * OpenClawNode up to 1.0.20) can have been used over, from the stored
 * configuration as 1.0.20 read it - never from Settings edits or
 * command-line overrides - for oc_credstore_adopt. Platform-free and
 * host-tested (tests/test_cred_adopt.c); the callers read the files.
 *
 * The chat (1.0.20, oc_config_amiga_load): ENV:OpenClaw/Companion.prefs
 * when it exists, else ENVARC:; a file 1.0.20 refused (oc_config_v20_accepts)
 * meant the icon's ToolTypes and the defaults on the base credential file;
 * otherwise profile n used credential file n (its position; files written
 * since name GATEWAYn.FILES, counted too), and an active profile without
 * host the ToolTypes' connection. ENV: and ENVARC: differ after a "Use"
 * that was not saved; both were in use at some time (ENV: until the next
 * boot), so both count. Missing lines are the defaults 1.0.20 applied
 * (port 18789, TLS off, no pin); a doubled line, its last value.
 *
 * Each candidate names a file slot, the gateway id the record must hold
 * and a transport. Automatic candidates are those connections; a record
 * whose automatic candidates agree on exactly one transport is adopted
 * for it. Otherwise (they disagree, or none fits but another stored
 * profile names the same gateway id) the candidates are kept pending for
 * the owner's local confirmation and nothing is sent. TLS without a valid
 * pin is never a candidate (no WS instead).
 */

#define OC_CRED_ADOPT_PROFILES_MAX OC_CONFIG_PROFILES_MAX
/* The node's fixed credential identity (Start-OpenClawNode, oc_install). */
#define OC_CRED_ADOPT_NODE_GATEWAY_ID "local-gateway"
#define OC_CRED_ADOPT_ENTRIES_MAX 64U

/* A connection outside Companion.prefs: the icon's ToolTypes over the
 * compiled defaults (gateway_id "" when no GATEWAY_ID ToolType: 1.0.20
 * then used no record at all). */
typedef struct oc_cred_adopt_conn {
    char host[OC_CONFIG_HOST_CAPACITY];
    unsigned int port;
    int tls;
    char tls_fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
} oc_cred_adopt_conn;

typedef struct oc_cred_adopt_entry {
    unsigned int file_slot;
    int automatic;
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
} oc_cred_adopt_entry;

/*
 * env_text/arc_text: the stored files (NULL: that file does not exist);
 * tooltypes may be NULL (no icon). Returns the number of entries written.
 */
unsigned int oc_cred_adopt_chat_plan(
    const char *env_text, size_t env_length,
    const char *arc_text, size_t arc_length,
    const oc_cred_adopt_conn *tooltypes,
    oc_cred_adopt_entry *entries, unsigned int capacity);

/*
 * The decision for the record in file_slot holding gateway_id: 0 none;
 * otherwise the number of distinct transports written (automatic ones
 * first, at most OC_CREDSTORE_ADOPT_MAX), *automatic 1 when exactly one
 * automatic transport decides it.
 */
unsigned int oc_cred_adopt_choose(const oc_cred_adopt_entry *entries, unsigned int count,
    unsigned int file_slot, const char *gateway_id,
    char transports[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY], int *automatic);

/*
 * The decision for the record at path (credential file slot file_slot)
 * when it is a version-1 record without one yet (oc_credstore_adopt_state):
 * the plan's transports for its own gateway id - active, pending, or
 * "none" when the stored configuration names nothing for it, so a later
 * configuration can never adopt it. texts_known 0 (a settings file could
 * not be read): nothing is decided. Returns 1 when the record is settled
 * afterwards (nothing to decide, or decided), 0 when it is still open.
 */
int oc_cred_adopt_decide(const char *path, unsigned int file_slot,
    const oc_cred_adopt_entry *entries, unsigned int count, int texts_known);

/*
 * The same for the node's record from OpenClawNode.prefs (prefs_text NULL:
 * there is none; prefs_known 0: it could not be read, nothing decided).
 * Prefs the node would not run with decide "none".
 */
int oc_cred_adopt_decide_node(const char *path, const char *prefs_text, size_t prefs_length,
    int prefs_known);

/*
 * The node's transport from OpenClawNode.prefs exactly as the node reads
 * it (1.0.20 and since): FGets lines of at most OC_CONFIG_LINE_CAPACITY - 1
 * characters, keys at the line start in any case, the last value wins,
 * TLS off without a TLS= line; an invalid HOST=, PORT=, TLS= or pin line
 * stops the node. 1 and transport ("ws" or "wss:<pin>") when the node
 * would run over it, else 0.
 */
int oc_cred_adopt_node_transport(const char *text, size_t length,
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY]);

#endif
