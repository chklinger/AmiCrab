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

static unsigned int add_run(
    oc_chat_activity *activity,
    const char *key,
    const char *run,
    int children,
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
    activity->runs[slot].children = children;
    activity->runs[slot].aggregate = 0;
    copy_into(activity->runs[slot].key, sizeof(activity->runs[slot].key), key);
    copy_into(activity->runs[slot].run, sizeof(activity->runs[slot].run), run);
    activity->runs[slot].seen = now;
    activity->runs[slot].report = report;
    return slot;
}

/* Removes the run-less roster facts of key's own run observed before
 * report; a children fact is not the chat's run and stays. */
static int drop_roster_facts(oc_chat_activity *activity, const char *key, unsigned long report)
{
    unsigned int i;
    int changed;
    changed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used || entry->children || entry->run[0] != '\0' ||
            entry->report >= report || !oc_chat_session_keys_match(entry->key, key))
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

static int any_children_fact(const oc_chat_activity *activity)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (activity->runs[i].used && activity->runs[i].children) return 1;
    }
    return 0;
}

/* A fact of key's own run (signal or roster), not a children fact. */
/* #116: the other known runs of key take the aggregate; 1 if any. */
static int pass_aggregate(oc_chat_activity *activity, const char *key)
{
    unsigned int i;
    int passed;
    passed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used || entry->children || !oc_chat_session_keys_match(entry->key, key))
            continue;
        entry->aggregate = 1;
        passed = 1;
    }
    return passed;
}

static int own_fact(const oc_chat_activity *activity, const char *key)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (activity->runs[i].used && !activity->runs[i].children &&
            oc_chat_session_keys_match(activity->runs[i].key, key))
            return 1;
    }
    return 0;
}

/* A roster row of key says linked children work (1) or not (0). */
static int roster_children(oc_chat_activity *activity, const char *key, int working,
    unsigned long stamp, unsigned long now)
{
    unsigned int i;
    int changed;
    changed = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used || !entry->children || !oc_chat_session_keys_match(entry->key, key))
            continue;
        if (working) {
            /* Confirmed again. */
            entry->seen = now;
            if (stamp > entry->report) entry->report = stamp;
            return 0;
        }
        /* No child works at the snapshot: a fact from an older (or the
         * same) snapshot is over; one confirmed by a newer roster stays. */
        if (entry->report > stamp) continue;
        entry->used = 0;
        activity->expired++;
        changed = 1;
    }
    if (!working) return changed;
    add_run(activity, key, "", 1, stamp, now);
    activity->started++;
    return 1;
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
    int held;
    if (activity == NULL || key == NULL || run == NULL) return 0;
    /* Any run end (a helper's included, which is never stored) may be the
     * last working child of a chat shown with a children fact: read the
     * roster soon instead of waiting for the regular check. */
    if (kind == OC_CHAT_RUN_SIGNAL_END && key[0] != '\0' && run[0] != '\0' &&
        any_children_fact(activity))
        activity->check_pending = 1;
    /* A helper (subagent) run started: its parent's row will say so, and a
     * parent that yields right after would otherwise leave no fact that
     * ever asks for a roster. One check, only while no children fact is
     * known (the regular check covers further parents). */
    if (kind == OC_CHAT_RUN_SIGNAL_ACTIVE && run[0] != '\0' && run_key(key) &&
        !any_children_fact(activity))
        activity->check_pending = 1;
    if (!usable(key, run) || run[0] == '\0') return 0;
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
        /* A concrete run replaces the chat's run-less roster fact; the
         * Gateway's aggregate behind that fact stays with it (#116). */
        held = drop_roster_facts(activity, key, report + 1UL);
        slot = (int)add_run(activity, key, run, 0, report, now);
        activity->runs[slot].aggregate = held;
        activity->started++;
        return 1;
    }
    if (kind != OC_CHAT_RUN_SIGNAL_END) return 0;
    remember_end(activity, key, run, report);
    changed = drop_roster_facts(activity, key, report);
    held = 0;
    slot = find_run(activity, key, run);
    if (slot >= 0) {
        held = activity->runs[slot].aggregate;
        activity->runs[slot].used = 0;
        activity->finished++;
        changed = 1;
    }
    if (held) {
        /* #116: another owner the aggregate counted may still work. Another
         * known run of the chat takes the aggregate on; otherwise a run-less
         * fact (this end's report, so only a later roster decides) waits
         * for the check asked for now. */
        if (!pass_aggregate(activity, key)) {
            (void)add_run(activity, key, "", 0, report, now);
            activity->held++;
        }
        activity->check_pending = 1;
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
        /* Linked children, independent of the chat's own run state. */
        if (roster_children(activity, key,
                (entries[row].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) != 0U, stamp, now))
            changed = 1;
        if ((entries[row].flags & (OC_CHAT_SESSION_RUNNING | OC_CHAT_SESSION_IDLE)) == 0U)
            continue;
        if ((entries[row].flags & OC_CHAT_SESSION_RUNNING) != 0U) {
            if (ended_after(activity, key, stamp)) continue;
            if (own_fact(activity, key)) {
                /* Confirmed again: the stale clock restarts, and the
                 * Gateway's aggregate now backs these runs (#116). */
                for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
                    if (activity->runs[i].used && !activity->runs[i].children &&
                        oc_chat_session_keys_match(activity->runs[i].key, key)) {
                        activity->runs[i].seen = now;
                        activity->runs[i].aggregate = 1;
                    }
                }
                continue;
            }
            add_run(activity, key, "", 0, stamp, now);
            changed = 1;
            continue;
        }
        /* Own run idle at the snapshot: what was seen before its request is
         * over; later evidence and the children fact stay. */
        for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
            oc_chat_activity_run *entry;
            entry = &activity->runs[i];
            if (!entry->used || entry->children || entry->report > stamp ||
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

oc_chat_activity_shown oc_chat_activity_state(
    const oc_chat_activity *activity,
    const oc_chat_outbox *box,
    const char *key)
{
    unsigned int i;
    int aggregate_only;
    if (oc_chat_activity_own(box, key)) return OC_CHAT_ACTIVITY_KNOWN;
    if (activity == NULL || key == NULL || key[0] == '\0') return OC_CHAT_ACTIVITY_NONE;
    aggregate_only = 0;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        const oc_chat_activity_run *entry;
        entry = &activity->runs[i];
        if (!entry->used || !oc_chat_session_keys_match(entry->key, key)) continue;
        if (entry->children || entry->run[0] != '\0') return OC_CHAT_ACTIVITY_KNOWN;
        aggregate_only = 1;
    }
    return aggregate_only ? OC_CHAT_ACTIVITY_UNIDENTIFIED : OC_CHAT_ACTIVITY_NONE;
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
    int helper;
    if (gate == NULL || key == NULL || run == NULL || key[0] == '\0' || run[0] == '\0' ||
        !fits(key, OC_CHAT_OUTBOX_KEY_CAPACITY) || !fits(run, OC_CHAT_OUTBOX_RUN_CAPACITY))
        return 0;
    /* A subagent run is only a roster hint on the window side: its start
     * once, its end, never its ongoing activity. */
    helper = run_key(key);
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
        if (helper || (now >= gate->entries[slot].reported &&
            now - gate->entries[slot].reported < OC_CHAT_RUN_ACTIVITY_INTERVAL_S))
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
