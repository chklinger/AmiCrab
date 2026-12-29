#include <string.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_text.h"

static int key_matches(const char *line, size_t line_length, const char *key);
static int key_exact(const char *line, size_t line_length, const char *key);
static int parse_term(oc_app_config *config, const char *key, const char *value);

static void copy_bounded(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static void set_error(char *error, size_t capacity, const char *text)
{
    if (error != NULL && capacity != 0U) copy_bounded(error, capacity, text);
}

void oc_config_defaults(oc_app_config *config)
{
    if (config == NULL) return;
    memset(config, 0, sizeof(*config));
    config->profile_count = 1U;
    config->active = 0U;
    copy_bounded(config->profiles[0].name, sizeof(config->profiles[0].name), oc_text(MSG_CFG_DEFAULT_PROFILE));
    config->profiles[0].port = 18789U;
    copy_bounded(config->session_key, sizeof(config->session_key), "agent:main:main");
    config->history_limit = 200U;
    config->live_updates = 1;
    config->remember_window = 1;
    config->user_rgb = OC_CONFIG_DEFAULT_USER_RGB;
    config->user_italic = 1;
    config->assistant_rgb = OC_CONFIG_DEFAULT_ASSISTANT_RGB;
    config->assistant_system_color = 1;
    config->screen_custom = 0;
    oc_screen_mode_clear(&config->screen_mode);
    oc_shot_options_defaults(&config->shot);
    config->term_lines = OC_CONFIG_TERM_LINES_DEFAULT;
    config->term_colours = 0U;
}

/* Hostname or dotted address; ':' is excluded so "host:port" stays unique. */
int oc_config_valid_host(const char *host)
{
    size_t i;
    size_t length;
    if (host == NULL) return 0;
    length = strlen(host);
    if (length == 0U || length > OC_CONFIG_HOST_MAX) return 0;
    for (i = 0U; i < length; i++) {
        char c;
        c = host[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_'))
            return 0;
    }
    if (host[0] == '.' || host[length - 1U] == '.') return 0;
    return 1;
}

int oc_config_valid_port(unsigned long port)
{
    return port >= 1UL && port <= 65535UL;
}

int oc_config_valid_name(const char *name)
{
    size_t i;
    size_t length;
    if (name == NULL) return 0;
    length = strlen(name);
    if (length == 0U || length >= OC_CONFIG_NAME_CAPACITY) return 0;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)name[i];
        if (c < 0x20U || c == 0x7FU || c == '=') return 0;
    }
    if (name[0] == ' ' || name[length - 1U] == ' ') return 0;
    return 1;
}

int oc_config_valid_session(const char *session)
{
    size_t i;
    size_t length;
    if (session == NULL) return 0;
    length = strlen(session);
    if (length == 0U || length >= OC_CONFIG_SESSION_CAPACITY) return 0;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)session[i];
        if (c <= 0x20U || c >= 0x7FU) return 0;
    }
    return 1;
}

oc_config_result oc_config_validate(
    const oc_app_config *config,
    char *error,
    size_t error_capacity)
{
    unsigned int i;
    unsigned int files;
    if (config == NULL) return OC_CONFIG_INVALID_ARGUMENT;
    if (config->profile_count == 0U || config->profile_count > OC_CONFIG_PROFILES_MAX) {
        set_error(error, error_capacity, oc_text(MSG_CFG_NO_LIST));
        return OC_CONFIG_INVALID_VALUE;
    }
    if (config->active >= config->profile_count) {
        set_error(error, error_capacity, oc_text(MSG_CFG_NO_DEFAULT));
        return OC_CONFIG_INVALID_VALUE;
    }
    if (!oc_device_name_valid(config->device_name)) {
        set_error(error, error_capacity,
            oc_text(MSG_CFG_BAD_DEVICE_NAME));
        return OC_CONFIG_INVALID_VALUE;
    }
    files = 0U;
    for (i = 0U; i < config->profile_count; i++) {
        const oc_config_profile *profile;
        unsigned char fingerprint[OC_TLS_SHA256_BYTES];
        profile = &config->profiles[i];
        if (!oc_config_valid_name(profile->name)) {
            set_error(error, error_capacity, oc_text(MSG_CFG_BAD_NAME));
            return OC_CONFIG_INVALID_VALUE;
        }
        /* Two profiles on one credential file would take each other's
         * pairing (#5). */
        if (profile->file_slot >= OC_CONFIG_PROFILES_MAX ||
            (files & (1U << profile->file_slot)) != 0U) {
            set_error(error, error_capacity, oc_text(MSG_CFG_NO_LIST));
            return OC_CONFIG_INVALID_VALUE;
        }
        files |= 1U << profile->file_slot;
        if (!oc_config_valid_port((unsigned long)profile->port)) {
            set_error(error, error_capacity, oc_text(MSG_CFG_BAD_PORT_RANGE));
            return OC_CONFIG_INVALID_VALUE;
        }
        if ((profile->tls_fingerprint[0] != '\0' &&
                !oc_tls_fingerprint_parse(profile->tls_fingerprint,
                    fingerprint)) ||
            (profile->tls && profile->tls_fingerprint[0] == '\0')) {
            set_error(error, error_capacity,
                profile->tls ? oc_text(MSG_CFG_PIN_MISSING)
                    : oc_text(MSG_CFG_PIN_INVALID));
            return OC_CONFIG_INVALID_VALUE;
        }
        /* Only the active profile may still be unconfigured (empty host). */
        if (profile->host[0] == '\0') {
            if (i == config->active && config->profile_count == 1U) continue;
            set_error(error, error_capacity, oc_text(MSG_CFG_NO_HOST));
            return OC_CONFIG_INVALID_VALUE;
        }
        if (!oc_config_valid_host(profile->host)) {
            set_error(error, error_capacity, oc_text(MSG_CFG_BAD_HOST));
            return OC_CONFIG_INVALID_VALUE;
        }
    }
    if (!oc_config_valid_session(config->session_key)) {
        set_error(error, error_capacity, oc_text(MSG_CFG_BAD_SESSION));
        return OC_CONFIG_INVALID_VALUE;
    }
    if (config->history_limit > OC_CONFIG_HISTORY_MAX) {
        set_error(error, error_capacity, oc_text(MSG_CFG_BAD_HISTORY));
        return OC_CONFIG_INVALID_VALUE;
    }
    if (config->user_rgb > 0xFFFFFFUL || config->assistant_rgb > 0xFFFFFFUL) {
        set_error(error, error_capacity, oc_text(MSG_CFG_BAD_COLOR));
        return OC_CONFIG_INVALID_VALUE;
    }
    /* Own screen without a picked mode is a valid stored state: the window
     * falls back to the Workbench at start and says why. */
    if ((config->screen_custom != 0 && config->screen_custom != 1) ||
        (config->screen_mode.set && !oc_screen_mode_plausible(&config->screen_mode))) {
        set_error(error, error_capacity, oc_text(MSG_CFG_BAD_SCREEN));
        return OC_CONFIG_INVALID_VALUE;
    }
    return OC_CONFIG_OK;
}

