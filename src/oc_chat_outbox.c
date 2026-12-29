#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_outbox.h"

static int fits(const char *text, size_t capacity)
{
    return text != NULL && strlen(text) < capacity;
}

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    if (text == NULL) text = "";
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

static int keys_match(const char *left, const char *right)
{
    if (left == NULL || right == NULL || left[0] == '\0' || right[0] == '\0') return 0;
    return oc_chat_session_keys_match(left, right);
}

static void free_entry(oc_chat_outbox_entry *entry)
{
    /* The text may be private; it never outlives its message. */
    memset(entry, 0, sizeof(*entry));
    entry->state = OC_CHAT_OUTBOX_FREE;
}

static int in_flight(oc_chat_outbox_state state)
{
    return state == OC_CHAT_OUTBOX_SENDING || state == OC_CHAT_OUTBOX_WAITING ||
        state == OC_CHAT_OUTBOX_UNCERTAIN || state == OC_CHAT_OUTBOX_HELD;
}

void oc_chat_outbox_init(oc_chat_outbox *box)
{
    unsigned int i;
    if (box == NULL) return;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) free_entry(&box->entries[i]);
    box->next_order = 1UL;
}

oc_chat_outbox_result oc_chat_outbox_enqueue(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long now,
    unsigned int *index)
{
    return oc_chat_outbox_enqueue_with(box, session_key, text, 0UL, now, index);
}

oc_chat_outbox_result oc_chat_outbox_enqueue_with(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long attachment,
    unsigned long now,
    unsigned int *index)
{
    unsigned int i;
    unsigned int same;
    unsigned int slot;
    /* Without a picture an empty text is no message. */
    if (box == NULL || session_key == NULL || session_key[0] == '\0' || text == NULL ||
        (text[0] == '\0' && attachment == 0UL) || !fits(session_key, OC_CHAT_OUTBOX_KEY_CAPACITY))
        return OC_CHAT_OUTBOX_INVALID;
    if (!fits(text, OC_CHAT_OUTBOX_TEXT_CAPACITY)) return OC_CHAT_OUTBOX_TOO_LONG;
    same = 0U;
    slot = OC_CHAT_OUTBOX_CAPACITY;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (box->entries[i].state == OC_CHAT_OUTBOX_FREE) {
            if (slot == OC_CHAT_OUTBOX_CAPACITY) slot = i;
        } else if (keys_match(box->entries[i].session_key, session_key)) {
            same++;
        }
    }
    if (same >= OC_CHAT_OUTBOX_PER_SESSION) return OC_CHAT_OUTBOX_SESSION_FULL;
    if (slot == OC_CHAT_OUTBOX_CAPACITY) return OC_CHAT_OUTBOX_FULL;
    free_entry(&box->entries[slot]);
    box->entries[slot].state = OC_CHAT_OUTBOX_QUEUED;
    box->entries[slot].order = box->next_order++;
    copy_bounded(box->entries[slot].session_key, sizeof(box->entries[slot].session_key), session_key);
    copy_bounded(box->entries[slot].text, sizeof(box->entries[slot].text), text);
    box->entries[slot].since = now;
    box->entries[slot].activity = now;
    box->entries[slot].attachment = attachment;
    if (index != NULL) *index = slot;
    return OC_CHAT_OUTBOX_OK;
}

oc_chat_outbox_result oc_chat_outbox_restore(
    oc_chat_outbox *box,
    const char *session_key,
    const char *text,
    unsigned long attachment,
    int maybe_written,
    unsigned long now,
    unsigned int *index)
{
    oc_chat_outbox_result result;
    unsigned int slot;
    result = oc_chat_outbox_enqueue_with(box, session_key, text, attachment, now, &slot);
    if (result != OC_CHAT_OUTBOX_OK) return result;
    box->entries[slot].state = OC_CHAT_OUTBOX_HELD;
    box->entries[slot].restored = 1;
    box->entries[slot].maybe_written = maybe_written != 0;
    if (index != NULL) *index = slot;
    return OC_CHAT_OUTBOX_OK;
}

/* A message that will still be written before later ones of its chat:
 * QUEUED, or HELD unless it may have been written already. */
static int unwritten(const oc_chat_outbox_entry *entry)
{
    return entry->state == OC_CHAT_OUTBOX_QUEUED ||
        (entry->state == OC_CHAT_OUTBOX_HELD && !entry->maybe_written);
}

/*
 * 1 when a message of the same chat is being written, or an older one of
 * it is still unwritten (order is kept). A running reply (WAITING) or an
 * unclear message (UNCERTAIN) holds nothing back (#122).
 */
