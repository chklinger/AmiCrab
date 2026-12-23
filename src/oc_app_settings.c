#include <string.h>

#include "openclaw/oc_app_settings.h"
#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_text.h"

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
    return MSG_PAIR_UNREADABLE;
}
