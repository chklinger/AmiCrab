#ifndef OPENCLAW_OC_CHAT_THUMBS_H
#define OPENCLAW_OC_CHAT_THUMBS_H

#include <stddef.h>

#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_history.h"

/*
 * The previews of screenshots shown inside the transcript (0.9.30): the
 * small RGB picture of the review, kept in memory after its PNG is gone,
 * and which shown message it belongs to. Platform-free and host-tested
 * (tests/test_chat_thumbs.c).
 *
 * A preview takes the id of its picture (oc_chat_attach) and lives
 *
 *   DRAFT     while the picture is a draft or a queued message's: freed
 *             with the picture when that is removed, replaced or dropped
 *             without being sent (oc_chat_thumbs_keep_drafts).
 *   SENDING   from the moment its message is written (the window shows it
 *             as its own entry) until the worker reports the result; a
 *             message of which not a byte left is a DRAFT again.
 *   WRITTEN   acknowledged, or written without an answer (UNCERTAIN): the
 *             history may hold its message; it can be matched.
 *   REFUSED   the Gateway refused the message; it never appears in the
 *             history and is the first to go when room is needed.
 *   MATCHED   tied to one history message by its seq.
 *
 * Matching (oc_chat_thumbs_match) happens only when it is safe. When the
 * history names idempotency keys (the installed Gateway keeps chat.send's
 * idempotencyKey as __openclaw.idempotencyKey), a preview is tied to the
 * user message of its chat whose key is exactly the key it was sent with,
 * and to nothing else; such messages are never candidates of the rule
 * below. Only for messages without a key (older Gateways) a history
 * message is a candidate for a preview of the same chat when it is the
 * user's, has image blocks, is newer than what the window knew when the
 * preview's message was written, no preview holds it yet, its text equals
 * the sent text (both trimmed, in the Amiga charset) and, when the history
 * names the first image's size, that is the picture's size. Previews with
 * the same text and size form a group in the order they were written:
 *
 *   - as many candidates as previews: they are paired in order;
 *   - fewer candidates, and every preview of the group acknowledged: the
 *     oldest previews get them in order (an acknowledged message is in the
 *     history, so a missing one is a later one);
 *   - otherwise (more candidates, or an unanswered message in the group,
 *     or a window that did not know the chat's history at the time) no
 *     preview of the group is matched now. The message then shows its
 *     plain mark, never another picture.
 *
 * A matched preview is shown only while its history message still looks
 * the same (oc_chat_thumbs_for_item checks text, images and size again),
 * so a chat started anew with the same key never shows an old picture.
 *
 * A message may carry several pictures (0.9.32). Its previews share the
 * order of writing and each knows its place (index) in the message, so
 * the history's picture i shows exactly the preview sent as picture i.
 * By key, every preview is tied to the same message at its own index.
 * By the rule above only the first picture (index 0) takes part; the
 * others follow it to the same message and are shown only while that
 * message still has that many images and the same text.
 *
 * Previews loaded from the Gateway (0.9.31) are MATCHED from the start,
 * with ids of their own (OC_CHAT_THUMBS_REMOTE_ID and up, never an
 * attachment's), tied to the history message by its seq, message id,
 * picture index and that picture's media source in one chat; they are shown only while the item still
 * names exactly these. A picture that could not be loaded is remembered
 * (per chat, message and source) and not asked for again until another
 * Gateway or a restart. The memory is never overwritten (1.0.20, #28): an
 * old failure pushed out would be asked for again on every pass over the
 * view. Once OC_CHAT_THUMBS_FAILED_MAX pictures failed, no further picture
 * of the Gateway is loaded either; all keep their plain mark.
 *
 * Bounds: at most OC_CHAT_THUMBS_CAPACITY previews of at most
 * OC_CHAT_THUMB_WIDTH_MAX x OC_CHAT_THUMB_HEIGHT_MAX RGB pixels, together
 * at most OC_CHAT_THUMBS_BYTES_MAX bytes. A new preview pushes out a
 * REFUSED one first, then the least recently shown WRITTEN or MATCHED one;
 * DRAFT and SENDING previews are never pushed out (there are at most as
 * many as attached pictures). Nothing is written to disk.
 */

/* Every attached picture (OC_CHAT_ATTACH_CAPACITY) and as many shown. */
#define OC_CHAT_THUMBS_CAPACITY 16U
/* The review's preview (OC_SCREEN_GRAB_THUMB_WIDTH/HEIGHT). */
#define OC_CHAT_THUMB_WIDTH_MAX 160U
#define OC_CHAT_THUMB_HEIGHT_MAX 120U
#define OC_CHAT_THUMB_BYTES_MAX \
    ((unsigned long)OC_CHAT_THUMB_WIDTH_MAX * OC_CHAT_THUMB_HEIGHT_MAX * 3UL)
