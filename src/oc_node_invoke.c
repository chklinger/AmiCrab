#include <string.h>

#include "openclaw/oc_amiga_path.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_invoke.h"

#define OC_NI_JSON_MAX 12288U
/* The Gateway's forwarded system.run params (argv, plan, policy snapshot,
 * context fields) need well over the 48 tokens earlier versions allowed. */
#define OC_NI_TOKEN_CAPACITY 128U
#define OC_NI_JSON_DEPTH 8U

typedef struct oc_ni_command_name {
    const char *name;
    oc_ni_command command;
} oc_ni_command_name;

static const oc_ni_command_name oc_ni_command_names[] = {
    { "device.info", OC_NI_CMD_DEVICE_INFO },
    { "device.status", OC_NI_CMD_DEVICE_STATUS },
    { "fs.listDir", OC_NI_CMD_FS_LIST_DIR },
    { "fs.readFile", OC_NI_CMD_FS_READ_FILE },
    { "fs.writeFile", OC_NI_CMD_FS_WRITE_FILE },
    { "fs.mkdir", OC_NI_CMD_FS_MKDIR },
    { "fs.rename", OC_NI_CMD_FS_RENAME },
    { "fs.delete", OC_NI_CMD_FS_DELETE },
    { "system.which", OC_NI_CMD_SYSTEM_WHICH },
    { "system.run.prepare", OC_NI_CMD_SYSTEM_RUN_PREPARE },
    { "system.run", OC_NI_CMD_SYSTEM_RUN },
    { "screen.snapshot", OC_NI_CMD_SCREEN_SNAPSHOT },
    { "fs.hash", OC_NI_CMD_FS_HASH },
    { "app.update", OC_NI_CMD_APP_UPDATE }
};

static int oc_ni_command_is_mutating(oc_ni_command command)
{
    return command == OC_NI_CMD_FS_WRITE_FILE ||
        command == OC_NI_CMD_FS_MKDIR ||
        command == OC_NI_CMD_FS_RENAME ||
        command == OC_NI_CMD_FS_DELETE ||
        command == OC_NI_CMD_SYSTEM_RUN ||
        command == OC_NI_CMD_APP_UPDATE;
}

static int oc_ni_ascii_equal_nocase(const char *left, const char *right, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        unsigned char a;
        unsigned char b;
        a = (unsigned char)left[i];
        b = (unsigned char)right[i];
        if (a >= (unsigned char)'A' && a <= (unsigned char)'Z') a = (unsigned char)(a + ('a' - 'A'));
        if (b >= (unsigned char)'A' && b <= (unsigned char)'Z') b = (unsigned char)(b + ('a' - 'A'));
        if (a != b) return 0;
    }
    return 1;
}

static int oc_ni_safe_program(const char *command_line)
{
    static const char *allowed[] = {
        "list", "C:list", "version", "C:version",
        "SYS:Tools/TextEdit", "SYS:Tools/Calculator",
        "SYS:Utilities/Clock", "SYS:Utilities/More", "SYS:Utilities/MultiView"
    };
    size_t executable_length;
    size_t i;
    const char *cursor;
    if (command_line == NULL || command_line[0] == '\0') return 0;
    cursor = command_line;
    while (*cursor != '\0') {
        if (*cursor == ';' || *cursor == '|' || *cursor == '&' || *cursor == '>' ||
            *cursor == '<' || *cursor == '`' || *cursor == '$' || *cursor == '\n' ||
            *cursor == '\r') return 0;
        cursor++;
    }
    executable_length = 0U;
    while (command_line[executable_length] != '\0' &&
           command_line[executable_length] != ' ' && command_line[executable_length] != '\t')
        executable_length++;
    for (i = 0U; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        if (strlen(allowed[i]) == executable_length &&
            oc_ni_ascii_equal_nocase(command_line, allowed[i], executable_length)) return 1;
    }
    return 0;
}

static int oc_ni_command_needs_path(oc_ni_command command)
{
    return command == OC_NI_CMD_FS_LIST_DIR ||
        command == OC_NI_CMD_FS_READ_FILE ||
        command == OC_NI_CMD_FS_WRITE_FILE ||
        command == OC_NI_CMD_FS_MKDIR ||
        command == OC_NI_CMD_FS_RENAME ||
        command == OC_NI_CMD_FS_DELETE ||
        command == OC_NI_CMD_FS_HASH;
}

/* fs.writeFile at an offset > 0 appends to an existing file. */
static int oc_ni_is_append(const oc_ni_request *request)
{
    return request->command == OC_NI_CMD_FS_WRITE_FILE && request->has_offset && request->offset > 0UL;
}

/* The command line system.run executes: the approved plan's text if any. */
static const char *oc_ni_run_command_line(const oc_ni_request *request)
{
    return request->has_plan ? request->approval_plan_command_line : request->command_line;
}

static int oc_ni_command_needs_approval(const oc_ni_dispatcher *dispatcher, const oc_ni_request *request)
{
    /* TRUSTED: the owner accepted every command and mutation; prepare
     * reported ask:off, so the Gateway forwards no approval fields. */
    if (dispatcher->trust == OC_NI_TRUST_TRUSTED) return 0;
    /* What system.run.prepare reported as ask:off reaches the node without
     * approval fields: the Gateway forwards approved/approvalDecision only
     * for a real exec approval record. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN)
        return !oc_ni_safe_program(oc_ni_run_command_line(request));
    if (request->command == OC_NI_CMD_FS_DELETE) return 1;
    if (request->command == OC_NI_CMD_FS_RENAME) return 1;
    if (request->command == OC_NI_CMD_APP_UPDATE) return 1;
    if (request->command == OC_NI_CMD_FS_WRITE_FILE && (request->overwrite || oc_ni_is_append(request)))
        return 1;
    return 0;
}

static int oc_ni_is_null(const char *json, const oc_json_token *token)
{
    return token->type == OC_JSON_PRIMITIVE && oc_json_token_equals(json, token, "null");
}

static oc_ni_result oc_ni_copy_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    char *out,
    size_t out_capacity,
    int *found)
{
    unsigned int value;
    oc_json_result rc;
    *found = 0;
    rc = oc_json_object_get(json, tokens, token_count, object_index, key, &value);
    if (rc == OC_JSON_NOT_FOUND) return OC_NI_OK;
    if (rc != OC_JSON_OK) return OC_NI_PARSE_ERROR;
    /* The Gateway sends e.g. "approvalDecision":null; null means absent. */
    if (oc_ni_is_null(json, &tokens[value])) return OC_NI_OK;
    rc = oc_json_copy_string(json, &tokens[value], out, out_capacity);
    if (rc == OC_JSON_BUFFER_TOO_SMALL) return OC_NI_PARAMS_TOO_LARGE;
    if (rc != OC_JSON_OK) return OC_NI_WRONG_TYPE;
    *found = 1;
    return OC_NI_OK;
}

static oc_ni_result oc_ni_copy_ulong_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    unsigned long *out)
{
    unsigned int value;
    oc_json_result rc;
    rc = oc_json_object_get(json, tokens, token_count, object_index, key, &value);
    if (rc == OC_JSON_NOT_FOUND) return OC_NI_OK;
    if (rc != OC_JSON_OK) return OC_NI_PARSE_ERROR;
    if (oc_ni_is_null(json, &tokens[value])) return OC_NI_OK;
    if (oc_json_get_ulong(json, &tokens[value], out) != OC_JSON_OK) return OC_NI_WRONG_TYPE;
    return OC_NI_OK;
}

