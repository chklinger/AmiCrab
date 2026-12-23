#include <string.h>

#include "openclaw/oc_chat_activity.h"

static int fits(const char *text, size_t capacity)
{
    return text != NULL && strlen(text) < capacity;
}

static void copy_into(char *output, size_t capacity, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

/* "subagent:..." or "agent:<id>:subagent:...": never a sidebar row. */
static int run_key(const char *key)
{
    const char *at;
    if (strncmp(key, "subagent:", 9U) == 0) return 1;
    if (strncmp(key, "agent:", 6U) != 0) return 0;
    at = strchr(key + 6, ':');
    return at != NULL && strncmp(at + 1, "subagent:", 9U) == 0;
}

static int same_run(const char *left_key, const char *left_run, const char *key, const char *run)
{
    return strcmp(left_run, run) == 0 && oc_chat_session_keys_match(left_key, key);
}

static int usable(const char *key, const char *run)
{
    return key != NULL && run != NULL && key[0] != '\0' &&
        fits(key, OC_CHAT_OUTBOX_KEY_CAPACITY) && fits(run, OC_CHAT_OUTBOX_RUN_CAPACITY) &&
        !run_key(key);
}

void oc_chat_activity_init(oc_chat_activity *activity)
{
    if (activity != NULL) memset(activity, 0, sizeof(*activity));
}

void oc_chat_activity_reset(oc_chat_activity *activity)
{
    oc_chat_activity_init(activity);
}

static int find_run(const oc_chat_activity *activity, const char *key, const char *run)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        const oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (entry->used && same_run(entry->key, entry->run, key, run)) return (int)i;
    }
    return -1;
}

static void add_run(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    unsigned long report,
    unsigned long now)
{
    unsigned int i;
    unsigned int slot;
    slot = OC_CHAT_ACTIVITY_RUNS;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (!activity->runs[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == OC_CHAT_ACTIVITY_RUNS) {
        /* Full: the fact with the oldest evidence gives way. */
        slot = 0U;
        for (i = 1U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
            if (activity->runs[i].seen < activity->runs[slot].seen) slot = i;
        }
        activity->evicted++;
    }
    activity->runs[slot].used = 1;
    copy_into(activity->runs[slot].key, sizeof(activity->runs[slot].key), key);
    copy_into(activity->runs[slot].run, sizeof(activity->runs[slot].run), run);
    activity->runs[slot].seen = now;
    activity->runs[slot].report = report;
}

/* Removes the run-less roster facts of key observed before report. */
static int drop_roster_facts(oc_chat_activity *activity, const char *key, unsigned long report)
{
    unsigned int i;
    int changed;
    changed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used || entry->run[0] != '\0' || entry->report >= report ||
            !oc_chat_session_keys_match(entry->key, key))
            continue;
        entry->used = 0;
        changed = 1;
    }
    return changed;
}

static int recently_ended(const oc_chat_activity *activity, const char *key, const char *run)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ACTIVITY_ENDED; i++) {
        const oc_chat_activity_end *end;
        end = &activity->ended[i];
        if (end->used && same_run(end->key, end->run, key, run)) return 1;
    }
    return 0;
}

static void remember_end(oc_chat_activity *activity, const char *key, const char *run,
    unsigned long report)
{
    unsigned int i;
    oc_chat_activity_end *end;
    for (i = 0U; i < OC_CHAT_ACTIVITY_ENDED; i++) {
        end = &activity->ended[i];
        if (end->used && same_run(end->key, end->run, key, run)) {
            if (report > end->report) end->report = report;
            return;
        }
    }
    end = &activity->ended[activity->ended_next];
    activity->ended_next = (activity->ended_next + 1U) % OC_CHAT_ACTIVITY_ENDED;
    end->used = 1;
    copy_into(end->key, sizeof(end->key), key);
    copy_into(end->run, sizeof(end->run), run);
    end->report = report;
}

