#include "openclaw/oc_node_led.h"

#include <string.h>

static const unsigned long node_led_rgb[3] = { 0xD02020UL, 0x20B020UL, 0xE8C800UL };
static const char *const node_led_labels[3] = { "-", "+", "..." };
static const char node_led_blank[] = "  ";

unsigned long oc_node_led_rgb(oc_node_led_color color)
{
    if ((unsigned int)color > (unsigned int)OC_NODE_LED_YELLOW) return 0UL;
    return node_led_rgb[color];
}

void oc_node_led_rgb32(unsigned long rgb, unsigned long components[3])
{
    components[0] = ((rgb >> 16) & 0xFFUL) * 0x01010101UL;
    components[1] = ((rgb >> 8) & 0xFFUL) * 0x01010101UL;
    components[2] = (rgb & 0xFFUL) * 0x01010101UL;
}

int oc_node_led_pens_ambiguous(const oc_node_led_pens *pens)
{
    return pens->color[0] == pens->color[1] ||
        pens->color[0] == pens->color[2] ||
        pens->color[1] == pens->color[2] ||
        pens->color[2] == pens->off;
}

void oc_node_led_face_for(const oc_node_led_pens *pens, const oc_node_view *view,
    int blink_on, oc_node_led_face *face)
{
    if (view->blink)
        face->pen = blink_on ? pens->color[OC_NODE_LED_YELLOW] : pens->off;
    else
        face->pen = pens->color[view->color];
    face->label = node_led_blank;
    if (oc_node_led_pens_ambiguous(pens) && (!view->blink || blink_on))
        face->label = node_led_labels[view->color];
}

int oc_node_led_view_changed(int previous_valid, const oc_node_view *previous,
    const oc_node_view *next)
{
    return !previous_valid || next->color != previous->color ||
        next->blink != previous->blink || next->reason != previous->reason;
}

int oc_node_led_next_blink(int blink, int blink_on)
{
    return blink ? !blink_on : 1;
}

unsigned long oc_node_led_interval(int blink, oc_node_phase phase)
{
    return blink || phase != OC_NODE_PHASE_IDLE
        ? OC_NODE_LED_FAST_TICKS : OC_NODE_LED_SLOW_TICKS;
}

int oc_node_led_announce(int changed, oc_node_phase phase, unsigned long now,
    unsigned long announce_until)
{
    return changed && (phase != OC_NODE_PHASE_IDLE || now < announce_until);
}

void oc_node_led_timeval(unsigned long ticks, unsigned long *seconds,
    unsigned long *micros)
{
    *seconds = ticks / 50UL;
    *micros = (ticks % 50UL) * 20000UL;
}

int oc_node_led_command(const char *script, char *output, size_t capacity)
{
    if (script == NULL || script[0] == '\0' || output == NULL) return 0;
    if (strlen(script) + 10U >= capacity) return 0;
    strcpy(output, "Execute \"");
    strcat(output, script);
    strcat(output, "\"");
    return 1;
}

int oc_node_led_tells(int said, int busy)
{
    return !busy && (said & 3) != 0;
}