#define OC_CHAT_THUMBS_BYTES_MAX (OC_CHAT_THUMBS_CAPACITY * OC_CHAT_THUMB_BYTES_MAX)
/* Ids of previews loaded from the Gateway start here. */
#define OC_CHAT_THUMBS_REMOTE_ID 0x40000000UL
#define OC_CHAT_THUMBS_FAILED_MAX 128U

typedef enum oc_chat_thumb_state {
    OC_CHAT_THUMB_FREE = 0,
    OC_CHAT_THUMB_DRAFT = 1,
    OC_CHAT_THUMB_SENDING = 2,
    OC_CHAT_THUMB_WRITTEN = 3,
    OC_CHAT_THUMB_REFUSED = 4,
    OC_CHAT_THUMB_MATCHED = 5
} oc_chat_thumb_state;

/* What the worker said about the message (oc_chat_thumbs_written). */
typedef enum oc_chat_thumb_result {
    OC_CHAT_THUMB_ACCEPTED = 0,
    OC_CHAT_THUMB_UNANSWERED = 1,
    OC_CHAT_THUMB_NOT_TAKEN = 2,
    OC_CHAT_THUMB_UNSENT = 3
} oc_chat_thumb_result;

/* Gives the pixels back to whoever allocated them. */
typedef void (*oc_chat_thumbs_release)(void *user, unsigned char *rgb, unsigned long bytes);

typedef struct oc_chat_thumb {
    oc_chat_thumb_state state;
    unsigned long id;
    char session_key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    unsigned char *rgb;
    unsigned int width;
    unsigned int height;
    /* The sent picture's size (the PNG's). */
    unsigned long picture_width;
    unsigned long picture_height;
    /* SENDING and later: the order of writing, the newest history seq the
     * window knew then (baseline_known 0: it did not know the chat's
     * history), the result, and the sent text's hash and length. */
    unsigned long order;
    unsigned long baseline;
    int baseline_known;
    int acknowledged;
    unsigned long text_hash;
    size_t text_length;
    /* The chat.send idempotencyKey ("" when unknown); MATCHED by it. */
    char key[OC_CHAT_HISTORY_KEY_CAPACITY];
    int by_key;
    /* Loaded from the Gateway: the message id and the source's hash. */
    int by_ref;
    char message_id[OC_CHAT_MESSAGE_ID_CAPACITY];
    unsigned long source_hash;
    /* MATCHED: the history message, and its body's hash as matched. */
    unsigned long seq;
    /* Last shown (oc_chat_thumbs_touch). */
    unsigned long used;
    /* The picture's place in its message (0.9.32): 0 for the first. */
    unsigned int index;
} oc_chat_thumb;

typedef struct oc_chat_thumbs {
    oc_chat_thumb items[OC_CHAT_THUMBS_CAPACITY];
    unsigned long clock;
    /* The clock when the shown text was last built (oc_chat_thumbs_built). */
    unsigned long built;
    unsigned long next_remote;
    /* Pictures that could not be loaded: hashes of chat, message, source. */
    unsigned long failed[OC_CHAT_THUMBS_FAILED_MAX];
    unsigned int failed_count;
    unsigned long next_order;
    oc_chat_thumbs_release release;
    void *release_user;
} oc_chat_thumbs;

void oc_chat_thumbs_init(oc_chat_thumbs *thumbs, oc_chat_thumbs_release release, void *user);

/*
 * The preview of picture id (a DRAFT of session_key). The table owns rgb
 * (width x height x 3 bytes) from this call on in every case: a refused
 * preview (bad size, no room) is released before returning 0.
 */
int oc_chat_thumbs_adopt(oc_chat_thumbs *thumbs, unsigned long id, const char *session_key,
    unsigned char *rgb, unsigned int width, unsigned int height,
    unsigned long picture_width, unsigned long picture_height);

/* The preview of picture id, only for that chat; NULL otherwise. */
const oc_chat_thumb *oc_chat_thumbs_find(const oc_chat_thumbs *thumbs, unsigned long id,
    const char *session_key);

/* The preview was shown now (it is pushed out last). */
void oc_chat_thumbs_touch(oc_chat_thumbs *thumbs, unsigned long id);

/* Frees every DRAFT preview whose picture the table no longer holds.
 * Returns how many were freed. */
unsigned int oc_chat_thumbs_keep_drafts(oc_chat_thumbs *thumbs, const oc_chat_attach *attach);

/*
 * The message with picture id is written now with native_text (Amiga
 * charset). baseline is the newest history seq the window knows for that
 * chat; baseline_known 0 when the chat is not the open one.
 */
void oc_chat_thumbs_sending(oc_chat_thumbs *thumbs, unsigned long id, const char *native_text,
    unsigned long baseline, int baseline_known);

/* The same, with the chat.send idempotencyKey the message is written
 * with (NULL or "": none; a key that does not fit is none). */
void oc_chat_thumbs_sending_key(oc_chat_thumbs *thumbs, unsigned long id,
    const char *native_text, unsigned long baseline, int baseline_known, const char *key);