/* app.update params: {"version","files":[{"name","sha256","size"}],"restart","confirmSeconds"} */
static oc_ni_result oc_ni_parse_manifest(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int params,
    oc_update_manifest *manifest)
{
    unsigned int files;
    unsigned int child;
    unsigned int value;
    int found;
    oc_ni_result rc;
    manifest->restart = 1;
    manifest->confirm_seconds = 120UL;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "version",
        manifest->version, sizeof(manifest->version), &found);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "restart", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) manifest->restart = 1;
        else if (oc_json_token_equals(json, &tokens[value], "false")) manifest->restart = 0;
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "confirmSeconds", &manifest->confirm_seconds);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "files", &files) != OC_JSON_OK)
        return OC_NI_OK;
    if (tokens[files].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
    for (child = files + 1U; child < token_count && tokens[child].start < tokens[files].end; child++) {
        oc_update_file *file;
        if (tokens[child].parent != (int)files) continue;
        if (tokens[child].type != OC_JSON_OBJECT) return OC_NI_WRONG_TYPE;
        if (manifest->count >= OC_UPDATE_FILES_MAX) return OC_NI_PARAMS_TOO_LARGE;
        file = &manifest->files[manifest->count];
        rc = oc_ni_copy_field(json, tokens, token_count, child, "name", file->name, sizeof(file->name), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found) return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_field(json, tokens, token_count, child, "sha256", file->sha256, sizeof(file->sha256), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found) return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_ulong_field(json, tokens, token_count, child, "size", &file->size);
        if (rc != OC_NI_OK) return rc;
        manifest->count++;
    }
    return OC_NI_OK;
}

oc_ni_result oc_ni_parse_request(const char *json, size_t length, oc_ni_request *request)
{
    oc_json_token tokens[OC_NI_TOKEN_CAPACITY];
    oc_json_token param_tokens[OC_NI_TOKEN_CAPACITY];
    unsigned int token_count;
    unsigned int param_count;
    unsigned int value;
    unsigned int envelope;
    unsigned int params;
    char type_buffer[32];
    char command_buffer[32];
    char approval_buffer[16];
    char encoding_buffer[16];
    int found;
    oc_ni_result rc;
    size_t i;
    if (json == NULL || request == NULL) return OC_NI_INVALID_ARGUMENT;
    /* No early size limit: the envelope is parsed so that oversized params
     * are answered (PARAMS_TOO_LARGE) rather than silently dropped. */
    memset(request, 0, sizeof(*request));
    if (oc_json_parse(json, length, tokens, OC_NI_TOKEN_CAPACITY, OC_NI_JSON_DEPTH, &token_count) != OC_JSON_OK)
        return OC_NI_PARSE_ERROR;
    if (token_count == 0U || tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "type", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "event") != 0) return OC_NI_WRONG_TYPE;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "event", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "node.invoke.request") != 0) return OC_NI_WRONG_TYPE;
    if (oc_json_object_get(json, tokens, token_count, 0U, "payload", &envelope) != OC_JSON_OK ||
        tokens[envelope].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "id", request->id, sizeof(request->id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || request->id[0] == '\0') return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "nodeId", request->node_id, sizeof(request->node_id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || request->node_id[0] == '\0') return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "command", command_buffer, sizeof(command_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) return OC_NI_PARSE_ERROR;
    for (i = 0U; i < sizeof(oc_ni_command_names) / sizeof(oc_ni_command_names[0]); i++) {
        if (strcmp(command_buffer, oc_ni_command_names[i].name) == 0) {
            request->command = oc_ni_command_names[i].command;
            break;
        }
    }
    if (request->command == OC_NI_CMD_NONE) return OC_NI_UNSUPPORTED_COMMAND;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "idempotencyKey",
        request->idempotency_key, sizeof(request->idempotency_key), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, envelope, "timeoutMs", &request->timeout_ticks);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "paramsJSON",
        request->params_json, sizeof(request->params_json), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) return OC_NI_OK;
    if (oc_json_parse(request->params_json, strlen(request->params_json), param_tokens, OC_NI_TOKEN_CAPACITY,
            OC_NI_JSON_DEPTH, &param_count) != OC_JSON_OK || param_count == 0U ||
        param_tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    json = request->params_json;
    tokens[0] = param_tokens[0];
    memcpy(tokens, param_tokens, sizeof(param_tokens));
    token_count = param_count;
    params = 0U;

    rc = oc_ni_copy_field(json, tokens, token_count, params, "path", request->path, sizeof(request->path), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "toPath", request->to_path, sizeof(request->to_path), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "data", request->data, sizeof(request->data), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        request->data_present = 1;
        request->data_length = strlen(request->data);
    }
    if (!found) {
        size_t decoded_length;
        rc = oc_ni_copy_field(json, tokens, token_count, params, "dataBase64",
            request->data, sizeof(request->data), &found);
        if (rc != OC_NI_OK) return rc;
        if (found) {
            if (oc_base64_decode(request->data, strlen(request->data),
                    (unsigned char *)request->data, sizeof(request->data),
                    &decoded_length) != OC_BASE64_OK) return OC_NI_WRONG_TYPE;
            request->data_present = 1;
            request->binary_data = 1;
            request->data_length = decoded_length;
        }
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "encoding",
        encoding_buffer, sizeof(encoding_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(encoding_buffer, "base64") == 0) request->read_base64 = 1;
        else if (strcmp(encoding_buffer, "utf8") != 0 && strcmp(encoding_buffer, "text") != 0)
            return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "rawCommand",
        request->command_line, sizeof(request->command_line), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "commandLine",
            request->command_line, sizeof(request->command_line), &found);
        if (rc != OC_NI_OK) return rc;
    }
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "name",
            request->command_line, sizeof(request->command_line), &found);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "cwd",
        request->cwd, sizeof(request->cwd), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "agentId",
        request->agent_id, sizeof(request->agent_id), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "sessionKey",
        request->session_key, sizeof(request->session_key), &found);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "command", &value) == OC_JSON_OK) {
        size_t span;
        unsigned int child;
        if (tokens[value].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
        span = (size_t)(tokens[value].end - tokens[value].start);
        if (span == 0U || span >= sizeof(request->command_argv_json)) return OC_NI_PARAMS_TOO_LARGE;
        for (child = value + 1U; child < token_count &&
                tokens[child].start < tokens[value].end; child++) {
            if (tokens[child].parent == (int)value && tokens[child].type != OC_JSON_STRING)
                return OC_NI_WRONG_TYPE;
        }
        memcpy(request->command_argv_json, json + tokens[value].start, span);
        request->command_argv_json[span] = '\0';
    }
    if (oc_json_object_get(json, tokens, token_count, params, "bins", &value) == OC_JSON_OK) {
        unsigned int child;
        if (tokens[value].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
        for (child = value + 1U; child < token_count && tokens[child].start < tokens[value].end; child++) {
            if (tokens[child].parent == (int)value) {
                if (request->bin_count >= OC_NI_WHICH_MAX) return OC_NI_PARAMS_TOO_LARGE;
                if (tokens[child].type != OC_JSON_STRING) return OC_NI_WRONG_TYPE;
                if (oc_json_copy_string(json, &tokens[child], request->bins[request->bin_count],
                        OC_NI_BIN_MAX) != OC_JSON_OK) return OC_NI_PARAMS_TOO_LARGE;
                request->bin_count++;
            }
        }
    }
    if (oc_json_object_get(json, tokens, token_count, params, "systemRunPlan", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (tokens[value].type != OC_JSON_OBJECT) return OC_NI_WRONG_TYPE;
        rc = oc_ni_copy_field(json, tokens, token_count, value, "commandText",
            request->approval_plan_command_line, sizeof(request->approval_plan_command_line), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found || request->approval_plan_command_line[0] == '\0') return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_field(json, tokens, token_count, value, "commandPreview",
            request->approval_plan_preview, sizeof(request->approval_plan_preview), &found);
        if (rc != OC_NI_OK) return rc;
        request->has_plan = 1;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "approvalSource",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        /* Set by the Gateway only after it consumed a matching approval record. */
        if (strcmp(approval_buffer, "auto-review") == 0 || strcmp(approval_buffer, "ask-fallback") == 0)
            request->gateway_authorized = 1;
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "idempotencyKey",
        request->idempotency_key, sizeof(request->idempotency_key), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "runId",
            request->idempotency_key, sizeof(request->idempotency_key), &found);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "prepareToken",
        request->prepare_token, sizeof(request->prepare_token), &found);
    if (rc != OC_NI_OK) return rc;

    rc = oc_ni_copy_field(json, tokens, token_count, params, "approval",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(approval_buffer, "approved") == 0) request->approval = OC_NI_APPROVAL_APPROVED;
        else if (strcmp(approval_buffer, "denied") == 0) request->approval = OC_NI_APPROVAL_DENIED;
        else return OC_NI_WRONG_TYPE;
    }

    if (oc_json_object_get(json, tokens, token_count, params, "approved", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) request->approval = OC_NI_APPROVAL_APPROVED;
        else if (oc_json_token_equals(json, &tokens[value], "false")) request->approval = OC_NI_APPROVAL_DENIED;
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "approvalDecision",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(approval_buffer, "allow") == 0 || strcmp(approval_buffer, "allow-once") == 0 ||
            strcmp(approval_buffer, "allow-always") == 0) request->approval = OC_NI_APPROVAL_APPROVED;
        else if (strcmp(approval_buffer, "deny") == 0) request->approval = OC_NI_APPROVAL_DENIED;
        else return OC_NI_WRONG_TYPE;
    }

    if (oc_json_object_get(json, tokens, token_count, params, "overwrite", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) request->overwrite = 1;
        else if (oc_json_token_equals(json, &tokens[value], "false")) request->overwrite = 0;
        else return OC_NI_WRONG_TYPE;
    }
    if (oc_json_object_get(json, tokens, token_count, params, "offset", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_get_ulong(json, &tokens[value], &request->offset) != OC_JSON_OK) return OC_NI_WRONG_TYPE;
        request->has_offset = 1;
    }
    if (request->command == OC_NI_CMD_APP_UPDATE) {
        rc = oc_ni_parse_manifest(json, tokens, token_count, params, &request->update);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxOutputBytes", &request->max_output_bytes);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxWidth", &request->max_width);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxHeight", &request->max_height);
    if (rc != OC_NI_OK) return rc;
    if (request->timeout_ticks == 0UL) {
        rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "timeoutTicks", &request->timeout_ticks);
        if (rc != OC_NI_OK) return rc;
    }
    return OC_NI_OK;
}

