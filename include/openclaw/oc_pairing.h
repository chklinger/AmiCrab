#ifndef OPENCLAW_OC_PAIRING_H
#define OPENCLAW_OC_PAIRING_H

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_token_store.h"

/*
 * A login with a pending start token, from its choice to its record
 * (review #4/#5), shared by the chat worker and OpenClawNode and
 * platform-free (tests/test_pairing.c runs it on real files).
 *
 * The approval of a new device can take minutes. Meanwhile Settings may
 * forget the pairing (Neu koppeln: token entry and record removed) or
 * write another token for this connection. A login that was waiting must
 * then neither bring the forgotten pairing back nor overwrite the newer
 * one. So every decision is taken while the token lock is held (and, in
 * AmiCrab, the chat's file lock, which Settings also holds for forget and
 * Save), against the files as they are then:
 *
 *  - oc_pairing_start chooses: the stored record when it is usable,
 *    otherwise the token pending for exactly this connection (or, with no
 *    record at all, the installer's unbound one). It remembers that token
 *    and what the record file looked like (oc_credstore_snapshot).
 *  - oc_pairing_refresh, before every (re)try of the login: the same
 *    token still pending and the record unchanged, or a fresh choice
 *    (another token, the record, nothing). A stale token is never sent
 *    again.
 *  - oc_pairing_finish, once the Gateway accepted the login: in one hold
 *    of the lock, the same token still pending and the record unchanged,
 *    then the record installed (oc_credstore_install_if) and, when it
 *    holds a device token, exactly that token consumed. Otherwise nothing
 *    is written (OC_PAIRING_STALE).
 *
 * The locks are only ever held for these few file accesses, never across
 * network I/O. Lock order: chat file lock, then token lock (as Settings).
 * The pending token lives in the struct only; every exit wipes it.
 */

typedef enum oc_pairing_result {
    /* start/refresh: log in with credential (the pending token, kind
     * bootstrap, in memory only). */
    OC_PAIRING_PENDING = 0,
    /* start/refresh: the stored record is usable; credential holds it. */
    OC_PAIRING_RECORD = 1,
    /* No usable record and no token for this connection (loaded says
     * why: no record, another Gateway, another transport, version 1). */
    OC_PAIRING_NO_TOKEN = 2,
    /* The record is damaged or unreadable: refused, never replaced. */
    OC_PAIRING_DAMAGED = 3,
    /* A pending token (or a device token from the Gateway) that cannot be
     * a credential: nothing sent, nothing written. */
    OC_PAIRING_TOKEN_INVALID = 4,
    /* The token lock could not be had or the token file not be read:
     * nothing decided, nothing written; try again later. */
    OC_PAIRING_BUSY = 5,
    /* finish: the token was forgotten or replaced, or the record changed,
     * while the login waited: nothing written (refresh decides anew). */
    OC_PAIRING_STALE = 6,
    /* finish: the record could not be written; the previous one stays. */
    OC_PAIRING_SAVE_FAILED = 7,
    /* finish: the record is written (consume_failed: the spent token could
     * not be removed; harmless, the Gateway refuses it). */
    OC_PAIRING_INSTALLED = 8,
    OC_PAIRING_INVALID = 9
} oc_pairing_result;

typedef struct oc_pairing {
    oc_token_store_ops ops;
    /* The caller's strings; they outlive the pairing. */
    const char *token_path;
    const char *credential_path;
    const char *gateway_id;
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    char binding[OC_TOKEN_BINDING_CAPACITY];
    /* The pending token while active. */
    char token[OC_CREDSTORE_TOKEN_CAPACITY];
    oc_credstore_snapshot record;
    /* The last oc_credstore_load_for result of start/refresh. */
    oc_credstore_result loaded;
    /* The token may be the unbound line (no record at all). */
    int allow_legacy;
    int active;
    int consume_failed;
} oc_pairing;

/* Nothing pending; safe on a fresh or wiped struct. */
void oc_pairing_init(oc_pairing *pairing);

oc_pairing_result oc_pairing_start(oc_pairing *pairing, const oc_token_store_ops *ops,
    const char *token_path, const char *credential_path, const char *gateway_id,
    const char *transport, const char *binding, oc_credential *credential);

/* Not active: as start with the remembered arguments. Active: PENDING
 * while nothing changed, with credential (re)filled from the confirmed
 * pending token, so a fresh zeroed credential works too (#129: each
 * OpenClawNode handshake has its own); otherwise the pending token is
 * dropped and the choice made anew. BUSY leaves credential wiped and the
 * token pending for the next try. */
oc_pairing_result oc_pairing_refresh(oc_pairing *pairing, oc_credential *credential);

/* device_token NULL: the Gateway issued none, the record holds the start
 * token itself (kind bootstrap) and the token stays in the file. Always
 * leaves the pairing inactive and wiped. */
oc_pairing_result oc_pairing_finish(oc_pairing *pairing, const char *device_token);

/* Abort: the pending token and the snapshot are wiped, nothing written. */
void oc_pairing_wipe(oc_pairing *pairing);

#endif
