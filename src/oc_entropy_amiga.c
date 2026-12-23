#include <string.h>

#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include "openclaw/oc_entropy_amiga.h"

struct Device *TimerBase = NULL;

oc_entropy_result oc_entropy_amiga_init(oc_entropy_amiga *entropy)
{
    if (entropy == NULL || TimerBase != NULL) return OC_ENTROPY_INVALID_ARGUMENT;
    memset(entropy, 0, sizeof(*entropy));
    oc_entropy_init(&entropy->collector);
    entropy->timer_port = CreateMsgPort();
    if (entropy->timer_port == NULL) {
        oc_entropy_wipe(&entropy->collector);
        return OC_ENTROPY_FAILED;
    }
    entropy->timer_request = (struct timerequest *)CreateIORequest(
        entropy->timer_port, (LONG)sizeof(struct timerequest));
    if (entropy->timer_request == NULL) {
        DeleteMsgPort(entropy->timer_port);
        entropy->timer_port = NULL;
        oc_entropy_wipe(&entropy->collector);
        return OC_ENTROPY_FAILED;
    }
    if (OpenDevice(TIMERNAME, UNIT_ECLOCK,
            (struct IORequest *)entropy->timer_request, 0UL) != 0L) {
        DeleteIORequest((struct IORequest *)entropy->timer_request);
        DeleteMsgPort(entropy->timer_port);
        entropy->timer_request = NULL;
        entropy->timer_port = NULL;
        oc_entropy_wipe(&entropy->collector);
        return OC_ENTROPY_FAILED;
    }
    entropy->timer_open = 1;
    TimerBase = entropy->timer_request->tr_node.io_Device;
    return OC_ENTROPY_OK;
}

oc_entropy_result oc_entropy_amiga_add_event(
    oc_entropy_amiga *entropy,
    unsigned int source_id,
    unsigned long event_value)
{
    struct EClockVal clock_value;
    if (entropy == NULL || !entropy->timer_open || TimerBase == NULL)
        return OC_ENTROPY_FAILED;
    ReadEClock(&clock_value);
    return oc_entropy_add_sample(&entropy->collector, source_id, event_value,
        clock_value.ev_hi, clock_value.ev_lo);
}

oc_entropy_result oc_entropy_amiga_add_rawkey(
    oc_entropy_amiga *entropy,
    unsigned int code,
    unsigned int qualifier)
{
    unsigned long value;
    value = ((unsigned long)qualifier << 16) | (unsigned long)code;
    return oc_entropy_amiga_add_event(entropy, OC_ENTROPY_SOURCE_RAWKEY, value);
}

oc_entropy_result oc_entropy_amiga_add_mousemove(
    oc_entropy_amiga *entropy,
    int mouse_x,
    int mouse_y,
    unsigned int qualifier)
{
    unsigned long value;
    value = ((unsigned long)((unsigned int)mouse_x & 0x0fffU) << 20) |
        ((unsigned long)((unsigned int)mouse_y & 0x0fffU) << 8) |
        (unsigned long)(qualifier & 0xffU);
    return oc_entropy_amiga_add_event(entropy, OC_ENTROPY_SOURCE_MOUSEMOVE, value);
}

void oc_entropy_amiga_random_source(
    oc_entropy_amiga *entropy,
    oc_random_source *source)
{
    if (entropy == NULL) return;
    oc_entropy_random_source_init(source, &entropy->collector);
}

void oc_entropy_amiga_dispose(oc_entropy_amiga *entropy)
{
    if (entropy == NULL) return;
    if (entropy->timer_open && entropy->timer_request != NULL) {
        CloseDevice((struct IORequest *)entropy->timer_request);
    }
    TimerBase = NULL;
    if (entropy->timer_request != NULL)
        DeleteIORequest((struct IORequest *)entropy->timer_request);
    if (entropy->timer_port != NULL) DeleteMsgPort(entropy->timer_port);
    oc_entropy_wipe(&entropy->collector);
    entropy->timer_request = NULL;
    entropy->timer_port = NULL;
    entropy->timer_open = 0;
}
