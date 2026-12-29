#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"

static int keys_match(const char *left, const char *right)
{
    if (left == NULL || right == NULL || left[0] == '\0' || right[0] == '\0') return 0;
    return oc_chat_session_keys_match(left, right);
}

/* Frees one picture: its bytes go back, the slot forgets everything. */
static void free_item(oc_chat_attach *table, oc_chat_attach_item *item)
{
    if (item->data != NULL && table->release != NULL)
        table->release(table->release_user, item->data, item->length);
    memset(item, 0, sizeof(*item));
    item->state = OC_CHAT_ATTACH_FREE;
}

/* Slot of the picture with this id, or -1. */
static int id_slot(const oc_chat_attach *table, unsigned long id)
{
    unsigned int i;
    if (id == 0UL) return -1;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        if (table->items[i].state != OC_CHAT_ATTACH_FREE && table->items[i].id == id)
            return (int)i;
    }
    return -1;
}

static oc_chat_attach_item *find_id(oc_chat_attach *table, unsigned long id)
{
    int slot;
    slot = id_slot(table, id);
    return slot < 0 ? NULL : &table->items[slot];
}

static int is_draft_of(const oc_chat_attach_item *item, const char *session_key)
{
    return item->state == OC_CHAT_ATTACH_DRAFT && keys_match(item->session_key, session_key);
}

/*
 * The items that pass `wanted` in id order into items[0..capacity);
 * returns how many pass (also beyond capacity).
 */
static unsigned int ordered(const oc_chat_attach *table, const char *session_key,
    unsigned long group, const oc_chat_attach_item **items, unsigned int capacity)
{
    unsigned int i;
    unsigned int count;
    count = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        const oc_chat_attach_item *item;
        unsigned int j;
        item = &table->items[i];
        if (group != 0UL ? (item->state != OC_CHAT_ATTACH_QUEUED || item->group != group)
                         : !is_draft_of(item, session_key))
            continue;
        if (items != NULL) {
            /* Insertion by id; whatever falls beyond capacity is dropped. */
            j = count < capacity ? count : capacity;
            while (j > 0U && items[j - 1U]->id > item->id) {
                if (j < capacity) items[j] = items[j - 1U];
                j--;
            }
            if (j < capacity) items[j] = item;
        }
        count++;
    }
    return count;
}

static unsigned int draft_count(const oc_chat_attach *table, const char *session_key)
{
    return ordered(table, session_key, 0UL, NULL, 0U);
}

static unsigned long take_id(oc_chat_attach *table)
{
    unsigned long id;
    id = table->next_id++;
    if (table->next_id == 0UL) table->next_id = 1UL;
    return id;
}

/* "amicrab-screenshot-<id>.png" */
static void make_name(char *output, unsigned long id)
{
    static const char prefix[] = "amicrab-screenshot-";
    char digits[12];
    unsigned int count;
    size_t used;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(id % 10UL));
        id /= 10UL;
    } while (id != 0UL && count < sizeof(digits));
    used = sizeof(prefix) - 1U;
    memcpy(output, prefix, used);
    while (count != 0U) output[used++] = digits[--count];
    memcpy(output + used, ".png", 5U);
}

/* Latin-1 to UTF-8; the label has no C1 controls (oc_chat_attach_label). */
static int label_to_utf8(const char *label, char *output, size_t capacity)
{
    size_t used;
    const unsigned char *in;
    used = 0U;
    for (in = (const unsigned char *)label; *in != 0U; in++) {
        if (*in < 0x80U) {
            if (used + 1U >= capacity) return 0;
            output[used++] = (char)*in;
        } else {
            if (used + 2U >= capacity) return 0;
            output[used++] = (char)(0xC0U | (*in >> 6));
            output[used++] = (char)(0x80U | (*in & 0x3FU));
        }
    }
    output[used] = '\0';
    return 1;
}

