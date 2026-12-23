#include <stdio.h>
#include <string.h>

#include "openclaw/oc_config.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static void test_defaults_and_validation(void)
{
    oc_app_config config;
    char error[OC_CONFIG_ERROR_CAPACITY];

    oc_config_defaults(&config);
    expect_true(config.profile_count == 1U && config.active == 0U,
        "defaults have one active profile");
    expect_true(config.profiles[0].host[0] == '\0' && config.profiles[0].port == 18789U,
        "default profile is unconfigured with the standard port");
    expect_true(config.profiles[0].tls == 0 &&
        config.profiles[0].tls_fingerprint[0] == '\0',
        "default profile uses plaintext without a stale pin");
    expect_true(strcmp(config.session_key, "agent:main:main") == 0,
        "default session is the main session");
    expect_true(config.history_limit == 200U && config.live_updates == 1 &&
        config.remember_window == 1, "default limits and toggles");
    expect_true(config.user_rgb == OC_CONFIG_DEFAULT_USER_RGB &&
        config.user_system_color == 0 && config.user_bold == 0 &&
        config.user_italic == 1 &&
        config.assistant_system_color == 1 && config.assistant_bold == 0 &&
        config.assistant_italic == 0, "default transcript presentation");
    /* An unconfigured single profile is a valid first-run state. */
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_OK,
        "unconfigured defaults validate");

    expect_true(oc_config_valid_host("192.0.2.92"), "dotted host is valid");
    expect_true(oc_config_valid_host("gateway.example.net"), "DNS host is valid");
    expect_true(!oc_config_valid_host(""), "empty host is invalid");
    expect_true(!oc_config_valid_host("host with space"), "space in host is invalid");
    expect_true(!oc_config_valid_host("host:18789"), "colon in host is invalid");
    expect_true(!oc_config_valid_host(".leading"), "leading dot is invalid");
    {
        char long_host[OC_CONFIG_HOST_MAX + 2U];
        memset(long_host, 'a', sizeof(long_host) - 1U);
        long_host[sizeof(long_host) - 1U] = '\0';
        expect_true(!oc_config_valid_host(long_host), "overlong host is invalid");
        long_host[OC_CONFIG_HOST_MAX] = '\0';
        expect_true(oc_config_valid_host(long_host), "118-character host is valid");
    }
    expect_true(!oc_config_valid_port(0UL) && !oc_config_valid_port(65536UL) &&
        oc_config_valid_port(1UL) && oc_config_valid_port(65535UL), "port range");
    expect_true(oc_config_valid_name("Zuhause") && !oc_config_valid_name("") &&
        !oc_config_valid_name("a=b") && !oc_config_valid_name(" lead"),
        "profile name rules");
    expect_true(oc_config_valid_session("agent:main:main") &&
        !oc_config_valid_session("") && !oc_config_valid_session("a b"),
        "session key rules");

    config.profiles[0].port = 0U;
    error[0] = '\0';
    expect_true(oc_config_validate(&config, error, sizeof(error)) != OC_CONFIG_OK &&
        error[0] != '\0', "invalid port fails validation with a reason");
    config.profiles[0].port = 18789U;
    config.history_limit = 201U;
    expect_true(oc_config_validate(&config, error, sizeof(error)) != OC_CONFIG_OK,
        "history above 200 fails validation");
    config.history_limit = 0U;
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_OK,
        "history 0 is allowed");
}

