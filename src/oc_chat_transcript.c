#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_text.h"

/* Bounded copy that always terminates (the window's copy_text). */
static void copy_bounded(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

/* Gateway UTF-8 of a history page becomes the Amiga charset. */
static int convert_history_text(const char *input, char *output, size_t capacity)
{
    return oc_utf8_to_amiga(input, output, capacity, NULL);
}

void oc_ct_init(oc_chat_transcript *ct)
{
    oc_history_init(&ct->history);
    ct->local = NULL;
    ct->local_length = 0U;
    ct->local_capacity = 0U;
    ct->older_loading = 0;
    ct->older_failed = 0;
    ct->history_blocked = 0;
    ct->paged_written = 0;
    ct->live_visible = 0;
    ct->live_prefix_length = 0U;
    ct->marker[0] = '\0';
    copy_bounded(ct->no_messages, sizeof(ct->no_messages) - 2U, oc_text(MSG_NO_MESSAGES));
    strcat(ct->no_messages, "\n\n");
}

int oc_ct_older_possible(const oc_chat_transcript *ct)
{
    return ct->history.pages != 0U && ct->history.has_more && !ct->older_loading &&
        !ct->older_failed && !ct->history_blocked;
}

unsigned long oc_ct_older_begin(oc_chat_transcript *ct)
{
    ct->older_loading = 1;
    return ct->history.next_offset;
}

void oc_ct_older_end(oc_chat_transcript *ct, int ok)
{
    ct->older_loading = 0;
    if (!ok) ct->older_failed = 1;
}

void oc_ct_reader_moved(oc_chat_transcript *ct, unsigned long first)
{
    if (first != 0UL) ct->older_failed = 0;
}

unsigned long oc_ct_known_newest(const oc_chat_transcript *ct)
{
    return ct->history.pages != 0U ? ct->history.newest_seq : 0UL;
}

void oc_ct_free(oc_chat_transcript *ct)
{
    oc_history_free(&ct->history);
    free(ct->local);
    ct->local = NULL;
    ct->local_length = 0U;
    ct->local_capacity = 0U;
    ct->live_visible = 0;
}

int oc_ct_local_append(oc_chat_transcript *ct, const char *text, size_t length)
{
    if (ct->local_length + length + 1U > ct->local_capacity) {
        size_t capacity;
        char *grown;
        capacity = ct->local_capacity != 0U ? ct->local_capacity : OC_CT_LOCAL_INITIAL;
        while (capacity < ct->local_length + length + 1U) capacity *= 2U;
        grown = (char *)realloc(ct->local, capacity);
        if (grown == NULL) return 0;
        ct->local = grown;
        ct->local_capacity = capacity;
    }
    memcpy(ct->local + ct->local_length, text, length);
    ct->local_length += length;
    ct->local[ct->local_length] = '\0';
    return 1;
}

void oc_ct_local_truncate(oc_chat_transcript *ct, size_t length)
{
    if (ct->local == NULL || length > ct->local_length) return;
    ct->local_length = length;
    ct->local[length] = '\0';
}

void oc_ct_local_set(oc_chat_transcript *ct, const char *text)
{
    oc_ct_local_truncate(ct, 0U);
    (void)oc_ct_local_append(ct, text, strlen(text));
}

const char *oc_ct_local(const oc_chat_transcript *ct)
{
    return ct->local != NULL ? ct->local : "";
}

size_t oc_ct_local_length(const oc_chat_transcript *ct)
{
    return ct->local_length;
}

int oc_ct_append_entry(oc_chat_transcript *ct, const char *speaker, const char *text,
    size_t *entry_start)
{
    size_t start;
    start = ct->local_length;
    if (entry_start != NULL) *entry_start = start;
    if (!oc_ct_local_append(ct, speaker, strlen(speaker)) ||
        !oc_ct_local_append(ct, ":\n", 2U) ||
        !oc_ct_local_append(ct, text, strlen(text)) ||
        !oc_ct_local_append(ct, "\n\n", 2U)) {
        oc_ct_local_truncate(ct, start);
        return 0;
    }
    return 1;
}

void oc_ct_live_remove(oc_chat_transcript *ct)
{
    if (!ct->live_visible) return;
    oc_ct_local_truncate(ct, ct->live_prefix_length);
    ct->live_visible = 0;
}

void oc_ct_live_forget(oc_chat_transcript *ct)
{
    ct->live_visible = 0;
}

int oc_ct_live_add(oc_chat_transcript *ct, const char *native_text)
{
    const char *speaker;
    size_t start;
    size_t length;
    int ok;
    speaker = oc_text(MSG_SPEAKER_ASSISTANT_LIVE);
    start = ct->local_length;
    length = strlen(native_text);
    ok = oc_ct_local_append(ct, speaker, strlen(speaker)) &&
        oc_ct_local_append(ct, ":\n", 2U) && oc_ct_local_append(ct, native_text, length) &&
        ((length != 0U && native_text[length - 1U] == '\n') || oc_ct_local_append(ct, "\n", 1U));
    if (!ok) oc_ct_local_truncate(ct, start);
    ct->live_prefix_length = start;
    ct->live_visible = 1;
    return ok;
}

void oc_ct_reset_history(oc_chat_transcript *ct)
{
    oc_history_free(&ct->history);
    ct->older_loading = 0;
    ct->older_failed = 0;
    ct->history_blocked = 0;
    ct->paged_written = 0;
}

oc_history_result oc_ct_set_tail(oc_chat_transcript *ct, const oc_chat_history_page *page,
    const char *text)
{
    oc_history_result result;
    result = oc_history_set_tail(&ct->history, page, text, convert_history_text);
    if (result == OC_HISTORY_RESET) {
        ct->older_failed = 0;
        ct->history_blocked = 0;
        ct->paged_written = 0;
    }
    return result;
}

int oc_ct_prepend(oc_chat_transcript *ct, const oc_chat_history_page *page, const char *text)
{
    if (oc_history_prepend(&ct->history, page, text, convert_history_text) == OC_HISTORY_OK)
        return 1;
    ct->history_blocked = 1;
    return 0;
}

void oc_ct_settle_local(oc_chat_transcript *ct)
{
    ct->live_visible = 0;
    oc_ct_local_set(ct, ct->history.count == 0U && !ct->history.has_more ? ct->no_messages : "");
}

int oc_ct_tail_unchanged(const oc_chat_transcript *ct, oc_history_result result,
    size_t count_before, size_t bytes_before)
{
    return result == OC_HISTORY_OK && !ct->live_visible && count_before == ct->history.count &&
        bytes_before == oc_history_text_bytes(&ct->history);
}

int oc_ct_paged_complete(const oc_chat_transcript *ct)
{
    return !ct->paged_written && !ct->history.has_more && ct->history.pages >= 2U;
}

unsigned long oc_ct_marker_id(const oc_chat_transcript *ct)
{
    if (ct->history.pages == 0U) return 0UL;
    if (ct->history_blocked) return MSG_HISTORY_NO_MEMORY;
    if (!ct->history.has_more) return MSG_HISTORY_BEGIN;
    if (ct->older_loading) return MSG_HISTORY_LOADING;
    if (ct->older_failed) return MSG_HISTORY_FAILED;
    return MSG_HISTORY_MORE;
}

const char *oc_ct_marker(oc_chat_transcript *ct)
{
    unsigned long id;
    id = oc_ct_marker_id(ct);
    if (id == 0UL) return "";
    copy_bounded(ct->marker, sizeof(ct->marker) - 2U, oc_text(id));
    strcat(ct->marker, "\n\n");
    return ct->marker;
}

char *oc_ct_pending_block(const oc_chat_outbox *outbox, const char *session_key)
{
    unsigned int list[OC_CHAT_OUTBOX_CAPACITY];
    unsigned int count;
    unsigned int i;
    size_t size;
    size_t used;
    char *block;
    count = oc_chat_outbox_list(outbox, session_key, list, OC_CHAT_OUTBOX_CAPACITY);
    size = 1U;
    for (i = 0U; i < count; i++) {
        const oc_chat_outbox_entry *entry;
        entry = &outbox->entries[list[i]];
        if (entry->state == OC_CHAT_OUTBOX_QUEUED || entry->state == OC_CHAT_OUTBOX_HELD)
            size += 8U + strlen(oc_text(entry->state == OC_CHAT_OUTBOX_QUEUED
                ? MSG_SPEAKER_USER_QUEUED : MSG_SPEAKER_USER_HELD)) + strlen(entry->text);
    }
    if (size == 1U) return NULL;
    block = (char *)malloc(size);
    if (block == NULL) return NULL;
    used = 0U;
    block[0] = '\0';
    for (i = 0U; i < count; i++) {
        const oc_chat_outbox_entry *entry;
        const char *label;
        entry = &outbox->entries[list[i]];
        if (entry->state == OC_CHAT_OUTBOX_QUEUED) label = oc_text(MSG_SPEAKER_USER_QUEUED);
        else if (entry->state == OC_CHAT_OUTBOX_HELD) label = oc_text(MSG_SPEAKER_USER_HELD);
        else continue;
        strcpy(block + used, label);
        used += strlen(label);
        strcpy(block + used, ":\n");
        used += 2U;
        /* Latin-1 output never needs more bytes than its UTF-8 input. */
        if (!oc_utf8_to_amiga(entry->text, block + used, size - used - 3U, NULL))
            strcpy(block + used, "?");
        used += strlen(block + used);
        strcpy(block + used, "\n\n");
        used += 2U;
    }
    return block;
}

char *oc_ct_contents(oc_chat_transcript *ct, const oc_chat_outbox *outbox, const char *session_key)
{
    const char *marker;
    char *contents;
    char *pending;
    size_t size;
    marker = oc_ct_marker(ct);
    pending = oc_ct_pending_block(outbox, session_key);
    size = strlen(marker) + oc_history_text_bytes(&ct->history) + ct->local_length +
        (pending != NULL ? strlen(pending) : 0U) + 1U;
    contents = (char *)malloc(size);
    if (contents == NULL ||
        !oc_history_render(&ct->history, marker, oc_ct_local(ct), contents, size)) {
        free(contents);
        free(pending);
        return NULL;
    }
    if (pending != NULL) {
        strcat(contents, pending);
        free(pending);
    }
    return contents;
}
