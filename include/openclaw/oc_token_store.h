#ifndef OPENCLAW_OC_TOKEN_STORE_H
#define OPENCLAW_OC_TOKEN_STORE_H

#include <stddef.h>

#include "openclaw/oc_token_file.h"

/*
 * The pending bootstrap token files on disk (#4/#5), platform-free with
 * the file primitives and the lock as ops (oc_token_store_amiga.c on the
 * Amiga, a fault-injecting fake in tests/test_token_store.c).
 *
 * Names (review: rollback). The bound entries (oc_token_file.h) live in
 * <path>.bind, never in <path> itself: an older AmiCrab or OpenClawNode
 * reads the first line of OpenClaw.token[.n] / gateway-token as a raw
 * token and would send "BIND <binding> <token>" (another Gateway's
 * secret) to its Gateway. <path> keeps the old one-line format, written
 * only by older versions and by the installer.
 *
 * Migration. Every operation first joins a <path> it finds to <path>.bind
 * (oc_token_file_merge: duplicates skipped), writes <path>.bind atomically
 * and only then removes <path>.bak and <path>. Interrupted anywhere, the
 * next operation redoes it without loss and without duplicates. After a
 * rollback the older version finds no token file (it asks for a token)
 * instead of a foreign one.
 *
 * Atomic and synchronised. Each operation is one read-modify-write under
 * ops->lock, which the Amiga implements as a named public semaphore
 * shared by AmiCrab's tasks and OpenClawNode: the node taking its token
 * and the chat's Save writing one never overwrite each other. A rewrite
 * keeps the old complete file as .bak until the new complete .tmp has the
 * final name (AmigaDOS Rename does not replace); a <name> missing next to
 * its .bak is put back first (only writers holding the lock rename, so
 * there is no writer mid-way to undo). A removal deletes the .bak first,
 * so no recovery ever brings back a consumed or forgotten token.
 *
 * Fail closed. A file that cannot be read (oversized, I/O error), a lock
 * that cannot be had, an existence that cannot be told (exists -1), or
 * names that the file system would cut (ops->name_max) change nothing;
 * find reports no token then.
 *
 * Stale old-writer leftovers: a <path>.tmp without <path> and <path>.bak
 * is the unfinished write of an older version, which no version ever
 * reads (complete or torn, nobody can tell). It is never taken as a
 * token; a change operation removes it (it may hold a secret).
 */

#define OC_TOKEN_STORE_SUFFIX ".bind"
#define OC_TOKEN_STORE_PATH_MAX 512U

typedef struct oc_token_store_ops {
    void *user;
    /* 1 when the lock is held (then unlock follows), 0: fail closed. */
    int (*lock)(void *user);
    void (*unlock)(void *user);
    /* 1 exists, 0 does not, -1 unknown (in use, I/O error): every
     * decision that depends on it fails closed. */
    int (*exists)(void *user, const char *path);
    /* 1 read (length set, data NUL-terminated), 0 no such file, -1 error
     * or does not fit capacity - 1. */
    int (*read)(void *user, const char *path, char *data, size_t capacity, size_t *length);
    /* A complete new file (created or replaced), flushed. 1 on success. */
    int (*write)(void *user, const char *path, const char *data, size_t length);
    /* Never replaces an existing target. 1 on success. */
    int (*rename)(void *user, const char *from, const char *to);
    /* 1 when path is gone afterwards (also when it did not exist); 0
     * when it may still be there. */
    int (*remove)(void *user, const char *path);
    /* Longest file name the file system keeps (FFS: 30); 0 = no limit. */
    size_t name_max;
} oc_token_store_ops;

typedef enum oc_token_store_result {
    OC_TOKEN_STORE_OK = 0,
    /* take: no token for this binding. */
    OC_TOKEN_STORE_NOT_FOUND = 1,
    /* An argument, an unreadable or oversized file, a full file. */
    OC_TOKEN_STORE_INVALID = 2,
    OC_TOKEN_STORE_IO_ERROR = 3,
    OC_TOKEN_STORE_BUSY = 4,
    /* take: the caller's accept refused (nothing changed). */
    OC_TOKEN_STORE_REFUSED = 5
} oc_token_store_result;

/*
 * A batch (review: Save waited for the lock once per token file, up to a
 * dozen times): the lock is taken once by begin, with the inner ops' own
 * bounded wait; every operation run through batch->ops then needs no
 * further wait. When begin could not have it, every operation of the batch
 * returns OC_TOKEN_STORE_BUSY (find: no token) at once. end releases it.
 * Only the task that began the batch may use batch->ops.
 */
typedef struct oc_token_store_batch {
    const oc_token_store_ops *inner;
    oc_token_store_ops ops;
    int held;
    int busy;
} oc_token_store_batch;

void oc_token_store_batch_begin(oc_token_store_batch *batch, const oc_token_store_ops *inner);
void oc_token_store_batch_end(oc_token_store_batch *batch);

/* path is the old name (OpenClaw.token[.n], gateway-token). */
oc_token_match oc_token_store_find(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, char *token, size_t capacity);
oc_token_store_result oc_token_store_put(const oc_token_store_ops *ops, const char *path,
    const char *binding, const char *token);
/* The token a pairing used is spent (oc_token_file_consume). */
oc_token_store_result oc_token_store_consume(const oc_token_store_ops *ops, const char *path,
    const char *binding, const char *token);
/* Neu koppeln / already paired (oc_token_file_forget). */
oc_token_store_result oc_token_store_forget(const oc_token_store_ops *ops, const char *path,
    const char *binding);
/* Unbound tokens bound to owner ("" or NULL: to none). */
oc_token_store_result oc_token_store_bind(const oc_token_store_ops *ops, const char *path,
    const char *owner);
/* Speichern: only owner's entry (and keep_legacy's unbound line) stays. */
oc_token_store_result oc_token_store_keep(const oc_token_store_ops *ops, const char *path,
    const char *owner, int keep_legacy);

/*
 * A one-shot take (not used by the node since the pairing is installed only
 * after authentication, oc_credstore_install; kept for tools): under one hold of
 * the lock the token for binding is found, handed to accept (which stores
 * it as the bootstrap credential; 1 = stored), and only then consumed.
 * accept failing changes nothing; the consumption failing after accept
 * leaves the token in the file (OC_TOKEN_STORE_IO_ERROR; the next start is
 * already paired and forgets it), never loses another binding's entry.
 */
oc_token_store_result oc_token_store_take(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, int (*accept)(void *user, const char *token),
    void *accept_user);

/*
 * One hold of the lock (review #4/#5: a decision about a pending token
 * must see the same files it changes). The token now pending for binding
 * ("" and OC_TOKEN_NONE when none; with allow_legacy also the unbound
 * line, OC_TOKEN_LEGACY) is handed to step, which may do its own small
 * file work meanwhile (never network).
 * When step answers OC_TOKEN_STEP_CONSUME and change_allowed, exactly
 * that token is consumed before the lock is released. A store that cannot
 * be read (or, with change_allowed, migrated) does not call step.
 * Returns OK, or why the lock, the read or the consumption failed; step's
 * own result travels through user.
 */
#define OC_TOKEN_STEP_KEEP 0
#define OC_TOKEN_STEP_CONSUME 1
oc_token_store_result oc_token_store_hold(const oc_token_store_ops *ops, const char *path,
    const char *binding, int allow_legacy, int change_allowed,
    int (*step)(void *user, const char *token, oc_token_match match), void *user);

#endif
