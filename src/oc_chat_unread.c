#include "openclaw/oc_chat_unread.h"

#include <string.h>

#include "openclaw/oc_session_tree.h"

void oc_chat_unread_init(oc_chat_unread *unread)
{
    if (unread == NULL) return;
    memset(unread, 0, sizeof(*unread));
}

void oc_chat_unread_reset(oc_chat_unread *unread)
{
    unsigned long marked;
    unsigned long cleared;
    unsigned long evicted;
    if (unread == NULL) return;
    marked = unread->marked;
    cleared = unread->cleared;
    evicted = unread->evicted;
    oc_chat_unread_init(unread);
    unread->marked = marked;
    unread->cleared = cleared;
    unread->evicted = evicted;
}

static int find(const oc_chat_unread *unread, const char *key)
{
    unsigned int i;
    for (i = 0U; i < unread->count; i++) {
        if (oc_session_keys_equal(unread->entries[i].key, key)) return (int)i;
    }
    return -1;
}

static void remove_at(oc_chat_unread *unread, unsigned int index)
{
    unsigned int i;
    for (i = index; i + 1U < unread->count; i++) unread->entries[i] = unread->entries[i + 1U];
    unread->count--;
    memset(&unread->entries[unread->count], 0, sizeof(unread->entries[unread->count]));
}

static int usable_key(const char *key)
{
    size_t length;
    if (key == NULL) return 0;
    length = strlen(key);
    return length != 0U && length < OC_CHAT_UNREAD_KEY_CAPACITY && !oc_session_key_is_run(key);
}

int oc_chat_unread_note(
    oc_chat_unread *unread,
    const char *key,
    unsigned long seq,
    int tracked,
    const oc_chat_unread_view *view)
{
    int index;
    if (unread == NULL || !usable_key(key)) return 0;
    if (view != NULL && view->open_key != NULL && view->open_key[0] != '\0' &&
            oc_session_keys_equal(key, view->open_key) && view->open_settled &&
            (tracked || view->live_view))
        return 0;
    index = find(unread, key);
    if (index >= 0) {
        if (seq > unread->entries[index].seq) unread->entries[index].seq = seq;
        return 0;
    }
    if (unread->count == OC_CHAT_UNREAD_CAPACITY) {
        unsigned int i;
        unsigned int oldest;
        oldest = 0U;
        for (i = 1U; i < unread->count; i++) {
            if (unread->entries[i].seq < unread->entries[oldest].seq) oldest = i;
        }
        remove_at(unread, oldest);
        unread->evicted++;
    }
    strcpy(unread->entries[unread->count].key, key);
    unread->entries[unread->count].seq = seq;
    unread->count++;
    unread->marked++;
    return 1;
}

int oc_chat_unread_shown(oc_chat_unread *unread, const char *key, unsigned long request_seq)
{
    int index;
    if (unread == NULL || key == NULL || key[0] == '\0') return 0;
    index = find(unread, key);
    if (index < 0 || unread->entries[index].seq > request_seq) return 0;
    remove_at(unread, (unsigned int)index);
    unread->cleared++;
    return 1;
}

int oc_chat_unread_is(const oc_chat_unread *unread, const char *key)
{
    if (unread == NULL || key == NULL || key[0] == '\0') return 0;
    return find(unread, key) >= 0;
}
