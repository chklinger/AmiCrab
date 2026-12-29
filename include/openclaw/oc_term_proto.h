#ifndef OPENCLAW_OC_TERM_PROTO_H
#define OPENCLAW_OC_TERM_PROTO_H

#include <stddef.h>

#include "openclaw/oc_json.h"

/*
 * The Gateway's operator terminal on the wire (1.0.17), as the installed
 * Gateway (2026.12) defines it:
 *
 *   terminal.open   {agentId?, cols, rows}  -> {sessionId, agentId, shell, cwd, confined}
 *   terminal.input  {sessionId, data}       -> {ok}
 *   terminal.resize {sessionId, cols, rows} -> {ok}
 *   terminal.close  {sessionId}             -> {ok}
 *   events terminal.data {sessionId, seq, data} and
 *          terminal.exit {sessionId, exitCode?, signal?, reason?, error?}
 *
 * terminal.open starts a connection-owned PTY on the Gateway host (never
 * on a node) in the workspace of its owner agent. Without agentId the
 * Gateway takes its default agent: the only one, or the one its config
 * marks as default; with several agents and no default it refuses
 * ("Multiple agents are configured, but this operation has no explicit
 * owner", AGENT_SELECTION_REQUIRED). Since 1.0.18 the terminal names the
 * agent of the chat it was opened from (oc_term_agent_of_session), so
 * neither refusal nor a different default agent can happen to it; only a
 * chat key without an agent ("main", old "amiga-..." keys) still leaves
 * the choice to the Gateway. sessionKey is never sent: it would tie the
 * PTY to that session's lifecycle. Every terminal method needs
 * operator.admin; gateway.terminal.enabled (on by default) can refuse
 * them all.
 *
 * The chat connects with operator.read and operator.write only. For the
 * terminal the paired device asks the Gateway owner for the broader
 * scope set with the normal live upgrade of a paired device:
 *
 *   device.scopes.requestUpgrade {scopes}  -> {requestId}
 *   device.scopes.waitUpgrade {requestId}  -> {status: approved, deviceToken, scopes}
 *                                            | {status: rejected | expired}
 *
 * Builders write one complete request into a caller buffer and return
 * its length (0 when it does not fit or an argument is bad). Decoders
 * never tokenise a whole hello-ok (oc_term_hello uses the token-free
 * member lookup) and decode the data of a terminal.data event in place.
 * Plain C, host-tested (tests/test_term_proto.c).
 */

#define OC_TERM_ID_CAPACITY 24U
#define OC_TERM_SESSION_ID_CAPACITY 128U
#define OC_TERM_REQUEST_ID_CAPACITY 128U
#define OC_TERM_TOKEN_CAPACITY 256U
#define OC_TERM_TEXT_CAPACITY 240U
#define OC_TERM_CODE_CAPACITY 48U
/* An agent id (at most 64 characters) and its NUL. */
#define OC_TERM_AGENT_CAPACITY 65U

/* The scope sets of the two connections (CSV for the signed device
 * payload, JSON for the connect request: the same order). */
#define OC_TERM_SCOPES_CSV "operator.read,operator.write,operator.admin"
#define OC_TERM_SCOPES_JSON "[\"operator.read\",\"operator.write\",\"operator.admin\"]"

/* agent_id NULL or "" leaves the owner to the Gateway; anything else must
 * be a valid agent id (oc_term_agent_id_valid) and is sent as agentId. */
size_t oc_term_build_open(char *output, size_t capacity, const char *id, const char *agent_id,
    unsigned int cols, unsigned int rows);

/* The Gateway's strict agent id rule: [a-z0-9][a-z0-9_-]{0,63}, any case. */
int oc_term_agent_id_valid(const char *agent_id);

typedef enum oc_term_agent_result {
    /* The key names no agent ("main", "amiga-...", "global"). */
    OC_TERM_AGENT_NONE = 0,
    /* agent_id holds the key's agent, lower case. */
    OC_TERM_AGENT_FOUND = 1,
    /* "agent:..." whose agent part the Gateway would not take as it is
     * (empty, too long, other characters) or an unusable call. */
    OC_TERM_AGENT_INVALID = 2
} oc_term_agent_result;

