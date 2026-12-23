#ifndef OPENCLAW_OC_UPDATE_H
#define OPENCLAW_OC_UPDATE_H

#include <stddef.h>

/*
 * Atomic-per-file replacement of the installed Companion programs (app.update).
 *
 * The new files are uploaded beforehand as <dir>/<name>.new (fs.writeFile in
 * chunks). oc_update_apply then
 *   1. validates the manifest: every name is on the fixed list of updatable
 *      package files (identity, credentials, tokens and OpenClawNode.prefs
 *      are never touched), unique, with a lowercase SHA-256 and a size;
 *   2. verifies every <name>.new against size and SHA-256: any mismatch or a
 *      missing file stops here, before a single installed file changes;
 *   3. removes stale <name>.bak files from an earlier update;
 *   4. writes OpenClawUpdate.pending (version, then "R name" for a replaced
 *      file, "N name" for a newly added one) for the restart watchdog;
 *   5. swaps file by file: <name> -> <name>.bak, <name>.new -> <name>;
 *      a failing rename rolls every already swapped file back in reverse
 *      order (<name> -> <name>.new, <name>.bak -> <name>) and removes the
 *      pending file, so the installation is again the old one;
 *   6. sets the protection bits of the package (programs rwed, scripts
 *      rweds, documents and icons rwd).
 * The .bak files stay for a manual or watchdog rollback until the next
 * update. oc_update_rollback_pending restores the state recorded in
 * OpenClawUpdate.pending (used by OpenClawStart RESTART when the new node
 * does not come online).
 *
 * The module performs no I/O itself; the platform supplies oc_update_ops,
 * so the whole flow, including every failure point, is tested on the host.
 */

#define OC_UPDATE_FILES_MAX 10U
#define OC_UPDATE_NAME_MAX 32U
#define OC_UPDATE_VERSION_MAX 32U
#define OC_UPDATE_SHA256_HEX 65U
#define OC_UPDATE_PATH_MAX 320U
#define OC_UPDATE_PENDING_NAME "OpenClawUpdate.pending"
#define OC_UPDATE_PENDING_MAX 1024U

typedef enum oc_update_kind {
    OC_UPDATE_KIND_PROGRAM = 0,  /* rwed, no script bit */
    OC_UPDATE_KIND_SCRIPT = 1,   /* rweds */
    OC_UPDATE_KIND_DATA = 2      /* rwd, not executable */
} oc_update_kind;

typedef struct oc_update_file {
    char name[OC_UPDATE_NAME_MAX];
    char sha256[OC_UPDATE_SHA256_HEX];
    unsigned long size;
} oc_update_file;

typedef struct oc_update_manifest {
    char version[OC_UPDATE_VERSION_MAX];
    oc_update_file files[OC_UPDATE_FILES_MAX];
    unsigned int count;
    int restart;                   /* restart the node after the swap */
    unsigned long confirm_seconds; /* watchdog: wait for the new node */
} oc_update_manifest;

typedef enum oc_update_result {
    OC_UPDATE_OK = 0,
    OC_UPDATE_INVALID_MANIFEST = 1,
    OC_UPDATE_VERIFY_FAILED = 2,      /* nothing installed was changed */
    OC_UPDATE_PREPARE_FAILED = 3,     /* nothing installed was changed */
    OC_UPDATE_ROLLED_BACK = 4,        /* swap failed, old files restored */
    OC_UPDATE_ROLLBACK_FAILED = 5     /* swap failed and so did the rollback */
} oc_update_result;

/* Platform primitives; each returns 0 or an AmigaDOS error code. */
typedef struct oc_update_ops {
    void *user;
    int (*hash)(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size);
    /* 1 when the object exists, 0 when it does not. */
    int (*exists)(void *user, const char *path);
    int (*rename)(void *user, const char *from_path, const char *to_path);
    int (*remove)(void *user, const char *path);
    int (*protect)(void *user, const char *path, oc_update_kind kind);
    int (*write_text)(void *user, const char *path, const char *text, size_t length);
    int (*read_text)(void *user, const char *path, char *out, size_t cap, size_t *length);
} oc_update_ops;

/* Kind of an updatable package file; -1 when the name may not be updated. */
int oc_update_file_kind(const char *name);

/* Checks names, digests, sizes and duplicates. Returns OC_UPDATE_OK or
 * OC_UPDATE_INVALID_MANIFEST with a reason in `detail`. */
oc_update_result oc_update_validate(const oc_update_manifest *manifest, char *detail, size_t detail_capacity);

/* "<dir>/<name><suffix>" with ':' or '/' handled; 0 when it does not fit. */
int oc_update_join(char *out, size_t capacity, const char *dir, const char *name, const char *suffix);

/*
 * Runs the whole update in `dir` (the install drawer). `detail` receives a
 * one-line human summary (the failing file, step, and AmigaDOS code on
 * failure); *error_code the AmigaDOS code of the first failure (0 if none).
 */
oc_update_result oc_update_apply(
    const oc_update_ops *ops,
    const char *dir,
    const oc_update_manifest *manifest,
    char *detail,
    size_t detail_capacity,
    int *error_code);

/*
 * Restores the installation recorded in <dir>/OpenClawUpdate.pending: every
 * "R name" gets its <name>.bak back, every "N name" is removed; the pending
 * file is deleted afterwards. Returns OC_UPDATE_OK (also when no pending
 * file exists: *restored is 0 then) or OC_UPDATE_ROLLBACK_FAILED.
 */
oc_update_result oc_update_rollback_pending(
    const oc_update_ops *ops,
    const char *dir,
    unsigned int *restored,
    char *detail,
    size_t detail_capacity);

#endif