static int chat_blocked(const oc_chat_outbox *box, unsigned int index)
{
    const oc_chat_outbox_entry *entry;
    unsigned int i;
    entry = &box->entries[index];
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        const oc_chat_outbox_entry *other;
        if (i == index) continue;
        other = &box->entries[i];
        if (other->state == OC_CHAT_OUTBOX_FREE || !keys_match(other->session_key, entry->session_key))
            continue;
        if (other->state == OC_CHAT_OUTBOX_SENDING) return 1;
        if (unwritten(other) && other->order < entry->order) return 1;
    }
    return 0;
}

int oc_chat_outbox_next(const oc_chat_outbox *box, unsigned int *index)
{
    unsigned int i;
    unsigned int best;
    if (box == NULL) return 0;
    best = OC_CHAT_OUTBOX_CAPACITY;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (box->entries[i].state != OC_CHAT_OUTBOX_QUEUED || chat_blocked(box, i)) continue;
        if (best == OC_CHAT_OUTBOX_CAPACITY || box->entries[i].order < box->entries[best].order)
            best = i;
    }
    if (best == OC_CHAT_OUTBOX_CAPACITY) return 0;
    if (index != NULL) *index = best;
    return 1;
}

int oc_chat_outbox_begin_send(oc_chat_outbox *box, unsigned int index, const char *run_id, unsigned long now)
{
    oc_chat_outbox_entry *entry;
    if (box == NULL || index >= OC_CHAT_OUTBOX_CAPACITY || run_id == NULL || run_id[0] == '\0' ||
        !fits(run_id, OC_CHAT_OUTBOX_RUN_CAPACITY))
        return 0;
    entry = &box->entries[index];
    if (entry->state != OC_CHAT_OUTBOX_QUEUED || chat_blocked(box, index)) return 0;
    entry->state = OC_CHAT_OUTBOX_SENDING;
    entry->reason = OC_CHAT_OUTBOX_REASON_NONE;
    copy_bounded(entry->run_id, sizeof(entry->run_id), run_id);
    entry->since = now;
    entry->activity = now;
    entry->ended_early = 0;
    entry->abort_requested = 0;
    return 1;
}

oc_chat_outbox_effect oc_chat_outbox_send_result(
    oc_chat_outbox *box,
    unsigned int index,
    oc_chat_send_result result,
    const char *ack_run_id,
    unsigned long now)
{
    oc_chat_outbox_entry *entry;
    if (box == NULL || index >= OC_CHAT_OUTBOX_CAPACITY) return OC_CHAT_OUTBOX_IGNORED;
    entry = &box->entries[index];
    if (entry->state != OC_CHAT_OUTBOX_SENDING) return OC_CHAT_OUTBOX_IGNORED;
    switch (result) {
    case OC_CHAT_SEND_RESULT_ACCEPTED:
        if (entry->ended_early) {
            free_entry(entry);
            return OC_CHAT_OUTBOX_ENDED;
        }
        if (ack_run_id != NULL && ack_run_id[0] != '\0' && fits(ack_run_id, OC_CHAT_OUTBOX_RUN_CAPACITY))
            copy_bounded(entry->run_id, sizeof(entry->run_id), ack_run_id);
        entry->state = OC_CHAT_OUTBOX_WAITING;
        entry->since = now;
        entry->activity = now;
        return OC_CHAT_OUTBOX_ACTIVE;
    case OC_CHAT_SEND_RESULT_UNSENT:
        /* Nothing was written, so a later attempt cannot duplicate it. */
        entry->run_id[0] = '\0';
        entry->attempts++;
        entry->state = entry->attempts >= OC_CHAT_OUTBOX_UNSENT_ATTEMPTS
            ? OC_CHAT_OUTBOX_HELD : OC_CHAT_OUTBOX_QUEUED;
        return OC_CHAT_OUTBOX_ACTIVE;
    case OC_CHAT_SEND_RESULT_UNCERTAIN:
        if (entry->ended_early) {
            /* Its run already ended: the message certainly arrived. */
            free_entry(entry);
            return OC_CHAT_OUTBOX_ENDED;
        }
        entry->state = OC_CHAT_OUTBOX_UNCERTAIN;
        entry->reason = OC_CHAT_OUTBOX_REASON_NO_ACK;
        entry->activity = now;
        return OC_CHAT_OUTBOX_ACTIVE;
    case OC_CHAT_SEND_RESULT_REJECTED:
    case OC_CHAT_SEND_RESULT_CANCELLED:
    default:
        free_entry(entry);
        return OC_CHAT_OUTBOX_ENDED;
    }
}

