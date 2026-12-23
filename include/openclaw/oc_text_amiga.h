#ifndef OPENCLAW_OC_TEXT_AMIGA_H
#define OPENCLAW_OC_TEXT_AMIGA_H

/*
 * Opens locale.library (V38+) and OpenClaw.catalog for the user's
 * preferred languages (PROGDIR:Catalogs/<language>/ first, then
 * LOCALE:Catalogs/<language>/), with English as the built-in language.
 * Without locale.library, without a catalog for the preferred language, or
 * with a catalog of another version, the built-in English strings stay.
 * Nothing is written and no locale setting is changed.
 */

/* Returns the number of strings taken from a catalog (0: built-in only). */
unsigned long oc_text_amiga_open(void);

/* The language of the open catalog, or NULL when only built-in text is used. */
const char *oc_text_amiga_language(void);

/* 1 when locale.library could be opened. */
int oc_text_amiga_has_locale(void);

/* Restores the built-in strings and closes the catalog and library. */
void oc_text_amiga_close(void);

#endif