int oc_chat_activity_signal(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    oc_chat_run_signal_kind kind,
    unsigned long report,
    unsigned long now)
{
    int slot;
    int changed;
    if (activity == NULL || !usable(key, run) || run[0] == '\0') return 0;
    if (kind == OC_CHAT_RUN_SIGNAL_ACTIVE) {
        if (recently_ended(activity, key, run)) {
            activity->ignored++;
            return 0;
        }
        slot = find_run(activity, key, run);
        if (slot >= 0) {
            activity->runs[slot].seen = now;
            activity->runs[slot].report = report;
            return 0;
        }
        /* A concrete run replaces the chat's run-less roster fact. */
        (void)drop_roster_facts(activity, key, report + 1UL);
        add_run(activity, key, run, report, now);
        activity->started++;
        return 1;
    }
    if (kind != OC_CHAT_RUN_SIGNAL_END) return 0;
    remember_end(activity, key, run, report);
    changed = drop_roster_facts(activity, key, report);
    slot = find_run(activity, key, run);
    if (slot >= 0) {
        activity->runs[slot].used = 0;
        activity->finished++;
        changed = 1;
    }
    return changed;
}

void oc_chat_activity_own_end(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    unsigned long report)
{
    if (activity == NULL || !usable(key, run) || run[0] == '\0') return;
    remember_end(activity, key, run, report);
}

/* An END of key that arrived after the roster request (report > stamp). */
static int ended_after(const oc_chat_activity *activity, const char *key, unsigned long stamp)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ACTIVITY_ENDED; i++) {
        const oc_chat_activity_end *end;
        end = &activity->ended[i];
        if (end->used && end->report > stamp && oc_chat_session_keys_match(end->key, key))
            return 1;
    }
    return 0;
}

int oc_chat_activity_roster(
    oc_chat_activity *activity,
    const oc_chat_session_entry *entries,
    unsigned int count,
    unsigned long stamp,
    unsigned long now)
{
    unsigned int row;
    unsigned int i;
    int changed;
    if (activity == NULL || entries == NULL) return 0;
    changed = 0;
    for (row = 0U; row < count; row++) {
        const char *key;
        key = entries[row].key;
        if (!usable(key, "")) continue;
        if ((entries[row].flags & (OC_CHAT_SESSION_RUNNING | OC_CHAT_SESSION_IDLE)) == 0U)
            continue;
        if ((entries[row].flags & OC_CHAT_SESSION_RUNNING) != 0U) {
            if (ended_after(activity, key, stamp)) continue;
            if (oc_chat_activity_foreign(activity, key)) {
                /* Confirmed again: the stale clock restarts. */
                for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
                    if (activity->runs[i].used &&
                        oc_chat_session_keys_match(activity->runs[i].key, key))
                        activity->runs[i].seen = now;
                }
                continue;
            }
            add_run(activity, key, "", stamp, now);
            changed = 1;
            continue;
        }
        /* Idle at the snapshot: what was seen before its request is over;
         * later evidence stays. */
        for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
            oc_chat_activity_run *entry;
            entry = &activity->runs[i];
            if (!entry->used || entry->report > stamp ||
                !oc_chat_session_keys_match(entry->key, key))
                continue;
            entry->used = 0;
            activity->expired++;
            changed = 1;
        }
    }
    return changed;
}

int oc_chat_activity_check_due(const oc_chat_activity *activity, unsigned long now)
{
    unsigned int i;
    if (activity == NULL) return 0;
    if (activity->check_pending) return 1;
    if (activity->checked != 0UL && now >= activity->checked &&
        now - activity->checked < OC_CHAT_ACTIVITY_CHECK_S)
        return 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        const oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (entry->used && now >= entry->seen && now - entry->seen >= OC_CHAT_ACTIVITY_CHECK_S)
            return 1;
    }
    return 0;
}

void oc_chat_activity_check_started(oc_chat_activity *activity, unsigned long now)
{
    if (activity == NULL) return;
    activity->checked = now != 0UL ? now : 1UL;
    activity->check_pending = 0;
    activity->checks++;
}

void oc_chat_activity_check_soon(oc_chat_activity *activity)
{
    if (activity != NULL) activity->check_pending = 1;
}

