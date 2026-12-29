#include <stdio.h>
#include <string.h>

#include "openclaw/oc_app_options.h"

#include "oc_test_tmpfile.h"

/*
 * Characterization of where the chat window's connection and start options
 * come from, as config_defaults, apply_tooltypes, apply_history_limit,
 * parse_arguments, apply_settings_connection, seed_settings_from_chat,
 * select_gateway_paths, last_chat_scope, restore_last_chat/save_last_chat
 * and load_composer_draft in src/openclaw_app.c did it inline up to
 * 0.9.18. The asymmetries are deliberate and pinned: ToolTypes ignore empty
 * texts while the command line copies them; ToolType TLS is on only for
 * "1" while the TLS argument is a flag; HISTORY above 200 is ignored.
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static void parse(oc_app_options *options, oc_chat_amiga_config *config, const char *a,
    const char *b, const char *c)
{
    char *argv[4];
    int argc;
    argv[0] = (char *)"OpenClaw";
    argc = 1;
    if (a != NULL) argv[argc++] = (char *)a;
    if (b != NULL) argv[argc++] = (char *)b;
    if (c != NULL) argv[argc++] = (char *)c;
    memset(options, 0x5A, sizeof(*options));
    oc_app_options_parse(options, config, argc, argv);
}

static void test_defaults(void)
{
    oc_chat_amiga_config config;
    memset(&config, 0x77, sizeof(config));
    oc_app_config_defaults(&config);
    CHECK(config.host[0] == '\0');
    CHECK(config.gateway_id[0] == '\0');
    CHECK(config.tls_fingerprint[0] == '\0');
    CHECK(config.display_name[0] == '\0');
    CHECK(config.port == 18789U);
    CHECK(config.secure == 0);
    CHECK(strcmp(config.session_key, "agent:main:main") == 0);
    CHECK(strcmp(config.identity_path, "PROGDIR:OpenClaw.identity") == 0);
    CHECK(strcmp(config.credential_path, "PROGDIR:OpenClawChat.credentials") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:OpenClaw.token") == 0);
    CHECK(config.history_limit == 200U);
    CHECK(OC_APP_DEFAULT_HISTORY == 200U);
}

static void test_history_limit(void)
{
    oc_chat_amiga_config config;
    oc_app_config_defaults(&config);
    oc_app_history_limit(&config, "50");
    CHECK(config.history_limit == 50U);
    oc_app_history_limit(&config, "0");
    CHECK(config.history_limit == 0U);
    oc_app_history_limit(&config, "200");
    CHECK(config.history_limit == 200U);
    oc_app_history_limit(&config, "201");
    CHECK(config.history_limit == 200U);
    /* Not a number reads as 0 (strtoul): loading on start is skipped. */
    oc_app_history_limit(&config, "many");
    CHECK(config.history_limit == 0U);
    oc_app_history_limit(&config, "12abc");
    CHECK(config.history_limit == 12U);
    /* A negative text wraps to a huge value and is ignored. */
    oc_app_history_limit(&config, "-1");
    CHECK(config.history_limit == 12U);
}

static void test_tooltypes(void)
{
    oc_chat_amiga_config config;
    unsigned int i;
    CHECK(OC_APP_TOOLTYPE_COUNT == 10U);
    CHECK(strcmp(oc_app_tooltype_names[0], "GATEWAY") == 0);
    CHECK(strcmp(oc_app_tooltype_names[9], "HISTORY") == 0);
    for (i = 0U; i < OC_APP_TOOLTYPE_COUNT; i++) CHECK(oc_app_tooltype_names[i] != NULL);
    oc_app_config_defaults(&config);
    oc_app_tooltype_apply(&config, "GATEWAY", "gw.local");
    oc_app_tooltype_apply(&config, "PORT", "443");
    oc_app_tooltype_apply(&config, "TLS", "1");
    oc_app_tooltype_apply(&config, "TLSFINGERPRINT", "AB:CD");
    oc_app_tooltype_apply(&config, "SESSION", "agent:main:x");
    oc_app_tooltype_apply(&config, "GATEWAY_ID", "gw.local:443");
    oc_app_tooltype_apply(&config, "IDENTITY", "S:id");
    oc_app_tooltype_apply(&config, "CREDENTIALS", "S:cred");
    oc_app_tooltype_apply(&config, "TOKENFILE", "S:token");
    oc_app_tooltype_apply(&config, "HISTORY", "20");
    CHECK(strcmp(config.host, "gw.local") == 0);
    CHECK(config.port == 443U);
    CHECK(config.secure == 1);
    CHECK(strcmp(config.tls_fingerprint, "AB:CD") == 0);
    CHECK(strcmp(config.session_key, "agent:main:x") == 0);
    CHECK(strcmp(config.gateway_id, "gw.local:443") == 0);
    CHECK(strcmp(config.identity_path, "S:id") == 0);
    CHECK(strcmp(config.credential_path, "S:cred") == 0);
    CHECK(strcmp(config.token_path, "S:token") == 0);
    CHECK(config.history_limit == 20U);

    /* Empty texts never replace a value. */
    oc_app_tooltype_apply(&config, "GATEWAY", "");
    oc_app_tooltype_apply(&config, "SESSION", "");
    oc_app_tooltype_apply(&config, "TLSFINGERPRINT", "");
    oc_app_tooltype_apply(&config, "GATEWAY_ID", "");
    oc_app_tooltype_apply(&config, "IDENTITY", "");
    oc_app_tooltype_apply(&config, "CREDENTIALS", "");
    oc_app_tooltype_apply(&config, "TOKENFILE", "");
    oc_app_tooltype_apply(&config, "HISTORY", "");
    CHECK(strcmp(config.host, "gw.local") == 0);
    CHECK(strcmp(config.session_key, "agent:main:x") == 0);
    CHECK(strcmp(config.tls_fingerprint, "AB:CD") == 0);
    CHECK(strcmp(config.token_path, "S:token") == 0);
    CHECK(config.history_limit == 20U);

    /* Absent ToolTypes and unknown names change nothing. */
    oc_app_tooltype_apply(&config, "GATEWAY", NULL);
    oc_app_tooltype_apply(&config, "PORT", NULL);
    oc_app_tooltype_apply(&config, "TLS", NULL);
    oc_app_tooltype_apply(&config, "DONOTWAIT", "1");
    oc_app_tooltype_apply(&config, NULL, "x");
    CHECK(config.port == 443U);
    CHECK(config.secure == 1);

    /* PORT keeps the value unless 1..65535. */
    oc_app_tooltype_apply(&config, "PORT", "0");
    CHECK(config.port == 443U);
    oc_app_tooltype_apply(&config, "PORT", "65536");
    CHECK(config.port == 443U);
    oc_app_tooltype_apply(&config, "PORT", "");
    CHECK(config.port == 443U);
    oc_app_tooltype_apply(&config, "PORT", "65535");
    CHECK(config.port == 65535U);
    oc_app_tooltype_apply(&config, "PORT", "1");
    CHECK(config.port == 1U);

    /* TLS: any present value other than "1" turns it off, also "". */
    oc_app_tooltype_apply(&config, "TLS", "yes");
    CHECK(config.secure == 0);
    oc_app_tooltype_apply(&config, "TLS", "1");
    CHECK(config.secure == 1);
    oc_app_tooltype_apply(&config, "TLS", "");
    CHECK(config.secure == 0);

    /* Overlong texts are cut to the field. */
    {
        char longer[700];
        memset(longer, 'h', sizeof(longer) - 1U);
        longer[sizeof(longer) - 1U] = '\0';
        oc_app_tooltype_apply(&config, "GATEWAY", longer);
        CHECK(strlen(config.host) == sizeof(config.host) - 1U);
        oc_app_tooltype_apply(&config, "IDENTITY", longer);
        CHECK(strlen(config.identity_path) == sizeof(config.identity_path) - 1U);
    }
}

