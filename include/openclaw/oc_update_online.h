#ifndef OPENCLAW_OC_UPDATE_ONLINE_H
#define OPENCLAW_OC_UPDATE_ONLINE_H

#include <stddef.h>

#include "openclaw/oc_lha.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_manifest.h"

/*
 * The plan of AmiCrab's online update (0.9.38), platform-free and
 * host-tested (tests/test_update_online.c). The worker
 * (src/oc_update_online_amiga.c) carries it out:
 *
 *   1. read and verify the manifest (oc_update_manifest_verify) and judge
 *      it against the running version (oc_update_judge);
 *   2. after the user chose Update: find LhA, check the free space of the
 *      install volume (oc_update_space_needed), create a fresh private
 *      staging drawer in the install drawer (oc_update_stage_name; it must
 *      not exist yet), download the archive into it with progress,
 *      compare its size and SHA-256 with the manifest;
 *   3. list the archive (oc_lha_list, oc_lha_check) and only then let LhA
 *      extract it into <stage>/x;
 *   4. move exactly the manifest's files from the staging drawer to
 *      <install>/<name>.new and swap them with oc_update_apply_ex under
 *      the record AmiCrabUpdate.pending (backups <name>.bak; header
 *      "<new> <old>", "S" after the complete swap);
 *   5. restart: OpenClawStart UPDATEWATCH starts the new AmiCrab, which
 *      confirms by deleting the record once its window is open; when it
 *      does not within the time or ends before, the watchdog rolls back
 *      and starts the previous AmiCrab. At every start AmiCrab itself
 *      also looks at a record left behind (oc_update_startup_action), so
 *      an update interrupted by a reset or a power cut is finished or
 *      undone without any network, Gateway or node.
 * The staging drawer is deleted afterwards (only the files this update
 * wrote into it).
 */

#define OC_UPDATE_STAGE_PREFIX "AmiCrabUpdate."
#define OC_UPDATE_STAGE_NAME_MAX 32U
#define OC_UPDATE_EXTRACT_DIR "x"
/* Room kept free on the volume beyond what the update writes. */
#define OC_UPDATE_SPACE_MARGIN (128UL * 1024UL)
#define OC_UPDATE_CONFIRM_SECONDS 90UL
#define OC_UPDATE_HEADER_MAX 48U

/* The swap's manifest from a verified offer: scope ONLINE, every file on
 * the online list, AmiCrab among them. 0 with a reason otherwise. */
int oc_update_online_manifest(const oc_update_offer *offer, oc_update_manifest *manifest, char *detail,
    size_t detail_capacity);

/* "<new> <old>" for the record, e.g. "0.9.38+2 0.9.38+1". */
int oc_update_online_header(const oc_update_version *offered, const oc_update_version *running, char *out,
    size_t capacity);

/* Bytes the update needs free on the install volume: the archive, every
 * extracted file, the margin (the swap itself renames, it copies nothing). */
unsigned long oc_update_space_needed(const oc_update_offer *offer, const oc_lha_table *table);

/* "AmiCrabUpdate.<8 hex digits of seed>". */
int oc_update_stage_name(unsigned long seed, char *out, size_t capacity);

/* LhA's command line: "<lha>" -I -Qa -N x "<archive>" "<dest>/". 0 when
 * a path holds a quote, a control byte or the line does not fit. */
int oc_update_lha_command(const char *lha, const char *archive, const char *dest, char *out, size_t capacity);

/* Where LhA may be, in order (the LHA= setting comes first when set). */
extern const char *const oc_update_lha_places[];
extern const unsigned int oc_update_lha_place_count;

typedef struct oc_update_pending_info {
    int valid;
    oc_update_version offered;
    oc_update_version previous;
    int complete;         /* the "S" line */
    unsigned int files;   /* R and N lines */
} oc_update_pending_info;

/* Parses AmiCrabUpdate.pending. */
void oc_update_pending_parse(const char *text, size_t length, oc_update_pending_info *info);

typedef enum oc_update_startup {
    OC_UPDATE_STARTUP_NONE = 0,      /* no record */
    OC_UPDATE_STARTUP_CONFIRM = 1,   /* this is the new version: delete the record */
    OC_UPDATE_STARTUP_ROLLBACK = 2,  /* swap not complete, or the old one runs */
    OC_UPDATE_STARTUP_LEAVE = 3      /* a record of other versions: leave it */
} oc_update_startup;

