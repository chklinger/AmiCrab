#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_live_reply.h"

void oc_live_init(oc_live_reply *live)
{
    live->text = NULL;
    live->capacity = 0U;
    live->dirty = 0;
    live->drawn_at = 0UL;
    live->events = 0UL;
    live->draws = 0UL;
}

void oc_live_free(oc_live_reply *live)
{
    free(live->text);
    live->text = NULL;
    live->capacity = 0U;
    live->dirty = 0;
}

int oc_live_store(oc_live_reply *live, const char *utf8)
{
    size_t length;
    length = strlen(utf8);
    if (length + 1U > live->capacity) {
        char *grown;
        size_t capacity;
        capacity = live->capacity != 0U ? live->capacity : OC_LIVE_INITIAL;
        while (capacity < length + 1U) capacity *= 2U;
        grown = (char *)realloc(live->text, capacity);
        if (grown == NULL) return 0;
        live->text = grown;
        live->capacity = capacity;
    }
    memcpy(live->text, utf8, length + 1U);
    live->events++;
    live->dirty = 1;
    return 1;
}

const char *oc_live_text(const oc_live_reply *live)
{
    return live->text != NULL ? live->text : "";
}

oc_live_when oc_live_plan(const oc_live_reply *live, int shown, unsigned long now,
    int timer_open, unsigned long *delay)
{
    unsigned long since;
    since = now - live->drawn_at;
    *delay = 0UL;
    /* The first delta of a reply, a late one, or no timer: draw now. */
    if (!shown || since >= OC_LIVE_INTERVAL_TICKS || !timer_open) return OC_LIVE_DRAW_NOW;
    *delay = OC_LIVE_INTERVAL_TICKS - since;
    return OC_LIVE_DRAW_LATER;
}

void oc_live_taken(oc_live_reply *live)
{
    live->dirty = 0;
}

void oc_live_drawn(oc_live_reply *live, unsigned long now)
{
    live->drawn_at = now;
    live->draws++;
}

int oc_live_due(const oc_live_reply *live, int shown)
{
    return live->dirty && shown;
}

void oc_live_clear(oc_live_reply *live)
{
    live->dirty = 0;
    live->drawn_at = 0UL;
}
