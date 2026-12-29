#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_history.h"

void oc_history_init(oc_history_doc *doc)
{
    if (doc != NULL) memset(doc, 0, sizeof(*doc));
}

static void free_items(oc_history_item *items, size_t count)
{
    size_t i;
    for (i = 0U; i < count; i++) free(items[i].text);
}

void oc_history_free(oc_history_doc *doc)
{
    if (doc == NULL) return;
    if (doc->items != NULL) {
        free_items(doc->items, doc->count);
        free(doc->items);
    }
    oc_history_init(doc);
}

const char *oc_history_item_media(const oc_history_item *item, unsigned int index)
{
    if (item == NULL || item->media == NULL || item->message_id[0] == '\0') return "";
    return oc_chat_media_at(item->media, item->media_count, index);
}

static int keep_older(const oc_history_doc *doc, unsigned long seq)
{
    return seq == 0UL || doc->oldest_seq == 0UL || seq < doc->oldest_seq;
}

/*
 * Copies the page's entries (only those an optional filter keeps) into a new
 * item array with room for `before` existing items in front. On failure
 * nothing stays allocated.
 */
static oc_history_result build_items(
    const oc_history_doc *filter_doc,
    const oc_chat_history_page *page,
    const char *text,
    oc_history_convert convert,
    size_t before,
    oc_history_item **items_out,
    size_t *count_out,
    size_t *bytes_out)
{
    oc_history_item *items;
    size_t count;
    size_t bytes;
    unsigned int i;
    *items_out = NULL;
    *count_out = 0U;
    *bytes_out = 0U;
    items = (oc_history_item *)malloc((before + page->count + 1U) * sizeof(*items));
    if (items == NULL) return OC_HISTORY_NO_MEMORY;
    count = 0U;
    bytes = 0U;
    for (i = 0U; i < page->count; i++) {
        const oc_chat_history_entry *entry;
        char *copy;
        entry = &page->entries[i];
        if (filter_doc != NULL && !keep_older(filter_doc, entry->seq)) continue;
        /* The text, then its media list (both freed with the text). */
        copy = (char *)malloc(entry->length + 1U + entry->media_bytes);
        if (copy == NULL) {
            free_items(items + before, count);
            free(items);
            return OC_HISTORY_NO_MEMORY;
        }
        memcpy(copy, text + entry->offset, entry->length);
        copy[entry->length] = '\0';
        if (convert != NULL) {
            char *converted;
            converted = (char *)malloc(entry->length + 1U + entry->media_bytes);
            if (converted == NULL || !convert(copy, converted, entry->length + 1U)) {
                free(converted);
                free(copy);
                free_items(items + before, count);
                free(items);
                return OC_HISTORY_NO_MEMORY;
            }
            free(copy);
            copy = converted;
        }
        items[before + count].seq = entry->seq;
        items[before + count].user = entry->user;
        items[before + count].images = entry->images;
        items[before + count].image_width = entry->image_width;
        items[before + count].image_height = entry->image_height;
        items[before + count].has_key = entry->has_key;
        memcpy(items[before + count].key, entry->key, sizeof(entry->key));
        items[before + count].media = NULL;
        items[before + count].media_count = 0U;
        if (entry->media_count != 0U && entry->media_bytes != 0U &&
            entry->media_offset + entry->media_bytes <= page->media_used) {
            memcpy(copy + entry->length + 1U, page->media + entry->media_offset, entry->media_bytes);
            items[before + count].media = copy + entry->length + 1U;
            items[before + count].media_count = entry->media_count;
        }
        memcpy(items[before + count].message_id, entry->message_id, sizeof(entry->message_id));
        if (items[before + count].media == NULL) items[before + count].message_id[0] = '\0';
        items[before + count].text = copy;
        items[before + count].length = strlen(copy);
        bytes += items[before + count].length;
        count++;
    }
    *items_out = items;
    *count_out = count;
    *bytes_out = bytes;
    return OC_HISTORY_OK;
}

static void adopt_paging(oc_history_doc *doc, const oc_chat_history_page *page)
{
    doc->has_more = page->has_more;
    doc->next_offset = page->has_more ? page->next_offset : 0UL;
}