/*
 * A message with several pictures (0.9.32) is written now: ids[0..count)
 * in the order they are sent, so the history's picture i is ids[i]. They
 * share the order of writing; the rest is oc_chat_thumbs_sending_key.
 */
void oc_chat_thumbs_sending_message(oc_chat_thumbs *thumbs, const unsigned long *ids,
    unsigned int count, const char *native_text, unsigned long baseline, int baseline_known,
    const char *key);

/* The worker's result for the message with picture id. */
void oc_chat_thumbs_written(oc_chat_thumbs *thumbs, unsigned long id, oc_chat_thumb_result result);

/*
 * Ties WRITTEN previews of session_key to messages of the chat's loaded
 * history where that is safe (see above). Returns how many were matched.
 */
unsigned int oc_chat_thumbs_match(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_doc *history);

/* The preview shown for a history item of session_key, or NULL. */
const oc_chat_thumb *oc_chat_thumbs_for_item(const oc_chat_thumbs *thumbs,
    const char *session_key, const oc_history_item *item);
/* The same for the item's picture `index` (0.9.32). */
const oc_chat_thumb *oc_chat_thumbs_for_item_at(const oc_chat_thumbs *thumbs,
    const char *session_key, const oc_history_item *item, unsigned int index);

/* --- Previews loaded from the Gateway (0.9.31) ---------------------------- */

/* The item names a picture that may be loaded, it has no preview yet and
 * no attempt failed. */
int oc_chat_thumbs_wants(const oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item);
/* The same for the item's picture `index` (its own media source). */
int oc_chat_thumbs_wants_at(const oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index);

/* The shown text is about to be built: what it shows from now on counts
 * as shown (oc_chat_thumbs_room). */
void oc_chat_thumbs_building(oc_chat_thumbs *thumbs);

/* One more preview fits without pushing out one the shown text names. */
int oc_chat_thumbs_room(const oc_chat_thumbs *thumbs);

/*
 * A preview loaded for item of session_key. Owns rgb from this call on (a
 * refused one is released). Returns its id, 0 when refused.
 */
unsigned long oc_chat_thumbs_adopt_loaded(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned char *rgb, unsigned int width, unsigned int height);
/* The same for the item's picture `index`. */
unsigned long oc_chat_thumbs_adopt_loaded_at(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index, unsigned char *rgb, unsigned int width,
    unsigned int height);

/* Loading item's picture failed: it is not asked for again. */
void oc_chat_thumbs_load_failed(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item);
void oc_chat_thumbs_load_failed_at(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index);

/*
 * How starting a load of one picture went (oc_media_amiga_start, #28).
 * REFUSED: the request itself can never be made (no valid source or
 * message id); the picture is remembered as failed. STARTED: a load runs.
 * DEFERRED: no load could start right now (busy, no memory, no worker
 * process); nothing about the picture is known, so it is not remembered.
 */
#define OC_CHAT_THUMBS_START_REFUSED 0
#define OC_CHAT_THUMBS_START_STARTED 1
#define OC_CHAT_THUMBS_START_DEFERRED 2
/* Wait after DEFERRED starts in a row, in ticks of 1/50 s: 1 s doubling up
 * to 30 s; the counter stops at OC_CHAT_THUMBS_DEFERRED_MAX. */
#define OC_CHAT_THUMBS_RETRY_MIN 50UL
#define OC_CHAT_THUMBS_RETRY_MAX 1500UL
#define OC_CHAT_THUMBS_DEFERRED_MAX 16U

/*
 * The start of item's picture index ended with result (above). REFUSED
 * remembers the failure (oc_chat_thumbs_load_failed_at) and returns 0: the
 * caller goes on with the next picture. STARTED resets *deferred and
 * returns 0. DEFERRED leaves the failure memory alone (a lack of memory or
 * of a process must neither fill it nor keep other pictures out once it
 * is full), counts *deferred up and returns the ticks to wait before any
 * picture is started again (OC_CHAT_THUMBS_RETRY_MIN..MAX, never 0, so no
 * busy retry). The cause is not the picture's, so no picture is preferred
 * or passed over: after the wait the pump starts over in its usual order.
 */
unsigned long oc_chat_thumbs_start_ended(oc_chat_thumbs *thumbs, const char *session_key,
    const oc_history_item *item, unsigned int index, int result, unsigned int *deferred);

/* The chat is gone (archived): its previews are freed. */
void oc_chat_thumbs_drop_session(oc_chat_thumbs *thumbs, const char *session_key);

/* Everything (another Gateway: its chats are others; exit). */
void oc_chat_thumbs_clear(oc_chat_thumbs *thumbs);

unsigned int oc_chat_thumbs_used(const oc_chat_thumbs *thumbs);
unsigned long oc_chat_thumbs_bytes(const oc_chat_thumbs *thumbs);

/*
 * The hash a text is matched by: text[0..length) without leading and
 * trailing blanks (space, tab, CR, LF); *normalized gets that length.
 */
unsigned long oc_chat_thumbs_text_hash(const char *text, size_t length, size_t *normalized);

#endif