size_t oc_chat_attach_label(const char *path, char *output, size_t capacity)
{
    const unsigned char *start;
    const unsigned char *end;
    const unsigned char *in;
    size_t used;
    if (output == NULL || capacity == 0U) return 0U;
    output[0] = '\0';
    if (capacity < 5U) return 0U;
    start = (const unsigned char *)(path != NULL ? path : "");
    end = start + strlen((const char *)start);
    /* A drawer or volume ("Work:Drawer/", "DH0:") is named by itself. */
    while (end > start && (end[-1] == ':' || end[-1] == '/')) end--;
    /* Only the last part: never the drawers or the volume above it. */
    for (in = start; in < end; in++)
        if (*in == ':' || *in == '/') start = in + 1;
    used = 0U;
    for (in = start; in < end && used + 1U < capacity; in++) {
        /* No control characters (C0, DEL, C1): the name is shown and sent. */
        if (*in < 0x20U || (*in >= 0x7FU && *in < 0xA0U)) continue;
        /* No leading blanks. */
        if (used == 0U && (*in == ' ' || *in == 0xA0U)) continue;
        output[used++] = (char)*in;
    }
    while (used != 0U && (output[used - 1U] == ' ' || (unsigned char)output[used - 1U] == 0xA0U))
        used--;
    output[used] = '\0';
    if (used == 0U) {
        memcpy(output, "file", 5U);
        used = 4U;
    }
    return used;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

const char *oc_chat_attach_mime(const char *name)
{
    static const char *const table[][2] = {
        { "txt", "text/plain" }, { "text", "text/plain" }, { "doc", "text/plain" },
        { "readme", "text/plain" }, { "log", "text/plain" }, { "md", "text/markdown" },
        { "csv", "text/csv" }, { "html", "text/html" }, { "htm", "text/html" },
        { "xml", "application/xml" }, { "json", "application/json" },
        { "c", "text/x-c" }, { "h", "text/x-c" }, { "s", "text/x-asm" },
        { "asm", "text/x-asm" }, { "py", "text/x-python" }, { "js", "text/javascript" },
        { "rexx", "text/plain" }, { "rx", "text/plain" }, { "guide", "text/plain" },
        { "pdf", "application/pdf" }, { "png", "image/png" }, { "jpg", "image/jpeg" },
        { "jpeg", "image/jpeg" }, { "gif", "image/gif" }, { "webp", "image/webp" },
        { "zip", "application/zip" }, { "lha", "application/x-lha" },
        { "lzh", "application/x-lha" }, { "lzx", "application/x-lzx" },
        { "gz", "application/gzip" }, { "tar", "application/x-tar" },
        { "wav", "audio/wav" }, { "mp3", "audio/mpeg" }
    };
    const char *dot;
    const char *at;
    unsigned int i;
    dot = NULL;
    if (name != NULL)
        for (at = name; *at != '\0'; at++)
            if (*at == '.') dot = at;
    if (dot == NULL || dot[1] == '\0') return "application/octet-stream";
    for (i = 0U; i < sizeof(table) / sizeof(table[0]); i++) {
        const char *a;
        const char *b;
        a = dot + 1;
        b = table[i][0];
        while (*a != '\0' && *b != '\0' && lower((unsigned char)*a) == *b) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') return table[i][1];
    }
    return "application/octet-stream";
}

void oc_chat_attach_init(oc_chat_attach *table, oc_chat_attach_release release, void *user)
{
    if (table == NULL) return;
    memset(table, 0, sizeof(*table));
    table->next_id = 1UL;
    table->release = release;
    table->release_user = user;
}

int oc_chat_attach_is_png(const unsigned char *data, size_t length)
{
    static const unsigned char signature[16] = {
        0x89U, 'P', 'N', 'G', 0x0dU, 0x0aU, 0x1aU, 0x0aU,
        0U, 0U, 0U, 13U, 'I', 'H', 'D', 'R'
    };
    /* Signature, IHDR (25 bytes) and IEND (12 bytes) at the very least. */
    return data != NULL && length >= 8U + 25U + 12U &&
        memcmp(data, signature, sizeof(signature)) == 0;
}

unsigned int oc_chat_attach_used(const oc_chat_attach *table)
{
    unsigned int i;
    unsigned int used;
    if (table == NULL) return 0U;
    used = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++)
        if (table->items[i].state != OC_CHAT_ATTACH_FREE) used++;
    return used;
}

