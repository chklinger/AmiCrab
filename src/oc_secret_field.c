#include "openclaw/oc_secret_field.h"

#include <string.h>

void oc_secret_field_wipe(void *buffer, size_t length)
{
    /* Through a volatile pointer: the stores are never dropped as dead,
     * also when the buffer is not read again (#35). */
    volatile unsigned char *p;
    if (buffer == NULL) return;
    p = (volatile unsigned char *)buffer;
    while (length-- != 0U) *p++ = 0U;
}

void oc_secret_field_mask(char *output, size_t capacity, const char *hidden)
{
    size_t length;
    if (output == NULL || capacity == 0U) return;
    length = hidden != NULL ? strlen(hidden) : 0U;
    if (length >= capacity) length = capacity - 1U;
    memset(output, OC_SECRET_FIELD_MASK, length);
    output[length] = '\0';
}

int oc_secret_field_masked(const char *shown, const char *hidden)
{
    size_t i;
    if (shown == NULL || hidden == NULL) return 0;
    for (i = 0U; hidden[i] != '\0'; i++)
        if (shown[i] != OC_SECRET_FIELD_MASK) return 0;
    return shown[i] == '\0';
}

/* 1 when shown[0..length) holds only mask characters, except at skip
 * (length or more: no exception), which must not be a NUL. */
static int masks_except(const char *shown, size_t length, size_t skip)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        if (i == skip) {
            if (shown[i] == '\0') return 0;
        } else if (shown[i] != OC_SECRET_FIELD_MASK) {
            return 0;
        }
    }
    return 1;
}

/* 1 when shown[0..length) holds no mask character and no NUL. */
static int no_masks(const char *shown, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++)
        if (shown[i] == '\0' || shown[i] == OC_SECRET_FIELD_MASK) return 0;
    return 1;
}

/*
 * One edit as a splice of hidden: the new text is hidden[0..keep) +
 * shown[keep..keep + count) + hidden[from..old_length). Every edit is one;
 * planned first, applied in place (no copy of the token on the stack: the
 * edit hook runs on input.device's small stack).
 */
typedef struct splice {
    size_t keep;
    size_t count;
    size_t from;
} splice;

/*
 * What a result that came without a known edit means (a paste, a clear,
 * an undo, text past the hook). Only what cannot be read two ways is
 * understood: an empty field, or the whole field replaced by text without
 * a mask character. Anything else fails closed: pasted text may itself
 * hold mask characters, so "**X*" from "abcd" may be X over c (abXd) or
 * "*X" over bc (a*Xd); kept characters cannot be told from pasted ones.
 */
static int plan_whole(size_t old_length, const char *shown, size_t shown_length, splice *plan)
{
    if (shown_length != 0U && !no_masks(shown, shown_length)) return 0;
    plan->keep = 0U;
    plan->count = shown_length;
    plan->from = old_length;
    return 1;
}

static int plan_edit(size_t old_length, const char *shown, size_t shown_length,
    size_t cursor, oc_secret_field_op op, splice *plan)
{
    size_t at;
    switch (op) {
    case OC_SECRET_FIELD_KEEP:
        if (shown_length == old_length && masks_except(shown, shown_length, shown_length)) {
            plan->keep = old_length;
            plan->count = 0U;
            plan->from = old_length;
            return 1;
        }
        break;
    case OC_SECRET_FIELD_INSERT:
        if (shown_length == old_length + 1U && cursor >= 1U && cursor <= shown_length) {
            at = cursor - 1U;
            if (!masks_except(shown, shown_length, at)) break;
            plan->keep = at;
            plan->count = 1U;
            plan->from = at;
            return 1;
        }
        break;
    case OC_SECRET_FIELD_REPLACE:
        if (cursor >= 1U && cursor <= shown_length) {
            at = cursor - 1U;
            if (!masks_except(shown, shown_length, at)) break;
            if ((shown_length == old_length && at < old_length) ||
                (shown_length == old_length + 1U && at == old_length)) {
                plan->keep = at;
                plan->count = 1U;
                plan->from = at < old_length ? at + 1U : old_length;
                return 1;
            }
        }
        break;
    case OC_SECRET_FIELD_DELETE:
        if (shown_length < old_length && cursor <= shown_length &&
            masks_except(shown, shown_length, shown_length)) {
            plan->keep = cursor;
            plan->count = 0U;
            plan->from = cursor + (old_length - shown_length);
            return 1;
        }
        break;
    case OC_SECRET_FIELD_OTHER:
        break;
    }
    return plan_whole(old_length, shown, shown_length, plan);
}

/* Applies a checked plan to hidden in place and wipes what it left. */
static void splice_apply(char *hidden, size_t old_length, const char *shown, const splice *plan)
{
    size_t tail;
    size_t new_length;
    tail = old_length - plan->from;
    new_length = plan->keep + plan->count + tail;
    memmove(hidden + plan->keep + plan->count, hidden + plan->from, tail);
    memcpy(hidden + plan->keep, shown + plan->keep, plan->count);
    hidden[new_length] = '\0';
    if (new_length < old_length)
        oc_secret_field_wipe(hidden + new_length + 1U, old_length - new_length);
}

/* The plan fits hidden's capacity and its own bounds. */
static int plan_fits(const splice *plan, size_t old_length, size_t shown_length, size_t capacity)
{
    if (plan->from > old_length || plan->keep > plan->from) return 0;
    if (plan->keep + plan->count + (old_length - plan->from) != shown_length) return 0;
    return shown_length < capacity;
}

int oc_secret_field_edit(char *hidden, size_t capacity, char *shown, size_t shown_length,
    size_t cursor, oc_secret_field_op op)
{
    splice plan;
    size_t old_length;
    if (hidden == NULL || shown == NULL || capacity == 0U) return 0;
    old_length = strlen(hidden);
    if (old_length >= capacity || shown_length >= capacity) return 0;
    if (!plan_edit(old_length, shown, shown_length, cursor, op, &plan) ||
        !plan_fits(&plan, old_length, shown_length, capacity))
        return 0;
    splice_apply(hidden, old_length, shown, &plan);
    /* The typed or pasted characters leave the gadget's work buffer. */
    memset(shown, OC_SECRET_FIELD_MASK, shown_length);
    shown[shown_length] = '\0';
    return 1;
}

int oc_secret_field_sync(char *hidden, size_t capacity, const char *shown)
{
    splice plan;
    size_t old_length;
    size_t shown_length;
    if (hidden == NULL || capacity == 0U) return 0;
    if (shown == NULL) shown = "";
    if (oc_secret_field_masked(shown, hidden)) return 0;
    old_length = strlen(hidden);
    shown_length = strlen(shown);
    if (old_length < capacity && shown_length < capacity &&
        plan_whole(old_length, shown, shown_length, &plan) &&
        plan_fits(&plan, old_length, shown_length, capacity)) {
        splice_apply(hidden, old_length, shown, &plan);
        return 1;
    }
    oc_secret_field_wipe(hidden, capacity);
    return 2;
}