static void test_round_trip(void)
{
    oc_app_config config;
    oc_app_config loaded;
    char text[OC_CONFIG_FILE_CAPACITY];
    char error[OC_CONFIG_ERROR_CAPACITY];

    oc_config_defaults(&config);
    strcpy(config.profiles[0].name, "Zuhause");
    strcpy(config.profiles[0].host, "192.0.2.92");
    config.profiles[0].port = 18789U;
    expect_true(oc_config_add_profile(&config) == 1, "second profile added");
    strcpy(config.profiles[1].name, "Labor");
    strcpy(config.profiles[1].host, "labor.example.org");
    config.profiles[1].port = 443U;
    config.profiles[1].tls = 1;
    strcpy(config.profiles[1].tls_fingerprint,
        "00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:"
        "FF:EE:DD:CC:BB:AA:99:88:77:66:55:44:33:22:11:00");
    config.active = 1U;
    strcpy(config.session_key, "agent:main:amiga-test");
    config.history_limit = 50U;
    config.live_updates = 0;
    config.remember_window = 1;
    config.win_left = -4L;
    config.win_top = 20L;
    config.win_width = 760UL;
    config.win_height = 450UL;
    config.user_rgb = 0x123456UL;
    config.user_system_color = 0;
    config.user_bold = 1;
    config.user_italic = 0;
    config.assistant_rgb = 0xABCDEFUL;
    config.assistant_system_color = 0;
    config.assistant_bold = 0;
    config.assistant_italic = 1;

    expect_true(oc_config_write(&config, text, sizeof(text)) == OC_CONFIG_OK,
        "config serializes");
    expect_true(strstr(text, "ACTIVE=2\n") != NULL &&
        strstr(text, "GATEWAY1.HOST=192.0.2.92\n") != NULL &&
        strstr(text, "GATEWAY2.NAME=Labor\n") != NULL &&
        strstr(text, "GATEWAY2.PORT=443\n") != NULL &&
        strstr(text, "GATEWAY2.TLS=1\n") != NULL &&
        strstr(text, "GATEWAY2.TLSFINGERPRINT=00:11:22:33") != NULL &&
        strstr(text, "SESSION=agent:main:amiga-test\n") != NULL &&
        strstr(text, "HISTORY=50\n") != NULL &&
        strstr(text, "LIVE=0\n") != NULL &&
        strstr(text, "USERCOLOR=123456\n") != NULL &&
        strstr(text, "USERBOLD=1\n") != NULL &&
        strstr(text, "ASSISTANTCOLOR=ABCDEF\n") != NULL &&
        strstr(text, "ASSISTANTITALIC=1\n") != NULL &&
        strstr(text, "WINDOW=-4,20,760,450\n") != NULL,
        "serialized file holds every field");

    expect_true(oc_config_parse(&loaded, text, strlen(text), error, sizeof(error)) ==
        OC_CONFIG_OK, "serialized file parses");
    expect_true(loaded.profile_count == 2U && loaded.active == 1U,
        "profiles and active survive the round trip");
    expect_true(strcmp(loaded.profiles[0].name, "Zuhause") == 0 &&
        strcmp(loaded.profiles[1].host, "labor.example.org") == 0 &&
        loaded.profiles[1].port == 443U && loaded.profiles[1].tls == 1 &&
        strcmp(loaded.profiles[1].tls_fingerprint,
            config.profiles[1].tls_fingerprint) == 0,
        "profile fields and TLS pin survive");
    expect_true(strcmp(loaded.session_key, "agent:main:amiga-test") == 0 &&
        loaded.history_limit == 50U && loaded.live_updates == 0 &&
        loaded.remember_window == 1, "settings survive");
    expect_true(loaded.win_left == -4L && loaded.win_top == 20L &&
        loaded.win_width == 760UL && loaded.win_height == 450UL,
        "window box survives");
    expect_true(loaded.user_rgb == 0x123456UL && loaded.user_bold == 1 &&
        loaded.user_italic == 0 && loaded.assistant_rgb == 0xABCDEFUL &&
        loaded.assistant_system_color == 0 && loaded.assistant_italic == 1,
        "transcript presentation survives");
}

