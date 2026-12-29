#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_code.h"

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

/*
 * The line a picture shows after its message text: with its preview the
 * figure (marker and "[Screenshot]"), else the mark alone. Returns its
 * length (without a line end); output holds OC_CT_PICTURE_LINE_CAPACITY.
 */
static size_t picture_line_as(char *output, unsigned long thumb_id, unsigned int thumb_height,
    unsigned long label)
{
    size_t used;
    used = oc_figure_format(output, OC_CT_PICTURE_LINE_CAPACITY, thumb_id, thumb_height);
    copy_bounded(output + used, OC_CT_PICTURE_LINE_CAPACITY - used, oc_text(label));
    return strlen(output);
}

static size_t picture_line(char *output, unsigned long thumb_id, unsigned int thumb_height)
{
    return picture_line_as(output, thumb_id, thumb_height, MSG_SHOT_MARK);
}

/* A file's line: "[File: <label>]" (no figure, nothing to draw). */
static size_t file_line(char *output, const char *label)
{
    if (oc_text_format(output, OC_CT_PICTURE_LINE_CAPACITY, MSG_FILE_MARK,
            label != NULL ? label : "", NULL) == NULL)
        copy_bounded(output, OC_CT_PICTURE_LINE_CAPACITY, label != NULL ? label : "");
    /* A name never forms a figure marker. */
    (void)oc_figure_scrub(output);
    return strlen(output);
}

/* The picture line of a shown message: its preview when the chat has it. */
static size_t thumb_line(char *output, oc_chat_thumbs *thumbs, unsigned long id,
    const char *session_key)
{
    const oc_chat_thumb *thumb;
    thumb = thumbs != NULL ? oc_chat_thumbs_find(thumbs, id, session_key) : NULL;
    if (thumb == NULL) return picture_line(output, 0UL, 0U);
    oc_chat_thumbs_touch(thumbs, id);
    return picture_line(output, thumb->id, thumb->height);
}

/* Bytes local[from..] that came from text are never a figure marker. */
static void scrub_local(oc_chat_transcript *ct, size_t from)
{
    if (ct->local != NULL && from < ct->local_length) (void)oc_figure_scrub(ct->local + from);
}

int oc_ct_append_own(oc_chat_transcript *ct, const char *speaker, const char *text,
    int picture)
{
    return oc_ct_append_own_figure(ct, speaker, text, picture, 0UL, 0U);
}

int oc_ct_append_own_figure(oc_chat_transcript *ct, const char *speaker, const char *text,
    int picture, unsigned long thumb_id, unsigned int thumb_height)
{
    return oc_ct_append_own_figures(ct, speaker, text, picture ? 1U : 0U, &thumb_id, &thumb_height);
}

int oc_ct_append_own_figures(oc_chat_transcript *ct, const char *speaker, const char *text,
    unsigned int count, const unsigned long *thumb_ids, const unsigned int *thumb_heights)
{
    return oc_ct_append_own_items(ct, speaker, text, count, thumb_ids, thumb_heights, NULL);
}

/*
 * Since #122 an own message may be written (and a notice appended) while
 * the chat's reply is still live. The live entry must stay the last local
 * entry, because oc_ct_live_remove cuts the entries at its start: it is
 * lifted off before the new entry and put back after it. 0 when memory is
 * short for the copy (nothing changes).
 */
static int live_lift(oc_chat_transcript *ct, char **saved)
{
    size_t length;
    *saved = NULL;
    if (!ct->live_visible || ct->local == NULL || ct->live_prefix_length > ct->local_length) return 1;
    length = ct->local_length - ct->live_prefix_length;
    *saved = (char *)malloc(length + 1U);
    if (*saved == NULL) return 0;
    memcpy(*saved, ct->local + ct->live_prefix_length, length);
    (*saved)[length] = '\0';
    oc_ct_local_truncate(ct, ct->live_prefix_length);
    return 1;
}