oc_ni_result oc_ni_parse_cancel(const char *json, size_t length, char *id, size_t id_capacity)
{
    oc_json_token tokens[OC_NI_TOKEN_CAPACITY];
    unsigned int token_count;
    unsigned int payload;
    char type_buffer[32];
    int found;
    oc_ni_result rc;
    if (json == NULL || id == NULL || id_capacity == 0U) return OC_NI_INVALID_ARGUMENT;
    if (length > OC_NI_JSON_MAX) return OC_NI_PARAMS_TOO_LARGE;
    if (oc_json_parse(json, length, tokens, OC_NI_TOKEN_CAPACITY, OC_NI_JSON_DEPTH, &token_count) != OC_JSON_OK)
        return OC_NI_PARSE_ERROR;
    if (token_count == 0U || tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "type", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "event") != 0) return OC_NI_WRONG_TYPE;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "event", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "node.invoke.cancel") != 0) return OC_NI_WRONG_TYPE;
    if (oc_json_object_get(json, tokens, token_count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, payload, "invokeId", id, id_capacity, &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || id[0] == '\0') return OC_NI_PARSE_ERROR;
    return OC_NI_OK;
}

void oc_ni_dispatcher_init(oc_ni_dispatcher *dispatcher, const oc_ni_platform *platform)
{
    if (dispatcher == NULL) return;
    memset(dispatcher, 0, sizeof(*dispatcher));
    dispatcher->platform = platform;
    dispatcher->next_wire_request_id = 1UL;
}

void oc_ni_dispatcher_set_now(oc_ni_dispatcher *dispatcher, unsigned long now)
{
    if (dispatcher == NULL) return;
    dispatcher->now = now;
}

void oc_ni_dispatcher_set_trust(oc_ni_dispatcher *dispatcher, oc_ni_trust trust)
{
    if (dispatcher == NULL) return;
    dispatcher->trust = trust == OC_NI_TRUST_TRUSTED ? OC_NI_TRUST_TRUSTED : OC_NI_TRUST_SAFE;
}

int oc_ni_take_audit(oc_ni_dispatcher *dispatcher, char *out, size_t capacity)
{
    if (dispatcher == NULL || out == NULL || capacity == 0U || !dispatcher->audit_pending) return 0;
    strncpy(out, dispatcher->audit, capacity - 1U);
    out[capacity - 1U] = '\0';
    dispatcher->audit_pending = 0;
    dispatcher->audit[0] = '\0';
    return 1;
}

static oc_ni_invocation *oc_ni_find_active(oc_ni_dispatcher *dispatcher, const char *id)
{
    unsigned int i;
    for (i = 0U; i < OC_NI_SLOTS; i++) {
        oc_ni_invocation *slot;
        slot = &dispatcher->slots[i];
        if (slot->in_use && strcmp(slot->id, id) == 0) return slot;
    }
    return NULL;
}

/* Records why a request was refused before it got a slot. */
static oc_ni_result oc_ni_reject(
    oc_ni_dispatcher *dispatcher,
    oc_ni_result reason,
    const char *what,
    const char *value)
{
    oc_buffer detail;
    oc_buffer_init(&detail, dispatcher->detail, sizeof(dispatcher->detail));
    oc_buffer_append_text(&detail, reason == OC_NI_MISSING_PARAM ? "missing parameter " : "rejected ");
    oc_buffer_append_text(&detail, what);
    if (value != NULL) {
        oc_buffer_append_text(&detail, " '");
        oc_buffer_append_text(&detail, value);
        oc_buffer_append_text(&detail, "' (absolute AmigaDOS path required, no / or . parts)");
    }
    if (!oc_buffer_finish(&detail)) dispatcher->detail[0] = '\0';
    return reason;
}

