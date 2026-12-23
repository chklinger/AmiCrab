#ifndef OPENCLAW_OC_CONFIG_H
#define OPENCLAW_OC_CONFIG_H

#include <stddef.h>

#include "openclaw/oc_device_name.h"
#include "openclaw/oc_screen_mode.h"
#include "openclaw/oc_tls.h"

/*
 * Portable Companion configuration: the model behind the native
 * Einstellungen window, its text file format, and its validation. The
 * Amiga-specific persistence (ENV:/ENVARC:, OpenClawNode.prefs) lives in
 * oc_config_amiga; this module never touches a filesystem, so every rule is
 * host-testable under ASan/UBSan.
 *
 * File format (one setting per line, ';' or '#' starts a comment):
 *   FORMAT=1
 *   ACTIVE=1                 (1-based saved gateway number)
 *   GATEWAY1.NAME=Zuhause
 *   GATEWAY1.HOST=192.0.2.10
 *   GATEWAY1.PORT=18789
 *   GATEWAY1.TLS=1
 *   GATEWAY1.TLSFINGERPRINT=0123...CDEF
 *   SESSION=agent:main:main
 *   HISTORY=200
 *   LIVE=1
 *   REMEMBERWIN=1
 *   WINDOW=120,40,760,450
 *   SCREEN=CUSTOM
 *   SCREENMODE=0x00029004,800,600,8
 * Unknown keys are ignored on load; saving rewrites the whole file.
 * WINDOW= is the Workbench window box only; the own screen always gets a
 * full-screen window and never changes it. A malformed SCREEN or
 * SCREENMODE line does not discard the other settings: a bad SCREEN line
 * means the Workbench, a bad SCREENMODE line leaves no mode (the start
 * then falls back to the Workbench with a reason), and screen_ignored
 * reports either.
 * device_name is not part of this file: it lives as DEVICENAME= in
 * OpenClawNode.prefs, which chat and node share (oc_config_amiga).
 */

#define OC_CONFIG_PROFILES_MAX 5U
#define OC_CONFIG_NAME_CAPACITY 64U
/* "host:port" must fit the 128-byte gateway id used by the credential store. */
#define OC_CONFIG_HOST_MAX 118U
#define OC_CONFIG_HOST_CAPACITY (OC_CONFIG_HOST_MAX + 1U)
#define OC_CONFIG_SESSION_CAPACITY 192U
#define OC_CONFIG_HISTORY_MAX 200U
/* FORMAT values this parser understands. */
#define OC_CONFIG_FORMAT 1UL
/* Longest serialized file this module writes or parses per line. */
#define OC_CONFIG_LINE_CAPACITY 384U
#define OC_CONFIG_FILE_CAPACITY 4096U
#define OC_CONFIG_ERROR_CAPACITY 128U
#define OC_CONFIG_DEFAULT_USER_RGB 0x00B020UL
#define OC_CONFIG_DEFAULT_ASSISTANT_RGB 0x000000UL

typedef enum oc_config_result {
    OC_CONFIG_OK = 0,
    OC_CONFIG_INVALID_ARGUMENT = 1,
    OC_CONFIG_INVALID_VALUE = 2,
    OC_CONFIG_BUFFER_TOO_SMALL = 3
} oc_config_result;

typedef struct oc_config_profile {
    char name[OC_CONFIG_NAME_CAPACITY];
    char host[OC_CONFIG_HOST_CAPACITY];
    unsigned int port;
    int tls;
    char tls_fingerprint[OC_TLS_FINGERPRINT_CAPACITY];
} oc_config_profile;

typedef struct oc_app_config {
    /* At least one saved gateway; active < profile_count. */
    unsigned int profile_count;
    unsigned int active;
    oc_config_profile profiles[OC_CONFIG_PROFILES_MAX];
    char session_key[OC_CONFIG_SESSION_CAPACITY];
    /* Messages per history page, 0..200; 0 skips loading on start. */
    unsigned int history_limit;
    /* Follow the open session while idle (the WATCH job). */
    int live_updates;
    /* Reopen the main window at its last position and size. */
    int remember_window;
    /* Transcript role presentation. RGB values are 0xRRGGBB; system-color
     * flags avoid allocating a pen. Speaker labels remain bold markers. */
    unsigned long user_rgb;
    int user_system_color;
    int user_bold;
    int user_italic;
    unsigned long assistant_rgb;
    int assistant_system_color;
    int assistant_bold;
    int assistant_italic;
    /* Saved main-window box; win_width 0 means none saved yet. */
    long win_left;
    long win_top;
    unsigned long win_width;
    unsigned long win_height;
    /* Startup screen: 0 = Workbench (default), 1 = own private screen in
     * screen_mode. Applied at the next start of the chat window. */
    int screen_custom;
    oc_screen_mode screen_mode;
    /* Load diagnostics only (never written): a malformed screen line was
     * dropped and the Workbench is used. */
    int screen_ignored;
    /* Optional Geraetename (native charset, "" = none); see oc_device_name. */
    char device_name[OC_DEVICE_NAME_CAPACITY];
} oc_app_config;

/* One empty "Standard" profile; the host stays empty until configured. */
void oc_config_defaults(oc_app_config *config);

/* Field rules, shared by parser and GUI validation. */
int oc_config_valid_host(const char *host);
int oc_config_valid_port(unsigned long port);
int oc_config_valid_name(const char *name);
int oc_config_valid_session(const char *session);

/*
 * Whole-model check; on failure a short German reason is written to error.
 * An empty active host is allowed (unconfigured first run) but an empty
 * host on any other saved gateway is not.
 */
oc_config_result oc_config_validate(
    const oc_app_config *config,
    char *error,
    size_t error_capacity);

/*
 * Parses a complete file. Unknown keys are ignored; an invalid value or an
 * inconsistent profile set fails with an error text and leaves *config in
 * defaults. Accepts LF and CRLF line endings.
 */
oc_config_result oc_config_parse(
    oc_app_config *config,
    const char *text,
    size_t length,
    char *error,
    size_t error_capacity);

/* Serializes the validated model; fails when output is too small. */
oc_config_result oc_config_write(
    const oc_app_config *config,
    char *output,
    size_t capacity);

/* "host:port" of the active profile, the credential store's gateway id. */
oc_config_result oc_config_gateway_id(
    const oc_app_config *config,
    char *output,
    size_t capacity);

/*
 * Credential/token file suffix of a profile slot: "" for slot 0 (the
 * 0.6.x names, so an upgrade keeps its pairing), ".2".. for later slots.
 */
oc_config_result oc_config_path_suffix(
    unsigned int slot,
    char *output,
    size_t capacity);

/* Profile list editing used by the GUI. */
int oc_config_add_profile(oc_app_config *config);
int oc_config_remove_profile(oc_app_config *config, unsigned int slot);

/*
 * Line editor for key=value preference files such as OpenClawNode.prefs:
 * replaces the first "KEY=" line (key match is case-insensitive) or appends
 * one, and preserves every other line byte-exactly, so foreign keys and
 * comments survive. Output is NUL-terminated.
 */
oc_config_result oc_config_set_prefs_line(
    const char *text,
    size_t length,
    const char *key,
    const char *value,
    char *output,
    size_t capacity);

/* First "KEY=" value, trimmed of CR/LF; OC_CONFIG_INVALID_VALUE when absent. */
oc_config_result oc_config_get_prefs_line(
    const char *text,
    size_t length,
    const char *key,
    char *output,
    size_t capacity);

#endif