static int parse_hex_rgb(const char *text, unsigned long *value)
{
    unsigned long result;
    size_t i;
    if (text == NULL || strlen(text) != 6U) return 0;
    result = 0UL;
    for (i = 0U; i < 6U; i++) {
        unsigned int digit;
        if (text[i] >= '0' && text[i] <= '9') digit = (unsigned int)(text[i] - '0');
        else if (text[i] >= 'A' && text[i] <= 'F') digit = (unsigned int)(text[i] - 'A') + 10U;
        else if (text[i] >= 'a' && text[i] <= 'f') digit = (unsigned int)(text[i] - 'a') + 10U;
        else return 0;
        result = result * 16UL + (unsigned long)digit;
    }
    *value = result;
    return 1;
}

static int parse_bool(const char *text, int *value)
{
    if (strcmp(text, "0") == 0) { *value = 0; return 1; }
    if (strcmp(text, "1") == 0) { *value = 1; return 1; }
    return 0;
}

static int parse_ulong(const char *text, unsigned long *value)
{
    unsigned long result;
    size_t i;
    if (text == NULL || text[0] == '\0') return 0;
    result = 0UL;
    for (i = 0U; text[i] != '\0'; i++) {
        if (text[i] < '0' || text[i] > '9') return 0;
        if (result > 429496728UL) return 0;
        result = result * 10UL + (unsigned long)(text[i] - '0');
    }
    *value = result;
    return 1;
}

static int parse_long(const char *text, long *value)
{
    unsigned long magnitude;
    int negative;
    negative = 0;
    if (text != NULL && text[0] == '-') {
        negative = 1;
        text++;
    }
    if (!parse_ulong(text, &magnitude) || magnitude > 100000UL) return 0;
    *value = negative ? -(long)magnitude : (long)magnitude;
    return 1;
}

/* "left,top,width,height" */
static int parse_window(oc_app_config *config, const char *value)
{
    char piece[4][16];
    unsigned int field;
    size_t used;
    size_t i;
    long left;
    long top;
    unsigned long width;
    unsigned long height;
    field = 0U;
    used = 0U;
    for (i = 0U; ; i++) {
        char c;
        c = value[i];
        if (c == ',' || c == '\0') {
            if (field >= 4U) return 0;
            piece[field][used] = '\0';
            field++;
            used = 0U;
            if (c == '\0') break;
            continue;
        }
        if (used + 1U >= sizeof(piece[0]) || field >= 4U) return 0;
        piece[field][used++] = c;
    }
    if (field != 4U) return 0;
    if (!parse_long(piece[0], &left) || !parse_long(piece[1], &top) ||
        !parse_ulong(piece[2], &width) || !parse_ulong(piece[3], &height)) return 0;
    if (width > 16384UL || height > 16384UL) return 0;
    config->win_left = left;
    config->win_top = top;
    config->win_width = width;
    config->win_height = height;
    return 1;
}

/* GATEWAY<n>.<FIELD>; returns the 0-based slot or -1. */
/* #117: AmiCrab 1.0.20 refused the whole file for a bad option line that
 * is lenient since (HISTORY, LIVE, REMEMBERWIN, the role colours and
 * styles, WINDOW) and then used ToolTypes and defaults. */
static oc_app_config v20_scratch;

int oc_config_v20_accepts(const char *text, size_t length)
{
    char line[OC_CONFIG_LINE_CAPACITY];
    static const char *const bools[6] = {
        "USERSYSTEMCOLOR", "USERBOLD", "USERITALIC",
        "ASSISTANTSYSTEMCOLOR", "ASSISTANTBOLD", "ASSISTANTITALIC"
    };
    size_t offset;
    size_t used;
    unsigned int i;
    int ok;
    if (text == NULL || oc_config_parse(&v20_scratch, text, length, NULL, 0U) != OC_CONFIG_OK)
        return 0;
    ok = 1;
    offset = 0U;
    while (ok && offset < length) {
        char *separator;
        const char *key;
        const char *value;
        unsigned long number;
        int flag;
        used = 0U;
        while (offset < length && text[offset] != '\n') {
            if (used + 1U < sizeof(line)) line[used++] = text[offset];
            offset++;
        }
        if (offset < length) offset++;
        while (used != 0U && (line[used - 1U] == '\r' || line[used - 1U] == ' ')) used--;
        line[used] = '\0';
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#') continue;
        separator = strchr(line, '=');
        if (separator == NULL) continue;
        *separator = '\0';
        key = line;
        value = separator + 1;
        if (strcmp(key, "HISTORY") == 0)
            ok = parse_ulong(value, &number) && number <= OC_CONFIG_HISTORY_MAX;
        else if (strcmp(key, "LIVE") == 0 || strcmp(key, "REMEMBERWIN") == 0)
            ok = strcmp(value, "0") == 0 || strcmp(value, "1") == 0;
        else if (strcmp(key, "USERCOLOR") == 0 || strcmp(key, "ASSISTANTCOLOR") == 0)
            ok = parse_hex_rgb(value, &number);
        else if (strcmp(key, "WINDOW") == 0)
            ok = parse_window(&v20_scratch, value);
        else
            for (i = 0U; i < 6U; i++)
                if (strcmp(key, bools[i]) == 0) ok = parse_bool(value, &flag);
    }
    memset(&v20_scratch, 0, sizeof(v20_scratch));
    return ok;
}

static int profile_key(const char *key, const char **field)
{
    unsigned long number;
    size_t i;
    char digits[4];
    size_t used;
    if (strncmp(key, "GATEWAY", 7U) != 0) return -1;
    used = 0U;
    for (i = 7U; key[i] >= '0' && key[i] <= '9'; i++) {
        if (used + 1U >= sizeof(digits)) return -1;
        digits[used++] = key[i];
    }
    digits[used] = '\0';
    if (used == 0U || key[i] != '.') return -1;
    if (!parse_ulong(digits, &number) || number == 0UL || number > OC_CONFIG_PROFILES_MAX)
        return -1;
    *field = key + i + 1U;
    return (int)(number - 1UL);
}

