#ifndef OPENCLAW_OC_TOKEN_STORE_AMIGA_H
#define OPENCLAW_OC_TOKEN_STORE_AMIGA_H

#include "openclaw/oc_token_store.h"

/*
 * AmigaDOS primitives for oc_token_store, shared by AmiCrab (window and
 * chat worker) and OpenClawNode. The lock is the public semaphore
 * OC_TOKEN_STORE_SEMAPHORE: the first program that needs it publishes it
 * (AddSemaphore, Exec V36+; on older Exec every operation fails closed),
 * and it stays until the next reboot (a few dozen bytes; removing it while
 * another program may be about to obtain it would not be safe). File
 * access uses dos.library only, never the C library's FILE list; an
 * existence or a removal that IoErr cannot confirm counts as unknown.
 * Names are checked against FFS's 30 characters.
 *
 * Waiting for the lock is bounded by wait_ticks (1/50 s), then the
 * operation fails closed. Holders keep it for a few small file accesses.
 */
#define OC_TOKEN_STORE_SEMAPHORE "OpenClaw.tokens"
/* The window (one wait per Save, oc_token_store_batch): short. */
#define OC_TOKEN_STORE_WAIT_WINDOW 25UL
/* The chat worker before a connection. */
#define OC_TOKEN_STORE_WAIT_WORKER 50UL
/* The node's start: nothing waits for it. */
#define OC_TOKEN_STORE_WAIT_NODE 250UL

void oc_token_store_amiga_ops(oc_token_store_ops *ops, unsigned long wait_ticks);

#endif
