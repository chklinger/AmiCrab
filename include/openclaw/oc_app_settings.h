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

/*
 * The pending one-shot chat tokens of the file slots (oc_token_file.h,
 * #4/#5). Each slot file binds its tokens to Gateways; what Benutzen and
 * Speichern do with them:
 *
 *  - When the list is loaded, an unbound token (older file, installer) is
 *    bound to the Gateway of the profile using its slot; one in a slot no
 *    profile uses is bound to no Gateway (it stays, unused). A profile
 *    without a Gateway yet keeps it unbound: it is meant for the Gateway
 *    entered next (the first pairing).
 *  - Before an edit is adopted, the unbound token of a slot whose owner
 *    leaves (profile removed, slot newly taken) or whose Gateway changes
 *    is bound to the Gateway it had (or to none): it can only reach that
 *    Gateway again, also when a reboot brings back the ENVARC: list.
 *    Nothing is deleted by Benutzen.
 *  - Once Speichern has written the list to ENVARC: and ENV:, each used
 *    slot keeps only its Gateway's entry (and an unbound one with no
 *    binding still pending), unused slots lose their file.
 * The plan is kept by the window until every step was done, so a failed
 * write is redone by the next Benutzen/Speichern, not recomputed from the
 * already adopted model.
 */
typedef enum oc_app_token_action {
    OC_APP_TOKEN_KEEP = 0,
    /* Bind an unbound token to owner. */
    OC_APP_TOKEN_BIND = 1,
    /* Bind an unbound token to no Gateway (OC_TOKEN_FILE_ORPHAN). */
    OC_APP_TOKEN_ORPHAN = 2
} oc_app_token_action;

typedef struct oc_app_token_plan {
    unsigned char action[OC_CONFIG_PROFILES_MAX];
    char owner[OC_CONFIG_PROFILES_MAX][OC_TOKEN_BINDING_CAPACITY];
} oc_app_token_plan;

/* The token binding (oc_token_binding_of: host, port, transport and pin)
 * of each used file slot ("" = a profile without one). */
typedef struct oc_app_token_owners {
    unsigned int used;
    char gateway[OC_CONFIG_PROFILES_MAX][OC_TOKEN_BINDING_CAPACITY];
} oc_app_token_owners;

/* A profile's token binding, and the active profile's; 0 (output "")
 * without one. A token is written, read and consumed only for its exact
 * binding: another address, port, transport or certificate pin is another
 * Gateway (#5). */
int oc_app_profile_token_binding(const oc_config_profile *profile, char *output,
    size_t capacity);
int oc_app_settings_token_binding(const oc_app_config *config, char *output, size_t capacity);
/* oc_token_binding_of for the window (which keeps oc_token_file.h out of
 * its headers: amake's name budget). */
int oc_app_token_binding(const char *host, unsigned int port, int tls, const char *fingerprint,
    char *output, size_t capacity);

void oc_app_token_owners_of(const oc_app_config *config, oc_app_token_owners *owners);

/* The list as loaded. */
void oc_app_token_plan_loaded(const oc_app_config *config, oc_app_token_plan *plan);

/* current is about to be replaced by edited (before adopt_prefs). */
void oc_app_token_plan_edit(const oc_app_config *current, const oc_app_config *edited,
    oc_app_token_plan *plan);

/* next joins pending: a slot with a step still pending keeps it (it was
 * planned against the files' real owner). */
void oc_app_token_plan_merge(oc_app_token_plan *pending, const oc_app_token_plan *next);

/* Whether Speichern's pruning keeps slot's unbound token. */
int oc_app_token_keep_unbound(const oc_app_token_plan *pending, unsigned int slot);

/* Whether a typed token may be written now (#4): only once the list naming
 * its slot was written (else the slot could belong to another profile after
 * a restart) and only with a Gateway to bind it to. Otherwise it goes back
 * into the window for the next try. */
int oc_app_prefs_token_writable(int list_saved, const char *binding);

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

/* The outcome claims only what was written: no stored token that was not,
 * no new name or link mode when OpenClawNode.prefs was not written (the
 * window keeps showing the mode in the file, #4). */
void oc_app_prefs_settle(oc_app_prefs_outcome *outcome, int token_saved, int node_saved);

/* Pairing summary of a connection: no Gateway, the stored credential's
 * state (paired with a device token, pending), none, another Gateway's,
 * or unreadable. Returns the text id. */
unsigned long oc_app_pair_state(int has_gateway, oc_credstore_result loaded, int device_token);

#endif
