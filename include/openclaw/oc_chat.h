#ifndef OPENCLAW_OC_CHAT_H
#define OPENCLAW_OC_CHAT_H

#include <stddef.h>

#include "openclaw/oc_gateway.h"
#include "openclaw/oc_json.h"

#define OC_CHAT_ID_CAPACITY 96U
#define OC_CHAT_SESSION_CAPACITY 192U
/* Text larger than this is cut on a UTF-8 boundary and flagged, never dropped. */
#define OC_CHAT_TEXT_CAPACITY 32768U
#define OC_CHAT_ERROR_CAPACITY 512U
#define OC_CHAT_ITEM_CAPACITY 128U
#define OC_CHAT_SESSION_LABEL_CAPACITY 64U
#define OC_CHAT_SESSION_CATEGORY_CAPACITY 48U
/* sessionId and lifecycleRevision (UUIDs on current Gateways); a longer
 * value is dropped, which leaves the row without a lifecycle identity. */
#define OC_CHAT_SESSION_ID_CAPACITY 64U

/* oc_chat_session_entry.flags */
#define OC_CHAT_SESSION_PINNED 1U
/* spawnedBy is present: the row belongs under its spawning parent. */
#define OC_CHAT_SESSION_SPAWNED 2U
/* kind "group": a channel group conversation. */
#define OC_CHAT_SESSION_GROUP_KIND 4U
/* worktree, repository, or execNode is present (macOS "Coding" zone). */
#define OC_CHAT_SESSION_CODING 8U
/* createdVia "operator": an operator root never nests under a main session. */
#define OC_CHAT_SESSION_OPERATOR 16U
/* label/displayName/derivedTitle was present and differs from the key. */
#define OC_CHAT_SESSION_TITLED 32U
/* parent comes from another row's childSessions list, not from this row. */
#define OC_CHAT_SESSION_LISTED_CHILD 64U
/* archived:true (rows of an archived sessions.list). */
#define OC_CHAT_SESSION_ARCHIVED 128U
/* status queued/running, or hasActiveRun/hasActiveSubagentRun true: the
 * Gateway refuses to archive it ("still active"). */
#define OC_CHAT_SESSION_ACTIVE 256U
/* isMain:true, the agent's reserved main session. */
#define OC_CHAT_SESSION_MAIN 512U
/* hasActiveRun:true with status "running": the Gateway's live run owner
 * reports a run of this chat itself executing now (not queued, not only a
 * subagent, not a persisted status without owner). The sidebar activity
 * symbol trusts only this roster fact (oc_chat_activity.h). */
#define OC_CHAT_SESSION_RUNNING 1024U
/* The Gateway says no run of this chat is active: hasActiveRun:false, or
 * no hasActiveRun and a status other than running/queued. A queued row or
 * a persisted "running" without live owner is neither RUNNING nor IDLE. */
#define OC_CHAT_SESSION_IDLE 2048U
/* The title is a saved name, label or displayName (an explicit rename or
 * the Gateway's automatic title), not only the derivedTitle preview of the
 * first message. The Gateway never replaces a saved name automatically. */
#define OC_CHAT_SESSION_NAMED 4096U

typedef enum oc_chat_state {
    OC_CHAT_STATE_UNKNOWN = 0,
    OC_CHAT_STATE_STATUS = 1,
    OC_CHAT_STATE_DELTA = 2,
    OC_CHAT_STATE_FINAL = 3,
    OC_CHAT_STATE_ABORTED = 4,
    OC_CHAT_STATE_ERROR = 5
} oc_chat_state;

typedef struct oc_chat_event {
    char run_id[OC_CHAT_ID_CAPACITY];
    char session_key[OC_CHAT_SESSION_CAPACITY];
    oc_chat_state state;
    unsigned long sequence;
    int replace;
    int truncated;
    char text[OC_CHAT_TEXT_CAPACITY];
    char error[OC_CHAT_ERROR_CAPACITY];
} oc_chat_event;

