#ifndef OPENCLAW_OC_TERM_GRANT_H
#define OPENCLAW_OC_TERM_GRANT_H

#include <stddef.h>

#include "openclaw/oc_chat_config.h"

/*
 * Whether the stored device token of the chat may open terminals (1.0.17).
 *
 * The Gateway's hello-ok tells a connection only the scopes it asked for,
 * not what the device token would allow, and a connect that asks a
 * paired device's token for more than it holds is refused. So AmiCrab
 * asks for operator.admin only after the owner approved it for exactly
 * the token now stored: the approval (device.scopes.waitUpgrade) gives a
 * new token, AmiCrab stores it (oc_credstore_rotate) and then this
 * marker beside the credential file ("<credentials>.terminal").
 *
 * The marker holds no secret: a text with a version line, the Gateway id
 * and the SHA-256 of a fixed label, the Gateway id and the token. It is
 * valid only while the credential file still holds that token for that
 * Gateway; a re-paired, rebound or changed credential makes it void and
 * the terminal asks for approval again. The chat itself always connects
 * with operator.read and operator.write only, whatever this says.
 *
 * Plain C stdio (tests/test_term_grant.c); the window brackets the calls
 * with the program's file lock.
 */

#define OC_TERM_GRANT_SUFFIX ".terminal"
#define OC_TERM_GRANT_PATH_CAPACITY 520U

/* "<credential_path>.terminal"; 0 when it does not fit. */
int oc_term_grant_path(const char *credential_path, char *output, size_t capacity);

/* Writes the marker for that token (replacing an older one). 1 on success. */
int oc_term_grant_save(const char *path, const char *gateway_id, const char *token);

/* 1 when the marker exists and matches gateway_id and token exactly. */
int oc_term_grant_valid(const char *path, const char *gateway_id, const char *token);

/* Removes the marker (a refused admin connection voids it). */
void oc_term_grant_remove(const char *path);

/*
 * Whether two chat connection configs log in to the same Gateway the same
 * way: address, port, WSS and pin, Gateway id, identity and credential
 * file (#6). The session key and the token file do not count (a terminal
 * names its agent per window and never reads the token file). One
 * terminal connection serves every window, so a window for another
 * Gateway must not join it.
 */
int oc_term_same_gateway(const oc_chat_amiga_config *a, const oc_chat_amiga_config *b);

#endif
