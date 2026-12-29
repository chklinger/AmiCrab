#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_app_options.h"
#include "openclaw/oc_device_name.h"

const char *const oc_app_tooltype_names[OC_APP_TOOLTYPE_COUNT] = {
    "GATEWAY", "PORT", "TLS", "TLSFINGERPRINT", "SESSION", "GATEWAY_ID",
    "IDENTITY", "CREDENTIALS", "TOKENFILE", "HISTORY"
};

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

void oc_app_config_defaults(oc_chat_amiga_config *config)
{
    memset(config, 0, sizeof(*config));
    /* No compiled-in Gateway: host and gateway id stay empty until a
     * ToolType, Companion.prefs or the command line names one. */
    config->port = 18789U;
    copy_text(config->session_key, sizeof(config->session_key), "agent:main:main");
    copy_text(config->identity_path, sizeof(config->identity_path), "PROGDIR:OpenClaw.identity");
    copy_text(config->credential_path, sizeof(config->credential_path), "PROGDIR:OpenClawChat.credentials");
    copy_text(config->token_path, sizeof(config->token_path), "PROGDIR:OpenClaw.token");
    config->history_limit = OC_APP_DEFAULT_HISTORY;
}

void oc_app_history_limit(oc_chat_amiga_config *config, const char *value)
{
    unsigned long limit;
    limit = strtoul(value, NULL, 10);
    /* Most messages per page; 0 disables loading on start, and selecting a
     * session then pages with the default. Every page is also bounded to
     * OC_CHAT_HISTORY_PAGE_BYTES, so the count rarely matters. */
    if (limit <= 200UL) config->history_limit = (unsigned int)limit;
}

static void apply_port(oc_chat_amiga_config *config, const char *value)
{
    unsigned long port;
    port = strtoul(value, NULL, 10);
    if (port > 0UL && port <= 65535UL) config->port = (unsigned int)port;
}

void oc_app_tooltype_apply(oc_chat_amiga_config *config, const char *name, const char *value)
{
    if (value == NULL || name == NULL) return;
    /* PORT and TLS act on any value; the texts only on a non-empty one. */
    if (strcmp(name, "PORT") == 0) {
        apply_port(config, value);
        return;
    }
    if (strcmp(name, "TLS") == 0) {
        config->secure = strcmp(value, "1") == 0;
        return;
    }
    if (value[0] == '\0') return;
    if (strcmp(name, "GATEWAY") == 0)
        copy_text(config->host, sizeof(config->host), value);
    else if (strcmp(name, "TLSFINGERPRINT") == 0)
        copy_text(config->tls_fingerprint, sizeof(config->tls_fingerprint), value);
    else if (strcmp(name, "SESSION") == 0)
        copy_text(config->session_key, sizeof(config->session_key), value);
    else if (strcmp(name, "GATEWAY_ID") == 0)
        copy_text(config->gateway_id, sizeof(config->gateway_id), value);
    else if (strcmp(name, "IDENTITY") == 0)
        copy_text(config->identity_path, sizeof(config->identity_path), value);
    else if (strcmp(name, "CREDENTIALS") == 0)
        copy_text(config->credential_path, sizeof(config->credential_path), value);
    else if (strcmp(name, "TOKENFILE") == 0)
        copy_text(config->token_path, sizeof(config->token_path), value);
    else if (strcmp(name, "HISTORY") == 0)
        oc_app_history_limit(config, value);
}

/* NAME=path proof hooks: where each one's text is kept. */
typedef struct path_option {
    const char *prefix;
    size_t offset;
    size_t capacity;
} path_option;

#define PATH_OPTION(prefix, field) \
    { prefix, offsetof(oc_app_proof_paths, field), sizeof(((oc_app_proof_paths *)0)->field) }

static const path_option path_options[] = {
    PATH_OPTION("PROOF=", proof),
    PATH_OPTION("RESULT=", result),
    PATH_OPTION("STREAM=", stream),
    PATH_OPTION("REFRESH=", refresh),
    PATH_OPTION("LIVE=", live),
    PATH_OPTION("PAGED=", paged),
    PATH_OPTION("SCROLLLOG=", scroll),
    PATH_OPTION("PREFSLOG=", prefs),
    PATH_OPTION("SIDEBARLOG=", sidebar),
    PATH_OPTION("ROSTERLOG=", roster),
    PATH_OPTION("UNREADLOG=", unread),
    PATH_OPTION("ACTIVITYLOG=", activity),
    PATH_OPTION("LINKLOG=", link),
    PATH_OPTION("SHOTLOG=", shot),
    PATH_OPTION("UPDATELOG=", update),
    PATH_OPTION("COMPOSERLOG=", composer),
    PATH_OPTION("TERMLOG=", terminal),
    PATH_OPTION("NODELOG=", node),
    PATH_OPTION("SCREENLOG=", screen),
    PATH_OPTION("LOCALELOG=", locale)
};