static oc_config_result parse_invalid(
    oc_app_config *config,
    char *error,
    size_t error_capacity,
    const char *reason)
{
    oc_config_defaults(config);
    set_error(error, error_capacity, reason);
    return OC_CONFIG_INVALID_VALUE;
}

/* "<KEY> is invalid" for a key of the settings file. */
static oc_config_result parse_invalid_key(
    oc_app_config *config,
    char *error,
    size_t error_capacity,
    const char *key)
{
    oc_config_defaults(config);
    if (error != NULL && error_capacity != 0U)
        (void)oc_text_format(error, error_capacity, MSG_CFG_KEY_INVALID, key, NULL);
    return OC_CONFIG_INVALID_VALUE;
}

/* One hotkey line (0.9.37): an empty value switches that key off, a
 * plausible one is taken, anything else keeps the default. */
static void parse_hotkey(char *slot, size_t capacity, const char *value)
{
    char hotkey[OC_SHOT_HOTKEY_CAPACITY];
    if (value[0] == '\0') slot[0] = '\0';
    else if (oc_shot_hotkey_copy(hotkey, sizeof(hotkey), value))
        copy_bounded(slot, capacity, hotkey);
}

/*
 * The screenshot lines. 1 when key is one of them (also when its value was
 * not understood and the default stays), 0 for any other key.
 */
static int parse_shot(oc_shot_options *shot, const char *key, const char *value)
{
    unsigned long number;
    int flag;
    if (strcmp(key, "SHOT") == 0) {
        (void)oc_shot_mode_parse(value, &shot->mode);
    } else if (strcmp(key, "SHOTDELAY") == 0) {
        if (parse_ulong(value, &number) && number <= OC_SHOT_DELAY_MAX)
            shot->delay = (unsigned int)number;
    } else if (strcmp(key, "SHOTHIDE") == 0) {
        if (parse_bool(value, &flag)) shot->hide = flag;
    } else if (strcmp(key, "HOTKEYON") == 0) {
        if (parse_bool(value, &flag)) shot->hotkey_enabled = flag;
    } else if (strcmp(key, "HOTKEY") == 0) {
        parse_hotkey(shot->hotkey, sizeof(shot->hotkey), value);
    } else if (strcmp(key, "HOTKEYSCREEN") == 0) {
        parse_hotkey(shot->hotkey_screen, sizeof(shot->hotkey_screen), value);
    } else if (strcmp(key, "HOTKEYWINDOW") == 0) {
        parse_hotkey(shot->hotkey_window, sizeof(shot->hotkey_window), value);
    } else {
        return 0;
    }
    return 1;
}