oc_ni_result oc_ni_begin(oc_ni_dispatcher *dispatcher, const oc_ni_request *request)
{
    oc_ni_invocation *slot;
    oc_ni_invocation *existing;
    unsigned int i;
    if (dispatcher == NULL || request == NULL) return OC_NI_INVALID_ARGUMENT;
    if (request->id[0] == '\0' || request->node_id[0] == '\0' ||
        request->command == OC_NI_CMD_NONE) return OC_NI_INVALID_ARGUMENT;
    dispatcher->detail[0] = '\0';

    if (oc_ni_command_needs_path(request->command)) {
        if (request->path[0] == '\0') return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "path", NULL);
        if (oc_amiga_path_validate(request->path) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "path", request->path);
    }
    if (request->command == OC_NI_CMD_FS_RENAME) {
        if (request->to_path[0] == '\0') return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "toPath", NULL);
        if (oc_amiga_path_validate(request->to_path) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "toPath", request->to_path);
    }
    if ((request->command == OC_NI_CMD_FS_WRITE_FILE || request->command == OC_NI_CMD_FS_MKDIR ||
         request->command == OC_NI_CMD_FS_RENAME || request->command == OC_NI_CMD_FS_DELETE) &&
        oc_amiga_path_is_volume_root(request->path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "path (a volume root cannot be changed)", NULL);
    if (request->command == OC_NI_CMD_FS_RENAME && oc_amiga_path_is_volume_root(request->to_path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "toPath (a volume root cannot be changed)", NULL);
    if (request->command == OC_NI_CMD_FS_WRITE_FILE && !request->data_present)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "data or dataBase64", NULL);
    if (request->command == OC_NI_CMD_APP_UPDATE && request->update.count == 0U)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "files", NULL);
    if (request->command == OC_NI_CMD_SYSTEM_WHICH && request->bin_count == 0U)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "bins", NULL);
    if ((request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE ||
         request->command == OC_NI_CMD_SYSTEM_RUN) && request->command_argv_json[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "command", NULL);
    if ((request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE ||
         (request->command == OC_NI_CMD_SYSTEM_RUN && !request->has_plan)) &&
        request->command_line[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "rawCommand", NULL);
    if (oc_ni_command_is_mutating(request->command) && request->idempotency_key[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "idempotencyKey", NULL);

    existing = oc_ni_find_active(dispatcher, request->id);
    if (existing != NULL && !existing->result_emitted) return OC_NI_DUPLICATE_ID;

    slot = NULL;
    for (i = 0U; i < OC_NI_SLOTS; i++) {
        if (!dispatcher->slots[i].in_use) { slot = &dispatcher->slots[i]; break; }
    }
    if (slot == NULL) {
        /* Reuse the oldest retired slot; keep running invocations intact. */
        for (i = 0U; i < OC_NI_SLOTS; i++) {
            if (dispatcher->slots[i].result_emitted) { slot = &dispatcher->slots[i]; break; }
        }
    }
    if (slot == NULL) return OC_NI_BUSY;
    memset(slot, 0, sizeof(*slot));
    slot->in_use = 1;
    strcpy(slot->id, request->id);
    strcpy(slot->node_id, request->node_id);
    slot->command = request->command;
    if (request->timeout_ticks > 0UL) {
        slot->has_deadline = 1;
        slot->deadline = dispatcher->now + request->timeout_ticks;
    }
    return OC_NI_OK;
}

oc_ni_result oc_ni_cancel(oc_ni_dispatcher *dispatcher, const char *id)
{
    oc_ni_invocation *slot;
    if (dispatcher == NULL || id == NULL || id[0] == '\0') return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    slot->cancelled = 1;
    return OC_NI_OK;
}

oc_ni_result oc_ni_emit_progress(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    unsigned int stage,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_buffer buffer;
    char chunk[32];
    oc_buffer chunk_buffer;
    if (dispatcher == NULL || id == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    slot->progress_sequence++;
    oc_buffer_init(&chunk_buffer, chunk, sizeof(chunk));
    oc_buffer_append_text(&chunk_buffer, "stage ");
    oc_buffer_append_ulong(&chunk_buffer, (unsigned long)stage);
    if (!oc_buffer_finish(&chunk_buffer)) return OC_NI_BUFFER_TOO_SMALL;
    oc_buffer_init(&buffer, out, out_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":\"amiga-");
    oc_buffer_append_ulong(&buffer, dispatcher->next_wire_request_id++);
    oc_buffer_append_text(&buffer, "\",\"method\":\"node.invoke.progress\",\"params\":{\"invokeId\":");
    oc_buffer_append_json_string(&buffer, slot->id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":");
    oc_buffer_append_json_string(&buffer, slot->node_id);
    oc_buffer_append_text(&buffer, ",\"seq\":");
    oc_buffer_append_ulong(&buffer, slot->progress_sequence);
    oc_buffer_append_text(&buffer, ",\"chunk\":");
    oc_buffer_append_json_string(&buffer, chunk);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) {
        slot->progress_sequence--;
        return OC_NI_BUFFER_TOO_SMALL;
    }
    *out_length = buffer.length;
    return OC_NI_OK;
}

/* Opening of every node.invoke.result request frame, up to the payload. */
static void oc_ni_begin_result(
    oc_ni_dispatcher *dispatcher,
    oc_buffer *buffer,
    const char *id,
    const char *node_id,
    int ok)
{
    oc_buffer_append_text(buffer, "{\"type\":\"req\",\"id\":\"amiga-");
    oc_buffer_append_ulong(buffer, dispatcher->next_wire_request_id++);
    oc_buffer_append_text(buffer, "\",\"method\":\"node.invoke.result\",\"params\":{\"id\":");
    oc_buffer_append_json_string(buffer, id);
    oc_buffer_append_text(buffer, ",\"nodeId\":");
    oc_buffer_append_json_string(buffer, node_id);
    oc_buffer_append_text(buffer, ok ? ",\"ok\":true" : ",\"ok\":false");
}

/* {"type":"req",...,"params":{"id","nodeId","ok":false,"error":{code,message}}} */
static int oc_ni_write_error_frame(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *node_id,
    const char *wire_code,
    const char *message,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, id, node_id, 0);
    oc_buffer_append_text(&buffer, ",\"error\":{\"code\":");
    oc_buffer_append_json_string(&buffer, wire_code);
    oc_buffer_append_text(&buffer, ",\"message\":");
    oc_buffer_append_json_string(&buffer, message[0] != '\0' ? message : wire_code);
    /* error, params, frame */
    oc_buffer_append_text(&buffer, "}}}");
    if (!oc_buffer_finish(&buffer)) {
        /* A long detail must not cost the answer: retry with the code only. */
        if (message[0] == '\0') return 0;
        return oc_ni_write_error_frame(dispatcher, id, node_id, wire_code, "",
            out, out_capacity, out_length);
    }
    *out_length = buffer.length;
    return 1;
}

static int oc_ni_write_error_result(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const char *wire_code,
    const char *message,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    if (!oc_ni_write_error_frame(dispatcher, slot->id, slot->node_id, wire_code, message,
            out, out_capacity, out_length)) return 0;
    slot->result_emitted = 1;
    return 1;
}

static const char *oc_ni_command_label(oc_ni_command command)
{
    size_t i;
    for (i = 0U; i < sizeof(oc_ni_command_names) / sizeof(oc_ni_command_names[0]); i++)
        if (oc_ni_command_names[i].command == command) return oc_ni_command_names[i].name;
    return "unknown";
}

/*
 * "system.run [TRUSTED] list RAM: -> exit 0", "fs.rename [SAFE] RAM:a ->
 * RAM:b: approval-required". Only commands that change something or run a
 * program are audited.
 */
static void oc_ni_audit(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    const char *outcome,
    int has_number,
    long number)
{
    oc_buffer buffer;
    if (!oc_ni_command_is_mutating(request->command)) return;
    oc_buffer_init(&buffer, dispatcher->audit, sizeof(dispatcher->audit));
    oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
    oc_buffer_append_text(&buffer, dispatcher->trust == OC_NI_TRUST_TRUSTED ? " [TRUSTED] " : " [SAFE] ");
    if (request->command == OC_NI_CMD_SYSTEM_RUN) {
        oc_buffer_append_text(&buffer, oc_ni_run_command_line(request));
    } else if (request->command == OC_NI_CMD_APP_UPDATE) {
        oc_buffer_append_text(&buffer, request->update.version);
        oc_buffer_append_text(&buffer, " (");
        oc_buffer_append_ulong(&buffer, (unsigned long)request->update.count);
        oc_buffer_append_text(&buffer, " files)");
    } else {
        oc_buffer_append_text(&buffer, request->path);
        if (request->to_path[0] != '\0') {
            oc_buffer_append_text(&buffer, " -> ");
            oc_buffer_append_text(&buffer, request->to_path);
        }
        if (request->command == OC_NI_CMD_FS_WRITE_FILE) {
            oc_buffer_append_text(&buffer, " +");
            oc_buffer_append_ulong(&buffer, (unsigned long)request->data_length);
            if (request->has_offset) {
                oc_buffer_append_text(&buffer, " @");
                oc_buffer_append_ulong(&buffer, request->offset);
            }
            if (request->overwrite) oc_buffer_append_text(&buffer, " overwrite");
        }
    }
    oc_buffer_append_text(&buffer, ": ");
    oc_buffer_append_text(&buffer, outcome);
    if (has_number) {
        oc_buffer_append_char(&buffer, ' ');
        if (number < 0L) {
            oc_buffer_append_char(&buffer, '-');
            oc_buffer_append_ulong(&buffer, (unsigned long)(-number));
        } else oc_buffer_append_ulong(&buffer, (unsigned long)number);
    }
    if (!oc_buffer_finish(&buffer)) dispatcher->audit[sizeof(dispatcher->audit) - 1U] = '\0';
    dispatcher->audit_pending = 1;
}

/*
 * Wire code for an AmigaDOS error (dos/dos.h ERROR_*): 205 object not found,
 * 218 device not mounted, 225 not a DOS disk -> NOT_FOUND; 203 object exists
 * -> ALREADY_EXISTS; 214/222/223/224 protected -> PERMISSION_DENIED; 202
 * object in use, 216 directory not empty, 219 seek error (an append whose
 * offset is not the file size) -> FAILED_PRECONDITION; 210/212
 * invalid name / wrong type -> INVALID_REQUEST; anything else UNAVAILABLE.
 */
static const char *oc_ni_platform_wire_code(int code)
{
    switch (code) {
    case 205: case 218: case 225: return "NOT_FOUND";
    case 203: return "ALREADY_EXISTS";
    case 214: case 222: case 223: case 224: return "PERMISSION_DENIED";
    case 202: case 216: case 219: return "FAILED_PRECONDITION";
    case 210: case 212: return "INVALID_REQUEST";
    default: return "UNAVAILABLE";
    }
}

/* "fs.delete RAM:x: IoErr 205: object not found" */
static int oc_ni_write_platform_error(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    int code,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    char text[96];
    char message[OC_NI_PATH_MAX * 2U + 160U];
    oc_buffer buffer;
    const oc_ni_platform *platform;
    platform = dispatcher->platform;
    text[0] = '\0';
    if (platform != NULL && platform->describe_error != NULL)
        platform->describe_error(platform->user, code, text, sizeof(text));
    text[sizeof(text) - 1U] = '\0';
    oc_buffer_init(&buffer, message, sizeof(message));
    oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
    if (request->path[0] != '\0') {
        oc_buffer_append_char(&buffer, ' ');
        oc_buffer_append_text(&buffer, request->path);
    }
    if (request->to_path[0] != '\0') {
        oc_buffer_append_text(&buffer, " -> ");
        oc_buffer_append_text(&buffer, request->to_path);
    }
    oc_buffer_append_text(&buffer, ": IoErr ");
    oc_buffer_append_ulong(&buffer, (unsigned long)(code < 0 ? -code : code));
    if (text[0] != '\0') {
        oc_buffer_append_text(&buffer, ": ");
        oc_buffer_append_text(&buffer, text);
    }
    if (!oc_buffer_finish(&buffer)) message[0] = '\0';
    return oc_ni_write_error_result(dispatcher, slot, oc_ni_platform_wire_code(code), message,
        out, out_capacity, out_length);
}

static int oc_ni_write_ok_result(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const char *payload,
    int truncated,
    int has_exit_code,
    long exit_code,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_buffer buffer;
    char payload_json[OC_BASE64_ENCODED_LENGTH(OC_NI_OUTPUT_MAX) + 256U];
    oc_buffer payload_buffer;
    oc_buffer_init(&payload_buffer, payload_json, sizeof(payload_json));
    if (has_exit_code) {
        oc_buffer_append_text(&payload_buffer, "{\"exitCode\":");
        if (exit_code < 0L) {
            oc_buffer_append_char(&payload_buffer, '-');
            oc_buffer_append_ulong(&payload_buffer, (unsigned long)(-exit_code));
        } else oc_buffer_append_ulong(&payload_buffer, (unsigned long)exit_code);
        oc_buffer_append_text(&payload_buffer, ",\"timedOut\":false,\"success\":");
        oc_buffer_append_text(&payload_buffer, exit_code == 0L ? "true" : "false");
        oc_buffer_append_text(&payload_buffer, ",\"stdout\":");
        oc_buffer_append_json_string(&payload_buffer, payload);
        oc_buffer_append_text(&payload_buffer, ",\"stderr\":\"\",\"truncated\":");
        oc_buffer_append_text(&payload_buffer, truncated ? "true" : "false");
        oc_buffer_append_char(&payload_buffer, '}');
    } else if ((payload[0] == '{' || payload[0] == '[') && strlen(payload) > 1U) {
        oc_buffer_append_text(&payload_buffer, payload);
    } else {
        oc_buffer_append_text(&payload_buffer, "{\"value\":");
        oc_buffer_append_json_string(&payload_buffer, payload);
        oc_buffer_append_text(&payload_buffer, ",\"truncated\":");
        oc_buffer_append_text(&payload_buffer, truncated ? "true" : "false");
        oc_buffer_append_char(&payload_buffer, '}');
    }
    if (!oc_buffer_finish(&payload_buffer)) return 0;
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, slot->id, slot->node_id, 1);
    oc_buffer_append_text(&buffer, ",\"payloadJSON\":");
    oc_buffer_append_json_string(&buffer, payload_json);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) return 0;
    *out_length = buffer.length;
    slot->result_emitted = 1;
    return 1;
}

