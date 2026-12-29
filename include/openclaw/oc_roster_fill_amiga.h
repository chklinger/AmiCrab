#ifndef OPENCLAW_OC_ROSTER_FILL_AMIGA_H
#define OPENCLAW_OC_ROSTER_FILL_AMIGA_H

/*
 * #123: the remembered sidebar depth per Gateway (oc_roster_fill.h) in its
 * own global variable OpenClaw/AmiCrabRoster.prefs (ENV:, ENVARC: on every
 * save; ENVARC: is read when ENV: has none). Companion.prefs, the layout
 * store and every pairing file are neither read nor written here. Only the
 * window's task calls these.
 */

/* The Gateway's remembered pages, 1 when none or unreadable. */
unsigned int oc_roster_fill_amiga_get(const char *gateway);

/* Merges gateway's pages into what is stored now (another AmiCrab may have
 * saved meanwhile) and saves; 0 when it could not be written. */
int oc_roster_fill_amiga_put(const char *gateway, unsigned int pages);

#endif
