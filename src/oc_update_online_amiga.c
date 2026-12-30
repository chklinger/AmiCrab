#include <string.h>

#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <dos/var.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_launch_amiga.h"
#include "openclaw/oc_lha.h"
#include "openclaw/oc_sha256.h"
#include "openclaw/oc_socket_update_amiga.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_update_keys.h"
#include "openclaw/oc_update_net.h"
#include "openclaw/oc_update_online_amiga.h"
#include "openclaw/oc_version.h"

/* Connect, TLS and send of one request each have their own budget
 * (OC_UPDATE_*_TICKS, #53); then silence on the line. */
#define UPD_IDLE_TICKS (60UL * 50UL)
#define UPD_TREE_DEPTH 6
/* #128 1.0.25+4: the window's wake-up for a holding worker (its command
 * is in work->hold_command; the signal alone means nothing). */
#define UPD_HOLD_SIGNAL SIGBREAKF_CTRL_F

static ULONG now_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (ULONG)stamp.ds_Days * 4320000UL + (ULONG)stamp.ds_Minute * 3000UL + (ULONG)stamp.ds_Tick;
}

/* Milliseconds at tick resolution, modulo 2^32 (timing only, #128). */
static unsigned long now_ms(void)
{
    return ((unsigned long)now_ticks() * 20UL) & 0xFFFFFFFFUL;
}

static unsigned int piece_size(const oc_update_amiga_work *work)
{
    return work->legacy_transfer ? OC_UPDATE_PIECE_LEGACY : OC_UPDATE_PIECE;
}

/* A progress report, its round trip to the window counted (#128). */
static void report(oc_amiga_worker_context *context, oc_update_timing *timing, unsigned int step,
    unsigned long bytes)
{
    unsigned long start;
    start = now_ms();
    (void)oc_amiga_worker_progress(context, step, bytes);
    if (timing != NULL) {
        oc_update_timing_add(&timing->progress_ms, start, now_ms());
        timing->progress_reports++;
    }
}

static void say(oc_update_amiga_work *work, const char *first, const char *second)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, work->detail, sizeof(work->detail));
    oc_buffer_append_text(&buffer, first);
    if (second != NULL) oc_buffer_append_text(&buffer, second);
    if (!oc_buffer_finish(&buffer)) work->detail[sizeof(work->detail) - 1U] = '\0';
}

static int join(char *out, size_t capacity, const char *dir, const char *name)
{
    return oc_update_join(out, capacity, dir, name, NULL);
}

static int exists(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == 0) return 0;
    UnLock(lock);
    return 1;
}

/* --- cancellation --------------------------------------------------------- */

typedef struct upd_cancel {
    oc_amiga_worker_context *context;
    ULONG deadline;
    int timed_out;
} upd_cancel;

static int upd_cancelled(void *user)
{
    upd_cancel *cancel;
    cancel = (upd_cancel *)user;
    if (oc_amiga_worker_cancel_requested(cancel->context)) return 1;
    if (oc_update_deadline_passed((unsigned long)now_ticks(), (unsigned long)cancel->deadline)) {
        cancel->timed_out = 1;
        return 1;
    }
    return 0;
}

/* --- sinks ---------------------------------------------------------------- */

typedef struct mem_sink {
    char *buffer;
    size_t length;
    size_t capacity;
} mem_sink;

static int sink_memory(void *user, const unsigned char *data, size_t length)
{
    mem_sink *sink;
    sink = (mem_sink *)user;
    if (length > sink->capacity - sink->length) return 1;
    memcpy(sink->buffer + sink->length, data, length);
    sink->length += length;
    return 0;
}

typedef struct file_sink {
    BPTR file;
    oc_sha256 sha;
    unsigned long bytes;
    unsigned long reported;
    unsigned long reported_ticks;
    unsigned long report_ticks;
    oc_amiga_worker_context *context;
    oc_update_timing *timing;
} file_sink;

static int sink_file(void *user, const unsigned char *data, size_t length)
{
    file_sink *sink;
    unsigned long start;
    unsigned long middle;
    unsigned long now;
    LONG written;
    sink = (file_sink *)user;
    if (oc_amiga_worker_cancel_requested(sink->context)) return 1;
    start = now_ms();
    written = Write(sink->file, (APTR)data, (LONG)length);
    middle = now_ms();
    oc_update_timing_add(&sink->timing->write_ms, start, middle);
    if (written != (LONG)length) return 1;
    oc_sha256_update(&sink->sha, data, length);
    oc_update_timing_add(&sink->timing->hash_ms, middle, now_ms());
    sink->bytes += (unsigned long)length;
    now = (unsigned long)now_ticks();
    if (oc_update_progress_due(sink->bytes, sink->reported, now, sink->reported_ticks,
            OC_UPDATE_REPORT_BYTES, sink->report_ticks)) {
        sink->reported = sink->bytes;
        sink->reported_ticks = now;
        report(sink->context, sink->timing, OC_UPDATE_STEP_DOWNLOAD, sink->bytes);
    }
    return 0;
}

/* --- fetching -------------------------------------------------------------- */

typedef enum fetch_result {
    FETCH_OK = 0,
    FETCH_UNREACHABLE,
    FETCH_TIMEOUT,
    FETCH_HTTP,
    FETCH_TLS,
    FETCH_TOO_LARGE,
    FETCH_SINK,
    FETCH_CANCELLED,
    FETCH_MEMORY
} fetch_result;

static fetch_result fetch_drawer(const char *path, unsigned long limit, oc_update_sink sink, void *sink_user,
    oc_amiga_worker_context *context, unsigned int piece_bytes, oc_update_timing *timing)
{
    unsigned char *piece;
    unsigned long total;
    unsigned long start;
    BPTR file;
    fetch_result result;
    timing->piece = piece_bytes;
    piece = (unsigned char *)AllocVec((ULONG)piece_bytes, MEMF_ANY);
    if (piece == NULL) return FETCH_MEMORY;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (file == 0) {
        FreeVec(piece);
        return FETCH_UNREACHABLE;
    }
    total = 0UL;
    result = FETCH_OK;
    start = now_ms();
    for (;;) {
        LONG got;
        if (oc_amiga_worker_cancel_requested(context)) { result = FETCH_CANCELLED; break; }
        got = Read(file, piece, (LONG)piece_bytes);
        if (got < 0L) { result = FETCH_UNREACHABLE; break; }
        if (got == 0L) break;
        timing->reads++;
        if ((unsigned long)got > limit - total) { result = FETCH_TOO_LARGE; break; }
        if (sink(sink_user, piece, (size_t)got) != 0) {
            result = oc_amiga_worker_cancel_requested(context) ? FETCH_CANCELLED : FETCH_SINK;
            break;
        }
        total += (unsigned long)got;
    }
    oc_update_timing_add(&timing->receive_ms, start, now_ms());
    timing->bytes += total;
    Close(file);
    FreeVec(piece);
    return result;
}

/* The record of the next connection, or a scratch one when all are used. */
static oc_update_conn *conn_slot(oc_update_timing *timing, oc_update_conn *scratch)
{
    oc_update_conn *c;
    c = timing->conn_count < OC_UPDATE_CONN_MAX ? &timing->conn[timing->conn_count++] : scratch;
    memset(c, 0, sizeof(*c));
    c->store_ca = -1L;
    c->store_end = -1L;
    return c;
}

static void conn_tls(oc_update_conn *c, const oc_socket_tls_times *t)
{
    c->open_ms = t->open_ms;
    c->ctx_ms = t->ctx_ms;
    c->ca_ms = t->ca_ms;
    c->setup_ms = t->setup_ms;
    c->hs_ms = t->hs_ms;
    c->hs_cpu_ms = t->hs_cpu_ms;
    c->hs_wait_ms = t->hs_wait_ms;
    c->rounds = t->rounds;
    c->store_ca = t->store_ca;
    c->store_end = t->store_end;
    c->reused = t->reused;
    c->tls_kept = t->kept;
    memcpy(c->version, t->version, sizeof(c->version));
    c->version[sizeof(c->version) - 1U] = '\0';
    memcpy(c->cipher, t->cipher, sizeof(c->cipher));
    c->cipher[sizeof(c->cipher) - 1U] = '\0';
}

/* --- the job's connections (#128) ------------------------------------------ */

/*
 * Every connection of one job lives in the job's pool, which the worker
 * body allocates in this worker task and closes at its very end; nothing
 * of it is ever global, given to another task or left behind.
 *
 * keep_alive (GITHUB source; AmiCrab since 1.0.25+3): every request asks
 * for keep-alive. A request goes out on an open connection of the pool
 * only when that connection's verified peer is exactly the request's
 * scheme, host and port (oc_update_same_origin) and its last answer was
 * framed and read exactly to its end (a redirect's body, or since
 * 1.0.25+4 a complete 200: oc_update_response_reusable(_done)); every
 * other redirect, check and limit is the same.
 *
 * tls_keep (1.0.25+3, GITHUB source): bsdsocket.library, AmiSSL and the
 * CA-verifying SSL_CTX are made once (oc_amiga_tls_keep in the pool) and
 * closed after the pool's last socket. A connection to another host still
 * gets its own socket, SSL, SNI, host name check and a full handshake with
 * the chain checked; no session is resumed. Without it every socket owns
 * the task's one bsdsocket base, so the pool then has one open connection
 * at most.
 *
 * Hold (1.0.25+4): a CHECK with a verified offer leaves its open
 * connections and the kept state in the pool while the user decides; on
 * Update the same task carries INSTALL on them (update_body).
 *
 * Fallback: a kept connection that fails before any answer byte (also one
 * the server closed during the hold) is closed and the request sent once
 * more on a fresh connection; nothing reached the sink. When a connection
 * on the kept state fails before any answer byte (not a certificate
 * verdict, cancel or timeout), every socket and the kept state are closed
 * and the request sent once more with everything fresh, as without
 * tls_keep, which then holds for the rest of the job.
 */
