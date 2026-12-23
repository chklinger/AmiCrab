#include <string.h>

#include "openclaw/oc_session_archive.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_session_tree.h"

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static int find_row(const oc_chat_session_entry *entries, unsigned int count, const char *key)
{
    unsigned int i;
    if (key == NULL || key[0] == '\0') return -1;
    for (i = 0U; i < count; i++) {
        if (oc_session_keys_equal(entries[i].key, key)) return (int)i;
    }
    return -1;
}

static int is_reserved(const oc_chat_session_entry *entry)
{
    return oc_session_key_is_main(entry->key) || (entry->flags & OC_CHAT_SESSION_MAIN) != 0U ||
        oc_session_keys_equal(entry->key, "global") || oc_session_keys_equal(entry->key, "unknown");
}

/*
 * Loaded chat rows below the target: direct children, and children of a
 * subagent run that is itself a direct child (the tree folds those up).
 * Runs are not counted; a running one makes the target ACTIVE instead.
 */
static unsigned int loaded_children(
    const oc_chat_session_entry *entries,
    unsigned int count,
    unsigned int target)
{
    unsigned int i;
    unsigned int found;
    found = 0U;
    for (i = 0U; i < count; i++) {
        int parent;
        if (i == target || entries[i].parent[0] == '\0' || oc_session_key_is_run(entries[i].key))
            continue;
        if (oc_session_keys_equal(entries[i].parent, entries[target].key)) {
            found++;
            continue;
        }
        if (!oc_session_key_is_run(entries[i].parent)) continue;
        parent = find_row(entries, count, entries[i].parent);
        if (parent >= 0 && (unsigned int)parent != target &&
                oc_session_keys_equal(entries[parent].parent, entries[target].key))
            found++;
    }
    return found;
}

oc_session_archive_verdict oc_session_archive_prepare(
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *key,
    int archive,
    int pending,
    oc_session_archive_target *target)
{
    const oc_chat_session_entry *entry;
    int index;
    unsigned int children;
    if (target != NULL) memset(target, 0, sizeof(*target));
    if (entries == NULL || target == NULL) return OC_SESSION_ARCHIVE_NOT_FOUND;
    index = find_row(entries, count, key);
    if (index < 0) return OC_SESSION_ARCHIVE_NOT_FOUND;
    entry = &entries[index];
    if (is_reserved(entry)) return OC_SESSION_ARCHIVE_PROTECTED;
    /* Only archiving reads the row's own state: a restore comes from the
     * archived list, and the Gateway checks expectedArchived anyway. */
    if (archive && (entry->flags & OC_CHAT_SESSION_ARCHIVED) != 0U)
        return OC_SESSION_ARCHIVE_WRONG_STATE;
    if (pending || (archive && (entry->flags & OC_CHAT_SESSION_ACTIVE) != 0U))
        return OC_SESSION_ARCHIVE_ACTIVE;
    if (entry->session_id[0] == '\0') return OC_SESSION_ARCHIVE_NO_IDENTITY;
    if (archive) {
        children = entry->child_count + loaded_children(entries, count, (unsigned int)index);
        if (children != 0U) {
            target->children = children;
            return OC_SESSION_ARCHIVE_HAS_CHILDREN;
        }
    } else if (entry->parent[0] != '\0' && find_row(entries, count, entry->parent) >= 0) {
        return OC_SESSION_ARCHIVE_PARENT_ARCHIVED;
    }
    copy_text(target->key, sizeof(target->key), entry->key);
    copy_text(target->session_id, sizeof(target->session_id), entry->session_id);
    copy_text(target->lifecycle, sizeof(target->lifecycle), entry->lifecycle);
    target->archive = archive != 0;
    return OC_SESSION_ARCHIVE_OK;
}

const char *oc_session_archive_message(oc_session_archive_verdict verdict, int archive)
{
    switch (verdict) {
    case OC_SESSION_ARCHIVE_OK:
        return "";
    case OC_SESSION_ARCHIVE_NOT_FOUND:
        return oc_text(MSG_ARC_NOT_LISTED);
    case OC_SESSION_ARCHIVE_PROTECTED:
        return archive ? oc_text(MSG_ARC_MAIN)
            : oc_text(MSG_ARC_MAIN_RESTORE);
    case OC_SESSION_ARCHIVE_ACTIVE:
        return oc_text(MSG_ARC_BUSY);
    case OC_SESSION_ARCHIVE_NO_IDENTITY:
        return archive ? oc_text(MSG_ARC_NO_ID)
            : oc_text(MSG_ARC_NO_ID_RESTORE);
    case OC_SESSION_ARCHIVE_HAS_CHILDREN:
        return oc_text(MSG_ARC_CHILDREN);
    case OC_SESSION_ARCHIVE_WRONG_STATE:
        return oc_text(MSG_ARC_ALREADY);
    case OC_SESSION_ARCHIVE_PARENT_ARCHIVED:
        return oc_text(MSG_ARC_PARENT_FIRST);
    }
    return oc_text(MSG_ARC_NOT_POSSIBLE);
}
