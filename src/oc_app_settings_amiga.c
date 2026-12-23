#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <proto/dos.h>

#include "openclaw/oc_app_settings_amiga.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_config_amiga.h"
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

int oc_app_settings_amiga_file_exists(const char *path)
{
    BPTR lock;
    if (path == NULL || path[0] == '\0') return 0;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) return 0;
    UnLock(lock);
    return 1;
}

void oc_app_settings_amiga_write(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written)
{
    oc_chat_amiga_files_obtain();
    written->saved = oc_config_amiga_save(settings, save_envarc) == OC_CONFIG_AMIGA_OK;
    written->token_saved = 1;
    written->node_token = 0;
    if (token != NULL)
        written->token_saved =
            oc_config_amiga_write_line(files->token_path, token) == OC_CONFIG_AMIGA_OK;
    /* One token pairs chat and node: a node without credentials gets the
     * same one-shot file Start-OpenClawNode hands it (it stores it as its
     * bootstrap credential and deletes the file). A paired node keeps its
     * credentials untouched. */
    if (oc_app_prefs_node_token_wanted(token != NULL, written->token_saved,
            files->node_token_path, 0) &&
        !oc_app_settings_amiga_file_exists(files->node_credential_path))
        written->node_token =
            oc_config_amiga_write_line(files->node_token_path, token) == OC_CONFIG_AMIGA_OK;
    written->node_saved = oc_config_amiga_set_node_settings(
        &settings->profiles[settings->active], exec_trusted ? "TRUSTED" : "SAFE",
        settings->device_name) == OC_CONFIG_AMIGA_OK;
    oc_chat_amiga_files_release();
}

void oc_app_settings_amiga_pair_state(const char *gateway_id, const char *credential_path,
    char *output, size_t capacity)
{
    oc_credential credential;
    oc_credstore_result loaded;
    if (gateway_id[0] == '\0') {
        copy_text(output, capacity, oc_text(oc_app_pair_state(0, OC_CREDSTORE_NOT_FOUND, 0)));
        return;
    }
    memset(&credential, 0, sizeof(credential));
    oc_chat_amiga_files_obtain();
    loaded = oc_credstore_load(credential_path, gateway_id, &credential);
    oc_chat_amiga_files_release();
    copy_text(output, capacity, oc_text(oc_app_pair_state(1, loaded,
        credential.token_kind == OC_CREDSTORE_TOKEN_DEVICE)));
    oc_credential_wipe(&credential);
}

const char *oc_app_settings_amiga_exec_mode(char *mode, size_t capacity)
{
    oc_config_amiga_result loaded;
    oc_chat_amiga_files_obtain();
    loaded = oc_config_amiga_exec_mode(mode, capacity);
    oc_chat_amiga_files_release();
    if (loaded == OC_CONFIG_AMIGA_OK &&
        (strcmp(mode, "TRUSTED") == 0 || strcmp(mode, "SAFE") == 0))
        return mode;
    return NULL;
}

void oc_app_settings_amiga_forget_pairing(const char *credential_path, const char *token_path)
{
    oc_chat_amiga_files_obtain();
    remove(credential_path);
    remove(token_path);
    oc_chat_amiga_files_release();
}