/* A current Gateway commentary/answer-candidate item. These live updates are
 * published as `agent` events, independently of the terminal `chat` event. */
typedef struct oc_chat_progress_event {
    char run_id[OC_CHAT_ID_CAPACITY];
    char session_key[OC_CHAT_SESSION_CAPACITY];
    char item_id[OC_CHAT_ITEM_CAPACITY];
    unsigned long sequence;
    int truncated;
    char text[OC_CHAT_TEXT_CAPACITY];
} oc_chat_progress_event;

typedef struct oc_chat_session_entry {
    char key[OC_CHAT_SESSION_CAPACITY];
    char label[OC_CHAT_SESSION_LABEL_CAPACITY];
    /* parentSessionKey, else spawnedBy; empty for a root. */
    char parent[OC_CHAT_SESSION_CAPACITY];
    char category[OC_CHAT_SESSION_CATEGORY_CAPACITY];
    unsigned int flags;
    /* sessionId and lifecycleRevision: the incarnation a lifecycle change
     * (archive, restore) must name; "" when the Gateway sent none. */
    char session_id[OC_CHAT_SESSION_ID_CAPACITY];
    char lifecycle[OC_CHAT_SESSION_ID_CAPACITY];
    /* childSessions entries that are not subagent runs (capped). The
     * Gateway lists only children of the requested archive state. */
    unsigned int child_count;
} oc_chat_session_entry;

oc_result oc_build_chat_history_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    unsigned int limit,
    unsigned int max_bytes);

/*
 * Paged chat.history. offset 0 asks for the newest page; a Gateway
 * nextOffset asks for the next older page (the Gateway counts it back from
 * the newest message by __openclaw.seq).
 */
oc_result oc_build_chat_history_page_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    unsigned int limit,
    unsigned int max_bytes,
    unsigned long offset);

/*
 * First page bound. Measured on the real tool-heavy agent:main:main session
 * (Gateway 2026.10.3): 30 consecutive 32 KiB pages needed at most 2475 JSON
 * tokens (about 45 KB on the wire), a third of the 8192-token workspace.
 */
#define OC_CHAT_HISTORY_PAGE_BYTES 32768U
/* Room for the localized "message skipped" placeholder of a history page. */
#define OC_CHAT_PLACEHOLDER_CAPACITY 640U
/* Smallest byte bound tried before falling back to a single message. */
#define OC_CHAT_HISTORY_MIN_PAGE_BYTES 4096U
#define OC_CHAT_HISTORY_PAGE_ENTRIES 200U

/* One displayable message inside a decoded page's text buffer. */
typedef struct oc_chat_history_entry {
    /* __openclaw.seq; 0 when the Gateway sent none (or for a placeholder). */
    unsigned long seq;
    size_t offset;
    size_t length;
} oc_chat_history_entry;

typedef struct oc_chat_history_page {
    oc_chat_history_entry entries[OC_CHAT_HISTORY_PAGE_ENTRIES];
    unsigned int count;
    /* Every message in the page, including hidden tool entries. */
    unsigned int messages;
    int has_more;
    unsigned long next_offset;
    /* totalMessages, 0 when absent. */
    unsigned long total_messages;
    /* Seq range over every message in the page; 0 when unknown. */
    unsigned long oldest_seq;
    unsigned long newest_seq;
    /* A message had to be cut to fit the text buffer. */
    int truncated;
    /* Messages replaced by a visible placeholder. */
    unsigned int skipped;
} oc_chat_history_page;

/*
 * Decodes one successful chat.history page. Each displayable user/assistant
 * message becomes "<label>:\n<text>\n\n" in text, oldest first; entries
 * locate them. A text buffer of json_length + 1 bytes always suffices, since
 * a formatted message never exceeds its JSON encoding. next_offset falls back
 * to request_offset + messages when hasMore comes without nextOffset.
 * OC_BUFFER_TOO_SMALL means the token workspace or nesting limit overflowed.
 */