#define UPD_POOL_MAX 2U

typedef struct upd_conn {
    int open;           /* the socket below may be in use (closing an unused one is harmless) */
    int on_keep;        /* made on the pool's kept AmiSSL state */
    int held;           /* left open by the CHECK for this job */
    unsigned long used; /* last use (pool clock), to give up the oldest */
    oc_update_url origin;  /* the verified peer: secure, host, port (no path) */
    oc_amiga_socket socket;
    oc_socket_tls_times tls_times;
} upd_conn;

typedef struct upd_pool {
    int keep_alive;
    int tls_keep;
    int fallback_used;
    unsigned long clock;
    oc_amiga_tls_keep keep;
    upd_conn conn[UPD_POOL_MAX];
} upd_pool;

static void pool_init(upd_pool *pool, int keep_alive, int tls_keep)
{
    unsigned int i;
    memset(pool, 0, sizeof(*pool));
    pool->keep_alive = keep_alive ? 1 : 0;
    pool->tls_keep = tls_keep ? 1 : 0;
    oc_amiga_tls_keep_init(&pool->keep);
    for (i = 0U; i < UPD_POOL_MAX; i++) oc_amiga_socket_init(&pool->conn[i].socket);
}

static void conn_close(upd_conn *slot)
{
    if (!slot->open) return;
    oc_amiga_socket_close(&slot->socket);
    oc_amiga_socket_init(&slot->socket);
    slot->open = 0;
    slot->on_keep = 0;
    slot->held = 0;
}

static void pool_close_sockets(upd_pool *pool)
{
    unsigned int i;
    for (i = 0U; i < UPD_POOL_MAX; i++) conn_close(&pool->conn[i]);
}

/* Every socket first, then the kept state (oc_amiga_tls_keep_close). */
static void pool_close(upd_pool *pool)
{
    pool_close_sockets(pool);
    oc_amiga_tls_keep_close(&pool->keep);
}

static unsigned int pool_open_count(const upd_pool *pool)
{
    unsigned int i;
    unsigned int n;
    n = 0U;
    for (i = 0U; i < UPD_POOL_MAX; i++) if (pool->conn[i].open) n++;
    return n;
}

/* The open connection whose verified peer is the url's origin. */
static upd_conn *pool_find(upd_pool *pool, const oc_update_url *url)
{
    unsigned int i;
    if (!pool->keep_alive) return NULL;
    for (i = 0U; i < UPD_POOL_MAX; i++)
        if (pool->conn[i].open && oc_update_same_origin(&pool->conn[i].origin, url)) return &pool->conn[i];
    return NULL;
}

/* A free slot for a new connection: without the kept state no other
 * socket may be open (one bsdsocket base per task); else the oldest goes
 * when both are in use. */
static upd_conn *pool_fresh(upd_pool *pool)
{
    unsigned int i;
    upd_conn *oldest;
    if (!pool->tls_keep) pool_close_sockets(pool);
    oldest = NULL;
    for (i = 0U; i < UPD_POOL_MAX; i++) {
        if (!pool->conn[i].open) return &pool->conn[i];
        if (oldest == NULL || pool->conn[i].used < oldest->used) oldest = &pool->conn[i];
    }
    conn_close(oldest);
    return oldest;
}

/*
 * Before a request goes out on a kept connection (#128 1.0.25+4): one
 * look of at most a millisecond whether the line is still quiet. A
 * server that closed it during the hold (FIN, close_notify, reset) or
 * left any byte on it makes it unusable: it is closed before anything is
 * sent, and the request takes a fresh connection. TLS records without
 * data (a session ticket) leave it quiet.
 */
static int conn_quiet(upd_conn *slot)
{
    unsigned char probe[16];
    size_t got;
    got = 0U;
    return oc_amiga_socket_receive_wait(&slot->socket, probe, sizeof(probe), &got, 1U, NULL, NULL) ==
        OC_SOCKET_TIMEOUT;
}