/*
 * The owner agent of a chat session key, read the way the Gateway reads
 * it (parseAgentSessionKey): "agent:<id>:<rest>", prefix in any case,
 * spaces around the id trimmed, rest not empty and not starting with ':'.
 * capacity must be at least OC_TERM_AGENT_CAPACITY. Never guesses: a key
 * without an agent gives NONE, a malformed agent part INVALID.
 */
oc_term_agent_result oc_term_agent_of_session(const char *session_key, char *agent_id, size_t capacity);
/* data: UTF-8 bytes (control characters are escaped, invalid sequences
 * become U+FFFD). */
size_t oc_term_build_input(char *output, size_t capacity, const char *id, const char *session_id,
    const unsigned char *data, size_t length);
size_t oc_term_build_resize(char *output, size_t capacity, const char *id, const char *session_id,
    unsigned int cols, unsigned int rows);
size_t oc_term_build_close(char *output, size_t capacity, const char *id, const char *session_id);
size_t oc_term_build_scope_request(char *output, size_t capacity, const char *id);
size_t oc_term_build_scope_wait(char *output, size_t capacity, const char *id, const char *request_id);

typedef enum oc_term_frame_kind {
    OC_TERM_FRAME_OTHER = 0,
    OC_TERM_FRAME_RESPONSE = 1,
    OC_TERM_FRAME_DATA = 2,
    OC_TERM_FRAME_EXIT = 3
} oc_term_frame_kind;

typedef struct oc_term_frame {
    oc_term_frame_kind kind;
    char id[OC_TERM_ID_CAPACITY];
    /* Response: ok flag of the frame. */
    int ok;
    char event[48];
    char session_id[OC_TERM_SESSION_ID_CAPACITY];
    /* DATA: decoded UTF-8 bytes, in place inside the message. */
    size_t data_start;
    size_t data_length;
    /* EXIT */
    long exit_code;
    int has_exit_code;
    char reason[24];
    /* Response payload members (whichever are present). */
    int has_payload_ok;
    int payload_ok;
    char request_id[OC_TERM_REQUEST_ID_CAPACITY];
    char status[24];
    char device_token[OC_TERM_TOKEN_CAPACITY];
    int has_device_token;
    int scopes_admin;
    char shell[96];
    /* The owner agent the Gateway reports for an opened PTY. */
    char agent_id[OC_TERM_AGENT_CAPACITY];
    /* Error (response ok false) or exit error, UTF-8. */
    char error_code[OC_TERM_CODE_CAPACITY];
    char detail_code[OC_TERM_CODE_CAPACITY];
    char error_message[OC_TERM_TEXT_CAPACITY];
} oc_term_frame;

/*
 * Decodes one Gateway frame. message is modified (a terminal.data string
 * is decoded where it stands). Returns 0 for a frame that is not valid
 * JSON or has more tokens than token_capacity (large frames of other
 * kinds: OC_TERM_FRAME_OTHER is not reported for those).
 */
int oc_term_decode(char *message, size_t length, oc_json_token *tokens, unsigned int token_capacity,
    oc_term_frame *frame);

/* What hello-ok says (the response to connect, id given). */
typedef struct oc_term_hello {
    int ok;
    int scopes_admin;
    int has_terminal;
    int has_upgrade;
    char error_code[OC_TERM_CODE_CAPACITY];
    char detail_code[OC_TERM_CODE_CAPACITY];
    char error_message[OC_TERM_TEXT_CAPACITY];
} oc_term_hello;

/* Analyses the connect response without tokenising it as a whole.
 * Returns 0 when it is not the response to request_id. */
int oc_term_hello_decode(const char *message, size_t length, const char *request_id,
    oc_json_token *tokens, unsigned int token_capacity, oc_term_hello *hello);

/*
 * Decodes a JSON string body (between the quotes, escapes as written) in
 * place to UTF-8 and returns the decoded length; lone surrogates become
 * U+FFFD. The output never exceeds the input.
 */
size_t oc_term_json_unescape(char *text, size_t length);

/* UTF-8 text (a Gateway message) as printable Latin-1 for the window,
 * control characters dropped, NUL terminated; returns the length. */
size_t oc_term_text_for_display(const char *utf8, char *output, size_t capacity);

#endif
