#include <exec/types.h>
#include <devices/timer.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <dos/dos.h>

#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_chat_timer_amiga.h"

int oc_chat_timer_amiga_open(oc_chat_timer_amiga *timer)
{
    timer->port = CreateMsgPort();
    if (timer->port != NULL)
        timer->request = (struct timerequest *)CreateIORequest(timer->port,
            sizeof(struct timerequest));
    if (timer->request != NULL &&
        OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)timer->request, 0UL) == 0)
        timer->open = 1;
    return timer->open;
}

void oc_chat_timer_amiga_close(oc_chat_timer_amiga *timer)
{
    oc_chat_timer_amiga_cancel(timer);
    if (timer->open) CloseDevice((struct IORequest *)timer->request);
    if (timer->request != NULL) DeleteIORequest((struct IORequest *)timer->request);
    if (timer->port != NULL) DeleteMsgPort(timer->port);
    timer->open = 0;
    timer->request = NULL;
    timer->port = NULL;
}

int oc_chat_timer_amiga_is_open(const oc_chat_timer_amiga *timer)
{
    return timer->open;
}

ULONG oc_chat_timer_amiga_sigmask(const oc_chat_timer_amiga *timer)
{
    return timer->open ? 1UL << timer->port->mp_SigBit : 0UL;
}

static unsigned long now_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 4320000UL + (unsigned long)stamp.ds_Minute * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

void oc_chat_timer_amiga_arm(oc_chat_timer_amiga *timer, unsigned long ticks)
{
    unsigned long seconds;
    unsigned long micros;
    unsigned long now;
    if (!timer->open) return;
    now = now_ticks();
    /* The earliest wish wins (#28): a later one keeps the pending request,
     * whose wakeup lets its duty wish again. */
    if (timer->pending) {
        if (!oc_chat_timer_sooner(timer->due, now, ticks)) return;
        oc_chat_timer_amiga_cancel(timer);
    }
    oc_chat_timer_split(ticks, &seconds, &micros);
    timer->request->tr_node.io_Command = TR_ADDREQUEST;
    timer->request->tr_time.tv_secs = seconds;
    timer->request->tr_time.tv_micro = micros;
    SendIO((struct IORequest *)timer->request);
    timer->pending = 1;
    timer->due = now + ticks;
}

void oc_chat_timer_amiga_cancel(oc_chat_timer_amiga *timer)
{
    if (!timer->pending) return;
    if (!CheckIO((struct IORequest *)timer->request)) AbortIO((struct IORequest *)timer->request);
    (void)WaitIO((struct IORequest *)timer->request);
    timer->pending = 0;
}

int oc_chat_timer_amiga_take(oc_chat_timer_amiga *timer)
{
    if (timer->pending && GetMsg(timer->port) != NULL) timer->pending = 0;
    return !timer->pending;
}
