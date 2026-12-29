#include <string.h>

#include <exec/memory.h>
#include <exec/ports.h>
#include <libraries/commodities.h>
#include <proto/commodities.h>
#include <proto/exec.h>

#include "openclaw/oc_shot_cx_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_version.h"

/* The sender's message ids: SHOT_CX_HOTKEY_ID + mode. */
#define SHOT_CX_HOTKEY_ID 1L

struct Library *CxBase = NULL;

void oc_shot_cx_init(oc_shot_cx *cx)
{
    if (cx == NULL) return;
    memset(cx, 0, sizeof(*cx));
    cx->state = OC_SHOT_CX_OFF;
}

static int open_library(void)
{
    if (CxBase == NULL) CxBase = OpenLibrary((STRPTR)"commodities.library", 37UL);
    return CxBase != NULL;
}

/* Every message still queued belongs to commodities.library: reply it. */
static void drain_port(struct MsgPort *port)
{
    struct Message *message;
    while ((message = GetMsg(port)) != NULL) ReplyMsg(message);
}

/* The broker with its filter, sender and translator; nothing reaches the
 * port afterwards except what is already queued. */
static void delete_broker(oc_shot_cx *cx)
{
    if (cx->broker != NULL) DeleteCxObjAll(cx->broker);
    cx->broker = NULL;
    if (cx->port != NULL) drain_port(cx->port);
}

/*
 * filter(description) -> sender(port, id) + translate(nothing): this key
 * alone is reported and swallowed. 0 when an object is missing or the
 * description was refused (*bad_hotkey).
 */
static int attach_hotkey(oc_shot_cx *cx, const char *description, LONG id, int *bad_hotkey)
{
    CxObj *filter;
    CxObj *sender;
    CxObj *translate;
    *bad_hotkey = 0;
    filter = CxFilter((STRPTR)description);
    if (filter == NULL) return 0;
    if (CxObjError(filter) != 0L) {
        *bad_hotkey = 1;
        DeleteCxObj(filter);
        return 0;
    }
    /* From here on the broker owns the filter and what hangs below it. */
    AttachCxObj(cx->broker, filter);
    sender = CxSender(cx->port, id);
    translate = CxTranslate(NULL);
    if (sender != NULL) AttachCxObj(filter, sender);
    if (translate != NULL) AttachCxObj(filter, translate);
    return sender != NULL && translate != NULL && CxObjError(filter) == 0L &&
        CxObjError(cx->broker) == 0L;
}

/* What ParseIX makes of a description; 0 when it refuses it. */
static int parse_key(const char *description, struct InputXpression *expression)
{
    memset(expression, 0, sizeof(*expression));
    expression->ix_Version = IX_VERSION;
    return ParseIX((STRPTR)description, expression) == 0L;
}

static int same_expression(const struct InputXpression *a, const struct InputXpression *b)
{
    return a->ix_Class == b->ix_Class && a->ix_Code == b->ix_Code &&
        a->ix_CodeMask == b->ix_CodeMask && a->ix_Qualifier == b->ix_Qualifier &&
        a->ix_QualMask == b->ix_QualMask && a->ix_QualSame == b->ix_QualSame;
}

static oc_shot_cx_state create_broker(oc_shot_cx *cx, const char hotkeys[OC_SHOT_MODES][OC_SHOT_HOTKEY_CAPACITY])
{
    struct NewBroker broker;
    struct InputXpression parsed[OC_SHOT_MODES];
    LONG error;
    unsigned int i;
    unsigned int given;
    if (!open_library()) return OC_SHOT_CX_NO_LIBRARY;
    if (cx->port == NULL) cx->port = CreateMsgPort();
    if (cx->port == NULL) return OC_SHOT_CX_NO_LIBRARY;
    memset(&broker, 0, sizeof(broker));
    broker.nb_Version = NB_VERSION;
    broker.nb_Name = (STRPTR)OC_APP_NAME;
    broker.nb_Title = (STRPTR)oc_text(MSG_SHOT_CX_TITLE);
    broker.nb_Descr = (STRPTR)oc_text(MSG_SHOT_CX_DESCRIPTION);
    broker.nb_Unique = NBU_UNIQUE | NBU_NOTIFY;
    broker.nb_Port = cx->port;
    error = 0L;
    cx->broker = CxBroker(&broker, &error);
    if (cx->broker == NULL)
        return error == CBERR_DUP ? OC_SHOT_CX_DUPLICATE : OC_SHOT_CX_NO_LIBRARY;
    /* Rectangle first: a key the user gave it before 0.9.37 stays its. */
    given = 0U;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        oc_shot_mode mode;
        const char *key;
        unsigned int j;
        int bad_hotkey;
        int repeated;
        mode = oc_shot_hotkey_order[i];
        key = hotkeys[mode];
        if (key[0] == '\0') continue;
        given++;
        if (!parse_key(key, &parsed[mode])) {
            cx->invalid |= 1U << mode;
            continue;
        }
        repeated = 0;
        for (j = 0U; j < i; j++) {
            oc_shot_mode before;
            before = oc_shot_hotkey_order[j];
            if ((cx->live & (1U << before)) != 0U &&
                (same_expression(&parsed[before], &parsed[mode]) ||
                    oc_shot_hotkey_same(hotkeys[before], key)))
                repeated = 1;
        }
        if (repeated) {
            cx->same |= 1U << mode;
            continue;
        }
        if (attach_hotkey(cx, key, SHOT_CX_HOTKEY_ID + (LONG)mode, &bad_hotkey)) {
            cx->live |= 1U << mode;
        } else if (bad_hotkey) {
            cx->invalid |= 1U << mode;
        } else {
            /* No memory for the objects: no broker at all. */
            delete_broker(cx);
            cx->live = 0U;
            return OC_SHOT_CX_NO_LIBRARY;
        }
    }
    if (cx->live == 0U) {
        delete_broker(cx);
        return given != 0U ? OC_SHOT_CX_BAD_HOTKEY : OC_SHOT_CX_OFF;
    }
    (void)ActivateCxObj(cx->broker, 1L);
    return OC_SHOT_CX_ACTIVE;
}

