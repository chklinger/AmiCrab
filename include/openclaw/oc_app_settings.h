#ifndef OPENCLAW_OC_APP_SETTINGS_H
#define OPENCLAW_OC_APP_SETTINGS_H

#include <stddef.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_credstore.h"

/*
 * Benutzen/Speichern of the Einstellungen window, as apply_prefs in
 * src/openclaw_app.c decided it inline up to 0.9.18: whether the edited
 * settings may apply now, what the edit changed, what the running window
 * follows afterwards, and the texts it reports. Platform-free and
 * host-tested (tests/test_app_settings.c); the files are written by
 * oc_app_settings_amiga, the window carries the plan out.
 */

typedef enum oc_app_prefs_gate {
    OC_APP_PREFS_APPLY = 0,
    /* A command or one-shot worker runs (MSG_BUSY_WAIT). */
    OC_APP_PREFS_BUSY = 1,
    /* Queued messages or released runs belong to this Gateway and profile:
     * switching would drop them or send them with other credentials
     * (MSG_PROFILE_SWITCH_LATER). */
    OC_APP_PREFS_SWITCH_LATER = 2
} oc_app_prefs_gate;

oc_app_prefs_gate oc_app_prefs_check(int busy, int send_pending, const oc_app_config *current,
    const oc_app_config *edited, const char *current_gateway_id);

/* What the edit changed (compared before it is adopted). */
typedef struct oc_app_prefs_edit {
    /* The Chat page's start session (not the chat open in the list). */
    int session_edited;
    int name_changed;
} oc_app_prefs_edit;

void oc_app_prefs_edit_of(const oc_app_config *current, const oc_app_config *edited,
    oc_app_prefs_edit *edit);

/* Whether the open conversation stays: only when the start session was
 * not edited and the Gateway stayed (sessions belong to one Gateway).
 * Otherwise the restored-chat check and its notice end too. */
int oc_app_prefs_keep_session(const oc_app_prefs_edit *edit, const char *old_gateway,
    const char *new_gateway);

/* What the window follows once the settings are written. */
typedef struct oc_app_prefs_follow {
    /* Another Gateway: forget its lists, unread markers, activity, titles. */
    int gateway_changed;
    /* Load the conversation (and roster) of the session now open. */
    int reload;
} oc_app_prefs_follow;

void oc_app_prefs_follow_of(const char *old_session, const char *old_gateway,
    const char *new_session, const char *new_gateway, int need_identity,
    oc_app_prefs_follow *follow);

/* One typed token pairs chat and node: a node without credentials gets the
 * same one-shot file once the chat's copy was written. */
int oc_app_prefs_node_token_wanted(int have_token, int token_written, const char *node_token_path,
    int node_credentials_exist);

/* The first failed write's status text id (Companion.prefs, the chat's
 * token, OpenClawNode.prefs), or 0 when all were written. */
unsigned long oc_app_prefs_write_failure(int saved, int token_saved, int node_saved);

/* How it went, for the Einstellungen status line and the window's. */
typedef struct oc_app_prefs_outcome {
    int save_envarc;
    int have_token;
    /* The node got the token file too. */
    int node_token;
    /* The node was started with it. */
    int node_started;
    int exec_changed;
    int name_changed;
    /* A running node re-reads its name and logs in again. */
    int name_followed;
} oc_app_prefs_outcome;

void oc_app_prefs_report(char *output, size_t capacity, const oc_app_prefs_outcome *outcome);

/* Pairing summary of a connection: no Gateway, the stored credential's
 * state (paired with a device token, pending), none, another Gateway's,
 * or unreadable. Returns the text id. */
unsigned long oc_app_pair_state(int has_gateway, oc_credstore_result loaded, int device_token);

#endif
