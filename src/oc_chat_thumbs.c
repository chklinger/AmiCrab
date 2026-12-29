#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_thumbs.h"

static int keys_match(const char *left, const char *right)
{
    if (left == NULL || right == NULL || left[0] == '\0' || right[0] == '\0') return 0;
    return oc_chat_session_keys_match(left, right);
}

static unsigned long thumb_bytes(const oc_chat_thumb *item)
{
    return (unsigned long)item->width * (unsigned long)item->height * 3UL;
}

static void free_item(oc_chat_thumbs *thumbs, oc_chat_thumb *item)
{
    if (item->rgb != NULL && thumbs->release != NULL)
        thumbs->release(thumbs->release_user, item->rgb, thumb_bytes(item));
    memset(item, 0, sizeof(*item));
    item->state = OC_CHAT_THUMB_FREE;
}

static oc_chat_thumb *find_id(oc_chat_thumbs *thumbs, unsigned long id)
{
    unsigned int i;
    if (id == 0UL) return NULL;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state != OC_CHAT_THUMB_FREE && thumbs->items[i].id == id)
            return &thumbs->items[i];
    return NULL;
}

void oc_chat_thumbs_init(oc_chat_thumbs *thumbs, oc_chat_thumbs_release release, void *user)
{
    memset(thumbs, 0, sizeof(*thumbs));
    thumbs->release = release;
    thumbs->release_user = user;
}

unsigned int oc_chat_thumbs_used(const oc_chat_thumbs *thumbs)
{
    unsigned int i;
    unsigned int count;
    count = 0U;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state != OC_CHAT_THUMB_FREE) count++;
    return count;
}

unsigned long oc_chat_thumbs_bytes(const oc_chat_thumbs *thumbs)
{
    unsigned int i;
    unsigned long bytes;
    bytes = 0UL;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state != OC_CHAT_THUMB_FREE) bytes += thumb_bytes(&thumbs->items[i]);
    return bytes;
}

/* The preview to push out for room: REFUSED first, then the least recently
 * shown WRITTEN or MATCHED one; NULL when only DRAFT and SENDING remain. */
static oc_chat_thumb *victim(oc_chat_thumbs *thumbs)
{
    oc_chat_thumb *best;
    unsigned int pass;
    unsigned int i;
    for (pass = 0U; pass < 2U; pass++) {
        best = NULL;
        for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
            oc_chat_thumb *item;
            int wanted;
            item = &thumbs->items[i];
            wanted = pass == 0U ? item->state == OC_CHAT_THUMB_REFUSED
                : (item->state == OC_CHAT_THUMB_WRITTEN || item->state == OC_CHAT_THUMB_MATCHED);
            if (wanted && (best == NULL || item->used < best->used)) best = item;
        }
        if (best != NULL) return best;
    }
    return NULL;
}

int oc_chat_thumbs_adopt(oc_chat_thumbs *thumbs, unsigned long id, const char *session_key,
    unsigned char *rgb, unsigned int width, unsigned int height,
    unsigned long picture_width, unsigned long picture_height)
{
    oc_chat_thumb *item;
    unsigned long bytes;
    unsigned int i;
    bytes = (unsigned long)width * (unsigned long)height * 3UL;
    if (rgb == NULL) return 0;
    if (id == 0UL || session_key == NULL || session_key[0] == '\0' ||
        strlen(session_key) >= OC_CHAT_OUTBOX_KEY_CAPACITY || width == 0U || height == 0U ||
        width > OC_CHAT_THUMB_WIDTH_MAX || height > OC_CHAT_THUMB_HEIGHT_MAX) {
        if (thumbs->release != NULL) thumbs->release(thumbs->release_user, rgb, bytes);
        return 0;
    }
    item = find_id(thumbs, id);
    if (item != NULL) free_item(thumbs, item);
    for (;;) {
        item = NULL;
        for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
            if (thumbs->items[i].state == OC_CHAT_THUMB_FREE) {
                item = &thumbs->items[i];
                break;
            }
        if (item != NULL && oc_chat_thumbs_bytes(thumbs) + bytes <= OC_CHAT_THUMBS_BYTES_MAX)
            break;
        item = victim(thumbs);
        if (item == NULL) {
            if (thumbs->release != NULL) thumbs->release(thumbs->release_user, rgb, bytes);
            return 0;
        }
        free_item(thumbs, item);
    }
    memset(item, 0, sizeof(*item));
    item->state = OC_CHAT_THUMB_DRAFT;
    item->id = id;
    strcpy(item->session_key, session_key);
    item->rgb = rgb;
    item->width = width;
    item->height = height;
    item->picture_width = picture_width;
    item->picture_height = picture_height;
    item->used = ++thumbs->clock;
    return 1;
}