static int has_prefix(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static int parse_path(oc_app_proof_paths *paths, const char *argument)
{
    unsigned int i;
    for (i = 0U; i < sizeof(path_options) / sizeof(path_options[0]); i++) {
        if (!has_prefix(argument, path_options[i].prefix)) continue;
        copy_text((char *)paths + path_options[i].offset, path_options[i].capacity,
            argument + strlen(path_options[i].prefix));
        return 1;
    }
    return 0;
}

/* Connection overrides; 1 when the argument was one. */
static int parse_connection(oc_app_options *options, oc_chat_amiga_config *config,
    const char *argument)
{
    if (has_prefix(argument, "GATEWAY="))
        copy_text(config->host, sizeof(config->host), argument + 8);
    else if (has_prefix(argument, "PORT="))
        apply_port(config, argument + 5);
    else if (strcmp(argument, "TLS") == 0)
        config->secure = 1;
    else if (has_prefix(argument, "TLSFINGERPRINT="))
        copy_text(config->tls_fingerprint, sizeof(config->tls_fingerprint), argument + 15);
    else if (has_prefix(argument, "SESSION=")) {
        options->explicit_session = 1;
        copy_text(config->session_key, sizeof(config->session_key), argument + 8);
    } else if (has_prefix(argument, "GATEWAY_ID="))
        copy_text(config->gateway_id, sizeof(config->gateway_id), argument + 11);
    else if (has_prefix(argument, "IDENTITY="))
        copy_text(config->identity_path, sizeof(config->identity_path), argument + 9);
    else if (has_prefix(argument, "CREDENTIALS="))
        copy_text(config->credential_path, sizeof(config->credential_path), argument + 12);
    else if (has_prefix(argument, "TOKENFILE="))
        copy_text(config->token_path, sizeof(config->token_path), argument + 10);
    else if (has_prefix(argument, "HISTORY="))
        oc_app_history_limit(config, argument + 8);
    else
        return 0;
    return 1;
}

/* Start hooks and the screen overrides of this start; 1 when it was one. */
static int parse_start(oc_app_options *options, const char *argument)
{
    if (has_prefix(argument, "MESSAGE="))
        copy_text(options->auto_message, sizeof(options->auto_message), argument + 8);
    else if (strcmp(argument, "AUTOPREFS") == 0)
        options->auto_prefs = 1;
    else if (has_prefix(argument, "AUTOPREFS=")) {
        unsigned long page;
        page = strtoul(argument + 10, NULL, 10);
        if (page < OC_APP_PREFS_PAGES) options->auto_prefs = (int)page + 1;
    } else if (strcmp(argument, "AUTOQUIT") == 0)
        options->auto_quit = 1;
    else if (strcmp(argument, "NEWTHREAD") == 0)
        options->auto_new_thread = 1;
    else if (has_prefix(argument, "AUTOMORE="))
        options->auto_more = (unsigned int)strtoul(argument + 9, NULL, 10);
    /* Screen proof hooks: they override Companion.prefs for this start
     * only and are never saved. */
    else if (has_prefix(argument, "SCREEN=")) {
        int custom;
        if (oc_screen_kind_parse(argument + 7, &custom))
            options->screen_override = custom ? 2 : 1;
    } else if (has_prefix(argument, "SCREENMODE=")) {
        options->screen_mode_override = 1;
        (void)oc_screen_mode_parse(argument + 11, &options->override_mode);
    } else if (strcmp(argument, "SCREENFAULT=WINDOW") == 0)
        options->screen_fault_window = 1;
    else if (strcmp(argument, "SHOTFAULT=NOFREEZE") == 0)
        options->shot_fault_nofreeze = 1;
    else
        return 0;
    return 1;
}

void oc_app_options_parse(oc_app_options *options, oc_chat_amiga_config *config,
    int argc, char **argv)
{
    int argument;
    memset(options, 0, sizeof(*options));
    for (argument = 1; argument < argc; argument++) {
        const char *text;
        text = argv[argument];
        if (text == NULL) continue;
        if (parse_path(&options->paths, text)) continue;
        if (parse_connection(options, config, text)) continue;
        (void)parse_start(options, text);
    }
}

void oc_app_device_name(oc_chat_amiga_config *config, const oc_app_config *settings)
{
    (void)oc_device_name_display(settings->device_name, "",
        config->display_name, sizeof(config->display_name));
}

int oc_app_slot_path(char *output, size_t capacity, const char *base, unsigned int slot)
{
    char suffix[8];
    if (oc_config_path_suffix(slot, suffix, sizeof(suffix)) != OC_CONFIG_OK) return 0;
    copy_text(output, capacity, base);
    strncat(output, suffix, capacity - strlen(output) - 1U);
    return 1;
}

void oc_app_connection_from_settings(oc_chat_amiga_config *config,
    const oc_app_config *settings, const char *base_credential_path,
    const char *base_token_path)
{
    const oc_config_profile *profile;
    char suffix[8];
    profile = &settings->profiles[settings->active];
    if (profile->host[0] != '\0') {
        copy_text(config->host, sizeof(config->host), profile->host);
        config->port = profile->port;
        config->secure = profile->tls;
        copy_text(config->tls_fingerprint, sizeof(config->tls_fingerprint),
            profile->tls_fingerprint);
        (void)oc_config_gateway_id(settings, config->gateway_id, sizeof(config->gateway_id));
    }
    copy_text(config->session_key, sizeof(config->session_key), settings->session_key);
    config->history_limit = settings->history_limit;
    oc_app_device_name(config, settings);
    /* Both files follow the profile's file slot (not its position, #5),
     * or neither does. */
    if (base_credential_path != NULL && base_credential_path[0] != '\0' &&
        oc_config_path_suffix(profile->file_slot, suffix, sizeof(suffix)) == OC_CONFIG_OK) {
        (void)oc_app_slot_path(config->credential_path, sizeof(config->credential_path),
            base_credential_path, profile->file_slot);
        (void)oc_app_slot_path(config->token_path, sizeof(config->token_path),
            base_token_path != NULL ? base_token_path : "", profile->file_slot);
    }
}

/* The applied profile with this file slot (any position, active or not). */
static const oc_config_profile *applied_slot_profile(const oc_app_config *applied,
    unsigned int slot)
{
    unsigned int i;
    for (i = 0U; i < applied->profile_count && i < OC_CONFIG_PROFILES_MAX; i++)
        if (applied->profiles[i].file_slot == slot) return &applied->profiles[i];
    return NULL;
}

/* Host, port, transport and pin: what the slot's pairing was made for. */
static int same_binding(const oc_config_profile *a, const oc_config_profile *b)
{
    return strcmp(a->host, b->host) == 0 && a->port == b->port &&
        (a->tls != 0) == (b->tls != 0) &&
        strcmp(a->tls_fingerprint, b->tls_fingerprint) == 0;
}

void oc_app_connection_adopt(oc_chat_amiga_config *config,
    const oc_app_config *settings, const char *base_credential_path,
    const char *base_token_path)
{
    const oc_config_profile *profile;
    char kept[sizeof(config->gateway_id)];
    int keep;
    if (config == NULL || settings == NULL) return;
    profile = &settings->profiles[settings->active];
    /* An unconfigured profile changes no address: the id stays anyway. */
    keep = config->gateway_id[0] != '\0' && profile->host[0] != '\0' &&
        strcmp(profile->host, config->host) == 0 && profile->port == config->port &&
        (profile->tls != 0) == (config->secure != 0) &&
        strcmp(profile->tls_fingerprint, config->tls_fingerprint) == 0;
    copy_text(kept, sizeof(kept), config->gateway_id);
    oc_app_connection_from_settings(config, settings, base_credential_path, base_token_path);
    if (keep) copy_text(config->gateway_id, sizeof(config->gateway_id), kept);
}

int oc_app_repair_target(oc_chat_amiga_config *target, const oc_chat_amiga_config *applied,
    const oc_app_config *applied_settings, const oc_app_config *edited,
    const char *base_credential_path, const char *base_token_path)
{
    const oc_config_profile *profile;
    const oc_config_profile *before;
    char suffix[8];
    unsigned int slot;
    if (target == NULL || applied == NULL || applied_settings == NULL || edited == NULL ||
        edited->active >= edited->profile_count || edited->active >= OC_CONFIG_PROFILES_MAX)
        return 0;
    profile = &edited->profiles[edited->active];
    slot = profile->file_slot;
    /* No address (yet), or no valid file slot. */
    if (profile->host[0] == '\0' || slot >= OC_CONFIG_PROFILES_MAX ||
        oc_config_path_suffix(slot, suffix, sizeof(suffix)) != OC_CONFIG_OK)
        return 0;
    /* Its files still belong to a Gateway removed in this edit. */
    if ((edited->retired_files & (1U << slot)) != 0U) return 0;
    /* The slot's files were paired with the applied settings: the edited
     * profile must name the same connection, or Use comes first. */
    before = applied_slot_profile(applied_settings, slot);
    if (before == NULL || !same_binding(before, profile)) return 0;
    /* Without base paths the files are the applied connection's own; they
     * are this slot's only when it is the applied active one. */
    if (base_credential_path == NULL || base_credential_path[0] == '\0') {
        if (applied_settings->active >= applied_settings->profile_count ||
            applied_settings->profiles[applied_settings->active].file_slot != slot)
            return 0;
    }
    if (target != applied) *target = *applied;
    /* As Use applies it: a gateway id of the same address stays. */
    oc_app_connection_adopt(target, edited, base_credential_path, base_token_path);
    return 1;
}

int oc_app_repair_click(oc_app_repair_confirm *confirm, unsigned long now_seconds)
{
    if (confirm == NULL) return 0;
    if (confirm->armed && now_seconds >= confirm->since &&
        now_seconds - confirm->since <= OC_APP_REPAIR_CONFIRM_SECONDS) {
        oc_app_repair_disarm(confirm);
        return 1;
    }
    confirm->armed = 1;
    confirm->since = now_seconds;
    return 0;
}

void oc_app_repair_disarm(oc_app_repair_confirm *confirm)
{
    if (confirm == NULL) return;
    confirm->armed = 0;
    confirm->since = 0UL;
}

void oc_app_settings_seed(oc_app_config *settings, const oc_chat_amiga_config *config)
{
    oc_config_profile *profile;
    profile = &settings->profiles[0];
    if (oc_config_valid_host(config->host)) {
        copy_text(profile->host, sizeof(profile->host), config->host);
        profile->port = config->port;
        profile->tls = config->secure;
        copy_text(profile->tls_fingerprint, sizeof(profile->tls_fingerprint),
            config->tls_fingerprint);
    }
    if (oc_config_valid_session(config->session_key))
        copy_text(settings->session_key, sizeof(settings->session_key), config->session_key);
    if (config->history_limit <= OC_CONFIG_HISTORY_MAX)
        settings->history_limit = config->history_limit;
}

/* Decimal digits of value followed by one space. */
static char *put_number(char *output, unsigned long value)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL);
    while (used != 0U) *output++ = digits[--used];
    *output++ = ' ';
    return output;
}