static oc_ni_idempotency_entry *oc_ni_find_idempotency(
    oc_ni_dispatcher *dispatcher,
    const char *key,
    oc_ni_command command)
{
    unsigned int i;
    for (i = 0U; i < OC_NI_IDEMPOTENCY_MAX; i++) {
        oc_ni_idempotency_entry *entry;
        entry = &dispatcher->idempotency[i];
        if (entry->in_use && entry->command == command && strcmp(entry->key, key) == 0)
            return entry;
    }
    return NULL;
}

static void oc_ni_record_idempotency(
    oc_ni_dispatcher *dispatcher,
    const char *key,
    oc_ni_command command,
    int platform_code)
{
    oc_ni_idempotency_entry *entry;
    entry = &dispatcher->idempotency[dispatcher->idempotency_next];
    dispatcher->idempotency_next = (dispatcher->idempotency_next + 1U) % OC_NI_IDEMPOTENCY_MAX;
    entry->in_use = 1;
    strcpy(entry->key, key);
    entry->command = command;
    entry->platform_code = platform_code;
}

#define OC_NI_EMIT(written) ((written) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL)

/*
 * Decides whether a registered invocation may run. Returns 1 when it may;
 * otherwise writes the error result and stores the oc_ni_result in *rc.
 */
static int oc_ni_admit(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length,
    oc_ni_result *rc)
{
    if (slot->cancelled) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "ABORTED", "cancelled",
            out, out_capacity, out_length));
        return 0;
    }
    if (slot->has_deadline && dispatcher->now > slot->deadline) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "TIMEOUT", "timeout",
            out, out_capacity, out_length));
        return 0;
    }
    if (request->approval == OC_NI_APPROVAL_DENIED) {
        oc_ni_audit(dispatcher, request, "denied", 0, 0L);
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "PERMISSION_DENIED",
            "denied: the approval decision was deny", out, out_capacity, out_length));
        return 0;
    }
    if (oc_ni_command_needs_approval(dispatcher, request) && request->approval != OC_NI_APPROVAL_APPROVED &&
        !(request->command == OC_NI_CMD_SYSTEM_RUN && request->gateway_authorized)) {
        char message[160];
        oc_buffer buffer;
        oc_ni_audit(dispatcher, request, "approval-required", 0, 0L);
        oc_buffer_init(&buffer, message, sizeof(message));
        oc_buffer_append_text(&buffer, "approval-required: ");
        oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
        if (request->command == OC_NI_CMD_SYSTEM_RUN)
            oc_buffer_append_text(&buffer, " of this command needs an exec approval (use exec host=node)");
        else
            oc_buffer_append_text(&buffer, " needs \"approved\":true in its params");
        if (!oc_buffer_finish(&buffer)) message[0] = '\0';
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "PERMISSION_DENIED", message,
            out, out_capacity, out_length));
        return 0;
    }
    /* An approved plan binds the command: the raw command must be it. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN && request->has_plan &&
        request->command_line[0] != '\0' &&
        strcmp(request->command_line, request->approval_plan_command_line) != 0 &&
        strcmp(request->command_line, request->approval_plan_preview) != 0) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "INVALID_REQUEST",
            "approval-plan-mismatch: rawCommand differs from systemRunPlan.commandText",
            out, out_capacity, out_length));
        oc_ni_audit(dispatcher, request, "plan-mismatch", 0, 0L);
        return 0;
    }
    return 1;
}

static oc_ni_result oc_ni_execute_admitted(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    const oc_ni_platform *platform;
    size_t effective_cap;
    size_t raw_length;
    int truncated;
    int platform_code;
    long exit_code;
    int has_exit_code;
    platform = dispatcher->platform;
    if (oc_ni_command_is_mutating(request->command)) {
        const oc_ni_idempotency_entry *seen;
        seen = oc_ni_find_idempotency(dispatcher, request->idempotency_key, request->command);
        if (seen != NULL) {
            oc_ni_audit(dispatcher, request, "idempotent replay, not repeated", 0, 0L);
            if (seen->platform_code != 0)
                return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request,
                    seen->platform_code, out, out_capacity, out_length));
            return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, "idempotent-replay", 0, 0, 0L,
                out, out_capacity, out_length));
        }
    }

    effective_cap = OC_NI_OUTPUT_MAX;
    if (request->max_output_bytes > 0UL && request->max_output_bytes < (unsigned long)effective_cap)
        effective_cap = (size_t)request->max_output_bytes;
    raw_length = 0U;
    truncated = 0;
    platform_code = 0;
    exit_code = 0L;
    has_exit_code = 0;
    dispatcher->scratch[0] = '\0';

    switch (request->command) {
    case OC_NI_CMD_DEVICE_INFO:
        if (platform->device_info == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->device_info(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_DEVICE_STATUS:
        if (platform->device_status == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->device_status(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_FS_LIST_DIR:
        if (platform->fs_list_dir == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_list_dir(platform->user, request->path,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_FS_READ_FILE:
        if (platform->fs_read_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_read_file(platform->user, request->path,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_FS_WRITE_FILE:
        if (request->has_offset) {
            unsigned long new_size;
            if (oc_ni_is_append(request)) {
                if (platform->fs_append_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
                new_size = 0UL;
                platform_code = platform->fs_append_file(platform->user, request->path,
                    request->data, request->data_length, request->offset, &new_size);
            } else {
                if (platform->fs_write_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
                platform_code = platform->fs_write_file(platform->user, request->path,
                    request->data, request->data_length, request->overwrite);
                new_size = (unsigned long)request->data_length;
            }
            if (platform_code == 0) {
                /* Chunked uploads learn where the next chunk goes. */
                oc_buffer sized;
                oc_buffer_init(&sized, dispatcher->scratch, sizeof(dispatcher->scratch));
                oc_buffer_append_text(&sized, "{\"bytes\":");
                oc_buffer_append_ulong(&sized, (unsigned long)request->data_length);
                oc_buffer_append_text(&sized, ",\"size\":");
                oc_buffer_append_ulong(&sized, new_size);
                oc_buffer_append_char(&sized, '}');
                if (!oc_buffer_finish(&sized)) return OC_NI_BUFFER_TOO_SMALL;
                raw_length = sized.length;
            }
            break;
        }
        if (platform->fs_write_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_write_file(platform->user, request->path,
            request->data, request->data_length, request->overwrite);
        break;
    case OC_NI_CMD_FS_HASH: {
        char hex[OC_UPDATE_SHA256_HEX];
        unsigned long size;
        if (platform->fs_hash == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        hex[0] = '\0';
        size = 0UL;
        platform_code = platform->fs_hash(platform->user, request->path, hex, &size);
        if (platform_code == 0) {
            oc_buffer hashed;
            hex[OC_UPDATE_SHA256_HEX - 1U] = '\0';
            oc_buffer_init(&hashed, dispatcher->scratch, sizeof(dispatcher->scratch));
            oc_buffer_append_text(&hashed, "{\"path\":");
            oc_buffer_append_json_string(&hashed, request->path);
            oc_buffer_append_text(&hashed, ",\"algorithm\":\"sha256\",\"sha256\":");
            oc_buffer_append_json_string(&hashed, hex);
            oc_buffer_append_text(&hashed, ",\"bytes\":");
            oc_buffer_append_ulong(&hashed, size);
            oc_buffer_append_char(&hashed, '}');
            if (!oc_buffer_finish(&hashed)) return OC_NI_BUFFER_TOO_SMALL;
            raw_length = hashed.length;
        }
        break;
    }
    case OC_NI_CMD_APP_UPDATE: {
        char update_detail[OC_NI_AUDIT_MAX];
        int update_code;
        int outcome;
        oc_buffer report;
        const char *wire;
        if (platform->app_update == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        update_detail[0] = '\0';
        update_code = 0;
        outcome = platform->app_update(platform->user, &request->update,
            update_detail, sizeof(update_detail), &update_code);
        update_detail[sizeof(update_detail) - 1U] = '\0';
        oc_ni_record_idempotency(dispatcher, request->idempotency_key, request->command,
            outcome == OC_UPDATE_OK ? 0 : (update_code != 0 ? update_code : 1000 + outcome));
        if (outcome != OC_UPDATE_OK) {
            char message[OC_NI_AUDIT_MAX + 32U];
            oc_ni_audit(dispatcher, request, update_detail[0] != '\0' ? update_detail : "failed", 0, 0L);
            oc_buffer_init(&report, message, sizeof(message));
            oc_buffer_append_text(&report, "app.update: ");
            oc_buffer_append_text(&report, update_detail[0] != '\0' ? update_detail : "failed");
            if (!oc_buffer_finish(&report)) message[sizeof(message) - 1U] = '\0';
            wire = outcome == OC_UPDATE_INVALID_MANIFEST ? "INVALID_REQUEST" :
                outcome == OC_UPDATE_VERIFY_FAILED ? "FAILED_PRECONDITION" : "UNAVAILABLE";
            return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, wire, message,
                out, out_capacity, out_length));
        }
        oc_ni_audit(dispatcher, request, update_detail, 0, 0L);
        dispatcher->restart_requested = request->update.restart;
        oc_buffer_init(&report, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&report, "{\"version\":");
        oc_buffer_append_json_string(&report, request->update.version);
        oc_buffer_append_text(&report, ",\"files\":");
        oc_buffer_append_ulong(&report, (unsigned long)request->update.count);
        oc_buffer_append_text(&report, ",\"restart\":");
        oc_buffer_append_text(&report, request->update.restart ? "true" : "false");
        oc_buffer_append_text(&report, ",\"confirmSeconds\":");
        oc_buffer_append_ulong(&report, request->update.confirm_seconds);
        oc_buffer_append_text(&report, ",\"detail\":");
        oc_buffer_append_json_string(&report, update_detail);
        oc_buffer_append_char(&report, '}');
        if (!oc_buffer_finish(&report)) return OC_NI_BUFFER_TOO_SMALL;
        return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, 0, 0, 0L,
            out, out_capacity, out_length));
    }
    case OC_NI_CMD_FS_MKDIR:
        if (platform->fs_mkdir == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_mkdir(platform->user, request->path);
        break;
    case OC_NI_CMD_FS_RENAME:
        if (platform->fs_rename == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_rename(platform->user, request->path, request->to_path);
        break;
    case OC_NI_CMD_FS_DELETE:
        if (platform->fs_delete == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_delete(platform->user, request->path);
        break;
    case OC_NI_CMD_SYSTEM_WHICH:
        if (platform->system_which == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        {
            oc_buffer which_result;
            char candidate[OC_NI_PATH_MAX];
            size_t candidate_length;
            unsigned int bin_index;
            int first_bin;
            oc_buffer_init(&which_result, dispatcher->scratch, sizeof(dispatcher->scratch));
            oc_buffer_append_text(&which_result, "{\"bins\":{");
            first_bin = 1;
            for (bin_index = 0U; bin_index < request->bin_count; bin_index++) {
                candidate_length = 0U;
                platform_code = platform->system_which(platform->user, request->bins[bin_index],
                    candidate, sizeof(candidate), &candidate_length);
                if (platform_code != 0) {
                    platform_code = 0;
                    continue;
                }
                if (candidate_length >= sizeof(candidate)) return OC_NI_BUFFER_TOO_SMALL;
                candidate[candidate_length] = '\0';
                if (!first_bin) oc_buffer_append_char(&which_result, ',');
                oc_buffer_append_json_string(&which_result, request->bins[bin_index]);
                oc_buffer_append_char(&which_result, ':');
                oc_buffer_append_json_string(&which_result, candidate);
                first_bin = 0;
            }
            oc_buffer_append_text(&which_result, "}}");
            if (!oc_buffer_finish(&which_result)) return OC_NI_BUFFER_TOO_SMALL;
            raw_length = which_result.length;
        }
        break;
    case OC_NI_CMD_SYSTEM_RUN_PREPARE: {
        oc_buffer plan;
        int preapproved;
        preapproved = dispatcher->trust == OC_NI_TRUST_TRUSTED || oc_ni_safe_program(request->command_line);
        oc_buffer_init(&plan, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&plan, "{\"plan\":{\"argv\":");
        oc_buffer_append_text(&plan, request->command_argv_json);
        oc_buffer_append_text(&plan, ",\"cwd\":");
        if (request->cwd[0] != '\0') oc_buffer_append_json_string(&plan, request->cwd);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, ",\"commandText\":");
        oc_buffer_append_json_string(&plan, request->command_line);
        oc_buffer_append_text(&plan, ",\"commandPreview\":null,\"agentId\":");
        if (request->agent_id[0] != '\0') oc_buffer_append_json_string(&plan, request->agent_id);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, ",\"sessionKey\":");
        if (request->session_key[0] != '\0') oc_buffer_append_json_string(&plan, request->session_key);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, "},\"execPolicy\":{\"security\":\"full\",\"ask\":");
        oc_buffer_append_json_string(&plan, preapproved ? "off" : "always");
        oc_buffer_append_text(&plan, "},\"allowAlwaysCoverage\":{\"complete\":false,\"patterns\":[]}}");
        if (!oc_buffer_finish(&plan)) return OC_NI_BUFFER_TOO_SMALL;
        return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, 0, 0, 0L,
            out, out_capacity, out_length));
    }
    case OC_NI_CMD_SYSTEM_RUN:
        if (platform->system_run == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->system_run(platform->user, oc_ni_run_command_line(request),
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length, &exit_code);
        has_exit_code = 1;
        break;
    case OC_NI_CMD_SCREEN_SNAPSHOT:
        if (platform->screen_snapshot == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->screen_snapshot(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_NONE:
    default:
        return OC_NI_UNSUPPORTED_COMMAND;
    }

    if (oc_ni_command_is_mutating(request->command)) {
        oc_ni_record_idempotency(dispatcher, request->idempotency_key,
            request->command, platform_code);
        if (platform_code != 0) oc_ni_audit(dispatcher, request, "IoErr", 1, (long)platform_code);
        else if (has_exit_code) oc_ni_audit(dispatcher, request, "exit", 1, exit_code);
        else oc_ni_audit(dispatcher, request, "ok", 0, 0L);
    }

    if (platform_code != 0)
        return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request, platform_code,
            out, out_capacity, out_length));
    if (raw_length >= OC_NI_SCRATCH_MAX) raw_length = OC_NI_SCRATCH_MAX - 1U;
    if (raw_length > effective_cap) {
        raw_length = effective_cap;
        truncated = 1;
    }
    if (request->command == OC_NI_CMD_FS_READ_FILE && request->read_base64) {
        oc_buffer binary_result;
        if (oc_base64_encode((const unsigned char *)dispatcher->scratch, raw_length,
                dispatcher->encoded, sizeof(dispatcher->encoded)) != OC_BASE64_OK)
            return OC_NI_BUFFER_TOO_SMALL;
        oc_buffer_init(&binary_result, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&binary_result, "{\"encoding\":\"base64\",\"base64\":");
        oc_buffer_append_json_string(&binary_result, dispatcher->encoded);
        oc_buffer_append_text(&binary_result, ",\"bytes\":");
        oc_buffer_append_ulong(&binary_result, (unsigned long)raw_length);
        oc_buffer_append_text(&binary_result, ",\"truncated\":");
        oc_buffer_append_text(&binary_result, truncated ? "true" : "false");
        oc_buffer_append_char(&binary_result, '}');
        if (!oc_buffer_finish(&binary_result)) return OC_NI_BUFFER_TOO_SMALL;
        raw_length = binary_result.length;
    }
    dispatcher->scratch[raw_length] = '\0';
    return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, truncated,
        has_exit_code, exit_code, out, out_capacity, out_length));
}