oc_result oc_chat_decode_history_page(
    const char *json,
    size_t json_length,
    const char *request_id,
    unsigned long request_offset,
    oc_json_token *tokens,
    unsigned int token_capacity,
    const char *user_label,
    const char *assistant_label,
    char *text,
    size_t text_capacity,
    oc_chat_history_page *page);

/* Byte and count bounds of one page request, shrunk after an overflow. */
typedef struct oc_chat_history_attempt {
    unsigned int max_bytes;
    unsigned int limit;
} oc_chat_history_attempt;

void oc_chat_history_attempt_start(oc_chat_history_attempt *attempt, unsigned int limit);

/*
 * After a page overflowed the token workspace or the message buffer: halves
 * the byte bound down to OC_CHAT_HISTORY_MIN_PAGE_BYTES, then asks for one
 * message. Returns 0 when even one message does not fit; the caller then
 * skips that message with oc_chat_history_placeholder_page.
 */
int oc_chat_history_attempt_shrink(oc_chat_history_attempt *attempt);

/* A page holding one visible placeholder for a message that cannot be shown. */
oc_result oc_chat_history_placeholder_page(
    char *text,
    size_t text_capacity,
    unsigned long request_offset,
    oc_chat_history_page *page);

oc_result oc_build_sessions_list_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit);

/*
 * sessions.create with the client-generated key. parent_session_key names
 * the parent of an intentional child (sidebar context menu); empty or NULL
 * omits parentSessionKey, which creates an independent root (sidebar +).
 */
oc_result oc_build_sessions_describe_request(char *output, size_t capacity,
    const char *request_id, const char *session_key);
oc_result oc_chat_decode_session_available(const char *json, size_t length,
    const char *request_id, oc_json_token *tokens, unsigned int capacity,
    const char *session_key, int *available);

oc_result oc_build_sessions_create_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *key,
    const char *parent_session_key);

/* Renames one chat like the macOS sidebar: sessions.patch with a label. */
oc_result oc_build_sessions_rename_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *label);

/*
 * The client key for a new thread, like the macOS generatedNewSessionKey:
 * "agent:<id>:ios-amiga-<32 hex>" with the agent of current_key, else bare
 * "ios-amiga-<32 hex>". random holds 16 bytes. "ios-" is the native chat
 * key the macOS/iOS app creates (OpenClawKit generatedNewSessionKey): the
 * Gateway gives such a chat an automatic title after its first message
 * (oc_chat_title.h). Chats made before 0.9.15 keep their "amiga-" keys.
 */
oc_result oc_chat_new_session_key(
    char *output,
    size_t output_capacity,
    const char *current_key,
    const unsigned char random[16]);

/*
 * Decodes a successful sessions.create response; copies payload.key (the
 * Gateway's canonical key, which the client adopts). OC_INVALID_ARGUMENT
 * for other frames or a missing/oversized key.
 */
oc_result oc_chat_decode_create_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    char *key,
    size_t key_capacity);

/* Validates an ok:true response envelope with an object payload. */
oc_result oc_chat_decode_success_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity);

oc_result oc_build_chat_abort_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *run_id);

oc_result oc_chat_decode_send_response(
    const char *json,
    size_t json_length,
    const char *request_id,
    char *run_id,
    size_t run_id_capacity);

/*
 * Session keys as the Gateway compares them: trimmed, case-insensitive, and
 * with the alias "main" standing for "agent:main:main". Events carry the
 * canonical key even when the client configured the alias.
 */
int oc_chat_session_keys_match(const char *left, const char *right);

/* Events of other runs and sessions are skipped; keys compare as above. */
oc_result oc_chat_decode_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_event *event);

oc_result oc_chat_decode_progress_event(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_chat_progress_event *event);

/*
 * Like the two decoders above, for every session: the worker routes events
 * of its own runs by session key + run id whichever chat is open, so a
 * reply in a background chat is never taken for the visible one's.
 */
oc_result oc_chat_decode_event_any(const char *json, size_t json_length, oc_chat_event *event);

