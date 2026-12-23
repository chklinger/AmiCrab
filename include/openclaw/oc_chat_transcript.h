#ifndef OPENCLAW_OC_CHAT_TRANSCRIPT_H
#define OPENCLAW_OC_CHAT_TRANSCRIPT_H

#include <stddef.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_history.h"

/*
 * What the chat window's transcript shows (platform-free). From top to
 * bottom the text is:
 *
 *   marker    the header of the loaded history ("Beginning of the
 *             conversation", "Older messages are loading", ...), with its
 *             blank line; empty before any page arrived
 *   history   the loaded pages, merged by the Gateway's message seq
 *             (oc_history), in the Amiga charset
 *   local     entries not persisted yet: notices, errors, the reply of an
 *             own run, and the live (streamed) reply as the last entry
 *   pending   the open chat's messages that were never written, in FIFO
 *             order ("You (waiting):" / "You (held):")
 *
 * The state owns the history and the local entries (malloc'd, freed by
 * oc_ct_free). It never draws: oc_ct_contents builds the text, the
 * window hands it to the painter (oc_transcript_amiga) and decides how the
 * view follows. tests/test_chat_transcript.c pins the rules.
 */

/* Header marker and "no messages" text, each with its blank line. */
#define OC_CT_MARKER_CAPACITY 160U
/* The local entries start at this capacity and double. */
#define OC_CT_LOCAL_INITIAL 1024U

typedef struct oc_chat_transcript {
    oc_history_doc history;
    char *local;
    size_t local_length;
    size_t local_capacity;
    /* An older page is being loaded / failed (until the reader leaves the
     * top once) / memory ran out while growing the history. */
    int older_loading;
    int older_failed;
    int history_blocked;
    /* The PAGED= proof marker of the complete conversation was written. */
    int paged_written;
    /* The live reply is the last local entry, from live_prefix_length. */
    int live_visible;
    size_t live_prefix_length;
    char marker[OC_CT_MARKER_CAPACITY];
    char no_messages[OC_CT_MARKER_CAPACITY];
} oc_chat_transcript;

/* Empty history and local entries; the "no messages" text in the current
 * language (call after the catalog was opened). */
void oc_ct_init(oc_chat_transcript *ct);

/*
 * Paging older history (the window decides when the reader wants it):
 * possible while a loaded history has more, no page is loading, the last
 * attempt did not fail and memory did not run out.
 */
int oc_ct_older_possible(const oc_chat_transcript *ct);
/* An older page is requested now: loading, from the returned offset. */
unsigned long oc_ct_older_begin(oc_chat_transcript *ct);
/* The request ended (ok: the page arrived, else it failed or could not
 * be posted: no further attempt until the reader leaves the top). */
void oc_ct_older_end(oc_chat_transcript *ct, int ok);
/* The reader scrolled to line first: leaving the top re-arms a page load
 * that failed. */
void oc_ct_reader_moved(oc_chat_transcript *ct, unsigned long first);
/* The newest message seq the window knows (0 without history), so the
 * worker's live view only reports newer messages. */
unsigned long oc_ct_known_newest(const oc_chat_transcript *ct);
/* Frees the history and the local entries; the state stays usable. */
void oc_ct_free(oc_chat_transcript *ct);

/* --- Local entries -------------------------------------------------- */

/* Appends length bytes; 0 when memory is short (nothing appended). */
int oc_ct_local_append(oc_chat_transcript *ct, const char *text, size_t length);
/* Cuts the local entries back to length bytes (ignored beyond the end). */
void oc_ct_local_truncate(oc_chat_transcript *ct, size_t length);
/* Replaces the local entries (empty when memory is short). */
void oc_ct_local_set(oc_chat_transcript *ct, const char *text);
/* The local entries ("" while none were ever stored) and their length. */
const char *oc_ct_local(const oc_chat_transcript *ct);
size_t oc_ct_local_length(const oc_chat_transcript *ct);
/*
 * One entry "<speaker>:\n<text>\n\n" at the bottom. Returns 0 when memory
 * is short; then nothing of the entry remains. *entry_start (may be NULL)
 * receives where the entry starts.
 */
int oc_ct_append_entry(oc_chat_transcript *ct, const char *speaker, const char *text,
    size_t *entry_start);

/* --- Live reply ------------------------------------------------------ */

/* Removes the live entry from the local entries, when it is shown. */
void oc_ct_live_remove(oc_chat_transcript *ct);
/* The local entries are replaced anyway: the live entry is just gone. */
void oc_ct_live_forget(oc_chat_transcript *ct);
/*
 * The live entry "<live speaker>:\n<text>" plus a line end when text does
 * not end with one (no blank line, so completed lines only append). Call
 * after oc_ct_live_remove. Returns 0 when memory is short: nothing of the
 * entry remains, but it still counts as shown (as before the split), so
 * the next draw starts at the same place.
 */
int oc_ct_live_add(oc_chat_transcript *ct, const char *native_text);

/* --- History ---------------------------------------------------------- */

/* Forgets the loaded history and its paging state (another chat, Clear). */
void oc_ct_reset_history(oc_chat_transcript *ct);
/*
 * The newest page (UTF-8 text) replaces the tail it covers. A page that
 * did not connect (OC_HISTORY_RESET) starts a new conversation: the paging
 * failure, the memory block and the PAGED= proof start over.
 */
oc_history_result oc_ct_set_tail(oc_chat_transcript *ct, const oc_chat_history_page *page,
    const char *text);
/* An older page above the history; 0 (and paging stops) when it could not
 * be stored. */
int oc_ct_prepend(oc_chat_transcript *ct, const oc_chat_history_page *page, const char *text);
/* The history is now what the chat holds: the live entry is gone and the
 * local entries become empty, or "No messages yet" for an empty chat. */
void oc_ct_settle_local(oc_chat_transcript *ct);
/*
 * A tail merge changed nothing that is shown: the merge succeeded without
 * a reset, no live entry is shown, and the item count and text size are
 * what they were before the merge.
 */
int oc_ct_tail_unchanged(const oc_chat_transcript *ct, oc_history_result result,
    size_t count_before, size_t bytes_before);
/* The whole conversation (two pages or more) is loaded and the PAGED=
 * proof was not written for it yet. */
int oc_ct_paged_complete(const oc_chat_transcript *ct);

/* --- Building the text ------------------------------------------------- */

/* MSG_ id of the header marker; 0 before any page arrived. */
unsigned long oc_ct_marker_id(const oc_chat_transcript *ct);
/* The marker text with its blank line ("" before any page arrived). */
const char *oc_ct_marker(oc_chat_transcript *ct);
/*
 * The open chat's QUEUED and HELD messages in FIFO order, each as
 * "<label>:\n<text>\n\n" in the Amiga charset ("?" for text that cannot be
 * converted). malloc'd; NULL when there are none or memory is short (which
 * only hides them).
 */
char *oc_ct_pending_block(const oc_chat_outbox *outbox, const char *session_key);
/* marker + history + local + pending, malloc'd; NULL when memory is short. */
char *oc_ct_contents(oc_chat_transcript *ct, const oc_chat_outbox *outbox, const char *session_key);

#endif
