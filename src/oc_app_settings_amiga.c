#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <proto/dos.h>

#include "openclaw/oc_app_settings_amiga.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_cred_adopt.h"
#include "openclaw/oc_app_options.h"
#include "openclaw/oc_token_file.h"

#define TOKEN_PATH_CAPACITY (sizeof(((oc_chat_amiga_config *)0)->token_path) + 8U)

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

/* The slot's token file name; 0 when it would be cut (it could be another
 * slot's file then). */
static int slot_token_path(const char *base, unsigned int slot, char *path, size_t capacity)
{
    char suffix[8];
    size_t length;
    if (base == NULL || base[0] == '\0') return 0;
    length = strlen(base);
    if (oc_config_path_suffix(slot, suffix, sizeof(suffix)) != OC_CONFIG_OK ||
        length + strlen(suffix) + 1U > capacity)
        return 0;
    memcpy(path, base, length);
    strcpy(path + length, suffix);
    return 1;
}

int oc_app_settings_amiga_bind_tokens(const char *base_token_path, oc_app_token_plan *plan)
{
    char path[TOKEN_PATH_CAPACITY];
    unsigned int slot;
    int done;
    done = 1;
    oc_chat_amiga_files_obtain();
    /* One bounded wait for the token lock for all slots (nested in Save's). */
    oc_config_amiga_token_batch_begin();
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++) {
        if (plan->action[slot] == OC_APP_TOKEN_KEEP) continue;
        if (!slot_token_path(base_token_path, slot, path, sizeof(path)) ||
            oc_config_amiga_token_bind(path, plan->action[slot] == OC_APP_TOKEN_BIND
                ? plan->owner[slot] : NULL) != OC_CONFIG_AMIGA_OK) {
            done = 0;
            continue;
        }
        plan->action[slot] = OC_APP_TOKEN_KEEP;
        plan->owner[slot][0] = '\0';
    }
    oc_config_amiga_token_batch_end();
    oc_chat_amiga_files_release();
    return done;
}

/* Speichern made settings permanent: every slot keeps only its Gateway's
 * pending token, unused slots lose theirs (#5). A slot pruned resolves a
 * binding still pending there. */
static void prune_tokens(const oc_app_config *settings, const char *base_token_path,
    oc_app_token_plan *plan)
{
    char path[TOKEN_PATH_CAPACITY];
    oc_app_token_owners owners;
    unsigned int slot;
    int used;
    oc_app_token_owners_of(settings, &owners);
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++) {
        if (!slot_token_path(base_token_path, slot, path, sizeof(path))) continue;
        used = (owners.used & (1U << slot)) != 0U;
        if (oc_config_amiga_token_keep(path, used ? owners.gateway[slot] : NULL,
                used && oc_app_token_keep_unbound(plan, slot)) != OC_CONFIG_AMIGA_OK)
            continue;
        plan->action[slot] = OC_APP_TOKEN_KEEP;
        plan->owner[slot][0] = '\0';
    }
}

/* The node's record is paired over the transport the node will use (its
 * prefs follow the active profile). */
static int node_credentials_usable(const oc_app_config *settings, const char *path)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    const oc_config_profile *profile;
    int usable;
    if (path == NULL || path[0] == '\0' || settings->active >= settings->profile_count)
        return 0;
    profile = &settings->profiles[settings->active];
    if (!oc_token_transport_of(profile->tls, profile->tls_fingerprint, transport,
            sizeof(transport)))
        return oc_app_settings_amiga_file_exists(path);
    usable = oc_credstore_bound_to(path, transport);
    memset(transport, 0, sizeof(transport));
    return usable;
}

static void write_settled(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written);

void oc_app_settings_amiga_write(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written)
{
    oc_chat_amiga_files_obtain();
    /* #117: still undecided pairings first, from the files as they are.
     * While one stays open (its decision could not be written), nothing
     * is written: Companion.prefs and OpenClawNode.prefs are the only
     * record of the connections it was used over. Missing, version-2 and
     * decided records never hold a save back. */
    if (!oc_app_settings_amiga_adopt_retry()) {
        written->saved = 0;
        written->rollback_failed = 0;
        written->token_saved = 0;
        written->node_saved = 0;
        written->node_token = 0;
        written->tokens_bound = 0;
        written->pairings_open = 1;
    } else {
        written->pairings_open = 0;
        write_settled(settings, save_envarc, token, files, exec_trusted, written);
    }
    oc_chat_amiga_files_release();
}

/* The write itself, under the caller's file lock (#117: only once no
 * earlier pairing is left open). */