static void live_put_back(oc_chat_transcript *ct, char *saved)
{
    if (saved == NULL) return;
    ct->live_prefix_length = ct->local_length;
    /* Short of memory: it still counts as shown, as in oc_ct_live_add. */
    if (!oc_ct_local_append(ct, saved, strlen(saved))) oc_ct_local_truncate(ct, ct->live_prefix_length);
    free(saved);
}

static int append_own_items(oc_chat_transcript *ct, const char *speaker, const char *text,
    unsigned int count, const unsigned long *thumb_ids, const unsigned int *thumb_heights,
    const char *const *labels);
static int append_entry(oc_chat_transcript *ct, const char *speaker, const char *text,
    size_t *entry_start);

int oc_ct_append_own_items(oc_chat_transcript *ct, const char *speaker, const char *text,
    unsigned int count, const unsigned long *thumb_ids, const unsigned int *thumb_heights,
    const char *const *labels)
{
    char *saved;
    int ok;
    if (!live_lift(ct, &saved)) return 0;
    ok = append_own_items(ct, speaker, text, count, thumb_ids, thumb_heights, labels);
    live_put_back(ct, saved);
    return ok;
}

int oc_ct_append_entry(oc_chat_transcript *ct, const char *speaker, const char *text,
    size_t *entry_start)
{
    char *saved;
    int ok;
    if (!live_lift(ct, &saved)) return 0;
    ok = append_entry(ct, speaker, text, entry_start);
    live_put_back(ct, saved);
    return ok;
}

static int append_own_items(oc_chat_transcript *ct, const char *speaker, const char *text,
    unsigned int count, const unsigned long *thumb_ids, const unsigned int *thumb_heights,
    const char *const *labels)
{
    char line[OC_CT_PICTURE_LINE_CAPACITY];
    size_t start;
    size_t body;
    size_t length;
    unsigned int i;
    if (count == 0U) return append_entry(ct, speaker, text, NULL);
    if (count > OC_CT_PICTURES_MAX || thumb_ids == NULL || thumb_heights == NULL) return 0;
    start = ct->local_length;
    if (!oc_ct_local_append(ct, speaker, strlen(speaker)) || !oc_ct_local_append(ct, ":\n", 2U))
        goto failed;
    body = ct->local_length;
    if (!oc_ct_local_append(ct, text, strlen(text))) goto failed;
    scrub_local(ct, body);
    if (text[0] != '\0' && !oc_ct_local_append(ct, "\n", 1U)) goto failed;
    for (i = 0U; i < count; i++) {
        /* One line per attachment, in the order they were sent. */
        length = labels != NULL && labels[i] != NULL ? file_line(line, labels[i])
                                                     : picture_line(line, thumb_ids[i], thumb_heights[i]);
        if ((i != 0U && !oc_ct_local_append(ct, "\n", 1U)) || !oc_ct_local_append(ct, line, length))
            goto failed;
    }
    if (!oc_ct_local_append(ct, "\n\n", 2U)) goto failed;
    return 1;
failed:
    oc_ct_local_truncate(ct, start);
    return 0;
}

static int append_entry(oc_chat_transcript *ct, const char *speaker, const char *text,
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
    scrub_local(ct, start);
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
    else scrub_local(ct, start);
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
    return oc_ct_pending_block_with(outbox, session_key, NULL);
}

char *oc_ct_pending_block_with(const oc_chat_outbox *outbox, const char *session_key,
    oc_chat_thumbs *thumbs)
{
    return oc_ct_pending_block_pictures(outbox, session_key, thumbs, NULL);
}

/* The picture ids of a message's attachment (see
 * oc_ct_pending_block_pictures); how many. */
/* "You (waiting)", "You (not sent, on hold)", or for a message restored
 * as maybe written "You (not confirmed)" (#122). */
static const char *pending_label(const oc_chat_outbox_entry *entry)
{
    if (entry->state == OC_CHAT_OUTBOX_QUEUED) return oc_text(MSG_SPEAKER_USER_QUEUED);
    return oc_text(entry->maybe_written ? MSG_SPEAKER_USER_UNCONFIRMED : MSG_SPEAKER_USER_HELD);
}

