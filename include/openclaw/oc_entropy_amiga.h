#ifndef OPENCLAW_OC_ENTROPY_AMIGA_H
#define OPENCLAW_OC_ENTROPY_AMIGA_H

#include <exec/io.h>
#include <exec/ports.h>

#include "openclaw/oc_entropy.h"

typedef struct oc_entropy_amiga {
    struct MsgPort *timer_port;
    struct timerequest *timer_request;
    oc_entropy_collector collector;
    int timer_open;
} oc_entropy_amiga;

oc_entropy_result oc_entropy_amiga_init(oc_entropy_amiga *entropy);
oc_entropy_result oc_entropy_amiga_add_event(
    oc_entropy_amiga *entropy,
    unsigned int source_id,
    unsigned long event_value);
oc_entropy_result oc_entropy_amiga_add_rawkey(
    oc_entropy_amiga *entropy,
    unsigned int code,
    unsigned int qualifier);
oc_entropy_result oc_entropy_amiga_add_mousemove(
    oc_entropy_amiga *entropy,
    int mouse_x,
    int mouse_y,
    unsigned int qualifier);
void oc_entropy_amiga_random_source(
    oc_entropy_amiga *entropy,
    oc_random_source *source);
void oc_entropy_amiga_dispose(oc_entropy_amiga *entropy);

#endif