int oc_chat_activity_check_wanted(const oc_chat_activity *activity)
{
    return activity != NULL && activity->check_pending;
}

int oc_chat_activity_tick(oc_chat_activity *activity, unsigned long now)
{
    unsigned int i;
    int changed;
    if (activity == NULL) return 0;
    changed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used) continue;
        /* A clock that went backwards restarts the wait instead of
         * keeping the fact forever. */
        if (now < entry->seen) entry->seen = now;
        if (now - entry->seen < OC_CHAT_ACTIVITY_STALE_S) continue;
        entry->used = 0;
        activity->expired++;
        changed = 1;
    }
    return changed;
}

int oc_chat_activity_link_lost(oc_chat_activity *activity)
{
    unsigned int i;
    int changed;
    if (activity == NULL) return 0;
    changed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (!activity->runs[i].used) continue;
        activity->runs[i].used = 0;
        activity->dropped++;
        changed = 1;
    }
    return changed;
}

unsigned int oc_chat_activity_count(const oc_chat_activity *activity)
{
    unsigned int i;
    unsigned int count;
    count = 0U;
    if (activity == NULL) return 0U;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (activity->runs[i].used) count++;
    }
    return count;
}

int oc_chat_activity_foreign(const oc_chat_activity *activity, const char *key)
{
    unsigned int i;
    if (activity == NULL || key == NULL || key[0] == '\0') return 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (activity->runs[i].used && oc_chat_session_keys_match(activity->runs[i].key, key))
            return 1;
    }
    return 0;
}

int oc_chat_activity_own(const oc_chat_outbox *box, const char *key)
{
    unsigned int i;
    if (box == NULL || key == NULL || key[0] == '\0') return 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (box->entries[i].state == OC_CHAT_OUTBOX_WAITING &&
            oc_chat_session_keys_match(box->entries[i].session_key, key))
            return 1;
    }
    return 0;
}

int oc_chat_activity_running(
    const oc_chat_activity *activity,
    const oc_chat_outbox *box,
    const char *key)
{
    return oc_chat_activity_own(box, key) || oc_chat_activity_foreign(activity, key);
}

/* --- worker side --------------------------------------------------------- */

void oc_chat_activity_gate_reset(oc_chat_activity_gate *gate)
{
    if (gate != NULL) memset(gate, 0, sizeof(*gate));
}

int oc_chat_activity_gate_pass(
    oc_chat_activity_gate *gate,
    const char *key,
    const char *run,
    oc_chat_run_signal_kind kind,
    unsigned long now)
{
    unsigned int i;
    unsigned int slot;
    if (gate == NULL || !usable(key, run) || run[0] == '\0') return 0;
    slot = OC_CHAT_ACTIVITY_RUNS;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (gate->entries[i].used &&
            same_run(gate->entries[i].key, gate->entries[i].run, key, run)) {
            slot = i;
            break;
        }
    }
    if (kind == OC_CHAT_RUN_SIGNAL_END) {
        if (slot < OC_CHAT_ACTIVITY_RUNS) gate->entries[slot].used = 0;
        return 1;
    }
    if (kind != OC_CHAT_RUN_SIGNAL_ACTIVE) return 0;
    if (slot < OC_CHAT_ACTIVITY_RUNS) {
        if (now >= gate->entries[slot].reported &&
            now - gate->entries[slot].reported < OC_CHAT_RUN_ACTIVITY_INTERVAL_S)
            return 0;
        gate->entries[slot].reported = now;
        return 1;
    }
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (!gate->entries[i].used) {
            slot = i;
            break;
        }
    }
    if (slot == OC_CHAT_ACTIVITY_RUNS) {
        slot = 0U;
        for (i = 1U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
            if (gate->entries[i].reported < gate->entries[slot].reported) slot = i;
        }
    }
    gate->entries[slot].used = 1;
    copy_into(gate->entries[slot].key, sizeof(gate->entries[slot].key), key);
    copy_into(gate->entries[slot].run, sizeof(gate->entries[slot].run), run);
    gate->entries[slot].reported = now;
    return 1;
}