static void forget_keys(oc_shot_cx *cx)
{
    memset(cx->hotkeys, 0, sizeof(cx->hotkeys));
    cx->live = 0U;
    cx->invalid = 0U;
    cx->same = 0U;
}

oc_shot_cx_state oc_shot_cx_apply(oc_shot_cx *cx, const oc_shot_options *options)
{
    char hotkeys[OC_SHOT_MODES][OC_SHOT_HOTKEY_CAPACITY];
    unsigned int mode;
    unsigned int given;
    unsigned int bad;
    if (cx == NULL) return OC_SHOT_CX_OFF;
    memset(hotkeys, 0, sizeof(hotkeys));
    given = 0U;
    bad = 0U;
    if (options != NULL && options->hotkey_enabled) {
        for (mode = 0U; mode < OC_SHOT_MODES; mode++) {
            const char *key;
            key = oc_shot_options_hotkey(options, (oc_shot_mode)mode);
            if (key[0] == '\0') continue;
            given++;
            if (!oc_shot_hotkey_copy(hotkeys[mode], sizeof(hotkeys[mode]), key)) bad |= 1U << mode;
        }
    }
    /* The same keys: the broker and what Exchange made of it stay. */
    if (cx->broker != NULL && bad == 0U && memcmp(cx->hotkeys, hotkeys, sizeof(hotkeys)) == 0)
        return cx->state;
    delete_broker(cx);
    forget_keys(cx);
    if (given == 0U) {
        cx->state = OC_SHOT_CX_OFF;
        return cx->state;
    }
    cx->state = create_broker(cx, hotkeys);
    cx->invalid |= bad;
    /* Keys were given, but not one of them names a key. */
    if (cx->state == OC_SHOT_CX_OFF && bad != 0U) cx->state = OC_SHOT_CX_BAD_HOTKEY;
    if (cx->broker != NULL) {
        memcpy(cx->hotkeys, hotkeys, sizeof(hotkeys));
    } else {
        unsigned int invalid;
        unsigned int same;
        invalid = cx->invalid;
        same = cx->same;
        forget_keys(cx);
        cx->invalid = invalid;
        cx->same = same;
    }
    return cx->state;
}

unsigned long oc_shot_cx_keys_text(const oc_shot_cx *cx)
{
    if (cx == NULL || cx->state != OC_SHOT_CX_ACTIVE) return 0UL;
    if (cx->invalid != 0U) return MSG_SHOT_HOTKEY_SOME_INVALID;
    if (cx->same != 0U) return MSG_SHOT_HOTKEY_SAME_OFF;
    return 0UL;
}

ULONG oc_shot_cx_sigmask(const oc_shot_cx *cx)
{
    if (cx == NULL || cx->port == NULL) return 0UL;
    return 1UL << cx->port->mp_SigBit;
}

/* What one Exchange command means; the broker follows it at once. */
static oc_shot_cx_event handle_command(oc_shot_cx *cx, LONG id)
{
    switch (id) {
    case CXCMD_DISABLE:
        if (cx->broker == NULL) break;
        (void)ActivateCxObj(cx->broker, 0L);
        cx->state = OC_SHOT_CX_DISABLED;
        return OC_SHOT_CX_EVENT_DISABLED;
    case CXCMD_ENABLE:
        if (cx->broker == NULL) break;
        (void)ActivateCxObj(cx->broker, 1L);
        cx->state = OC_SHOT_CX_ACTIVE;
        return OC_SHOT_CX_EVENT_ENABLED;
    case CXCMD_KILL:
        /* Only the hotkeys go; AmiCrab keeps running. */
        delete_broker(cx);
        forget_keys(cx);
        cx->state = OC_SHOT_CX_OFF;
        return OC_SHOT_CX_EVENT_REMOVED;
    case CXCMD_UNIQUE:
    case CXCMD_APPEAR:
        return OC_SHOT_CX_EVENT_SHOW;
    default:
        break;
    }
    return OC_SHOT_CX_EVENT_NONE;
}

