#include <string.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_cred_adopt.h"
#include "openclaw/oc_token_file.h"

/* #117: the chat's half (oc_cred_adopt.h) and the choice; the node's
 * parser is oc_cred_adopt_node.c, so the node links no settings parser. */

typedef struct plan {
    oc_cred_adopt_entry *entries;
    unsigned int capacity;
    unsigned int count;
} plan;

static void add(plan *p, unsigned int slot, int automatic, const char *gateway_id, int tls,
    const char *fingerprint)
{
    oc_cred_adopt_entry *entry;
    unsigned int i;
    if (p->count >= p->capacity || slot >= OC_CONFIG_PROFILES_MAX || gateway_id == NULL ||
        gateway_id[0] == '\0' || strlen(gateway_id) > OC_CREDSTORE_GATEWAY_ID_MAX)
        return;
    entry = &p->entries[p->count];
    memset(entry, 0, sizeof(*entry));
    /* TLS without a valid pin never connected: no candidate, never WS. */
    if (!oc_token_transport_of(tls, fingerprint, entry->transport, sizeof(entry->transport)) ||
        !oc_credstore_transport_valid(entry->transport)) {
        memset(entry, 0, sizeof(*entry));
        return;
    }
    entry->file_slot = slot;
    entry->automatic = automatic;
    strcpy(entry->gateway_id, gateway_id);
    /* The same candidate once: automatic wins over confirm-only. */
    for (i = 0U; i < p->count; i++) {
        oc_cred_adopt_entry *other = &p->entries[i];
        if (other->file_slot == slot && strcmp(other->gateway_id, gateway_id) == 0 &&
            strcmp(other->transport, entry->transport) == 0) {
            if (automatic) other->automatic = 1;
            memset(entry, 0, sizeof(*entry));
            return;
        }
    }
    p->count++;
}

static void add_tooltypes(plan *p, const oc_cred_adopt_conn *tooltypes, unsigned int slot,
    int automatic)
{
    if (tooltypes == NULL) return;
    add(p, slot, automatic, tooltypes->gateway_id, tooltypes->tls, tooltypes->tls_fingerprint);
}

/* Large for an AmigaOS stack; the plan runs once at the start. */
static oc_app_config parsed;

static void add_source(plan *p, const char *text, size_t length,
    const oc_cred_adopt_conn *tooltypes)
{
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    const oc_config_profile *profile;
    unsigned int i;
    unsigned int s;
    int accepted;
    accepted = oc_config_v20_accepts(text, length);
    /* Refused by 1.0.20: the ToolTypes on the base file. */
    if (!accepted) add_tooltypes(p, tooltypes, 0U, 1);
    if (oc_config_parse(&parsed, text, length, NULL, 0U) != OC_CONFIG_OK) {
        memset(&parsed, 0, sizeof(parsed));
        return;
    }
    for (i = 0U; i < parsed.profile_count && i < OC_CONFIG_PROFILES_MAX; i++) {
        profile = &parsed.profiles[i];
        if (profile->host[0] == '\0') {
            /* 1.0.20 kept the ToolTypes' connection for it. */
            if (accepted && i == parsed.active) {
                add_tooltypes(p, tooltypes, i, 1);
                if (profile->file_slot != i) add_tooltypes(p, tooltypes, profile->file_slot, 1);
            }
            continue;
        }
        if (oc_config_profile_gateway_id(profile, gateway_id, sizeof(gateway_id)) != OC_CONFIG_OK)
            continue;
        if (accepted) {
            add(p, i, 1, gateway_id, profile->tls, profile->tls_fingerprint);
            if (profile->file_slot != i)
                add(p, profile->file_slot, 1, gateway_id, profile->tls, profile->tls_fingerprint);
        }
        /* A stored connection to the same gateway id in any file: only
         * with the owner's confirmation. */
        for (s = 0U; s < OC_CONFIG_PROFILES_MAX; s++)
            add(p, s, 0, gateway_id, profile->tls, profile->tls_fingerprint);
    }
    memset(&parsed, 0, sizeof(parsed));
}

