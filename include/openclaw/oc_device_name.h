#ifndef OPENCLAW_OC_DEVICE_NAME_H
#define OPENCLAW_OC_DEVICE_NAME_H

#include <stddef.h>

/*
 * The optional, owner-chosen "Geraetename" of this Amiga. One value, stored
 * as DEVICENAME= in OpenClawNode.prefs, names both the chat window and the
 * background node. Chat negotiates client.deviceLabel; the node uses
 * client.displayName.
 *
 * It is a self-chosen label, not an authenticated host name or role: the
 * Gateway authenticates the device key, never this text. The rules below
 * only keep it short, single-line, and printable in the Amiga character set
 * (ISO-8859-1) so it round-trips through prefs files and string gadgets.
 * An empty name means "no name": the historical per-program labels stay.
 */

/* Native (ISO-8859-1) characters; UTF-8 needs at most two bytes each. */
#define OC_DEVICE_NAME_MAX 32U
#define OC_DEVICE_NAME_CAPACITY (OC_DEVICE_NAME_MAX + 1U)
#define OC_DEVICE_NAME_UTF8_CAPACITY (OC_DEVICE_NAME_MAX * 2U + 1U)
#define OC_DEVICE_NAME_PREFS_KEY "DEVICENAME"

/* The historical labels, still used whenever no name is set. */
#define OC_DEVICE_NAME_CHAT_DEFAULT "OpenClaw Amiga"
#define OC_DEVICE_NAME_NODE_DEFAULT "Workbench Amiga"

/*
 * 1 for the empty string or 1..OC_DEVICE_NAME_MAX printable ISO-8859-1
 * characters (0x20-0x7E, 0xA0-0xFF) without leading or trailing spaces.
 * Control characters, C1 codes and DEL are rejected.
 */
int oc_device_name_valid(const char *name);

/*
 * Copies the value of a "DEVICENAME=" prefs line (without the key, up to the
 * first CR/LF) into name when it is a valid non-empty name; otherwise name
 * becomes "". Returns 1 when a name was taken.
 */
int oc_device_name_from_prefs_value(const char *value, char *name, size_t capacity);

/*
 * The UTF-8 wire label: the converted name when it is valid and
 * non-empty, otherwise fallback. Always NUL-terminates a non-empty output.
 * Returns 1 when the owner's name was used, 0 for the fallback or failure.
 */
int oc_device_name_display(
    const char *name,
    const char *fallback,
    char *output,
    size_t capacity);

/*
 * Scans a whole OpenClawNode.prefs text (LF or CRLF lines) for the name the
 * node would take at startup: the key is case-insensitive and the last
 * DEVICENAME= line wins. name becomes the valid non-empty name or "".
 */
typedef enum oc_device_name_scan {
    OC_DEVICE_NAME_SCAN_NONE = 0,     /* no DEVICENAME line, or an empty value */
    OC_DEVICE_NAME_SCAN_SET = 1,      /* a valid name was taken */
    OC_DEVICE_NAME_SCAN_INVALID = 2   /* the last value is invalid: no name */
} oc_device_name_scan;

oc_device_name_scan oc_device_name_from_prefs_text(
    const char *text,
    size_t length,
    char *name,
    size_t capacity);

/*
 * 0.9.13: a running node follows a name saved in the chat's settings.
 *
 * The node keeps two UTF-8 labels: the one its current (or next) Gateway
 * session announced, and the one the prefs ask for now. A different wanted
 * label marks a re-login as pending; the node then ends its session
 * normally once it has been quiet for OC_DEVICE_NAME_RELOGIN_QUIET_MS (no
 * request being served, nothing buffered) and logs in again at once. The
 * name is only a label: identity, credentials, endpoint and trust mode are
 * never re-read for this.
 *
 * Loop guard: only a label that differs from the announced one is pending,
 * and beginning a login clears it, so one change causes at most one
 * re-login; switching back before the node was quiet cancels it.
 */
#define OC_DEVICE_NAME_RELOGIN_QUIET_MS 5000UL

typedef struct oc_device_name_follow {
    char session[OC_DEVICE_NAME_UTF8_CAPACITY];
    char wanted[OC_DEVICE_NAME_UTF8_CAPACITY];
    int pending;
    unsigned long changes;
} oc_device_name_follow;

void oc_device_name_follow_init(oc_device_name_follow *follow, const char *label);

/* A freshly read label; returns 1 when a re-login is now pending. A
 * NULL/empty or overlong label is ignored (returns the current state). */
int oc_device_name_follow_set(oc_device_name_follow *follow, const char *label);

/* 1 when a re-login is pending and the session was quiet long enough. */
int oc_device_name_follow_due(const oc_device_name_follow *follow, unsigned long quiet_ms);

/* Right before a login: takes the wanted label and clears pending. Returns
 * the label to announce (stable storage inside follow). */
const char *oc_device_name_follow_begin(oc_device_name_follow *follow);

#endif
