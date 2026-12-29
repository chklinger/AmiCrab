#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_chat_thumbs.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_token_file.h"
#include "openclaw/oc_image_decode.h"
#include "openclaw/oc_chat_thumb_amiga.h"
#include "openclaw/oc_media_fetch.h"
#include "openclaw/oc_socket_media_amiga.h"

/* Connect and send, then the whole answer (ticks of 1/50 s). */
#define MEDIA_SEND_TICKS (20UL * 50UL)
#define MEDIA_ANSWER_TICKS (60UL * 50UL)
#define MEDIA_RECEIVE_PIECE 4096U

static ULONG now_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (ULONG)stamp.ds_Days * 4320000UL + (ULONG)stamp.ds_Minute * 3000UL + (ULONG)stamp.ds_Tick;
}

typedef struct media_cancel {
    oc_amiga_worker_context *context;
    ULONG deadline;
    int timed_out;
} media_cancel;

static int media_cancelled(void *user)
{
    media_cancel *cancel;
    cancel = (media_cancel *)user;
    if (oc_amiga_worker_cancel_requested(cancel->context)) return 1;
    /* #113: wrap-safe; a plain > broke at the 32-bit jump of the count. */
    if (oc_media_fetch_deadline_passed((unsigned long)now_ticks(), (unsigned long)cancel->deadline)) {
        cancel->timed_out = 1;
        return 1;
    }
    return 0;
}

static void *image_alloc(void *user, size_t bytes)
{
    (void)user;
    return AllocVec((ULONG)(bytes != 0U ? bytes : 1U), MEMF_ANY);
}

static void image_free(void *user, void *block, size_t bytes)
{
    (void)user;
    (void)bytes;
    FreeVec(block);
}

static int image_cancelled(void *user)
{
    return media_cancelled(user);
}

/* Sends the request; the token's header line is wiped after sending. */
static int send_request(oc_media_amiga_work *work, oc_amiga_socket *socket_state, media_cancel *cancel)
{
    char request[OC_MEDIA_FETCH_REQUEST_CAPACITY];
    char auth[OC_CREDSTORE_TOKEN_CAPACITY + 40];
    oc_credential credential;
    int ok;
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    memset(&credential, 0, sizeof(credential));
    /* Review #5: only over the transport and pin it was paired with. */
    ok = oc_token_transport_of(work->config.secure, work->config.tls_fingerprint, transport,
        sizeof(transport));
    oc_chat_amiga_files_obtain();
    ok = ok && oc_credstore_load_for(work->config.credential_path, work->config.gateway_id,
        transport, &credential) == OC_CREDSTORE_OK;
    oc_chat_amiga_files_release();
    /* Only a paired device token; the one-shot bootstrap token never. */
    if (!ok || credential.token_kind != OC_CREDSTORE_TOKEN_DEVICE ||
        !oc_media_fetch_auth_line(auth, sizeof(auth), credential.token)) {
        memset(&credential, 0, sizeof(credential));
        work->error = OC_MEDIA_AMIGA_NO_TOKEN;
        return 0;
    }
    memset(&credential, 0, sizeof(credential));
    ok = oc_media_fetch_request(request, sizeof(request), work->config.host, work->config.port,
        work->config.secure, work->source, work->session_key, work->message_id, "AmiCrab") &&
        oc_amiga_socket_send_all_cancellable(socket_state, request, strlen(request),
            media_cancelled, cancel) == OC_SOCKET_OK &&
        oc_amiga_socket_send_all_cancellable(socket_state, auth, strlen(auth),
            media_cancelled, cancel) == OC_SOCKET_OK;
    memset(auth, 0, sizeof(auth));
    if (!ok) work->error = cancel->timed_out ? OC_MEDIA_AMIGA_TIMEOUT : OC_MEDIA_AMIGA_CONNECT;
    return ok;
}

/* Receives the answer into body; the response's verdict. */
static oc_media_fetch_status receive_answer(oc_amiga_socket *socket_state,
    oc_media_fetch_response *response, media_cancel *cancel)
{
    unsigned char piece[MEDIA_RECEIVE_PIECE];
    for (;;) {
        size_t received;
        oc_socket_result result;
        oc_media_fetch_status status;
        received = 0U;
        result = oc_amiga_socket_receive_wait(socket_state, piece, sizeof(piece), &received, 500U,
            media_cancelled, cancel);
        if (result == OC_SOCKET_TIMEOUT) {
            if (media_cancelled(cancel)) return OC_MEDIA_FETCH_MALFORMED;
            continue;
        }
        if (result == OC_SOCKET_CLOSED) return oc_media_fetch_finish(response);
        if (result != OC_SOCKET_OK) return OC_MEDIA_FETCH_MALFORMED;
        if (received == 0U) return oc_media_fetch_finish(response);
        status = oc_media_fetch_feed(response, piece, received);
        if (status != OC_MEDIA_FETCH_MORE) return status;
    }
}