static fetch_result fetch_url(upd_pool *pool, oc_update_source_kind source, const oc_update_url *start,
    unsigned long limit, oc_update_sink sink, void *sink_user, oc_amiga_worker_context *context, int *http_status,
    unsigned int piece_bytes, oc_update_timing *timing)
{
    oc_update_response *response;
    oc_update_url *current;
    oc_update_url *next;
    char *request;
    unsigned char *piece;
    unsigned int hops;
    fetch_result result;
    oc_update_conn scratch;
    int fallback_next;
    timing->piece = piece_bytes;
    response = (oc_update_response *)AllocVec((ULONG)sizeof(*response), MEMF_ANY | MEMF_CLEAR);
    current = (oc_update_url *)AllocVec((ULONG)(2U * sizeof(*current)), MEMF_ANY | MEMF_CLEAR);
    request = (char *)AllocVec((ULONG)OC_UPDATE_REQUEST_MAX, MEMF_ANY);
    piece = (unsigned char *)AllocVec((ULONG)piece_bytes, MEMF_ANY);
    if (response == NULL || current == NULL || request == NULL || piece == NULL) {
        if (response != NULL) FreeVec(response);
        if (current != NULL) FreeVec(current);
        if (request != NULL) FreeVec(request);
        if (piece != NULL) FreeVec(piece);
        return FETCH_MEMORY;
    }
    next = current + 1;
    *current = *start;
    hops = 0U;
    result = FETCH_OK;
    fallback_next = 0;
    for (;;) {
        upd_cancel cancel;
        oc_socket_result socket_result;
        oc_update_http_status status;
        oc_update_conn *c;
        upd_conn *slot;
        unsigned long mark;
        unsigned long first;
        int got_first;
        int was_kept;
        int conn_on_keep;
        oc_update_retry retry;
        cancel.context = context;
        cancel.timed_out = 0;
        cancel.deadline = now_ticks() + OC_UPDATE_CONNECT_TICKS;
        if (!oc_update_request_ex(request, OC_UPDATE_REQUEST_MAX, current, "AmiCrab/" OC_APP_VERSION,
                pool->keep_alive)) {
            result = FETCH_HTTP;
            break;
        }
        c = conn_slot(timing, &scratch);
        c->host = (int)oc_update_host_kind_of(current->host);
        c->secure = current->secure;
        c->fallback = fallback_next;
        fallback_next = 0;
        socket_result = OC_SOCKET_OK;
        slot = pool_find(pool, current);
        if (slot != NULL && !conn_quiet(slot)) {
            /* Gone meanwhile: fresh, nothing was sent on it. */
            conn_close(slot);
            slot = NULL;
            c->fallback = 1;
            timing->fallbacks++;
        }
        was_kept = slot != NULL;
        if (was_kept) {
            c->kept = 1;
            timing->kept++;
            if (slot->held) {
                c->held = 1;
                timing->held++;
            }
        } else {
            report(context, timing, OC_UPDATE_STEP_CONNECT, 0UL);
            slot = pool_fresh(pool);
            oc_amiga_socket_init(&slot->socket);
            (void)oc_amiga_socket_take_break();
            memset(&slot->tls_times, 0, sizeof(slot->tls_times));
            slot->socket.tls_times = &slot->tls_times;
            slot->socket.tls_keep = pool->tls_keep ? &pool->keep : NULL;
            /* On state an earlier connection of this job left open. */
            slot->on_keep = pool->tls_keep && pool->keep.library_open;
            slot->held = 0;
            slot->origin = *current;
            slot->origin.path[0] = '\0';
            slot->open = 1;
            timing->connections++;
            mark = now_ms();
            socket_result = oc_amiga_socket_open(&slot->socket);
            if (socket_result == OC_SOCKET_OK)
                socket_result = oc_amiga_socket_connect_cancellable(&slot->socket, current->host, current->port,
                    upd_cancelled, &cancel);
            oc_update_timing_add(&timing->connect_ms, mark, now_ms());
            oc_update_timing_add(&c->tcp_ms, mark, now_ms());
            if (socket_result == OC_SOCKET_OK && current->secure) {
                /* The handshake's own budget: the CA check alone may take most
                 * of the connect budget on a 68030 (#53). */
                cancel.deadline = now_ticks() + OC_UPDATE_TLS_TICKS;
                mark = now_ms();
                socket_result = oc_amiga_socket_enable_tls_verified(&slot->socket, current->host, upd_cancelled,
                    &cancel);
                oc_update_timing_add(&timing->tls_ms, mark, now_ms());
                conn_tls(c, &slot->tls_times);
                if (slot->tls_times.kept) timing->tls_kept++;
            }
        }
        slot->used = ++pool->clock;
        conn_on_keep = slot->on_keep;
        if (socket_result == OC_SOCKET_OK) {
            cancel.deadline = now_ticks() + OC_UPDATE_SEND_TICKS;
            mark = now_ms();
            socket_result = oc_amiga_socket_send_all_cancellable(&slot->socket, request, strlen(request),
                upd_cancelled, &cancel);
            oc_update_timing_add(&timing->send_ms, mark, now_ms());
        }
        if (socket_result != OC_SOCKET_OK) {
            conn_close(slot);
            /* A kept connection the server closed meanwhile, or kept AmiSSL
             * state that failed: once more, fresh (oc_update_retry_after). */
            retry = oc_update_retry_after(was_kept, conn_on_keep, pool->fallback_used, 0,
                oc_amiga_worker_cancel_requested(context) || cancel.timed_out, (int)socket_result);
            if (retry != OC_UPDATE_RETRY_NONE) {
                if (retry == OC_UPDATE_RETRY_ALL_FRESH) {
                    pool_close(pool);
                    pool->tls_keep = 0;
                    pool->fallback_used = 1;
                }
                timing->fallbacks++;
                fallback_next = 1;
                continue;
            }
            timing->socket_result = (int)socket_result;
            if (oc_amiga_worker_cancel_requested(context)) result = FETCH_CANCELLED;
            else if (cancel.timed_out) result = FETCH_TIMEOUT;
            else if (socket_result >= OC_SOCKET_TLS_UNAVAILABLE) result = FETCH_TLS;
            else result = FETCH_UNREACHABLE;
            break;
        }
        oc_update_response_init(response, limit, sink, sink_user);
        response->drain_redirect = pool->keep_alive;
        status = OC_UPDATE_HTTP_MORE;
        cancel.deadline = now_ticks() + UPD_IDLE_TICKS;
        mark = now_ms();
        first = mark;
        got_first = 0;
        while (status == OC_UPDATE_HTTP_MORE) {
            size_t received;
            received = 0U;
            socket_result = oc_amiga_socket_receive_wait(&slot->socket, piece, piece_bytes, &received, 500U,
                upd_cancelled, &cancel);
            if (!got_first && socket_result == OC_SOCKET_OK && received != 0U) {
                got_first = 1;
                first = now_ms();
                oc_update_timing_add(&timing->first_ms, mark, first);
                oc_update_timing_add(&c->first_ms, mark, first);
            }
            if (socket_result == OC_SOCKET_OK && received != 0U) timing->reads++;
            if (socket_result == OC_SOCKET_TIMEOUT) {
                if (upd_cancelled(&cancel)) break;
                continue;
            }
            if (socket_result == OC_SOCKET_CLOSED || (socket_result == OC_SOCKET_OK && received == 0U)) {
                status = got_first ? oc_update_response_finish(response) : OC_UPDATE_HTTP_MORE;
                if (got_first) socket_result = OC_SOCKET_CLOSED;
                break;
            }
            if (socket_result != OC_SOCKET_OK) break;
            cancel.deadline = now_ticks() + UPD_IDLE_TICKS;
            if (response->received == 0UL && response->head_done == 0)
                report(context, timing, OC_UPDATE_STEP_DOWNLOAD, 0UL);
            status = oc_update_response_feed(response, piece, received);
        }
        if (got_first) {
            oc_update_timing_add(&timing->receive_ms, first, now_ms());
            oc_update_timing_add(&c->recv_ms, first, now_ms());
        } else {
            oc_update_timing_add(&timing->first_ms, mark, now_ms());
            oc_update_timing_add(&c->first_ms, mark, now_ms());
        }
        timing->bytes += response->received;
        c->bytes = response->received;
        c->http = response->status;
        /* A kept connection that ended before any answer byte, or one on kept
         * AmiSSL state: once more, fresh (oc_update_retry_after). No byte
         * reached the sink, so nothing is written twice. */
        retry = oc_update_retry_after(was_kept, conn_on_keep, pool->fallback_used,
            got_first || status != OC_UPDATE_HTTP_MORE,
            oc_amiga_worker_cancel_requested(context) || cancel.timed_out,
            (int)(socket_result == OC_SOCKET_OK ? OC_SOCKET_CLOSED : socket_result));
        if (retry != OC_UPDATE_RETRY_NONE) {
            conn_close(slot);
            if (retry == OC_UPDATE_RETRY_ALL_FRESH) {
                pool_close(pool);
                pool->tls_keep = 0;
                pool->fallback_used = 1;
            }
            timing->fallbacks++;
            fallback_next = 1;
            continue;
        }
        /* Without an answer byte the closed line is no (empty) answer. */
        if (!got_first && status == OC_UPDATE_HTTP_MORE &&
            (socket_result == OC_SOCKET_CLOSED || socket_result == OC_SOCKET_OK))
            status = oc_update_response_finish(response);
        if (socket_result != OC_SOCKET_OK && socket_result != OC_SOCKET_CLOSED &&
            socket_result != OC_SOCKET_TIMEOUT && status == OC_UPDATE_HTTP_MORE)
            timing->socket_result = (int)socket_result;
        if (http_status != NULL) *http_status = response->status;
        if (status == OC_UPDATE_HTTP_REDIRECT) {
            hops++;
            if (!oc_update_redirect(source, current, response->location, hops, next)) {
                conn_close(slot);
                result = FETCH_HTTP;
                break;
            }
            /* The verified peer stays open for a later request to exactly
             * its origin (this redirect's target, or the INSTALL after the
             * hold), the connection at the next answer's start. */
            if (!(pool->keep_alive && socket_result == OC_SOCKET_OK && oc_update_response_reusable(response)))
                conn_close(slot);
            *current = *next;
            continue;
        }
        if (status == OC_UPDATE_HTTP_DONE) {
            /* 1.0.25+4: after a complete, framed 200 the connection may be
             * held for the INSTALL (update_body closes it otherwise). */
            if (!(pool->keep_alive && socket_result == OC_SOCKET_OK && oc_update_response_reusable_done(response)))
                conn_close(slot);
            break;
        }
        conn_close(slot);
        if (oc_amiga_worker_cancel_requested(context)) result = FETCH_CANCELLED;
        else if (status == OC_UPDATE_HTTP_MORE) result = cancel.timed_out ? FETCH_TIMEOUT : FETCH_UNREACHABLE;
        else if (status == OC_UPDATE_HTTP_TOO_LARGE) result = FETCH_TOO_LARGE;
        else if (status == OC_UPDATE_HTTP_SINK_FAILED) result = FETCH_SINK;
        else result = FETCH_HTTP;
        break;
    }
    FreeVec(piece);
    FreeVec(request);
    FreeVec(current);
    FreeVec(response);
    return result;
}

static fetch_result fetch(oc_update_amiga_work *work, upd_pool *pool, const oc_update_location *location,
    unsigned long limit, oc_update_sink sink, void *sink_user, oc_amiga_worker_context *context, int *http_status)
{
    if (location->is_drawer) {
        /* A drawer source never uses a connection; none stays open for it. */
        pool_close(pool);
        return fetch_drawer(location->path, limit, sink, sink_user, context, piece_size(work), &work->timing);
    }
    return fetch_url(pool, work->prefs.source, &location->url, limit, sink, sink_user, context, http_status,
        piece_size(work), &work->timing);
}

static oc_update_amiga_error fetch_error(fetch_result result, oc_update_amiga_error too_large)
{
    switch (result) {
    case FETCH_OK: return OC_UPDATE_AMIGA_OK;
    case FETCH_TIMEOUT: return OC_UPDATE_AMIGA_TIMEOUT;
    case FETCH_HTTP: return OC_UPDATE_AMIGA_HTTP;
    case FETCH_TLS: return OC_UPDATE_AMIGA_TLS;
    case FETCH_TOO_LARGE: return too_large;
    case FETCH_SINK: return OC_UPDATE_AMIGA_FILES;
    case FETCH_CANCELLED: return OC_UPDATE_AMIGA_CANCELLED;
    case FETCH_MEMORY: return OC_UPDATE_AMIGA_MEMORY;
    default: return OC_UPDATE_AMIGA_NETWORK;
    }
}

/* --- CHECK ----------------------------------------------------------------- */

static oc_update_amiga_error locate_error(oc_update_locate_result result)
{
    return result == OC_UPDATE_LOCATE_OK ? OC_UPDATE_AMIGA_OK : OC_UPDATE_AMIGA_SOURCE;
}