void oc_app_last_chat_scope(char *output, unsigned int active_slot,
    const oc_chat_amiga_config *config)
{
    /* "%u %u %u %s %s %s": bounded by the fields (3 numbers of at most
     * 10 digits, host 255, id 128, pin 95, 5 spaces). */
    char *end;
    end = put_number(output, (unsigned long)active_slot);
    end = put_number(end, (unsigned long)(unsigned int)config->secure);
    end = put_number(end, (unsigned long)config->port);
    *end = '\0';
    strcat(output, config->host);
    strcat(output, " ");
    strcat(output, config->gateway_id);
    strcat(output, " ");
    strcat(output, config->tls_fingerprint);
}

int oc_app_last_chat_read(FILE *file, const char *expected_scope, char *key, size_t capacity)
{
    char scope[OC_APP_LAST_CHAT_SCOPE_CAPACITY];
    char line[sizeof(((oc_chat_amiga_config *)0)->session_key) + 2U];
    char *end;
    if (file == NULL || fgets(scope, sizeof(scope), file) == NULL ||
        (end = strchr(scope, '\n')) == NULL) return 0;
    *end = '\0';
    if (strcmp(scope, expected_scope) != 0 || fgets(line, sizeof(line), file) == NULL ||
        (end = strchr(line, '\n')) == NULL || fgetc(file) != EOF) return 0;
    *end = '\0';
    if (!oc_config_valid_session(line)) return 0;
    copy_text(key, capacity, line);
    return 1;
}

int oc_app_last_chat_write(FILE *file, const char *scope, const char *session_key)
{
    return fprintf(file, "%s\n%s\n", scope, session_key) > 0;
}

int oc_app_draft_read(FILE *file, char *output, size_t capacity)
{
    size_t used;
    int extra;
    if (output == NULL || capacity < 2U) return 0;
    output[0] = '\0';
    if (file == NULL) return 0;
    used = fread(output, 1U, capacity - 1U, file);
    extra = fgetc(file);
    if (extra != EOF || used == 0U) {
        output[0] = '\0';
        return 0;
    }
    output[used] = '\0';
    return 1;
}