static oc_worker_outcome media_body(oc_amiga_worker_context *context, void *user, long *code)
{
    oc_media_amiga_work *work;
    oc_amiga_socket socket_state;
    oc_media_fetch_response *response;
    unsigned char *body;
    media_cancel cancel;
    oc_media_fetch_status status;
    work = (oc_media_amiga_work *)user;
    *code = 0L;
    cancel.context = context;
    cancel.timed_out = 0;
    cancel.deadline = now_ticks() + MEDIA_SEND_TICKS;
    response = (oc_media_fetch_response *)AllocVec((ULONG)sizeof(*response), MEMF_ANY | MEMF_CLEAR);
    body = (unsigned char *)AllocVec((ULONG)OC_MEDIA_FETCH_BYTES_MAX, MEMF_ANY);
    if (response == NULL || body == NULL) {
        if (body != NULL) FreeVec(body);
        if (response != NULL) FreeVec(response);
        work->error = OC_MEDIA_AMIGA_NO_MEMORY;
        return OC_WORKER_OUTCOME_FAILED;
    }
    oc_amiga_socket_init(&socket_state);
    (void)oc_amiga_socket_take_break();
    status = OC_MEDIA_FETCH_MALFORMED;
    work->error = OC_MEDIA_AMIGA_CONNECT;
    if (oc_amiga_socket_open(&socket_state) == OC_SOCKET_OK &&
        oc_amiga_socket_connect_cancellable(&socket_state, work->config.host, work->config.port,
            media_cancelled, &cancel) == OC_SOCKET_OK &&
        (!work->config.secure ||
            oc_amiga_socket_enable_tls(&socket_state, work->config.host, work->config.tls_fingerprint,
                media_cancelled, &cancel) == OC_SOCKET_OK) &&
        send_request(work, &socket_state, &cancel)) {
        cancel.deadline = now_ticks() + MEDIA_ANSWER_TICKS;
        oc_media_fetch_response_init(response, body, OC_MEDIA_FETCH_BYTES_MAX);
        status = receive_answer(&socket_state, response, &cancel);
        work->status = response->status;
        work->body_bytes = (unsigned long)response->length;
        if (status == OC_MEDIA_FETCH_DONE) work->error = OC_MEDIA_AMIGA_OK;
        else if (cancel.timed_out) work->error = OC_MEDIA_AMIGA_TIMEOUT;
        else if (status == OC_MEDIA_FETCH_REFUSED) work->error = OC_MEDIA_AMIGA_REFUSED;
        else work->error = OC_MEDIA_AMIGA_MALFORMED;
    } else if (cancel.timed_out) {
        work->error = OC_MEDIA_AMIGA_TIMEOUT;
    }
    oc_amiga_socket_close(&socket_state);
    if (work->error == OC_MEDIA_AMIGA_OK) {
        oc_image_env env;
        oc_image_result result;
        env.alloc = image_alloc;
        env.release = image_free;
        env.cancelled = image_cancelled;
        env.user = &cancel;
        work->format = (int)oc_image_sniff(body, response->length);
        work->preview = (unsigned char *)AllocVec((ULONG)OC_CHAT_THUMB_BYTES_MAX, MEMF_ANY | MEMF_CLEAR);
        if (work->preview == NULL) {
            work->error = OC_MEDIA_AMIGA_NO_MEMORY;
        } else {
            result = oc_image_decode_preview(body, response->length, OC_CHAT_THUMB_WIDTH_MAX,
                OC_CHAT_THUMB_HEIGHT_MAX, &env, work->preview, &work->width, &work->height,
                &work->source_width, &work->source_height);
            if (result != OC_IMAGE_OK) {
                FreeVec(work->preview);
                work->preview = NULL;
                work->error = result == OC_IMAGE_NO_MEMORY ? OC_MEDIA_AMIGA_NO_MEMORY :
                    result == OC_IMAGE_CANCELLED ? (cancel.timed_out ? OC_MEDIA_AMIGA_TIMEOUT :
                    OC_MEDIA_AMIGA_CANCELLED) : OC_MEDIA_AMIGA_DECODE;
            }
        }
    }
    FreeVec(body);
    FreeVec(response);
    *code = (long)work->error;
    if (work->error == OC_MEDIA_AMIGA_OK) return OC_WORKER_OUTCOME_COMPLETED;
    if (work->error == OC_MEDIA_AMIGA_CANCELLED) return OC_WORKER_OUTCOME_CANCELLED;
    return OC_WORKER_OUTCOME_FAILED;
}