const oc_chat_thumb *oc_chat_thumbs_find(const oc_chat_thumbs *thumbs, unsigned long id,
    const char *session_key)
{
    unsigned int i;
    if (id == 0UL) return NULL;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        const oc_chat_thumb *item;
        item = &thumbs->items[i];
        if (item->state != OC_CHAT_THUMB_FREE && item->id == id)
            return keys_match(item->session_key, session_key) ? item : NULL;
    }
    return NULL;
}

void oc_chat_thumbs_touch(oc_chat_thumbs *thumbs, unsigned long id)
{
    oc_chat_thumb *item;
    item = find_id(thumbs, id);
    if (item != NULL) item->used = ++thumbs->clock;
}

unsigned int oc_chat_thumbs_keep_drafts(oc_chat_thumbs *thumbs, const oc_chat_attach *attach)
{
    unsigned int i;
    unsigned int freed;
    freed = 0U;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        oc_chat_thumb *item;
        item = &thumbs->items[i];
        if (item->state == OC_CHAT_THUMB_DRAFT && oc_chat_attach_find(attach, item->id) == NULL) {
            free_item(thumbs, item);
            freed++;
        }
    }
    return freed;
}

static int blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

unsigned long oc_chat_thumbs_text_hash(const char *text, size_t length, size_t *normalized)
{
    size_t start;
    size_t end;
    unsigned long hash;
    if (normalized != NULL) *normalized = 0U;
    if (text == NULL) return 2166136261UL;
    start = 0U;
    end = length;
    while (start < end && blank(text[start])) start++;
    while (end > start && blank(text[end - 1U])) end--;
    /* FNV-1a, 32 bits. */
    hash = 2166136261UL;
    for (; start < end; start++) {
        hash ^= (unsigned long)(unsigned char)text[start];
        hash = (hash * 16777619UL) & 0xFFFFFFFFUL;
        if (normalized != NULL) (*normalized)++;
    }
    return hash;
}

void oc_chat_thumbs_sending(oc_chat_thumbs *thumbs, unsigned long id, const char *native_text,
    unsigned long baseline, int baseline_known)
{
    oc_chat_thumbs_sending_key(thumbs, id, native_text, baseline, baseline_known, NULL);
}

void oc_chat_thumbs_sending_key(oc_chat_thumbs *thumbs, unsigned long id,
    const char *native_text, unsigned long baseline, int baseline_known, const char *key)
{
    oc_chat_thumbs_sending_message(thumbs, &id, 1U, native_text, baseline, baseline_known, key);
}

/* One preview of the message written now as picture `index`. */
static void sending_one(oc_chat_thumbs *thumbs, oc_chat_thumb *item, unsigned long order,
    unsigned int index, const char *native_text, unsigned long baseline, int baseline_known,
    const char *key)
{
    item->state = OC_CHAT_THUMB_SENDING;
    item->order = order;
    item->index = index;
    item->baseline = baseline;
    item->baseline_known = baseline_known != 0;
    item->acknowledged = 0;
    item->text_hash = oc_chat_thumbs_text_hash(native_text, native_text != NULL ? strlen(native_text) : 0U,
        &item->text_length);
    item->key[0] = '\0';
    if (key != NULL && strlen(key) < sizeof(item->key)) strcpy(item->key, key);
    item->by_key = 0;
    item->used = ++thumbs->clock;
}

