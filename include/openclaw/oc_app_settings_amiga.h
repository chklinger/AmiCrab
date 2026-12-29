#ifndef OPENCLAW_OC_APP_SETTINGS_AMIGA_H
#define OPENCLAW_OC_APP_SETTINGS_AMIGA_H

#include <stddef.h>

#include "openclaw/oc_app_settings.h"

/*
 * The chat window's settings files (oc_app_settings.h for the rules):
 * Companion.prefs (ENV:, with Speichern also ENVARC:), a typed bootstrap
 * token for the chat and, when the node has no credentials yet, for the
 * node, OpenClawNode.prefs (endpoint, link mode, device name), the stored
 * pairing and the node's link mode. Every file access holds the chat
 * worker's stdio lock (oc_chat_amiga_files_obtain), as before.
 */

typedef struct oc_app_prefs_files {
    /* The active slot's chat token file and the binding a typed token is
     * bound to (oc_app_settings_token_binding of the adopted list: host,
     * port, transport, pin; "" = none: no token is written). */
    const char *token_path;
    const char *binding;
    /* The node's one-shot token file and credentials ("" = no node). */
    const char *node_token_path;
    const char *node_credential_path;
    /* The chat token file without its slot suffix and the token steps
     * still pending (oc_app_settings.h, #5); done steps are cleared. */
    const char *base_token_path;
    oc_app_token_plan *plan;
} oc_app_prefs_files;

typedef struct oc_app_prefs_written {
    int saved;
    /* Companion.prefs failed and a file could not be put back
     * (OC_CONFIG_AMIGA_ROLLBACK_FAILED): ENV:/ENVARC: may differ; the
     * caller shows MSG_PREFS_ROLLBACK_FAILED. */
    int rollback_failed;
    /* 0: the typed token was not written (or not tried: no list on disk,
     * no Gateway); the window gets it back. */
    int token_saved;
    int node_saved;
    /* The node's token file was written too. */
    int node_token;
    /* Every pending token binding was done. */
    int tokens_bound;
    /* #117: nothing was written: a pairing of an earlier version is not
     * decided yet (MSG_ADOPT_SAVE_BLOCKED). */
    int pairings_open;
} oc_app_prefs_written;

/* Writes everything for settings (token: the typed token or NULL). */
void oc_app_settings_amiga_write(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written);

/* The pairing summary of gateway_id's stored credential (oc_app_pair_state). */
void oc_app_settings_amiga_pair_state(const char *gateway_id, const char *credential_path,
    int tls, const char *fingerprint, char *output, size_t capacity);

/* The node's link mode ("SAFE"/"TRUSTED" in mode), or NULL when unknown. */
const char *oc_app_settings_amiga_exec_mode(char *mode, size_t capacity);

/*
 * Neu koppeln: forgets the stored pairing, binding's pending tokens and
 * unbound ones first, the credentials only after that (review: a pending
 * token left behind would pair again by itself). 1 when both are gone; 0
 * when the token file could not be rewritten (then the credentials stay
 * too) or the credentials could not be deleted; a retry finishes it.
 * A token file that cannot be read at all is never used either, so the
 * credentials still go; binding "" (no valid binding) leaves the token
 * file alone, which no connection without a binding reads.
 */
int oc_app_settings_amiga_forget_pairing(const char *credential_path, const char *token_path,
    const char *binding);

/* Carries out plan's token bindings (the list as loaded, or a pending
 * edit); done steps are cleared. 1 when nothing is left. */
int oc_app_settings_amiga_bind_tokens(const char *base_token_path, oc_app_token_plan *plan);

int oc_app_settings_amiga_file_exists(const char *path);

/*
 * #117, at the start before Settings or a connection: adopts each
 * version-1 record (AmiCrab and OpenClawNode up to 1.0.20) for what the
 * stored configuration 1.0.20 read names for it (oc_cred_adopt.h): the
 * chat's from ENV:/ENVARC: Companion.prefs and the icon's ToolTypes
 * (tooltypes, taken before Companion.prefs and the command line), the
 * node's from OpenClawNode.prefs. The records stay as they are; a decision
 * once written is never changed. Unclear ones stay pending for the
 * owner's local confirmation. The ToolTypes are those noted before
 * (oc_app_settings_amiga_note_tooltypes; none when never noted).
 */
void oc_app_settings_amiga_adopt_pairings(const char *base_credential_path,
    const char *node_credential_path);

/* #117: the icon's connection (ToolTypes over the defaults), noted before
 * Companion.prefs and the command line apply. */
void oc_app_settings_amiga_note_tooltypes(const char *host, unsigned int port, int tls,
    const char *fingerprint, const char *gateway_id);

/* The same again before Settings write any file: one the start could not
 * read or write is decided while the files are still the earlier
 * version's. 1 when no version-1 record is left undecided. */
int oc_app_settings_amiga_adopt_retry(void);

/* 1 when the record at credential_path awaits the owner's confirmation
 * for exactly this connection (oc_credstore_adopt_pending). */
int oc_app_settings_amiga_adopt_pending(const char *credential_path, const char *gateway_id,
    int tls, const char *fingerprint);

/* The owner confirmed it: oc_credstore_confirm; 1 when kept. */
int oc_app_settings_amiga_adopt_confirm(const char *credential_path, const char *gateway_id,
    int tls, const char *fingerprint);

#endif