unsigned long oc_chat_attach_bytes(const oc_chat_attach *table)
{
    unsigned int i;
    unsigned long bytes;
    if (table == NULL) return 0UL;
    bytes = 0UL;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++)
        if (table->items[i].state != OC_CHAT_ATTACH_FREE)
            bytes += (unsigned long)table->items[i].length;
    return bytes;
}

static int valid_key(const char *session_key)
{
    return session_key != NULL && session_key[0] != '\0' &&
        strlen(session_key) < OC_CHAT_OUTBOX_KEY_CAPACITY;
}

oc_chat_attach_result oc_chat_attach_room(const oc_chat_attach *table, const char *session_key,
    size_t length)
{
    if (table == NULL || !valid_key(session_key)) return OC_CHAT_ATTACH_INVALID;
    if (draft_count(table, session_key) >= OC_CHAT_ATTACH_PER_MESSAGE) return OC_CHAT_ATTACH_LIMIT;
    if (oc_chat_attach_used(table) >= OC_CHAT_ATTACH_CAPACITY ||
        oc_chat_attach_bytes(table) + (unsigned long)length > OC_CHAT_ATTACH_TOTAL_MAX)
        return OC_CHAT_ATTACH_FULL;
    return OC_CHAT_ATTACH_OK;
}

oc_chat_attach_result oc_chat_attach_adopt(
    oc_chat_attach *table,
    const char *session_key,
    unsigned char *data,
    size_t length,
    unsigned long width,
    unsigned long height,
    unsigned long *id)
{
    oc_chat_attach_item *item;
    oc_chat_attach_result result;
    unsigned int i;
    if (id != NULL) *id = 0UL;
    if (table == NULL) return OC_CHAT_ATTACH_INVALID;
    item = NULL;
    if (!valid_key(session_key) || data == NULL) {
        result = OC_CHAT_ATTACH_INVALID;
    } else if ((unsigned long)length > OC_CHAT_ATTACH_BYTES_MAX ||
        !oc_chat_attach_is_png(data, length) || width == 0UL || height == 0UL) {
        result = OC_CHAT_ATTACH_UNSUPPORTED;
    } else {
        result = oc_chat_attach_room(table, session_key, length);
        for (i = 0U; result == OC_CHAT_ATTACH_OK && item == NULL && i < OC_CHAT_ATTACH_CAPACITY; i++)
            if (table->items[i].state == OC_CHAT_ATTACH_FREE) item = &table->items[i];
        if (result == OC_CHAT_ATTACH_OK && item == NULL) result = OC_CHAT_ATTACH_FULL;
    }
    if (result != OC_CHAT_ATTACH_OK) {
        /* Refused: the draft stays as it was, the new bytes go back. */
        if (data != NULL && table->release != NULL)
            table->release(table->release_user, data, length);
        return result;
    }
    memset(item, 0, sizeof(*item));
    item->state = OC_CHAT_ATTACH_DRAFT;
    item->id = take_id(table);
    memcpy(item->session_key, session_key, strlen(session_key) + 1U);
    item->data = data;
    item->length = length;
    item->width = width;
    item->height = height;
    item->kind = OC_CHAT_ATTACH_PICTURE;
    make_name(item->name, item->id);
    memcpy(item->label, item->name, strlen(item->name) + 1U);
    memcpy(item->mime, "image/png", 10U);
    if (id != NULL) *id = item->id;
    return OC_CHAT_ATTACH_OK;
}