void oc_chat_thumbs_sending_message(oc_chat_thumbs *thumbs, const unsigned long *ids,
    unsigned int count, const char *native_text, unsigned long baseline, int baseline_known,
    const char *key)
{
    unsigned long order;
    unsigned int i;
    if (thumbs == NULL || ids == NULL || count == 0U) return;
    order = ++thumbs->next_order;
    for (i = 0U; i < count; i++) {
        oc_chat_thumb *item;
        item = find_id(thumbs, ids[i]);
        /* A picture without a preview keeps its place: index i stays i. */
        if (item == NULL ||
            (item->state != OC_CHAT_THUMB_DRAFT && item->state != OC_CHAT_THUMB_SENDING))
            continue;
        sending_one(thumbs, item, order, i, native_text, baseline, baseline_known, key);
    }
}

void oc_chat_thumbs_written(oc_chat_thumbs *thumbs, unsigned long id, oc_chat_thumb_result result)
{
    oc_chat_thumb *item;
    item = find_id(thumbs, id);
    if (item == NULL || item->state != OC_CHAT_THUMB_SENDING) return;
    switch (result) {
    case OC_CHAT_THUMB_ACCEPTED:
        item->state = OC_CHAT_THUMB_WRITTEN;
        item->acknowledged = 1;
        break;
    case OC_CHAT_THUMB_UNANSWERED:
        item->state = OC_CHAT_THUMB_WRITTEN;
        item->acknowledged = 0;
        break;
    case OC_CHAT_THUMB_NOT_TAKEN:
        item->state = OC_CHAT_THUMB_REFUSED;
        break;
    default:
        /* Not a byte left: the picture is a queued (or returned) one again
         * and follows it like a draft until the next attempt. */
        item->state = OC_CHAT_THUMB_DRAFT;
        break;
    }
}

/* The item's body matches a preview's text and picture. Only the first
 * picture's size is named by the history; a later picture of the message
 * needs the message to have that many images. */
static int item_fits(const oc_chat_thumb *thumb, const oc_history_item *item)
{
    size_t start;
    size_t length;
    size_t normalized;
    unsigned long hash;
    if (!item->user || item->images <= thumb->index || item->seq == 0UL || item->text == NULL)
        return 0;
    /* A message with a key is matched by its key only. */
    if (item->has_key) return 0;
    if (thumb->index == 0U && item->image_width != 0UL &&
        (item->image_width != thumb->picture_width || item->image_height != thumb->picture_height))
        return 0;
    oc_history_item_body(item, &start, &length);
    hash = oc_chat_thumbs_text_hash(item->text + start, length, &normalized);
    return hash == thumb->text_hash && normalized == thumb->text_length;
}

static int same_group(const oc_chat_thumb *left, const oc_chat_thumb *right)
{
    return left->text_hash == right->text_hash && left->text_length == right->text_length &&
        left->picture_width == right->picture_width && left->picture_height == right->picture_height;
}

/* A preview of the chat already holds picture `index` of history
 * message seq. */
static int seq_taken(const oc_chat_thumbs *thumbs, const char *session_key, unsigned long seq,
    unsigned int index)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        const oc_chat_thumb *item;
        item = &thumbs->items[i];
        if (item->state == OC_CHAT_THUMB_MATCHED && item->seq == seq && item->index == index &&
            keys_match(item->session_key, session_key))
            return 1;
    }
    return 0;
}

static unsigned long text_hash(const char *text, unsigned long hash)
{
    for (; text != NULL && *text != '\0'; text++) {
        hash ^= (unsigned long)(unsigned char)*text;
        hash = (hash * 16777619UL) & 0xFFFFFFFFUL;
    }
    return hash;
}

/* The item is the message a loaded preview was loaded for. */
static int ref_fits(const oc_chat_thumb *thumb, const oc_history_item *item)
{
    const char *source;
    source = oc_history_item_media(item, thumb->index);
    return item->seq != 0UL && item->message_id[0] != '\0' && source[0] != '\0' &&
        strcmp(item->message_id, thumb->message_id) == 0 &&
        text_hash(source, 2166136261UL) == thumb->source_hash;
}