static void test_parse_tolerance(void)
{
    oc_app_config config;
    char error[OC_CONFIG_ERROR_CAPACITY];
    const char *crlf =
        "; Kommentar\r\n"
        "FORMAT=1\r\n"
        "ACTIVE=1\r\n"
        "GATEWAY1.NAME=Haupt\r\n"
        "GATEWAY1.HOST=10.0.0.1\r\n"
        "GATEWAY1.PORT=8080\r\n"
        "ZUKUNFT=unbekannt\r\n"
        "HISTORY=10\r\n";
    const char *bad_format = "FORMAT=9\nGATEWAY1.HOST=10.0.0.1\n";
    const char *bad_active = "ACTIVE=7\nGATEWAY1.HOST=10.0.0.1\n";
    const char *bad_host =
        "GATEWAY1.HOST=10.0.0.1\nGATEWAY2.NAME=Leer\nACTIVE=1\n";
    const char *bad_known_values =
        "GATEWAY1.HOST=host with space\nHISTORY=not-a-number\n";
    const char *bad_color = "USERCOLOR=12345G\n";
    const char *bad_tls =
        "GATEWAY1.HOST=10.0.0.1\nGATEWAY1.TLS=1\n"
        "GATEWAY1.TLSFINGERPRINT=not-a-pin\n";

    expect_true(oc_config_parse(&config, crlf, strlen(crlf), error, sizeof(error)) ==
        OC_CONFIG_OK, "CRLF file with unknown keys parses");
    expect_true(strcmp(config.profiles[0].host, "10.0.0.1") == 0 &&
        config.profiles[0].port == 8080U && config.history_limit == 10U,
        "CRLF values applied");

    expect_true(oc_config_parse(&config, bad_format, strlen(bad_format), error,
        sizeof(error)) != OC_CONFIG_OK, "unknown FORMAT fails");
    expect_true(config.profile_count == 1U && config.profiles[0].host[0] == '\0',
        "failed parse leaves defaults");
    expect_true(oc_config_parse(&config, bad_active, strlen(bad_active), error,
        sizeof(error)) != OC_CONFIG_OK, "out-of-range ACTIVE fails");
    /* A second profile without a host is inconsistent, not first-run. */
    expect_true(oc_config_parse(&config, bad_host, strlen(bad_host), error,
        sizeof(error)) != OC_CONFIG_OK, "missing host on profile 2 fails");
    expect_true(oc_config_parse(&config, bad_known_values,
        strlen(bad_known_values), error, sizeof(error)) != OC_CONFIG_OK,
        "recognized invalid values fail instead of using defaults");
    expect_true(oc_config_parse(&config, bad_color, strlen(bad_color), error,
        sizeof(error)) != OC_CONFIG_OK, "invalid RGB is rejected");
    expect_true(oc_config_parse(&config, bad_tls, strlen(bad_tls), error,
        sizeof(error)) != OC_CONFIG_OK, "invalid TLS fingerprint is rejected");
    {
        char overlong[OC_CONFIG_LINE_CAPACITY + 32U];
        size_t i;
        strcpy(overlong, "ZUKUNFT=");
        for (i = strlen(overlong); i + 2U < sizeof(overlong); i++)
            overlong[i] = 'x';
        overlong[i++] = '\n';
        overlong[i] = '\0';
        expect_true(oc_config_parse(&config, overlong, i, error,
            sizeof(error)) != OC_CONFIG_OK,
            "overlong preference line is rejected, not truncated");
    }

    expect_true(oc_config_parse(&config, "", 0U, error, sizeof(error)) == OC_CONFIG_OK,
        "empty file parses as defaults");
}

static void test_profiles_and_ids(void)
{
    oc_app_config config;
    char output[160];
    unsigned int i;

    oc_config_defaults(&config);
    strcpy(config.profiles[0].host, "amiga.lan");
    config.profiles[0].port = 18789U;
    expect_true(oc_config_gateway_id(&config, output, sizeof(output)) == OC_CONFIG_OK &&
        strcmp(output, "amiga.lan:18789") == 0, "gateway id is host:port");
    config.profiles[0].tls = 1;
    strcpy(config.profiles[0].tls_fingerprint,
        "00112233445566778899aabbccddeeffffeeddccbbaa99887766554433221100");
    expect_true(oc_config_gateway_id(&config, output, sizeof(output)) == OC_CONFIG_OK &&
        strcmp(output, "amiga.lan:18789") == 0,
        "WSS retains the paired endpoint identity");
    config.profiles[0].tls = 0;
    config.profiles[0].host[0] = '\0';
    expect_true(oc_config_gateway_id(&config, output, sizeof(output)) != OC_CONFIG_OK,
        "unconfigured profile has no gateway id");

    expect_true(oc_config_path_suffix(0U, output, sizeof(output)) == OC_CONFIG_OK &&
        output[0] == '\0', "slot 0 keeps the 0.6.x file names");
    expect_true(oc_config_path_suffix(1U, output, sizeof(output)) == OC_CONFIG_OK &&
        strcmp(output, ".2") == 0, "slot 1 appends .2");
    expect_true(oc_config_path_suffix(OC_CONFIG_PROFILES_MAX, output, sizeof(output)) !=
        OC_CONFIG_OK, "suffix rejects out-of-range slots");

    oc_config_defaults(&config);
    for (i = 1U; i < OC_CONFIG_PROFILES_MAX; i++)
        expect_true(oc_config_add_profile(&config) == (int)i, "profile added");
    expect_true(oc_config_add_profile(&config) < 0, "profile list is bounded");
    config.active = 3U;
    expect_true(oc_config_remove_profile(&config, 1U) == 1 &&
        config.profile_count == OC_CONFIG_PROFILES_MAX - 1U && config.active == 2U,
        "removing below the active slot shifts it");
    expect_true(oc_config_remove_profile(&config, 2U) == 1 && config.active == 0U,
        "removing the active slot falls back to the first");
    while (config.profile_count > 1U)
        expect_true(oc_config_remove_profile(&config, config.profile_count - 1U) == 1,
            "trailing profile removed");
    expect_true(oc_config_remove_profile(&config, 0U) == 0,
        "the last profile cannot be removed");
}