oc_chat_attach_result oc_chat_attach_adopt_file(
    oc_chat_attach *table,
    const char *session_key,
    unsigned char *data,
    size_t length,
    const char *name,
    unsigned long *id)
{
    oc_chat_attach_item *item;
    oc_chat_attach_result result;
    char label[OC_CHAT_ATTACH_LABEL_CAPACITY];
    char wire[OC_CHAT_ATTACH_NAME_CAPACITY];
    const char *mime;
    unsigned int i;
    if (id != NULL) *id = 0UL;
    if (table == NULL) return OC_CHAT_ATTACH_INVALID;
    item = NULL;
    label[0] = '\0';
    wire[0] = '\0';
    if (!valid_key(session_key) || data == NULL || name == NULL) {
        result = OC_CHAT_ATTACH_INVALID;
    } else if (length == 0U) {
        result = OC_CHAT_ATTACH_EMPTY;
    } else if ((unsigned long)length > OC_CHAT_ATTACH_FILE_BYTES_MAX) {
        result = OC_CHAT_ATTACH_TOO_LARGE;
    } else {
        (void)oc_chat_attach_label(name, label, sizeof(label));
        result = label_to_utf8(label, wire, sizeof(wire)) ? oc_chat_attach_room(table, session_key, length)
                                                         : OC_CHAT_ATTACH_INVALID;
        for (i = 0U; result == OC_CHAT_ATTACH_OK && item == NULL && i < OC_CHAT_ATTACH_CAPACITY; i++)
            if (table->items[i].state == OC_CHAT_ATTACH_FREE) item = &table->items[i];
        if (result == OC_CHAT_ATTACH_OK && item == NULL) result = OC_CHAT_ATTACH_FULL;
    }
    if (result != OC_CHAT_ATTACH_OK) {
        if (data != NULL && table->release != NULL)
            table->release(table->release_user, data, length);
        return result;
    }
    mime = oc_chat_attach_mime(label);
    memset(item, 0, sizeof(*item));
    item->state = OC_CHAT_ATTACH_DRAFT;
    item->id = take_id(table);
    memcpy(item->session_key, session_key, strlen(session_key) + 1U);
    item->data = data;
    item->length = length;
    item->kind = OC_CHAT_ATTACH_FILE;
    memcpy(item->name, wire, strlen(wire) + 1U);
    memcpy(item->label, label, strlen(label) + 1U);
    memcpy(item->mime, mime, strlen(mime) + 1U);
    if (id != NULL) *id = item->id;
    return OC_CHAT_ATTACH_OK;
}

unsigned int oc_chat_attach_draft_files(const oc_chat_attach *table, const char *session_key)
{
    unsigned int i;
    unsigned int files;
    if (table == NULL) return 0U;
    files = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++)
        if (is_draft_of(&table->items[i], session_key) && table->items[i].kind == OC_CHAT_ATTACH_FILE)
            files++;
    return files;
}

int oc_chat_attach_item_sendable(const oc_chat_attach_item *item)
{
    if (item == NULL || item->data == NULL || item->name[0] == '\0') return 0;
    if (item->kind == OC_CHAT_ATTACH_FILE)
        return item->length != 0U && (unsigned long)item->length <= OC_CHAT_ATTACH_FILE_BYTES_MAX &&
            item->mime[0] != '\0';
    return item->kind == OC_CHAT_ATTACH_PICTURE &&
        (unsigned long)item->length <= OC_CHAT_ATTACH_BYTES_MAX &&
        oc_chat_attach_is_png(item->data, item->length) && item->width != 0UL && item->height != 0UL;
}

unsigned int oc_chat_attach_drafts(const oc_chat_attach *table, const char *session_key,
    const oc_chat_attach_item **items, unsigned int capacity)
{
    if (table == NULL || session_key == NULL) return 0U;
    return ordered(table, session_key, 0UL, items, capacity);
}