/* Chat, message, and the picture's source: two pictures of one message
 * have distinct sources and fail on their own. */
static unsigned long failure_hash(const char *session_key, const oc_history_item *item,
    unsigned int index)
{
    unsigned long hash;
    hash = text_hash(session_key, 2166136261UL);
    hash = text_hash("\n", hash);
    hash = text_hash(item->message_id, hash);
    hash = text_hash("\n", hash);
    return text_hash(oc_history_item_media(item, index), hash);
}

/* The item is the message sent with the preview's key. */
static int key_fits(const oc_chat_thumb *thumb, const oc_history_item *item)
{
    return thumb->key[0] != '\0' && item->user && item->has_key && item->seq != 0UL &&
        item->images > thumb->index && strcmp(item->key, thumb->key) == 0;
}

/* The later pictures of a message follow its first one (by the rule). */
static void match_siblings(oc_chat_thumbs *thumbs, const oc_chat_thumb *lead, unsigned int *matched)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        oc_chat_thumb *item;
        item = &thumbs->items[i];
        if (item == lead || item->state != OC_CHAT_THUMB_WRITTEN || item->index == 0U ||
            item->order != lead->order || item->key[0] != '\0' ||
            !keys_match(item->session_key, lead->session_key))
            continue;
        item->state = OC_CHAT_THUMB_MATCHED;
        item->seq = lead->seq;
        (*matched)++;
    }
}

unsigned int oc_chat_thumbs_match(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_doc *history)
{
    int done[OC_CHAT_THUMBS_CAPACITY];
    unsigned int matched;
    unsigned int first;
    if (history == NULL || session_key == NULL) return 0U;
    memset(done, 0, sizeof(done));
    matched = 0U;
    /* Exact keys first: the chat's own message with the sent key. */
    for (first = 0U; first < OC_CHAT_THUMBS_CAPACITY; first++) {
        oc_chat_thumb *item;
        size_t k;
        item = &thumbs->items[first];
        if (item->state != OC_CHAT_THUMB_WRITTEN || item->key[0] == '\0' ||
            !keys_match(item->session_key, session_key))
            continue;
        for (k = 0U; k < history->count; k++) {
            const oc_history_item *candidate;
            candidate = &history->items[k];
            if (!key_fits(item, candidate) ||
                seq_taken(thumbs, session_key, candidate->seq, item->index))
                continue;
            item->state = OC_CHAT_THUMB_MATCHED;
            item->seq = candidate->seq;
            item->by_key = 1;
            matched++;
            break;
        }
    }
    for (first = 0U; first < OC_CHAT_THUMBS_CAPACITY; first++) {
        unsigned int group[OC_CHAT_THUMBS_CAPACITY];
        const oc_history_item *candidates[OC_CHAT_THUMBS_CAPACITY + 1U];
        unsigned int members;
        unsigned int found;
        unsigned int i;
        unsigned int j;
        unsigned long lowest;
        int known;
        int acknowledged;
        size_t k;
        oc_chat_thumb *lead;
        lead = &thumbs->items[first];
        /* Only a message's first picture takes part; the rest follow it. */
        if (done[first] || lead->state != OC_CHAT_THUMB_WRITTEN || lead->index != 0U ||
            !keys_match(lead->session_key, session_key))
            continue;
        /* The group, in the order its messages were written. */
        members = 0U;
        for (i = first; i < OC_CHAT_THUMBS_CAPACITY; i++) {
            oc_chat_thumb *item;
            item = &thumbs->items[i];
            if (done[i] || item->state != OC_CHAT_THUMB_WRITTEN || item->index != 0U ||
                !keys_match(item->session_key, session_key) || !same_group(lead, item))
                continue;
            done[i] = 1;
            j = members++;
            while (j > 0U && thumbs->items[group[j - 1U]].order > item->order) {
                group[j] = group[j - 1U];
                j--;
            }
            group[j] = i;
        }
        known = 1;
        acknowledged = 1;
        lowest = (unsigned long)-1;
        for (i = 0U; i < members; i++) {
            const oc_chat_thumb *item;
            item = &thumbs->items[group[i]];
            if (!item->baseline_known) known = 0;
            if (!item->acknowledged) acknowledged = 0;
            if (item->baseline < lowest) lowest = item->baseline;
        }
        if (!known) continue;
        /* Candidates newer than the oldest baseline, oldest first. */
        found = 0U;
        for (k = 0U; k < history->count && found <= members; k++) {
            const oc_history_item *item;
            item = &history->items[k];
            if (item->seq <= lowest || seq_taken(thumbs, session_key, item->seq, 0U) ||
                !item_fits(lead, item))
                continue;
            candidates[found++] = item;
        }
        if (found == 0U || found > members) continue;
        if (found < members && !acknowledged) continue;
        for (i = 0U; i < found; i++)
            if (candidates[i]->seq <= thumbs->items[group[i]].baseline) break;
        if (i < found) continue;
        for (i = 0U; i < found; i++) {
            oc_chat_thumb *item;
            item = &thumbs->items[group[i]];
            item->state = OC_CHAT_THUMB_MATCHED;
            item->seq = candidates[i]->seq;
            matched++;
            match_siblings(thumbs, item, &matched);
        }
    }
    return matched;
}

