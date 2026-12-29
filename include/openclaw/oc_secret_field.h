#ifndef OPENCLAW_OC_SECRET_FIELD_H
#define OPENCLAW_OC_SECRET_FIELD_H

#include <stddef.h>

/*
 * A masked text field (1.0.20, #35): the gadget only ever shows one mask
 * character per character of the hidden text, which is kept apart. Every
 * edit of the gadget is applied to the hidden text from the gadget's
 * planned result, then the result is masked again. Pure, host-tested; the
 * string gadget edit hook lives in openclaw_prefs.c.
 *
 * Fail closed: a typed character, a delete and Return are applied at the
 * position Intuition reports; any other result (paste, undo, text that
 * reached the gadget past the hook) is understood only when it cannot be
 * read two ways: an empty field, or the whole field replaced by text
 * without a mask character. Pasted text may hold mask characters itself,
 * so a partial paste is refused (edit) or empties the field (sync).
 *
 * No function here keeps a copy of the text: edits are planned first and
 * then applied in place, so the edit hook needs only a few words of
 * input.device's stack. hidden is shared between that hook (input.device's
 * task) and the window's task; the window's task only touches it while
 * holding off task switches (openclaw_prefs.c, token_lock).
 */

#define OC_SECRET_FIELD_MASK '*'

typedef enum oc_secret_field_op {
    /* No change of the text intended (cursor, Return, no-op). */
    OC_SECRET_FIELD_KEEP,
    /* One character typed at BufferPos - 1 (insert mode). */
    OC_SECRET_FIELD_INSERT,
    /* One character typed over BufferPos - 1 (replace mode). */
    OC_SECRET_FIELD_REPLACE,
    /* A run deleted starting at the cursor after the edit. */
    OC_SECRET_FIELD_DELETE,
    /* Anything else (clear, undo, paste): read from the result. */
    OC_SECRET_FIELD_OTHER
} oc_secret_field_op;

/* Clears length bytes in a way the compiler cannot drop as dead stores. */
void oc_secret_field_wipe(void *buffer, size_t length);

/* Fills output with one mask character per character of hidden. */
void oc_secret_field_mask(char *output, size_t capacity, const char *hidden);

/* 1 when shown is exactly the mask of hidden. */
int oc_secret_field_masked(const char *shown, const char *hidden);

/*
 * Applies one edit to hidden (capacity bytes, NUL-terminated). shown holds
 * the gadget's planned result of shown_length characters with room for one
 * more byte; cursor is the cursor after the edit. On success shown is
 * masked (and terminated) and 1 is returned; 0 refuses the edit and leaves
 * hidden and shown as they were.
 */
int oc_secret_field_edit(char *hidden, size_t capacity, char *shown, size_t shown_length,
    size_t cursor, oc_secret_field_op op);

/*
 * Brings hidden in line with text a gadget shows that did not come through
 * the edit hook. Returns 0 when shown already is its mask; 1 when hidden was
 * updated from shown (shown empty, or wholly without mask characters); 2
 * when the two cannot be told apart and hidden was wiped (all capacity
 * bytes): the caller empties the field, including the gadget's buffer that
 * held shown, and shows the mask again.
 */
int oc_secret_field_sync(char *hidden, size_t capacity, const char *shown);

#endif