const oc_chat_attach_item *oc_chat_attach_draft(const oc_chat_attach *table, const char *session_key)
{
    const oc_chat_attach_item *first;
    first = NULL;
    if (oc_chat_attach_drafts(table, session_key, &first, 1U) == 0U) return NULL;
    return first;
}

int oc_chat_attach_remove(oc_chat_attach *table, const char *session_key, unsigned long id)
{
    oc_chat_attach_item *item;
    if (table == NULL) return 0;
    item = find_id(table, id);
    if (item == NULL || !is_draft_of(item, session_key)) return 0;
    free_item(table, item);
    return 1;
}

unsigned int oc_chat_attach_remove_draft(oc_chat_attach *table, const char *session_key)
{
    unsigned int i;
    unsigned int removed;
    if (table == NULL) return 0U;
    removed = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        if (!is_draft_of(&table->items[i], session_key)) continue;
        free_item(table, &table->items[i]);
        removed++;
    }
    return removed;
}

unsigned long oc_chat_attach_commit(oc_chat_attach *table, const char *session_key)
{
    unsigned long group;
    unsigned int i;
    if (table == NULL || draft_count(table, session_key) == 0U) return 0UL;
    group = take_id(table);
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        if (!is_draft_of(&table->items[i], session_key)) continue;
        table->items[i].state = OC_CHAT_ATTACH_QUEUED;
        table->items[i].group = group;
    }
    return group;
}

int oc_chat_attach_uncommit(oc_chat_attach *table, unsigned long group)
{
    const oc_chat_attach_item *first;
    unsigned int count;
    unsigned int i;
    if (table == NULL || group == 0UL) return 0;
    first = NULL;
    count = ordered(table, NULL, group, &first, 1U);
    if (count == 0U || first == NULL ||
        count + draft_count(table, first->session_key) > OC_CHAT_ATTACH_PER_MESSAGE)
        return 0;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        oc_chat_attach_item *item;
        item = &table->items[i];
        if (item->state != OC_CHAT_ATTACH_QUEUED || item->group != group) continue;
        /* Its id keeps it before every picture attached since. */
        item->state = OC_CHAT_ATTACH_DRAFT;
        item->group = 0UL;
    }
    return 1;
}

int oc_chat_attach_uncommit_fits(const oc_chat_attach *table, unsigned long group)
{
    const oc_chat_attach_item *first;
    unsigned int count;
    if (table == NULL || group == 0UL) return 0;
    first = NULL;
    count = ordered(table, NULL, group, &first, 1U);
    return count != 0U && first != NULL &&
        count + draft_count(table, first->session_key) <= OC_CHAT_ATTACH_PER_MESSAGE;
}

static void release_restored(oc_chat_attach *table, oc_chat_attach_restored *items, unsigned int count)
{
    unsigned int i;
    for (i = 0U; i < count; i++) {
        if (items[i].data != NULL && table != NULL && table->release != NULL)
            table->release(table->release_user, items[i].data, items[i].length);
        items[i].data = NULL;
    }
}

/* Whether one restored attachment may become an item, as adopt checks it. */
static oc_chat_attach_result restored_valid(const oc_chat_attach_restored *item, char *label,
    char *wire)
{
    if (item->data == NULL) return OC_CHAT_ATTACH_INVALID;
    if (item->kind == OC_CHAT_ATTACH_PICTURE)
        return (unsigned long)item->length <= OC_CHAT_ATTACH_BYTES_MAX &&
            oc_chat_attach_is_png(item->data, item->length) && item->width != 0UL &&
            item->height != 0UL ? OC_CHAT_ATTACH_OK : OC_CHAT_ATTACH_UNSUPPORTED;
    if (item->kind != OC_CHAT_ATTACH_FILE) return OC_CHAT_ATTACH_INVALID;
    if (item->length == 0U) return OC_CHAT_ATTACH_EMPTY;
    if ((unsigned long)item->length > OC_CHAT_ATTACH_FILE_BYTES_MAX) return OC_CHAT_ATTACH_TOO_LARGE;
    /* The stored name is cleaned again like a dropped file's. */
    (void)oc_chat_attach_label(item->label, label, OC_CHAT_ATTACH_LABEL_CAPACITY);
    return label_to_utf8(label, wire, OC_CHAT_ATTACH_NAME_CAPACITY) ? OC_CHAT_ATTACH_OK
                                                                    : OC_CHAT_ATTACH_INVALID;
}