int oc_chat_outbox_find_run(
    const oc_chat_outbox *box,
    const char *session_key,
    const char *run_id,
    unsigned int *index)
{
    unsigned int i;
    if (box == NULL || run_id == NULL || run_id[0] == '\0') return 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        const oc_chat_outbox_entry *entry;
        entry = &box->entries[i];
        if (entry->state != OC_CHAT_OUTBOX_SENDING && entry->state != OC_CHAT_OUTBOX_WAITING &&
            entry->state != OC_CHAT_OUTBOX_UNCERTAIN)
            continue;
        if (strcmp(entry->run_id, run_id) != 0 || !keys_match(entry->session_key, session_key)) continue;
        if (index != NULL) *index = i;
        return 1;
    }
    return 0;
}

oc_chat_outbox_effect oc_chat_outbox_run_event(
    oc_chat_outbox *box,
    const char *session_key,
    const char *run_id,
    oc_chat_run_event_kind kind,
    unsigned long now,
    unsigned int *index)
{
    oc_chat_outbox_entry *entry;
    unsigned int slot;
    if (!oc_chat_outbox_find_run(box, session_key, run_id, &slot)) return OC_CHAT_OUTBOX_IGNORED;
    if (index != NULL) *index = slot;
    entry = &box->entries[slot];
    switch (kind) {
    case OC_CHAT_RUN_EVENT_ACTIVITY:
    case OC_CHAT_RUN_EVENT_ACCEPTED:
        entry->activity = now;
        /* A late ACK or event proves the run exists after all. */
        if (entry->state == OC_CHAT_OUTBOX_UNCERTAIN) {
            entry->state = OC_CHAT_OUTBOX_WAITING;
            entry->reason = OC_CHAT_OUTBOX_REASON_NONE;
        }
        return OC_CHAT_OUTBOX_ACTIVE;
    case OC_CHAT_RUN_EVENT_FINAL:
    case OC_CHAT_RUN_EVENT_ABORTED:
    case OC_CHAT_RUN_EVENT_ERROR:
    case OC_CHAT_RUN_EVENT_REJECTED:
        if (entry->state == OC_CHAT_OUTBOX_SENDING) {
            entry->ended_early = 1;
            entry->activity = now;
            return OC_CHAT_OUTBOX_DEFERRED;
        }
        free_entry(entry);
        return OC_CHAT_OUTBOX_ENDED;
    default:
        return OC_CHAT_OUTBOX_IGNORED;
    }
}

unsigned int oc_chat_outbox_tick(oc_chat_outbox *box, unsigned long now)
{
    unsigned int i;
    unsigned int changed;
    if (box == NULL) return 0U;
    changed = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        oc_chat_outbox_entry *entry;
        entry = &box->entries[i];
        if (entry->state != OC_CHAT_OUTBOX_WAITING) continue;
        /* A clock that went backwards restarts the wait instead of firing. */
        if (now < entry->activity) {
            entry->activity = now;
            continue;
        }
        if (now - entry->activity < OC_CHAT_OUTBOX_REPLY_TIMEOUT_S) continue;
        entry->state = OC_CHAT_OUTBOX_UNCERTAIN;
        entry->reason = OC_CHAT_OUTBOX_REASON_NO_REPLY;
        changed++;
    }
    return changed;
}

unsigned int oc_chat_outbox_link_lost(oc_chat_outbox *box, unsigned long now)
{
    unsigned int i;
    unsigned int changed;
    if (box == NULL) return 0U;
    changed = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        oc_chat_outbox_entry *entry;
        entry = &box->entries[i];
        if (entry->state != OC_CHAT_OUTBOX_WAITING) continue;
        entry->state = OC_CHAT_OUTBOX_UNCERTAIN;
        entry->reason = OC_CHAT_OUTBOX_REASON_LINK;
        entry->activity = now;
        changed++;
    }
    return changed;
}

int oc_chat_outbox_active(const oc_chat_outbox *box, const char *session_key, unsigned int *index)
{
    unsigned int i;
    unsigned int best;
    if (box == NULL || session_key == NULL) return 0;
    best = OC_CHAT_OUTBOX_CAPACITY;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (!in_flight(box->entries[i].state) || !keys_match(box->entries[i].session_key, session_key))
            continue;
        if (best == OC_CHAT_OUTBOX_CAPACITY || box->entries[i].order < box->entries[best].order) best = i;
    }
    if (best == OC_CHAT_OUTBOX_CAPACITY) return 0;
    if (index != NULL) *index = best;
    return 1;
}

