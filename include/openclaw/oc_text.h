#ifndef OPENCLAW_OC_TEXT_H
#define OPENCLAW_OC_TEXT_H

/*
 * User-interface text. Every string has a message ID (oc_text_ids.h,
 * generated from catalogs/OpenClaw.cd) and a built-in English text. A
 * locale catalog may replace any of them: oc_text_install() takes the
 * catalog's strings one by one and keeps a translation only when it has the
 * same number of %s placeholders as the built-in text. Missing keys, a
 * missing catalog or a missing locale.library leave the English text.
 *
 * Catalog text is ISO-8859-1 (the Amiga's native charset). Templates are
 * never passed to printf; oc_text_fill() substitutes %s in order.
 */
#include <stddef.h>

#include "openclaw/oc_text_ids.h"

extern const char *const oc_text_builtin[OC_TEXT_COUNT];

/* The current text of id ("" for an unknown id). Never NULL. */
const char *oc_text(unsigned long id);

/* Called once per id; returns the catalog text or NULL when it has none. */
typedef const char *(*oc_text_lookup)(void *context, unsigned long id);

/* Replaces the overrides with compatible catalog text; returns how many. */
unsigned long oc_text_install(oc_text_lookup lookup, void *context);

/* Back to the built-in strings (before a catalog is closed). */
void oc_text_reset(void);

/* Number of strings currently taken from a catalog. */
unsigned long oc_text_installed(void);

/* 1 when candidate may replace builtin (same %s count, only %s and %%). */
int oc_text_compatible(const char *candidate, const char *builtin);

/*
 * Copies template to output (always NUL-terminated, truncated to capacity),
 * replacing the n-th %s with arguments[n] (a missing or NULL argument
 * becomes "") and %% with %. Returns the length written.
 */
size_t oc_text_fill(char *output, size_t capacity, const char *template_text,
    const char *const *arguments, unsigned int count);

/* oc_text_fill() of oc_text(id) with up to two arguments. */
const char *oc_text_format(char *output, size_t capacity, unsigned long id,
    const char *first, const char *second);

/* Decimal digits of value (buffer of at least 12 bytes). */
const char *oc_text_number(char *buffer, unsigned long value);

/*
 * oc_text(id) converted from ISO-8859-1 to UTF-8 for text that travels
 * with Gateway (UTF-8) strings. Always NUL-terminated; truncates on a
 * character boundary.
 */
const char *oc_text_utf8(char *output, size_t capacity, unsigned long id);

/* Same conversion for arbitrary native text. */
size_t oc_text_latin1_to_utf8(char *output, size_t capacity, const char *input);

#endif
