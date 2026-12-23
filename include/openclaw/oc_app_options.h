#ifndef OPENCLAW_OC_APP_OPTIONS_H
#define OPENCLAW_OC_APP_OPTIONS_H

#include <stddef.h>
#include <stdio.h>

#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_config.h"
#include "openclaw/oc_screen_mode.h"

/*
 * Where the chat window's connection and start options come from
 * (src/openclaw_app.c up to 0.9.18 did this inline). Platform-free and
 * host-tested (tests/test_app_options.c); the window reads the icon and the
 * files and passes their contents in.
 *
 * Precedence: compiled defaults (oc_app_config_defaults) < icon ToolTypes
 * (oc_app_tooltype_apply) < Companion.prefs (oc_app_connection_from_settings)
 * < command line (oc_app_options_parse).
 */

/* Most messages per history page, and the page size HISTORY=0 falls back to. */
#define OC_APP_DEFAULT_HISTORY 200U
#define OC_APP_PATH_CAPACITY 512U
#define OC_APP_LOCALE_LOG_CAPACITY 256U
/* "<slot> <tls> <port> <host> <gateway id> <pin>" of the last-chat record. */
#define OC_APP_LAST_CHAT_SCOPE_CAPACITY 640U
/* Pages of the Einstellungen window (OC_PREFS_PAGES in oc_prefs_amiga.h;
 * the window checks at compile time that both agree). */
#define OC_APP_PREFS_PAGES 6U

/*
 * Proof hooks named on the command line ("" = off). They are written by
 * the proof module (oc_app_proof_amiga.h) and the node LED (NODELOG=);
 * nothing here is ever saved.
 */
typedef struct oc_app_proof_paths {
    char proof[OC_APP_PATH_CAPACITY];      /* PROOF= */
    char result[OC_APP_PATH_CAPACITY];     /* RESULT= */
    char stream[OC_APP_PATH_CAPACITY];     /* STREAM= */
    char refresh[OC_APP_PATH_CAPACITY];    /* REFRESH= */
    char live[OC_APP_PATH_CAPACITY];       /* LIVE= */
    char paged[OC_APP_PATH_CAPACITY];      /* PAGED= */
    char scroll[OC_APP_PATH_CAPACITY];     /* SCROLLLOG= */
    char prefs[OC_APP_PATH_CAPACITY];      /* PREFSLOG= */
    char sidebar[OC_APP_PATH_CAPACITY];    /* SIDEBARLOG= */
    char roster[OC_APP_PATH_CAPACITY];     /* ROSTERLOG= */
    char unread[OC_APP_PATH_CAPACITY];     /* UNREADLOG= */
    char activity[OC_APP_PATH_CAPACITY];   /* ACTIVITYLOG= */
    char link[OC_APP_PATH_CAPACITY];       /* LINKLOG= */
    char node[OC_APP_PATH_CAPACITY];       /* NODELOG= */
    char screen[OC_APP_PATH_CAPACITY];     /* SCREENLOG= */
    char locale[OC_APP_LOCALE_LOG_CAPACITY]; /* LOCALELOG= */
} oc_app_proof_paths;

/* Command-line options that are not part of the connection. */
typedef struct oc_app_options {
    oc_app_proof_paths paths;
    /* MESSAGE=: put into the composer and sent once the window is open. */
    char auto_message[OC_CHAT_AMIGA_INPUT_CAPACITY];
    /* AUTOQUIT: quit once every own message has ended. */
    int auto_quit;
    /* NEWTHREAD: press + (a new root chat) once the window is open. */
    int auto_new_thread;
    /* AUTOPREFS[=page]: 0 = off, else the Einstellungen page + 1. */
    int auto_prefs;
    /* AUTOMORE=n: press "Weitere laden" n times. */
    unsigned int auto_more;
    /* SESSION= was given: the last chat is not restored. */
    int explicit_session;
    /* SCREEN=: 0 none, 1 Workbench, 2 own screen (this start only). */
    int screen_override;
    /* SCREENMODE=: the own screen's mode for this start only. */
    int screen_mode_override;
    oc_screen_mode override_mode;
    /* SCREENFAULT=WINDOW: the window on the own screen fails (proof). */
    int screen_fault_window;
} oc_app_options;

/* The compiled defaults: no Gateway, port 18789, the main session, the
 * PROGDIR: identity/credential/token files and OC_APP_DEFAULT_HISTORY. */
void oc_app_config_defaults(oc_chat_amiga_config *config);

/* HISTORY= / ToolType HISTORY: 0..200 messages per page; anything larger
 * (or unparsable as larger) leaves the limit unchanged. */
void oc_app_history_limit(oc_chat_amiga_config *config, const char *value);

/* The icon's ToolType names, in the order the window reads them. */
#define OC_APP_TOOLTYPE_COUNT 10U
extern const char *const oc_app_tooltype_names[OC_APP_TOOLTYPE_COUNT];

/* One ToolType's value (NULL = absent). Empty values never replace a
 * text; PORT keeps the default unless 1..65535; TLS is on only for "1". */
void oc_app_tooltype_apply(oc_chat_amiga_config *config, const char *name, const char *value);

/* Command-line arguments argv[1..argc-1]: connection overrides go into
 * config, everything else into options (cleared first). Unknown arguments
 * are ignored. */
void oc_app_options_parse(oc_app_options *options, oc_chat_amiga_config *config,
    int argc, char **argv);

/* The optional device label as the connect display name. */
void oc_app_device_name(oc_chat_amiga_config *config, const oc_app_config *settings);

/*
 * The active settings profile becomes the connection the worker uses: host,
 * port, TLS, pin and the derived gateway id (only for a configured
 * profile; ToolTypes and defaults stay otherwise), the start session, the
 * history page size, the device name and, when bases are known, the
 * per-slot credential and token files (base + slot suffix).
 */
void oc_app_connection_from_settings(oc_chat_amiga_config *config,
    const oc_app_config *settings, const char *base_credential_path,
    const char *base_token_path);

/* A slot's file: base plus the slot suffix ("" for slot 0). 0 when the
 * slot has no suffix (output unchanged). */
int oc_app_slot_path(char *output, size_t capacity, const char *base, unsigned int slot);

/* Migration view: without a settings file, the effective ToolTypes and
 * defaults become profile 0 (only valid values), so Einstellungen shows
 * and saves what the window really uses. */
void oc_app_settings_seed(oc_app_config *settings, const oc_chat_amiga_config *config);

/* The last-chat record (T:OpenClawLastChat) belongs to one profile slot and
 * connection; output must hold OC_APP_LAST_CHAT_SCOPE_CAPACITY bytes. */
void oc_app_last_chat_scope(char *output, unsigned int active_slot,
    const oc_chat_amiga_config *config);

/* Reads a record written by oc_app_last_chat_write: exactly the scope
 * line and one valid session key line, nothing after it. 1 with the key
 * in key (capacity bytes), else 0. */
int oc_app_last_chat_read(FILE *file, const char *expected_scope, char *key, size_t capacity);

/* 1 when both lines were written. */
int oc_app_last_chat_write(FILE *file, const char *scope, const char *session_key);

/* Reads a saved composer draft (T:OpenClawComposer.draft): 1..capacity-1
 * bytes and nothing more. 1 with the text in output; 0 leaves "". */
int oc_app_draft_read(FILE *file, char *output, size_t capacity);

#endif