static unsigned int message_pictures(const oc_chat_attach *attach, unsigned long attachment,
    unsigned long ids[OC_CT_PICTURES_MAX])
{
    const oc_chat_attach_item *items[OC_CT_PICTURES_MAX];
    unsigned int count;
    unsigned int i;
    if (attachment == 0UL) return 0U;
    if (attach == NULL) {
        ids[0] = attachment;
        return 1U;
    }
    count = oc_chat_attach_group(attach, attachment, items, OC_CT_PICTURES_MAX);
    if (count > OC_CT_PICTURES_MAX) count = OC_CT_PICTURES_MAX;
    for (i = 0U; i < count; i++) ids[i] = items[i]->id;
    /* A group whose pictures are gone still shows that it had one. */
    if (count == 0U) {
        ids[0] = 0UL;
        count = 1U;
    }
    return count;
}

char *oc_ct_pending_block_pictures(const oc_chat_outbox *outbox, const char *session_key,
    oc_chat_thumbs *thumbs, const oc_chat_attach *attach)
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
            size += 8U + strlen(pending_label(entry)) + strlen(entry->text) +
                (entry->attachment != 0UL
                    ? OC_CT_PICTURES_MAX * (OC_CT_PICTURE_LINE_CAPACITY + 1U) : 0U);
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
        if (entry->state != OC_CHAT_OUTBOX_QUEUED && entry->state != OC_CHAT_OUTBOX_HELD) continue;
        label = pending_label(entry);
        strcpy(block + used, label);
        used += strlen(label);
        strcpy(block + used, ":\n");
        used += 2U;
        /* Latin-1 output never needs more bytes than its UTF-8 input. */
        if (!oc_utf8_to_amiga(entry->text, block + used, size - used - 3U -
                (entry->attachment != 0UL
                    ? OC_CT_PICTURES_MAX * (OC_CT_PICTURE_LINE_CAPACITY + 1U) : 0U), NULL))
            strcpy(block + used, "?");
        if (entry->attachment != 0UL) {
            char line[OC_CT_PICTURE_LINE_CAPACITY];
            unsigned long ids[OC_CT_PICTURES_MAX];
            unsigned int pictures;
            unsigned int k;
            pictures = message_pictures(attach, entry->attachment, ids);
            for (k = 0U; k < pictures; k++) {
                const oc_chat_attach_item *item;
                item = attach != NULL ? oc_chat_attach_find(attach, ids[k]) : NULL;
                if (item != NULL && item->kind == OC_CHAT_ATTACH_FILE) (void)file_line(line, item->label);
                else (void)thumb_line(line, thumbs, ids[k], session_key);
                if (block[used] != '\0') strcat(block + used, "\n");
                strcat(block + used, line);
            }
        }
        used += strlen(block + used);
        strcpy(block + used, "\n\n");
        used += 2U;
    }
    return block;
}

/* The history's picture lines: the preview matched to the message, else
 * the plain mark of its images. */
typedef struct decorate_context {
    oc_chat_thumbs *thumbs;
    const char *session_key;
} decorate_context;

/* Picture `index` of a history item: its preview, a picture that can
 * still be loaded, or the plain mark. Returns the line's length. */
static size_t item_picture_line(decorate_context *context, const oc_history_item *item,
    unsigned int index, char *line)
{
    const oc_chat_thumb *thumb;
    size_t used;
    thumb = context->thumbs != NULL
        ? oc_chat_thumbs_for_item_at(context->thumbs, context->session_key, item, index) : NULL;
    if (thumb != NULL) {
        oc_chat_thumbs_touch(context->thumbs, thumb->id);
        /* A loaded picture may be anyone's: it keeps the history's label. */
        return picture_line_as(line, thumb->id, thumb->height,
            thumb->by_ref ? MSG_HISTORY_IMAGE : MSG_SHOT_MARK);
    }
    /* A picture that can still be loaded carries its seq and index. */
    used = context->thumbs != NULL &&
            oc_chat_thumbs_wants_at(context->thumbs, context->session_key, item, index)
        ? oc_figure_format_pending_at(line, OC_CT_PICTURE_LINE_CAPACITY, item->seq, index) : 0U;
    copy_bounded(line + used, OC_CT_PICTURE_LINE_CAPACITY - used, oc_text(MSG_HISTORY_IMAGE));
    return strlen(line);
}