static void write_settled(const oc_app_config *settings, int save_envarc,
    const char *token, const oc_app_prefs_files *files, int exec_trusted,
    oc_app_prefs_written *written)
{
    /* Every token step of this Save under one bounded wait for the token
     * lock: a busy lock (the node starting) costs one short delay, and
     * the steps then fail at once; the plan and the typed token are kept
     * for the next try. */
    oc_config_amiga_token_batch_begin();
    /* Binding never deletes anything: done first, whatever happens next. */
    written->tokens_bound = oc_app_settings_amiga_bind_tokens(files->base_token_path,
        files->plan);
    {
        oc_config_amiga_result saved;
        saved = oc_config_amiga_save(settings, save_envarc);
        written->saved = saved == OC_CONFIG_AMIGA_OK;
        written->rollback_failed = saved == OC_CONFIG_AMIGA_ROLLBACK_FAILED;
    }
    if (written->saved && save_envarc)
        prune_tokens(settings, files->base_token_path, files->plan);
    written->token_saved = 1;
    written->node_token = 0;
    /* A typed token is written only once the list naming its slot is (#4):
     * otherwise the slot could belong to another profile after a restart.
     * It is bound to the Gateway it was typed for; without one it is not
     * written. The caller hands it back to the window for the next try. */
    if (token != NULL)
        written->token_saved = oc_app_prefs_token_writable(written->saved, files->binding) &&
            oc_config_amiga_token_put(files->token_path, files->binding, token) ==
                OC_CONFIG_AMIGA_OK;
    /* One token pairs chat and node: a node without credentials gets the
     * same one-shot file Start-OpenClawNode hands it, bound to the same
     * Gateway (the node refuses it for another one). A paired node keeps
     * its credentials untouched. */
    /* Also for a node whose record is of an earlier version or of another
     * transport or pin (review #5): it uses that record never again and
     * pairs anew with this token; nothing is deleted. */
    if (oc_app_prefs_node_token_wanted(token != NULL, written->token_saved,
            files->node_token_path, 0) &&
        !node_credentials_usable(settings, files->node_credential_path))
        written->node_token =
            oc_config_amiga_token_put(files->node_token_path, files->binding, token) ==
                OC_CONFIG_AMIGA_OK;
    written->node_saved = oc_config_amiga_set_node_settings(
        &settings->profiles[settings->active], exec_trusted ? "TRUSTED" : "SAFE",
        settings->device_name) == OC_CONFIG_AMIGA_OK;
    oc_config_amiga_token_batch_end();
}

void oc_app_settings_amiga_pair_state(const char *gateway_id, const char *credential_path,
    int tls, const char *fingerprint, char *output, size_t capacity)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    oc_credential credential;
    oc_credstore_result loaded;
    if (gateway_id[0] == '\0') {
        copy_text(output, capacity, oc_text(oc_app_pair_state(0, OC_CREDSTORE_NOT_FOUND, 0)));
        return;
    }
    memset(&credential, 0, sizeof(credential));
    oc_chat_amiga_files_obtain();
    /* What the connection would use (review #5): the same transport. */
    loaded = oc_token_transport_of(tls, fingerprint, transport, sizeof(transport))
        ? oc_credstore_load_for(credential_path, gateway_id, transport, &credential)
        : OC_CREDSTORE_CORRUPT;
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

int oc_app_settings_amiga_forget_pairing(const char *credential_path, const char *token_path,
    const char *binding)
{
    oc_config_amiga_result forgot;
    int done;
    oc_chat_amiga_files_obtain();
    oc_config_amiga_token_batch_begin();
    forgot = oc_token_binding_valid(binding) ? oc_config_amiga_token_forget(token_path, binding)
                                             : OC_CONFIG_AMIGA_OK;
    /* INVALID: unreadable or oversized, which find never uses either. */
    done = forgot != OC_CONFIG_AMIGA_IO_ERROR;
    /* The ".bak" first, then the record (#49): a backup left behind would
     * bring the forgotten pairing back on the next read. */
    if (done && credential_path != NULL && credential_path[0] != '\0' &&
        oc_credstore_forget(credential_path) != OC_CREDSTORE_OK)
        done = 0;
    oc_config_amiga_token_batch_end();
    oc_chat_amiga_files_release();
    return done;
}

/* #117: the start's inputs, kept for the retry before a settings write
 * (static: the start and the window task only). */
static char adopt_env_text[OC_CONFIG_FILE_CAPACITY];
static char adopt_arc_text[OC_CONFIG_FILE_CAPACITY];
static char adopt_node_text[OC_CONFIG_FILE_CAPACITY];
static oc_cred_adopt_entry adopt_entries[OC_CRED_ADOPT_ENTRIES_MAX];
static char adopt_base[OC_CREDSTORE_PATH_CAPACITY];
static char adopt_node_path[OC_CREDSTORE_PATH_CAPACITY];
static oc_cred_adopt_conn adopt_tooltypes;
static int adopt_has_tooltypes;
static int adopt_ready;

/* Under the file lock: the stored texts as they are now; every
 * version-1 record decided once. 1 when none is left open (also when a
 * text could not be read but no record needs it). */