/*
 * 1 for a decoded event that adds a visible reply to its chat: a terminal
 * "final" whose message carried display text. The Gateway omits message
 * for silent runs; deltas, aborts, errors, and empty finals are no reply
 * (see oc_chat_unread.h).
 */
int oc_chat_event_is_reply(const oc_chat_event *event);
oc_result oc_chat_decode_progress_event_any(
    const char *json,
    size_t json_length,
    oc_chat_progress_event *event);

/*
 * sessions.messages.subscribe for one session, as the Control UI uses it:
 * afterwards the connection also receives session.message events for every
 * transcript message, whichever client or channel caused it.
 */
oc_result oc_build_sessions_messages_subscribe_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key);

/* Ends that subscription, e.g. when the window switches to another session
 * on the same connection. */
oc_result oc_build_sessions_messages_unsubscribe_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key);

/*
 * The outer per-connection seq of an event frame, read without tokenizing
 * (1), or 0 for other frames. Lets a long-lived connection keep its gap
 * detection current for frames it does not otherwise decode.
 */
int oc_chat_event_sequence(const char *json, size_t json_length, unsigned long *sequence);

typedef enum oc_chat_signal_kind {
    /* Not about the session's transcript (another session, a request). */
    OC_CHAT_SIGNAL_NONE = 0,
    /* A transcript message was committed: session.message, or
     * sessions.changed with phase "message". */
    OC_CHAT_SIGNAL_MESSAGE = 1,
    /* A run of any client ended: chat final, aborted, or error. */
    OC_CHAT_SIGNAL_RUN_END = 2,
    /* Live output of a run: chat delta or agent item. */
    OC_CHAT_SIGNAL_LIVE = 3
} oc_chat_signal_kind;

typedef struct oc_chat_signal {
    oc_chat_signal_kind kind;
    /* The frame's outer per-connection event seq; a jump means lost events. */
    int has_sequence;
    unsigned long sequence;
    /* session.message: the committed message's seq, 0 when absent. */
    unsigned long message_seq;
    char run_id[OC_CHAT_ID_CAPACITY];
} oc_chat_signal;

/*
 * Classifies one Gateway event for expected_session_key, independently of
 * which client started the run. OC_OK for every event frame (kind NONE when
 * it does not concern the transcript), OC_INVALID_ARGUMENT for other frames,
 * OC_BUFFER_TOO_SMALL when a transcript event (session.message,
 * sessions.changed) or a frame of unknown layout did not fit the token
 * workspace; the caller then cannot rule out a missed message. Other events
 * (tick, health, presence, ...) are classified from the Gateway's frame
 * layout without parsing their payload; their outer seq still counts.
 */
oc_result oc_chat_decode_session_signal(
    const char *json,
    size_t json_length,
    const char *expected_session_key,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_signal *signal);

/*
 * Run activity of any chat and any client, for the sidebar activity symbol
 * (oc_chat_activity.h). The Gateway fans chat and agent events out to every
 * operator connection that did not opt into session-scoped events (this
 * client sends caps:[]):
 *
 *   ACTIVE  chat state "delta"; agent stream "lifecycle" phase "start";
 *           agent streams assistant, item, thinking, tool, plan.
 *   END     chat state "final", "aborted", or "error"; agent stream
 *           "lifecycle" phase "end".
 *   NONE    everything else, including lifecycle "error" (the Gateway may
 *           retry it; the terminal chat event follows when it is final),
 *           agent "error" frames (seq gaps), and frames without runId or
 *           sessionKey.
 *
 * OC_OK for every Gateway event frame, OC_INVALID_ARGUMENT for frames of
 * another layout, OC_BUFFER_TOO_SMALL when a chat or agent frame did not fit
 * the token workspace (its signal is unknown).
 */
typedef enum oc_chat_run_signal_kind {
    OC_CHAT_RUN_SIGNAL_NONE = 0,
    OC_CHAT_RUN_SIGNAL_ACTIVE = 1,
    OC_CHAT_RUN_SIGNAL_END = 2
} oc_chat_run_signal_kind;