static oc_worker_outcome check_body(oc_update_amiga_work *work, oc_amiga_worker_context *context, upd_pool *pool)
{
    oc_update_trust trust;
    oc_update_location location;
    mem_sink sink;
    char *text;
    fetch_result fetched;
    oc_update_manifest_result verified;
    oc_update_trust_get(&trust);
    /* A build without a key never asks anyone (a release without its key). */
    if (!trust.present) {
        work->error = OC_UPDATE_AMIGA_NO_KEY;
        say(work, "this program has no update key", NULL);
        return OC_WORKER_OUTCOME_FAILED;
    }
    work->error = locate_error(oc_update_locate(&work->prefs, NULL, &location));
    if (work->error != OC_UPDATE_AMIGA_OK) {
        say(work, "update source not set or not valid", NULL);
        return OC_WORKER_OUTCOME_FAILED;
    }
    text = (char *)AllocVec((ULONG)OC_UPDATE_MANIFEST_MAX, MEMF_ANY);
    if (text == NULL) {
        work->error = OC_UPDATE_AMIGA_MEMORY;
        return OC_WORKER_OUTCOME_FAILED;
    }
    sink.buffer = text;
    sink.length = 0U;
    sink.capacity = OC_UPDATE_MANIFEST_MAX;
    fetched = fetch(work, pool, &location, OC_UPDATE_MANIFEST_MAX, sink_memory, &sink, context, &work->http_status);
    work->error = fetch_error(fetched, OC_UPDATE_AMIGA_MANIFEST);
    if (work->error == OC_UPDATE_AMIGA_FILES) work->error = OC_UPDATE_AMIGA_MANIFEST;
    if (work->error != OC_UPDATE_AMIGA_OK) {
        FreeVec(text);
        say(work, location.is_drawer ? location.path : location.url.host, NULL);
        return work->error == OC_UPDATE_AMIGA_CANCELLED ? OC_WORKER_OUTCOME_CANCELLED : OC_WORKER_OUTCOME_FAILED;
    }
    {
        unsigned long mark;
        mark = now_ms();
        verified = oc_update_manifest_verify(text, sink.length, &trust, &work->offer, work->detail,
            sizeof(work->detail));
        oc_update_timing_add(&work->timing.verify_ms, mark, now_ms());
    }
    FreeVec(text);
    if (verified != OC_UPDATE_MANIFEST_OK) {
        work->error = verified == OC_UPDATE_MANIFEST_NO_KEY ? OC_UPDATE_AMIGA_NO_KEY : OC_UPDATE_AMIGA_MANIFEST;
        return OC_WORKER_OUTCOME_FAILED;
    }
    work->verdict = oc_update_judge(&work->running, &work->offer.version, &work->prefs, work->manual);
    work->error = OC_UPDATE_AMIGA_OK;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/* --- INSTALL helpers --------------------------------------------------------- */

static unsigned long free_bytes(const char *dir)
{
    struct InfoData *info;
    BPTR lock;
    unsigned long blocks;
    unsigned long result;
    info = (struct InfoData *)AllocVec((ULONG)sizeof(*info), MEMF_ANY | MEMF_CLEAR);
    if (info == NULL) return 0UL;
    result = 0UL;
    lock = Lock((CONST_STRPTR)dir, ACCESS_READ);
    if (lock != 0) {
        if (Info(lock, info) && info->id_NumBlocks >= info->id_NumBlocksUsed) {
            blocks = (unsigned long)(info->id_NumBlocks - info->id_NumBlocksUsed);
            /* Capped instead of overflowing on large volumes. */
            if (info->id_BytesPerBlock > 0 && blocks > 0xffffffffUL / (unsigned long)info->id_BytesPerBlock)
                result = 0xffffffffUL;
            else
                result = blocks * (unsigned long)info->id_BytesPerBlock;
        }
        UnLock(lock);
    }
    FreeVec(info);
    return result;
}

static int find_lha(const oc_update_prefs *prefs, char *out, size_t capacity)
{
    unsigned int i;
    if (prefs->lha[0] != '\0') {
        if (strlen(prefs->lha) >= capacity || !exists(prefs->lha)) return 0;
        strcpy(out, prefs->lha);
        return 1;
    }
    for (i = 0U; i < oc_update_lha_place_count; i++) {
        if (exists(oc_update_lha_places[i]) && strlen(oc_update_lha_places[i]) < capacity) {
            strcpy(out, oc_update_lha_places[i]);
            return 1;
        }
    }
    return 0;
}

static long lha_read(void *user, unsigned long offset, unsigned char *buffer, size_t length)
{
    BPTR file;
    file = (BPTR)user;
    if (Seek(file, (LONG)offset, OFFSET_BEGINNING) < 0L) return -1L;
    return (long)Read(file, buffer, (LONG)length);
}

/* Deletes everything inside path (ours: the private staging drawer). */
static void delete_tree(const char *path, int depth)
{
    struct FileInfoBlock *fib;
    BPTR lock;
    char child[OC_UPDATE_PATH_MAX];
    int again;
    if (depth > UPD_TREE_DEPTH) return;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) return;
    /* Restart the scan after each deletion: ExNext must not continue in a
     * drawer that changed under it. */
    do {
        again = 0;
        lock = Lock((CONST_STRPTR)path, ACCESS_READ);
        if (lock == 0) break;
        if (Examine(lock, fib) && fib->fib_DirEntryType > 0) {
            while (ExNext(lock, fib)) {
                if (!join(child, sizeof(child), path, (const char *)fib->fib_FileName)) continue;
                if (fib->fib_DirEntryType > 0) {
                    UnLock(lock);
                    lock = 0;
                    delete_tree(child, depth + 1);
                } else {
                    UnLock(lock);
                    lock = 0;
                    (void)SetProtection((CONST_STRPTR)child, 0L);
                }
                again = DeleteFile((CONST_STRPTR)child) ? 1 : 0;
                break;
            }
        }
        if (lock != 0) UnLock(lock);
    } while (again);
    FreeDosObject(DOS_FIB, fib);
}

static void remove_stage(const char *stage)
{
    if (stage[0] == '\0') return;
    delete_tree(stage, 0);
    (void)DeleteFile((CONST_STRPTR)stage);
}

/* 1 when every object under root/rel is an entry of the table (a drawer
 * on the way to an entry counts). */
static int scan_tree(const char *root, const char *rel, const oc_lha_table *table, int depth)
{
    struct FileInfoBlock *fib;
    BPTR lock;
    char path[OC_UPDATE_PATH_MAX];
    int ok;
    if (depth > UPD_TREE_DEPTH) return 0;
    if (rel[0] == '\0') {
        if (strlen(root) >= sizeof(path)) return 0;
        strcpy(path, root);
    } else if (!join(path, sizeof(path), root, rel)) {
        return 0;
    }
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) return 0;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    ok = lock != 0 && Examine(lock, fib) && fib->fib_DirEntryType > 0;
    while (ok && ExNext(lock, fib)) {
        char child[OC_LHA_NAME_MAX];
        oc_buffer buffer;
        unsigned int i;
        int known;
        oc_buffer_init(&buffer, child, sizeof(child));
        if (rel[0] != '\0') {
            oc_buffer_append_text(&buffer, rel);
            oc_buffer_append_char(&buffer, '/');
        }
        oc_buffer_append_text(&buffer, (const char *)fib->fib_FileName);
        if (!oc_buffer_finish(&buffer)) { ok = 0; break; }
        known = 0;
        for (i = 0U; i < table->count && !known; i++) {
            const char *entry;
            size_t n;
            entry = table->entries[i].path;
            n = strlen(child);
            if (fib->fib_DirEntryType > 0) {
                known = strcmp(entry, child) == 0 || (strncmp(entry, child, n) == 0 && entry[n] == '/');
            } else {
                known = !table->entries[i].is_drawer && strcmp(entry, child) == 0;
            }
        }
        if (!known) { ok = 0; break; }
        if (fib->fib_DirEntryType > 0 && !scan_tree(root, child, table, depth + 1)) ok = 0;
    }
    if (lock != 0) UnLock(lock);
    FreeDosObject(DOS_FIB, fib);
    return ok;
}

/* Makes every drawer of "a/b/c" (the file's own name excluded) under dir. */
static int make_parents(const char *dir, const char *name)
{
    char part[OC_UPDATE_NAME_MAX];
    char path[OC_UPDATE_PATH_MAX];
    size_t i;
    for (i = 0U; name[i] != '\0' && i < sizeof(part) - 1U; i++) {
        if (name[i] == '/') {
            BPTR lock;
            memcpy(part, name, i);
            part[i] = '\0';
            if (!join(path, sizeof(path), dir, part)) return 0;
            if (!exists(path)) {
                lock = CreateDir((CONST_STRPTR)path);
                if (lock == 0) return 0;
                UnLock(lock);
            }
        }
    }
    return 1;
}

static void remove_uploads(const char *dir, const oc_update_manifest *manifest)
{
    char path[OC_UPDATE_PATH_MAX];
    unsigned int i;
    for (i = 0U; i < manifest->count; i++)
        if (oc_update_join(path, sizeof(path), dir, manifest->files[i].name, ".new")) (void)DeleteFile((CONST_STRPTR)path);
}

/* --- INSTALL ------------------------------------------------------------------ */

static oc_worker_outcome install_failed(oc_update_amiga_work *work, oc_update_amiga_error error, const char *what,
    const char *name)
{
    work->error = error;
    if (what != NULL) say(work, what, name);
    return error == OC_UPDATE_AMIGA_CANCELLED ? OC_WORKER_OUTCOME_CANCELLED : OC_WORKER_OUTCOME_FAILED;
}

/* A fresh private staging drawer in dir (same volume as the install drawer
 * for INSTALL: the files are renamed into place, never copied). */
static oc_worker_outcome make_stage(oc_update_amiga_work *work, const char *dir, char *stage)
{
    char path[OC_UPDATE_PATH_MAX];
    unsigned int i;
    for (i = 0U; i < 8U && stage[0] == '\0'; i++) {
        BPTR lock;
        unsigned long seed;
        seed = (unsigned long)now_ticks() ^ ((unsigned long)FindTask(NULL) << 4) ^ ((unsigned long)i * 0x9e3779b9UL);
        if (!oc_update_stage_name(seed, work->stage_name, sizeof(work->stage_name)) ||
            !join(path, sizeof(path), dir, work->stage_name))
            return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
        if (exists(path)) continue;
        lock = CreateDir((CONST_STRPTR)path);
        if (lock == 0) continue;
        UnLock(lock);
        strcpy(stage, path);
    }
    if (stage[0] == '\0') return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot create a staging drawer", NULL);
    return OC_WORKER_OUTCOME_COMPLETED;
}

/*
 * The download into archive (a path in the private drawer) with its size,
 * SHA-256 and archive table checked against the verified offer: the same
 * code for INSTALL and FETCH. COMPLETED with work->archive_bytes set.
 */