oc_config_result oc_config_parse(
    oc_app_config *config,
    const char *text,
    size_t length,
    char *error,
    size_t error_capacity)
{
    char line[OC_CONFIG_LINE_CAPACITY];
    size_t offset;
    unsigned int highest;
    unsigned long active;
    int saw_active;
    unsigned int i;
    unsigned int files_seen;
    unsigned int files_used;
    int files_collide;
    if (config == NULL || text == NULL) return OC_CONFIG_INVALID_ARGUMENT;
    oc_config_defaults(config);
    /* Saved files carry explicit values; an absent slot stays empty. */
    memset(config->profiles, 0, sizeof(config->profiles));
    config->profiles[0].port = 18789U;
    copy_bounded(config->profiles[0].name, sizeof(config->profiles[0].name), oc_text(MSG_CFG_DEFAULT_PROFILE));
    highest = 0U;
    active = 1UL;
    saw_active = 0;
    files_seen = 0U;
    offset = 0U;
    while (offset < length) {
        size_t used;
        char *separator;
        const char *key;
        const char *value;
        int overlong;
        used = 0U;
        overlong = 0;
        while (offset < length && text[offset] != '\n') {
            if (used + 1U < sizeof(line)) line[used++] = text[offset];
            else overlong = 1;
            offset++;
        }
        if (offset < length) offset++;
        if (overlong)
            return parse_invalid(config, error, error_capacity,
                oc_text(MSG_CFG_LINE_TOO_LONG));
        while (used != 0U && (line[used - 1U] == '\r' || line[used - 1U] == ' ')) used--;
        line[used] = '\0';
        if (line[0] == '\0' || line[0] == ';' || line[0] == '#') continue;
        separator = strchr(line, '=');
        if (separator == NULL) continue;
        *separator = '\0';
        key = line;
        value = separator + 1;
        if (strcmp(key, "FORMAT") == 0) {
            unsigned long format;
            if (!parse_ulong(value, &format) || format != OC_CONFIG_FORMAT)
                return parse_invalid(config, error, error_capacity,
                    oc_text(MSG_CFG_UNKNOWN_FORMAT));
        } else if (strcmp(key, "ACTIVE") == 0) {
            if (!parse_ulong(value, &active) || active == 0UL ||
                    active > OC_CONFIG_PROFILES_MAX)
                return parse_invalid_key(config, error, error_capacity, "ACTIVE");
            saw_active = 1;
        } else if (strcmp(key, "SESSION") == 0) {
            if (!oc_config_valid_session(value))
                return parse_invalid_key(config, error, error_capacity, "SESSION");
            copy_bounded(config->session_key, sizeof(config->session_key), value);
        } else if (strcmp(key, "HISTORY") == 0) {
            unsigned long limit;
            /* Lenient (1.0.20, B-W6) like SCREEN, SHOT* and TERM*: one bad
             * option keeps its default and never costs the Gateways. */
            if (parse_ulong(value, &limit) && limit <= OC_CONFIG_HISTORY_MAX)
                config->history_limit = (unsigned int)limit;
        } else if (strcmp(key, "LIVE") == 0) {
            (void)parse_bool(value, &config->live_updates);
        } else if (strcmp(key, "REMEMBERWIN") == 0) {
            (void)parse_bool(value, &config->remember_window);
        } else if (strcmp(key, "USERCOLOR") == 0) {
            (void)parse_hex_rgb(value, &config->user_rgb);
        } else if (strcmp(key, "USERSYSTEMCOLOR") == 0) {
            (void)parse_bool(value, &config->user_system_color);
        } else if (strcmp(key, "USERBOLD") == 0) {
            (void)parse_bool(value, &config->user_bold);
        } else if (strcmp(key, "USERITALIC") == 0) {
            (void)parse_bool(value, &config->user_italic);
        } else if (strcmp(key, "ASSISTANTCOLOR") == 0) {
            (void)parse_hex_rgb(value, &config->assistant_rgb);
        } else if (strcmp(key, "ASSISTANTSYSTEMCOLOR") == 0) {
            (void)parse_bool(value, &config->assistant_system_color);
        } else if (strcmp(key, "ASSISTANTBOLD") == 0) {
            (void)parse_bool(value, &config->assistant_bold);
        } else if (strcmp(key, "ASSISTANTITALIC") == 0) {
            (void)parse_bool(value, &config->assistant_italic);
        } else if (strcmp(key, "SCREEN") == 0) {
            /* Lenient: a bad screen line must not cost the gateways. */
            if (!oc_screen_kind_parse(value, &config->screen_custom)) {
                config->screen_custom = 0;
                config->screen_ignored = 1;
            }
        } else if (strcmp(key, "SCREENMODE") == 0) {
            /* A dropped mode keeps SCREEN=CUSTOM: the start falls back to
             * the Workbench with a reason and the choice stays editable. */
            if (!oc_screen_mode_parse(value, &config->screen_mode))
                config->screen_ignored = 1;
        } else if (strcmp(key, "WINDOW") == 0) {
            /* Lenient: a bad box keeps the default placement. */
            (void)parse_window(config, value);
        } else if (parse_shot(&config->shot, key, value)) {
            /* Lenient: a bad screenshot line keeps its default. */
        } else if (parse_term(config, key, value)) {
            /* Lenient too: a bad terminal line keeps its default. */
        } else {
            const char *field;
            int slot;
            slot = profile_key(key, &field);
            if (slot < 0) continue;
            if ((unsigned int)slot + 1U > highest) highest = (unsigned int)slot + 1U;
            if (strcmp(field, "NAME") == 0) {
                if (!oc_config_valid_name(value))
                    return parse_invalid(config, error, error_capacity,
                        oc_text(MSG_CFG_BAD_NAME));
                copy_bounded(config->profiles[slot].name,
                    sizeof(config->profiles[slot].name), value);
            } else if (strcmp(field, "HOST") == 0) {
                if (value[0] != '\0' && !oc_config_valid_host(value))
                    return parse_invalid(config, error, error_capacity,
                        oc_text(MSG_CFG_BAD_HOST));
                copy_bounded(config->profiles[slot].host,
                    sizeof(config->profiles[slot].host), value);
            } else if (strcmp(field, "PORT") == 0) {
                unsigned long port;
                if (!parse_ulong(value, &port) || !oc_config_valid_port(port))
                    return parse_invalid(config, error, error_capacity,
                        oc_text(MSG_CFG_BAD_PORT));
                config->profiles[slot].port = (unsigned int)port;
            } else if (strcmp(field, "TLS") == 0) {
                if (!parse_bool(value, &config->profiles[slot].tls))
                    return parse_invalid(config, error, error_capacity,
                        oc_text(MSG_CFG_BAD_TLS));
            } else if (strcmp(field, "TLSFINGERPRINT") == 0) {
                unsigned char digest[OC_TLS_SHA256_BYTES];
                if (value[0] != '\0' && !oc_tls_fingerprint_parse(value, digest))
                    return parse_invalid(config, error, error_capacity,
                        oc_text(MSG_CFG_PIN_INVALID));
                copy_bounded(config->profiles[slot].tls_fingerprint,
                    sizeof(config->profiles[slot].tls_fingerprint), value);
            } else if (strcmp(field, "FILES") == 0) {
                unsigned long files;
                /* Lenient: a bad line means the position's files, the
                 * names earlier versions used. */
                if (parse_ulong(value, &files) && files != 0UL &&
                    files <= OC_CONFIG_PROFILES_MAX) {
                    config->profiles[slot].file_slot = (unsigned int)(files - 1UL);
                    files_seen |= 1U << (unsigned int)slot;
                }
            }
        }
    }
    if (highest == 0U) highest = 1U;
    config->profile_count = highest;
    /* Without FILES a profile uses its position's files. A list whose
     * slots collide (edited by hand) falls back to the positions as a
     * whole: never two profiles on one file. */
    files_used = 0U;
    files_collide = 0;
    for (i = 0U; i < config->profile_count; i++) {
        if ((files_seen & (1U << i)) == 0U) config->profiles[i].file_slot = i;
        if ((files_used & (1U << config->profiles[i].file_slot)) != 0U) files_collide = 1;
        files_used |= 1U << config->profiles[i].file_slot;
    }
    if (files_collide)
        for (i = 0U; i < config->profile_count; i++) config->profiles[i].file_slot = i;
    for (i = 0U; i < config->profile_count; i++) {
        if (config->profiles[i].name[0] == '\0') {
            char name[16];
            name[0] = 'G';
            name[1] = 'a';
            name[2] = 't';
            name[3] = 'e';
            name[4] = 'w';
            name[5] = 'a';
            name[6] = 'y';
            name[7] = ' ';
            name[8] = (char)('1' + (int)i);
            name[9] = '\0';
            copy_bounded(config->profiles[i].name, sizeof(config->profiles[i].name), name);
        }
        if (config->profiles[i].port == 0U) config->profiles[i].port = 18789U;
    }
    config->active = saw_active && active <= (unsigned long)config->profile_count
        ? (unsigned int)(active - 1UL) : 0U;
    if (oc_config_validate(config, error, error_capacity) != OC_CONFIG_OK) {
        oc_config_defaults(config);
        return OC_CONFIG_INVALID_VALUE;
    }
    return OC_CONFIG_OK;
}

static int append_text(char *output, size_t capacity, size_t *used, const char *text)
{
    size_t length;
    length = strlen(text);
    if (*used + length + 1U > capacity) return 0;
    memcpy(output + *used, text, length);
    *used += length;
    output[*used] = '\0';
    return 1;
}

static int append_ulong(char *output, size_t capacity, size_t *used, unsigned long value)
{
    char digits[12];
    unsigned int count;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && count < sizeof(digits));
    if (*used + count + 1U > capacity) return 0;
    while (count != 0U) output[(*used)++] = digits[--count];
    output[*used] = '\0';
    return 1;
}

static int append_long(char *output, size_t capacity, size_t *used, long value)
{
    if (value < 0L) {
        if (!append_text(output, capacity, used, "-")) return 0;
        return append_ulong(output, capacity, used, (unsigned long)(-value));
    }
    return append_ulong(output, capacity, used, (unsigned long)value);
}

