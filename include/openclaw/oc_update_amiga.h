#ifndef OPENCLAW_OC_UPDATE_AMIGA_H
#define OPENCLAW_OC_UPDATE_AMIGA_H

#include "openclaw/oc_update.h"

/* AmigaDOS primitives for oc_update (node app.update, OpenClawStart RESTART). */
void oc_update_amiga_ops(oc_update_ops *ops);

/* Streaming SHA-256 of a whole file; 0 or an AmigaDOS error code. */
int oc_update_amiga_hash(const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size);

#endif