static int adopt_run(void)
{
    char path[OC_CREDSTORE_PATH_CAPACITY];
    size_t env_length;
    size_t arc_length;
    size_t node_length;
    unsigned int count;
    unsigned int slot;
    int env;
    int arc;
    int node;
    int settled;
    settled = 1;
    env_length = arc_length = node_length = 0U;
    count = 0U;
    env = oc_config_amiga_read_stored(0, adopt_env_text, sizeof(adopt_env_text), &env_length);
    arc = oc_config_amiga_read_stored(1, adopt_arc_text, sizeof(adopt_arc_text), &arc_length);
    if (env >= 0 && arc >= 0)
        count = oc_cred_adopt_chat_plan(env > 0 ? adopt_env_text : NULL, env_length,
            arc > 0 ? adopt_arc_text : NULL, arc_length,
            adopt_has_tooltypes ? &adopt_tooltypes : NULL, adopt_entries,
            OC_CRED_ADOPT_ENTRIES_MAX);
    if (adopt_base[0] != '\0')
        for (slot = 0U; slot < OC_CRED_ADOPT_PROFILES_MAX; slot++)
            if (oc_app_slot_path(path, sizeof(path), adopt_base, slot) &&
                !oc_cred_adopt_decide(path, slot, adopt_entries, count, env >= 0 && arc >= 0))
                settled = 0;
    /* The node's record, for the transport its prefs give the node: taken
     * here too, before Settings can rewrite those prefs. */
    if (adopt_node_path[0] != '\0') {
        node = oc_config_amiga_read_node_prefs(adopt_node_text, sizeof(adopt_node_text),
            &node_length);
        if (!oc_cred_adopt_decide_node(adopt_node_path, node > 0 ? adopt_node_text : NULL,
                node_length, node >= 0))
            settled = 0;
    }
    memset(adopt_env_text, 0, sizeof(adopt_env_text));
    memset(adopt_arc_text, 0, sizeof(adopt_arc_text));
    memset(adopt_node_text, 0, sizeof(adopt_node_text));
    memset(adopt_entries, 0, sizeof(adopt_entries));
    return settled;
}

static void copy_into(char *output, size_t capacity, const char *input)
{
    size_t length;
    length = input != NULL ? strlen(input) : 0U;
    if (length >= capacity) length = capacity - 1U;
    if (length != 0U) memcpy(output, input, length);
    output[length] = '\0';
}

void oc_app_settings_amiga_note_tooltypes(const char *host, unsigned int port, int tls,
    const char *fingerprint, const char *gateway_id)
{
    memset(&adopt_tooltypes, 0, sizeof(adopt_tooltypes));
    copy_into(adopt_tooltypes.host, sizeof(adopt_tooltypes.host), host);
    adopt_tooltypes.port = port;
    adopt_tooltypes.tls = tls;
    copy_into(adopt_tooltypes.tls_fingerprint, sizeof(adopt_tooltypes.tls_fingerprint),
        fingerprint);
    copy_into(adopt_tooltypes.gateway_id, sizeof(adopt_tooltypes.gateway_id), gateway_id);
    adopt_has_tooltypes = 1;
}

void oc_app_settings_amiga_adopt_pairings(const char *base_credential_path,
    const char *node_credential_path)
{
    adopt_base[0] = '\0';
    adopt_node_path[0] = '\0';
    /* Room for the longest slot suffix (".5"), never a truncated name. */
    if (base_credential_path != NULL && strlen(base_credential_path) + 3U <= sizeof(adopt_base))
        strcpy(adopt_base, base_credential_path);
    if (node_credential_path != NULL && strlen(node_credential_path) < sizeof(adopt_node_path))
        strcpy(adopt_node_path, node_credential_path);
    oc_chat_amiga_files_obtain();
    (void)adopt_run();
    oc_chat_amiga_files_release();
    adopt_ready = 1;
}

int oc_app_settings_amiga_adopt_retry(void)
{
    int settled;
    /* Before a write: what the start could not decide (a busy file, a
     * failed write) is decided from the files still as the earlier
     * version left them; decided ones stay (never changed). */
    if (!adopt_ready) return 1;
    oc_chat_amiga_files_obtain();
    settled = adopt_run();
    oc_chat_amiga_files_release();
    return settled;
}

int oc_app_settings_amiga_adopt_pending(const char *credential_path, const char *gateway_id,
    int tls, const char *fingerprint)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    int pending;
    if (credential_path == NULL || gateway_id == NULL || gateway_id[0] == '\0' ||
        !oc_token_transport_of(tls, fingerprint, transport, sizeof(transport)))
        return 0;
    oc_chat_amiga_files_obtain();
    pending = oc_credstore_adopt_pending(credential_path, gateway_id, transport);
    oc_chat_amiga_files_release();
    return pending;
}

int oc_app_settings_amiga_adopt_confirm(const char *credential_path, const char *gateway_id,
    int tls, const char *fingerprint)
{
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    int ok;
    if (credential_path == NULL || gateway_id == NULL || gateway_id[0] == '\0' ||
        !oc_token_transport_of(tls, fingerprint, transport, sizeof(transport)))
        return 0;
    oc_chat_amiga_files_obtain();
    ok = oc_credstore_confirm(credential_path, gateway_id, transport) == OC_CREDSTORE_OK;
    oc_chat_amiga_files_release();
    return ok;
}