oc_history_result oc_history_set_tail(
    oc_history_doc *doc,
    const oc_chat_history_page *page,
    const char *text,
    oc_history_convert convert)
{
    oc_history_item *items;
    size_t added;
    size_t bytes;
    size_t keep;
    size_t i;
    int reset;
    oc_history_result result;
    if (doc == NULL || page == NULL || (page->count != 0U && text == NULL)) return OC_HISTORY_INVALID;
    reset = doc->pages == 0U || doc->newest_seq == 0UL || page->oldest_seq == 0UL ||
        page->oldest_seq > doc->newest_seq + 1UL;
    keep = 0U;
    if (!reset) {
        keep = doc->count;
        while (keep != 0U && (doc->items[keep - 1U].seq == 0UL ||
                doc->items[keep - 1U].seq >= page->oldest_seq))
            keep--;
    }
    result = build_items(NULL, page, text, convert, keep, &items, &added, &bytes);
    if (result != OC_HISTORY_OK) return result;
    for (i = 0U; i < keep; i++) items[i] = doc->items[i];
    if (doc->items != NULL) {
        free_items(doc->items + keep, doc->count - keep);
        free(doc->items);
    }
    doc->items = items;
    doc->capacity = keep + page->count + 1U;
    doc->count = keep + added;
    doc->text_bytes = bytes;
    for (i = 0U; i < keep; i++) doc->text_bytes += items[i].length;
    if (reset) {
        result = doc->pages != 0U ? OC_HISTORY_RESET : OC_HISTORY_OK;
        doc->pages = 1U;
        doc->oldest_seq = page->oldest_seq;
        doc->newest_seq = page->newest_seq;
        doc->total_messages = page->total_messages;
        adopt_paging(doc, page);
        return result;
    }
    if (page->oldest_seq <= doc->oldest_seq) {
        /* The fresh page reaches at least as far back as everything loaded. */
        doc->oldest_seq = page->oldest_seq;
        adopt_paging(doc, page);
    } else if (doc->has_more && page->total_messages != 0UL &&
            page->total_messages + 1UL > doc->oldest_seq) {
        /* New messages moved the tail; the Gateway derives offsets as
         * totalMessages - oldestSeq + 1, so the next older page stays put. */
        doc->next_offset = page->total_messages - doc->oldest_seq + 1UL;
    }
    if (page->newest_seq > doc->newest_seq) doc->newest_seq = page->newest_seq;
    if (page->total_messages != 0UL) doc->total_messages = page->total_messages;
    return OC_HISTORY_OK;
}

oc_history_result oc_history_prepend(
    oc_history_doc *doc,
    const oc_chat_history_page *page,
    const char *text,
    oc_history_convert convert)
{
    oc_history_item *items;
    size_t added;
    size_t bytes;
    size_t i;
    oc_history_result result;
    if (doc == NULL || page == NULL || (page->count != 0U && text == NULL)) return OC_HISTORY_INVALID;
    result = build_items(doc, page, text, convert, 0U, &items, &added, &bytes);
    if (result != OC_HISTORY_OK) return result;
    if (doc->count != 0U) {
        oc_history_item *grown;
        grown = (oc_history_item *)realloc(items, (added + doc->count + 1U) * sizeof(*items));
        if (grown == NULL) {
            free_items(items, added);
            free(items);
            return OC_HISTORY_NO_MEMORY;
        }
        items = grown;
        for (i = 0U; i < doc->count; i++) items[added + i] = doc->items[i];
    }
    free(doc->items);
    doc->items = items;
    doc->count += added;
    doc->capacity = doc->count + 1U;
    doc->text_bytes += bytes;
    doc->pages++;
    if (page->oldest_seq != 0UL && (doc->oldest_seq == 0UL || page->oldest_seq < doc->oldest_seq))
        doc->oldest_seq = page->oldest_seq;
    if (page->newest_seq > doc->newest_seq && doc->newest_seq == 0UL) doc->newest_seq = page->newest_seq;
    adopt_paging(doc, page);
    return OC_HISTORY_OK;
}

void oc_history_live_init(oc_history_live *live, unsigned long known_newest_seq)
{
    if (live == NULL) return;
    memset(live, 0, sizeof(*live));
    live->known_newest_seq = known_newest_seq;
    /* The Gateway numbers a connection's events from 1 after hello-ok. */
    live->has_sequence = 1;
}

oc_history_live_action oc_history_live_feed(
    oc_history_live *live,
    oc_result decoded,
    const oc_chat_signal *signal)
{
    if (live == NULL) return OC_HISTORY_LIVE_IGNORE;
    if ((decoded != OC_OK && decoded != OC_BUFFER_TOO_SMALL) || signal == NULL) {
        if (decoded == OC_BUFFER_TOO_SMALL) oc_history_live_lost(live);
        return decoded == OC_BUFFER_TOO_SMALL ? OC_HISTORY_LIVE_REFRESH : OC_HISTORY_LIVE_IGNORE;
    }
    /* An unreadable event's seq still counts, so it is no gap later. */
    if (signal->has_sequence) {
        if (live->has_sequence && signal->sequence > live->last_sequence + 1UL) {
            /* The Gateway drops events for slow clients but still counts them. */
            live->gaps++;
            live->refresh = 1;
        }
        if (!live->has_sequence || signal->sequence > live->last_sequence)
            live->last_sequence = signal->sequence;
        live->has_sequence = 1;
    }
    if (decoded == OC_BUFFER_TOO_SMALL) {
        /* An event too large to read may have been the message itself. */
        oc_history_live_lost(live);
        return OC_HISTORY_LIVE_REFRESH;
    }
    if (signal->kind == OC_CHAT_SIGNAL_MESSAGE) {
        if (signal->message_seq != 0UL && live->known_newest_seq != 0UL &&
                signal->message_seq <= live->known_newest_seq)
            return live->refresh ? OC_HISTORY_LIVE_REFRESH : OC_HISTORY_LIVE_IGNORE;
        live->refresh = 1;
    } else if (signal->kind == OC_CHAT_SIGNAL_RUN_END) {
        live->refresh = 1;
    } else if (signal->kind == OC_CHAT_SIGNAL_LIVE) {
        return OC_HISTORY_LIVE_TEXT;
    }
    return live->refresh ? OC_HISTORY_LIVE_REFRESH : OC_HISTORY_LIVE_IGNORE;
}