static void test_prefs_lines(void)
{
    char output[512];
    const char *prefs =
        "; Node Einstellungen\n"
        "EXEC=SAFE\n"
        "FUTUREKEY=keep me\n";

    expect_true(oc_config_get_prefs_line(prefs, strlen(prefs), "EXEC", output,
        sizeof(output)) == OC_CONFIG_OK && strcmp(output, "SAFE") == 0,
        "EXEC value read");
    expect_true(oc_config_get_prefs_line(prefs, strlen(prefs), "exec", output,
        sizeof(output)) == OC_CONFIG_OK, "key match is case-insensitive");
    expect_true(oc_config_get_prefs_line(prefs, strlen(prefs), "MISSING", output,
        sizeof(output)) == OC_CONFIG_INVALID_VALUE, "missing key reported");

    expect_true(oc_config_set_prefs_line(prefs, strlen(prefs), "EXEC", "TRUSTED",
        output, sizeof(output)) == OC_CONFIG_OK, "EXEC line replaced");
    expect_true(strcmp(output,
        "; Node Einstellungen\nEXEC=TRUSTED\nFUTUREKEY=keep me\n") == 0,
        "foreign lines and comments survive the rewrite");

    expect_true(oc_config_set_prefs_line("FUTUREKEY=keep me\n", 18U, "EXEC", "SAFE",
        output, sizeof(output)) == OC_CONFIG_OK &&
        strcmp(output, "FUTUREKEY=keep me\nEXEC=SAFE\n") == 0,
        "missing key is appended");
    expect_true(oc_config_set_prefs_line(NULL, 0U, "EXEC", "SAFE", output,
        sizeof(output)) == OC_CONFIG_OK && strcmp(output, "EXEC=SAFE\n") == 0,
        "empty file gains the key");
    expect_true(oc_config_set_prefs_line(prefs, strlen(prefs), "EXEC", "TRUSTED",
        output, 24U) == OC_CONFIG_BUFFER_TOO_SMALL, "short output rejected");

    {
        const char *crlf = "EXEC=TRUSTED\r\n";
        expect_true(oc_config_get_prefs_line(crlf, strlen(crlf), "EXEC", output,
            sizeof(output)) == OC_CONFIG_OK && strcmp(output, "TRUSTED") == 0,
            "CR is trimmed from the value");
    }
}

static void test_write_bounds(void)
{
    oc_app_config config;
    char text[64];
    oc_config_defaults(&config);
    strcpy(config.profiles[0].host, "10.0.0.1");
    expect_true(oc_config_write(&config, text, sizeof(text)) ==
        OC_CONFIG_BUFFER_TOO_SMALL, "short output buffer is rejected");
    expect_true(oc_config_write(NULL, text, sizeof(text)) ==
        OC_CONFIG_INVALID_ARGUMENT, "NULL config rejected");
    config.active = 5U;
    expect_true(oc_config_write(&config, text, sizeof(text)) ==
        OC_CONFIG_INVALID_VALUE, "invalid model is never serialized");
}

