#include <string.h>

#include "openclaw/oc_app_settings.h"
#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_token_file.h"

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static void append_text(char *output, size_t capacity, const char *input)
{
    size_t used;
    used = strlen(output);
    if (used + 1U >= capacity) return;
    copy_text(output + used, capacity - used, input);
}

oc_app_prefs_gate oc_app_prefs_check(int busy, int send_pending, const oc_app_config *current,
    const oc_app_config *edited, const char *current_gateway_id)
{
    char edited_gateway[sizeof(((oc_chat_amiga_config *)0)->gateway_id)];
    int gateway_changed;
    if (busy) return OC_APP_PREFS_BUSY;
    if (!send_pending) return OC_APP_PREFS_APPLY;
    /* An unconfigured edited profile has no gateway id: only the slot counts. */
    gateway_changed = oc_config_gateway_id(edited, edited_gateway, sizeof(edited_gateway)) ==
        OC_CONFIG_OK && strcmp(edited_gateway, current_gateway_id) != 0;
    if (edited->active != current->active || gateway_changed) return OC_APP_PREFS_SWITCH_LATER;
    return OC_APP_PREFS_APPLY;
}

void oc_app_prefs_edit_of(const oc_app_config *current, const oc_app_config *edited,
    oc_app_prefs_edit *edit)
{
    edit->session_edited = strcmp(edited->session_key, current->session_key) != 0;
    edit->name_changed = strcmp(edited->device_name, current->device_name) != 0;
}

int oc_app_prefs_keep_session(const oc_app_prefs_edit *edit, const char *old_gateway,
    const char *new_gateway)
{
    return !edit->session_edited && strcmp(old_gateway, new_gateway) == 0;
}

void oc_app_prefs_follow_of(const char *old_session, const char *old_gateway,
    const char *new_session, const char *new_gateway, int need_identity,
    oc_app_prefs_follow *follow)
{
    follow->gateway_changed = strcmp(old_gateway, new_gateway) != 0;
    follow->reload = !need_identity &&
        (strcmp(old_session, new_session) != 0 || follow->gateway_changed);
}

int oc_app_prefs_node_token_wanted(int have_token, int token_written, const char *node_token_path,
    int node_credentials_exist)
{
    /* A paired node keeps its credentials untouched. */
    return have_token && token_written && node_token_path != NULL &&
        node_token_path[0] != '\0' && !node_credentials_exist;
}

int oc_app_profile_token_binding(const oc_config_profile *profile, char *output,
    size_t capacity)
{
    if (profile == NULL) {
        if (output != NULL && capacity != 0U) output[0] = '\0';
        return 0;
    }
    return oc_token_binding_of(profile->host, profile->port, profile->tls,
        profile->tls_fingerprint, output, capacity);
}

int oc_app_token_binding(const char *host, unsigned int port, int tls, const char *fingerprint,
    char *output, size_t capacity)
{
    return oc_token_binding_of(host, port, tls, fingerprint, output, capacity);
}

int oc_app_settings_token_binding(const oc_app_config *config, char *output, size_t capacity)
{
    if (config == NULL || config->active >= config->profile_count ||
        config->active >= OC_CONFIG_PROFILES_MAX) {
        if (output != NULL && capacity != 0U) output[0] = '\0';
        return 0;
    }
    return oc_app_profile_token_binding(&config->profiles[config->active], output, capacity);
}

void oc_app_token_owners_of(const oc_app_config *config, oc_app_token_owners *owners)
{
    unsigned int i;
    const oc_config_profile *profile;
    memset(owners, 0, sizeof(*owners));
    for (i = 0U; i < config->profile_count && i < OC_CONFIG_PROFILES_MAX; i++) {
        profile = &config->profiles[i];
        if (profile->file_slot >= OC_CONFIG_PROFILES_MAX) continue;
        owners->used |= 1U << profile->file_slot;
        /* No host (or no binding: TLS without a valid pin): "", the slot's
         * token stays unbound. */
        (void)oc_app_profile_token_binding(profile, owners->gateway[profile->file_slot],
            sizeof(owners->gateway[0]));
    }
}

static void plan_set(oc_app_token_plan *plan, unsigned int slot, const char *owner)
{
    if (owner == NULL || owner[0] == '\0') {
        plan->action[slot] = OC_APP_TOKEN_ORPHAN;
        plan->owner[slot][0] = '\0';
    } else {
        plan->action[slot] = OC_APP_TOKEN_BIND;
        copy_text(plan->owner[slot], sizeof(plan->owner[slot]), owner);
    }
}