static void test_arguments_paths(void)
{
    oc_app_options options;
    oc_chat_amiga_config config;
    static const char *const names[] = {
        "PROOF=", "RESULT=", "STREAM=", "REFRESH=", "LIVE=", "PAGED=", "SCROLLLOG=",
        "PREFSLOG=", "SIDEBARLOG=", "ROSTERLOG=", "UNREADLOG=", "ACTIVITYLOG=",
        "LINKLOG=", "NODELOG=", "SCREENLOG=", "LOCALELOG=", "SHOTLOG=", "COMPOSERLOG="
    };
    char argument[64];
    unsigned int i;
    oc_app_config_defaults(&config);
    parse(&options, &config, NULL, NULL, NULL);
    /* Cleared first; nothing given means every hook is off. */
    CHECK(options.paths.proof[0] == '\0');
    CHECK(options.paths.locale[0] == '\0');
    CHECK(options.paths.composer[0] == '\0');
    CHECK(options.auto_message[0] == '\0');
    CHECK(options.auto_quit == 0 && options.auto_new_thread == 0);
    CHECK(options.auto_prefs == 0 && options.auto_more == 0U);
    CHECK(options.explicit_session == 0);
    CHECK(options.screen_override == 0 && options.screen_mode_override == 0);
    CHECK(options.screen_fault_window == 0);
    for (i = 0U; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *field;
        char letter[2];
        letter[0] = (char)('a' + (int)i);
        letter[1] = '\0';
        strcpy(argument, names[i]);
        strcat(argument, "RAM:");
        strcat(argument, letter);
        parse(&options, &config, argument, NULL, NULL);
        field = i == 0U ? options.paths.proof : i == 1U ? options.paths.result
            : i == 2U ? options.paths.stream : i == 3U ? options.paths.refresh
            : i == 4U ? options.paths.live : i == 5U ? options.paths.paged
            : i == 6U ? options.paths.scroll : i == 7U ? options.paths.prefs
            : i == 8U ? options.paths.sidebar : i == 9U ? options.paths.roster
            : i == 10U ? options.paths.unread : i == 11U ? options.paths.activity
            : i == 12U ? options.paths.link : i == 13U ? options.paths.node
            : i == 14U ? options.paths.screen : i == 15U ? options.paths.locale
            : i == 16U ? options.paths.shot : options.paths.composer;
        CHECK(strcmp(field, argument + strlen(names[i])) == 0);
        /* Exactly one hook per argument. */
        CHECK(i == 0U || options.paths.proof[0] == '\0');
        CHECK(i == 15U || options.paths.locale[0] == '\0');
        CHECK(i == 16U || options.paths.shot[0] == '\0');
    }
    /* LOCALELOG= keeps its shorter field (255 characters). */
    {
        char longer[600];
        memcpy(longer, "LOCALELOG=", 10U);
        memset(longer + 10, 'p', sizeof(longer) - 11U);
        longer[sizeof(longer) - 1U] = '\0';
        parse(&options, &config, longer, NULL, NULL);
        CHECK(strlen(options.paths.locale) == OC_APP_LOCALE_LOG_CAPACITY - 1U);
        memcpy(longer, "PROOF=    ", 10U);
        parse(&options, &config, longer, NULL, NULL);
        CHECK(strlen(options.paths.proof) == OC_APP_PATH_CAPACITY - 1U);
    }
    /* An empty path switches a hook off; a later argument wins. */
    parse(&options, &config, "RESULT=RAM:a", "RESULT=RAM:b", NULL);
    CHECK(strcmp(options.paths.result, "RAM:b") == 0);
    parse(&options, &config, "RESULT=RAM:a", "RESULT=", NULL);
    CHECK(options.paths.result[0] == '\0');
}