static oc_worker_outcome download_verified(oc_update_amiga_work *work, oc_amiga_worker_context *context,
    upd_pool *pool, const oc_update_location *location, const char *archive, oc_lha_table *table)
{
    file_sink sink;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    char hex[OC_UPDATE_SHA256_HEX];
    fetch_result fetched;
    oc_lha_result listed;
    unsigned long mark;
    unsigned int i;
    BPTR file;
    file = Open((CONST_STRPTR)archive, MODE_NEWFILE);
    if (file == 0) return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot write ", archive);
    memset(&sink, 0, sizeof(sink));
    sink.file = file;
    sink.context = context;
    sink.timing = &work->timing;
    sink.report_ticks = work->legacy_transfer ? 0UL : OC_UPDATE_REPORT_TICKS;
    sink.reported_ticks = (unsigned long)now_ticks();
    oc_sha256_init(&sink.sha);
    /* A drawer source has no connection step. */
    if (location->is_drawer) report(context, &work->timing, OC_UPDATE_STEP_DOWNLOAD, 0UL);
    fetched = fetch(work, pool, location, work->offer.archive_size, sink_file, &sink, context, &work->http_status);
    mark = now_ms();
    if (!Close(file) && fetched == FETCH_OK) fetched = FETCH_SINK;
    oc_update_timing_add(&work->timing.write_ms, mark, now_ms());
    work->archive_bytes = sink.bytes;
    report(context, &work->timing, OC_UPDATE_STEP_DOWNLOAD, sink.bytes);
    if (fetched != FETCH_OK)
        return install_failed(work, fetch_error(fetched, OC_UPDATE_AMIGA_ARCHIVE), "download failed: ",
            location->is_drawer ? location->path : location->url.host);

    /* The archive is the signed one, then its table is harmless. */
    report(context, &work->timing, OC_UPDATE_STEP_VERIFY, sink.bytes);
    mark = now_ms();
    oc_sha256_final(&sink.sha, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        static const char digits[] = "0123456789abcdef";
        hex[i * 2U] = digits[digest[i] >> 4];
        hex[i * 2U + 1U] = digits[digest[i] & 15U];
    }
    hex[64] = '\0';
    if (sink.bytes != work->offer.archive_size || strcmp(hex, work->offer.archive_sha256) != 0) {
        oc_update_timing_add(&work->timing.verify_ms, mark, now_ms());
        return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, "archive size or SHA-256 differs", NULL);
    }
    file = Open((CONST_STRPTR)archive, MODE_OLDFILE);
    if (file == 0) return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot read ", archive);
    listed = oc_lha_list(lha_read, (void *)file, sink.bytes, table);
    Close(file);
    if (listed == OC_LHA_OK) listed = oc_lha_check(table, &work->offer, work->detail, sizeof(work->detail));
    else say(work, oc_lha_result_text(listed), NULL);
    oc_update_timing_add(&work->timing.verify_ms, mark, now_ms());
    if (listed != OC_LHA_OK) return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, NULL, NULL);
    return OC_WORKER_OUTCOME_COMPLETED;
}

static oc_worker_outcome install_body(oc_update_amiga_work *work, oc_amiga_worker_context *context,
    upd_pool *pool, oc_update_manifest *manifest, oc_lha_table *table, char *stage)
{
    char lha[OC_UPDATE_DRAWER_MAX];
    char archive[OC_UPDATE_PATH_MAX];
    char extract[OC_UPDATE_PATH_MAX];
    char path[OC_UPDATE_PATH_MAX];
    char header[OC_UPDATE_HEADER_MAX];
    oc_update_location location;
    oc_update_apply_options options;
    oc_update_ops ops;
    char hex[OC_UPDATE_SHA256_HEX];
    oc_update_result applied;
    oc_worker_outcome step;
    unsigned long size;
    unsigned long archive_bytes;
    unsigned int i;
    int code;
    LONG rc;

    report(context, &work->timing, OC_UPDATE_STEP_PREPARE, 0UL);
    /* Neither update while the other's record exists. */
    if ((join(path, sizeof(path), work->install_dir, OC_UPDATE_ONLINE_PENDING_NAME) && exists(path)) ||
        (join(path, sizeof(path), work->install_dir, OC_UPDATE_PENDING_NAME) && exists(path)))
        return install_failed(work, OC_UPDATE_AMIGA_BUSY, "another update is not finished: ", path);
    if (!oc_update_online_manifest(&work->offer, manifest, work->detail, sizeof(work->detail)))
        return install_failed(work, OC_UPDATE_AMIGA_MANIFEST, NULL, NULL);
    if (oc_update_judge(&work->running, &work->offer.version, NULL, 1) != OC_UPDATE_VERDICT_OFFER)
        return install_failed(work, OC_UPDATE_AMIGA_MANIFEST, "not newer than the running version", NULL);
    if (!find_lha(&work->prefs, lha, sizeof(lha)))
        return install_failed(work, OC_UPDATE_AMIGA_NO_LHA, "LhA not found", NULL);
    if (free_bytes(work->install_dir) < oc_update_space_needed(&work->offer, NULL))
        return install_failed(work, OC_UPDATE_AMIGA_SPACE, "not enough free space in ", work->install_dir);
    if (locate_error(oc_update_locate(&work->prefs, &work->offer, &location)) != OC_UPDATE_AMIGA_OK)
        return install_failed(work, OC_UPDATE_AMIGA_SOURCE, "update source not valid", NULL);

    /* A fresh private staging drawer in the install drawer (same volume:
     * the files are renamed into place, never copied). */
    step = make_stage(work, work->install_dir, stage);
    if (step != OC_WORKER_OUTCOME_COMPLETED) return step;

    /* Download, size, SHA-256 and the archive table. */
    if (!join(archive, sizeof(archive), stage, work->offer.archive) ||
        !join(extract, sizeof(extract), stage, OC_UPDATE_EXTRACT_DIR))
        return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
    step = download_verified(work, context, pool, &location, archive, table);
    if (step != OC_WORKER_OUTCOME_COMPLETED) return step;
    archive_bytes = work->archive_bytes;
    if (free_bytes(work->install_dir) < table->total_original + OC_UPDATE_SPACE_MARGIN)
        return install_failed(work, OC_UPDATE_AMIGA_SPACE, "not enough free space to unpack", NULL);
    if (oc_amiga_worker_cancel_requested(context)) return install_failed(work, OC_UPDATE_AMIGA_CANCELLED, "cancelled", NULL);

    /* Unpack with the user's LhA into the private drawer. */
    report(context, &work->timing, OC_UPDATE_STEP_EXTRACT, archive_bytes);
    {
        BPTR lock;
        char command[3U * OC_UPDATE_PATH_MAX];
        char log[OC_UPDATE_PATH_MAX];
        BPTR input;
        BPTR output;
        unsigned long mark;
        lock = CreateDir((CONST_STRPTR)extract);
        if (lock == 0) return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot create ", extract);
        UnLock(lock);
        if (!oc_update_lha_command(lha, archive, extract, command, sizeof(command)) ||
            !join(log, sizeof(log), stage, "lha.log"))
            return install_failed(work, OC_UPDATE_AMIGA_EXTRACT, "LhA command line", NULL);
        input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
        output = Open((CONST_STRPTR)log, MODE_NEWFILE);
        if (input == 0 || output == 0) {
            if (input != 0) Close(input);
            if (output != 0) Close(output);
            return install_failed(work, OC_UPDATE_AMIGA_EXTRACT, "cannot start LhA", NULL);
        }
        mark = now_ms();
        rc = SystemTags((CONST_STRPTR)command, SYS_Input, input, SYS_Output, output, NP_StackSize, 32768L, TAG_DONE);
        oc_update_timing_add(&work->timing.extract_ms, mark, now_ms());
        Close(input);
        Close(output);
        if (rc != 0L) return install_failed(work, OC_UPDATE_AMIGA_EXTRACT, "LhA failed; see the log", NULL);
    }
    /* Nothing but the listed entries, and every file the signed one. */
    if (!scan_tree(extract, "", table, 0))
        return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, "unpacked files differ from the archive table", NULL);
    for (i = 0U; i < manifest->count; i++) {
        char staged[OC_UPDATE_PATH_MAX];
        oc_buffer buffer;
        oc_buffer_init(&buffer, staged, sizeof(staged));
        oc_buffer_append_text(&buffer, extract);
        oc_buffer_append_char(&buffer, '/');
        oc_buffer_append_text(&buffer, work->offer.drawer);
        oc_buffer_append_char(&buffer, '/');
        oc_buffer_append_text(&buffer, manifest->files[i].name);
        if (!oc_buffer_finish(&buffer)) return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
        size = 0UL;
        code = oc_update_amiga_hash(staged, hex, &size);
        if (code != 0 || size != manifest->files[i].size || strcmp(hex, manifest->files[i].sha256) != 0)
            return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, "unpacked file differs: ", manifest->files[i].name);
    }
    if (oc_amiga_worker_cancel_requested(context)) return install_failed(work, OC_UPDATE_AMIGA_CANCELLED, "cancelled", NULL);

    /* Into place: <name>.new beside every file, then the swap. */
    report(context, &work->timing, OC_UPDATE_STEP_INSTALL, archive_bytes);
    for (i = 0U; i < manifest->count; i++) {
        char staged[OC_UPDATE_PATH_MAX];
        oc_buffer buffer;
        oc_buffer_init(&buffer, staged, sizeof(staged));
        oc_buffer_append_text(&buffer, extract);
        oc_buffer_append_char(&buffer, '/');
        oc_buffer_append_text(&buffer, work->offer.drawer);
        oc_buffer_append_char(&buffer, '/');
        oc_buffer_append_text(&buffer, manifest->files[i].name);
        if (!oc_buffer_finish(&buffer) ||
            !oc_update_join(path, sizeof(path), work->install_dir, manifest->files[i].name, ".new") ||
            !make_parents(work->install_dir, manifest->files[i].name)) {
            remove_uploads(work->install_dir, manifest);
            return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot prepare ", manifest->files[i].name);
        }
        if (exists(path)) {
            (void)SetProtection((CONST_STRPTR)path, 0L);
            (void)DeleteFile((CONST_STRPTR)path);
        }
        if (!Rename((CONST_STRPTR)staged, (CONST_STRPTR)path)) {
            remove_uploads(work->install_dir, manifest);
            return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot move ", manifest->files[i].name);
        }
    }
    if (!oc_update_online_header(&work->offer.version, &work->running, header, sizeof(header))) {
        remove_uploads(work->install_dir, manifest);
        return install_failed(work, OC_UPDATE_AMIGA_FILES, "record header", NULL);
    }
    options.pending_name = OC_UPDATE_ONLINE_PENDING_NAME;
    options.blocking_name = OC_UPDATE_PENDING_NAME;
    options.header = header;
    options.mark_complete = 1;
    oc_update_amiga_ops(&ops);
    applied = oc_update_apply_ex(&ops, work->install_dir, manifest, &options, work->detail, sizeof(work->detail), &code);
    if (applied == OC_UPDATE_OK) {
        work->error = OC_UPDATE_AMIGA_OK;
        return OC_WORKER_OUTCOME_COMPLETED;
    }
    if (applied == OC_UPDATE_ROLLBACK_FAILED) {
        work->error = OC_UPDATE_AMIGA_ROLLBACK;
        return OC_WORKER_OUTCOME_FAILED;
    }
    remove_uploads(work->install_dir, manifest);
    work->error = applied == OC_UPDATE_ROLLED_BACK ? OC_UPDATE_AMIGA_SWAP :
        applied == OC_UPDATE_PREPARE_FAILED && strstr(work->detail, "another update") != NULL ? OC_UPDATE_AMIGA_BUSY :
        OC_UPDATE_AMIGA_FILES;
    return OC_WORKER_OUTCOME_FAILED;
}