void oc_app_token_plan_loaded(const oc_app_config *config, oc_app_token_plan *plan)
{
    oc_app_token_owners owners;
    unsigned int slot;
    memset(plan, 0, sizeof(*plan));
    oc_app_token_owners_of(config, &owners);
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++) {
        if ((owners.used & (1U << slot)) == 0U) plan_set(plan, slot, NULL);
        else if (owners.gateway[slot][0] != '\0') plan_set(plan, slot, owners.gateway[slot]);
    }
}

void oc_app_token_plan_edit(const oc_app_config *current, const oc_app_config *edited,
    oc_app_token_plan *plan)
{
    oc_app_token_owners before;
    oc_app_token_owners after;
    unsigned int slot;
    unsigned int bit;
    memset(plan, 0, sizeof(*plan));
    oc_app_token_owners_of(current, &before);
    oc_app_token_owners_of(edited, &after);
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++) {
        bit = 1U << slot;
        if ((edited->retired_files & bit) != 0U) {
            /* The owner left: bound to its Gateway, or to none. */
            plan_set(plan, slot, (before.used & bit) != 0U ? before.gateway[slot] : NULL);
        } else if ((after.used & bit) != 0U && (before.used & bit) == 0U) {
            /* Newly taken: whatever lies there is no one's. */
            plan_set(plan, slot, NULL);
        } else if ((after.used & bit) != 0U && before.gateway[slot][0] != '\0' &&
                   strcmp(before.gateway[slot], after.gateway[slot]) != 0) {
            /* Same profile, another Gateway. */
            plan_set(plan, slot, before.gateway[slot]);
        }
    }
}

void oc_app_token_plan_merge(oc_app_token_plan *pending, const oc_app_token_plan *next)
{
    unsigned int slot;
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++) {
        if (pending->action[slot] != OC_APP_TOKEN_KEEP) continue;
        pending->action[slot] = next->action[slot];
        copy_text(pending->owner[slot], sizeof(pending->owner[slot]), next->owner[slot]);
    }
}

int oc_app_token_keep_unbound(const oc_app_token_plan *pending, unsigned int slot)
{
    if (slot >= OC_CONFIG_PROFILES_MAX) return 0;
    return pending == NULL || pending->action[slot] == OC_APP_TOKEN_KEEP;
}

int oc_app_prefs_token_writable(int list_saved, const char *binding)
{
    return list_saved && oc_token_binding_valid(binding);
}

void oc_app_prefs_settle(oc_app_prefs_outcome *outcome, int token_saved, int node_saved)
{
    outcome->have_token = outcome->have_token && token_saved;
    if (!outcome->have_token) outcome->node_token = 0;
    if (!node_saved) {
        outcome->name_changed = 0;
        outcome->exec_changed = 0;
    }
}

unsigned long oc_app_prefs_write_failure(int saved, int token_saved, int node_saved)
{
    if (!saved) return MSG_PREFS_WRITE_FAILED;
    if (!token_saved) return MSG_PREFS_SAVED_TOKEN_FAILED;
    if (!node_saved) return MSG_PREFS_SAVED_NODE_FAILED;
    return 0UL;
}

void oc_app_prefs_report(char *output, size_t capacity, const oc_app_prefs_outcome *outcome)
{
    copy_text(output, capacity, outcome->save_envarc
        ? oc_text(MSG_PREFS_SAVED) : oc_text(MSG_PREFS_USED));
    if (outcome->have_token) {
        append_text(output, capacity, "; ");
        append_text(output, capacity, outcome->node_token
            ? oc_text(MSG_TOKEN_BOTH) : oc_text(MSG_TOKEN_STORED));
    }
    append_text(output, capacity, "; ");
    if (outcome->node_started)
        append_text(output, capacity, oc_text(MSG_NODE_STARTED_APPROVE));
    else
        append_text(output, capacity, outcome->exec_changed
            ? oc_text(MSG_NODE_LINK_MODE_RESTART)
            : outcome->name_followed ? oc_text(MSG_NODE_RENAMED_RELOGIN)
            : outcome->name_changed ? oc_text(MSG_NODE_NAME_RESTART)
            : oc_text(MSG_NODE_LINK_RESTART));
}

unsigned long oc_app_pair_state(int has_gateway, oc_credstore_result loaded, int device_token)
{
    if (!has_gateway) return MSG_PAIR_NO_GATEWAY;
    if (loaded == OC_CREDSTORE_OK) return device_token ? MSG_PAIR_PAIRED : MSG_PAIR_PENDING;
    if (loaded == OC_CREDSTORE_NOT_FOUND) return MSG_PAIR_NONE;
    if (loaded == OC_CREDSTORE_GATEWAY_MISMATCH) return MSG_PAIR_OTHER;
    if (loaded == OC_CREDSTORE_TRANSPORT_MISMATCH || loaded == OC_CREDSTORE_TRANSPORT_UNKNOWN)
        return MSG_PAIR_TRANSPORT;
    return MSG_PAIR_UNREADABLE;
}
