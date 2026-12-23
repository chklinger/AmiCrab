#ifndef OPENCLAW_OC_CHARSET_H
#define OPENCLAW_OC_CHARSET_H

#include <stddef.h>

/* Convert Gateway UTF-8 to the single-byte character set used by AmigaOS. */
int oc_utf8_to_amiga(
    const char *input,
    char *output,
    size_t capacity,
    size_t *output_length);

/* Convert AmigaOS text input to UTF-8 before putting it on the wire. */
int oc_amiga_to_utf8(
    const char *input,
    char *output,
    size_t capacity,
    size_t *output_length);

#endif
