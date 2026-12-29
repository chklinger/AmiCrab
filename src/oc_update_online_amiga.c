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
#define UPD_PIECE 4096U
#define UPD_REPORT_BYTES 8192UL
#define UPD_TREE_DEPTH 6

static ULONG now_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (ULONG)stamp.ds_Days * 4320000UL + (ULONG)stamp.ds_Minute * 3000UL + (ULONG)stamp.ds_Tick;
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
    oc_amiga_worker_context *context;
} file_sink;

static int sink_file(void *user, const unsigned char *data, size_t length)
{
    file_sink *sink;
    sink = (file_sink *)user;
    if (oc_amiga_worker_cancel_requested(sink->context)) return 1;
    if (Write(sink->file, (APTR)data, (LONG)length) != (LONG)length) return 1;
    oc_sha256_update(&sink->sha, data, length);
    sink->bytes += (unsigned long)length;
    if (sink->bytes - sink->reported >= UPD_REPORT_BYTES) {
        sink->reported = sink->bytes;
        (void)oc_amiga_worker_progress(sink->context, OC_UPDATE_STEP_DOWNLOAD, sink->bytes);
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
    oc_amiga_worker_context *context)
{
    unsigned char *piece;
    unsigned long total;
    BPTR file;
    fetch_result result;
    piece = (unsigned char *)AllocVec((ULONG)UPD_PIECE, MEMF_ANY);
    if (piece == NULL) return FETCH_MEMORY;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (file == 0) {
        FreeVec(piece);
        return FETCH_UNREACHABLE;
    }
    total = 0UL;
    result = FETCH_OK;
    for (;;) {
        LONG got;
        if (oc_amiga_worker_cancel_requested(context)) { result = FETCH_CANCELLED; break; }
        got = Read(file, piece, (LONG)UPD_PIECE);
        if (got < 0L) { result = FETCH_UNREACHABLE; break; }
        if (got == 0L) break;
        if ((unsigned long)got > limit - total) { result = FETCH_TOO_LARGE; break; }
        if (sink(sink_user, piece, (size_t)got) != 0) {
            result = oc_amiga_worker_cancel_requested(context) ? FETCH_CANCELLED : FETCH_SINK;
            break;
        }
        total += (unsigned long)got;
    }
    Close(file);
    FreeVec(piece);
    return result;
}

static fetch_result fetch_url(oc_update_source_kind source, const oc_update_url *start, unsigned long limit,
    oc_update_sink sink, void *sink_user, oc_amiga_worker_context *context, int *http_status)
{
    oc_update_response *response;
    oc_update_url *current;
    oc_update_url *next;
    char *request;
    unsigned char *piece;
    unsigned int hops;
    fetch_result result;
    response = (oc_update_response *)AllocVec((ULONG)sizeof(*response), MEMF_ANY | MEMF_CLEAR);
    current = (oc_update_url *)AllocVec((ULONG)(2U * sizeof(*current)), MEMF_ANY | MEMF_CLEAR);
    request = (char *)AllocVec((ULONG)OC_UPDATE_REQUEST_MAX, MEMF_ANY);
    piece = (unsigned char *)AllocVec((ULONG)UPD_PIECE, MEMF_ANY);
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
    for (;;) {
        oc_amiga_socket socket_state;
        upd_cancel cancel;
        oc_socket_result socket_result;
        oc_update_http_status status;
        cancel.context = context;
        cancel.timed_out = 0;
        cancel.deadline = now_ticks() + OC_UPDATE_CONNECT_TICKS;
        (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_CONNECT, 0UL);
        oc_amiga_socket_init(&socket_state);
        (void)oc_amiga_socket_take_break();
        if (!oc_update_request(request, OC_UPDATE_REQUEST_MAX, current, "AmiCrab/" OC_APP_VERSION)) {
            result = FETCH_HTTP;
            break;
        }
        socket_result = oc_amiga_socket_open(&socket_state);
        if (socket_result == OC_SOCKET_OK)
            socket_result = oc_amiga_socket_connect_cancellable(&socket_state, current->host, current->port,
                upd_cancelled, &cancel);
        if (socket_result == OC_SOCKET_OK && current->secure) {
            /* The handshake's own budget: the CA check alone may take most
             * of the connect budget on a 68030 (#53). */
            cancel.deadline = now_ticks() + OC_UPDATE_TLS_TICKS;
            socket_result = oc_amiga_socket_enable_tls_verified(&socket_state, current->host, upd_cancelled, &cancel);
        }
        if (socket_result == OC_SOCKET_OK) {
            cancel.deadline = now_ticks() + OC_UPDATE_SEND_TICKS;
            socket_result = oc_amiga_socket_send_all_cancellable(&socket_state, request, strlen(request),
                upd_cancelled, &cancel);
        }
        if (socket_result != OC_SOCKET_OK) {
            oc_amiga_socket_close(&socket_state);
            if (oc_amiga_worker_cancel_requested(context)) result = FETCH_CANCELLED;
            else if (cancel.timed_out) result = FETCH_TIMEOUT;
            else if (socket_result >= OC_SOCKET_TLS_UNAVAILABLE) result = FETCH_TLS;
            else result = FETCH_UNREACHABLE;
            break;
        }
        oc_update_response_init(response, limit, sink, sink_user);
        status = OC_UPDATE_HTTP_MORE;
        cancel.deadline = now_ticks() + UPD_IDLE_TICKS;
        while (status == OC_UPDATE_HTTP_MORE) {
            size_t received;
            received = 0U;
            socket_result = oc_amiga_socket_receive_wait(&socket_state, piece, UPD_PIECE, &received, 500U,
                upd_cancelled, &cancel);
            if (socket_result == OC_SOCKET_TIMEOUT) {
                if (upd_cancelled(&cancel)) break;
                continue;
            }
            if (socket_result == OC_SOCKET_CLOSED || (socket_result == OC_SOCKET_OK && received == 0U)) {
                status = oc_update_response_finish(response);
                break;
            }
            if (socket_result != OC_SOCKET_OK) break;
            cancel.deadline = now_ticks() + UPD_IDLE_TICKS;
            if (response->received == 0UL && response->head_done == 0)
                (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_DOWNLOAD, 0UL);
            status = oc_update_response_feed(response, piece, received);
        }
        oc_amiga_socket_close(&socket_state);
        if (http_status != NULL) *http_status = response->status;
        if (status == OC_UPDATE_HTTP_DONE) break;
        if (status == OC_UPDATE_HTTP_REDIRECT) {
            hops++;
            if (!oc_update_redirect(source, current, response->location, hops, next)) {
                result = FETCH_HTTP;
                break;
            }
            *current = *next;
            continue;
        }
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

static fetch_result fetch(const oc_update_amiga_work *work, const oc_update_location *location, unsigned long limit,
    oc_update_sink sink, void *sink_user, oc_amiga_worker_context *context, int *http_status)
{
    if (location->is_drawer) return fetch_drawer(location->path, limit, sink, sink_user, context);
    return fetch_url(work->prefs.source, &location->url, limit, sink, sink_user, context, http_status);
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

static oc_worker_outcome check_body(oc_update_amiga_work *work, oc_amiga_worker_context *context)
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
    fetched = fetch(work, &location, OC_UPDATE_MANIFEST_MAX, sink_memory, &sink, context, &work->http_status);
    work->error = fetch_error(fetched, OC_UPDATE_AMIGA_MANIFEST);
    if (work->error == OC_UPDATE_AMIGA_FILES) work->error = OC_UPDATE_AMIGA_MANIFEST;
    if (work->error != OC_UPDATE_AMIGA_OK) {
        FreeVec(text);
        say(work, location.is_drawer ? location.path : location.url.host, NULL);
        return work->error == OC_UPDATE_AMIGA_CANCELLED ? OC_WORKER_OUTCOME_CANCELLED : OC_WORKER_OUTCOME_FAILED;
    }
    verified = oc_update_manifest_verify(text, sink.length, &trust, &work->offer, work->detail, sizeof(work->detail));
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

static oc_worker_outcome install_body(oc_update_amiga_work *work, oc_amiga_worker_context *context,
    oc_update_manifest *manifest, oc_lha_table *table, char *stage)
{
    char lha[OC_UPDATE_DRAWER_MAX];
    char archive[OC_UPDATE_PATH_MAX];
    char extract[OC_UPDATE_PATH_MAX];
    char path[OC_UPDATE_PATH_MAX];
    char header[OC_UPDATE_HEADER_MAX];
    oc_update_location location;
    oc_update_apply_options options;
    oc_update_ops ops;
    file_sink sink;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    char hex[OC_UPDATE_SHA256_HEX];
    fetch_result fetched;
    oc_lha_result listed;
    oc_update_result applied;
    unsigned long size;
    unsigned int i;
    int code;
    BPTR file;
    LONG rc;

    (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_PREPARE, 0UL);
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
    for (i = 0U; i < 8U && stage[0] == '\0'; i++) {
        BPTR lock;
        unsigned long seed;
        seed = (unsigned long)now_ticks() ^ ((unsigned long)FindTask(NULL) << 4) ^ ((unsigned long)i * 0x9e3779b9UL);
        if (!oc_update_stage_name(seed, work->stage_name, sizeof(work->stage_name)) ||
            !join(path, sizeof(path), work->install_dir, work->stage_name))
            return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
        if (exists(path)) continue;
        lock = CreateDir((CONST_STRPTR)path);
        if (lock == 0) continue;
        UnLock(lock);
        strcpy(stage, path);
    }
    if (stage[0] == '\0') return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot create a staging drawer", NULL);

    /* Download. */
    if (!join(archive, sizeof(archive), stage, work->offer.archive) ||
        !join(extract, sizeof(extract), stage, OC_UPDATE_EXTRACT_DIR))
        return install_failed(work, OC_UPDATE_AMIGA_FILES, "path too long", NULL);
    file = Open((CONST_STRPTR)archive, MODE_NEWFILE);
    if (file == 0) return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot write ", archive);
    memset(&sink, 0, sizeof(sink));
    sink.file = file;
    sink.context = context;
    oc_sha256_init(&sink.sha);
    /* A drawer source has no connection step. */
    if (location.is_drawer) (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_DOWNLOAD, 0UL);
    fetched = fetch(work, &location, work->offer.archive_size, sink_file, &sink, context, &work->http_status);
    if (!Close(file) && fetched == FETCH_OK) fetched = FETCH_SINK;
    work->archive_bytes = sink.bytes;
    (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_DOWNLOAD, sink.bytes);
    if (fetched != FETCH_OK)
        return install_failed(work, fetch_error(fetched, OC_UPDATE_AMIGA_ARCHIVE), "download failed: ",
            location.is_drawer ? location.path : location.url.host);

    /* The archive is the signed one, then its table is harmless. */
    (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_VERIFY, sink.bytes);
    oc_sha256_final(&sink.sha, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        static const char digits[] = "0123456789abcdef";
        hex[i * 2U] = digits[digest[i] >> 4];
        hex[i * 2U + 1U] = digits[digest[i] & 15U];
    }
    hex[64] = '\0';
    if (sink.bytes != work->offer.archive_size || strcmp(hex, work->offer.archive_sha256) != 0)
        return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, "archive size or SHA-256 differs", NULL);
    file = Open((CONST_STRPTR)archive, MODE_OLDFILE);
    if (file == 0) return install_failed(work, OC_UPDATE_AMIGA_FILES, "cannot read ", archive);
    listed = oc_lha_list(lha_read, (void *)file, sink.bytes, table);
    Close(file);
    if (listed != OC_LHA_OK) return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, oc_lha_result_text(listed), NULL);
    listed = oc_lha_check(table, &work->offer, work->detail, sizeof(work->detail));
    if (listed != OC_LHA_OK) return install_failed(work, OC_UPDATE_AMIGA_ARCHIVE, NULL, NULL);
    if (free_bytes(work->install_dir) < table->total_original + OC_UPDATE_SPACE_MARGIN)
        return install_failed(work, OC_UPDATE_AMIGA_SPACE, "not enough free space to unpack", NULL);
    if (oc_amiga_worker_cancel_requested(context)) return install_failed(work, OC_UPDATE_AMIGA_CANCELLED, "cancelled", NULL);

    /* Unpack with the user's LhA into the private drawer. */
    (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_EXTRACT, sink.bytes);
    {
        BPTR lock;
        char command[3U * OC_UPDATE_PATH_MAX];
        char log[OC_UPDATE_PATH_MAX];
        BPTR input;
        BPTR output;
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
        rc = SystemTags((CONST_STRPTR)command, SYS_Input, input, SYS_Output, output, NP_StackSize, 32768L, TAG_DONE);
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
    (void)oc_amiga_worker_progress(context, OC_UPDATE_STEP_INSTALL, sink.bytes);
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

static oc_worker_outcome update_body(oc_amiga_worker_context *context, void *user, long *code)
{
    oc_update_amiga_work *work;
    oc_worker_outcome outcome;
    work = (oc_update_amiga_work *)user;
    *code = 0L;
    if (work->job == OC_UPDATE_AMIGA_CHECK) {
        outcome = check_body(work, context);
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
            outcome = install_body(work, context, manifest, table, stage);
            /* Only what this update created: its private staging drawer. */
            remove_stage(stage);
        }
        if (stage != NULL) FreeVec(stage);
        if (table != NULL) FreeVec(table);
        if (manifest != NULL) FreeVec(manifest);
    }
    *code = (long)work->error;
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
}

ULONG oc_update_amiga_sigmask(const oc_update_amiga *update)
{
    return update->open ? 1UL << update->port->mp_SigBit : 0UL;
}

int oc_update_amiga_idle(const oc_update_amiga *update)
{
    return update->open && !update->running && oc_amiga_worker_finished(&update->worker);
}

static int start_job(oc_update_amiga *update, oc_update_amiga_job job, const oc_update_prefs *prefs,
    const oc_update_version *running, const char *install_dir, int manual)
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

void oc_update_amiga_cancel(oc_update_amiga *update)
{
    if (update->open && update->running) (void)oc_amiga_worker_cancel(&update->worker);
}

int oc_update_amiga_handle(oc_update_amiga *update)
{
    if (!update->open) return 0;
    (void)oc_amiga_worker_dispatch(update->port);
    return update->running && oc_amiga_worker_finished(&update->worker);
}

oc_update_amiga_work *oc_update_amiga_take(oc_update_amiga *update)
{
    if (!update->running || !oc_amiga_worker_finished(&update->worker)) return NULL;
    update->running = 0;
    if (update->worker.job.code == OC_WORKER_CODE_SPAWN_FAILED || update->worker.job.code == OC_WORKER_CODE_WORKER_LOST)
        update->work.error = OC_UPDATE_AMIGA_MEMORY;
    return &update->work;
}

void oc_update_amiga_progress(const oc_update_amiga *update, unsigned int *step, unsigned long *bytes)
{
    if (step != NULL) *step = update->running ? update->worker.job.last_stage : 0U;
    if (bytes != NULL) *bytes = update->running ? update->worker.job.last_detail : 0UL;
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