static int append_rgb(char *output, size_t capacity, size_t *used, unsigned long value)
{
    static const char hex[] = "0123456789ABCDEF";
    char text[7];
    int i;
    for (i = 5; i >= 0; i--) { text[i] = hex[value & 15UL]; value >>= 4; }
    text[6] = '\0';
    return append_text(output, capacity, used, text);
}

/* "KEY=description\n" for a plausible or empty description; nothing for
 * any other (0 only when the buffer is too small). */
static int append_hotkey(char *output, size_t capacity, size_t *used, const char *key,
    const char *hotkey)
{
    if (hotkey[0] != '\0' && !oc_shot_hotkey_plausible(hotkey)) return 1;
    return append_text(output, capacity, used, key) &&
        append_text(output, capacity, used, hotkey) &&
        append_text(output, capacity, used, "\n");
}

/*
 * keys[k]= set to values[k] in an existing settings text: the first line
 * of each key is replaced, later lines the parser reads as the same key
 * (exact spelling) are dropped: the parser takes the last one, so a
 * duplicate left behind would win over the new value (1.0.20, B-W6).
 * Missing ones are appended, every other line stays byte for byte. One pass, no second buffer (the Amiga's stack
 * is small).
 */
static oc_config_result set_lines(
    const char *text,
    size_t length,
    const char *const *keys,
    const char *const *values,
    unsigned int count,
    char *output,
    size_t capacity)
{
    int replaced[4];
    size_t offset;
    size_t used;
    unsigned int k;
    if (count > 4U) return OC_CONFIG_INVALID_ARGUMENT;
    for (k = 0U; k < count; k++) replaced[k] = 0;
    if (text == NULL) length = 0U;
    used = 0U;
    output[0] = '\0';
    offset = 0U;
    while (offset < length) {
        size_t line_start;
        size_t line_length;
        int done;
        line_start = offset;
        while (offset < length && text[offset] != '\n') offset++;
        line_length = offset - line_start;
        if (offset < length) offset++;
        done = 0;
        for (k = 0U; k < count && !done; k++) {
            if (replaced[k]) {
                done = key_exact(text + line_start, line_length, keys[k]);
                continue;
            }
            if (!key_matches(text + line_start, line_length, keys[k])) continue;
            done = 1;
            if (!append_text(output, capacity, &used, keys[k]) ||
                !append_text(output, capacity, &used, "=") ||
                !append_text(output, capacity, &used, values[k]) ||
                !append_text(output, capacity, &used, "\n"))
                return OC_CONFIG_BUFFER_TOO_SMALL;
            replaced[k] = 1;
        }
        if (done) continue;
        if (used + line_length + 2U > capacity) return OC_CONFIG_BUFFER_TOO_SMALL;
        memcpy(output + used, text + line_start, line_length);
        used += line_length;
        output[used++] = '\n';
        output[used] = '\0';
    }
    for (k = 0U; k < count; k++) {
        if (replaced[k]) continue;
        if (!append_text(output, capacity, &used, keys[k]) ||
            !append_text(output, capacity, &used, "=") ||
            !append_text(output, capacity, &used, values[k]) ||
            !append_text(output, capacity, &used, "\n"))
            return OC_CONFIG_BUFFER_TOO_SMALL;
    }
    return OC_CONFIG_OK;
}

/* The defaults of the Screenshot button as lines of an existing settings
 * text (Apply, 0.9.37): SHOT=, SHOTDELAY= and SHOTHIDE= are replaced or
 * appended, every other line stays byte for byte. */
oc_config_result oc_config_set_shot_defaults(
    const char *text,
    size_t length,
    const oc_shot_options *shot,
    char *output,
    size_t capacity)
{
    static const char *const keys[3] = { "SHOT", "SHOTDELAY", "SHOTHIDE" };
    char delay[12];
    const char *values[3];
    if (shot == NULL || output == NULL || capacity == 0U) return OC_CONFIG_INVALID_ARGUMENT;
    if (shot->delay > OC_SHOT_DELAY_MAX) return OC_CONFIG_INVALID_VALUE;
    values[0] = oc_shot_mode_name(shot->mode);
    values[1] = oc_text_number(delay, (unsigned long)shot->delay);
    values[2] = shot->hide ? "1" : "0";
    return set_lines(text, length, keys, values, 3U, output, capacity);
}

/* --- Terminal (1.0.19) --------------------------------------------------- */

static const unsigned int term_line_choices[OC_CONFIG_TERM_LINE_CHOICES] = { 256U, 1000U, 5000U, 10000U };
static const char *const term_colour_names[OC_CONFIG_TERM_COLOURS] = { "WORKBENCH", "LIGHT", "DARK" };

unsigned int oc_config_term_lines_choice(unsigned int index)
{
    return index < OC_CONFIG_TERM_LINE_CHOICES ? term_line_choices[index] : OC_CONFIG_TERM_LINES_DEFAULT;
}

int oc_config_term_lines_index(unsigned int lines)
{
    unsigned int i;
    for (i = 0U; i < OC_CONFIG_TERM_LINE_CHOICES; i++)
        if (term_line_choices[i] == lines) return (int)i;
    return -1;
}

const char *oc_config_term_colour_name(unsigned int colours)
{
    return colours < OC_CONFIG_TERM_COLOURS ? term_colour_names[colours] : term_colour_names[0];
}

static int same_word(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 'a' + 'A') : *a;
        char y = *b >= 'a' && *b <= 'z' ? (char)(*b - 'a' + 'A') : *b;
        if (x != y) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int parse_term(oc_app_config *config, const char *key, const char *value)
{
    unsigned long number;
    unsigned int i;
    if (strcmp(key, "TERMLINES") == 0) {
        if (parse_ulong(value, &number) && number <= 65535UL &&
            oc_config_term_lines_index((unsigned int)number) >= 0)
            config->term_lines = (unsigned int)number;
        return 1;
    }
    if (strcmp(key, "TERMCOLOURS") == 0) {
        for (i = 0U; i < OC_CONFIG_TERM_COLOURS; i++)
            if (same_word(value, term_colour_names[i])) config->term_colours = i;
        return 1;
    }
    return 0;
}

/* --- The window box on quit (1.0.20) ------------------------------------- */

