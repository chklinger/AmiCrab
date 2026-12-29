#include <string.h>

#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_text_ids.h"

oc_chat_file_result oc_chat_file_load(const oc_chat_file_io *io, const char *path,
    unsigned long limit, unsigned char **data, unsigned long *length)
{
    oc_chat_file_result result;
    void *handle;
    unsigned long size;
    unsigned long done;
    unsigned char *bytes;
    unsigned char extra;
    if (data != NULL) *data = NULL;
    if (length != NULL) *length = 0UL;
    if (io == NULL || io->open == NULL || io->read == NULL || io->close == NULL ||
        io->allocate == NULL || io->release == NULL || path == NULL || path[0] == '\0' ||
        data == NULL || length == NULL || limit == 0UL)
        return OC_CHAT_FILE_INVALID;
    handle = NULL;
    size = 0UL;
    result = io->open(io->user, path, &handle, &size);
    if (result != OC_CHAT_FILE_OK) return result == OC_CHAT_FILE_INVALID ? OC_CHAT_FILE_UNREADABLE : result;
    /* Checked before any memory is taken for it. */
    if (size == 0UL) {
        io->close(io->user, handle);
        return OC_CHAT_FILE_EMPTY;
    }
    if (size > limit) {
        io->close(io->user, handle);
        return OC_CHAT_FILE_TOO_LARGE;
    }
    bytes = io->allocate(io->user, size);
    if (bytes == NULL) {
        io->close(io->user, handle);
        return OC_CHAT_FILE_NO_MEMORY;
    }
    done = 0UL;
    result = OC_CHAT_FILE_OK;
    while (done < size) {
        unsigned long piece;
        long got;
        piece = size - done < OC_CHAT_FILE_PIECE ? size - done : OC_CHAT_FILE_PIECE;
        got = io->read(io->user, handle, bytes + done, piece);
        if (got < 0L || (unsigned long)got > piece) {
            result = OC_CHAT_FILE_UNREADABLE;
            break;
        }
        /* Shorter than it said: it changed under us. */
        if (got == 0L) {
            result = OC_CHAT_FILE_CHANGED;
            break;
        }
        done += (unsigned long)got;
    }
    /* Longer than it said: one more byte must not exist. */
    if (result == OC_CHAT_FILE_OK) {
        long got;
        got = io->read(io->user, handle, &extra, 1UL);
        if (got < 0L) result = OC_CHAT_FILE_UNREADABLE;
        else if (got != 0L) result = OC_CHAT_FILE_CHANGED;
    }
    io->close(io->user, handle);
    if (result != OC_CHAT_FILE_OK) {
        io->release(io->user, bytes, size);
        return result;
    }
    *data = bytes;
    *length = size;
    return OC_CHAT_FILE_OK;
}

/* --- Feedback ------------------------------------------------------------- */

void oc_chat_file_batch_init(oc_chat_file_batch *batch)
{
    if (batch != NULL) memset(batch, 0, sizeof(*batch));
}

void oc_chat_file_batch_note(oc_chat_file_batch *batch, const char *path,
    oc_chat_file_result read, oc_chat_attach_result attach)
{
    oc_chat_file_result failure;
    if (batch == NULL) return;
    batch->offered++;
    failure = read;
    if (read == OC_CHAT_FILE_OK) {
        switch (attach) {
        case OC_CHAT_ATTACH_OK:
            if (batch->attached++ == 0U)
                (void)oc_chat_attach_label(path, batch->attached_label, sizeof(batch->attached_label));
            return;
        case OC_CHAT_ATTACH_LIMIT:
            batch->over_limit++;
            return;
        case OC_CHAT_ATTACH_FULL:
            batch->over_budget++;
            return;
        case OC_CHAT_ATTACH_EMPTY:
            failure = OC_CHAT_FILE_EMPTY;
            break;
        case OC_CHAT_ATTACH_TOO_LARGE:
            failure = OC_CHAT_FILE_TOO_LARGE;
            break;
        default:
            failure = OC_CHAT_FILE_UNREADABLE;
            break;
        }
    }
    if (batch->failure != OC_CHAT_FILE_OK) return;
    batch->failure = failure;
    (void)oc_chat_attach_label(path, batch->failure_label, sizeof(batch->failure_label));
}

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    if (output == NULL || capacity == 0U) return;
    length = text != NULL ? strlen(text) : 0U;
    if (length >= capacity) length = capacity - 1U;
    if (length != 0U) memcpy(output, text, length);
    output[length] = '\0';
}