oc_update_startup oc_update_startup_action(int record_exists, const oc_update_pending_info *info,
    const oc_update_version *running);

/*
 * The headline for the watchdog's AmiCrabUpdate.result note at this start
 * (review3 #5): UNDONE (also an untagged note of an older watchdog, as
 * before), UNDO_FAILED or NOT_UNDONE. NONE: only log it. A note that the
 * update was not undone, or that undoing failed, is superseded when this
 * start itself confirmed or rolled back the record (its own message is
 * the current state).
 */
oc_update_note_kind oc_update_note_headline(const char *note, oc_update_startup action);

/*
 * Where the time of one update job went (#128), numbers only: no host,
 * no path, no byte of the data. Every *_ms is the sum of the tick-exact
 * differences of the AmigaDOS clock (1/50 s) around that step; summed over
 * many short steps that is an unbiased estimate, not a precise one. A
 * clock set back during a step counts that step as 0.
 *
 *   connect   socket, name lookup and TCP connect, every connection
 *   tls       AmiSSL, CA store and handshake (the certificate check included)
 *   send      the request
 *   first     request sent until the first bytes of the answer
 *   receive   first bytes until the end, sink and progress included
 *   write     Write() of the archive (inside receive)
 *   hash      SHA-256 of the archive (inside receive, and the final step)
 *   progress  waiting for the window to take a progress report (inside receive)
 *   verify    CHECK: the manifest's signature; FETCH/INSTALL: size, digest
 *             and the archive table
 *   extract   INSTALL: LhA
 */
/*
 * One connection of a job (#128), numbers and names only: the kind of
 * host (no name), the TCP connect, the TLS setup's phases as the socket
 * layer measured them (oc_socket_tls_times), the answer's status and its
 * receive time. kept: the previous connection carried this request
 * (keep-alive), so it had no connect and no TLS of its own.
 */
#define OC_UPDATE_CONN_MAX 6U

typedef enum oc_update_host_kind {
    OC_UPDATE_HOST_OTHER = 0,
    OC_UPDATE_HOST_GITHUB = 1,      /* github.com */
    OC_UPDATE_HOST_ASSETS = 2       /* GitHub's release download hosts */
} oc_update_host_kind;

typedef struct oc_update_conn {
    int host;
    int secure;
    int kept;
    int http;
    unsigned long tcp_ms;
    unsigned long open_ms;
    unsigned long ctx_ms;
    unsigned long ca_ms;
    unsigned long setup_ms;
    unsigned long hs_ms;
    unsigned long hs_cpu_ms;
    unsigned long hs_wait_ms;
    unsigned long rounds;
    long store_ca;
    long store_end;
    int reused;
    int tls_kept;      /* 1.0.25+3: AmiSSL and SSL_CTX of an earlier connection of this fetch */
    int fallback;      /* 1.0.25+3: sent again fresh after a kept state failed */
    int held;          /* 1.0.25+4: kept: the CHECK left this connection open for this job */
    char version[12];
    char cipher[44];
    unsigned long first_ms;
    unsigned long recv_ms;
    unsigned long bytes;
} oc_update_conn;

oc_update_host_kind oc_update_host_kind_of(const char *host);

/*
 * #128 1.0.25+3: after a connection failed before any answer byte, whether
 * the request goes out once more. was_kept: the request was on a kept-alive
 * connection; on_keep: the connection was made on bsdsocket, AmiSSL and
 * context an earlier connection of this fetch left open; fallback_used: the
 * kept state was already given up once; answered: any answer byte came (or
 * the answer is complete or refused); stopped: cancelled or out of time;
 * socket_result: the failing step's oc_socket_result.
 *   NONE       the failure stands (also any certificate verdict)
 *   FRESH      once more on a fresh connection (the kept state stays)
 *   ALL_FRESH  close the kept state, once more with everything fresh;
 *              no kept state for the rest of the fetch
 */
/*
 * #128 1.0.25+4: whether a finished CHECK keeps its verified connections
 * (and the kept AmiSSL state) in its worker task for the user's answer:
 * keep-alive on, a verified offer (offer), something left to hold (held)
 * and the GitHub source; any_source (internal QA only, never AmiCrab) also
 * the URL source, so the emulator can prove the hold over plain HTTP. The
 * drawer source never holds anything. source: an oc_update_source_kind.
 */
