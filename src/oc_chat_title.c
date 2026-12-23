#include "openclaw/oc_chat_title.h"

#include <string.h>

/* Waits after check 1, 2, 3, 4 (and after the last, before giving up). */
static const unsigned long retry_s[OC_CHAT_TITLE_CHECKS] = { 5UL, 10UL, 20UL, 40UL, 40UL };

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int starts_with_ci(const char *text, const char *prefix)
{
    while (*prefix != '\0') {
        if (lower((unsigned char)*text) != *prefix) return 0;
        text++;
        prefix++;
    }
    return 1;
}

void oc_chat_title_init(oc_chat_title *title)
{
    if (title == NULL) return;
    memset(title, 0, sizeof(*title));
}

void oc_chat_title_reset(oc_chat_title *title)
{
    if (title == NULL) return;
    memset(title->watches, 0, sizeof(title->watches));
    title->count = 0U;
}

int oc_chat_title_key(const char *key)
{
    const char *rest;
    if (key == NULL) return 0;
    while (*key == ' ' || *key == '\t') key++;
    rest = key;
    if (starts_with_ci(key, "agent:")) {
        const char *colon;
        colon = strchr(key + 6, ':');
        /* "agent:" needs a non-empty agent id and a rest. */
        if (colon == NULL || colon == key + 6) return 0;
        rest = colon + 1;
    }
    return (starts_with_ci(rest, "ios-") && rest[4] != '\0') ||
        (starts_with_ci(rest, "node-") && rest[5] != '\0') ||
        (starts_with_ci(rest, "dashboard:") && rest[10] != '\0');
}

static int find(const oc_chat_title *title, const char *key)
{
    unsigned int i;
    for (i = 0U; i < title->count; i++)
        if (oc_session_keys_equal(title->watches[i].key, key)) return (int)i;
    return -1;
}

static void drop(oc_chat_title *title, unsigned int index)
{
    title->count--;
    if (index != title->count)
        memmove(&title->watches[index], &title->watches[index + 1U],
            (title->count - index) * sizeof(title->watches[0]));
    memset(&title->watches[title->count], 0, sizeof(title->watches[0]));
}

int oc_chat_title_sent(oc_chat_title *title, const char *key,
    const oc_chat_session_entry *row, unsigned long now)
{
    oc_chat_title_watch *watch;
    unsigned int i;
    unsigned int slot;
    if (title == NULL || key == NULL || !oc_chat_title_key(key) ||
        strlen(key) >= sizeof(title->watches[0].key))
        return 0;
    if (row != NULL && (row->flags & OC_CHAT_SESSION_NAMED) != 0U) return 0;
    /* A further message of a watched chat keeps its schedule. */
    if (find(title, key) >= 0) return 1;
    if (title->count < OC_CHAT_TITLE_WATCHES) {
        slot = title->count++;
    } else {
        /* Full: the watch closest to giving up makes room. */
        slot = 0U;
        for (i = 1U; i < title->count; i++)
            if (title->watches[i].checks > title->watches[slot].checks) slot = i;
        title->given_up++;
    }
    watch = &title->watches[slot];
    memset(watch, 0, sizeof(*watch));
    strcpy(watch->key, key);
    watch->due = now + OC_CHAT_TITLE_FIRST_S;
    watch->since = now;
    title->armed++;
    return 1;
}

void oc_chat_title_run_end(oc_chat_title *title, const char *key, unsigned long now)
{
    int index;
    oc_chat_title_watch *watch;
    if (title == NULL || key == NULL) return;
    index = find(title, key);
    if (index < 0) return;
    watch = &title->watches[index];
    if (watch->ended) return;
    watch->ended = 1;
    /* Only an unchecked watch moves: a running retry keeps its backoff. */
    if (watch->checks == 0U && watch->due > now + OC_CHAT_TITLE_AFTER_END_S)
        watch->due = now + OC_CHAT_TITLE_AFTER_END_S;
}

unsigned long oc_chat_title_retry_s(unsigned int checks)
{
    if (checks == 0U) return OC_CHAT_TITLE_FIRST_S;
    if (checks > OC_CHAT_TITLE_CHECKS) checks = OC_CHAT_TITLE_CHECKS;
    return retry_s[checks - 1U];
}

int oc_chat_title_tick(oc_chat_title *title, unsigned long now)
{
    unsigned int i;
    int changed;
    if (title == NULL) return 0;
    changed = 0;
    i = 0U;
    while (i < title->count) {
        const oc_chat_title_watch *watch;
        watch = &title->watches[i];
        if ((watch->checks >= OC_CHAT_TITLE_CHECKS && now >= watch->due) ||
            now >= watch->since + OC_CHAT_TITLE_LIMIT_S) {
            drop(title, i);
            title->given_up++;
            changed = 1;
            continue;
        }
        i++;
    }
    return changed;
}

int oc_chat_title_due(const oc_chat_title *title, unsigned long now)
{
    unsigned int i;
    if (title == NULL) return 0;
    for (i = 0U; i < title->count; i++)
        if (title->watches[i].checks < OC_CHAT_TITLE_CHECKS && now >= title->watches[i].due)
            return 1;
    return 0;
}

void oc_chat_title_check_started(oc_chat_title *title, unsigned long now)
{
    unsigned int i;
    oc_chat_title_watch *watch;
    if (title == NULL) return;
    for (i = 0U; i < title->count; i++) {
        watch = &title->watches[i];
        if (watch->checks >= OC_CHAT_TITLE_CHECKS || now < watch->due) continue;
        watch->checks++;
        watch->due = now + oc_chat_title_retry_s(watch->checks);
        title->checked++;
    }
}

static int retitle(oc_session_roster *roster, const oc_chat_session_entry *row)
{
    unsigned int i;
    oc_chat_session_entry *entry;
    const unsigned int name_flags = OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_NAMED;
    if (roster == NULL) return 0;
    for (i = 0U; i < roster->count; i++) {
        entry = &roster->entries[i];
        if (!oc_session_keys_equal(entry->key, row->key)) continue;
        if (strcmp(entry->label, row->label) == 0 &&
            (entry->flags & name_flags) == (row->flags & name_flags))
            return 0;
        memcpy(entry->label, row->label, sizeof(entry->label));
        entry->flags = (entry->flags & ~name_flags) | (row->flags & name_flags);
        return 1;
    }
    return 0;
}

int oc_chat_title_apply(oc_chat_title *title, oc_session_roster *roster,
    const oc_chat_session_entry *page, unsigned int count)
{
    unsigned int i;
    unsigned int r;
    int changed;
    if (title == NULL || page == NULL) return 0;
    changed = 0;
    i = 0U;
    while (i < title->count) {
        const oc_chat_session_entry *row;
        row = NULL;
        for (r = 0U; r < count; r++)
            if (oc_session_keys_equal(page[r].key, title->watches[i].key)) {
                row = &page[r];
                break;
            }
        if (row != NULL && (row->flags & OC_CHAT_SESSION_NAMED) != 0U) {
            if (retitle(roster, row)) changed = 1;
            drop(title, i);
            title->named++;
            continue;
        }
        i++;
    }
    return changed;
}

void oc_chat_title_forget(oc_chat_title *title, const char *key)
{
    int index;
    if (title == NULL || key == NULL) return;
    index = find(title, key);
    if (index >= 0) drop(title, (unsigned int)index);
}

unsigned int oc_chat_title_count(const oc_chat_title *title)
{
    return title == NULL ? 0U : title->count;
}

int oc_chat_title_watching(const oc_chat_title *title, const char *key)
{
    return title != NULL && key != NULL && find(title, key) >= 0;
}