/* Geraetename: one bounded native-charset label shared by chat and node. */
static void test_device_name(void)
{
    oc_app_config config;
    char error[OC_CONFIG_ERROR_CAPACITY];
    char text[OC_CONFIG_FILE_CAPACITY];
    char prefs[512];
    char value[OC_CONFIG_LINE_CAPACITY];
    char name[OC_DEVICE_NAME_CAPACITY];
    char wire[OC_DEVICE_NAME_UTF8_CAPACITY];
    char longest[OC_DEVICE_NAME_MAX + 2U];
    char latin_max[OC_DEVICE_NAME_MAX + 1U];
    const char *node_prefs;

    oc_config_defaults(&config);
    expect_true(config.device_name[0] == '\0', "no device name by default");
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_OK,
        "the empty device name validates");
    expect_true(oc_device_name_display(config.device_name, OC_DEVICE_NAME_CHAT_DEFAULT,
            wire, sizeof(wire)) == 0 && strcmp(wire, "OpenClaw Amiga") == 0,
        "chat keeps its historical label without a name");
    expect_true(oc_device_name_display("", OC_DEVICE_NAME_NODE_DEFAULT,
            wire, sizeof(wire)) == 0 && strcmp(wire, "Workbench Amiga") == 0,
        "node keeps its historical label without a name");

    expect_true(oc_device_name_valid("A3000 Keller"), "plain name is valid");
    expect_true(oc_device_name_valid("B\xFCro-A4000"), "Latin-1 umlaut is valid");
    expect_true(!oc_device_name_valid(" A3000") && !oc_device_name_valid("A3000 "),
        "edge spaces are rejected");
    expect_true(!oc_device_name_valid("A3000\nrole: admin"), "newline injection rejected");
    expect_true(!oc_device_name_valid("A3000\r"), "carriage return rejected");
    expect_true(!oc_device_name_valid("A\x1b[2J"), "escape sequence rejected");
    expect_true(!oc_device_name_valid("A\tB"), "tab rejected");
    expect_true(!oc_device_name_valid("A\x7f"), "DEL rejected");
    expect_true(!oc_device_name_valid("A\x85" "B") && !oc_device_name_valid("A\x9b" "B"),
        "C1 controls (NEL, CSI) rejected");
    memset(longest, 'x', sizeof(longest) - 1U);
    longest[sizeof(longest) - 1U] = '\0';
    expect_true(!oc_device_name_valid(longest), "33 characters rejected");
    longest[OC_DEVICE_NAME_MAX] = '\0';
    expect_true(oc_device_name_valid(longest), "32 characters accepted");

    /* Encoding: the widest valid name still fits the UTF-8 wire buffer. */
    memset(latin_max, '\xE4', OC_DEVICE_NAME_MAX);
    latin_max[OC_DEVICE_NAME_MAX] = '\0';
    expect_true(oc_device_name_display(latin_max, OC_DEVICE_NAME_CHAT_DEFAULT,
            wire, sizeof(wire)) == 1 && strlen(wire) == OC_DEVICE_NAME_MAX * 2U &&
        (unsigned char)wire[0] == 0xC3U && (unsigned char)wire[1] == 0xA4U,
        "32 umlauts convert to 64 UTF-8 bytes");
    expect_true(oc_device_name_display("B\xFCro", OC_DEVICE_NAME_CHAT_DEFAULT,
            wire, sizeof(wire)) == 1 && strcmp(wire, "B\xC3\xBCro") == 0,
        "Latin-1 name is sent as UTF-8");
    expect_true(oc_device_name_display("bad\nname", OC_DEVICE_NAME_CHAT_DEFAULT,
            wire, sizeof(wire)) == 0 && strcmp(wire, "OpenClaw Amiga") == 0,
        "an invalid name falls back to the default label");
    expect_true(oc_device_name_display("B\xFCro", OC_DEVICE_NAME_CHAT_DEFAULT,
            wire, 5U) == 0 && strcmp(wire, "") == 0,
        "a short buffer never yields a truncated name");

    strcpy(config.device_name, "x\x01y");
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_INVALID_VALUE &&
        strstr(error, "Device name") != NULL, "model validation rejects a control character");
    strcpy(config.device_name, "A3000 Keller");
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_OK,
        "model validation accepts the name");
    /* Companion.prefs never carries it: the node prefs are the one store. */
    expect_true(oc_config_write(&config, text, sizeof(text)) == OC_CONFIG_OK &&
        strstr(text, "A3000 Keller") == NULL && strstr(text, "DEVICENAME") == NULL,
        "Companion.prefs does not duplicate the device name");

    /* Shared store: written beside foreign keys, read back by both programs. */
    node_prefs = "EXEC=SAFE\nHOST=gw.local\nFOREIGN=1\n";
    expect_true(oc_config_set_prefs_line(node_prefs, strlen(node_prefs),
            OC_DEVICE_NAME_PREFS_KEY, "B\xFCro A4000", prefs, sizeof(prefs)) == OC_CONFIG_OK &&
        strstr(prefs, "FOREIGN=1\n") != NULL && strstr(prefs, "HOST=gw.local\n") != NULL,
        "DEVICENAME is written without touching other keys");
    expect_true(oc_config_get_prefs_line(prefs, strlen(prefs), OC_DEVICE_NAME_PREFS_KEY,
            value, sizeof(value)) == OC_CONFIG_OK &&
        oc_device_name_from_prefs_value(value, name, sizeof(name)) == 1 &&
        strcmp(name, "B\xFCro A4000") == 0, "DEVICENAME persists and reloads");
    expect_true(oc_device_name_from_prefs_value("A3000\r\n", name, sizeof(name)) == 1 &&
        strcmp(name, "A3000") == 0, "CRLF prefs line is accepted");
    expect_true(oc_device_name_from_prefs_value("", name, sizeof(name)) == 0 &&
        name[0] == '\0', "an empty DEVICENAME means none");
    expect_true(oc_device_name_from_prefs_value("a\x1b" "b", name, sizeof(name)) == 0 &&
        name[0] == '\0', "a corrupt DEVICENAME is ignored, not truncated");
    expect_true(oc_device_name_from_prefs_value(longest, name, sizeof(name)) == 1,
        "the longest name reloads");
    memset(longest, 'x', sizeof(longest) - 1U);
    longest[sizeof(longest) - 1U] = '\0';
    expect_true(oc_device_name_from_prefs_value(longest, name, sizeof(name)) == 0 &&
        name[0] == '\0', "an overlong DEVICENAME is ignored, not truncated");
}