const oc_chat_thumb *oc_chat_thumbs_for_item(const oc_chat_thumbs *thumbs,
    const char *session_key, const oc_history_item *item)
{
    return oc_chat_thumbs_for_item_at(thumbs, session_key, item, 0U);
}

const oc_chat_thumb *oc_chat_thumbs_for_item_at(const oc_chat_thumbs *thumbs,
    const char *session_key, const oc_history_item *item, unsigned int index)
{
    unsigned int i;
    if (item == NULL || item->images <= index || item->seq == 0UL) return NULL;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        const oc_chat_thumb *thumb;
        thumb = &thumbs->items[i];
        if (thumb->state == OC_CHAT_THUMB_MATCHED && thumb->seq == item->seq &&
            thumb->index == index && keys_match(thumb->session_key, session_key))
            return (thumb->by_ref ? ref_fits(thumb, item) :
                thumb->by_key ? key_fits(thumb, item) : item_fits(thumb, item)) ? thumb : NULL;
    }
    return NULL;
}

int oc_chat_thumbs_wants(const oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item)
{
    return oc_chat_thumbs_wants_at(thumbs, session_key, item, 0U);
}

int oc_chat_thumbs_wants_at(const oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index)
{
    unsigned long hash;
    unsigned int i;
    if (item == NULL || session_key == NULL || session_key[0] == '\0' || item->images <= index ||
        item->seq == 0UL || oc_history_item_media(item, index)[0] == '\0' ||
        item->message_id[0] == '\0')
        return 0;
    if (oc_chat_thumbs_for_item_at(thumbs, session_key, item, index) != NULL) return 0;
    /* Full: no load whose failure could not be remembered (#28). */
    if (thumbs->failed_count >= OC_CHAT_THUMBS_FAILED_MAX) return 0;
    hash = failure_hash(session_key, item, index);
    for (i = 0U; i < thumbs->failed_count; i++)
        if (thumbs->failed[i] == hash) return 0;
    return 1;
}

void oc_chat_thumbs_building(oc_chat_thumbs *thumbs)
{
    thumbs->built = thumbs->clock;
}

int oc_chat_thumbs_room(const oc_chat_thumbs *thumbs)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        const oc_chat_thumb *item;
        item = &thumbs->items[i];
        if (item->state == OC_CHAT_THUMB_FREE || item->state == OC_CHAT_THUMB_REFUSED) return 1;
        /* Written or matched and not named by the shown text. */
        if ((item->state == OC_CHAT_THUMB_WRITTEN || item->state == OC_CHAT_THUMB_MATCHED) &&
            item->used <= thumbs->built)
            return 1;
    }
    return 0;
}