static void test_arguments_connection(void)
{
    oc_app_options options;
    oc_chat_amiga_config config;
    oc_app_config_defaults(&config);
    parse(&options, &config, "GATEWAY=10.0.0.2", "PORT=443", "TLS");
    CHECK(strcmp(config.host, "10.0.0.2") == 0);
    CHECK(config.port == 443U);
    CHECK(config.secure == 1);
    /* The command line copies even an empty text. */
    parse(&options, &config, "GATEWAY=", "PORT=99999", NULL);
    CHECK(config.host[0] == '\0');
    CHECK(config.port == 443U);
    parse(&options, &config, "TLSFINGERPRINT=AA", "GATEWAY_ID=g:1", "SESSION=agent:main:y");
    CHECK(strcmp(config.tls_fingerprint, "AA") == 0);
    CHECK(strcmp(config.gateway_id, "g:1") == 0);
    CHECK(strcmp(config.session_key, "agent:main:y") == 0);
    CHECK(options.explicit_session == 1);
    parse(&options, &config, "IDENTITY=RAM:i", "CREDENTIALS=RAM:c", "TOKENFILE=RAM:t");
    CHECK(strcmp(config.identity_path, "RAM:i") == 0);
    CHECK(strcmp(config.credential_path, "RAM:c") == 0);
    CHECK(strcmp(config.token_path, "RAM:t") == 0);
    CHECK(options.explicit_session == 0);
    parse(&options, &config, "HISTORY=0", NULL, NULL);
    CHECK(config.history_limit == 0U);
    parse(&options, &config, "HISTORY=500", NULL, NULL);
    CHECK(config.history_limit == 0U);
    /* "TLS=1" is not the flag; "TLS" never turns TLS off. */
    config.secure = 0;
    parse(&options, &config, "TLS=1", "tls", NULL);
    CHECK(config.secure == 0);
    /* An empty SESSION= still counts as explicit (the last chat stays shut). */
    parse(&options, &config, "SESSION=", NULL, NULL);
    CHECK(options.explicit_session == 1);
    CHECK(config.session_key[0] == '\0');
}

static void test_arguments_start(void)
{
    oc_app_options options;
    oc_chat_amiga_config config;
    oc_app_config_defaults(&config);
    parse(&options, &config, "MESSAGE=Hallo Amiga", "AUTOQUIT", "NEWTHREAD");
    CHECK(strcmp(options.auto_message, "Hallo Amiga") == 0);
    CHECK(options.auto_quit == 1);
    CHECK(options.auto_new_thread == 1);
    parse(&options, &config, "AUTOPREFS", NULL, NULL);
    CHECK(options.auto_prefs == 1);
    parse(&options, &config, "AUTOPREFS=5", NULL, NULL);
    CHECK(options.auto_prefs == 6);
    /* Seven pages since 1.0.20 (Terminal before About). */
    parse(&options, &config, "AUTOPREFS=6", NULL, NULL);
    CHECK(options.auto_prefs == 7);
    parse(&options, &config, "AUTOPREFS=7", NULL, NULL);
    CHECK(options.auto_prefs == 0);
    parse(&options, &config, "AUTOPREFS=3", "AUTOPREFS=9", NULL);
    CHECK(options.auto_prefs == 4);
    parse(&options, &config, "AUTOPREFS=x", NULL, NULL);
    CHECK(options.auto_prefs == 1);
    parse(&options, &config, "AUTOMORE=3", NULL, NULL);
    CHECK(options.auto_more == 3U);
    parse(&options, &config, "SCREEN=CUSTOM", NULL, NULL);
    CHECK(options.screen_override == 2);
    parse(&options, &config, "SCREEN=WORKBENCH", NULL, NULL);
    CHECK(options.screen_override == 1);
    parse(&options, &config, "SCREEN=custom", NULL, NULL);
    CHECK(options.screen_override == 0);
    parse(&options, &config, "SCREENMODE=0x00029004,800,600,8", NULL, NULL);
    CHECK(options.screen_mode_override == 1);
    CHECK(options.override_mode.set == 1);
    CHECK(options.override_mode.display_id == 0x00029004UL);
    /* A malformed mode still overrides, with no mode (checked at open). */
    parse(&options, &config, "SCREENMODE=junk", NULL, NULL);
    CHECK(options.screen_mode_override == 1);
    CHECK(options.override_mode.set == 0);
    parse(&options, &config, "SCREENFAULT=WINDOW", NULL, NULL);
    CHECK(options.screen_fault_window == 1);
    parse(&options, &config, "SCREENFAULT=SCREEN", "BOGUS", NULL);
    CHECK(options.screen_fault_window == 0);
    CHECK(options.shot_fault_nofreeze == 0);
    parse(&options, &config, "SHOTFAULT=NOFREEZE", NULL, NULL);
    CHECK(options.shot_fault_nofreeze == 1 && options.screen_fault_window == 0);
    parse(&options, &config, "SHOTFAULT=OTHER", NULL, NULL);
    CHECK(options.shot_fault_nofreeze == 0);
    /* A MESSAGE= longer than the composer is cut to it. */
    {
        static char longer[OC_CHAT_AMIGA_INPUT_CAPACITY + 40U];
        memcpy(longer, "MESSAGE=", 8U);
        memset(longer + 8, 'm', sizeof(longer) - 9U);
        longer[sizeof(longer) - 1U] = '\0';
        parse(&options, &config, longer, NULL, NULL);
        CHECK(strlen(options.auto_message) == OC_CHAT_AMIGA_INPUT_CAPACITY - 1U);
    }
    /* NULL entries and argc 0 are harmless. */
    {
        char *argv[3];
        argv[0] = (char *)"OpenClaw";
        argv[1] = NULL;
        argv[2] = (char *)"AUTOQUIT";
        oc_app_options_parse(&options, &config, 3, argv);
        CHECK(options.auto_quit == 1);
        oc_app_options_parse(&options, &config, 0, argv);
        CHECK(options.auto_quit == 0);
    }
}

