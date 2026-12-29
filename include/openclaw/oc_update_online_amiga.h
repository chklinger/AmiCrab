#ifndef OPENCLAW_OC_UPDATE_ONLINE_AMIGA_H
#define OPENCLAW_OC_UPDATE_ONLINE_AMIGA_H

#include <exec/ports.h>

#include "openclaw/oc_update.h"
#include "openclaw/oc_update_manifest.h"
#include "openclaw/oc_update_online.h"
#include "openclaw/oc_update_prefs.h"
#include "openclaw/oc_worker_amiga.h"

/*
 * AmiCrab's online update on its own DOS process (0.9.38): the plan of
 * oc_update_online.h carried out with dos.library, bsdsocket.library and
 * AmiSSL (its own copy of the socket layer, oc_socket_update_amiga.h), so
 * the chat window never waits for it and the Gateway connection, the
 * paired node and its trust play no part. One job at a time:
 *
 *   CHECK    read AmiCrab-Update.txt from the source, verify it with this
 *            build's key, judge it against the running version.
 *   INSTALL  only after the user chose Update for the verified offer: LhA,
 *            free space, private staging drawer, download with progress
 *            (stage, bytes), size and SHA-256, archive table, extraction,
 *            the staged files' digests, <name>.new, the swap
 *            (oc_update_apply_ex, AmiCrabUpdate.pending). The staging
 *            drawer is removed in every case.
 * Cancel works until the swap starts (between blocks of the download and
 * between steps).
 */

typedef enum oc_update_amiga_job {
    OC_UPDATE_AMIGA_CHECK = 1,
    OC_UPDATE_AMIGA_INSTALL = 2
} oc_update_amiga_job;

/* Progress stages (oc_worker_event.stage); the detail is bytes so far. */
typedef enum oc_update_amiga_step {
    OC_UPDATE_STEP_NONE = 0,
    OC_UPDATE_STEP_PREPARE = 1,
    OC_UPDATE_STEP_CONNECT = 2,
    OC_UPDATE_STEP_DOWNLOAD = 3,
    OC_UPDATE_STEP_VERIFY = 4,
    OC_UPDATE_STEP_EXTRACT = 5,
    OC_UPDATE_STEP_INSTALL = 6
} oc_update_amiga_step;

typedef enum oc_update_amiga_error {
    OC_UPDATE_AMIGA_OK = 0,
    OC_UPDATE_AMIGA_NO_KEY = 1,
    OC_UPDATE_AMIGA_SOURCE = 2,
    OC_UPDATE_AMIGA_NETWORK = 3,
    OC_UPDATE_AMIGA_TIMEOUT = 4,
    OC_UPDATE_AMIGA_HTTP = 5,
    OC_UPDATE_AMIGA_TLS = 6,
    OC_UPDATE_AMIGA_MANIFEST = 7,
    OC_UPDATE_AMIGA_NO_LHA = 8,
    OC_UPDATE_AMIGA_SPACE = 9,
    OC_UPDATE_AMIGA_ARCHIVE = 10,
    OC_UPDATE_AMIGA_EXTRACT = 11,
    OC_UPDATE_AMIGA_FILES = 12,      /* staging or .new failed: nothing changed */
    OC_UPDATE_AMIGA_SWAP = 13,       /* swap failed, rolled back */
    OC_UPDATE_AMIGA_ROLLBACK = 14,   /* swap and rollback failed */
    OC_UPDATE_AMIGA_BUSY = 15,
    OC_UPDATE_AMIGA_CANCELLED = 16,
    OC_UPDATE_AMIGA_MEMORY = 17
} oc_update_amiga_error;

#define OC_UPDATE_DETAIL_MAX 160U

typedef struct oc_update_amiga_work {
    oc_update_amiga_job job;
    int manual;
    oc_update_prefs prefs;
    oc_update_version running;
    char install_dir[OC_UPDATE_PATH_MAX];
    /* CHECK result; INSTALL input. */
    oc_update_offer offer;
    oc_update_verdict verdict;
    /* Result. */
    oc_update_amiga_error error;
    int http_status;
    char detail[OC_UPDATE_DETAIL_MAX];
    /* Proof: where the step went (stage name, bytes). */
    char stage_name[OC_UPDATE_STAGE_NAME_MAX];
    unsigned long archive_bytes;
} oc_update_amiga_work;

typedef struct oc_update_amiga {
    int open;
    int running;
    struct MsgPort *port;
    oc_amiga_worker worker;
    oc_update_amiga_work work;
} oc_update_amiga;

int oc_update_amiga_open(oc_update_amiga *update);
/* Cancels and waits for a running job. */
void oc_update_amiga_close(oc_update_amiga *update);
ULONG oc_update_amiga_sigmask(const oc_update_amiga *update);
int oc_update_amiga_idle(const oc_update_amiga *update);

int oc_update_amiga_start_check(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual);
/* offer: the one the CHECK verified (the user said Update to it). */
int oc_update_amiga_start_install(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, const oc_update_offer *offer);
void oc_update_amiga_cancel(oc_update_amiga *update);

/* Dispatches worker messages; 1 when the running job has just finished. */
int oc_update_amiga_handle(oc_update_amiga *update);
/* The finished job's work (until the next start), NULL while one runs. */
oc_update_amiga_work *oc_update_amiga_take(oc_update_amiga *update);
/* The running job's last step and bytes. */
void oc_update_amiga_progress(const oc_update_amiga *update, unsigned int *step, unsigned long *bytes);

/* --- Settings file, record and restart (the window's process) --------- */

/* ENV: first, then ENVARC:; defaults without a file. */
void oc_update_amiga_load_prefs(oc_update_prefs *prefs);
/* Writes ENV: and ENVARC: (the drawer ENVARC:OpenClaw is made). 1 on success. */
int oc_update_amiga_save_prefs(const oc_update_prefs *prefs);
/* Days since 1.1.1978 (DateStamp). */
unsigned long oc_update_amiga_today(void);

typedef struct oc_update_amiga_startup {
    oc_update_startup action;
    oc_update_pending_info info;
    int rollback_ok;           /* ROLLBACK: it worked */
    int result_found;          /* AmiCrabUpdate.result from the watchdog */
    char result[OC_UPDATE_DETAIL_MAX];
} oc_update_amiga_startup;

/* At the start, before any check: the record left in install_dir (see
 * oc_update_startup_action) is confirmed, rolled back or left; a result
 * note of the watchdog is read and deleted. Offline, no network. */
void oc_update_amiga_startup_run(const char *install_dir, const oc_update_version *running,
    oc_update_amiga_startup *startup);

/* The port name the watchdog waits for, and its creation (the window
 * process keeps it until its very end). */
#define OC_UPDATE_RESTART_PORT "AmiCrab.update.restart"
#define OC_UPDATE_RESULT_NAME "AmiCrabUpdate.result"

/* Starts <dir>/OpenClawStart(.bak) UPDATEWATCH ... detached with the
 * window's own arguments for the new AmiCrab; 1 when it runs. */
int oc_update_amiga_start_watchdog(const char *install_dir, const char *arguments);

#endif