void oc_history_live_lost(oc_history_live *live)
{
    if (live == NULL) return;
    live->lost++;
    live->refresh = 1;
}

int oc_history_live_take_refresh(oc_history_live *live)
{
    int refresh;
    if (live == NULL) return 0;
    refresh = live->refresh;
    live->refresh = 0;
    return refresh;
}

void oc_history_live_merged(oc_history_live *live, unsigned long newest_seq)
{
    if (live != NULL && newest_seq > live->known_newest_seq) live->known_newest_seq = newest_seq;
}

size_t oc_history_text_bytes(const oc_history_doc *doc)
{
    return doc != NULL ? doc->text_bytes : 0U;
}

int oc_history_render(
    const oc_history_doc *doc,
    const char *prefix,
    const char *suffix,
    char *output,
    size_t capacity)
{
    size_t used;
    size_t length;
    size_t i;
    if (doc == NULL || output == NULL || capacity == 0U) return 0;
    if (prefix == NULL) prefix = "";
    if (suffix == NULL) suffix = "";
    used = 0U;
    length = strlen(prefix);
    if (length >= capacity) return 0;
    memcpy(output, prefix, length);
    used = length;
    for (i = 0U; i < doc->count; i++) {
        if (doc->items[i].length >= capacity - used) return 0;
        memcpy(output + used, doc->items[i].text, doc->items[i].length);
        used += doc->items[i].length;
    }
    length = strlen(suffix);
    if (length >= capacity - used) return 0;
    memcpy(output + used, suffix, length + 1U);
    return 1;
}

void oc_history_item_body(const oc_history_item *item, size_t *start, size_t *length)
{
    size_t begin;
    size_t end;
    *start = 0U;
    *length = 0U;
    if (item == NULL || item->text == NULL) return;
    begin = 0U;
    while (begin < item->length && item->text[begin] != '\n') begin++;
    if (begin < item->length) begin++;
    end = item->length;
    while (end > begin && item->text[end - 1U] == '\n') end--;
    *start = begin;
    *length = end - begin;
}

size_t oc_history_image_items(const oc_history_doc *doc)
{
    size_t i;
    size_t count;
    count = 0U;
    if (doc == NULL) return 0U;
    for (i = 0U; i < doc->count; i++)
        if (doc->items[i].images != 0U) count++;
    return count;
}

size_t oc_history_image_lines(const oc_history_doc *doc, unsigned int per_item)
{
    size_t i;
    size_t lines;
    lines = 0U;
    if (doc == NULL) return 0U;
    for (i = 0U; i < doc->count; i++) {
        unsigned int images;
        images = doc->items[i].images;
        if (images == 0U) continue;
        lines += images > per_item ? (size_t)per_item + 1U : (size_t)images;
    }
    return lines;
}

int oc_history_render_decorated(
    const oc_history_doc *doc,
    const char *prefix,
    const char *suffix,
    oc_history_decorate decorate,
    void *user,
    size_t decoration_max,
    char *output,
    size_t capacity)
{
    size_t used;
    size_t length;
    size_t i;
    if (decorate == NULL) return oc_history_render(doc, prefix, suffix, output, capacity);
    if (doc == NULL || output == NULL || capacity == 0U) return 0;
    if (prefix == NULL) prefix = "";
    if (suffix == NULL) suffix = "";
    length = strlen(prefix);
    if (length >= capacity) return 0;
    memcpy(output, prefix, length);
    used = length;
    for (i = 0U; i < doc->count; i++) {
        const oc_history_item *item;
        size_t keep;
        size_t room;
        size_t added;
        item = &doc->items[i];
        if (item->images == 0U) {
            if (item->length >= capacity - used) return 0;
            memcpy(output + used, item->text, item->length);
            used += item->length;
            continue;
        }
        /* The text up to its last line end, the decoration, the blank line. */
        keep = item->length;
        while (keep != 0U && item->text[keep - 1U] == '\n') keep--;
        if (keep + 2U >= capacity - used) return 0;
        memcpy(output + used, item->text, keep);
        used += keep;
        output[used++] = '\n';
        room = capacity - used;
        if (room > decoration_max + 1U) room = decoration_max + 1U;
        added = decorate(user, item, output + used, room);
        if (added >= room) return 0;
        used += added;
        if (used + 1U >= capacity) return 0;
        output[used++] = '\n';
    }
    length = strlen(suffix);
    if (length >= capacity - used) return 0;
    memcpy(output + used, suffix, length + 1U);
    return 1;
}