unsigned long oc_chat_file_batch_text(const oc_chat_file_batch *batch, char *first,
    char *second, size_t capacity)
{
    char number[12];
    if (first != NULL && capacity != 0U) first[0] = '\0';
    if (second != NULL && capacity != 0U) second[0] = '\0';
    if (batch == NULL || batch->offered == 0U || first == NULL || second == NULL || capacity == 0U)
        return 0UL;
    /* A file that could not be read says so, by its own name. */
    if (batch->failure != OC_CHAT_FILE_OK) {
        copy_bounded(first, capacity, batch->failure_label);
        switch (batch->failure) {
        case OC_CHAT_FILE_NOT_FOUND: return MSG_FILE_NOT_FOUND;
        case OC_CHAT_FILE_NOT_REGULAR: return MSG_FILE_NOT_REGULAR;
        case OC_CHAT_FILE_EMPTY: return MSG_FILE_EMPTY;
        case OC_CHAT_FILE_TOO_LARGE:
            copy_bounded(second, capacity,
                oc_text_number(number, OC_CHAT_ATTACH_FILE_BYTES_MAX / 1024UL));
            return MSG_FILE_TOO_LARGE;
        case OC_CHAT_FILE_NO_MEMORY: return MSG_FILE_NO_MEMORY;
        case OC_CHAT_FILE_CHANGED: return MSG_FILE_CHANGED;
        default: return MSG_FILE_UNREADABLE;
        }
    }
    /* Some fitted, others not: how many of each. */
    if (batch->over_limit != 0U || batch->over_budget != 0U) {
        if (batch->attached == 0U) return batch->over_limit != 0U ? MSG_FILE_LIMIT : MSG_FILE_TOO_MANY;
        copy_bounded(first, capacity, oc_text_number(number, (unsigned long)batch->attached));
        copy_bounded(second, capacity,
            oc_text_number(number, (unsigned long)(batch->offered - batch->attached)));
        return batch->over_limit != 0U ? MSG_FILE_LEFT_OUT : MSG_FILE_TOO_MANY;
    }
    if (batch->attached == 1U) {
        copy_bounded(first, capacity, batch->attached_label);
        return MSG_FILE_ATTACHED;
    }
    copy_bounded(first, capacity, oc_text_number(number, (unsigned long)batch->attached));
    return MSG_FILES_ATTACHED;
}

/* --- Where the file requester opens (0.9.36) ---------------------------- */

static long clamp_long(long value, long low, long high)
{
    if (value > high) value = high;
    if (value < low) value = low;
    return value;
}

void oc_chat_file_req_geometry(long screen_width, long screen_height, long bar_height,
    long anchor_left, long anchor_top, long remembered_width, long remembered_height,
    oc_chat_file_req_box *box)
{
    long width;
    long height;
    long top_limit;
    if (box == NULL) return;
    if (screen_width <= 0L || screen_height <= 0L) {
        /* No screen size known: the old fixed box at the anchor. */
        box->left = anchor_left > 0L ? anchor_left : 0L;
        box->top = anchor_top > 0L ? anchor_top : 0L;
        box->width = OC_CHAT_FILE_REQ_MIN_WIDTH;
        box->height = OC_CHAT_FILE_REQ_MIN_HEIGHT;
        return;
    }
    if (bar_height < 0L || bar_height >= screen_height) bar_height = 0L;
    if (remembered_width >= OC_CHAT_FILE_REQ_KEEP_MIN &&
        remembered_height >= OC_CHAT_FILE_REQ_KEEP_MIN) {
        width = remembered_width;
        height = remembered_height;
    } else {
        width = clamp_long(screen_width / 2L, OC_CHAT_FILE_REQ_MIN_WIDTH, OC_CHAT_FILE_REQ_MAX_WIDTH);
        height = clamp_long(screen_height * 2L / 3L, OC_CHAT_FILE_REQ_MIN_HEIGHT,
            OC_CHAT_FILE_REQ_MAX_HEIGHT);
    }
    /* Below the title bar, shortened to fit there; only a screen too low
     * for even the smallest box lets it cover the bar. */
    top_limit = height <= screen_height - bar_height ||
            screen_height - bar_height >= OC_CHAT_FILE_REQ_MIN_HEIGHT
        ? bar_height : 0L;
    if (width > screen_width) width = screen_width;
    if (height > screen_height - top_limit) height = screen_height - top_limit;
    box->width = width;
    box->height = height;
    box->left = clamp_long(anchor_left, 0L, screen_width - width);
    box->top = clamp_long(anchor_top, top_limit, screen_height - height);
}