static size_t decorate_item(void *user, const oc_history_item *item, char *output,
    size_t capacity)
{
    decorate_context *context;
    char line[OC_CT_PICTURE_LINE_CAPACITY];
    char number[12];
    unsigned int shown;
    unsigned int i;
    size_t length;
    size_t used;
    context = (decorate_context *)user;
    used = 0U;
    output[0] = '\0';
    /* Every picture on a line of its own, in the message's order. */
    shown = item->images < OC_CHAT_MEDIA_PER_MESSAGE ? item->images : OC_CHAT_MEDIA_PER_MESSAGE;
    for (i = 0U; i <= shown; i++) {
        if (i < shown) {
            length = item_picture_line(context, item, i, line);
        } else if (item->images > shown) {
            (void)oc_text_number(number, (unsigned long)(item->images - shown));
            if (!oc_text_format(line, sizeof(line), MSG_HISTORY_IMAGES, number, NULL))
                copy_bounded(line, sizeof(line), oc_text(MSG_HISTORY_IMAGE));
            length = strlen(line);
        } else {
            break;
        }
        if (used + length + 2U > capacity) return capacity;
        memcpy(output + used, line, length);
        used += length;
        output[used++] = '\n';
        output[used] = '\0';
    }
    return used;
}

/* "notes" + "---<id>.txt" -> "notes.txt"; "notes.txt---1-0" -> "notes.txt". */
static size_t media_name(const char *ref, size_t length, char *output, size_t capacity)
{
    const char *sep;
    const char *dot;
    size_t base;
    size_t used;
    size_t i;
    sep = NULL;
    for (i = 0U; i + 2U < length; i++)
        if (ref[i] == '-' && ref[i + 1U] == '-' && ref[i + 2U] == '-') {
            sep = ref + i;
            break;
        }
    base = sep != NULL ? (size_t)(sep - ref) : length;
    if (base == 0U || base >= capacity) return 0U;
    memcpy(output, ref, base);
    used = base;
    /* The stored name keeps the extension after the id. */
    if (sep != NULL && memchr(ref, '.', base) == NULL) {
        dot = NULL;
        for (i = (size_t)(sep - ref); i < length; i++)
            if (ref[i] == '.') dot = ref + i;
        if (dot != NULL && used + (size_t)(ref + length - dot) < capacity) {
            memcpy(output + used, dot, (size_t)(ref + length - dot));
            used += (size_t)(ref + length - dot);
        }
    }
    output[used] = '\0';
    return used;
}

/* First occurrence of needle in [from, end), or NULL. */
static const char *find_in_span(const char *from, const char *end, const char *needle,
    size_t needle_length)
{
    const char *at;
    if (needle_length == 0U || (size_t)(end - from) < needle_length) return NULL;
    for (at = from; (size_t)(end - at) >= needle_length; at++)
        if (*at == *needle && memcmp(at, needle, needle_length) == 0) return at;
    return NULL;
}

/*
 * One pass over the text (review A-34): the cheap line prefix is checked
 * before the reference is searched, the search stays inside the line, and
 * shortened lines are compacted by a write position instead of moving the
 * whole rest of the text once per rewritten line.
 */