unsigned long oc_chat_attach_restore(oc_chat_attach *table, const char *session_key,
    oc_chat_attach_restored *items, unsigned int count, oc_chat_attach_result *result)
{
    char labels[OC_CHAT_ATTACH_PER_MESSAGE][OC_CHAT_ATTACH_LABEL_CAPACITY];
    char wires[OC_CHAT_ATTACH_PER_MESSAGE][OC_CHAT_ATTACH_NAME_CAPACITY];
    unsigned int slots[OC_CHAT_ATTACH_PER_MESSAGE];
    oc_chat_attach_result outcome;
    unsigned long bytes;
    unsigned long group;
    unsigned int free_count;
    unsigned int i;
    outcome = OC_CHAT_ATTACH_OK;
    if (table == NULL || !valid_key(session_key) || (count != 0U && items == NULL))
        outcome = OC_CHAT_ATTACH_INVALID;
    else if (count > OC_CHAT_ATTACH_PER_MESSAGE)
        outcome = OC_CHAT_ATTACH_LIMIT;
    bytes = 0UL;
    for (i = 0U; outcome == OC_CHAT_ATTACH_OK && i < count; i++) {
        labels[i][0] = '\0';
        wires[i][0] = '\0';
        outcome = restored_valid(&items[i], labels[i], wires[i]);
        bytes += (unsigned long)items[i].length;
    }
    free_count = 0U;
    for (i = 0U; outcome == OC_CHAT_ATTACH_OK && i < OC_CHAT_ATTACH_CAPACITY && free_count < count; i++)
        if (table->items[i].state == OC_CHAT_ATTACH_FREE) slots[free_count++] = i;
    if (outcome == OC_CHAT_ATTACH_OK && count != 0U &&
        (free_count < count || oc_chat_attach_bytes(table) + bytes > OC_CHAT_ATTACH_TOTAL_MAX))
        outcome = OC_CHAT_ATTACH_FULL;
    if (result != NULL) *result = outcome;
    if (outcome != OC_CHAT_ATTACH_OK || count == 0U) {
        if (items != NULL) release_restored(table, items, count);
        return 0UL;
    }
    group = take_id(table);
    for (i = 0U; i < count; i++) {
        oc_chat_attach_item *item;
        const char *mime;
        item = &table->items[slots[i]];
        memset(item, 0, sizeof(*item));
        item->state = OC_CHAT_ATTACH_QUEUED;
        /* Ids in the stored order keep the message's order. */
        item->id = take_id(table);
        item->group = group;
        memcpy(item->session_key, session_key, strlen(session_key) + 1U);
        item->data = items[i].data;
        item->length = items[i].length;
        item->kind = items[i].kind;
        if (item->kind == OC_CHAT_ATTACH_PICTURE) {
            item->width = items[i].width;
            item->height = items[i].height;
            make_name(item->name, item->id);
            memcpy(item->label, item->name, strlen(item->name) + 1U);
            memcpy(item->mime, "image/png", 10U);
        } else {
            mime = oc_chat_attach_mime(labels[i]);
            memcpy(item->name, wires[i], strlen(wires[i]) + 1U);
            memcpy(item->label, labels[i], strlen(labels[i]) + 1U);
            memcpy(item->mime, mime, strlen(mime) + 1U);
        }
        items[i].data = NULL;
    }
    return group;
}