/* --- FETCH (internal QA, #128) ------------------------------------------------ */

/* INSTALL's download and checks, nothing else: no LhA, no version
 * judgement, nothing in an installation; the private drawer goes again. */
static oc_worker_outcome fetch_body(oc_update_amiga_work *work, oc_amiga_worker_context *context,
    upd_pool *pool, oc_lha_table *table, char *stage)
{
    char archive[OC_UPDATE_PATH_MAX];
    oc_update_location location;
    oc_worker_outcome step;
    report(context, &work->timing, OC_UPDATE_STEP_PREPARE, 0UL);
    if (work->offer.archive[0] == '\0' || work->offer.archive_size == 0UL)
        return install_failed(work, OC_UPDATE_AMIGA_MANIFEST, "no verified offer", NULL);
    /* No free-space precheck: RAM: (T:) always reports itself full; a full
     * volume ends the download as FILES at Write(). */
    if (locate_error(oc_update_locate(&work->prefs, &work->offer, &location)) != OC_UPDATE_AMIGA_OK)
        return install_failed(work, OC_UPDATE_AMIGA_SOURCE, "update source not valid", NULL);
    step = make_stage(work, work->install_dir, stage);
    if (step != OC_WORKER_OUTCOME_COMPLETED) return step;
    if (!join(archive, sizeof(archive), stage, work->offer.archive))
        return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
    step = download_verified(work, context, pool, &location, archive, table);
    if (step != OC_WORKER_OUTCOME_COMPLETED) return step;
    work->error = OC_UPDATE_AMIGA_OK;
    return OC_WORKER_OUTCOME_COMPLETED;
}

/* The timing line in RAM (ENV:), numbers only (#128). */
static void note_times(const oc_update_amiga_work *work)
{
    char line[320];
    oc_buffer buffer;
    BPTR file;
    BPTR lock;
    const char *path;
    if (!work->note_times) return;
    path = work->job == OC_UPDATE_AMIGA_CHECK ? OC_UPDATE_TIMES_CHECK : OC_UPDATE_TIMES_INSTALL;
    oc_buffer_init(&buffer, line, sizeof(line));
    oc_buffer_append_text(&buffer, "AmiCrab " OC_APP_VERSION " error=");
    oc_buffer_append_ulong(&buffer, (unsigned long)work->error);
    oc_buffer_append_text(&buffer, " http=");
    oc_buffer_append_ulong(&buffer, work->http_status < 0 ? 0UL : (unsigned long)work->http_status);
    oc_buffer_append_char(&buffer, ' ');
    if (!oc_buffer_finish(&buffer)) return;
    (void)oc_update_timing_format(&work->timing, line + strlen(line), sizeof(line) - strlen(line) - 1U);
    strcat(line, "\n");
    if (!exists("ENV:OpenClaw")) {
        lock = CreateDir((CONST_STRPTR)"ENV:OpenClaw");
        if (lock == 0) return;
        UnLock(lock);
    }
    file = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (file == 0) return;
    (void)Write(file, line, (LONG)strlen(line));
    (void)Close(file);
}

/* One job's work on the pool: CHECK, FETCH or INSTALL. */
static oc_worker_outcome job_body(oc_update_amiga_work *work, oc_amiga_worker_context *context, upd_pool *pool)
{
    oc_worker_outcome outcome;
    if (work->job == OC_UPDATE_AMIGA_CHECK) {
        outcome = check_body(work, context, pool);
    } else if (work->job == OC_UPDATE_AMIGA_FETCH) {
        oc_lha_table *table;
        char *stage;
        table = (oc_lha_table *)AllocVec((ULONG)sizeof(*table), MEMF_ANY | MEMF_CLEAR);
        stage = (char *)AllocVec((ULONG)OC_UPDATE_PATH_MAX, MEMF_ANY | MEMF_CLEAR);
        if (table == NULL || stage == NULL) {
            work->error = OC_UPDATE_AMIGA_MEMORY;
            outcome = OC_WORKER_OUTCOME_FAILED;
        } else {
            outcome = fetch_body(work, context, pool, table, stage);
            remove_stage(stage);
        }
        if (stage != NULL) FreeVec(stage);
        if (table != NULL) FreeVec(table);
    } else {
        oc_update_manifest *manifest;
        oc_lha_table *table;
        char *stage;
        manifest = (oc_update_manifest *)AllocVec((ULONG)sizeof(*manifest), MEMF_ANY | MEMF_CLEAR);
        table = (oc_lha_table *)AllocVec((ULONG)sizeof(*table), MEMF_ANY | MEMF_CLEAR);
        stage = (char *)AllocVec((ULONG)OC_UPDATE_PATH_MAX, MEMF_ANY | MEMF_CLEAR);
        if (manifest == NULL || table == NULL || stage == NULL) {
            work->error = OC_UPDATE_AMIGA_MEMORY;
            outcome = OC_WORKER_OUTCOME_FAILED;
        } else {
            outcome = install_body(work, context, pool, manifest, table, stage);
            /* Only what this update created: its private staging drawer. */
            remove_stage(stage);
        }
        if (stage != NULL) FreeVec(stage);
        if (table != NULL) FreeVec(table);
        if (manifest != NULL) FreeVec(manifest);
    }
    return outcome;
}

/*
 * The hold (#128 1.0.25+4), worker side. The CHECK's result is complete
 * in work (the window reads it once the HELD report is acknowledged);
 * from here on this task touches work only under Forbid and only its two
 * hold fields, until the window gives a command
 * (oc_update_amiga_continue_*, which fills work for that job first).
 * Waits with Wait() alone: no CPU, no network call, the connections and
 * the kept AmiSSL state untouched in this task. Returns the job to run on
 * them (INSTALL or FETCH), or 0 to let everything go: the window's
 * release (Later, Ignore, its window closed, another check), AmiCrab's
 * end (cancel) or any break signal (bsdsocket's, e.g. the stack going
 * down).
 */
static int hold_wait(oc_update_amiga_work *work, oc_amiga_worker_context *context)
{
    int command;
    int leaving;
    int broke;
    broke = 0;
    for (;;) {
        Forbid();
        command = work->hold_command;
        if (command == 0 && (broke || oc_amiga_worker_cancel_requested(context))) work->hold_leaving = 1;
        leaving = work->hold_leaving;
        Permit();
        if (command != 0) return command;
        if (leaving) return 0;
        if (Wait(SIGBREAKF_CTRL_C | UPD_HOLD_SIGNAL) & SIGBREAKF_CTRL_C) broke = 1;
    }
}