/* SCREEN/SCREENMODE: next-start screen choice, compatible with older files. */
/*
 * 0.9.13: the running node re-reads DEVICENAME= from the very file the chat
 * writes, and logs in again once, only when idle.
 */
static void test_device_name_follow(void)
{
    char prefs[512];
    char cleared[512];
    char name[OC_DEVICE_NAME_CAPACITY];
    char label[OC_DEVICE_NAME_UTF8_CAPACITY];
    const char *node_prefs;
    const char *announced;
    oc_device_name_follow follow;

    /* Scan of a whole prefs text, as written by the chat's line editor. */
    node_prefs = "EXEC=SAFE\nHOST=gw.local\nPORT=18789\nTLS=0\nTLSFINGERPRINT=\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_NONE && name[0] == '\0',
        "prefs without DEVICENAME scan as no name");
    expect_true(oc_config_set_prefs_line(node_prefs, strlen(node_prefs),
            OC_DEVICE_NAME_PREFS_KEY, "B\xFCro A4000", prefs, sizeof(prefs)) == OC_CONFIG_OK &&
        oc_device_name_from_prefs_text(prefs, strlen(prefs), name, sizeof(name)) ==
            OC_DEVICE_NAME_SCAN_SET && strcmp(name, "B\xFCro A4000") == 0,
        "the node scan reads the name the chat wrote");
    expect_true(oc_config_set_prefs_line(prefs, strlen(prefs), OC_DEVICE_NAME_PREFS_KEY, "",
            cleared, sizeof(cleared)) == OC_CONFIG_OK &&
        oc_device_name_from_prefs_text(cleared, strlen(cleared), name, sizeof(name)) ==
            OC_DEVICE_NAME_SCAN_NONE && name[0] == '\0' &&
        strstr(cleared, "HOST=gw.local\n") != NULL && strstr(cleared, "EXEC=SAFE\n") != NULL,
        "clearing the name in the chat scans as no name; other keys stay");
    node_prefs = "devicename=A3000\r\nHOST=gw\r\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_SET && strcmp(name, "A3000") == 0,
        "case-insensitive key and CRLF lines, as at node startup");
    node_prefs = "DEVICENAME=A3000\nDEVICENAME=A4000";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_SET && strcmp(name, "A4000") == 0,
        "the last DEVICENAME line wins, also without a final newline");
    node_prefs = "DEVICENAME=A3000\nDEVICENAME= bad\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_INVALID && name[0] == '\0',
        "an invalid last name means no name, never a stale or partial one");
    node_prefs = "DEVICENAME=xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_INVALID && name[0] == '\0',
        "an overlong name is rejected, not truncated");
    node_prefs = "XDEVICENAME=A3000\nDEVICENAMEX=A2000\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, strlen(node_prefs),
            name, sizeof(name)) == OC_DEVICE_NAME_SCAN_NONE,
        "only the exact key counts");
    node_prefs = "DEVICENAME=A3000\0DEVICENAME=A4000\n";
    expect_true(oc_device_name_from_prefs_text(node_prefs, 34U, name, sizeof(name)) ==
            OC_DEVICE_NAME_SCAN_SET && strcmp(name, "A3000") == 0,
        "a NUL ends the text");
    expect_true(oc_device_name_from_prefs_text(NULL, 0U, name, sizeof(name)) ==
            OC_DEVICE_NAME_SCAN_NONE && name[0] == '\0', "no text, no name");

    /* Follow state: one change, one re-login, only when quiet. */
    oc_device_name_follow_init(&follow, "Workbench Amiga");
    announced = oc_device_name_follow_begin(&follow);
    expect_true(strcmp(announced, "Workbench Amiga") == 0 && !follow.pending,
        "the first login announces the startup label");
    expect_true(!oc_device_name_follow_set(&follow, "Workbench Amiga") &&
        !oc_device_name_follow_due(&follow, 999999UL),
        "re-reading an unchanged name never asks for a re-login");
    (void)oc_device_name_display("B\xFCro", OC_DEVICE_NAME_NODE_DEFAULT, label, sizeof(label));
    expect_true(oc_device_name_follow_set(&follow, label) && follow.pending,
        "a new name makes a re-login pending");
    expect_true(!oc_device_name_follow_due(&follow, 0UL) &&
        !oc_device_name_follow_due(&follow, OC_DEVICE_NAME_RELOGIN_QUIET_MS - 1UL),
        "no re-login while requests are recent");
    expect_true(oc_device_name_follow_due(&follow, OC_DEVICE_NAME_RELOGIN_QUIET_MS),
        "re-login once the session was quiet");
    announced = oc_device_name_follow_begin(&follow);
    expect_true(strcmp(announced, "B\xC3\xBCro") == 0 && !follow.pending &&
        !oc_device_name_follow_due(&follow, 999999UL),
        "the next login announces the UTF-8 name and clears pending (no loop)");
    expect_true(!oc_device_name_follow_set(&follow, label),
        "the same name read again after the re-login stays quiet");

    /* Clearing: back to the historical node label. */
    (void)oc_device_name_display("", OC_DEVICE_NAME_NODE_DEFAULT, label, sizeof(label));
    expect_true(oc_device_name_follow_set(&follow, label) &&
        strcmp(oc_device_name_follow_begin(&follow), "Workbench Amiga") == 0,
        "a cleared name re-logs in with the default label");

    /* A quick A -> B -> A before the node was idle causes no re-login. */
    expect_true(oc_device_name_follow_set(&follow, "A3000") &&
        !oc_device_name_follow_set(&follow, "Workbench Amiga") &&
        !oc_device_name_follow_due(&follow, 999999UL),
        "switching back before the re-login cancels it");

    /* Unusable input never changes the announced name. */
    expect_true(!oc_device_name_follow_set(&follow, "") &&
        !oc_device_name_follow_set(&follow, NULL) &&
        strcmp(follow.wanted, "Workbench Amiga") == 0,
        "an empty or missing label is ignored");
    oc_device_name_follow_init(&follow, NULL);
    expect_true(strcmp(follow.session, OC_DEVICE_NAME_NODE_DEFAULT) == 0,
        "init without a label uses the node default");
}