static const char *oc_ni_result_text(oc_ni_result rc)
{
    switch (rc) {
    case OC_NI_PARSE_ERROR: return "malformed request or params JSON (or too many fields)";
    case OC_NI_WRONG_TYPE: return "a parameter has the wrong type or an unknown value";
    case OC_NI_UNSUPPORTED_COMMAND: return "command not supported by this node";
    case OC_NI_PARAMS_TOO_LARGE: return "params too large for this node";
    case OC_NI_MISSING_PARAM: return "missing parameter";
    case OC_NI_PATH_REJECTED: return "path rejected";
    case OC_NI_BUSY: return "node busy";
    case OC_NI_DUPLICATE_ID: return "duplicate invocation id";
    case OC_NI_BUFFER_TOO_SMALL: return "result too large for this node";
    default: return "internal error";
    }
}

static const char *oc_ni_result_wire_code(oc_ni_result rc)
{
    if (rc == OC_NI_BUSY || rc == OC_NI_BUFFER_TOO_SMALL || rc == OC_NI_INVALID_ARGUMENT)
        return "UNAVAILABLE";
    if (rc == OC_NI_UNSUPPORTED_COMMAND) return "UNSUPPORTED";
    return "INVALID_REQUEST";
}

/* "invalid-request: missing parameter toPath" */
static int oc_ni_write_rejection(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *node_id,
    oc_ni_result rc,
    const char *detail,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    char message[sizeof(dispatcher->detail) + 96U];
    oc_buffer buffer;
    oc_buffer_init(&buffer, message, sizeof(message));
    oc_buffer_append_text(&buffer, rc == OC_NI_BUSY || rc == OC_NI_BUFFER_TOO_SMALL ||
        rc == OC_NI_INVALID_ARGUMENT ? "unavailable: " : "invalid-request: ");
    if (detail != NULL && detail[0] != '\0') oc_buffer_append_text(&buffer, detail);
    else oc_buffer_append_text(&buffer, oc_ni_result_text(rc));
    if (!oc_buffer_finish(&buffer)) message[0] = '\0';
    return oc_ni_write_error_frame(dispatcher, id, node_id, oc_ni_result_wire_code(rc), message,
        out, out_capacity, out_length);
}