static void media_observer(void *user, const oc_worker_event *event, oc_worker_result result)
{
    (void)user;
    (void)event;
    (void)result;
}

int oc_media_amiga_open(oc_media_amiga *media)
{
    memset(media, 0, sizeof(*media));
    media->port = CreateMsgPort();
    if (media->port == NULL) return 0;
    oc_amiga_worker_init(&media->worker, media->port, media_observer, media);
    /* Below the window: loading pictures never slows the chat down. */
    oc_amiga_worker_set_priority_policy(&media->worker, OC_WORKER_PRIORITY_BELOW_CALLER);
    media->open = 1;
    return 1;
}

static void free_preview(oc_media_amiga *media)
{
    if (media->work.preview != NULL) FreeVec(media->work.preview);
    media->work.preview = NULL;
}

void oc_media_amiga_close(oc_media_amiga *media)
{
    if (!media->open) return;
    if (!oc_amiga_worker_finished(&media->worker)) {
        (void)oc_amiga_worker_cancel(&media->worker);
        while (!oc_amiga_worker_finished(&media->worker)) {
            (void)oc_amiga_worker_dispatch(media->port);
            if (!oc_amiga_worker_finished(&media->worker)) Delay(2L);
        }
    }
    (void)oc_amiga_worker_dispatch(media->port);
    free_preview(media);
    DeleteMsgPort(media->port);
    media->port = NULL;
    media->open = 0;
    media->running = 0;
}

ULONG oc_media_amiga_sigmask(const oc_media_amiga *media)
{
    return media->open ? 1UL << media->port->mp_SigBit : 0UL;
}

int oc_media_amiga_idle(const oc_media_amiga *media)
{
    return media->open && !media->running && oc_amiga_worker_finished(&media->worker);
}

int oc_media_amiga_start(oc_media_amiga *media, const oc_chat_amiga_config *config,
    const char *session_key, unsigned long seq, unsigned int index, const char *source,
    const char *message_id)
{
    oc_worker_request request;
    /* Busy is no fault of the picture (#28). */
    if (!oc_media_amiga_idle(media)) return OC_CHAT_THUMBS_START_DEFERRED;
    if (config == NULL || session_key == NULL ||
        strlen(session_key) >= sizeof(media->work.session_key) || !oc_chat_media_source_valid(source) ||
        !oc_chat_message_id_valid(message_id))
        return OC_CHAT_THUMBS_START_REFUSED;
    free_preview(media);
    memset(&media->work, 0, sizeof(media->work));
    media->work.config = *config;
    strcpy(media->work.session_key, session_key);
    strcpy(media->work.source, source);
    strcpy(media->work.message_id, message_id);
    media->work.seq = seq;
    media->work.index = index;
    /* No request or no worker process (memory): later again, never a
     * remembered failure of this picture (#28). */
    if (oc_worker_request_init(&request, 1U, "", 0UL) != OC_WORKER_OK)
        return OC_CHAT_THUMBS_START_DEFERRED;
    media->running = oc_amiga_worker_start(&media->worker, &request, media_body, &media->work) ==
        OC_WORKER_OK;
    if (!media->running) return OC_CHAT_THUMBS_START_DEFERRED;
    media->loads++;
    return OC_CHAT_THUMBS_START_STARTED;
}

int oc_media_amiga_handle(oc_media_amiga *media)
{
    if (!media->open) return 0;
    (void)oc_amiga_worker_dispatch(media->port);
    return media->running && oc_amiga_worker_finished(&media->worker);
}

oc_media_amiga_work *oc_media_amiga_take(oc_media_amiga *media)
{
    if (!media->running || !oc_amiga_worker_finished(&media->worker)) return NULL;
    media->running = 0;
    return &media->work;
}
