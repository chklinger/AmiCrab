#ifndef OPENCLAW_OC_SHOT_CX_AMIGA_H
#define OPENCLAW_OC_SHOT_CX_AMIGA_H

#include <exec/ports.h>
#include <exec/types.h>
#include <libraries/commodities.h>

#include "openclaw/oc_shot.h"

/*
 * The global screenshot hotkeys: one Commodities broker "AmiCrab" with one
 * key filter per capture mode (0.9.27 had one; 0.9.37 has three, each with
 * its own sender id, so a key always means its mode). The keys work
 * whatever window or screen is active and while the chat window is
 * iconified, because input.device hands them to the broker, not to a
 * window. Only a key that matches one of the filters is taken out of the
 * input stream; every other key reaches the active program as before.
 *
 * Two descriptions that name the same key (oc_shot_hotkey_same, or the
 * same ParseIX result) get one filter: the first in oc_shot_hotkey_order
 * keeps it, the later one stays off (OC_SHOT_CX_SAME). A description
 * commodities.library refuses stays off alone; the others still work.
 *
 * The broker is unique: a second AmiCrab gets no hotkey
 * (OC_SHOT_CX_DUPLICATE) and the first is told (OC_SHOT_CX_EVENT_SHOW).
 * Exchange can switch the key off and on and remove the broker; none of
 * that ends AmiCrab. Whether another commodity filters the same key
 * cannot be known: the one with the higher priority gets it.
 *
 * commodities.library (CxBase, defined in this module) is opened with the
 * first broker and closed by oc_shot_cx_close, after the broker and its
 * objects are deleted and every message still on the port is replied.
 */

typedef enum oc_shot_cx_state {
    /* No broker: the hotkey is switched off in the settings, or Exchange
     * removed the broker. */
    OC_SHOT_CX_OFF = 0,
    /* The key is live. */
    OC_SHOT_CX_ACTIVE = 1,
    /* Exchange switched the broker off; it still exists. */
    OC_SHOT_CX_DISABLED = 2,
    /* No broker could be made: */
    OC_SHOT_CX_NO_LIBRARY = 3,   /* commodities.library or memory */
    OC_SHOT_CX_DUPLICATE = 4,    /* another AmiCrab owns the broker */
    OC_SHOT_CX_BAD_HOTKEY = 5    /* the description names no key */
} oc_shot_cx_state;

typedef enum oc_shot_cx_event {
    OC_SHOT_CX_EVENT_NONE = 0,
    /* A key was pressed; cx->pressed is its mode. */
    OC_SHOT_CX_EVENT_HOTKEY = 1,
    /* Exchange: Inactive, Active, Remove. */
    OC_SHOT_CX_EVENT_DISABLED = 2,
    OC_SHOT_CX_EVENT_ENABLED = 3,
    OC_SHOT_CX_EVENT_REMOVED = 4,
    /* Exchange "Show", or another AmiCrab was started: come to the front. */
    OC_SHOT_CX_EVENT_SHOW = 5
} oc_shot_cx_event;

typedef struct oc_shot_cx {
    struct MsgPort *port;
    CxObj *broker;
    oc_shot_cx_state state;
    /* The descriptions the broker was built for, by mode ("" none). */
    char hotkeys[OC_SHOT_MODES][OC_SHOT_HOTKEY_CAPACITY];
    /* Per mode (bit 1 << mode): a live filter; refused by
     * commodities.library; the same key as an earlier one. */
    unsigned int live;
    unsigned int invalid;
    unsigned int same;
    /* The mode of the last OC_SHOT_CX_EVENT_HOTKEY. */
    oc_shot_mode pressed;
} oc_shot_cx;

void oc_shot_cx_init(oc_shot_cx *cx);

/*
 * Makes the broker match the settings: none when the hotkeys are off or
 * all three keys are empty, else one with a filter per usable key (an
 * existing broker for other keys is replaced; the same keys keep their
 * broker and its Exchange state). Returns the state: ACTIVE when at least
 * one key is live, BAD_HOTKEY when keys were given but none could be used.
 */
oc_shot_cx_state oc_shot_cx_apply(oc_shot_cx *cx, const oc_shot_options *options);

/* What the user should be told about single keys after an apply (a text
 * id: a key refused, two keys the same), 0 when every given key is live. */
unsigned long oc_shot_cx_keys_text(const oc_shot_cx *cx);

/* 1 when two descriptions are the same key for commodities.library
 * (ParseIX), else oc_shot_hotkey_same. */
int oc_shot_cx_hotkey_same(const char *a, const char *b);

/* The signal of the broker's port (0 while there is none). */
ULONG oc_shot_cx_sigmask(const oc_shot_cx *cx);
/* The next thing the broker reports; OC_SHOT_CX_EVENT_NONE when its port
 * is empty. Call until then after the signal. */
oc_shot_cx_event oc_shot_cx_next(oc_shot_cx *cx);

/* Deletes the broker, replies what is left, closes the library. */
void oc_shot_cx_close(oc_shot_cx *cx);

/* 1 when commodities.library accepts the description as a key, 0 when it
 * does not, -1 when the library cannot be opened to ask. */
int oc_shot_cx_hotkey_valid(const char *description);

/* The status line for a state the user should know about (a text id);
 * 0 for OFF and ACTIVE. */
unsigned long oc_shot_cx_state_text(oc_shot_cx_state state);
/* The status line for an Exchange event; 0 for the others. */
unsigned long oc_shot_cx_event_text(oc_shot_cx_event event);

#endif