typedef struct oc_chat_run_signal {
    oc_chat_run_signal_kind kind;
    /* 1 for a chat frame, 0 for an agent frame. */
    int chat_event;
    char session_key[OC_CHAT_SESSION_CAPACITY];
    char run_id[OC_CHAT_ID_CAPACITY];
} oc_chat_run_signal;

oc_result oc_chat_decode_run_signal(
    const char *json,
    size_t json_length,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_run_signal *signal);

/*
 * Decodes a successful chat.history response to request_id and writes the
 * newest user/assistant messages that fit into output, oldest first, as
 * "<label>:\n<text>\n\n". Tool results, custom entries, and non-text blocks
 * are skipped. *included counts written messages; *truncated reports dropped
 * older messages or a newest message cut to fit. The caller supplies the
 * token workspace because history responses are large.
 */
oc_result oc_chat_format_history(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    const char *user_label,
    const char *assistant_label,
    char *output,
    size_t output_capacity,
    unsigned int *included,
    int *truncated);

/*
 * Decodes a successful sessions.list response. Each entry carries the key to
 * pass back as sessionKey; the first of label, displayName, or derivedTitle
 * that differs from the key (as the macOS sidebar does), else the key, cut to
 * fit; the parent link (parentSessionKey, else spawnedBy); the category; and
 * the navigation flags above. Rows whose key does not fit are skipped; an
 * unfitting parent or category is dropped. A row's childSessions keys that
 * name another decoded row without its own parent link become that row's
 * parent (OC_CHAT_SESSION_LISTED_CHILD), as the macOS sidebar tree links
 * them; children outside the decoded roster are ignored.
 */
oc_result oc_chat_decode_sessions(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_session_entry *entries,
    unsigned int entry_capacity,
    unsigned int *count);

/* Paging facts of a sessions.list response (Gateway offset window). */
typedef struct oc_chat_sessions_page {
    int has_more;
    /* Offset for the next page; meaningful when has_more. */
    unsigned long next_offset;
    /* Rows matching the query on the Gateway; 0 when not reported. */
    unsigned long total;
} oc_chat_sessions_page;

/* Like oc_chat_decode_sessions, and fills page (hasMore, nextOffset,
 * totalCount; absent fields read as no more rows). */
oc_result oc_chat_decode_sessions_page(
    const char *json,
    size_t json_length,
    const char *request_id,
    oc_json_token *tokens,
    unsigned int token_capacity,
    oc_chat_session_entry *entries,
    unsigned int entry_capacity,
    unsigned int *count,
    oc_chat_sessions_page *page);

/* sessions.list for the rows from offset on; offset 0 is the first page
 * and yields exactly the request of oc_build_sessions_list_request. */
oc_result oc_build_sessions_list_page_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit,
    unsigned long offset);

/*
 * The same for one sidebar view: archived 0 is the active roster (byte-
 * identical to the page request above), 1 adds "archived":true, which lists
 * only archived sessions (Gateway SessionsListParams.archived).
 */
oc_result oc_build_sessions_list_view_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    unsigned int limit,
    unsigned long offset,
    int archived);

/*
 * sessions.patch that archives (archived 1) or restores (archived 0) one
 * session, as the Control UI does: never a deletion. The Gateway compares
 * expectedSessionId (required here), expectedLifecycleRevision (when known)
 * and expectedArchived (the opposite state) before it changes anything, so
 * a reset, replaced, or already changed session is refused instead of hit.
 * Only the named key changes: the Gateway does not cascade to children.
 */
oc_result oc_build_sessions_archive_request(
    char *output,
    size_t output_capacity,
    const char *request_id,
    const char *session_key,
    const char *session_id,
    const char *lifecycle,
    int archived);

/* OC_OK when json is an ok:false response to request_id; copies error.message. */
oc_result oc_chat_decode_response_error(
    const char *json,
    size_t json_length,
    const char *request_id,
    char *message,
    size_t message_capacity);

#endif