static oc_worker_outcome update_body(oc_amiga_worker_context *context, void *user, long *code)
{
    oc_update_amiga_work *work;
    oc_worker_outcome outcome;
    unsigned long started;
    upd_pool *pool;
    long result;
    int held;
    work = (oc_update_amiga_work *)user;
    *code = 0L;
    started = now_ms();
    pool = (upd_pool *)AllocVec((ULONG)sizeof(*pool), MEMF_ANY | MEMF_CLEAR);
    if (pool == NULL) {
        work->error = OC_UPDATE_AMIGA_MEMORY;
        oc_update_timing_add(&work->timing.total_ms, started, now_ms());
        note_times(work);
        *code = (long)work->error;
        return OC_WORKER_OUTCOME_FAILED;
    }
    /* Keep-alive and the kept TLS state for the GitHub source (+3); the
     * URL source only for internal QA (hold_any_source), never TLS kept. */
    pool_init(pool, work->keep_alive && (work->prefs.source == OC_UPDATE_SOURCE_GITHUB ||
            (work->hold_any_source && work->prefs.source == OC_UPDATE_SOURCE_HTTP)),
        work->tls_keep && work->prefs.source == OC_UPDATE_SOURCE_GITHUB);
    outcome = job_body(work, context, pool);
    held = work->job == OC_UPDATE_AMIGA_CHECK && outcome == OC_WORKER_OUTCOME_COMPLETED &&
        work->error == OC_UPDATE_AMIGA_OK && work->hold_allowed &&
        oc_update_hold_wanted((int)work->prefs.source, work->hold_any_source, pool->keep_alive,
            work->verdict == OC_UPDATE_VERDICT_OFFER || work->hold_any_verdict,
            pool_open_count(pool) != 0U || pool->keep.library_open);
    if (held) work->timing.hold = pool_open_count(pool);
    oc_update_timing_add(&work->timing.total_ms, started, now_ms());
    note_times(work);
    result = (long)work->error;
    if (held) {
        unsigned int i;
        int command;
        for (i = 0U; i < UPD_POOL_MAX; i++) if (pool->conn[i].open) pool->conn[i].held = 1;
        /* A stale wake-up must not count; the command field decides anyway. */
        (void)SetSignal(0UL, UPD_HOLD_SIGNAL);
        /* Synchronous: once it returns 1 the window knows the result and
         * that this task holds. A dropped report: no hold, as before. */
        command = oc_amiga_worker_progress(context, OC_UPDATE_STEP_HELD, (unsigned long)work->timing.hold) ?
            hold_wait(work, context) : 0;
        if (command == OC_UPDATE_AMIGA_INSTALL || command == OC_UPDATE_AMIGA_FETCH) {
            started = now_ms();
            outcome = job_body(work, context, pool);
            oc_update_timing_add(&work->timing.total_ms, started, now_ms());
            note_times(work);
            result = (long)work->error;
        }
    }
    /* Every connection and the kept state of this job: in this task, here. */
    pool_close(pool);
    FreeVec(pool);
    *code = result;
    return outcome;
}

static void update_observer(void *user, const oc_worker_event *event, oc_worker_result result)
{
    (void)user;
    (void)event;
    (void)result;
}

/* --- the window's side ---------------------------------------------------------- */

int oc_update_amiga_open(oc_update_amiga *update)
{
    memset(update, 0, sizeof(*update));
    update->port = CreateMsgPort();
    if (update->port == NULL) return 0;
    oc_amiga_worker_init(&update->worker, update->port, update_observer, update);
    oc_amiga_worker_set_priority_policy(&update->worker, OC_WORKER_PRIORITY_BELOW_CALLER);
    update->open = 1;
    return 1;
}

void oc_update_amiga_close(oc_update_amiga *update)
{
    if (!update->open) return;
    if (!oc_amiga_worker_finished(&update->worker)) {
        (void)oc_amiga_worker_cancel(&update->worker);
        while (!oc_amiga_worker_finished(&update->worker)) {
            (void)oc_amiga_worker_dispatch(update->port);
            if (!oc_amiga_worker_finished(&update->worker)) Delay(2L);
        }
    }
    (void)oc_amiga_worker_dispatch(update->port);
    DeleteMsgPort(update->port);
    update->port = NULL;
    update->open = 0;
    update->running = 0;
    update->holding = 0;
    update->releasing = 0;
    update->continued = 0;
}

ULONG oc_update_amiga_sigmask(const oc_update_amiga *update)
{
    return update->open ? 1UL << update->port->mp_SigBit : 0UL;
}

int oc_update_amiga_idle(const oc_update_amiga *update)
{
    /* A holding worker is not idle until it has ended. */
    return update->open && !update->running && oc_amiga_worker_finished(&update->worker);
}

int oc_update_amiga_holding(const oc_update_amiga *update)
{
    return update->open && update->holding && !update->releasing && !oc_amiga_worker_finished(&update->worker);
}

static int start_job_ex(oc_update_amiga *update, oc_update_amiga_job job, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual, int legacy, int note);

static int start_job(oc_update_amiga *update, oc_update_amiga_job job, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual)
{
    return start_job_ex(update, job, prefs, running, install_dir, manual, 0, !update->qa);
}

static int start_job_ex(oc_update_amiga *update, oc_update_amiga_job job, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual, int legacy, int note)
{
    oc_worker_request request;
    oc_update_offer offer;
    if (!oc_update_amiga_idle(update) || prefs == NULL || running == NULL || install_dir == NULL ||
        strlen(install_dir) >= sizeof(update->work.install_dir))
        return 0;
    offer = update->work.offer;
    memset(&update->work, 0, sizeof(update->work));
    update->work.offer = offer;
    update->work.job = job;
    update->work.manual = manual;
    update->work.prefs = *prefs;
    update->work.running = *running;
    strcpy(update->work.install_dir, install_dir);
    update->work.legacy_transfer = legacy ? 1 : 0;
    update->work.note_times = note ? 1 : 0;
    /* #128 1.0.25+3: AmiCrab reuses a verified connection for a same-host
     * redirect and keeps AmiSSL for one fetch; QA chooses for comparisons. */
    update->work.keep_alive = update->qa ? update->qa_keep_alive : 1;
    update->work.tls_keep = update->qa ? update->qa_tls_keep : 1;
    /* 1.0.25+4: AmiCrab's CHECK holds its connections for the answer to a
     * verified offer; QA only when asked (and then for any verdict). */
    update->work.hold_allowed = update->qa ? update->qa_hold : 1;
    update->work.hold_any_verdict = update->qa ? update->qa_hold : 0;
    update->work.hold_any_source = update->qa ? update->qa_any_source : 0;
    update->holding = 0;
    update->releasing = 0;
    update->continued = 0;
    if (oc_worker_request_init(&request, (unsigned int)job, "", 0UL) != OC_WORKER_OK) return 0;
    update->running = oc_amiga_worker_start(&update->worker, &request, update_body, &update->work) == OC_WORKER_OK;
    return update->running;
}

int oc_update_amiga_start_check(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual)
{
    if (!oc_update_amiga_idle(update)) return 0;
    memset(&update->work.offer, 0, sizeof(update->work.offer));
    return start_job(update, OC_UPDATE_AMIGA_CHECK, prefs, running, install_dir, manual);
}

int oc_update_amiga_start_install(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, const oc_update_offer *offer)
{
    if (!oc_update_amiga_idle(update) || offer == NULL) return 0;
    update->work.offer = *offer;
    return start_job(update, OC_UPDATE_AMIGA_INSTALL, prefs, running, install_dir, 1);
}

int oc_update_amiga_start_fetch(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *dest, const oc_update_offer *offer, int legacy)
{
    if (!oc_update_amiga_idle(update) || offer == NULL) return 0;
    update->work.offer = *offer;
    return start_job_ex(update, OC_UPDATE_AMIGA_FETCH, prefs, running, dest, 1, legacy, 0);
}

void oc_update_amiga_qa(oc_update_amiga *update, int same)
{
    if (update == NULL || !update->open || !oc_update_amiga_idle(update)) return;
    update->qa = 1;
    oc_amiga_worker_set_priority_policy(&update->worker,
        same ? OC_WORKER_PRIORITY_SAME_AS_CALLER : OC_WORKER_PRIORITY_BELOW_CALLER);
}

void oc_update_amiga_qa_keep_alive(oc_update_amiga *update, int keep)
{
    if (update == NULL || !update->open || !update->qa || !oc_update_amiga_idle(update)) return;
    update->qa_keep_alive = keep ? 1 : 0;
}

void oc_update_amiga_qa_tls_keep(oc_update_amiga *update, int keep)
{
    if (update == NULL || !update->open || !update->qa || !oc_update_amiga_idle(update)) return;
    update->qa_tls_keep = keep ? 1 : 0;
}

void oc_update_amiga_qa_hold(oc_update_amiga *update, int hold, int any_source)
{
    if (update == NULL || !update->open || !update->qa || !oc_update_amiga_idle(update)) return;
    update->qa_hold = hold ? 1 : 0;
    update->qa_any_source = any_source ? 1 : 0;
}

void oc_update_amiga_cancel(oc_update_amiga *update)
{
    if (update->open && update->running) (void)oc_amiga_worker_cancel(&update->worker);
    else oc_update_amiga_release(update);
}

void oc_update_amiga_release(oc_update_amiga *update)
{
    if (update == NULL || !update->open || !update->holding || update->releasing) return;
    if (oc_amiga_worker_finished(&update->worker)) return;
    update->releasing = 1;
    /* The flag and CTRL-C: the worker closes everything in its task. */
    (void)oc_amiga_worker_cancel(&update->worker);
}

/* The CHECK's result is ready while its worker holds (it said HELD). */
static int held_result(const oc_update_amiga *update)
{
    return update->running && !update->continued && update->work.job == OC_UPDATE_AMIGA_CHECK &&
        update->worker.job.last_stage == OC_UPDATE_STEP_HELD;
}

