#ifndef OPENCLAW_OC_CONFIG_AMIGA_H
#define OPENCLAW_OC_CONFIG_AMIGA_H

#include "openclaw/oc_config.h"

/*
 * AmigaOS persistence for the Companion configuration, following the
 * ENV:/ENVARC: preferences convention: "Benutzen" writes ENV: (until the
 * next boot), "Speichern" writes ENV: and ENVARC:. ENV: is written with
 * AmigaDOS SetVar so nested names work with real ENV handlers; ENVARC:,
 * node and token files use the atomic sibling-file replacement (complete
 * .tmp, old file kept as .bak until the rename; 1.0.20, B-W5). A save
 * writes ENVARC: first and puts it back when ENV: then fails
 * (oc_config_save.h). Every file
 * open of this module takes the program's file lock itself
 * (oc_chat_amiga_files_obtain, nestable; 1.0.20, F-H2), so callers may
 * run while a worker lives; a caller that groups several calls may still
 * hold it around them.
 */

#define OC_CONFIG_AMIGA_ENV_PATH "ENV:OpenClaw/Companion.prefs"
#define OC_CONFIG_AMIGA_ENVARC_PATH "ENVARC:OpenClaw/Companion.prefs"
#define OC_CONFIG_AMIGA_NODE_PREFS "PROGDIR:OpenClawNode.prefs"
#define OC_CONFIG_AMIGA_EXEC_CAPACITY 16U

typedef enum oc_config_amiga_result {
    OC_CONFIG_AMIGA_OK = 0,
    OC_CONFIG_AMIGA_NOT_FOUND = 1,
    OC_CONFIG_AMIGA_INVALID = 2,
    OC_CONFIG_AMIGA_IO_ERROR = 3,
    /* A save whose ENV: failed and whose ENVARC: could not be put back
     * either (oc_config_save.h): ENVARC: holds the new text. */
    OC_CONFIG_AMIGA_ROLLBACK_FAILED = 4
} oc_config_amiga_result;

/*
 * #117: the stored text of ENV: (envarc 0) or ENVARC: (envarc 1) as it is,
 * for the adoption of earlier pairings (oc_cred_adopt.h): 1 read, 0 really
 * missing, -1 busy, unreadable or too big (then nothing is adopted). Takes
 * the program's file lock itself; hold it around both reads.
 */
int oc_config_amiga_read_stored(int envarc, char *output, size_t capacity, size_t *length);

/* #117: PROGDIR:OpenClawNode.prefs as stored, under the prefs lock the
 * node takes (oc_update_read_file's result: 1 read, 0 missing, else
 * busy, unreadable or too big). */
int oc_config_amiga_read_node_prefs(char *output, size_t capacity, size_t *length);

/* ENV: first, ENVARC: second; defaults plus NOT_FOUND when neither exists. */
oc_config_amiga_result oc_config_amiga_load(
    oc_app_config *config,
    char *error,
    size_t error_capacity);

/*
 * Apply in the Screenshot options (0.9.37): SHOT=, SHOTDELAY= and SHOTHIDE=
 * set in ENV:OpenClaw/Companion.prefs and ENVARC:OpenClaw/Companion.prefs
 * where they exist, every other line of each kept as it is. Since 1.0.20
 * (B-W5) a missing ENVARC: is not made from ENV: (that saved a "Use");
 * both texts are merged before either is written, ENVARC: first and
 * atomically, and ENVARC: is put back when ENV: then fails
 * (oc_config_save_part). NOT_FOUND when there is no settings file at all
 * (nothing is written then); INVALID when a file cannot be read or merged
 * (nothing is written then either).
 */
oc_config_amiga_result oc_config_amiga_save_shot_defaults(const oc_shot_options *shot);

/*
 * Quitting with a moved or resized window (1.0.20): only WINDOW= set in
 * ENV: and in ENVARC: where each exists, every other line of each kept as
 * it is (oc_config_set_window_box). Unlike the full save it never copies
 * what "Use" put in ENV: (terminal defaults included) into ENVARC:, and a
 * missing ENVARC: is not made. Merged and written like the Screenshot
 * options above. NOT_FOUND when neither file exists.
 */