unsigned int oc_cred_adopt_chat_plan(
    const char *env_text, size_t env_length,
    const char *arc_text, size_t arc_length,
    const oc_cred_adopt_conn *tooltypes,
    oc_cred_adopt_entry *entries, unsigned int capacity)
{
    plan p;
    if (entries == NULL || capacity == 0U) return 0U;
    memset(entries, 0, sizeof(*entries) * capacity);
    p.entries = entries;
    p.capacity = capacity;
    p.count = 0U;
    if (env_text != NULL) add_source(&p, env_text, env_length, tooltypes);
    if (arc_text != NULL) add_source(&p, arc_text, arc_length, tooltypes);
    if (env_text == NULL && arc_text == NULL) add_tooltypes(&p, tooltypes, 0U, 1);
    return p.count;
}

static int listed(char transports[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY],
    unsigned int count, const char *transport)
{
    unsigned int i;
    for (i = 0U; i < count; i++)
        if (strcmp(transports[i], transport) == 0) return 1;
    return 0;
}

unsigned int oc_cred_adopt_choose(const oc_cred_adopt_entry *entries, unsigned int count,
    unsigned int file_slot, const char *gateway_id,
    char transports[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY], int *automatic)
{
    unsigned int found;
    unsigned int automatic_found;
    unsigned int pass;
    unsigned int i;
    if (automatic != NULL) *automatic = 0;
    if (entries == NULL || transports == NULL || automatic == NULL || gateway_id == NULL)
        return 0U;
    memset(transports, 0, sizeof(transports[0]) * OC_CREDSTORE_ADOPT_MAX);
    found = 0U;
    automatic_found = 0U;
    /* Automatic candidates first, then the confirm-only ones. */
    for (pass = 0U; pass < 2U; pass++) {
        for (i = 0U; i < count; i++) {
            const oc_cred_adopt_entry *entry = &entries[i];
            if (entry->file_slot != file_slot || strcmp(entry->gateway_id, gateway_id) != 0 ||
                (entry->automatic != 0) != (pass == 0U) ||
                listed(transports, found, entry->transport))
                continue;
            if (found < OC_CREDSTORE_ADOPT_MAX) strcpy(transports[found++], entry->transport);
            if (pass == 0U) automatic_found++;
        }
        /* Exactly one automatic transport decides; the rest is not needed. */
        if (pass == 0U && automatic_found == 1U) {
            *automatic = 1;
            return 1U;
        }
    }
    return found;
}

int oc_cred_adopt_decide(const char *path, unsigned int file_slot,
    const oc_cred_adopt_entry *entries, unsigned int count, int texts_known)
{
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    char transports[OC_CREDSTORE_ADOPT_MAX][OC_CREDSTORE_TRANSPORT_CAPACITY];
    const char *list[OC_CREDSTORE_ADOPT_MAX];
    unsigned int found;
    unsigned int i;
    int automatic;
    int state;
    state = oc_credstore_adopt_state(path, gateway_id);
    if (state <= 0) return state == 0;
    if (!texts_known) return 0;
    found = oc_cred_adopt_choose(entries, count, file_slot, gateway_id, transports, &automatic);
    for (i = 0U; i < found; i++) list[i] = transports[i];
    (void)oc_credstore_adopt(path, gateway_id, found != 0U ? list : NULL, found, automatic);
    memset(transports, 0, sizeof(transports));
    /* Decided now, or concurrently by another writer: settled. */
    return oc_credstore_adopt_state(path, NULL) == 0;
}

int oc_cred_adopt_decide_node(const char *path, const char *prefs_text, size_t prefs_length,
    int prefs_known)
{
    char gateway_id[OC_CREDSTORE_GATEWAY_ID_CAPACITY];
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    const char *list[1];
    int state;
    state = oc_credstore_adopt_state(path, gateway_id);
    if (state <= 0) return state == 0;
    if (!prefs_known) return 0;
    list[0] = transport;
    /* The record's own id (the launcher's GATEWAY_ID) is the one the node
     * presents it with. */
    if (prefs_text != NULL && oc_cred_adopt_node_transport(prefs_text, prefs_length, transport))
        (void)oc_credstore_adopt(path, gateway_id, list, 1U, 1);
    else
        (void)oc_credstore_adopt(path, gateway_id, NULL, 0U, 0);
    memset(transport, 0, sizeof(transport));
    return oc_credstore_adopt_state(path, NULL) == 0;
}
