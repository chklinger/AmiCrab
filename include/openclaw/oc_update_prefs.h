#ifndef OPENCLAW_OC_UPDATE_PREFS_H
#define OPENCLAW_OC_UPDATE_PREFS_H

#include <stddef.h>

#include "openclaw/oc_update_manifest.h"

/*
 * Settings and state of the online update (0.9.38), platform-free and
 * host-tested. They live in a file of their own, owned only by the update
 * (ENVARC:OpenClaw/AmiCrabUpdate.prefs, copied to ENV:), so the Settings
 * window, the screenshot Apply and every other writer of Companion.prefs
 * never lose them, and they never lose anything of Companion.prefs:
 *
 *   FORMAT=1
 *   CHECK=DAILY          STARTUP, DAILY, WEEKLY or OFF (default DAILY)
 *   SOURCE=GITHUB        GITHUB, HTTP or DRAWER (default GITHUB)
 *   URL=http://192.0.2.10:19380/amicrab/     the HTTP source (a drawer URL)
 *   DRAWER=NAS:AmiCrab/Updates               the DRAWER source
 *   LHA=C:LhA            optional: where LhA is (default: searched)
 *   IGNORE=0.9.39+0      the update the user ignored (empty: none)
 *   LAST=17890           day of the last completed automatic check
 *
 * The check runs at the start of AmiCrab, in the background, when the
 * schedule says it is due: STARTUP at every start, DAILY when the last
 * check was on an earlier day, WEEKLY when it was 7 or more days ago, OFF
 * never (the menu item Check for updates works always). A clock that went
 * back makes a check due. Unknown keys and values that are not understood
 * are ignored on load (the default stays); writing keeps only the keys
 * above.
 *
 * The update never reads, writes or sends a Gateway token, an identity or
 * any other credential: a source is only a public URL or a drawer.
 */

#define OC_UPDATE_PREFS_ENV "ENV:OpenClaw/AmiCrabUpdate.prefs"
#define OC_UPDATE_PREFS_ENVARC "ENVARC:OpenClaw/AmiCrabUpdate.prefs"
#define OC_UPDATE_PREFS_MAX 1536U
#define OC_UPDATE_URL_MAX 256U
#define OC_UPDATE_DRAWER_MAX 200U

typedef enum oc_update_schedule {
    OC_UPDATE_SCHEDULE_OFF = 0,
    OC_UPDATE_SCHEDULE_STARTUP = 1,
    OC_UPDATE_SCHEDULE_DAILY = 2,
    OC_UPDATE_SCHEDULE_WEEKLY = 3
} oc_update_schedule;

typedef enum oc_update_source_kind {
    OC_UPDATE_SOURCE_GITHUB = 0,
    OC_UPDATE_SOURCE_HTTP = 1,
    OC_UPDATE_SOURCE_DRAWER = 2
} oc_update_source_kind;

typedef struct oc_update_prefs {
    oc_update_schedule schedule;
    oc_update_source_kind source;
    char url[OC_UPDATE_URL_MAX];
    char drawer[OC_UPDATE_DRAWER_MAX];
    char lha[OC_UPDATE_DRAWER_MAX];
    int ignore_set;
    oc_update_version ignore;
    int last_set;
    unsigned long last_day;
} oc_update_prefs;

void oc_update_prefs_defaults(oc_update_prefs *prefs);
/* Lenient parse (text may be NULL: defaults). LF or CRLF. */
void oc_update_prefs_parse(const char *text, size_t length, oc_update_prefs *prefs);
/* 0 when it does not fit. */
int oc_update_prefs_write(const oc_update_prefs *prefs, char *out, size_t capacity);

const char *oc_update_schedule_name(oc_update_schedule schedule);
const char *oc_update_source_name(oc_update_source_kind source);
int oc_update_schedule_parse(const char *text, oc_update_schedule *schedule);
int oc_update_source_parse(const char *text, oc_update_source_kind *source);

/* Whether the automatic check at this start is due (today: days since
 * 1.1.1978, the AmigaDOS DateStamp). */
int oc_update_check_due(const oc_update_prefs *prefs, unsigned long today);

typedef enum oc_update_verdict {
    OC_UPDATE_VERDICT_CURRENT = 0,  /* not newer than the running program */
    OC_UPDATE_VERDICT_OFFER = 1,    /* newer: show it */
    OC_UPDATE_VERDICT_IGNORED = 2   /* newer, but not newer than the ignored one (automatic check) */
} oc_update_verdict;

/* A manual check shows an ignored update too; never an older or equal one. */
oc_update_verdict oc_update_judge(const oc_update_version *running, const oc_update_version *offered,
    const oc_update_prefs *prefs, int manual);

#endif
