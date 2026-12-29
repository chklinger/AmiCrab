#ifndef OPENCLAW_OC_CONFIG_H
#define OPENCLAW_OC_CONFIG_H

#include <stddef.h>

#include "openclaw/oc_device_name.h"
#include "openclaw/oc_screen_mode.h"
#include "openclaw/oc_shot.h"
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
 *   SHOT=SCREEN              (SCREEN, WINDOW or RECT)
 *   SHOTDELAY=0              (seconds, 0..30)
 *   SHOTHIDE=0
 *   HOTKEYON=1               (all screenshot hotkeys)
 *   HOTKEY=ctrl alt s        (rectangle; a Commodities input description)
 *   HOTKEYSCREEN=ctrl alt f  (whole screen, 0.9.37)
 *   HOTKEYWINDOW=ctrl alt w  (active window, 0.9.37; an empty value
 *                            switches one key off)
 *   TERMLINES=1000           (terminal scrollback: 256, 1000, 5000 or
 *                            10000 lines, 1.0.19)
 *   TERMCOLOURS=WORKBENCH    (terminal colours: WORKBENCH, LIGHT, DARK)
 * Unknown keys are ignored on load; saving rewrites the whole file.
 * WINDOW= is the Workbench window box only; the own screen always gets a
 * full-screen window and never changes it. A malformed SCREEN or
 * SCREENMODE line does not discard the other settings: a bad SCREEN line
 * means the Workbench, a bad SCREENMODE line leaves no mode (the start
 * then falls back to the Workbench with a reason), and screen_ignored
 * reports either. The screenshot lines are lenient too: a value that is
 * not understood keeps its default (oc_shot_options_defaults); so do the
 * terminal lines.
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
/* Terminal scrollback choices and colours (1.0.19). */
#define OC_CONFIG_TERM_LINE_CHOICES 4U
#define OC_CONFIG_TERM_LINES_DEFAULT 1000U
#define OC_CONFIG_TERM_COLOURS 3U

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
    /* Slot of its credential, token and terminal-grant files
     * (oc_config_path_suffix), < OC_CONFIG_PROFILES_MAX and unique in the
     * list (#5). It stays with the profile when one before it is removed;
     * saved as GATEWAYn.FILES only when it differs from the position, so a
     * file without that key keeps the positional names of earlier versions. */
    unsigned int file_slot;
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
    /* Editing state only (never written or read, 0 after load): one bit per
     * file slot of a profile oc_config_remove_profile took out of this copy
     * since it was loaded. Its pending one-shot token must not reach the
     * profile that gets the slot next (oc_app_token_plan_edit). */
    unsigned int retired_files;
    /* Screenshots (oc_shot.h): what the Screenshot requester last used and
     * the global hotkey. */
    oc_shot_options shot;
    /* Optional Geraetename (native charset, "" = none); see oc_device_name. */
    char device_name[OC_DEVICE_NAME_CAPACITY];
    /* Gateway terminal windows (1.0.19): most lines of scrollback (one of
     * oc_config_term_lines_choice) and colours (oc_term_scheme: 0
     * Workbench, 1 Light, 2 Dark). Since 1.0.20 the defaults of new
     * terminal windows, set on the Terminal page of Settings only (a
     * window's own Settings menu never changes them). */
    unsigned int term_lines;
    unsigned int term_colours;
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

/* The same for any profile (OC_CONFIG_INVALID_VALUE without a host). */
oc_config_result oc_config_profile_gateway_id(
    const oc_config_profile *profile,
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

/* Profile list editing used by the GUI. A new profile gets the lowest file
 * slot no profile uses, preferring one not retired in this copy; removing
 * one keeps the file slots of the others and retires its own. */
int oc_config_add_profile(oc_app_config *config);
int oc_config_remove_profile(oc_app_config *config, unsigned int slot);

/* Bit mask of the file slots the profiles of config use. */
unsigned int oc_config_file_slots_used(const oc_app_config *config);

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

/*
 * OpenClawNode.prefs text (text may be NULL) with EXEC and DEVICENAME set
 * and, for a configured profile, the node's endpoint: HOST, PORT, TLS and
 * TLSFINGERPRINT. An unconfigured profile (empty host) leaves the endpoint
 * lines as they are. Every other line is kept byte for byte. scratch has
 * the same capacity as output and must differ from it; text may be
 * scratch but not output. OC_CONFIG_INVALID_ARGUMENT for a bad mode, name
 * or buffer, OC_CONFIG_INVALID_VALUE for a bad endpoint.
 */
oc_config_result oc_config_node_prefs_update(
    const char *text,
    size_t length,
    const oc_config_profile *profile,
    const char *mode,
    const char *device_name,
    char *output,
    char *scratch,
    size_t capacity);

/*
 * Apply in the Screenshot options (0.9.37): the SHOT=, SHOTDELAY= and
 * SHOTHIDE= lines of an existing settings text (text may be NULL) set to
 * shot's mode, delay and hide, every other line kept byte for byte
 * (oc_config_set_prefs_line), so nothing else a user or another version
 * keeps there changes.
 */
oc_config_result oc_config_set_shot_defaults(
    const char *text,
    size_t length,
    const oc_shot_options *shot,
    char *output,
    size_t capacity);

/* The scrollback choices 0..OC_CONFIG_TERM_LINE_CHOICES-1 (256, 1000,
 * 5000, 10000) and the index of a line count (-1: not a choice). */
unsigned int oc_config_term_lines_choice(unsigned int index);
int oc_config_term_lines_index(unsigned int lines);
/* TERMCOLOURS= value of a colours number. */
const char *oc_config_term_colour_name(unsigned int colours);

/*
 * Quitting (1.0.20): only the WINDOW= line of an existing settings text
 * set to config's window box, every other line kept byte for byte, so a
 * quit never turns what "Use" put in ENV: into saved settings in ENVARC:.
 * OC_CONFIG_INVALID_VALUE when config has no box (width or height 0).
 */
oc_config_result oc_config_set_window_box(
    const char *text,
    size_t length,
    const oc_app_config *config,
    char *output,
    size_t capacity);

/* #117: 1 when AmiCrab 1.0.20 would have accepted text as its settings
 * (this parser, and the option lines it still refused then). */
int oc_config_v20_accepts(const char *text, size_t length);

/* First "KEY=" value, trimmed of CR/LF; OC_CONFIG_INVALID_VALUE when absent. */
oc_config_result oc_config_get_prefs_line(
    const char *text,
    size_t length,
    const char *key,
    char *output,
    size_t capacity);

#endif