static void test_screen_settings(void)
{
    oc_app_config config;
    oc_app_config loaded;
    char text[OC_CONFIG_FILE_CAPACITY];
    char error[OC_CONFIG_ERROR_CAPACITY];
    /* A 0.9.5 file: no screen keys at all. */
    const char *old_file =
        "FORMAT=1\nACTIVE=1\nGATEWAY1.NAME=Zuhause\nGATEWAY1.HOST=192.0.2.92\n"
        "GATEWAY1.PORT=18789\nSESSION=agent:main:main\nHISTORY=200\nLIVE=1\n"
        "REMEMBERWIN=1\nWINDOW=12,30,760,450\n";
    char with_screen[1024];

    oc_config_defaults(&config);
    expect_true(config.screen_custom == 0 && !config.screen_mode.set &&
        config.screen_mode.display_id == OC_SCREEN_INVALID_ID,
        "default start screen is the Workbench without a mode");
    expect_true(oc_config_parse(&loaded, old_file, strlen(old_file), error,
            sizeof(error)) == OC_CONFIG_OK &&
        loaded.screen_custom == 0 && !loaded.screen_mode.set &&
        loaded.screen_ignored == 0 && loaded.win_left == 12L &&
        loaded.win_width == 760UL,
        "prior prefs without screen keys load as Workbench with their box");

    /* Own screen plus mode survive; the Workbench box stays independent. */
    config = loaded;
    config.screen_custom = 1;
    config.screen_mode.set = 1;
    config.screen_mode.display_id = 0x50031004UL;
    config.screen_mode.width = 800UL;
    config.screen_mode.height = 600UL;
    config.screen_mode.depth = 8U;
    expect_true(oc_config_write(&config, text, sizeof(text)) == OC_CONFIG_OK &&
        strstr(text, "SCREEN=CUSTOM\n") != NULL &&
        strstr(text, "SCREENMODE=0x50031004,800,600,8\n") != NULL &&
        strstr(text, "WINDOW=12,30,760,450\n") != NULL,
        "own screen, mode and Workbench box serialize side by side");
    expect_true(oc_config_parse(&loaded, text, strlen(text), error, sizeof(error)) ==
            OC_CONFIG_OK && loaded.screen_custom == 1 && loaded.screen_mode.set &&
        loaded.screen_mode.display_id == 0x50031004UL &&
        loaded.screen_mode.width == 800UL && loaded.screen_mode.height == 600UL &&
        loaded.screen_mode.depth == 8U && loaded.win_left == 12L &&
        loaded.win_top == 30L && loaded.win_height == 450UL,
        "own screen and mode round-trip without touching the window box");

    /* Switching back keeps the picked mode for later. */
    config.screen_custom = 0;
    expect_true(oc_config_write(&config, text, sizeof(text)) == OC_CONFIG_OK &&
        strstr(text, "SCREEN=WORKBENCH\n") != NULL &&
        strstr(text, "SCREENMODE=0x50031004,800,600,8\n") != NULL,
        "Workbench choice keeps the remembered mode");

    /* Custom without a mode is stored as is (start falls back with reason). */
    config.screen_custom = 1;
    oc_screen_mode_clear(&config.screen_mode);
    expect_true(oc_config_validate(&config, error, sizeof(error)) == OC_CONFIG_OK &&
        oc_config_write(&config, text, sizeof(text)) == OC_CONFIG_OK &&
        strstr(text, "SCREEN=CUSTOM\n") != NULL && strstr(text, "SCREENMODE=") == NULL,
        "own screen without a mode is a storable state");

    /* Implausible model values are refused by validation and writing. */
    config.screen_mode.set = 1;
    config.screen_mode.display_id = 0x00029004UL;
    config.screen_mode.width = 800UL;
    config.screen_mode.height = 600UL;
    config.screen_mode.depth = 1U;
    error[0] = '\0';
    expect_true(oc_config_validate(&config, error, sizeof(error)) != OC_CONFIG_OK &&
        strstr(error, "Screen mode") != NULL &&
        oc_config_write(&config, text, sizeof(text)) != OC_CONFIG_OK,
        "a one-bitplane mode fails validation with a reason");
    config.screen_custom = 2;
    config.screen_mode.depth = 4U;
    expect_true(oc_config_validate(&config, error, sizeof(error)) != OC_CONFIG_OK,
        "screen kind must be 0 or 1");

    /* Malformed screen lines never cost the gateways. */
    strcpy(with_screen, old_file);
    strcat(with_screen, "SCREEN=CUSTOM\nSCREENMODE=0x5003,800,600,8\n");
    expect_true(oc_config_parse(&loaded, with_screen, strlen(with_screen), error,
            sizeof(error)) == OC_CONFIG_OK &&
        strcmp(loaded.profiles[0].host, "192.0.2.92") == 0 &&
        loaded.screen_ignored == 1 && loaded.screen_custom == 1 &&
        !loaded.screen_mode.set,
        "a malformed SCREENMODE keeps the choice but drops the mode");
    strcpy(with_screen, old_file);
    strcat(with_screen, "SCREEN=FULLSCREEN\nSCREENMODE=0x50031004,800,600,8\n");
    expect_true(oc_config_parse(&loaded, with_screen, strlen(with_screen), error,
            sizeof(error)) == OC_CONFIG_OK &&
        loaded.screen_ignored == 1 && loaded.screen_custom == 0 &&
        loaded.screen_mode.set && loaded.screen_mode.width == 800UL &&
        strcmp(loaded.session_key, "agent:main:main") == 0,
        "an unknown SCREEN value means the Workbench");
    strcpy(with_screen, old_file);
    strcat(with_screen, "SCREEN=CUSTOM\nSCREENMODE=0xFFFFFFFF,800,600,8\n");
    expect_true(oc_config_parse(&loaded, with_screen, strlen(with_screen), error,
            sizeof(error)) == OC_CONFIG_OK && loaded.screen_ignored == 1 &&
        !loaded.screen_mode.set, "INVALID_ID is never stored as a mode");
    /* screen_ignored is a load diagnostic only. */
    expect_true(oc_config_write(&loaded, text, sizeof(text)) == OC_CONFIG_OK &&
        strstr(text, "IGNORED") == NULL, "diagnostic flag is not written");
}

int main(void)
{
    test_defaults_and_validation();
    test_screen_settings();
    test_round_trip();
    test_parse_tolerance();
    test_profiles_and_ids();
    test_prefs_lines();
    test_write_bounds();
    test_device_name();
    test_device_name_follow();
    if (failures != 0U) {
        printf("test_config: %u failure(s)\n", failures);
        return 1;
    }
    printf("test_config: OK\n");
    return 0;
}
