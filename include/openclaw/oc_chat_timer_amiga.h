#ifndef OPENCLAW_OC_CHAT_TIMER_AMIGA_H
#define OPENCLAW_OC_CHAT_TIMER_AMIGA_H

#include <exec/types.h>
#include <devices/timer.h>
#include <exec/ports.h>

#include "openclaw/oc_chat_timer.h"

/*
 * The chat window's one timer (see oc_chat_timer.h for what it serves):
 * its own MsgPort and timer.device (UNIT_VBLANK) request.
 *
 * Resources and who owns them: opened by oc_chat_timer_amiga_open (a
 * partial open keeps what it got, so close releases exactly that), ended
 * by oc_chat_timer_amiga_close, which also ends a pending request. At most
 * one request is pending; arming while one is pending does nothing, so a
 * caller that wants a shorter delay cancels first. Without timer.device
 * nothing is armed and the window draws every live delta at once.
 *
 * The fields are private to src/oc_chat_timer_amiga.c; the struct is
 * public so that the window can embed it without an allocation.
 */

typedef struct oc_chat_timer_amiga {
    struct MsgPort *port;
    struct timerequest *request;
    int open;
    int pending;
} oc_chat_timer_amiga;

/* 1 when timer.device is open. */
int oc_chat_timer_amiga_open(oc_chat_timer_amiga *timer);
/* Ends a pending request, closes the device, frees request and port. */
void oc_chat_timer_amiga_close(oc_chat_timer_amiga *timer);
int oc_chat_timer_amiga_is_open(const oc_chat_timer_amiga *timer);
/* The signal to Wait() for; 0 without timer.device. */
ULONG oc_chat_timer_amiga_sigmask(const oc_chat_timer_amiga *timer);
/* Sends a request for ticks (1/50 s) unless closed or one is pending. */
void oc_chat_timer_amiga_arm(oc_chat_timer_amiga *timer, unsigned long ticks);
/* Aborts and collects a pending request. */
void oc_chat_timer_amiga_cancel(oc_chat_timer_amiga *timer);
/*
 * The timer signal arrived: collects the reply. Returns 0 only when a
 * request is still pending (a stray signal); otherwise the timed duties
 * are due.
 */
int oc_chat_timer_amiga_take(oc_chat_timer_amiga *timer);

#endif