oc_config_result oc_config_set_window_box(
    const char *text,
    size_t length,
    const oc_app_config *config,
    char *output,
    size_t capacity)
{
    static const char *const keys[1] = { "WINDOW" };
    char box[64];
    const char *values[1];
    size_t used;
    if (config == NULL || output == NULL || capacity == 0U) return OC_CONFIG_INVALID_ARGUMENT;
    if (config->win_width == 0UL || config->win_height == 0UL) return OC_CONFIG_INVALID_VALUE;
    used = 0U;
    box[0] = '\0';
    if (!append_long(box, sizeof(box), &used, config->win_left) ||
        !append_text(box, sizeof(box), &used, ",") ||
        !append_long(box, sizeof(box), &used, config->win_top) ||
        !append_text(box, sizeof(box), &used, ",") ||
        !append_ulong(box, sizeof(box), &used, config->win_width) ||
        !append_text(box, sizeof(box), &used, ",") ||
        !append_ulong(box, sizeof(box), &used, config->win_height))
        return OC_CONFIG_INVALID_VALUE;
    values[0] = box;
    return set_lines(text, length, keys, values, 1U, output, capacity);
}

oc_config_result oc_config_write(
    const oc_app_config *config,
    char *output,
    size_t capacity)
{
    size_t used;
    unsigned int i;
    char error[OC_CONFIG_ERROR_CAPACITY];
    if (config == NULL || output == NULL || capacity == 0U)
        return OC_CONFIG_INVALID_ARGUMENT;
    if (oc_config_validate(config, error, sizeof(error)) != OC_CONFIG_OK)
        return OC_CONFIG_INVALID_VALUE;
    used = 0U;
    output[0] = '\0';
    if (!append_text(output, capacity, &used, "; OpenClaw Companion settings\n") ||
        !append_text(output, capacity, &used, "FORMAT=1\n") ||
        !append_text(output, capacity, &used, "ACTIVE=") ||
        !append_ulong(output, capacity, &used, (unsigned long)config->active + 1UL) ||
        !append_text(output, capacity, &used, "\n"))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    for (i = 0U; i < config->profile_count; i++) {
        char prefix[16];
        size_t prefix_used;
        prefix_used = 0U;
        prefix[0] = '\0';
        if (!append_text(prefix, sizeof(prefix), &prefix_used, "GATEWAY") ||
            !append_ulong(prefix, sizeof(prefix), &prefix_used, (unsigned long)i + 1UL))
            return OC_CONFIG_BUFFER_TOO_SMALL;
        if (!append_text(output, capacity, &used, prefix) ||
            !append_text(output, capacity, &used, ".NAME=") ||
            !append_text(output, capacity, &used, config->profiles[i].name) ||
            !append_text(output, capacity, &used, "\n") ||
            !append_text(output, capacity, &used, prefix) ||
            !append_text(output, capacity, &used, ".HOST=") ||
            !append_text(output, capacity, &used, config->profiles[i].host) ||
            !append_text(output, capacity, &used, "\n") ||
            !append_text(output, capacity, &used, prefix) ||
            !append_text(output, capacity, &used, ".PORT=") ||
            !append_ulong(output, capacity, &used, (unsigned long)config->profiles[i].port) ||
            !append_text(output, capacity, &used, "\n") ||
            !append_text(output, capacity, &used, prefix) ||
            !append_text(output, capacity, &used, ".TLS=") ||
            !append_text(output, capacity, &used, config->profiles[i].tls ? "1" : "0") ||
            !append_text(output, capacity, &used, "\n") ||
            !append_text(output, capacity, &used, prefix) ||
            !append_text(output, capacity, &used, ".TLSFINGERPRINT=") ||
            !append_text(output, capacity, &used, config->profiles[i].tls_fingerprint) ||
            !append_text(output, capacity, &used, "\n"))
            return OC_CONFIG_BUFFER_TOO_SMALL;
        /* Only a profile whose files are not its position's (one moved
         * up, or new in a gap) says so (#5); other lists stay as before. */
        if (config->profiles[i].file_slot != i &&
            (!append_text(output, capacity, &used, prefix) ||
             !append_text(output, capacity, &used, ".FILES=") ||
             !append_ulong(output, capacity, &used,
                 (unsigned long)config->profiles[i].file_slot + 1UL) ||
             !append_text(output, capacity, &used, "\n")))
            return OC_CONFIG_BUFFER_TOO_SMALL;
    }
    if (!append_text(output, capacity, &used, "SESSION=") ||
        !append_text(output, capacity, &used, config->session_key) ||
        !append_text(output, capacity, &used, "\nHISTORY=") ||
        !append_ulong(output, capacity, &used, (unsigned long)config->history_limit) ||
        !append_text(output, capacity, &used, "\nLIVE=") ||
        !append_text(output, capacity, &used, config->live_updates ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nREMEMBERWIN=") ||
        !append_text(output, capacity, &used, config->remember_window ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nUSERCOLOR=") ||
        !append_rgb(output, capacity, &used, config->user_rgb) ||
        !append_text(output, capacity, &used, "\nUSERSYSTEMCOLOR=") ||
        !append_text(output, capacity, &used, config->user_system_color ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nUSERBOLD=") ||
        !append_text(output, capacity, &used, config->user_bold ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nUSERITALIC=") ||
        !append_text(output, capacity, &used, config->user_italic ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nASSISTANTCOLOR=") ||
        !append_rgb(output, capacity, &used, config->assistant_rgb) ||
        !append_text(output, capacity, &used, "\nASSISTANTSYSTEMCOLOR=") ||
        !append_text(output, capacity, &used, config->assistant_system_color ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nASSISTANTBOLD=") ||
        !append_text(output, capacity, &used, config->assistant_bold ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nASSISTANTITALIC=") ||
        !append_text(output, capacity, &used, config->assistant_italic ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nSCREEN=") ||
        !append_text(output, capacity, &used, oc_screen_kind_text(config->screen_custom)) ||
        !append_text(output, capacity, &used, "\n"))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    if (config->screen_mode.set) {
        char mode[OC_SCREEN_MODE_TEXT_CAPACITY];
        if (!oc_screen_mode_format(&config->screen_mode, mode, sizeof(mode)))
            return OC_CONFIG_INVALID_VALUE;
        if (!append_text(output, capacity, &used, "SCREENMODE=") ||
            !append_text(output, capacity, &used, mode) ||
            !append_text(output, capacity, &used, "\n"))
            return OC_CONFIG_BUFFER_TOO_SMALL;
    }
    if (config->win_width != 0UL) {
        if (!append_text(output, capacity, &used, "WINDOW=") ||
            !append_long(output, capacity, &used, config->win_left) ||
            !append_text(output, capacity, &used, ",") ||
            !append_long(output, capacity, &used, config->win_top) ||
            !append_text(output, capacity, &used, ",") ||
            !append_ulong(output, capacity, &used, config->win_width) ||
            !append_text(output, capacity, &used, ",") ||
            !append_ulong(output, capacity, &used, config->win_height) ||
            !append_text(output, capacity, &used, "\n"))
            return OC_CONFIG_BUFFER_TOO_SMALL;
    }
    if (!append_text(output, capacity, &used, "SHOT=") ||
        !append_text(output, capacity, &used, oc_shot_mode_name(config->shot.mode)) ||
        !append_text(output, capacity, &used, "\nSHOTDELAY=") ||
        !append_ulong(output, capacity, &used, (unsigned long)config->shot.delay) ||
        !append_text(output, capacity, &used, "\nSHOTHIDE=") ||
        !append_text(output, capacity, &used, config->shot.hide ? "1" : "0") ||
        !append_text(output, capacity, &used, "\nHOTKEYON=") ||
        !append_text(output, capacity, &used, config->shot.hotkey_enabled ? "1" : "0") ||
        !append_text(output, capacity, &used, "\n"))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    /* A description that is not plausible is never written: the default
     * applies at the next start. An empty one is written: that key is
     * off (0.9.37). HOTKEY= stays the rectangle's, as up to 0.9.36. */
    if (!append_hotkey(output, capacity, &used, "HOTKEY=", config->shot.hotkey) ||
        !append_hotkey(output, capacity, &used, "HOTKEYSCREEN=", config->shot.hotkey_screen) ||
        !append_hotkey(output, capacity, &used, "HOTKEYWINDOW=", config->shot.hotkey_window))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    if (!append_text(output, capacity, &used, "TERMLINES=") ||
        !append_ulong(output, capacity, &used,
            (unsigned long)(oc_config_term_lines_index(config->term_lines) >= 0 ? config->term_lines
                : OC_CONFIG_TERM_LINES_DEFAULT)) ||
        !append_text(output, capacity, &used, "\nTERMCOLOURS=") ||
        !append_text(output, capacity, &used, oc_config_term_colour_name(config->term_colours)) ||
        !append_text(output, capacity, &used, "\n"))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    return OC_CONFIG_OK;
}

oc_config_result oc_config_gateway_id(
    const oc_app_config *config,
    char *output,
    size_t capacity)
{
    if (config == NULL || output == NULL || capacity == 0U)
        return OC_CONFIG_INVALID_ARGUMENT;
    if (config->active >= config->profile_count) return OC_CONFIG_INVALID_VALUE;
    return oc_config_profile_gateway_id(&config->profiles[config->active], output, capacity);
}

oc_config_result oc_config_profile_gateway_id(
    const oc_config_profile *profile,
    char *output,
    size_t capacity)
{
    size_t used;
    if (profile == NULL || output == NULL || capacity == 0U)
        return OC_CONFIG_INVALID_ARGUMENT;
    if (profile->host[0] == '\0') return OC_CONFIG_INVALID_VALUE;
    used = 0U;
    output[0] = '\0';
    if (!append_text(output, capacity, &used, profile->host) ||
        !append_text(output, capacity, &used, ":") ||
        !append_ulong(output, capacity, &used,
            (unsigned long)profile->port))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    return OC_CONFIG_OK;
}

oc_config_result oc_config_path_suffix(
    unsigned int slot,
    char *output,
    size_t capacity)
{
    size_t used;
    if (output == NULL || capacity == 0U) return OC_CONFIG_INVALID_ARGUMENT;
    if (slot >= OC_CONFIG_PROFILES_MAX) return OC_CONFIG_INVALID_VALUE;
    output[0] = '\0';
    if (slot == 0U) return OC_CONFIG_OK;
    used = 0U;
    if (!append_text(output, capacity, &used, ".") ||
        !append_ulong(output, capacity, &used, (unsigned long)slot + 1UL))
        return OC_CONFIG_BUFFER_TOO_SMALL;
    return OC_CONFIG_OK;
}

int oc_config_add_profile(oc_app_config *config)
{
    oc_config_profile *profile;
    char name[16];
    size_t used;
    unsigned int taken;
    unsigned int file_slot;
    if (config == NULL || config->profile_count >= OC_CONFIG_PROFILES_MAX) return -1;
    /* The lowest free file slot, one retired in this copy only when no
     * other is left (its pending token is then removed on apply). */
    taken = oc_config_file_slots_used(config);
    for (file_slot = 0U; file_slot < OC_CONFIG_PROFILES_MAX; file_slot++)
        if (((taken | config->retired_files) & (1U << file_slot)) == 0U) break;
    if (file_slot >= OC_CONFIG_PROFILES_MAX)
        for (file_slot = 0U; file_slot < OC_CONFIG_PROFILES_MAX; file_slot++)
            if ((taken & (1U << file_slot)) == 0U) break;
    if (file_slot >= OC_CONFIG_PROFILES_MAX) return -1;
    profile = &config->profiles[config->profile_count];
    memset(profile, 0, sizeof(*profile));
    used = 0U;
    name[0] = '\0';
    if (!append_text(name, sizeof(name), &used, "Gateway ") ||
        !append_ulong(name, sizeof(name), &used, (unsigned long)config->profile_count + 1UL))
        return -1;
    copy_bounded(profile->name, sizeof(profile->name), name);
    profile->port = 18789U;
    profile->file_slot = file_slot;
    config->profile_count++;
    return (int)(config->profile_count - 1U);
}

int oc_config_remove_profile(oc_app_config *config, unsigned int slot)
{
    unsigned int i;
    if (config == NULL || slot >= config->profile_count || config->profile_count <= 1U)
        return 0;
    /* The profiles behind it move up with their own files (#5). */
    if (config->profiles[slot].file_slot < OC_CONFIG_PROFILES_MAX)
        config->retired_files |= 1U << config->profiles[slot].file_slot;
    for (i = slot; i + 1U < config->profile_count; i++)
        config->profiles[i] = config->profiles[i + 1U];
    memset(&config->profiles[config->profile_count - 1U], 0,
        sizeof(config->profiles[0]));
    config->profile_count--;
    if (config->active == slot) config->active = 0U;
    else if (config->active > slot) config->active--;
    return 1;
}

unsigned int oc_config_file_slots_used(const oc_app_config *config)
{
    unsigned int i;
    unsigned int used;
    used = 0U;
    if (config == NULL) return 0U;
    for (i = 0U; i < config->profile_count && i < OC_CONFIG_PROFILES_MAX; i++)
        if (config->profiles[i].file_slot < OC_CONFIG_PROFILES_MAX)
            used |= 1U << config->profiles[i].file_slot;
    return used;
}

static int key_matches(const char *line, size_t line_length, const char *key)
{
    size_t key_length;
    size_t i;
    key_length = strlen(key);
    if (line_length <= key_length || line[key_length] != '=') return 0;
    for (i = 0U; i < key_length; i++) {
        char a;
        char b;
        a = line[i];
        b = key[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

/* KEY= exactly as oc_config_parse compares it (case-sensitive). */
static int key_exact(const char *line, size_t line_length, const char *key)
{
    size_t key_length;
    key_length = strlen(key);
    return line_length > key_length && line[key_length] == '=' &&
        memcmp(line, key, key_length) == 0;
}

oc_config_result oc_config_set_prefs_line(
    const char *text,
    size_t length,
    const char *key,
    const char *value,
    char *output,
    size_t capacity)
{
    size_t offset;
    size_t used;
    int replaced;
    if (key == NULL || value == NULL || output == NULL || capacity == 0U ||
        key[0] == '\0')
        return OC_CONFIG_INVALID_ARGUMENT;
    if (text == NULL) length = 0U;
    used = 0U;
    output[0] = '\0';
    replaced = 0;
    offset = 0U;
    while (offset < length) {
        size_t line_start;
        size_t line_length;
        line_start = offset;
        while (offset < length && text[offset] != '\n') offset++;
        line_length = offset - line_start;
        if (offset < length) offset++;
        if (key_matches(text + line_start, line_length, key)) {
            /* One line per key: a later duplicate is dropped, so every
             * reader sees the value just written. */
            if (replaced) continue;
            if (!append_text(output, capacity, &used, key) ||
                !append_text(output, capacity, &used, "=") ||
                !append_text(output, capacity, &used, value) ||
                !append_text(output, capacity, &used, "\n"))
                return OC_CONFIG_BUFFER_TOO_SMALL;
            replaced = 1;
            continue;
        }
        if (used + line_length + 2U > capacity) return OC_CONFIG_BUFFER_TOO_SMALL;
        memcpy(output + used, text + line_start, line_length);
        used += line_length;
        output[used++] = '\n';
        output[used] = '\0';
    }
    if (!replaced) {
        if (!append_text(output, capacity, &used, key) ||
            !append_text(output, capacity, &used, "=") ||
            !append_text(output, capacity, &used, value) ||
            !append_text(output, capacity, &used, "\n"))
            return OC_CONFIG_BUFFER_TOO_SMALL;
    }
    return OC_CONFIG_OK;
}

oc_config_result oc_config_node_prefs_update(
    const char *text,
    size_t length,
    const oc_config_profile *profile,
    const char *mode,
    const char *device_name,
    char *output,
    char *scratch,
    size_t capacity)
{
    const char *keys[6];
    const char *values[6];
    char port[12];
    size_t port_used;
    unsigned int count;
    unsigned int i;
    const char *from;
    size_t from_length;
    char *to;
    unsigned char fingerprint[OC_TLS_SHA256_BYTES];
    oc_config_result result;
    if (profile == NULL || mode == NULL || output == NULL || scratch == NULL ||
        capacity == 0U || output == scratch || text == output ||
        !oc_device_name_valid(device_name) ||
        (strcmp(mode, "SAFE") != 0 && strcmp(mode, "TRUSTED") != 0))
        return OC_CONFIG_INVALID_ARGUMENT;
    count = 0U;
    keys[count] = "EXEC";
    values[count++] = mode;
    /* An unconfigured profile (empty host, the one state oc_config_validate
     * allows without a Gateway) has no endpoint for the node yet: the
     * endpoint lines stay as they are, the mode and the name are kept. */
    if (profile->host[0] != '\0') {
        if (!oc_config_valid_host(profile->host) ||
            !oc_config_valid_port((unsigned long)profile->port) ||
            (profile->tls && !oc_tls_fingerprint_parse(profile->tls_fingerprint,
                fingerprint)))
            return OC_CONFIG_INVALID_VALUE;
        port_used = 0U;
        port[0] = '\0';
        if (!append_ulong(port, sizeof(port), &port_used, (unsigned long)profile->port))
            return OC_CONFIG_INVALID_VALUE;
        keys[count] = "HOST";
        values[count++] = profile->host;
        keys[count] = "PORT";
        values[count++] = port;
        keys[count] = "TLS";
        values[count++] = profile->tls ? "1" : "0";
        keys[count] = "TLSFINGERPRINT";
        values[count++] = profile->tls_fingerprint;
    }
    keys[count] = OC_DEVICE_NAME_PREFS_KEY;
    values[count++] = device_name;
    /* Ping-pong between output and scratch; text may be scratch (it is
     * read completely by the first step, before scratch is written). */
    from = text;
    from_length = text != NULL ? length : 0U;
    to = output;
    for (i = 0U; i < count; i++) {
        result = oc_config_set_prefs_line(from, from_length, keys[i], values[i], to, capacity);
        if (result != OC_CONFIG_OK) return result;
        from = to;
        from_length = strlen(to);
        to = to == output ? scratch : output;
    }
    if (from != output) memcpy(output, from, from_length + 1U);
    return OC_CONFIG_OK;
}

oc_config_result oc_config_get_prefs_line(
    const char *text,
    size_t length,
    const char *key,
    char *output,
    size_t capacity)
{
    size_t offset;
    if (text == NULL || key == NULL || output == NULL || capacity == 0U)
        return OC_CONFIG_INVALID_ARGUMENT;
    output[0] = '\0';
    offset = 0U;
    while (offset < length) {
        size_t line_start;
        size_t line_length;
        line_start = offset;
        while (offset < length && text[offset] != '\n') offset++;
        line_length = offset - line_start;
        if (offset < length) offset++;
        while (line_length != 0U && (text[line_start + line_length - 1U] == '\r' ||
                text[line_start + line_length - 1U] == ' '))
            line_length--;
        if (key_matches(text + line_start, line_length, key)) {
            size_t value_start;
            size_t value_length;
            value_start = line_start + strlen(key) + 1U;
            value_length = line_start + line_length - value_start;
            if (value_length + 1U > capacity) return OC_CONFIG_BUFFER_TOO_SMALL;
            memcpy(output, text + value_start, value_length);
            output[value_length] = '\0';
            return OC_CONFIG_OK;
        }
    }
    return OC_CONFIG_INVALID_VALUE;
}
