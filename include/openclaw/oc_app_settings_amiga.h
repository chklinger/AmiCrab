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
    /* The active slot's chat token file. */
    const char *token_path;
    /* The node's one-shot token file and credentials ("" = no node). */
    const char *node_token_path;
    const char *node_credential_path;
} oc_app_prefs_files;

typedef struct oc_app_prefs_written {
    int saved;
    int token_saved;
    int node_saved;
    /* The node's token file was written too. */
    int node_token;
} oc_app_prefs_written;

/* Writes everything for settings (token: the typed token or NULL). */
void oc_app_settings_amiga_write(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written);

/* The pairing summary of gateway_id's stored credential (oc_app_pair_state). */
void oc_app_settings_amiga_pair_state(const char *gateway_id, const char *credential_path,
    char *output, size_t capacity);

/* The node's link mode ("SAFE"/"TRUSTED" in mode), or NULL when unknown. */
const char *oc_app_settings_amiga_exec_mode(char *mode, size_t capacity);

/* Neu koppeln: forgets the stored pairing (credentials and token file). */
void oc_app_settings_amiga_forget_pairing(const char *credential_path, const char *token_path);

int oc_app_settings_amiga_file_exists(const char *path);

#endif