oc_shot_cx_event oc_shot_cx_next(oc_shot_cx *cx)
{
    struct Message *message;
    if (cx == NULL || cx->port == NULL || CxBase == NULL) return OC_SHOT_CX_EVENT_NONE;
    while ((message = GetMsg(cx->port)) != NULL) {
        ULONG type;
        LONG id;
        oc_shot_cx_event event;
        type = CxMsgType((CxMsg *)message);
        id = CxMsgID((CxMsg *)message);
        /* Replied before anything is deleted: a command may remove the
         * broker this message came from. */
        ReplyMsg(message);
        event = OC_SHOT_CX_EVENT_NONE;
        if (type == CXM_IEVENT) {
            /* A key still queued after Exchange switched the broker off
             * does nothing; each sender id is one mode's key. */
            if (id >= SHOT_CX_HOTKEY_ID && id < SHOT_CX_HOTKEY_ID + (LONG)OC_SHOT_MODES &&
                (cx->live & (1U << (unsigned int)(id - SHOT_CX_HOTKEY_ID))) != 0U &&
                cx->state == OC_SHOT_CX_ACTIVE) {
                cx->pressed = (oc_shot_mode)(id - SHOT_CX_HOTKEY_ID);
                event = OC_SHOT_CX_EVENT_HOTKEY;
            }
        } else if (type == CXM_COMMAND) {
            event = handle_command(cx, id);
        }
        if (event != OC_SHOT_CX_EVENT_NONE) return event;
    }
    return OC_SHOT_CX_EVENT_NONE;
}

void oc_shot_cx_close(oc_shot_cx *cx)
{
    if (cx == NULL) return;
    delete_broker(cx);
    if (cx->port != NULL) DeleteMsgPort(cx->port);
    cx->port = NULL;
    forget_keys(cx);
    cx->state = OC_SHOT_CX_OFF;
    if (CxBase != NULL) CloseLibrary(CxBase);
    CxBase = NULL;
}

int oc_shot_cx_hotkey_valid(const char *description)
{
    char hotkey[OC_SHOT_HOTKEY_CAPACITY];
    struct InputXpression expression;
    if (!oc_shot_hotkey_copy(hotkey, sizeof(hotkey), description)) return 0;
    if (!open_library()) return -1;
    return parse_key(hotkey, &expression);
}

int oc_shot_cx_hotkey_same(const char *a, const char *b)
{
    char first[OC_SHOT_HOTKEY_CAPACITY];
    char second[OC_SHOT_HOTKEY_CAPACITY];
    struct InputXpression x;
    struct InputXpression y;
    if (oc_shot_hotkey_same(a, b)) return 1;
    if (!oc_shot_hotkey_copy(first, sizeof(first), a) ||
        !oc_shot_hotkey_copy(second, sizeof(second), b) || !open_library())
        return 0;
    return parse_key(first, &x) && parse_key(second, &y) && same_expression(&x, &y);
}

unsigned long oc_shot_cx_state_text(oc_shot_cx_state state)
{
    switch (state) {
    case OC_SHOT_CX_NO_LIBRARY:
        return MSG_SHOT_HOTKEY_UNAVAILABLE;
    case OC_SHOT_CX_DUPLICATE:
        return MSG_SHOT_HOTKEY_DUPLICATE;
    case OC_SHOT_CX_BAD_HOTKEY:
        return MSG_SHOT_HOTKEY_INVALID;
    case OC_SHOT_CX_DISABLED:
        return MSG_SHOT_HOTKEY_DISABLED;
    case OC_SHOT_CX_OFF:
    case OC_SHOT_CX_ACTIVE:
        break;
    }
    return 0UL;
}

unsigned long oc_shot_cx_event_text(oc_shot_cx_event event)
{
    switch (event) {
    case OC_SHOT_CX_EVENT_DISABLED:
        return MSG_SHOT_HOTKEY_DISABLED;
    case OC_SHOT_CX_EVENT_ENABLED:
        return MSG_SHOT_HOTKEY_ENABLED;
    case OC_SHOT_CX_EVENT_REMOVED:
        return MSG_SHOT_HOTKEY_REMOVED;
    case OC_SHOT_CX_EVENT_NONE:
    case OC_SHOT_CX_EVENT_HOTKEY:
    case OC_SHOT_CX_EVENT_SHOW:
        break;
    }
    return 0UL;
}