static void settings_with_profile(oc_app_config *settings, unsigned int slot, const char *host)
{
    oc_config_defaults(settings);
    while (settings->profile_count <= slot) (void)oc_config_add_profile(settings);
    settings->active = slot;
    strcpy(settings->profiles[slot].host, host);
    settings->profiles[slot].port = 18790U;
    settings->profiles[slot].tls = 1;
    strcpy(settings->profiles[slot].tls_fingerprint, "PIN");
    strcpy(settings->session_key, "agent:main:start");
    settings->history_limit = 30U;
}

static void test_connection_from_settings(void)
{
    oc_chat_amiga_config config;
    oc_app_config settings;
    char path[64];
    /* A configured profile: connection, gateway id, session, page size. */
    oc_app_config_defaults(&config);
    settings_with_profile(&settings, 0U, "nas.local");
    oc_app_connection_from_settings(&config, &settings, "PROGDIR:c", "PROGDIR:t");
    CHECK(strcmp(config.host, "nas.local") == 0);
    CHECK(config.port == 18790U);
    CHECK(config.secure == 1);
    CHECK(strcmp(config.tls_fingerprint, "PIN") == 0);
    CHECK(strcmp(config.gateway_id, "nas.local:18790") == 0);
    CHECK(strcmp(config.session_key, "agent:main:start") == 0);
    CHECK(config.history_limit == 30U);
    /* Slot 0 has no suffix. */
    CHECK(strcmp(config.credential_path, "PROGDIR:c") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:t") == 0);

    /* Slot 3 (the fourth Gateway) adds ".4" to both files. */
    oc_app_config_defaults(&config);
    settings_with_profile(&settings, 3U, "other");
    oc_app_connection_from_settings(&config, &settings, "PROGDIR:c", "PROGDIR:t");
    CHECK(strcmp(config.credential_path, "PROGDIR:c.4") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:t.4") == 0);
    CHECK(strcmp(config.gateway_id, "other:18790") == 0);

    /* #5: the files follow the profile's file slot, not its position: the
     * third of three paired Gateways, moved up by removing the second,
     * still uses ".3". */
    oc_app_config_defaults(&config);
    settings_with_profile(&settings, 2U, "third");
    strcpy(settings.profiles[0].host, "first");
    strcpy(settings.profiles[1].host, "second");
    CHECK(oc_config_remove_profile(&settings, 1U) == 1);
    CHECK(settings.active == 1U && settings.profiles[1].file_slot == 2U);
    oc_app_connection_from_settings(&config, &settings, "PROGDIR:c", "PROGDIR:t");
    CHECK(strcmp(config.gateway_id, "third:18790") == 0);
    CHECK(strcmp(config.credential_path, "PROGDIR:c.3") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:t.3") == 0);
    /* An out-of-range slot (never valid) leaves the files alone. */
    oc_app_config_defaults(&config);
    settings.profiles[1].file_slot = OC_CONFIG_PROFILES_MAX;
    oc_app_connection_from_settings(&config, &settings, "PROGDIR:c", "PROGDIR:t");
    CHECK(strcmp(config.credential_path, "PROGDIR:OpenClawChat.credentials") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:OpenClaw.token") == 0);
    settings_with_profile(&settings, 3U, "other");

    /* Without known bases the files stay (startup before the paths). */
    oc_app_config_defaults(&config);
    oc_app_connection_from_settings(&config, &settings, "", "PROGDIR:t");
    CHECK(strcmp(config.credential_path, "PROGDIR:OpenClawChat.credentials") == 0);
    CHECK(strcmp(config.token_path, "PROGDIR:OpenClaw.token") == 0);

    /* An unconfigured profile keeps ToolTypes/defaults for the connection,
     * but the session and page size always follow the settings. */
    oc_app_config_defaults(&config);
    oc_app_tooltype_apply(&config, "GATEWAY", "tooltype.host");
    oc_app_tooltype_apply(&config, "GATEWAY_ID", "tt:1");
    settings_with_profile(&settings, 0U, "");
    oc_app_connection_from_settings(&config, &settings, NULL, NULL);
    CHECK(strcmp(config.host, "tooltype.host") == 0);
    CHECK(strcmp(config.gateway_id, "tt:1") == 0);
    CHECK(config.port == 18789U);
    CHECK(strcmp(config.session_key, "agent:main:start") == 0);
    CHECK(config.history_limit == 30U);

    /* The device label; "" keeps the historical default (empty). */
    strcpy(settings.device_name, "A1200");
    oc_app_device_name(&config, &settings);
    CHECK(strcmp(config.display_name, "A1200") == 0);
    settings.device_name[0] = '\0';
    oc_app_device_name(&config, &settings);
    CHECK(config.display_name[0] == '\0');

    /* Slot paths. */
    CHECK(oc_app_slot_path(path, sizeof(path), "S:x", 1U) == 1);
    CHECK(strcmp(path, "S:x.2") == 0);
    strcpy(path, "keep");
    CHECK(oc_app_slot_path(path, sizeof(path), "S:x", OC_CONFIG_PROFILES_MAX) == 0);
    CHECK(strcmp(path, "keep") == 0);
    /* A long base is cut, the suffix truncated to what fits. */
    CHECK(oc_app_slot_path(path, 6U, "ABCDEFGH", 2U) == 1);
    CHECK(strcmp(path, "ABCDE") == 0);
}

static void test_settings_seed(void)
{
    oc_chat_amiga_config config;
    oc_app_config settings;
    oc_app_config_defaults(&config);
    oc_config_defaults(&settings);
    /* Nothing valid to seed: an empty host stays unconfigured. */
    oc_app_settings_seed(&settings, &config);
    CHECK(settings.profiles[0].host[0] == '\0');
    CHECK(strcmp(settings.session_key, "agent:main:main") == 0);
    CHECK(settings.history_limit == 200U);
    oc_app_tooltype_apply(&config, "GATEWAY", "seed.host");
    oc_app_tooltype_apply(&config, "PORT", "1234");
    oc_app_tooltype_apply(&config, "TLS", "1");
    oc_app_tooltype_apply(&config, "TLSFINGERPRINT", "FP");
    oc_app_tooltype_apply(&config, "SESSION", "agent:main:seed");
    oc_app_tooltype_apply(&config, "HISTORY", "7");
    oc_app_settings_seed(&settings, &config);
    CHECK(strcmp(settings.profiles[0].host, "seed.host") == 0);
    CHECK(settings.profiles[0].port == 1234U);
    CHECK(settings.profiles[0].tls == 1);
    CHECK(strcmp(settings.profiles[0].tls_fingerprint, "FP") == 0);
    CHECK(strcmp(settings.session_key, "agent:main:seed") == 0);
    CHECK(settings.history_limit == 7U);
    /* Invalid values are not seeded. */
    strcpy(config.host, "bad host");
    strcpy(config.session_key, "bad key");
    config.history_limit = 250U;
    oc_app_settings_seed(&settings, &config);
    CHECK(strcmp(settings.profiles[0].host, "seed.host") == 0);
    CHECK(strcmp(settings.session_key, "agent:main:seed") == 0);
    CHECK(settings.history_limit == 7U);
}

static FILE *file_with(const char *contents, size_t length)
{
    FILE *file;
    file = oc_test_tmpfile();
    if (file == NULL) return NULL;
    if (length != 0U) (void)fwrite(contents, 1U, length, file);
    rewind(file);
    return file;
}

static int read_last(const char *contents, const char *scope, char *key, size_t capacity)
{
    FILE *file;
    int ok;
    file = file_with(contents, strlen(contents));
    if (file == NULL) return -1;
    ok = oc_app_last_chat_read(file, scope, key, capacity);
    fclose(file);
    return ok;
}

static void test_last_chat(void)
{
    oc_chat_amiga_config config;
    char scope[OC_APP_LAST_CHAT_SCOPE_CAPACITY];
    char key[192];
    char record[1024];
    FILE *file;
    oc_app_config_defaults(&config);
    strcpy(config.host, "h");
    strcpy(config.gateway_id, "h:1");
    config.port = 1U;
    config.secure = 1;
    oc_app_last_chat_scope(scope, 2U, &config);
    CHECK(strcmp(scope, "2 1 1 h h:1 ") == 0);
    /* The longest fields still fit the scope buffer. */
    memset(config.host, 'h', sizeof(config.host) - 1U);
    config.host[sizeof(config.host) - 1U] = '\0';
    memset(config.gateway_id, 'g', sizeof(config.gateway_id) - 1U);
    config.gateway_id[sizeof(config.gateway_id) - 1U] = '\0';
    memset(config.tls_fingerprint, 'f', sizeof(config.tls_fingerprint) - 1U);
    config.tls_fingerprint[sizeof(config.tls_fingerprint) - 1U] = '\0';
    config.port = 65535U;
    oc_app_last_chat_scope(scope, 4294967295U, &config);
    CHECK(strlen(scope) < OC_APP_LAST_CHAT_SCOPE_CAPACITY);

    /* Round trip. */
    file = oc_test_tmpfile();
    CHECK(file != NULL);
    if (file != NULL) {
        CHECK(oc_app_last_chat_write(file, "S", "agent:main:abc") == 1);
        rewind(file);
        CHECK(oc_app_last_chat_read(file, "S", key, sizeof(key)) == 1);
        CHECK(strcmp(key, "agent:main:abc") == 0);
        fclose(file);
    }
    /* Another profile or connection: not this record. */
    CHECK(read_last("S\nagent:main:abc\n", "T", key, sizeof(key)) == 0);
    /* Incomplete, extended or invalid records are refused. */
    CHECK(read_last("", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\n", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\nagent:main:abc", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\nagent:main:abc\nX", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\nagent:main:abc\n\n", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\nbad key\n", "S", key, sizeof(key)) == 0);
    CHECK(read_last("S\n\n", "S", key, sizeof(key)) == 0);
    /* A key line longer than a session key cannot be complete. */
    memset(record, 'k', sizeof(record));
    record[0] = 'S';
    record[1] = '\n';
    record[300] = '\n';
    record[301] = '\0';
    CHECK(read_last(record, "S", key, sizeof(key)) == 0);
    /* 191 characters: the longest valid key. */
    record[193] = '\n';
    record[194] = '\0';
    CHECK(read_last(record, "S", key, sizeof(key)) == 1);
    CHECK(strlen(key) == 191U);
    /* Into a smaller buffer it is cut, never overrun. */
    CHECK(read_last("S\nagent:main:abc\n", "S", key, 6U) == 1);
    CHECK(strcmp(key, "agent") == 0);
    CHECK(oc_app_last_chat_read(NULL, "S", key, sizeof(key)) == 0);
}

static void test_draft(void)
{
    char draft[8];
    FILE *file;
    file = file_with("hello", 5U);
    CHECK(file != NULL && oc_app_draft_read(file, draft, sizeof(draft)) == 1);
    CHECK(strcmp(draft, "hello") == 0);
    if (file != NULL) fclose(file);
    /* Exactly capacity - 1 bytes is the longest draft. */
    file = file_with("1234567", 7U);
    CHECK(file != NULL && oc_app_draft_read(file, draft, sizeof(draft)) == 1);
    CHECK(strcmp(draft, "1234567") == 0);
    if (file != NULL) fclose(file);
    /* One more byte: not a draft this window wrote; nothing is restored. */
    file = file_with("12345678", 8U);
    CHECK(file != NULL && oc_app_draft_read(file, draft, sizeof(draft)) == 0);
    CHECK(draft[0] == '\0');
    if (file != NULL) fclose(file);
    file = file_with("", 0U);
    CHECK(file != NULL && oc_app_draft_read(file, draft, sizeof(draft)) == 0);
    CHECK(draft[0] == '\0');
    if (file != NULL) fclose(file);
    CHECK(oc_app_draft_read(NULL, draft, sizeof(draft)) == 0);
    CHECK(draft[0] == '\0');
    CHECK(oc_app_draft_read(NULL, draft, 1U) == 0);
    CHECK(oc_app_draft_read(NULL, NULL, 8U) == 0);
}

/* Compiled defaults < ToolTypes < Companion.prefs < command line. */
static void test_precedence(void)
{
    oc_chat_amiga_config config;
    oc_app_config settings;
    oc_app_options options;
    oc_app_config_defaults(&config);
    oc_app_tooltype_apply(&config, "GATEWAY", "tooltype");
    oc_app_tooltype_apply(&config, "SESSION", "agent:main:tt");
    CHECK(strcmp(config.host, "tooltype") == 0);
    settings_with_profile(&settings, 0U, "prefs");
    oc_app_connection_from_settings(&config, &settings, NULL, NULL);
    CHECK(strcmp(config.host, "prefs") == 0);
    CHECK(strcmp(config.session_key, "agent:main:start") == 0);
    parse(&options, &config, "GATEWAY=cli", "SESSION=agent:main:cli", NULL);
    CHECK(strcmp(config.host, "cli") == 0);
    CHECK(strcmp(config.session_key, "agent:main:cli") == 0);
    /* The command line does not re-derive the gateway id. */
    CHECK(strcmp(config.gateway_id, "prefs:18790") == 0);
}

/*
 * #45: Re-pair acts on the connection the window shows (the edited active
 * profile, as Use would apply it), and only when that slot's files were
 * paired for exactly that connection in the applied settings; otherwise
 * Use comes first (0, target untouched).
 */
#define REPAIR(t, e) oc_app_repair_target((t), &applied, &settings, (e), "PROGDIR:c", "PROGDIR:t")
static void test_repair_target(void)
{
    oc_chat_amiga_config applied;
    oc_chat_amiga_config target;
    oc_app_config settings;
    oc_app_config edited;
    unsigned int i;
    oc_app_config_defaults(&applied);
    settings_with_profile(&settings, 1U, "second");
    strcpy(settings.profiles[0].host, "first");
    settings.active = 0U;
    oc_app_connection_from_settings(&applied, &settings, "PROGDIR:c", "PROGDIR:t");
    CHECK(strcmp(applied.host, "first") == 0);

    /* Unchanged edit: the applied connection itself. */
    edited = settings;
    CHECK(REPAIR(&target, &edited) == 1);
    CHECK(strcmp(target.host, "first") == 0);
    CHECK(strcmp(target.credential_path, "PROGDIR:c") == 0);
    CHECK(strcmp(target.token_path, "PROGDIR:t") == 0);

    /* Another applied (inactive) Gateway chosen as default in the window:
     * its address and its own files; the applied connection is left alone. */
    edited.active = 1U;
    CHECK(REPAIR(&target, &edited) == 1);
    CHECK(strcmp(target.host, "second") == 0);
    CHECK(strcmp(target.gateway_id, "second:18790") == 0);
    CHECK(strcmp(target.credential_path, "PROGDIR:c.2") == 0);
    CHECK(strcmp(target.token_path, "PROGDIR:t.2") == 0);
    CHECK(strcmp(applied.host, "first") == 0);
    CHECK(strcmp(applied.credential_path, "PROGDIR:c") == 0);
    /* The same slot moved to another position keeps qualifying. */
    edited = settings;
    edited.profiles[0] = settings.profiles[1];
    edited.profiles[1] = settings.profiles[0];
    edited.active = 0U;
    CHECK(REPAIR(&target, &edited) == 1);
    CHECK(strcmp(target.credential_path, "PROGDIR:c.2") == 0);

    /* Any part of the binding edited but not used yet: refused, for the
     * active and an inactive applied profile alike. */
    edited = settings;
    strcpy(edited.profiles[0].host, "renamed");
    strcpy(target.host, "untouched");
    CHECK(REPAIR(&target, &edited) == 0);
    CHECK(strcmp(target.host, "untouched") == 0);
    edited = settings;
    edited.profiles[0].port = 18800U;
    CHECK(REPAIR(&target, &edited) == 0);
    edited = settings;
    edited.profiles[1].tls = 0;
    edited.active = 1U;
    CHECK(REPAIR(&target, &edited) == 0);
    edited = settings;
    strcpy(edited.profiles[1].tls_fingerprint, "OTHER");
    edited.active = 1U;
    CHECK(REPAIR(&target, &edited) == 0);
    CHECK(strcmp(target.host, "untouched") == 0);

    /* A profile without address (ToolType-only or not filled in). */
    edited = settings;
    edited.profiles[0].host[0] = '\0';
    CHECK(REPAIR(&target, &edited) == 0);

    /* An invalid file slot. */
    edited = settings;
    edited.profiles[0].file_slot = OC_CONFIG_PROFILES_MAX;
    CHECK(REPAIR(&target, &edited) == 0);

    /* A new profile on a slot the applied settings do not use. */
    edited = settings;
    CHECK(oc_config_add_profile(&edited) == 2);
    strcpy(edited.profiles[2].host, "second");
    edited.profiles[2].port = 18790U;
    edited.profiles[2].tls = 1;
    strcpy(edited.profiles[2].tls_fingerprint, "PIN");
    edited.active = 2U;
    CHECK(REPAIR(&target, &edited) == 0);

    /* All five slots used, one Gateway removed and a new one added: the
     * new one reuses the removed one's slot, whose files are not its own
     * until the edit is applied, even with the removed one's address. */
    edited = settings;
    while (edited.profile_count < OC_CONFIG_PROFILES_MAX) (void)oc_config_add_profile(&edited);
    for (i = 0U; i < edited.profile_count; i++) {
        CHECK(edited.profiles[i].file_slot == i);
        if (i >= 2U) {
            strcpy(edited.profiles[i].host, "gw0");
            edited.profiles[i].host[2] = (char)('0' + (int)i);
        }
    }
    {
        oc_app_config five;
        oc_chat_amiga_config five_applied;
        five = edited;
        five.retired_files = 0U;
        oc_app_config_defaults(&five_applied);
        oc_app_connection_from_settings(&five_applied, &five, "PROGDIR:c", "PROGDIR:t");
        CHECK(oc_config_remove_profile(&edited, 2U) == 1);
        CHECK(oc_config_add_profile(&edited) == 4);
        CHECK(edited.profiles[4].file_slot == 2U);
        strcpy(edited.profiles[4].host, "gw2");
        edited.active = 4U;
        strcpy(target.host, "untouched");
        CHECK(oc_app_repair_target(&target, &five_applied, &five, &edited,
            "PROGDIR:c", "PROGDIR:t") == 0);
        CHECK(strcmp(target.host, "untouched") == 0);
        /* The others still can be re-paired. */
        edited.active = 3U;
        CHECK(oc_app_repair_target(&target, &five_applied, &five, &edited,
            "PROGDIR:c", "PROGDIR:t") == 1);
        CHECK(strcmp(target.credential_path, "PROGDIR:c.5") == 0);
    }

    /* Without base paths: only the applied active slot (its own files). */
    edited = settings;
    CHECK(oc_app_repair_target(&target, &applied, &settings, &edited, "", "") == 1);
    CHECK(strcmp(target.credential_path, applied.credential_path) == 0);
    edited.active = 1U;
    CHECK(oc_app_repair_target(&target, &applied, &settings, &edited, NULL, NULL) == 0);

    /* No target without an edited active profile or any input. */
    edited = settings;
    edited.active = edited.profile_count;
    CHECK(REPAIR(&target, &edited) == 0);
    CHECK(REPAIR(NULL, &settings) == 0);
    CHECK(oc_app_repair_target(&target, NULL, &settings, &settings, "PROGDIR:c", "PROGDIR:t") == 0);
    CHECK(oc_app_repair_target(&target, &applied, NULL, &settings, "PROGDIR:c", "PROGDIR:t") == 0);
    CHECK(REPAIR(&target, NULL) == 0);
}
#undef REPAIR

/* #45: the second click confirms only soon after the first. */
static void test_repair_click(void)
{
    oc_app_repair_confirm confirm;
    memset(&confirm, 0, sizeof(confirm));
    CHECK(oc_app_repair_click(&confirm, 100UL) == 0);
    CHECK(confirm.armed == 1);
    CHECK(oc_app_repair_click(&confirm, 105UL) == 1);
    CHECK(confirm.armed == 0);
    /* After a confirmation it starts over. */
    CHECK(oc_app_repair_click(&confirm, 106UL) == 0);
    /* Minutes later one click only arms again. */
    CHECK(oc_app_repair_click(&confirm, 106UL + 180UL) == 0);
    CHECK(confirm.armed == 1 && confirm.since == 286UL);
    CHECK(oc_app_repair_click(&confirm, 286UL + OC_APP_REPAIR_CONFIRM_SECONDS) == 1);
    /* Just past the limit. */
    CHECK(oc_app_repair_click(&confirm, 400UL) == 0);
    CHECK(oc_app_repair_click(&confirm, 400UL + OC_APP_REPAIR_CONFIRM_SECONDS + 1UL) == 0);
    CHECK(confirm.armed == 1);
    /* Something else in between disarms. */
    oc_app_repair_disarm(&confirm);
    CHECK(confirm.armed == 0);
    CHECK(oc_app_repair_click(&confirm, 412UL) == 0);
    /* A clock set back never confirms. */
    CHECK(oc_app_repair_click(&confirm, 300UL) == 0);
    CHECK(confirm.since == 300UL);
    CHECK(oc_app_repair_click(&confirm, 300UL) == 1);
    CHECK(oc_app_repair_click(NULL, 1UL) == 0);
    oc_app_repair_disarm(NULL);
}

/* The fields the terminal's one connection is matched by
 * (oc_term_same_gateway in src/oc_term_grant.c, #6). */
static int same_terminal_gateway(const oc_chat_amiga_config *a, const oc_chat_amiga_config *b)
{
    return strcmp(a->host, b->host) == 0 && a->port == b->port &&
        (a->secure != 0) == (b->secure != 0) &&
        strcmp(a->tls_fingerprint, b->tls_fingerprint) == 0 &&
        strcmp(a->gateway_id, b->gateway_id) == 0 &&
        strcmp(a->identity_path, b->identity_path) == 0 &&
        strcmp(a->credential_path, b->credential_path) == 0;
}

/*
 * #6 regression (RTG16 terminal-settings proof): started with GATEWAY_ID=
 * on the command line, a Use or Save that only changed the Terminal page
 * rebuilt the connection with the derived id "127.0.0.1:19540"; the
 * terminal's connection (still "fixture-gateway") then refused every new
 * window as another Gateway. The same address keeps the id; another
 * address still takes the derived one, so a real switch is still refused.
 */
static void test_connection_adopt(void)
{
    static oc_chat_amiga_config start;
    static oc_chat_amiga_config terminal;
    static oc_chat_amiga_config config;
    static oc_app_config settings;
    char *argv[] = {
        "AmiCrab", "GATEWAY=127.0.0.1", "PORT=19540", "GATEWAY_ID=fixture-gateway",
        "CREDENTIALS=Shared:c", "TOKENFILE=Shared:t", NULL
    };
    static oc_app_options options;
    /* The start: Companion.prefs, then the command line (which wins). */
    oc_app_config_defaults(&start);
    oc_config_defaults(&settings);
    strcpy(settings.profiles[0].host, "127.0.0.1");
    settings.profiles[0].port = 19540U;
    settings.profiles[0].tls = 0;
    settings.active = 0U;
    oc_app_connection_from_settings(&start, &settings, NULL, NULL);
    oc_app_options_parse(&options, &start, 6, argv);
    CHECK(strcmp(start.gateway_id, "fixture-gateway") == 0);
    /* select_gateway_paths: the slot files of the active profile. */
    CHECK(oc_app_slot_path(start.credential_path, sizeof(start.credential_path),
        "Shared:c", settings.profiles[0].file_slot));
    terminal = start;

    /* Use with only new terminal defaults: still the same Gateway. */
    config = start;
    settings.term_lines = 1000U;
    settings.term_colours = 2U;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "fixture-gateway") == 0);
    CHECK(same_terminal_gateway(&terminal, &config));
    /* What it replaces: the bare rebuild names another id, refused. */
    config = start;
    oc_app_connection_from_settings(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.1:19540") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    /* A second Use/Save after the first keeps it too. */
    config = start;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    settings.term_lines = 10000U;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(same_terminal_gateway(&terminal, &config));
    /* The session and page size still follow the settings. */
    strcpy(settings.session_key, "agent:ops:other");
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.session_key, "agent:ops:other") == 0);
    CHECK(strcmp(config.gateway_id, "fixture-gateway") == 0);

    /* Another address is another Gateway: the derived id, refused. */
    config = start;
    settings.profiles[0].port = 19541U;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.1:19541") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    settings.profiles[0].port = 19540U;
    config = start;
    strcpy(settings.profiles[0].host, "127.0.0.2");
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.2:19540") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    strcpy(settings.profiles[0].host, "127.0.0.1");
    config = start;
    settings.profiles[0].tls = 1;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.1:19540") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    settings.profiles[0].tls = 0;
    config = start;
    strcpy(settings.profiles[0].tls_fingerprint, "PIN");
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.1:19540") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    settings.profiles[0].tls_fingerprint[0] = '\0';
    /* Another profile (its own slot files) on the same address: the id
     * stays, the credential file does not: still refused. */
    config = start;
    CHECK(oc_config_add_profile(&settings) == 1);
    strcpy(settings.profiles[1].host, "127.0.0.1");
    settings.profiles[1].port = 19540U;
    settings.profiles[1].tls = 0;
    settings.active = 1U;
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.credential_path, "Shared:c.2") == 0);
    CHECK(!same_terminal_gateway(&terminal, &config));
    settings.active = 0U;

    /* Without an id yet (nothing pinned, nothing derived), the derived. */
    config = start;
    config.gateway_id[0] = '\0';
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.gateway_id, "127.0.0.1:19540") == 0);
    /* An unconfigured profile changes no address: the id stays. */
    config = start;
    settings.profiles[0].host[0] = '\0';
    oc_app_connection_adopt(&config, &settings, "Shared:c", "Shared:t");
    CHECK(strcmp(config.host, "127.0.0.1") == 0);
    CHECK(strcmp(config.gateway_id, "fixture-gateway") == 0);
    strcpy(settings.profiles[0].host, "127.0.0.1");

    /* Re-pair acts on the connection Use would apply: the same id. */
    CHECK(oc_app_repair_target(&config, &start, &settings, &settings,
        "Shared:c", "Shared:t") == 1);
    CHECK(strcmp(config.gateway_id, "fixture-gateway") == 0);
    CHECK(same_terminal_gateway(&terminal, &config));
    oc_app_connection_adopt(NULL, &settings, NULL, NULL);
    oc_app_connection_adopt(&config, NULL, NULL, NULL);
}

int main(void)
{
    test_defaults();
    test_history_limit();
    test_tooltypes();
    test_arguments_paths();
    test_arguments_connection();
    test_arguments_start();
    test_connection_from_settings();
    test_settings_seed();
    test_last_chat();
    test_draft();
    test_precedence();
    test_repair_target();
    test_connection_adopt();
    test_repair_click();
    if (failures != 0U) {
        printf("app option tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("app option tests passed: %u checks\n", checks);
    return 0;
}
