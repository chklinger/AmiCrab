#ifndef OPENCLAW_OC_UPDATE_AMIGA_H
#define OPENCLAW_OC_UPDATE_AMIGA_H

#include "openclaw/oc_update.h"

/* AmigaDOS primitives for oc_update (node app.update, OpenClawStart RESTART). */
void oc_update_amiga_ops(oc_update_ops *ops);

/* Protection bits through Examine/SetProtection (review4 #10). */
void oc_update_amiga_bits_ops(oc_update_bits_ops *ops);

/*
 * The cross-program lock of OpenClawNode.prefs (review4 #10): the public
 * semaphore OC_UPDATE_AMIGA_PREFS_LOCK, created by the first program that
 * needs it in MEMF_PUBLIC memory (allocated before Forbid, published or
 * freed after a second FindSemaphore under it) and never removed (a few bytes until the
 * next reset; a program that ends never leaves it dangling). obtain tries
 * AttemptSemaphore for up to OC_UPDATE_AMIGA_PREFS_LOCK_TICKS (busy then,
 * also when the semaphore cannot be created); settle waits one second
 * before a recovery, for a writer of 1.0.19 or older that takes no lock.
 */
#define OC_UPDATE_AMIGA_PREFS_LOCK "OpenClawNode.prefs lock"
#define OC_UPDATE_AMIGA_PREFS_LOCK_TICKS 250UL
void oc_update_amiga_prefs_lock(oc_update_lock_ops *ops);

/* Streaming SHA-256 of a whole file; 0 or an AmigaDOS error code. */
int oc_update_amiga_hash(const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size);

#endif