unsigned int oc_chat_attach_drop_group(oc_chat_attach *table, unsigned long group)
{
    unsigned int i;
    unsigned int freed;
    if (table == NULL || group == 0UL) return 0U;
    freed = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        if (table->items[i].state != OC_CHAT_ATTACH_QUEUED || table->items[i].group != group) continue;
        free_item(table, &table->items[i]);
        freed++;
    }
    return freed;
}

unsigned int oc_chat_attach_group(const oc_chat_attach *table, unsigned long group,
    const oc_chat_attach_item **items, unsigned int capacity)
{
    if (table == NULL || group == 0UL) return 0U;
    return ordered(table, NULL, group, items, capacity);
}

const oc_chat_attach_item *oc_chat_attach_find(const oc_chat_attach *table, unsigned long id)
{
    int slot;
    if (table == NULL) return NULL;
    slot = id_slot(table, id);
    return slot < 0 ? NULL : &table->items[slot];
}

/* A message that was never written may still need its pictures. */
static int may_write(oc_chat_outbox_state state)
{
    return state == OC_CHAT_OUTBOX_QUEUED || state == OC_CHAT_OUTBOX_SENDING ||
        state == OC_CHAT_OUTBOX_HELD;
}

unsigned int oc_chat_attach_sync(oc_chat_attach *table, const oc_chat_outbox *box)
{
    unsigned int i;
    unsigned int k;
    unsigned int freed;
    if (table == NULL) return 0U;
    freed = 0U;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        oc_chat_attach_item *item;
        int needed;
        item = &table->items[i];
        if (item->state != OC_CHAT_ATTACH_QUEUED) continue;
        needed = 0;
        for (k = 0U; box != NULL && !needed && k < OC_CHAT_OUTBOX_CAPACITY; k++)
            needed = may_write(box->entries[k].state) && box->entries[k].attachment == item->group;
        if (needed) continue;
        free_item(table, item);
        freed++;
    }
    return freed;
}

void oc_chat_attach_drop_session(oc_chat_attach *table, const char *session_key)
{
    (void)oc_chat_attach_remove_draft(table, session_key);
}

void oc_chat_attach_drop_drafts(oc_chat_attach *table)
{
    unsigned int i;
    if (table == NULL) return;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++)
        if (table->items[i].state == OC_CHAT_ATTACH_DRAFT) free_item(table, &table->items[i]);
}

void oc_chat_attach_clear(oc_chat_attach *table)
{
    unsigned int i;
    if (table == NULL) return;
    for (i = 0U; i < OC_CHAT_ATTACH_CAPACITY; i++)
        if (table->items[i].state != OC_CHAT_ATTACH_FREE) free_item(table, &table->items[i]);
}

/* --- The request on the wire --------------------------------------------- */

static const char base64_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t base64_length(size_t length)
{
    return ((length + 2U) / 3U) * 4U;
}

/* The four characters of group `group` (three bytes from 3 * group). */
static void base64_group(const unsigned char *data, size_t length, size_t group, unsigned char out[4])
{
    size_t at;
    size_t left;
    unsigned long bits;
    at = group * 3U;
    left = length - at;
    bits = (unsigned long)data[at] << 16;
    if (left > 1U) bits |= (unsigned long)data[at + 1U] << 8;
    if (left > 2U) bits |= (unsigned long)data[at + 2U];
    out[0] = (unsigned char)base64_alphabet[(bits >> 18) & 63UL];
    out[1] = (unsigned char)base64_alphabet[(bits >> 12) & 63UL];
    out[2] = (unsigned char)(left > 1U ? base64_alphabet[(bits >> 6) & 63UL] : '=');
    out[3] = (unsigned char)(left > 2U ? base64_alphabet[bits & 63UL] : '=');
}

static void add_part(oc_chat_attach_stream *stream, const void *bytes, size_t length, int base64)
{
    oc_chat_attach_part *part;
    part = &stream->parts[stream->count++];
    part->bytes = (const unsigned char *)bytes;
    part->length = bytes != NULL ? length : 0U;
    part->base64 = base64;
}

