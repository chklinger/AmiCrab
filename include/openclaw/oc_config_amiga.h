#ifndef OPENCLAW_OC_CONFIG_AMIGA_H
#define OPENCLAW_OC_CONFIG_AMIGA_H

#include "openclaw/oc_config.h"

/*
 * AmigaOS persistence for the Companion configuration, following the
 * ENV:/ENVARC: preferences convention: "Benutzen" writes ENV: (until the
 * next boot), "Speichern" writes ENV: and ENVARC:. Companion preferences use
 * AmigaDOS SetVar so nested names work with real ENV handlers. Node and token
 * files use the sibling-file replacement path. The caller must hold the
 * program's file lock (oc_chat_amiga_files_obtain) around these calls when a
 * worker can run.
 */

#define OC_CONFIG_AMIGA_ENV_PATH "ENV:OpenClaw/Companion.prefs"
#define OC_CONFIG_AMIGA_ENVARC_PATH "ENVARC:OpenClaw/Companion.prefs"
#define OC_CONFIG_AMIGA_NODE_PREFS "PROGDIR:OpenClawNode.prefs"
#define OC_CONFIG_AMIGA_EXEC_CAPACITY 16U

typedef enum oc_config_amiga_result {
    OC_CONFIG_AMIGA_OK = 0,
    OC_CONFIG_AMIGA_NOT_FOUND = 1,
    OC_CONFIG_AMIGA_INVALID = 2,
    OC_CONFIG_AMIGA_IO_ERROR = 3
} oc_config_amiga_result;

/* ENV: first, ENVARC: second; defaults plus NOT_FOUND when neither exists. */
oc_config_amiga_result oc_config_amiga_load(
    oc_app_config *config,
    char *error,
    size_t error_capacity);

/* Serializes and writes ENV:, and with save_envarc also ENVARC:. */
oc_config_amiga_result oc_config_amiga_save(
    const oc_app_config *config,
    int save_envarc);

/* EXEC value of OpenClawNode.prefs: "SAFE", "TRUSTED", or NOT_FOUND. */
oc_config_amiga_result oc_config_amiga_exec_mode(
    char *mode,
    size_t capacity);

/*
 * Rewrites only the EXEC line of OpenClawNode.prefs (atomic, every other
 * line preserved), so an Installer-created file and future keys survive.
 * The node reads the file at its next start.
 */
oc_config_amiga_result oc_config_amiga_set_exec_mode(const char *mode);

/*
 * Atomically updates EXEC, DEVICENAME plus the background node's active host,
 * port and WSS pin while preserving unknown keys. The node applies them on
 * restart; the chat uses DEVICENAME from its next connection on.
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

#endif