unsigned long oc_chat_thumbs_adopt_loaded(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned char *rgb, unsigned int width, unsigned int height)
{
    return oc_chat_thumbs_adopt_loaded_at(thumbs, session_key, item, 0U, rgb, width, height);
}

unsigned long oc_chat_thumbs_adopt_loaded_at(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index, unsigned char *rgb, unsigned int width,
    unsigned int height)
{
    oc_chat_thumb *thumb;
    unsigned long id;
    unsigned int i;
    if (rgb == NULL) return 0UL;
    if (item == NULL || item->message_id[0] == '\0' || item->images <= index ||
        oc_history_item_media(item, index)[0] == '\0' || !oc_chat_thumbs_room(thumbs)) {
        if (thumbs->release != NULL)
            thumbs->release(thumbs->release_user, rgb, (unsigned long)width * height * 3UL);
        return 0UL;
    }
    id = OC_CHAT_THUMBS_REMOTE_ID + (++thumbs->next_remote & 0x3FFFFFFFUL);
    if (!oc_chat_thumbs_adopt(thumbs, id, session_key, rgb, width, height, 0UL, 0UL)) return 0UL;
    thumb = NULL;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state == OC_CHAT_THUMB_DRAFT && thumbs->items[i].id == id)
            thumb = &thumbs->items[i];
    if (thumb == NULL) return 0UL;
    thumb->state = OC_CHAT_THUMB_MATCHED;
    thumb->by_ref = 1;
    thumb->seq = item->seq;
    thumb->index = index;
    strcpy(thumb->message_id, item->message_id);
    thumb->source_hash = text_hash(oc_history_item_media(item, index), 2166136261UL);
    return id;
}

void oc_chat_thumbs_load_failed(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item)
{
    oc_chat_thumbs_load_failed_at(thumbs, session_key, item, 0U);
}

void oc_chat_thumbs_load_failed_at(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index)
{
    unsigned long hash;
    unsigned int i;
    if (item == NULL) return;
    hash = failure_hash(session_key, item, index);
    for (i = 0U; i < thumbs->failed_count; i++)
        if (thumbs->failed[i] == hash) return;
    /* Never overwritten: a forgotten failure would be asked for again. When
     * full, oc_chat_thumbs_wants_at starts no further load. */
    if (thumbs->failed_count < OC_CHAT_THUMBS_FAILED_MAX)
        thumbs->failed[thumbs->failed_count++] = hash;
}

unsigned long oc_chat_thumbs_start_ended(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index, int result, unsigned int *deferred)
{
    unsigned long wait;
    unsigned int step;
    if (result == OC_CHAT_THUMBS_START_STARTED) {
        *deferred = 0U;
        return 0UL;
    }
    if (result != OC_CHAT_THUMBS_START_DEFERRED) {
        oc_chat_thumbs_load_failed_at(thumbs, session_key, item, index);
        return 0UL;
    }
    if (*deferred < OC_CHAT_THUMBS_DEFERRED_MAX) (*deferred)++;
    wait = OC_CHAT_THUMBS_RETRY_MIN;
    for (step = 1U; step < *deferred && wait < OC_CHAT_THUMBS_RETRY_MAX; step++) wait *= 2UL;
    return wait < OC_CHAT_THUMBS_RETRY_MAX ? wait : OC_CHAT_THUMBS_RETRY_MAX;
}

void oc_chat_thumbs_drop_session(oc_chat_thumbs *thumbs, const char *session_key)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state != OC_CHAT_THUMB_FREE &&
            keys_match(thumbs->items[i].session_key, session_key))
            free_item(thumbs, &thumbs->items[i]);
}

void oc_chat_thumbs_clear(oc_chat_thumbs *thumbs)
{
    unsigned int i;
    thumbs->failed_count = 0U;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (thumbs->items[i].state != OC_CHAT_THUMB_FREE) free_item(thumbs, &thumbs->items[i]);
}