void oc_chat_attach_stream_init(oc_chat_attach_stream *stream, const char *head,
    const unsigned char *data, size_t data_length)
{
    if (stream == NULL) return;
    memset(stream, 0, sizeof(*stream));
    if (head == NULL) head = "";
    add_part(stream, head, strlen(head), 0);
    add_part(stream, data, data_length, 1);
    add_part(stream, OC_CHAT_ATTACH_TAIL, sizeof(OC_CHAT_ATTACH_TAIL) - 1U, 0);
}

int oc_chat_attach_stream_init_many(oc_chat_attach_stream *stream, const char *text,
    size_t text_length, const size_t *cuts, const unsigned char *const *data,
    const size_t *lengths, unsigned int count)
{
    unsigned int i;
    size_t from;
    if (stream == NULL) return 0;
    memset(stream, 0, sizeof(*stream));
    if (text == NULL || count > OC_CHAT_ATTACH_PER_MESSAGE ||
        (count != 0U && (cuts == NULL || data == NULL || lengths == NULL)))
        return 0;
    from = 0U;
    for (i = 0U; i < count; i++)
        if (cuts[i] < from || cuts[i] > text_length || data[i] == NULL) return 0;
        else from = cuts[i];
    from = 0U;
    for (i = 0U; i < count; i++) {
        add_part(stream, text + from, cuts[i] - from, 0);
        add_part(stream, data[i], lengths[i], 1);
        from = cuts[i];
    }
    add_part(stream, text + from, text_length - from, 0);
    return 1;
}

static size_t part_size(const oc_chat_attach_part *part)
{
    return part->base64 ? base64_length(part->length) : part->length;
}

size_t oc_chat_attach_stream_total(const oc_chat_attach_stream *stream)
{
    size_t total;
    unsigned int i;
    if (stream == NULL) return 0U;
    total = 0U;
    for (i = 0U; i < stream->count; i++) total += part_size(&stream->parts[i]);
    return total;
}

/* Base64 text of data[0..length) from character `offset` on; whole groups
 * go out four characters at a time, a group cut by a piece border
 * character-wise. */
static size_t read_base64(const unsigned char *data, size_t length, size_t offset,
    unsigned char *output, size_t capacity)
{
    size_t total;
    size_t done;
    unsigned char group[4];
    total = base64_length(length);
    done = 0U;
    while (done < capacity && offset < total) {
        size_t within;
        within = offset & 3U;
        if (within == 0U && capacity - done >= 4U) {
            base64_group(data, length, offset >> 2, output + done);
            done += 4U;
            offset += 4U;
        } else {
            base64_group(data, length, offset >> 2, group);
            while (within < 4U && done < capacity) {
                output[done++] = group[within++];
                offset++;
            }
        }
    }
    return done;
}

size_t oc_chat_attach_stream_read(oc_chat_attach_stream *stream, unsigned char *output,
    size_t capacity)
{
    size_t done;
    if (stream == NULL || output == NULL) return 0U;
    done = 0U;
    while (done < capacity) {
        size_t start;
        size_t count;
        unsigned int i;
        const oc_chat_attach_part *part;
        /* The part the position falls into. */
        start = 0U;
        part = NULL;
        for (i = 0U; i < stream->count; i++) {
            size_t size;
            size = part_size(&stream->parts[i]);
            if (stream->position < start + size) {
                part = &stream->parts[i];
                break;
            }
            start += size;
        }
        if (part == NULL) break;
        if (part->base64) {
            count = read_base64(part->bytes, part->length, stream->position - start,
                output + done, capacity - done);
        } else {
            count = part->length - (stream->position - start);
            if (count > capacity - done) count = capacity - done;
            memcpy(output + done, part->bytes + (stream->position - start), count);
        }
        stream->position += count;
        done += count;
    }
    return done;
}
