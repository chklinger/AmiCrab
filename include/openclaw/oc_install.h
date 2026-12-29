#ifndef OPENCLAW_OC_INSTALL_H
#define OPENCLAW_OC_INSTALL_H

#include <stddef.h>

/*
 * 0.9.22: AmiCrab is installed in a drawer the user chooses (the installers
 * propose OC_INSTALL_DEFAULT_DRAWER, oc_version.h). The scripts that have to
 * name that drawer - the node's start and stop scripts and the uninstaller -
 * are generated for it by `OpenClawStart SETUP` after the package files were
 * copied; programs find their own files through PROGDIR: instead.
 *
 * Every path in a generated script is quoted, so drawers with spaces work on
 * any volume. A drawer is accepted when it is absolute ("Volume:..."), not
 * longer than OC_INSTALL_DRAWER_MAX, ends neither in '/' nor in a space and
 * holds no '"', no control characters and, since 1.0.20 (review C-M4), none
 * of the AmigaDOS pattern characters # ? * ( ) | ~ [ ] % ' nor ` and $
 * (Delete in the uninstaller reads its arguments as patterns, Execute
 * expands $variables; quoting carries none of them safely) - the same set
 * oc_update_drawer_valid refuses, plus $. The volume root itself ("Work:") is accepted; its
 * uninstaller then removes the files but never the volume.
 */

/* Keeps the node's quoted argument line (four paths) below 1024 bytes. */
#define OC_INSTALL_DRAWER_MAX 160U
/* The uninstaller's last step, run as its own process (Execute keeps the
 * uninstaller open until it ends). */
#define OC_INSTALL_FINISH_SCRIPT "T:AmiCrab-Uninstall-Finish"
/* Room for the longest generated script (the uninstaller; since #4/#5 it
 * also removes the token stores and their siblings, since #117 the
 * adoption files of each credential record). OpenClawStart allocates it
 * (AllocVec), the stack never holds it. */
#define OC_INSTALL_SCRIPT_MAX 36864U

typedef enum oc_install_script {
    OC_INSTALL_SCRIPT_START_NODE = 0,  /* Start-OpenClawNode */
    OC_INSTALL_SCRIPT_STOP_NODE = 1,   /* Stop-OpenClawNode */
    OC_INSTALL_SCRIPT_UNINSTALL = 2,   /* Uninstall-AmiCrab */
    OC_INSTALL_SCRIPT_COUNT = 3
} oc_install_script;

/* Package programs (rwed) and data files (rwd, not executable) the
 * installers copy into the drawer, relative to it, NULL-terminated. */
extern const char *const oc_install_programs[];
extern const char *const oc_install_data[];
/* Package files of earlier versions an update in place removes. */
extern const char *const oc_install_retired_data[];

/* 1 when the drawer is usable for an installation (see above). */
int oc_install_drawer_ok(const char *drawer);

/* 1 for a volume or assign root such as "Work:". */
int oc_install_drawer_is_root(const char *drawer);

/*
 * 0.9.25: the drawer's own Workbench icon, DRAWER + ".info" next to the
 * drawer in its parent ("Work:My Tools/AmiCrab" ->
 * "Work:My Tools/AmiCrab.info"). OpenClawStart SETUP creates it as a
 * drawer icon when it is missing and never replaces an existing one; the
 * uninstaller deletes it only together with the drawer. Returns 0 for a
 * volume root (its icon is the volume's Disk.info) or when it does not fit.
 */
int oc_install_drawer_icon_path(char *out, size_t capacity, const char *drawer);

/* "Start-OpenClawNode", "Stop-OpenClawNode" or "Uninstall-AmiCrab". */
const char *oc_install_script_name(oc_install_script script);

/* drawer + "/" + name the way dos.library's AddPart joins them ("Work:" +
 * "x" is "Work:x"). Returns 0 when it does not fit. */
int oc_install_join(char *out, size_t capacity, const char *drawer, const char *name);

/*
 * Writes the complete text of one generated script for DRAWER and VERSION
 * (newline-terminated lines). Returns the length, or 0 when the drawer is
 * not acceptable or the text does not fit.
 */
size_t oc_install_script_text(oc_install_script script, const char *drawer,
    const char *version, char *out, size_t capacity);

/*
 * The node trust mode the installer chose, applied to OpenClawNode.prefs
 * without losing anything else in it (HOST=, PORT=, TLS=, DEVICENAME= and
 * unknown keys the chat or the user wrote): the first EXEC= line (any case)
 * is replaced, later ones are dropped, and a missing one is appended. Every
 * other byte stays. IN may be empty (a new file). Returns the new length,
 * or 0 when it does not fit OUT.
 */
#define OC_INSTALL_PREFS_MAX 4096U
size_t oc_install_set_exec(const char *in, size_t in_length, int trusted,
    char *out, size_t capacity);

#endif