oc_ni_result oc_ni_execute(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_ni_result rc;
    if (dispatcher == NULL || request == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    if (dispatcher->platform == NULL) return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, request->id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    if (slot->command != request->command) return OC_NI_INVALID_ARGUMENT;
    if (!oc_ni_admit(dispatcher, slot, request, out, out_capacity, out_length, &rc)) return rc;
    rc = oc_ni_execute_admitted(dispatcher, slot, request, out, out_capacity, out_length);
    if (rc != OC_NI_OK && !slot->result_emitted) {
        /* Still exactly one answer: report the internal failure. */
        if (oc_ni_write_rejection(dispatcher, slot->id, slot->node_id, rc, NULL,
                out, out_capacity, out_length)) {
            slot->result_emitted = 1;
            return OC_NI_OK;
        }
    }
    return rc;
}

oc_ni_result oc_ni_respond(
    oc_ni_dispatcher *dispatcher,
    const char *json,
    size_t length,
    oc_ni_request *request,
    int *needs_snapshot,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_result rc;
    if (dispatcher == NULL || json == NULL || request == NULL || needs_snapshot == NULL ||
        out == NULL || out_length == NULL) return OC_NI_INVALID_ARGUMENT;
    *needs_snapshot = 0;
    dispatcher->detail[0] = '\0';
    dispatcher->restart_requested = 0;
    rc = oc_ni_parse_request(json, length, request);
    if (rc != OC_NI_OK) {
        /* Without both ids the Gateway cannot match an answer. */
        if (request->id[0] == '\0' || request->node_id[0] == '\0') return rc;
        return oc_ni_write_rejection(dispatcher, request->id, request->node_id, rc, NULL,
            out, out_capacity, out_length) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL;
    }
    rc = oc_ni_begin(dispatcher, request);
    if (rc != OC_NI_OK)
        return oc_ni_write_rejection(dispatcher, request->id, request->node_id, rc,
            dispatcher->detail, out, out_capacity, out_length) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL;
    if (request->command == OC_NI_CMD_SCREEN_SNAPSHOT) {
        *needs_snapshot = 1;
        return OC_NI_OK;
    }
    return oc_ni_execute(dispatcher, request, out, out_capacity, out_length);
}

/* Frame header and fields around the base64 text, with generous slack. */
#define OC_NI_SNAPSHOT_OVERHEAD 1024U

size_t oc_ni_snapshot_result_capacity(size_t png_length)
{
    return OC_BASE64_ENCODED_LENGTH(png_length) + OC_NI_SNAPSHOT_OVERHEAD;
}

oc_ni_result oc_ni_execute_snapshot(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    const oc_ni_image *image,
    int platform_code,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_ni_result rc;
    oc_buffer buffer;
    size_t encoded_length;
    if (dispatcher == NULL || request == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, request->id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    if (slot->command != OC_NI_CMD_SCREEN_SNAPSHOT) return OC_NI_INVALID_ARGUMENT;
    if (!oc_ni_admit(dispatcher, slot, request, out, out_capacity, out_length, &rc)) return rc;
    if (platform_code != 0 || image == NULL || image->png == NULL || image->png_length == 0U)
        return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request,
            platform_code != 0 ? platform_code : 103, out, out_capacity, out_length));
    if (out_capacity < oc_ni_snapshot_result_capacity(image->png_length)) {
        if (!oc_ni_write_rejection(dispatcher, slot->id, slot->node_id, OC_NI_BUFFER_TOO_SMALL,
                NULL, out, out_capacity, out_length)) return OC_NI_BUFFER_TOO_SMALL;
        slot->result_emitted = 1;
        return OC_NI_OK;
    }
    /* payloadJSON is a JSON string holding JSON: its quotes are escaped; the
     * base64 alphabet needs no escaping, so it is encoded in place. */
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, slot->id, slot->node_id, 1);
    oc_buffer_append_text(&buffer, ",\"payloadJSON\":\"{\\\"format\\\":\\\"png\\\",\\\"base64\\\":\\\"");
    if (buffer.failed || buffer.length >= out_capacity) return OC_NI_BUFFER_TOO_SMALL;
    if (oc_base64_encode(image->png, image->png_length, out + buffer.length,
            out_capacity - buffer.length) != OC_BASE64_OK) return OC_NI_BUFFER_TOO_SMALL;
    encoded_length = OC_BASE64_ENCODED_LENGTH(image->png_length);
    buffer.length += encoded_length;
    oc_buffer_append_text(&buffer, "\\\",\\\"displayFrameId\\\":\\\"amiga-");
    oc_buffer_append_ulong(&buffer, dispatcher->next_wire_request_id);
    oc_buffer_append_text(&buffer, "\\\",\\\"screenIndex\\\":0,\\\"width\\\":");
    oc_buffer_append_ulong(&buffer, image->width);
    oc_buffer_append_text(&buffer, ",\\\"height\\\":");
    oc_buffer_append_ulong(&buffer, image->height);
    oc_buffer_append_text(&buffer, ",\\\"capturedAtMs\\\":0}\"}}");
    if (!oc_buffer_finish(&buffer)) return OC_NI_BUFFER_TOO_SMALL;
    *out_length = buffer.length;
    slot->result_emitted = 1;
    return OC_NI_OK;
}
