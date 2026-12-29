#include <string.h>

#include "openclaw/oc_chat_hint.h"
#include "openclaw/oc_text_ids.h"

void oc_chat_hint_init(oc_chat_hint *hint)
{
    if (hint != NULL) memset(hint, 0, sizeof(*hint));
}

oc_chat_hint_target oc_chat_hint_target_at(const oc_chat_hint_box boxes[OC_CHAT_HINT_TARGETS],
    long x, long y)
{
    unsigned int i;
    if (boxes == NULL) return OC_CHAT_HINT_NONE;
    for (i = 1U; i < (unsigned int)OC_CHAT_HINT_TARGETS; i++) {
        const oc_chat_hint_box *box;
        box = &boxes[i];
        if (!box->present || box->width <= 0L || box->height <= 0L) continue;
        if (x >= box->left && y >= box->top && x < box->left + box->width &&
            y < box->top + box->height)
            return (oc_chat_hint_target)i;
    }
    return OC_CHAT_HINT_NONE;
}

oc_chat_hint_action oc_chat_hint_pointer(oc_chat_hint *hint, oc_chat_hint_target target)
{
    if (hint == NULL) return OC_CHAT_HINT_KEEP;
    if ((unsigned int)target >= (unsigned int)OC_CHAT_HINT_TARGETS) target = OC_CHAT_HINT_NONE;
    if (target == hint->hovering) return OC_CHAT_HINT_KEEP;
    hint->hovering = target;
    if (target != OC_CHAT_HINT_NONE) {
        hint->shown = 1;
        return OC_CHAT_HINT_SHOW;
    }
    if (hint->shown) {
        hint->shown = 0;
        return OC_CHAT_HINT_RESTORE;
    }
    return OC_CHAT_HINT_KEEP;
}

void oc_chat_hint_status_drawn(oc_chat_hint *hint)
{
    if (hint != NULL) hint->shown = 0;
}

oc_chat_hint_action oc_chat_hint_leave(oc_chat_hint *hint)
{
    int shown;
    if (hint == NULL) return OC_CHAT_HINT_KEEP;
    shown = hint->shown;
    hint->hovering = OC_CHAT_HINT_NONE;
    hint->shown = 0;
    return shown ? OC_CHAT_HINT_RESTORE : OC_CHAT_HINT_KEEP;
}

unsigned long oc_chat_hint_text(oc_chat_hint_target target, int remove_enabled, int drop)
{
    switch (target) {
    case OC_CHAT_HINT_SHOT: return MSG_ATTACH_HINT_SHOT;
    case OC_CHAT_HINT_FILE: return drop ? MSG_ATTACH_HINT_FILE_DROP : MSG_ATTACH_HINT_FILE;
    case OC_CHAT_HINT_REMOVE:
        return remove_enabled ? MSG_ATTACH_HINT_REMOVE : MSG_ATTACH_HINT_REMOVE_NONE;
    case OC_CHAT_HINT_TERMINAL: return MSG_ATTACH_HINT_TERMINAL;
    default: break;
    }
    return 0UL;
}