oc_config_amiga_result oc_config_amiga_save_window_box(const oc_app_config *config);

/*
 * Serializes and writes ENV:, and with save_envarc ("Save") also ENVARC:,
 * which is written first and atomically. The old texts of both are read
 * first; when a write fails (SetVar may leave ENV: partly written), each
 * changed file is put back (its old text, or removed when there was none),
 * so a failed save leaves both files as they were (IO_ERROR). Only a
 * failed put-back returns ROLLBACK_FAILED: the caller must show it
 * (MSG_PREFS_ROLLBACK_FAILED). An existing ENVARC: that cannot be read is
 * not overwritten (INVALID). "Use" (save_envarc 0) never reads or touches
 * ENVARC: (oc_config_save_full). Holds the program's file lock over the
 * whole transaction; window task only.
 */
oc_config_amiga_result oc_config_amiga_save(
    const oc_app_config *config,
    int save_envarc);

/* EXEC value of OpenClawNode.prefs: "SAFE", "TRUSTED", or NOT_FOUND. */
oc_config_amiga_result oc_config_amiga_exec_mode(
    char *mode,
    size_t capacity);

/*
 * Atomically updates EXEC, DEVICENAME plus the background node's active host,
 * port and WSS pin while preserving unknown keys. The node applies them on
 * restart; the chat uses DEVICENAME from its next connection on. An
 * unconfigured profile (empty host, no Gateway yet) writes EXEC and
 * DEVICENAME only and leaves the endpoint lines as they are
 * (oc_config_node_prefs_update).
 */
oc_config_amiga_result oc_config_amiga_set_node_settings(
    const oc_config_profile *profile,
    const char *mode,
    const char *device_name);

/*
 * DEVICENAME of OpenClawNode.prefs into name (OC_DEVICE_NAME_CAPACITY);
 * a missing file, key, or invalid value yields "" and NOT_FOUND, so the
 * chat keeps working with the default label.
 */
oc_config_amiga_result oc_config_amiga_device_name(
    char *name,
    size_t capacity);

/* One-line text file (the bootstrap token), atomic like the prefs. */
oc_config_amiga_result oc_config_amiga_write_line(
    const char *path,
    const char *line);

/*
 * The pending bootstrap tokens of path (OpenClaw.token[.n],
 * gateway-token), kept in <path>.bind (oc_token_store.h: migration of the
 * old name, cross-program lock, atomic rewrites, .bak recovery). Every
 * access also holds the chat's file lock. binding: oc_token_binding_of.
 * find returns 1 with the token in token, else 0 (token "").
 */
int oc_config_amiga_token_find(const char *path, const char *binding,
    int allow_legacy, char *token, size_t capacity);
oc_config_amiga_result oc_config_amiga_token_put(const char *path, const char *binding,
    const char *token);
/* The token a pairing used is spent (promoted): only that token goes. */
oc_config_amiga_result oc_config_amiga_token_consume(const char *path, const char *binding,
    const char *token);
/* Neu koppeln: binding's pending tokens and unbound ones go. */
oc_config_amiga_result oc_config_amiga_token_forget(const char *path, const char *binding);
/* Unbound tokens bound to owner ("" or NULL: to no Gateway). */
oc_config_amiga_result oc_config_amiga_token_bind(const char *path, const char *owner);
/* Speichern: only owner's entry (and keep_legacy's unbound line) stays;
 * owner NULL with keep_legacy 0 removes the file. */
oc_config_amiga_result oc_config_amiga_token_keep(const char *path, const char *owner,
    int keep_legacy);

/* The window's one wait for the token lock per Save (nestable; called
 * with the chat's file lock held until the matching end). Inside, a busy
 * lock makes every token call fail at once. */
void oc_config_amiga_token_batch_begin(void);
void oc_config_amiga_token_batch_end(void);

#endif
