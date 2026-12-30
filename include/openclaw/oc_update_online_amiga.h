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
 *   FETCH    (#128, internal QA only, never started by AmiCrab) the
 *            download of INSTALL with the same code: a private drawer in
 *            the given drawer, the archive, its size, SHA-256 and table;
 *            then the drawer is removed. No LhA, no version judgement, no
 *            file of an installation, no setting.
 * Cancel works until the swap starts (between blocks of the download and
 * between steps).
 *
 * Hold (#128 1.0.25+4, GitHub source): a CHECK that found a verified offer
 * does not end its worker. The worker reports HELD (the result is then
 * ready, oc_update_amiga_take) and waits in its own task, with Wait()
 * only, keeping the connections whose verified peers answered it and the
 * kept AmiSSL state, until the window decides:
 *   Update     oc_update_amiga_continue_install: the same task runs INSTALL
 *              on them (a request reuses a connection only for exactly its
 *              verified origin; GitHub's redirects and the archive URL as
 *              always; a connection the server closed meanwhile: a fresh
 *              one, nothing written twice). Nothing of the archive is asked
 *              for before that.
 *   otherwise  oc_update_amiga_release (Later, Ignore, the window closed,
 *              another check), oc_update_amiga_close (AmiCrab ends), or a
 *              break signal in the worker: the worker closes everything in
 *              its task and ends. The window never waits for that except
 *              in oc_update_amiga_close, as for any running job.
 * Sockets, bsdsocket.library and AmiSSL stay in the worker task: never
 * given to the window or another task.
 *
 * Every job leaves where its time went in work.timing (#128); CHECK and
 * INSTALL started by AmiCrab also leave that line, numbers only, in
 * ENV:OpenClaw/AmiCrabUpdate-check.times or -install.times (RAM, the last
 * job of each kind).
 */

typedef enum oc_update_amiga_job {
    OC_UPDATE_AMIGA_CHECK = 1,
    OC_UPDATE_AMIGA_INSTALL = 2,
    OC_UPDATE_AMIGA_FETCH = 3
} oc_update_amiga_job;

#define OC_UPDATE_TIMES_CHECK "ENV:OpenClaw/AmiCrabUpdate-check.times"
#define OC_UPDATE_TIMES_INSTALL "ENV:OpenClaw/AmiCrabUpdate-install.times"

/* Progress stages (oc_worker_event.stage); the detail is bytes so far. */
typedef enum oc_update_amiga_step {
    OC_UPDATE_STEP_NONE = 0,
    OC_UPDATE_STEP_PREPARE = 1,
    OC_UPDATE_STEP_CONNECT = 2,
    OC_UPDATE_STEP_DOWNLOAD = 3,
    OC_UPDATE_STEP_VERIFY = 4,
    OC_UPDATE_STEP_EXTRACT = 5,
    OC_UPDATE_STEP_INSTALL = 6,
    /* 1.0.25+4: the CHECK's result is ready and its worker holds the
     * connections for the user's answer (detail: connections held). */
    OC_UPDATE_STEP_HELD = 7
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
    /* #128: 1 = the 1.0.25 transfer (4 KiB pieces, a report every 8 KiB)
     * for the QA comparison; 0 = OC_UPDATE_PIECE and OC_UPDATE_REPORT_*. */
    int legacy_transfer;
    /* #128: write the timing line to OC_UPDATE_TIMES_* at the end. */
    int note_times;
    /* #128 (GITHUB source): keep-alive for a redirect to the same host;
     * 1.0.25+3: on for AmiCrab, QA may switch it off. */
    int keep_alive;
    /* #128 1.0.25+3 (GITHUB source): bsdsocket, AmiSSL and the verifying
     * SSL_CTX kept across the connections of one fetch (oc_amiga_tls_keep);
     * on for AmiCrab, QA may switch it off. */
    int tls_keep;
    /* #128 1.0.25+4 hold: allowed (AmiCrab: on; QA: qa_hold), also for a
     * verdict other than OFFER and for the URL source (QA only). */
    int hold_allowed;
    int hold_any_verdict;
    int hold_any_source;
    /* Written under Forbid only: the window's command to the holding
     * worker (0, OC_UPDATE_AMIGA_INSTALL or _FETCH) and the worker's
     * decision to let go (then no command is accepted any more). */
    volatile int hold_command;
    volatile int hold_leaving;
    oc_update_timing timing;
} oc_update_amiga_work;

typedef struct oc_update_amiga {
    int open;
    int running;
    int qa;              /* #128 internal QA: no timing note, ever */
    int qa_keep_alive;   /* #128 internal QA: the next jobs use keep-alive */
    int qa_tls_keep;     /* #128 internal QA: the next jobs keep AmiSSL per fetch */
    int qa_hold;         /* #128 1.0.25+4 internal QA: the next CHECK holds (any verdict) */
    int qa_any_source;   /* #128 1.0.25+4 internal QA: keep-alive and hold also for the URL source */
    /* 1.0.25+4: the CHECK's result was taken while its worker holds; a
     * release was asked for; the running job continued a hold. */
    int holding;
    int releasing;
    int continued;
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
/* FETCH (internal QA, #128): dest is a drawer for the private download
 * drawer; legacy 1 = the 1.0.25 transfer. Never writes a setting, a
 * timing note or anything outside that private drawer. */
int oc_update_amiga_start_fetch(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *dest, const oc_update_offer *offer, int legacy);
/* Internal QA (#128): from now on no job leaves a timing note; same 1:
 * the worker at the caller's priority instead of one below it. AmiCrab
 * never calls this. */
void oc_update_amiga_qa(oc_update_amiga *update, int same);
/* Internal QA (#128, after oc_update_amiga_qa): the next jobs carry a
 * GitHub redirect to the same host on the verified connection (keep) and
 * keep AmiSSL and its verifying context for the connections of one fetch
 * (tls_keep). Both 0 after oc_update_amiga_qa: the 1.0.25 transport.
 * Without oc_update_amiga_qa (AmiCrab) both are on. */
void oc_update_amiga_qa_keep_alive(oc_update_amiga *update, int keep);
void oc_update_amiga_qa_tls_keep(oc_update_amiga *update, int keep);
void oc_update_amiga_cancel(oc_update_amiga *update);
/* #128 1.0.25+4: the worker of the taken CHECK result still holds its
 * connections for the user's answer. */
int oc_update_amiga_holding(const oc_update_amiga *update);
/* Update on the held connections: 1 when the holding worker took the job
 * (then running as after start_install); 0 when nothing is held (or the
 * worker is just letting go, or the source changed): use start_install
 * once oc_update_amiga_idle. */
int oc_update_amiga_continue_install(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, const oc_update_offer *offer);
/* The same for FETCH (internal QA). */
int oc_update_amiga_continue_fetch(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *dest, const oc_update_offer *offer, int legacy);
/* Lets the holding worker go (never waits); idle once it has ended. */
void oc_update_amiga_release(oc_update_amiga *update);
/* Internal QA (after oc_update_amiga_qa): the next CHECKs hold whatever
 * their verdict (hold), keep-alive and hold also for the URL source
 * (any_source). AmiCrab never calls this. */
void oc_update_amiga_qa_hold(oc_update_amiga *update, int hold, int any_source);

/* Dispatches worker messages; 1 when the running job has just finished
 * (or, 1.0.25+4, a CHECK's result is ready and its worker holds). */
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