int oc_update_hold_wanted(int source, int any_source, int keep_alive, int offer, int held);

typedef enum oc_update_retry {
    OC_UPDATE_RETRY_NONE = 0,
    OC_UPDATE_RETRY_FRESH = 1,
    OC_UPDATE_RETRY_ALL_FRESH = 2
} oc_update_retry;

oc_update_retry oc_update_retry_after(int was_kept, int on_keep, int fallback_used, int answered, int stopped,
    int socket_result);

/* Two or three lines of at most 77 characters each (a PAL Shell window),
 * separated by '\n', no trailing one; number is 1-based:
 *   #n <gh|assets|other> tcp= o=(open) x=(ctx) ca= hs= c=(cpu) w=(wait)
 *      <version> <cipher> ca#=<store after load>/<after handshake> r= su=
 *      h=<status> first= recv= b=
 * (a kept connection: no times of its own; tls_kept: "ssl=kept" instead
 * of o= x= ca=, the handshake is still its own; fallback: " fb" on the
 * second line). 1 when it fitted. */
int oc_update_conn_format(const oc_update_conn *conn, unsigned int number, char *out, size_t capacity);

typedef struct oc_update_timing {
    unsigned long connections;
    unsigned long connect_ms;
    unsigned long tls_ms;
    unsigned long send_ms;
    unsigned long first_ms;
    unsigned long receive_ms;
    unsigned long write_ms;
    unsigned long hash_ms;
    unsigned long progress_ms;
    unsigned long progress_reports;
    unsigned long reads;
    unsigned long bytes;
    unsigned long verify_ms;
    unsigned long extract_ms;
    unsigned long total_ms;
    unsigned long piece;          /* receive buffer used (bytes) */
    int socket_result;            /* the failing socket step's oc_socket_result, else 0 */
    unsigned int kept;            /* requests carried by a kept connection */
    unsigned int tls_kept;        /* 1.0.25+3: connections on kept AmiSSL and SSL_CTX */
    unsigned int fallbacks;       /* 1.0.25+3: fresh retries after a kept connection or state failed */
    unsigned int hold;            /* 1.0.25+4 CHECK: connections left open for the user's answer */
    unsigned int held;            /* 1.0.25+4 INSTALL/FETCH: requests on a connection the CHECK left open */
    unsigned int conn_count;      /* records in conn (at most OC_UPDATE_CONN_MAX) */
    oc_update_conn conn[OC_UPDATE_CONN_MAX];
} oc_update_timing;

/* *slot += end - start, modulo 2^32; a difference of 2^31 or more (a clock
 * set back) adds nothing. Saturates instead of wrapping. */
void oc_update_timing_add(unsigned long *slot, unsigned long start_ms, unsigned long end_ms);

/* Bytes per second of bytes in ms (0 when ms is 0), without overflow. */
unsigned long oc_update_timing_rate(unsigned long bytes, unsigned long ms);

/* One line, "conn=2 connect=... bytes=... rate=...", always NUL-terminated;
 * 1 when it fitted. */
int oc_update_timing_format(const oc_update_timing *timing, char *out, size_t capacity);

/*
 * Whether a download progress report is due (#128). Every report is a
 * round trip to the window (the worker waits until the window has drawn
 * it), so one goes out after at least min_bytes more AND at least
 * min_ticks since the last one. min_ticks 0: by bytes alone (the 1.0.25
 * behaviour). A clock set back counts as due.
 */
int oc_update_progress_due(unsigned long bytes, unsigned long reported_bytes, unsigned long now_ticks,
    unsigned long reported_ticks, unsigned long min_bytes, unsigned long min_ticks);

/* The download defaults (#128): 16 KiB pieces (one full TLS record per
 * read, a quarter of the Write() calls of 1.0.25), a report at most once
 * a second. The 1.0.25 values stay for the QA comparison. */
#define OC_UPDATE_PIECE 16384U
#define OC_UPDATE_PIECE_LEGACY 4096U
#define OC_UPDATE_REPORT_BYTES 8192UL
#define OC_UPDATE_REPORT_TICKS 50UL

#endif