static int continue_job(oc_update_amiga *update, oc_update_amiga_job job, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, const oc_update_offer *offer, int legacy, int note)
{
    oc_update_amiga_work *work;
    int ok;
    if (!oc_update_amiga_holding(update) || prefs == NULL || running == NULL || install_dir == NULL ||
        offer == NULL || strlen(install_dir) >= sizeof(update->work.install_dir))
        return 0;
    work = &update->work;
    /* Only for the source whose connections are held. */
    if (prefs->source != work->prefs.source ||
        (prefs->source == OC_UPDATE_SOURCE_HTTP && strcmp(prefs->url, work->prefs.url) != 0))
        return 0;
    ok = 0;
    /* The worker reads work again only after it saw the command, and
     * decides to let go only under Forbid: the job is either taken
     * whole or not at all. */
    Forbid();
    if (!update->worker.job.exited && update->worker.process != NULL && !update->worker.job.cancel_requested &&
        !work->hold_leaving && work->hold_command == 0) {
        work->job = job;
        work->manual = 1;
        work->prefs = *prefs;
        work->running = *running;
        strcpy(work->install_dir, install_dir);
        work->offer = *offer;
        work->error = OC_UPDATE_AMIGA_OK;
        work->http_status = 0;
        work->detail[0] = '\0';
        work->stage_name[0] = '\0';
        work->archive_bytes = 0UL;
        work->legacy_transfer = legacy ? 1 : 0;
        work->note_times = note ? 1 : 0;
        memset(&work->timing, 0, sizeof(work->timing));
        work->hold_command = (int)job;
        Signal(&update->worker.process->pr_Task, UPD_HOLD_SIGNAL);
        ok = 1;
    }
    Permit();
    if (!ok) return 0;
    update->holding = 0;
    update->continued = 1;
    update->running = 1;
    return 1;
}

int oc_update_amiga_continue_install(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, const oc_update_offer *offer)
{
    return continue_job(update, OC_UPDATE_AMIGA_INSTALL, prefs, running, install_dir, offer, 0, !update->qa);
}

int oc_update_amiga_continue_fetch(oc_update_amiga *update, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *dest, const oc_update_offer *offer, int legacy)
{
    return continue_job(update, OC_UPDATE_AMIGA_FETCH, prefs, running, dest, offer, legacy, 0);
}

int oc_update_amiga_handle(oc_update_amiga *update)
{
    if (!update->open) return 0;
    (void)oc_amiga_worker_dispatch(update->port);
    if (update->holding && oc_amiga_worker_finished(&update->worker)) {
        /* A released (or self-ended) hold: no new result. */
        update->holding = 0;
        update->releasing = 0;
    }
    return update->running && (oc_amiga_worker_finished(&update->worker) || held_result(update));
}

oc_update_amiga_work *oc_update_amiga_take(oc_update_amiga *update)
{
    if (!update->running) return NULL;
    if (oc_amiga_worker_finished(&update->worker)) {
        update->running = 0;
        update->continued = 0;
        if (update->worker.job.code == OC_WORKER_CODE_SPAWN_FAILED ||
            update->worker.job.code == OC_WORKER_CODE_WORKER_LOST)
            update->work.error = OC_UPDATE_AMIGA_MEMORY;
        return &update->work;
    }
    if (!held_result(update)) return NULL;
    update->running = 0;
    update->holding = 1;
    update->releasing = 0;
    return &update->work;
}

void oc_update_amiga_progress(const oc_update_amiga *update, unsigned int *step, unsigned long *bytes)
{
    int shown;
    /* HELD is no step of a running job (a continued one starts there). */
    shown = update->running && update->worker.job.last_stage != OC_UPDATE_STEP_HELD;
    if (step != NULL) *step = shown ? update->worker.job.last_stage : 0U;
    if (bytes != NULL) *bytes = shown ? update->worker.job.last_detail : 0UL;
}

/* --- settings, record, restart ------------------------------------------------- */

static int read_small(const char *path, char *out, size_t capacity, size_t *length)
{
    BPTR file;
    LONG got;
    *length = 0U;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (file == 0) return 0;
    got = Read(file, out, (LONG)capacity);
    Close(file);
    if (got < 0L) return 0;
    *length = (size_t)got;
    return 1;
}

static int write_small(const char *path, const char *text, size_t length)
{
    BPTR file;
    LONG written;
    file = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (file == 0) return 0;
    written = Write(file, (APTR)text, (LONG)length);
    if (!Close(file)) return 0;
    return written == (LONG)length;
}

void oc_update_amiga_load_prefs(oc_update_prefs *prefs)
{
    char text[OC_UPDATE_PREFS_MAX];
    size_t length;
    if (read_small(OC_UPDATE_PREFS_ENV, text, sizeof(text), &length) ||
        read_small(OC_UPDATE_PREFS_ENVARC, text, sizeof(text), &length))
        oc_update_prefs_parse(text, length, prefs);
    else
        oc_update_prefs_defaults(prefs);
}

static void make_drawer(const char *path)
{
    BPTR lock;
    if (exists(path)) return;
    lock = CreateDir((CONST_STRPTR)path);
    if (lock != 0) UnLock(lock);
}

int oc_update_amiga_save_prefs(const oc_update_prefs *prefs)
{
    char text[OC_UPDATE_PREFS_MAX];
    int env;
    int envarc;
    if (!oc_update_prefs_write(prefs, text, sizeof(text))) return 0;
    make_drawer("ENV:OpenClaw");
    make_drawer("ENVARC:OpenClaw");
    env = write_small(OC_UPDATE_PREFS_ENV, text, strlen(text));
    envarc = write_small(OC_UPDATE_PREFS_ENVARC, text, strlen(text));
    return env && envarc;
}

unsigned long oc_update_amiga_today(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days;
}

void oc_update_amiga_startup_run(const char *install_dir, const oc_update_version *running,
    oc_update_amiga_startup *startup)
{
    char path[OC_UPDATE_PATH_MAX];
    char text[OC_UPDATE_PENDING_MAX];
    size_t length;
    int record;
    memset(startup, 0, sizeof(*startup));
    if (install_dir == NULL || running == NULL) return;
    record = 0;
    if (join(path, sizeof(path), install_dir, OC_UPDATE_ONLINE_PENDING_NAME) && exists(path)) {
        record = 1;
        if (!read_small(path, text, sizeof(text), &length)) length = 0U;
        oc_update_pending_parse(text, length, &startup->info);
    }
    startup->action = oc_update_startup_action(record, &startup->info, running);
    if (startup->action == OC_UPDATE_STARTUP_CONFIRM) {
        /* The backups stay until the next update (manual way back). */
        (void)DeleteFile((CONST_STRPTR)path);
    } else if (startup->action == OC_UPDATE_STARTUP_ROLLBACK) {
        oc_update_ops ops;
        unsigned int restored;
        oc_update_amiga_ops(&ops);
        startup->rollback_ok = oc_update_rollback_named(&ops, install_dir, OC_UPDATE_ONLINE_PENDING_NAME,
            OC_UPDATE_SCOPE_ONLINE, &restored, startup->result, sizeof(startup->result)) == OC_UPDATE_OK;
    }
    if (join(path, sizeof(path), install_dir, OC_UPDATE_RESULT_NAME) && exists(path)) {
        if (read_small(path, startup->result, sizeof(startup->result) - 1U, &length)) {
            startup->result[length] = '\0';
            while (length > 0U && (startup->result[length - 1U] == '\n' || startup->result[length - 1U] == '\r'))
                startup->result[--length] = '\0';
            startup->result_found = 1;
        }
        (void)DeleteFile((CONST_STRPTR)path);
    }
}

int oc_update_amiga_start_watchdog(const char *install_dir, const char *arguments)
{
    char program[OC_UPDATE_PATH_MAX];
    char record[OC_UPDATE_PATH_MAX];
    char text[OC_UPDATE_PENDING_MAX + 1U];
    char *line;
    char args[OC_LAUNCH_ARGUMENTS_MAX];
    oc_launch_spec spec;
    oc_buffer buffer;
    size_t length;
    int old_start;
    /* The watchdog is the OpenClawStart of the running (old) version: its
     * backup when the update replaced it. */
    old_start = 0;
    if (join(record, sizeof(record), install_dir, OC_UPDATE_ONLINE_PENDING_NAME) &&
        read_small(record, text, sizeof(text) - 1U, &length)) {
        text[length] = '\0';
        for (line = text; line != NULL && *line != '\0'; line = strchr(line, '\n') != NULL ? strchr(line, '\n') + 1 : NULL)
            if (strncmp(line, "R OpenClawStart\n", 16U) == 0) old_start = 1;
    }
    if (!oc_update_join(program, sizeof(program), install_dir, "OpenClawStart", old_start ? ".bak" : NULL)) return 0;
    oc_buffer_init(&buffer, args, sizeof(args));
    oc_buffer_append_text(&buffer, "UPDATEWATCH CONFIRM=");
    oc_buffer_append_ulong(&buffer, OC_UPDATE_CONFIRM_SECONDS);
    oc_buffer_append_text(&buffer, " UPDATEDIR=\"");
    oc_buffer_append_text(&buffer, install_dir);
    oc_buffer_append_text(&buffer, "\" \"");
    oc_buffer_append_text(&buffer, install_dir);
    oc_buffer_append_text(&buffer, install_dir[strlen(install_dir) - 1U] == ':' ? "AmiCrab\"" : "/AmiCrab\"");
    if (arguments != NULL && arguments[0] != '\0') {
        oc_buffer_append_char(&buffer, ' ');
        oc_buffer_append_text(&buffer, arguments);
    }
    if (!oc_buffer_finish(&buffer)) return 0;
    spec.program = program;
    spec.arguments = args;
    spec.process_name = "AmiCrab update watchdog";
    spec.stack_size = 16384UL;
    return oc_launch_detached(&spec) == OC_LAUNCH_OK;
}