int oc_chat_outbox_oldest(const oc_chat_outbox *box, const char *session_key,
    oc_chat_outbox_state state, unsigned int *index)
{
    unsigned int i;
    unsigned int best;
    if (box == NULL || session_key == NULL || state == OC_CHAT_OUTBOX_FREE) return 0;
    best = OC_CHAT_OUTBOX_CAPACITY;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (box->entries[i].state != state || !keys_match(box->entries[i].session_key, session_key))
            continue;
        if (best == OC_CHAT_OUTBOX_CAPACITY || box->entries[i].order < box->entries[best].order) best = i;
    }
    if (best == OC_CHAT_OUTBOX_CAPACITY) return 0;
    if (index != NULL) *index = best;
    return 1;
}

void oc_chat_outbox_abort_requested(oc_chat_outbox *box, unsigned int index)
{
    if (box == NULL || index >= OC_CHAT_OUTBOX_CAPACITY) return;
    if (box->entries[index].state == OC_CHAT_OUTBOX_FREE) return;
    box->entries[index].abort_requested = 1;
}

int oc_chat_outbox_release(
    oc_chat_outbox *box,
    const char *session_key,
    char *run_out,
    size_t run_capacity)
{
    unsigned int slot;
    oc_chat_outbox_entry *entry;
    if (run_out != NULL && run_capacity != 0U) run_out[0] = '\0';
    if (!oc_chat_outbox_oldest(box, session_key, OC_CHAT_OUTBOX_UNCERTAIN, &slot)) return 0;
    entry = &box->entries[slot];
    if (run_out != NULL && run_capacity != 0U) copy_bounded(run_out, run_capacity, entry->run_id);
    free_entry(entry);
    return 1;
}

unsigned int oc_chat_outbox_retry_held(oc_chat_outbox *box, const char *session_key)
{
    unsigned int i;
    unsigned int count;
    if (box == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        oc_chat_outbox_entry *entry;
        entry = &box->entries[i];
        if (entry->state != OC_CHAT_OUTBOX_HELD || entry->maybe_written) continue;
        /* After a reconnect only what was held in this run goes again; a
         * restored message waits for its chat's Senden. */
        if (session_key == NULL ? entry->restored : !keys_match(entry->session_key, session_key))
            continue;
        entry->state = OC_CHAT_OUTBOX_QUEUED;
        entry->attempts = 0U;
        entry->restored = 0;
        count++;
    }
    return count;
}

int oc_chat_outbox_discard(oc_chat_outbox *box, unsigned int index)
{
    if (box == NULL || index >= OC_CHAT_OUTBOX_CAPACITY) return 0;
    if (box->entries[index].state != OC_CHAT_OUTBOX_QUEUED &&
        box->entries[index].state != OC_CHAT_OUTBOX_HELD)
        return 0;
    free_entry(&box->entries[index]);
    return 1;
}

int oc_chat_outbox_parkable(const oc_chat_outbox *box)
{
    unsigned int i;
    if (box == NULL) return 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (box->entries[i].state != OC_CHAT_OUTBOX_FREE && box->entries[i].state != OC_CHAT_OUTBOX_QUEUED &&
            box->entries[i].state != OC_CHAT_OUTBOX_HELD)
            return 0;
    return 1;
}

unsigned int oc_chat_outbox_list(
    const oc_chat_outbox *box,
    const char *session_key,
    unsigned int *indexes,
    unsigned int capacity)
{
    unsigned int count;
    unsigned long last;
    if (box == NULL || session_key == NULL || indexes == NULL) return 0U;
    count = 0U;
    last = 0UL;
    /* Selection by order: at most OC_CHAT_OUTBOX_CAPACITY^2 comparisons. */
    while (count < capacity) {
        unsigned int i;
        unsigned int best;
        best = OC_CHAT_OUTBOX_CAPACITY;
        for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
            const oc_chat_outbox_entry *entry;
            entry = &box->entries[i];
            if (entry->state == OC_CHAT_OUTBOX_FREE || entry->order <= last ||
                !keys_match(entry->session_key, session_key))
                continue;
            if (best == OC_CHAT_OUTBOX_CAPACITY || entry->order < box->entries[best].order) best = i;
        }
        if (best == OC_CHAT_OUTBOX_CAPACITY) break;
        indexes[count++] = best;
        last = box->entries[best].order;
    }
    return count;
}