unsigned int oc_ct_media_lines(char *text)
{
    static const char head[] = "[media attached";
    static const char inbound[] = "media://inbound/";
    char *line;
    char *out;
    unsigned int rewritten;
    rewritten = 0U;
    if (text == NULL) return 0U;
    out = text;
    for (line = text; *line != '\0';) {
        char *end;
        const char *ref;
        size_t length;
        size_t kept;
        int newline;
        int replaced;
        replaced = 0;
        end = strchr(line, '\n');
        if (end == NULL) end = line + strlen(line);
        newline = *end == '\n';
        length = (size_t)(end - line);
        kept = length;
        ref = NULL;
        if (length > sizeof(head) && line[length - 1U] == ']' &&
                strncmp(line, head, sizeof(head) - 1U) == 0)
            ref = find_in_span(line + sizeof(head) - 1U, end, inbound, sizeof(inbound) - 1U);
        if (ref != NULL) {
            char name[OC_CHAT_ATTACH_LABEL_CAPACITY];
            char shown[OC_CT_PICTURE_LINE_CAPACITY];
            const char *stop;
            size_t name_length;
            size_t shown_length;
            ref += sizeof(inbound) - 1U;
            for (stop = ref; stop < end && *stop != ' ' && *stop != ']'; stop++) {
            }
            name_length = media_name(ref, (size_t)(stop - ref), name, sizeof(name));
            if (name_length != 0U) {
                shown_length = file_line(shown, name);
                /* Only ever shorter: written at out <= line, never past end. */
                if (shown_length != 0U && shown_length <= length) {
                    memcpy(out, shown, shown_length);
                    kept = shown_length;
                    replaced = 1;
                    rewritten++;
                }
            }
        }
        /* An unchanged line moves down to out (no-op before any rewrite). */
        if (!replaced && out != line) memmove(out, line, length);
        out += kept;
        if (newline) *out++ = '\n';
        line = newline ? end + 1 : end;
    }
    *out = '\0';
    return rewritten;
}

char *oc_ct_contents(oc_chat_transcript *ct, const oc_chat_outbox *outbox, const char *session_key,
    oc_chat_thumbs *thumbs)
{
    return oc_ct_contents_with(ct, outbox, session_key, thumbs, NULL);
}

char *oc_ct_contents_with(oc_chat_transcript *ct, const oc_chat_outbox *outbox,
    const char *session_key, oc_chat_thumbs *thumbs, const oc_chat_attach *attach)
{
    const char *marker;
    char *contents;
    char *pending;
    size_t size;
    decorate_context context;
    marker = oc_ct_marker(ct);
    /* What this text names counts as shown from now on. */
    if (thumbs != NULL) {
        const char *line;
        oc_chat_thumbs_building(thumbs);
        /* The own entries' pictures are named by the local text. */
        for (line = oc_ct_local(ct); *line != '\0';) {
            const char *end;
            unsigned long id;
            end = strchr(line, '\n');
            if (end == NULL) end = line + strlen(line);
            if (*line == OC_FIGURE_BEGIN && oc_figure_parse(line, (size_t)(end - line), &id, NULL, NULL))
                oc_chat_thumbs_touch(thumbs, id);
            line = *end != '\0' ? end + 1 : end;
        }
    }
    pending = oc_ct_pending_block_pictures(outbox, session_key, thumbs, attach);
    size = strlen(marker) + oc_history_text_bytes(&ct->history) + ct->local_length +
        oc_history_image_items(&ct->history) * 2U +
        oc_history_image_lines(&ct->history, OC_CHAT_MEDIA_PER_MESSAGE) *
            (OC_CT_PICTURE_LINE_CAPACITY + 1U) +
        (pending != NULL ? strlen(pending) : 0U) + 1U;
    context.thumbs = thumbs;
    context.session_key = session_key;
    contents = (char *)malloc(size);
    if (contents == NULL ||
        !oc_history_render_decorated(&ct->history, marker, oc_ct_local(ct), decorate_item, &context,
            OC_CT_ITEM_PICTURE_LINES * (OC_CT_PICTURE_LINE_CAPACITY + 1U), contents, size)) {
        free(contents);
        free(pending);
        return NULL;
    }
    if (pending != NULL) {
        strcat(contents, pending);
        free(pending);
    }
    (void)oc_ct_media_lines(contents);
    /* Fenced code blocks become marked lines without their fences
     * (oc_transcript_code.h); short of memory they stay plain text. */
    return oc_code_render_owned(contents);
}