unsigned int oc_chat_outbox_queued(const oc_chat_outbox *box, const char *session_key)
{
    unsigned int i;
    unsigned int count;
    if (box == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (box->entries[i].state == OC_CHAT_OUTBOX_QUEUED &&
            keys_match(box->entries[i].session_key, session_key))
            count++;
    return count;
}

unsigned int oc_chat_outbox_used(const oc_chat_outbox *box)
{
    unsigned int i;
    unsigned int count;
    if (box == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (box->entries[i].state != OC_CHAT_OUTBOX_FREE) count++;
    return count;
}

/* --- worker side --------------------------------------------------------- */

void oc_chat_run_table_init(oc_chat_run_table *table)
{
    if (table != NULL) memset(table, 0, sizeof(*table));
}

int oc_chat_run_table_add(
    oc_chat_run_table *table,
    const char *session_key,
    const char *run_id,
    const char *request_id)
{
    unsigned int i;
    oc_chat_run_entry *entry;
    if (table == NULL || session_key == NULL || session_key[0] == '\0' || run_id == NULL ||
        run_id[0] == '\0' || request_id == NULL || !fits(session_key, OC_CHAT_OUTBOX_KEY_CAPACITY) ||
        !fits(run_id, OC_CHAT_OUTBOX_RUN_CAPACITY) || !fits(request_id, sizeof(entry->request_id)))
        return 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        entry = &table->entries[i];
        if (entry->used) continue;
        memset(entry, 0, sizeof(*entry));
        entry->used = 1;
        copy_bounded(entry->session_key, sizeof(entry->session_key), session_key);
        copy_bounded(entry->run_id, sizeof(entry->run_id), run_id);
        copy_bounded(entry->request_id, sizeof(entry->request_id), request_id);
        return 1;
    }
    return 0;
}

int oc_chat_run_table_find(const oc_chat_run_table *table, const char *session_key, const char *run_id)
{
    unsigned int i;
    if (table == NULL || run_id == NULL || run_id[0] == '\0') return -1;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        const oc_chat_run_entry *entry;
        entry = &table->entries[i];
        if (entry->used && strcmp(entry->run_id, run_id) == 0 && keys_match(entry->session_key, session_key))
            return (int)i;
    }
    return -1;
}

int oc_chat_run_table_find_request(const oc_chat_run_table *table, const char *request_id)
{
    unsigned int i;
    if (table == NULL || request_id == NULL || request_id[0] == '\0') return -1;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        const oc_chat_run_entry *entry;
        entry = &table->entries[i];
        if (entry->used && entry->request_id[0] != '\0' && strcmp(entry->request_id, request_id) == 0)
            return (int)i;
    }
    return -1;
}

void oc_chat_run_table_answered(oc_chat_run_table *table, int slot, const char *ack_run_id)
{
    oc_chat_run_entry *entry;
    if (table == NULL || slot < 0 || slot >= (int)OC_CHAT_OUTBOX_CAPACITY) return;
    entry = &table->entries[slot];
    if (!entry->used) return;
    entry->request_id[0] = '\0';
    if (ack_run_id == NULL) return;
    entry->acked = 1;
    if (ack_run_id[0] != '\0' && fits(ack_run_id, OC_CHAT_OUTBOX_RUN_CAPACITY))
        copy_bounded(entry->run_id, sizeof(entry->run_id), ack_run_id);
}

void oc_chat_run_table_remove(oc_chat_run_table *table, int slot)
{
    if (table == NULL || slot < 0 || slot >= (int)OC_CHAT_OUTBOX_CAPACITY) return;
    memset(&table->entries[slot], 0, sizeof(table->entries[slot]));
}

int oc_chat_run_table_activity_due(oc_chat_run_table *table, int slot, unsigned long now)
{
    oc_chat_run_entry *entry;
    if (table == NULL || slot < 0 || slot >= (int)OC_CHAT_OUTBOX_CAPACITY) return 0;
    entry = &table->entries[slot];
    if (!entry->used) return 0;
    if (entry->reported_valid && now >= entry->reported &&
        now - entry->reported < OC_CHAT_RUN_ACTIVITY_INTERVAL_S)
        return 0;
    entry->reported_valid = 1;
    entry->reported = now;
    return 1;
}

unsigned int oc_chat_run_table_count(const oc_chat_run_table *table)
{
    unsigned int i;
    unsigned int count;
    if (table == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (table->entries[i].used) count++;
    return count;
}
