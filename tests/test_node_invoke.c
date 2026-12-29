#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_amiga_path.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_png.h"

#include "node_run_envelope.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* ---------------------------------------------------------------- fake fs */

#define FAKE_FILES 8U
#define FAKE_DATA_MAX 1024U

typedef struct fake_file {
    int used;
    int is_dir;
    char path[OC_NI_PATH_MAX];
    char data[FAKE_DATA_MAX];
    size_t length;
} fake_file;

typedef struct fake_platform {
    fake_file files[FAKE_FILES];
    int write_calls;
    int mkdir_calls;
    int rename_calls;
    int delete_calls;
    int run_calls;
    int append_calls;
    int hash_calls;
    int update_calls;
    int update_outcome;
    unsigned long big_size;      /* RAM:big.new, appended in chunks */
    unsigned long big_sum;
    oc_update_manifest last_manifest;
    char last_run[OC_NI_CMDLINE_MAX];
} fake_platform;

static fake_file *fake_find(fake_platform *fs, const char *path)
{
    unsigned int i;
    for (i = 0U; i < FAKE_FILES; i++) {
        if (fs->files[i].used && strcmp(fs->files[i].path, path) == 0) return &fs->files[i];
    }
    return NULL;
}

static fake_file *fake_alloc(fake_platform *fs)
{
    unsigned int i;
    for (i = 0U; i < FAKE_FILES; i++) {
        if (!fs->files[i].used) return &fs->files[i];
    }
    return NULL;
}

static int fake_device_info(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (cap < 32U) return 1;
    strcpy(out, "{\"model\":\"A1200/68030\"}");
    *len = strlen(out);
    return 0;
}

static int fake_device_status(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (cap < 32U) return 1;
    strcpy(out, "{\"memory\":\"chip:512k ok\"}");
    *len = strlen(out);
    return 0;
}

static int fake_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len, int *truncated)
{
    fake_platform *fs;
    size_t prefix;
    size_t used;
    unsigned int i;
    fs = (fake_platform *)user;
    *truncated = 0;
    prefix = strlen(path);
    if (cap < 3U) return 1;
    /* The JSON array fs_list_dir promises; paths here are plain ASCII. */
    out[0] = '[';
    used = 1U;
    for (i = 0U; i < FAKE_FILES; i++) {
        const fake_file *file;
        size_t name_length;
        file = &fs->files[i];
        if (!file->used || strncmp(file->path, path, prefix) != 0) continue;
        name_length = strlen(file->path);
        if (used + name_length + 5U >= cap) {
            *truncated = 1;
            break;
        }
        if (used > 1U) out[used++] = ',';
        out[used++] = '"';
        memcpy(out + used, file->path, name_length);
        used += name_length;
        out[used++] = '"';
    }
    out[used++] = ']';
    out[used] = '\0';
    *len = used;
    return 0;
}

static int fake_read_file(void *user, const char *path, char *out, size_t cap, size_t *len)
{
    fake_platform *fs;
    const fake_file *file;
    fs = (fake_platform *)user;
    file = fake_find(fs, path);
    if (file == NULL || file->is_dir) return 205;
    if (file->length >= cap) return 1;
    memcpy(out, file->data, file->length);
    out[file->length] = '\0';
    *len = file->length;
    return 0;
}

static int fake_write_file(void *user, const char *path, const char *data, size_t length, int overwrite)
{
    fake_platform *fs;
    fake_file *file;
    fs = (fake_platform *)user;
    fs->write_calls++;
    if (length >= FAKE_DATA_MAX) return 1;
    file = fake_find(fs, path);
    if (file != NULL) {
        if (!overwrite || file->is_dir) return 2;
    } else {
        file = fake_alloc(fs);
        if (file == NULL) return 1;
        file->used = 1;
        file->is_dir = 0;
        strcpy(file->path, path);
    }
    memcpy(file->data, data, length);
    file->length = length;
    return 0;
}

static int fake_mkdir(void *user, const char *path)
{
    fake_platform *fs;
    fake_file *file;
    fs = (fake_platform *)user;
    fs->mkdir_calls++;
    if (fake_find(fs, path) != NULL) return 3;
    file = fake_alloc(fs);
    if (file == NULL) return 1;
    file->used = 1;
    file->is_dir = 1;
    strcpy(file->path, path);
    file->length = 0U;
    return 0;
}

static int fake_rename(void *user, const char *from_path, const char *to_path)
{
    fake_platform *fs;
    fake_file *file;
    fs = (fake_platform *)user;
    fs->rename_calls++;
    file = fake_find(fs, from_path);
    if (file == NULL) return 205;
    if (fake_find(fs, to_path) != NULL) return 203;
    strcpy(file->path, to_path);
    return 0;
}

static int fake_delete(void *user, const char *path)
{
    fake_platform *fs;
    fake_file *file;
    fs = (fake_platform *)user;
    fs->delete_calls++;
    file = fake_find(fs, path);
    if (file == NULL) return 205;
    file->used = 0;
    return 0;
}

static int fake_which(void *user, const char *name, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (strcmp(name, "lha") != 0) return 7;
    if (cap < 8U) return 1;
    strcpy(out, "C:lha");
    *len = strlen(out);
    return 0;
}

static int fake_run(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code)
{
    fake_platform *fs;
    fs = (fake_platform *)user;
    fs->run_calls++;
    strncpy(fs->last_run, command_line, sizeof(fs->last_run) - 1U);
    if (strlen(command_line) + 5U >= cap) return 1;
    strcpy(out, "ran:");
    strcat(out, command_line);
    *len = strlen(out);
    *exit_code = 0L;
    return 0;
}

/* Appends land in a size + checksum counter so 32 KiB chunks need no RAM. */
static int fake_append(void *user, const char *path, const char *data, size_t length,
    unsigned long offset, unsigned long *new_size)
{
    fake_platform *fs;
    size_t i;
    fs = (fake_platform *)user;
    fs->append_calls++;
    if (strcmp(path, "RAM:big.new") != 0) return 205;
    if (offset != fs->big_size) return 219;
    for (i = 0U; i < length; i++) fs->big_sum = (fs->big_sum * 31UL + (unsigned char)data[i]) & 0xffffffUL;
    fs->big_size += (unsigned long)length;
    *new_size = fs->big_size;
    return 0;
}

static int fake_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    fake_platform *fs;
    const fake_file *file;
    fs = (fake_platform *)user;
    fs->hash_calls++;
    file = fake_find(fs, path);
    if (file == NULL || file->is_dir) return 205;
    memset(hex, 'a', 64U);
    hex[64] = '\0';
    *size = (unsigned long)file->length;
    return 0;
}

static int fake_app_update(void *user, const oc_update_manifest *manifest, char *detail, size_t cap,
    int *error_code)
{
    fake_platform *fs;
    fs = (fake_platform *)user;
    fs->update_calls++;
    fs->last_manifest = *manifest;
    *error_code = fs->update_outcome == OC_UPDATE_OK ? 0 : 205;
    strncpy(detail, fs->update_outcome == OC_UPDATE_OK ? "installed" :
        "verify failed: cannot read Work:My Tools/AmiCrab/OpenClawNode.new", cap - 1U);
    detail[cap - 1U] = '\0';
    return fs->update_outcome;
}

static int fake_snapshot(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (cap < 16U) return 1;
    strcpy(out, "iff:640x256x4");
    *len = strlen(out);
    return 0;
}

static void fake_describe(void *user, int code, char *out, size_t cap)
{
    (void)user;
    /* Fault() texts can contain quotes and backslashes: they must be escaped. */
    if (code == 205) strncpy(out, "object not found", cap);
    else if (code == 203) strncpy(out, "object \"already\" exists \\ here", cap);
    else out[0] = '\0';
}

static void platform_init(oc_ni_platform *platform, fake_platform *fs)
{
    memset(fs, 0, sizeof(*fs));
    memset(platform, 0, sizeof(*platform));
    platform->user = fs;
    platform->device_info = fake_device_info;
    platform->device_status = fake_device_status;
    platform->fs_list_dir = fake_list_dir;
    platform->fs_read_file = fake_read_file;
    platform->fs_write_file = fake_write_file;
    platform->fs_mkdir = fake_mkdir;
    platform->fs_rename = fake_rename;
    platform->fs_delete = fake_delete;
    platform->system_which = fake_which;
    platform->system_run = fake_run;
    platform->screen_snapshot = fake_snapshot;
    platform->describe_error = fake_describe;
    platform->fs_append_file = fake_append;
    platform->fs_hash = fake_hash;
    platform->app_update = fake_app_update;
}

/* ------------------------------------------------------------ test helpers */

static char request_json[60000];

static const char *make_request(const char *id, const char *command, const char *params)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, request_json, sizeof(request_json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":\"amiga-node\",\"command\":");
    oc_buffer_append_json_string(&buffer, command);
    if (params != NULL) {
        oc_buffer_append_text(&buffer, ",\"paramsJSON\":");
        oc_buffer_append_json_string(&buffer, params);
    }
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) request_json[0] = '\0';
    return request_json;
}

static int contains(const char *haystack, const char *needle)
{
    return strstr(haystack, needle) != NULL;
}

/*
 * Every emitted node.invoke.result must be one valid JSON document matching
 * the Gateway's NodeInvokeResultParams: {id, nodeId, ok} plus payloadJSON
 * (itself valid JSON) or a closed error object {code, message}. With
 * OC_NI_RESULT_DUMP set, each frame is also appended to that file so an
 * independent parser (scripts/check-node-results.mjs) can check them.
 */
static unsigned int frames_checked = 0U;

static int string_field(const char *json, const oc_json_token *tokens, unsigned int count,
    unsigned int object, const char *key, char *out, size_t capacity)
{
    unsigned int value;
    if (oc_json_object_get(json, tokens, count, object, key, &value) != OC_JSON_OK) return 0;
    if (tokens[value].type != OC_JSON_STRING) return 0;
    return oc_json_copy_string(json, &tokens[value], out, capacity) == OC_JSON_OK;
}

static int frame_is_valid(const char *out)
{
    static oc_json_token tokens[512];
    static oc_json_token inner[1024];
    static char payload[65536];
    char text[512];
    unsigned int count;
    unsigned int inner_count;
    unsigned int params;
    unsigned int value;
    unsigned int error;
    if (oc_json_parse(out, strlen(out), tokens, 512U, 16U, &count) != OC_JSON_OK ||
        count == 0U || tokens[0].type != OC_JSON_OBJECT) return 0;
    if (!string_field(out, tokens, count, 0U, "type", text, sizeof(text)) || strcmp(text, "req") != 0) return 0;
    if (!string_field(out, tokens, count, 0U, "method", text, sizeof(text)) ||
        strcmp(text, "node.invoke.result") != 0) return 0;
    if (!string_field(out, tokens, count, 0U, "id", text, sizeof(text)) || text[0] == '\0') return 0;
    if (oc_json_object_get(out, tokens, count, 0U, "params", &params) != OC_JSON_OK ||
        tokens[params].type != OC_JSON_OBJECT) return 0;
    if (!string_field(out, tokens, count, params, "id", text, sizeof(text)) || text[0] == '\0') return 0;
    if (!string_field(out, tokens, count, params, "nodeId", text, sizeof(text)) || text[0] == '\0') return 0;
    if (oc_json_object_get(out, tokens, count, params, "ok", &value) != OC_JSON_OK) return 0;
    if (oc_json_token_equals(out, &tokens[value], "false")) {
        if (oc_json_object_get(out, tokens, count, params, "payloadJSON", &value) == OC_JSON_OK) return 0;
        if (oc_json_object_get(out, tokens, count, params, "error", &error) != OC_JSON_OK ||
            tokens[error].type != OC_JSON_OBJECT || tokens[error].children != 4U) return 0;
        if (!string_field(out, tokens, count, error, "code", text, sizeof(text)) || text[0] == '\0') return 0;
        if (!string_field(out, tokens, count, error, "message", text, sizeof(text)) || text[0] == '\0') return 0;
        return tokens[params].children == 8U;
    }
    if (!oc_json_token_equals(out, &tokens[value], "true")) return 0;
    if (oc_json_object_get(out, tokens, count, params, "error", &value) == OC_JSON_OK) return 0;
    if (!string_field(out, tokens, count, params, "payloadJSON", payload, sizeof(payload))) return 0;
    return oc_json_parse(payload, strlen(payload), inner, 1024U, 16U, &inner_count) == OC_JSON_OK &&
        inner_count > 0U && tokens[params].children == 8U;
}

static void check_frame(const char *out, const char *name)
{
    const char *dump_path;
    char label[160];
    frames_checked++;
    strcpy(label, "valid result JSON: ");
    strncat(label, name, sizeof(label) - strlen(label) - 1U);
    expect_true(frame_is_valid(out), label);
    dump_path = getenv("OC_NI_RESULT_DUMP");
    if (dump_path != NULL && dump_path[0] != '\0') {
        FILE *dump;
        dump = fopen(dump_path, "ab");
        if (dump != NULL) {
            fputs(out, dump);
            fputc('\n', dump);
            fclose(dump);
        }
    }
}

/*
 * Parse + begin + execute a request built from id/command/params. Returns the
 * execute result; the emitted JSON lands in `out` and is checked.
 */
static oc_ni_result run_request(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *command,
    const char *params,
    char *out,
    size_t out_capacity)
{
    static oc_ni_request request;
    oc_ni_result rc;
    size_t out_length;
    const char *json;
    json = make_request(id, command, params);
    rc = oc_ni_parse_request(json, strlen(json), &request);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_begin(dispatcher, &request);
    if (rc != OC_NI_OK) return rc;
    out[0] = '\0';
    rc = oc_ni_execute(dispatcher, &request, out, out_capacity, &out_length);
    if (rc == OC_NI_OK) {
        expect_true(out_length == strlen(out), "result length matches");
        check_frame(out, id);
    }
    return rc;
}

/* The production path: every readable request gets exactly one valid result. */
static oc_ni_result respond_request(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *command,
    const char *params,
    char *out,
    size_t out_capacity)
{
    static oc_ni_request request;
    oc_ni_result rc;
    size_t out_length;
    int needs_snapshot;
    const char *json;
    json = make_request(id, command, params);
    out[0] = '\0';
    rc = oc_ni_respond(dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, out_capacity, &out_length);
    if (rc == OC_NI_OK && !needs_snapshot) {
        expect_true(out_length == strlen(out), "respond length matches");
        check_frame(out, id);
    }
    return rc;
}

/* Like respond_request, with the envelope's timeoutMs (the Gateway's wait). */
static oc_ni_result respond_request_envelope(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *command,
    const char *params,
    unsigned long envelope_timeout_ms,
    char *out,
    size_t out_capacity)
{
    static oc_ni_request request;
    oc_buffer buffer;
    oc_ni_result rc;
    size_t out_length;
    int needs_snapshot;
    oc_buffer_init(&buffer, request_json, sizeof(request_json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":\"amiga-node\",\"command\":");
    oc_buffer_append_json_string(&buffer, command);
    oc_buffer_append_text(&buffer, ",\"timeoutMs\":");
    oc_buffer_append_ulong(&buffer, envelope_timeout_ms);
    oc_buffer_append_text(&buffer, ",\"paramsJSON\":");
    oc_buffer_append_json_string(&buffer, params);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) request_json[0] = '\0';
    out[0] = '\0';
    rc = oc_ni_respond(dispatcher, request_json, strlen(request_json), &request, &needs_snapshot,
        out, out_capacity, &out_length);
    if (rc == OC_NI_OK && !needs_snapshot) {
        expect_true(out_length == strlen(out), "respond length matches");
        check_frame(out, id);
    }
    return rc;
}

/* ------------------------------------------------------------------ tests */

static void test_path_validation(void)
{
    char long_path[OC_AMIGA_PATH_MAX + 8U];
    memset(long_path, 'a', sizeof(long_path) - 1U);
    long_path[0] = 'W';
    long_path[1] = ':';
    long_path[sizeof(long_path) - 1U] = '\0';
    expect_true(oc_amiga_path_validate("Work:") == OC_AMIGA_PATH_OK, "volume root ok");
    expect_true(oc_amiga_path_validate("Work:dir/file.txt") == OC_AMIGA_PATH_OK, "nested path ok");
    expect_true(oc_amiga_path_validate("RAM:T/x") == OC_AMIGA_PATH_OK, "ram path ok");
    expect_true(oc_amiga_path_validate(NULL) == OC_AMIGA_PATH_EMPTY, "NULL rejected");
    expect_true(oc_amiga_path_validate("") == OC_AMIGA_PATH_EMPTY, "empty rejected");
    expect_true(oc_amiga_path_validate("dir/file") == OC_AMIGA_PATH_RELATIVE, "relative rejected");
    expect_true(oc_amiga_path_validate("file") == OC_AMIGA_PATH_RELATIVE, "bare name rejected");
    expect_true(oc_amiga_path_validate(":file") == OC_AMIGA_PATH_BAD_VOLUME, "leading colon rejected");
    expect_true(oc_amiga_path_validate("a/b:c") == OC_AMIGA_PATH_BAD_VOLUME, "slash before colon rejected");
    expect_true(oc_amiga_path_validate("Work:a:b") == OC_AMIGA_PATH_BAD_VOLUME, "second colon rejected");
    expect_true(oc_amiga_path_validate("Work:/a") == OC_AMIGA_PATH_TRAVERSAL, "leading slash (parent) rejected");
    expect_true(oc_amiga_path_validate("Work:a//b") == OC_AMIGA_PATH_TRAVERSAL, "double slash rejected");
    expect_true(oc_amiga_path_validate("Work:a/") == OC_AMIGA_PATH_TRAVERSAL, "trailing slash rejected");
    expect_true(oc_amiga_path_validate("Work:a/../b") == OC_AMIGA_PATH_TRAVERSAL, "dot-dot rejected");
    expect_true(oc_amiga_path_validate("Work:a/./b") == OC_AMIGA_PATH_TRAVERSAL, "dot component rejected");
    expect_true(oc_amiga_path_validate("Work:a\nb") == OC_AMIGA_PATH_BAD_CHARACTER, "control char rejected");
    expect_true(oc_amiga_path_validate(long_path) == OC_AMIGA_PATH_TOO_LONG, "overlong rejected");
    expect_true(oc_amiga_path_is_absolute("Work:a") && !oc_amiga_path_is_absolute("a"), "is_absolute wrapper");
}

static void test_parse_request(void)
{
    static oc_ni_request request;
    const char *json;
    char big_id[OC_NI_ID_MAX + 16U];
    json = make_request("r1", "fs.writeFile",
        "{\"path\":\"Work:f\",\"data\":\"hi\",\"idempotencyKey\":\"k1\","
        "\"approval\":\"approved\",\"overwrite\":true,\"maxOutputBytes\":100,\"timeoutTicks\":5}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "full request parses");
    expect_true(strcmp(request.id, "r1") == 0, "id parsed");
    expect_true(request.command == OC_NI_CMD_FS_WRITE_FILE, "command parsed");
    expect_true(strcmp(request.path, "Work:f") == 0, "path parsed");
    expect_true(request.data_present && request.data_length == 2U && strcmp(request.data, "hi") == 0, "data parsed");
    expect_true(strcmp(request.idempotency_key, "k1") == 0, "idempotency key parsed");
    expect_true(request.approval == OC_NI_APPROVAL_APPROVED, "approval parsed");
    expect_true(request.overwrite == 1, "overwrite parsed");
    expect_true(request.max_output_bytes == 100UL && request.timeout_ms == 100UL, "numeric params parsed (ticks in ms)");

    json = make_request("r2", "fs.rename",
        "{\"path\":\"Work:a\",\"toPath\":\"Work:b\",\"idempotencyKey\":\"k2\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "rename request parses");
    expect_true(strcmp(request.to_path, "Work:b") == 0, "toPath parsed");
    expect_true(request.approval == OC_NI_APPROVAL_NONE && !request.overwrite, "defaults kept");

    json = "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"real-1\",\"nodeId\":\""
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "\",\"command\":\"device.info\",\"paramsJSON\":\"{}\"}}";
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK,
        "64-character SHA-256 node id parses");
    expect_true(strlen(request.node_id) == 64U, "64-character node id preserved");

    json = make_request("run-real", "system.run",
        "{\"command\":[\"list\",\"T:\"],\"rawCommand\":\"list T:\","
        "\"runId\":\"gateway-run-1\",\"approvalDecision\":\"allow-once\","
        "\"systemRunPlan\":{\"commandText\":\"list T:\"}}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK,
        "Gateway system.run with runId parses");
    expect_true(strcmp(request.idempotency_key, "gateway-run-1") == 0,
        "runId supplies the system.run idempotency key");

    json = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"invokeId\":\"r1\",\"nodeId\":\"amiga-node\"}}";
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_WRONG_TYPE, "wrong type rejected");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"nodeId\":\"amiga-node\",\"command\":\"device.info\"}}";
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_PARSE_ERROR, "missing id rejected");
    json = make_request("r3", "fs.format", NULL);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_UNSUPPORTED_COMMAND, "unknown command rejected");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.request\",";
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_PARSE_ERROR, "broken JSON rejected");
    memset(big_id, 'x', sizeof(big_id) - 1U);
    big_id[sizeof(big_id) - 1U] = '\0';
    json = make_request(big_id, "device.info", NULL);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_PARAMS_TOO_LARGE, "oversized id rejected");
    json = make_request("r4", "device.info", "{\"approval\":\"maybe\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_WRONG_TYPE, "bad approval rejected");
}

static void test_parse_cancel(void)
{
    char id[OC_NI_ID_MAX];
    const char *json;
    json = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"invokeId\":\"job-7\",\"nodeId\":\"amiga-node\"}}";
    expect_true(oc_ni_parse_cancel(json, strlen(json), id, sizeof(id)) == OC_NI_OK, "cancel parses");
    expect_true(strcmp(id, "job-7") == 0, "cancel id parsed");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"job-7\"}}";
    expect_true(oc_ni_parse_cancel(json, strlen(json), id, sizeof(id)) == OC_NI_WRONG_TYPE, "cancel wrong type rejected");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"nodeId\":\"amiga-node\"}}";
    expect_true(oc_ni_parse_cancel(json, strlen(json), id, sizeof(id)) == OC_NI_PARSE_ERROR, "cancel missing id rejected");
}

static void test_write_lifecycle(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[1024];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    expect_true(run_request(&dispatcher, "w1", "fs.mkdir",
        "{\"path\":\"Work:proj\",\"idempotencyKey\":\"mk1\"}", out, sizeof(out)) == OC_NI_OK, "mkdir runs");
    expect_true(contains(out, "\"ok\":true"), "mkdir ok");

    expect_true(run_request(&dispatcher, "w2", "fs.writeFile",
        "{\"path\":\"Work:proj/a.txt\",\"data\":\"hello amiga\",\"idempotencyKey\":\"wr1\"}",
        out, sizeof(out)) == OC_NI_OK, "create runs");
    expect_true(contains(out, "\"ok\":true"), "create ok");

    expect_true(run_request(&dispatcher, "w3", "fs.readFile",
        "{\"path\":\"Work:proj/a.txt\"}", out, sizeof(out)) == OC_NI_OK, "read runs");
    expect_true(contains(out, "hello amiga") && contains(out, "\\\"truncated\\\":false"),
        "read returns content");

    expect_true(run_request(&dispatcher, "wb1", "fs.writeFile",
        "{\"path\":\"Work:proj/binary.bin\",\"dataBase64\":\"AP8Q\",\"idempotencyKey\":\"bin1\"}",
        out, sizeof(out)) == OC_NI_OK, "binary create runs");
    expect_true(run_request(&dispatcher, "wb2", "fs.readFile",
        "{\"path\":\"Work:proj/binary.bin\",\"encoding\":\"base64\"}",
        out, sizeof(out)) == OC_NI_OK, "binary read runs");
    expect_true(contains(out, "AP8Q") && contains(out, "\\\"bytes\\\":3"),
        "binary file round-trips through base64 including NUL and 0xff");

    expect_true(run_request(&dispatcher, "w4", "fs.listDir",
        "{\"path\":\"Work:proj\"}", out, sizeof(out)) == OC_NI_OK, "listDir runs");
    expect_true(contains(out, "a.txt"), "listDir shows file");

    /* Rename is destructive: require the explicit approval decision. */
    expect_true(run_request(&dispatcher, "w5", "fs.rename",
        "{\"path\":\"Work:proj/a.txt\",\"toPath\":\"Work:proj/b.txt\",\"idempotencyKey\":\"rn1\"}",
        out, sizeof(out)) == OC_NI_OK, "unapproved rename resolves");
    expect_true(contains(out, "\"message\":\"approval-required: fs.rename needs \\\"approved\\\":true"),
        "unapproved rename denied with a usable hint");
    expect_true(fs.rename_calls == 0, "unapproved rename never reaches platform");

    expect_true(run_request(&dispatcher, "w6", "fs.rename",
        "{\"path\":\"Work:proj/a.txt\",\"toPath\":\"Work:proj/b.txt\","
        "\"idempotencyKey\":\"rn2\",\"approval\":\"approved\"}", out, sizeof(out)) == OC_NI_OK,
        "approved rename runs");
    expect_true(contains(out, "\"ok\":true") && fs.rename_calls == 1, "approved rename ok");

    expect_true(run_request(&dispatcher, "w7", "fs.readFile",
        "{\"path\":\"Work:proj/b.txt\"}", out, sizeof(out)) == OC_NI_OK, "read after rename runs");
    expect_true(contains(out, "hello amiga"), "renamed file keeps content");

    /* Overwrite without the overwrite flag fails in the platform layer. */
    expect_true(run_request(&dispatcher, "w8", "fs.writeFile",
        "{\"path\":\"Work:proj/b.txt\",\"data\":\"v2\",\"idempotencyKey\":\"wr2\"}",
        out, sizeof(out)) == OC_NI_OK, "plain re-write resolves");
    expect_true(contains(out, "\"code\":\"UNAVAILABLE\"") &&
        contains(out, "\"message\":\"fs.writeFile Work:proj/b.txt: IoErr 2\""),
        "plain re-write rejected with the platform code");

    /* Overwrite is destructive: requires approval, then succeeds. */
    expect_true(run_request(&dispatcher, "w9", "fs.writeFile",
        "{\"path\":\"Work:proj/b.txt\",\"data\":\"v2\",\"overwrite\":true,\"idempotencyKey\":\"wr3\"}",
        out, sizeof(out)) == OC_NI_OK, "unapproved overwrite resolves");
    expect_true(contains(out, "\"message\":\"approval-required: fs.writeFile"), "unapproved overwrite denied");
    expect_true(run_request(&dispatcher, "w10", "fs.writeFile",
        "{\"path\":\"Work:proj/b.txt\",\"data\":\"v2\",\"overwrite\":true,"
        "\"idempotencyKey\":\"wr4\",\"approval\":\"approved\"}", out, sizeof(out)) == OC_NI_OK,
        "approved overwrite runs");
    expect_true(contains(out, "\"ok\":true"), "approved overwrite ok");
    expect_true(run_request(&dispatcher, "w11", "fs.readFile",
        "{\"path\":\"Work:proj/b.txt\"}", out, sizeof(out)) == OC_NI_OK, "read after overwrite runs");
    expect_true(contains(out, "v2"), "overwrite replaced content");

    /* Delete is destructive too. */
    expect_true(run_request(&dispatcher, "w12", "fs.delete",
        "{\"path\":\"Work:proj/b.txt\",\"idempotencyKey\":\"rm1\"}", out, sizeof(out)) == OC_NI_OK,
        "unapproved delete resolves");
    expect_true(contains(out, "\"message\":\"approval-required: fs.delete") && fs.delete_calls == 0,
        "unapproved delete denied");
    expect_true(run_request(&dispatcher, "w13", "fs.delete",
        "{\"path\":\"Work:proj/b.txt\",\"idempotencyKey\":\"rm2\",\"approval\":\"approved\"}",
        out, sizeof(out)) == OC_NI_OK, "approved delete runs");
    expect_true(contains(out, "\"ok\":true") && fs.delete_calls == 1, "approved delete ok");
    expect_true(run_request(&dispatcher, "w14", "fs.readFile",
        "{\"path\":\"Work:proj/b.txt\"}", out, sizeof(out)) == OC_NI_OK, "read after delete resolves");
    expect_true(contains(out, "\"code\":\"NOT_FOUND\"") &&
        contains(out, "fs.readFile Work:proj/b.txt: IoErr 205: object not found"), "deleted file gone");
}

static void test_path_rejection(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[512];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(run_request(&dispatcher, "p1", "fs.readFile",
        "{\"path\":\"Work:a/../b\"}", out, sizeof(out)) == OC_NI_PATH_REJECTED, "dot-dot path rejected");
    expect_true(run_request(&dispatcher, "p2", "fs.readFile",
        "{\"path\":\"relative/file\"}", out, sizeof(out)) == OC_NI_PATH_REJECTED, "relative path rejected");
    expect_true(run_request(&dispatcher, "p3", "fs.writeFile",
        "{\"path\":\"Work:/root\",\"data\":\"x\",\"idempotencyKey\":\"k\"}",
        out, sizeof(out)) == OC_NI_PATH_REJECTED, "parent-slash write rejected");
    expect_true(run_request(&dispatcher, "p4", "fs.rename",
        "{\"path\":\"Work:a\",\"toPath\":\"b//c\",\"idempotencyKey\":\"k\",\"approval\":\"approved\"}",
        out, sizeof(out)) == OC_NI_PATH_REJECTED, "bad rename target rejected");
    expect_true(run_request(&dispatcher, "p5", "fs.mkdir",
        "{\"idempotencyKey\":\"k\"}", out, sizeof(out)) == OC_NI_MISSING_PARAM, "missing path rejected");
    expect_true(fs.write_calls == 0 && fs.rename_calls == 0 && fs.mkdir_calls == 0,
        "rejected paths never reach platform");
}

static void test_idempotency(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[512];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    expect_true(run_request(&dispatcher, "i1", "fs.writeFile",
        "{\"path\":\"Work:x\",\"data\":\"v1\",\"idempotencyKey\":\"dup\"}",
        out, sizeof(out)) == OC_NI_OK, "first write runs");
    expect_true(fs.write_calls == 1, "first write reached platform");

    expect_true(run_request(&dispatcher, "i2", "fs.writeFile",
        "{\"path\":\"Work:x\",\"data\":\"v1\",\"idempotencyKey\":\"dup\"}",
        out, sizeof(out)) == OC_NI_OK, "duplicate write resolves");
    expect_true(contains(out, "idempotent-replay"), "duplicate write replayed");
    expect_true(fs.write_calls == 1, "duplicate write skipped platform");

    /* Same key, different command: not a replay. */
    expect_true(run_request(&dispatcher, "i3", "fs.mkdir",
        "{\"path\":\"Work:dir\",\"idempotencyKey\":\"dup\"}", out, sizeof(out)) == OC_NI_OK,
        "same key other command runs");
    expect_true(fs.mkdir_calls == 1, "other command reached platform");

    /* Failed mutation outcome replays too. */
    expect_true(run_request(&dispatcher, "i4", "fs.delete",
        "{\"path\":\"Work:missing\",\"idempotencyKey\":\"rmdup\",\"approval\":\"approved\"}",
        out, sizeof(out)) == OC_NI_OK, "failing delete resolves");
    expect_true(contains(out, "\"code\":\"NOT_FOUND\"") && fs.delete_calls == 1, "failing delete reported");
    expect_true(run_request(&dispatcher, "i5", "fs.delete",
        "{\"path\":\"Work:missing\",\"idempotencyKey\":\"rmdup\",\"approval\":\"approved\"}",
        out, sizeof(out)) == OC_NI_OK, "duplicate failing delete resolves");
    expect_true(contains(out, "IoErr 205: object not found") && fs.delete_calls == 1,
        "failure replayed without platform call");

    /* Missing idempotency key for a mutating call is refused up front. */
    expect_true(run_request(&dispatcher, "i6", "fs.writeFile",
        "{\"path\":\"Work:y\",\"data\":\"v\"}", out, sizeof(out)) == OC_NI_MISSING_PARAM,
        "mutating call without key rejected");
}

static void test_truncation(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[4096];
    char params[FAKE_DATA_MAX];
    char body[301];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    memset(body, 'z', sizeof(body) - 1U);
    body[sizeof(body) - 1U] = '\0';
    strcpy(params, "{\"path\":\"Work:big\",\"idempotencyKey\":\"big\",\"data\":\"");
    strcat(params, body);
    strcat(params, "\"}");
    expect_true(run_request(&dispatcher, "t1", "fs.writeFile", params, out, sizeof(out)) == OC_NI_OK,
        "big write runs");
    expect_true(contains(out, "\"ok\":true"), "big write ok");

    expect_true(run_request(&dispatcher, "t2", "fs.readFile",
        "{\"path\":\"Work:big\",\"maxOutputBytes\":100}", out, sizeof(out)) == OC_NI_OK,
        "capped read runs");
    expect_true(contains(out, "\\\"truncated\\\":true"), "capped read flagged truncated");
    expect_true(strstr(out, "zzzz") != NULL && strlen(out) < 512U,
        "capped read payload shortened");

    expect_true(run_request(&dispatcher, "t3", "fs.readFile",
        "{\"path\":\"Work:big\"}", out, sizeof(out)) == OC_NI_OK, "uncapped read runs");
    expect_true(contains(out, "\\\"truncated\\\":false"), "default cap not hit at 300 bytes");
}

static void test_cancel_and_timeout(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    char out[512];
    size_t out_length;
    const char *json;
    char cancel_id[OC_NI_ID_MAX];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    json = make_request("c1", "fs.readFile", "{\"path\":\"Work:big\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "cancel target parses");
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "cancel target begins");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"invokeId\":\"c1\",\"nodeId\":\"amiga-node\"}}";
    expect_true(oc_ni_parse_cancel(json, strlen(json), cancel_id, sizeof(cancel_id)) == OC_NI_OK,
        "cancel event parses");
    expect_true(oc_ni_cancel(&dispatcher, cancel_id) == OC_NI_OK, "cancel accepted");
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK,
        "cancelled execute resolves");
    expect_true(contains(out, "\"message\":\"cancelled\""), "cancelled result emitted");
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length)
        == OC_NI_RESULT_ALREADY_EMITTED, "second result refused");
    expect_true(oc_ni_cancel(&dispatcher, "nope") == OC_NI_UNKNOWN_ID, "cancel unknown id refused");

    json = make_request("c2", "device.info", "{\"timeoutTicks\":5}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "timeout target parses");
    oc_ni_dispatcher_set_now(&dispatcher, 100UL);
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "timeout target begins");
    /* 5 ticks = 100 ms (C-M1: one unit, milliseconds). */
    oc_ni_dispatcher_set_now(&dispatcher, 200UL);
    expect_true(dispatcher.slots[0].in_use || dispatcher.slots[1].in_use, "slot still active");
    oc_ni_dispatcher_set_now(&dispatcher, 201UL);
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK,
        "expired execute resolves");
    expect_true(contains(out, "\"message\":\"timeout\""), "timeout result emitted");
}

static void test_progress_exactly_once(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    char out[512];
    size_t out_length;
    const char *json;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    json = make_request("g1", "device.status", NULL);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "progress target parses");
    expect_true(oc_ni_emit_progress(&dispatcher, "g1", 1U, out, sizeof(out), &out_length)
        == OC_NI_UNKNOWN_ID, "progress before begin refused");
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "progress target begins");
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_DUPLICATE_ID, "duplicate active id refused");
    expect_true(oc_ni_emit_progress(&dispatcher, "g1", 1U, out, sizeof(out), &out_length) == OC_NI_OK,
        "first progress emitted");
    expect_true(contains(out, "\"seq\":1") && contains(out, "\"chunk\":\"stage 1\""), "first progress sequenced");
    expect_true(oc_ni_emit_progress(&dispatcher, "g1", 2U, out, sizeof(out), &out_length) == OC_NI_OK,
        "second progress emitted");
    expect_true(contains(out, "\"seq\":2"), "second progress sequenced");
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK,
        "progress target resolves");
    expect_true(contains(out, "chip:512k ok"), "device.status payload emitted");
    expect_true(oc_ni_emit_progress(&dispatcher, "g1", 3U, out, sizeof(out), &out_length)
        == OC_NI_RESULT_ALREADY_EMITTED, "progress after result refused");
    /* Retired id may be reused by a fresh invocation. */
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "retired id reusable");
}

static void test_system_run_approval(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[512];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    /* A command prepare marks ask:always is refused without an approval. */
    expect_true(run_request(&dispatcher, "s1", "system.run",
        "{\"command\":[\"delete\",\"Work:x\"],\"rawCommand\":\"delete Work:x\",\"idempotencyKey\":\"run1\"}",
        out, sizeof(out)) == OC_NI_OK, "unapproved run resolves");
    expect_true(contains(out, "\"message\":\"approval-required: system.run") && fs.run_calls == 0,
        "unapproved run refused");

    expect_true(run_request(&dispatcher, "prep1", "system.run.prepare",
        "{\"command\":[\"C:List\",\"Work:\"],\"rawCommand\":\"C:List Work:\","
        "\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"}",
        out, sizeof(out)) == OC_NI_OK, "prepare runs");
    expect_true(contains(out, "\\\"plan\\\"") && contains(out, "C:List Work:") &&
        contains(out, "main") && contains(out, "agent:main:main"),
        "prepare returns an interoperable approval plan");
    expect_true(contains(out, "\\\"ask\\\":\\\"off\\\""),
        "allowlisted read-only command does not prompt");

    expect_true(run_request(&dispatcher, "prep-gui", "system.run.prepare",
        "{\"command\":[\"SYS:Tools/TextEdit\",\"S:User-Startup\"],"
        "\"rawCommand\":\"SYS:Tools/TextEdit S:User-Startup\"}",
        out, sizeof(out)) == OC_NI_OK, "GUI prepare runs");
    expect_true(contains(out, "\\\"ask\\\":\\\"always\\\""),
        "interactive GUI application keeps human approval (C-H1)");

    expect_true(run_request(&dispatcher, "prep-unsafe", "system.run.prepare",
        "{\"command\":[\"SYS:Tools/TextEdit\",\"S:User-Startup; delete SYS:#?\"],"
        "\"rawCommand\":\"SYS:Tools/TextEdit S:User-Startup; delete SYS:#?\"}",
        out, sizeof(out)) == OC_NI_OK, "unsafe suffix prepare runs");
    expect_true(contains(out, "\\\"ask\\\":\\\"always\\\""),
        "shell metacharacter keeps human approval");

    expect_true(run_request(&dispatcher, "prep-unknown", "system.run.prepare",
        "{\"command\":[\"delete\",\"RAM:#?\"],\"rawCommand\":\"delete RAM:#?\"}",
        out, sizeof(out)) == OC_NI_OK, "unknown command prepare runs");
    expect_true(contains(out, "\\\"ask\\\":\\\"always\\\""),
        "unknown command keeps human approval");

    /* Explicit denial wins. */
    expect_true(run_request(&dispatcher, "s2", "system.run",
        "{\"command\":[\"list\",\"Work:\"],\"rawCommand\":\"list Work:\","
        "\"idempotencyKey\":\"run2\",\"approved\":false}", out, sizeof(out)) == OC_NI_OK,
        "denied run resolves");
    expect_true(contains(out, "\"message\":\"denied") && fs.run_calls == 0, "denied run refused");

    expect_true(run_request(&dispatcher, "s3", "system.run",
        "{\"command\":[\"list\",\"Work:\"],\"rawCommand\":\"list Work:\","
        "\"idempotencyKey\":\"run3\",\"approvalDecision\":\"allow-once\","
        "\"systemRunPlan\":{\"commandText\":\"list Work:\"}}", out, sizeof(out)) == OC_NI_OK,
        "approved run resolves");
    expect_true(contains(out, "ran:list Work:") && contains(out, "\\\"exitCode\\\":0"),
        "approved run executed via callback");
    expect_true(fs.run_calls == 1, "run reached platform once");

    expect_true(run_request(&dispatcher, "s4", "system.run",
        "{\"command\":[\"list\",\"Work:\"],\"rawCommand\":\"list Work:\","
        "\"idempotencyKey\":\"run3\",\"approvalDecision\":\"allow-once\","
        "\"systemRunPlan\":{\"commandText\":\"list Work:\"}}", out, sizeof(out)) == OC_NI_OK,
        "idempotent run replay resolves");
    expect_true(fs.run_calls == 1 && contains(out, "idempotent-replay"),
        "idempotent run is not executed twice");
    expect_true(contains(out, "\\\"exitCode\\\":0,\\\"timedOut\\\":false,\\\"success\\\":true") &&
        contains(out, "\\\"stdout\\\":\\\"\\\"") && contains(out, "\\\"truncated\\\":true") &&
        !contains(out, "\\\"value\\\""),
        "#55: replay of a run answers like the run (exitCode, success, stdout), not {value}");
}

static void test_queries_and_slots(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    char out[512];
    const char *json;
    char id[8];
    unsigned int i;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    expect_true(run_request(&dispatcher, "q1", "device.info", NULL, out, sizeof(out)) == OC_NI_OK,
        "device.info runs");
    expect_true(contains(out, "A1200/68030"), "device.info payload");
    expect_true(run_request(&dispatcher, "q2", "system.which",
        "{\"bins\":[\"lha\",\"virus\"]}", out, sizeof(out)) == OC_NI_OK, "which runs");
    expect_true(contains(out, "C:lha") && !contains(out, "virus\":\""),
        "which returns a canonical found-bin map and omits misses");
    expect_true(run_request(&dispatcher, "q4", "screen.snapshot", NULL, out, sizeof(out)) == OC_NI_OK,
        "snapshot runs");
    expect_true(contains(out, "iff:640x256x4"), "snapshot payload");

    /* Fill every slot with running invocations; the next begin is refused. */
    oc_ni_dispatcher_init(&dispatcher, &platform);
    id[0] = 'b';
    id[2] = '\0';
    for (i = 0U; i < OC_NI_SLOTS; i++) {
        id[1] = (char)('0' + (int)i);
        json = make_request(id, "device.info", NULL);
        expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "slot fill parses");
        expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "slot fill begins");
    }
    json = make_request("overflow", "device.info", NULL);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "overflow parses");
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_BUSY, "overflow refused when saturated");
}

/*
 * The A4000 findings of 0.6.12: an error result carried one closing brace too
 * many, so the Gateway dropped every error and the caller timed out. Each
 * error kind must now reach the Gateway as one valid result.
 */
static void test_every_error_is_answered(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    char out[2048];
    char small[200];
    size_t out_length;
    int needs_snapshot;
    const char *json;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    /* the maintainer's exact calls on the real A4000 (RAM:OCTest). */
    expect_true(respond_request(&dispatcher, "e1", "fs.readFile",
        "{\"path\":\"RAM:OCTest/missing.txt\"}", out, sizeof(out)) == OC_NI_OK, "missing read answered");
    expect_true(contains(out, "\"code\":\"NOT_FOUND\"") &&
        contains(out, "fs.readFile RAM:OCTest/missing.txt: IoErr 205: object not found"),
        "missing read carries IoErr and Fault text");
    expect_true(respond_request(&dispatcher, "e2", "fs.rename",
        "{\"path\":\"RAM:OCTest/a.txt\",\"toPath\":\"RAM:OCTest/b.txt\",\"idempotencyKey\":\"r-a\"}",
        out, sizeof(out)) == OC_NI_OK, "rename without approval answered");
    expect_true(contains(out, "\"code\":\"PERMISSION_DENIED\"") && fs.rename_calls == 0,
        "rename without approval is refused visibly");
    expect_true(respond_request(&dispatcher, "e3", "fs.delete",
        "{\"path\":\"RAM:OCTest/a.txt\",\"idempotencyKey\":\"d-a\"}", out, sizeof(out)) == OC_NI_OK,
        "delete without approval answered");
    expect_true(contains(out, "approval-required: fs.delete"), "delete refusal names the command");
    expect_true(respond_request(&dispatcher, "e4", "fs.rename",
        "{\"path\":\"RAM:OCTest/a.txt\",\"toPath\":\"RAM:OCTest/b.txt\",\"idempotencyKey\":\"r-b\","
        "\"approved\":true}", out, sizeof(out)) == OC_NI_OK, "approved rename of a missing file answered");
    expect_true(contains(out, "\"code\":\"NOT_FOUND\"") &&
        contains(out, "fs.rename RAM:OCTest/a.txt -> RAM:OCTest/b.txt: IoErr 205"),
        "rename failure names both paths");

    /* Escaping of Fault() text with quotes and backslashes, and of paths. */
    expect_true(respond_request(&dispatcher, "e5", "fs.mkdir",
        "{\"path\":\"RAM:Quote\\\"d \\\\ \\u00e4\",\"idempotencyKey\":\"m1\"}", out, sizeof(out)) == OC_NI_OK,
        "mkdir with quote path answered");
    expect_true(respond_request(&dispatcher, "e6", "fs.mkdir",
        "{\"path\":\"RAM:Quote\\\"d \\\\ \\u00e4\",\"idempotencyKey\":\"m2\"}", out, sizeof(out)) == OC_NI_OK,
        "existing dir answered");
    expect_true(contains(out, "\"code\":\"UNAVAILABLE\"") || contains(out, "\"code\":\"ALREADY_EXISTS\""),
        "existing dir reported");
    expect_true(respond_request(&dispatcher, "e7", "fs.rename",
        "{\"path\":\"RAM:Quote\\\"d \\\\ \\u00e4\",\"toPath\":\"RAM:Quote\\\"d \\\\ \\u00e4\","
        "\"idempotencyKey\":\"r-c\",\"approved\":true}", out, sizeof(out)) == OC_NI_OK,
        "rename onto itself answered");
    expect_true(contains(out, "\"code\":\"ALREADY_EXISTS\"") && contains(out, "\\\"already\\\""),
        "quoted Fault text escaped");

    /* Request-level rejections that earlier versions never answered. */
    expect_true(respond_request(&dispatcher, "e8", "fs.readFile", "{\"path\":", out, sizeof(out)) == OC_NI_OK,
        "malformed params answered");
    expect_true(contains(out, "\"code\":\"INVALID_REQUEST\""), "malformed params invalid");
    expect_true(respond_request(&dispatcher, "e9", "fs.readFile", "{\"path\":42}", out, sizeof(out)) == OC_NI_OK,
        "wrong type answered");
    expect_true(respond_request(&dispatcher, "e10", "fs.format", "{}", out, sizeof(out)) == OC_NI_OK,
        "unknown command answered");
    expect_true(contains(out, "\"code\":\"UNSUPPORTED\""), "unknown command unsupported");
    expect_true(respond_request(&dispatcher, "e11", "fs.rename",
        "{\"path\":\"RAM:a\",\"idempotencyKey\":\"r-d\"}", out, sizeof(out)) == OC_NI_OK,
        "rename without toPath answered");
    expect_true(contains(out, "missing parameter toPath"), "missing toPath named");
    expect_true(respond_request(&dispatcher, "e12", "fs.rename",
        "{\"from\":\"RAM:a\",\"to\":\"RAM:b\",\"idempotencyKey\":\"r-e\"}", out, sizeof(out)) == OC_NI_OK,
        "rename with foreign names answered");
    expect_true(contains(out, "missing parameter path"), "missing path named");
    expect_true(respond_request(&dispatcher, "e13", "fs.readFile",
        "{\"path\":\"RAM:a/../b\"}", out, sizeof(out)) == OC_NI_OK, "traversal answered");
    expect_true(contains(out, "rejected path 'RAM:a/../b'"), "rejected path named");
    expect_true(respond_request(&dispatcher, "e14", "fs.writeFile",
        "{\"path\":\"RAM:w\"}", out, sizeof(out)) == OC_NI_OK, "write without data answered");
    expect_true(respond_request(&dispatcher, "e15", "fs.writeFile",
        "{\"path\":\"RAM:w\",\"data\":\"x\"}", out, sizeof(out)) == OC_NI_OK, "write without key answered");
    expect_true(contains(out, "missing parameter idempotencyKey"), "missing key named");
    expect_true(respond_request(&dispatcher, "e16", "fs.delete",
        "{\"path\":\"RAM:\",\"idempotencyKey\":\"d-r\",\"approved\":true}", out, sizeof(out)) == OC_NI_OK,
        "volume root delete answered");
    expect_true(respond_request(&dispatcher, "e17", "system.which", "{}", out, sizeof(out)) == OC_NI_OK,
        "which without bins answered");
    expect_true(respond_request(&dispatcher, "e18", "system.run",
        "{\"rawCommand\":\"version\"}", out, sizeof(out)) == OC_NI_OK, "run without argv answered");
    expect_true(respond_request(&dispatcher, "e19", "fs.readFile",
        "{\"path\":\"RAM:x\",\"encoding\":\"ebcdic\"}", out, sizeof(out)) == OC_NI_OK, "bad encoding answered");

    /* A write larger than the node's params buffer is answered too. */
    {
        static char huge[52000];
        size_t k;
        strcpy(huge, "{\"path\":\"RAM:big\",\"idempotencyKey\":\"big\",\"data\":\"");
        for (k = strlen(huge); k < sizeof(huge) - 4U; k++) huge[k] = 'x';
        strcpy(huge + k, "\"}");
        json = make_request("e19b", "fs.writeFile", huge);
        expect_true(json[0] != '\0' && oc_ni_respond(&dispatcher, json, strlen(json), &request,
            &needs_snapshot, out, sizeof(out), &out_length) == OC_NI_OK, "oversized params answered");
        check_frame(out, "oversized params");
        expect_true(contains(out, "params too large"), "oversized params named");
    }

    /* Cancel and timeout before execution. */
    json = make_request("e20", "fs.readFile", "{\"path\":\"RAM:x\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        oc_ni_begin(&dispatcher, &request) == OC_NI_OK && oc_ni_cancel(&dispatcher, "e20") == OC_NI_OK,
        "cancel registered");
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK,
        "cancelled answered");
    check_frame(out, "cancelled");
    expect_true(contains(out, "\"code\":\"ABORTED\""), "cancel code");

    /* An error longer than the output keeps the answer by dropping detail. */
    json = make_request("e21", "fs.readFile", "{\"path\":\"RAM:a-rather-long-missing-file-name-for-the-small-buffer\"}");
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        small, sizeof(small), &out_length) == OC_NI_OK, "small buffer still answered");
    check_frame(small, "small buffer");

    /* Busy: all slots active. */
    {
        unsigned int i;
        char id[8];
        oc_ni_dispatcher_init(&dispatcher, &platform);
        for (i = 0U; i < OC_NI_SLOTS; i++) {
            id[0] = 'b'; id[1] = (char)('0' + (int)i); id[2] = '\0';
            json = make_request(id, "device.info", NULL);
            (void)oc_ni_parse_request(json, strlen(json), &request);
            (void)oc_ni_begin(&dispatcher, &request);
        }
        expect_true(respond_request(&dispatcher, "busy", "device.info", NULL, out, sizeof(out)) == OC_NI_OK,
            "busy answered");
        expect_true(contains(out, "\"code\":\"UNAVAILABLE\""), "busy unavailable");
    }

    /* Not a request, or no id: nothing may be sent. */
    oc_ni_dispatcher_init(&dispatcher, &platform);
    json = "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}";
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, sizeof(out), &out_length) != OC_NI_OK, "foreign event not answered");
    json = "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"nodeId\":\"n\",\"command\":\"device.info\"}}";
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, sizeof(out), &out_length) != OC_NI_OK, "request without id not answered");
}

/* Params exactly as the Gateway 2026.10.3 forwards them (nodes-*.mjs). */
static void test_gateway_shaped_system_run(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static char big[1200];
    char out[2048];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    /* ask:off from prepare: the Gateway forwards no approval fields. */
    expect_true(respond_request(&dispatcher, "g1", "system.run",
        "{\"command\":[\"C:Version\"],\"rawCommand\":\"C:Version\","
        "\"systemRunPlan\":{\"argv\":[\"C:Version\"],\"cwd\":null,\"commandText\":\"C:Version\","
        "\"commandPreview\":null,\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"},"
        "\"timeoutMs\":30000,\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\","
        "\"runId\":\"5f0c7c1e-3b0f-4a43-9a7e-1d1f3c0e9b11\",\"suppressNotifyOnExit\":true}",
        out, sizeof(out)) == OC_NI_OK, "preapproved run answered");
    expect_true(contains(out, "ran:C:Version") && fs.run_calls == 1, "preapproved run executes");

    /* Direct `openclaw nodes invoke --command system.run` of a safe command. */
    expect_true(respond_request(&dispatcher, "g2", "system.run",
        "{\"command\":[\"C:List\",\"RAM:\"],\"rawCommand\":\"C:List RAM:\",\"idempotencyKey\":\"g2\"}",
        out, sizeof(out)) == OC_NI_OK, "direct safe run answered");
    expect_true(contains(out, "ran:C:List RAM:") && fs.run_calls == 2, "direct safe run executes");

    /* Human approval: approved + approvalDecision, plan with policy snapshot,
     * env and turn context: far more than the former 48-token limit. */
    /* Assembled at run time: C89 caps one string literal at 509 bytes. */
    strcpy(big, "{\"command\":[\"delete\",\"RAM:OCTest/a.txt\"],\"rawCommand\":\"delete RAM:OCTest/a.txt\",");
    strcat(big, "\"systemRunPlan\":{\"argv\":[\"delete\",\"RAM:OCTest/a.txt\"],\"cwd\":null,");
    strcat(big, "\"commandText\":\"delete RAM:OCTest/a.txt\",\"commandPreview\":null,\"agentId\":\"main\",");
    strcat(big, "\"sessionKey\":\"agent:main:main\",\"policySnapshot\":{\"security\":\"full\",\"ask\":\"always\",");
    strcat(big, "\"askFallback\":\"deny\",\"source\":\"node\",\"allowlist\":[\"a\",\"b\",\"c\"]}},");
    strcat(big, "\"env\":{\"LANG\":\"C\",\"TERM\":\"dumb\",\"A\":\"1\",\"B\":\"2\",\"C\":\"3\",\"D\":\"4\"},");
    strcat(big, "\"timeoutMs\":30000,\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\",");
    strcat(big, "\"runId\":\"approval-1\",\"suppressNotifyOnExit\":true,\"approved\":true,");
    strcat(big, "\"approvalDecision\":\"allow-once\",\"needsScreenRecording\":false}");
    expect_true(respond_request(&dispatcher, "g3", "system.run", big,
        out, sizeof(out)) == OC_NI_OK, "approved run answered");
    expect_true(contains(out, "ran:delete RAM:OCTest/a.txt") && fs.run_calls == 3, "approved run executes");

    /* Approval by fallback or auto-review comes as approvalSource only. */
    expect_true(respond_request(&dispatcher, "g4", "system.run",
        "{\"command\":[\"delete\",\"RAM:y\"],\"rawCommand\":\"delete RAM:y\","
        "\"systemRunPlan\":{\"argv\":[\"delete\",\"RAM:y\"],\"commandText\":\"delete RAM:y\"},"
        "\"runId\":\"approval-2\",\"approvalSource\":\"ask-fallback\"}",
        out, sizeof(out)) == OC_NI_OK, "ask-fallback run answered");
    expect_true(fs.run_calls == 4, "ask-fallback run executes");

    /* Bash-tools style approved:false + approvalDecision:null before the
     * Gateway sanitizes: a denial, but answered. */
    expect_true(respond_request(&dispatcher, "g5", "system.run",
        "{\"command\":[\"C:Version\"],\"rawCommand\":\"C:Version\",\"runId\":\"g5\","
        "\"approved\":null,\"approvalDecision\":null}", out, sizeof(out)) == OC_NI_OK, "null approvals answered");
    expect_true(contains(out, "ran:C:Version") && fs.run_calls == 5, "null approvals mean absent");

    /* The plan binds the command. */
    expect_true(respond_request(&dispatcher, "g6", "system.run",
        "{\"command\":[\"delete\",\"RAM:z\"],\"rawCommand\":\"delete RAM:other\","
        "\"systemRunPlan\":{\"argv\":[\"delete\",\"RAM:z\"],\"commandText\":\"delete RAM:z\"},"
        "\"runId\":\"approval-3\",\"approved\":true,\"approvalDecision\":\"allow-once\"}",
        out, sizeof(out)) == OC_NI_OK, "mismatched plan answered");
    expect_true(contains(out, "approval-plan-mismatch") && fs.run_calls == 5, "mismatched plan refused");

    /* Gateway-shaped prepare. */
    expect_true(respond_request(&dispatcher, "g7", "system.run.prepare",
        "{\"command\":[\"C:Version\"],\"security\":\"full\",\"ask\":\"on-miss\",\"rawCommand\":\"C:Version\","
        "\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"}", out, sizeof(out)) == OC_NI_OK,
        "prepare answered");
    expect_true(contains(out, "\\\"ask\\\":\\\"off\\\""), "C:Version is ask:off");
}

static unsigned char png[3000];
static size_t png_length;

static int png_sink(void *user, const unsigned char *data, size_t length)
{
    (void)user;
    if (png_length + length > sizeof(png)) return 0;
    memcpy(png + png_length, data, length);
    png_length += length;
    return 1;
}

static void test_snapshot_result(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static char out[8192];
    oc_ni_image image;
    size_t out_length;
    size_t i;
    int needs_snapshot;
    const char *json;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    {
        /* A real 64x32 two-color PNG, as the platform would produce. */
        static oc_png_encoder encoder;
        static const unsigned char palette[6] = { 170, 170, 170, 0, 0, 0 };
        unsigned char row[8];
        unsigned long y;
        png_length = 0U;
        expect_true(oc_png_begin(&encoder, 64UL, 32UL, 1U, 3U, palette, 2U, png_sink, NULL) == OC_PNG_OK,
            "test PNG begins");
        for (y = 0UL; y < 32UL; y++) {
            for (i = 0U; i < sizeof(row); i++) row[i] = (unsigned char)((y & 4UL) ? 0xf0U : 0x0fU);
            (void)oc_png_row(&encoder, row);
        }
        expect_true(oc_png_end(&encoder) == OC_PNG_OK, "test PNG ends");
    }
    json = make_request("snap1", "screen.snapshot", "{\"format\":\"png\",\"maxWidth\":800,\"screenIndex\":0}");
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, sizeof(out), &out_length) == OC_NI_OK && needs_snapshot, "snapshot deferred to caller");
    expect_true(request.max_width == 800UL, "maxWidth parsed");
    image.png = png;
    image.png_length = png_length;
    image.width = 64UL;
    image.height = 32UL;
    expect_true(oc_ni_snapshot_result_capacity(png_length) <= sizeof(out), "capacity fits");
    expect_true(oc_ni_execute_snapshot(&dispatcher, &request, &image, 0, out, sizeof(out), &out_length)
        == OC_NI_OK, "snapshot result written");
    expect_true(out_length == strlen(out), "snapshot length");
    check_frame(out, "snapshot");
    expect_true(contains(out, "\\\"width\\\":64") && contains(out, "\\\"format\\\":\\\"png\\\""),
        "snapshot fields");

    json = make_request("snap2", "screen.snapshot", NULL);
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, sizeof(out), &out_length) == OC_NI_OK && needs_snapshot, "second snapshot deferred");
    expect_true(oc_ni_execute_snapshot(&dispatcher, &request, NULL, 103, out, sizeof(out), &out_length)
        == OC_NI_OK, "snapshot failure answered");
    check_frame(out, "snapshot failure");
    expect_true(contains(out, "IoErr 103"), "snapshot failure code");

    json = make_request("snap3", "screen.snapshot", NULL);
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot,
        out, sizeof(out), &out_length) == OC_NI_OK && needs_snapshot, "third snapshot deferred");
    expect_true(oc_ni_execute_snapshot(&dispatcher, &request, &image, 0, out, 600U, &out_length)
        == OC_NI_OK, "too small output answered");
    check_frame(out, "snapshot too large");
}


/* The owner's trust mode decides approval; the Gateway contract stays. */
static void test_trust_policy(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[2048];
    char audit[OC_NI_AUDIT_MAX];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(dispatcher.trust == OC_NI_TRUST_SAFE, "SAFE is the default");

    /* SAFE: avail is not on the read-only list; the maintainer's A4000 case. */
    expect_true(run_request(&dispatcher, "t1", "system.run.prepare",
        "{\"command\":[\"avail\"],\"rawCommand\":\"avail\",\"agentId\":\"main\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"ask\\\":\\\"always\\\""),
        "SAFE prepare asks for avail");
    expect_true(run_request(&dispatcher, "t2", "system.run",
        "{\"command\":[\"avail\"],\"rawCommand\":\"avail\",\"systemRunPlan\":{\"commandText\":\"avail\"},"
        "\"runId\":\"r-avail\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "approval-required: system.run") && fs.run_calls == 0, "SAFE refuses unapproved avail");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "system.run [SAFE] avail: approval-required") == 0, "SAFE refusal audited");
    expect_true(!oc_ni_take_audit(&dispatcher, audit, sizeof(audit)), "audit line taken once");
    expect_true(run_request(&dispatcher, "t3", "fs.delete", "{\"path\":\"RAM:x\",\"idempotencyKey\":\"t3\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "approval-required: fs.delete") && fs.delete_calls == 0,
        "SAFE fs.delete needs approved");

    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(run_request(&dispatcher, "t4", "system.run.prepare",
        "{\"command\":[\"avail\"],\"rawCommand\":\"avail\",\"agentId\":\"main\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"ask\\\":\\\"off\\\""), "TRUSTED prepare: avail ask:off");
    expect_true(run_request(&dispatcher, "t5", "system.run.prepare",
        "{\"command\":[\"list\",\"RAM:\",\">RAM:l.txt\"],\"rawCommand\":\"list RAM: >RAM:l.txt | sort IN: OUT:*\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"ask\\\":\\\"off\\\"") &&
        contains(out, "\\\"security\\\":\\\"full\\\""), "TRUSTED prepare: shell-composed ask:off");
    /* The sanitized forward: no approval fields at all. */
    expect_true(run_request(&dispatcher, "t6", "system.run",
        "{\"command\":[\"avail\"],\"rawCommand\":\"avail\",\"systemRunPlan\":{\"commandText\":\"avail\"},"
        "\"runId\":\"r-avail2\",\"timeoutMs\":30000,\"suppressNotifyOnExit\":true}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "ran:avail") && fs.run_calls == 1,
        "TRUSTED runs avail without an approval record");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "system.run [TRUSTED] avail: exit 0") == 0, "TRUSTED run audited");
    expect_true(run_request(&dispatcher, "t7", "system.run",
        "{\"command\":[\"echo\"],\"rawCommand\":\"echo hi >RAM:h.txt\",\"runId\":\"r-echo\"}",
        out, sizeof(out)) == OC_NI_OK && fs.run_calls == 2 && strcmp(fs.last_run, "echo hi >RAM:h.txt") == 0,
        "TRUSTED runs a redirected command");
    /* The plan still binds the command. */
    expect_true(run_request(&dispatcher, "t8", "system.run",
        "{\"command\":[\"echo\"],\"rawCommand\":\"echo B\",\"systemRunPlan\":{\"commandText\":\"echo A\"},"
        "\"runId\":\"r-mm\"}", out, sizeof(out)) == OC_NI_OK && contains(out, "approval-plan-mismatch") &&
        fs.run_calls == 2, "TRUSTED keeps the plan binding");
    /* An explicit deny still wins. */
    expect_true(run_request(&dispatcher, "t9", "system.run",
        "{\"command\":[\"avail\"],\"rawCommand\":\"avail\",\"approved\":false,\"runId\":\"r-deny\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "denied") && fs.run_calls == 2,
        "TRUSTED honours an explicit deny");
    (void)oc_ni_take_audit(&dispatcher, audit, sizeof(audit));

    expect_true(run_request(&dispatcher, "t10", "fs.writeFile",
        "{\"path\":\"RAM:a\",\"data\":\"eins\",\"idempotencyKey\":\"t10\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true"), "TRUSTED write");
    expect_true(run_request(&dispatcher, "t11", "fs.rename",
        "{\"path\":\"RAM:a\",\"toPath\":\"RAM:b\",\"idempotencyKey\":\"t11\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fs.rename_calls == 1, "TRUSTED rename without approved");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "fs.rename [TRUSTED] RAM:a -> RAM:b: ok") == 0, "TRUSTED rename audited");
    expect_true(run_request(&dispatcher, "t12", "fs.writeFile",
        "{\"path\":\"RAM:b\",\"data\":\"zwei\",\"idempotencyKey\":\"t12\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false"), "TRUSTED overwrite still needs overwrite:true");
    expect_true(run_request(&dispatcher, "t13", "fs.writeFile",
        "{\"path\":\"RAM:b\",\"data\":\"zwei\",\"overwrite\":true,\"idempotencyKey\":\"t13\"}", out,
        sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":true"), "TRUSTED overwrite with overwrite:true");
    expect_true(run_request(&dispatcher, "t14", "fs.delete",
        "{\"path\":\"RAM:b\",\"idempotencyKey\":\"t14\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fs.delete_calls == 1, "TRUSTED delete without approved");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "fs.delete [TRUSTED] RAM:b: ok") == 0, "TRUSTED delete audited");
    /* Read-only commands leave no audit line. */
    expect_true(run_request(&dispatcher, "t15", "fs.listDir", "{\"path\":\"RAM:\"}", out, sizeof(out)) == OC_NI_OK &&
        !oc_ni_take_audit(&dispatcher, audit, sizeof(audit)), "reads are not audited");
}

/* fs.writeFile with offset: chunked binary uploads of 32 KiB. */
static void test_chunked_write(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static unsigned char chunk[32768];
    static char encoded[OC_BASE64_ENCODED_LENGTH(32768) + 1U];
    static char params[OC_NI_PARAMS_MAX];
    char out[2048];
    char audit[OC_NI_AUDIT_MAX];
    size_t i;
    unsigned int part;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    for (i = 0U; i < sizeof(chunk); i++) chunk[i] = (unsigned char)((i * 7U + 3U) & 0xffU);
    expect_true(oc_base64_encode(chunk, sizeof(chunk), encoded, sizeof(encoded)) == OC_BASE64_OK, "chunk encodes");
    /* offset 0 creates (fake_write_file keeps 1 KiB only: start small). */
    expect_true(run_request(&dispatcher, "c0", "fs.writeFile",
        "{\"path\":\"RAM:small\",\"dataBase64\":\"AAEC\",\"offset\":0,\"idempotencyKey\":\"c0\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"bytes\\\":3,\\\"size\\\":3"),
        "offset 0 creates and reports the size");
    for (part = 0U; part < 3U; part++) {
        char id[16];
        oc_buffer buffer;
        id[0] = 'b';
        id[1] = (char)('0' + part);
        id[2] = '\0';
        oc_buffer_init(&buffer, params, sizeof(params));
        oc_buffer_append_text(&buffer, "{\"path\":\"RAM:big.new\",\"dataBase64\":\"");
        oc_buffer_append_text(&buffer, encoded);
        oc_buffer_append_text(&buffer, "\",\"offset\":");
        oc_buffer_append_ulong(&buffer, part == 0U ? 5UL : 1UL + (unsigned long)(part - 1U) * 32768UL);
        oc_buffer_append_text(&buffer, ",\"idempotencyKey\":\"");
        oc_buffer_append_text(&buffer, id);
        oc_buffer_append_text(&buffer, "\"}");
        expect_true(oc_buffer_finish(&buffer), "chunk params fit");
        if (part == 0U) {
            /* The first append must start at the real size (0): 219. */
            expect_true(run_request(&dispatcher, id, "fs.writeFile", params, out, sizeof(out)) == OC_NI_OK &&
                contains(out, "FAILED_PRECONDITION") && contains(out, "IoErr 219"), "wrong offset refused");
            fs.big_size = 1UL; /* pretend a 1-byte head exists */
            fs.big_sum = 0UL;
            continue;
        }
        expect_true(run_request(&dispatcher, id, "fs.writeFile", params, out, sizeof(out)) == OC_NI_OK &&
            contains(out, "\"ok\":true"), "32 KiB chunk appended");
    }
    expect_true(fs.big_size == 1UL + 2UL * 32768UL, "chunks appended in order");
    expect_true(contains(out, "\\\"size\\\":65537"), "result reports the new size");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "fs.writeFile [TRUSTED] RAM:big.new +32768 @32769: ok") == 0, "chunk audited");
    /* SAFE: appending changes an existing file and needs approved. */
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_SAFE);
    expect_true(run_request(&dispatcher, "c9", "fs.writeFile",
        "{\"path\":\"RAM:big.new\",\"dataBase64\":\"AAEC\",\"offset\":65537,\"idempotencyKey\":\"c9\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "approval-required") && fs.big_size == 65537UL,
        "SAFE append needs approved");
    expect_true(run_request(&dispatcher, "c10", "fs.writeFile",
        "{\"path\":\"RAM:big.new\",\"dataBase64\":\"AAEC\",\"offset\":65537,\"approved\":true,\"idempotencyKey\":\"c10\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":true") && fs.big_size == 65540UL,
        "SAFE append with approved");
    expect_true(run_request(&dispatcher, "c11", "fs.writeFile",
        "{\"path\":\"RAM:big.new\",\"dataBase64\":\"AAEC\",\"offset\":\"x\",\"idempotencyKey\":\"c11\"}",
        out, sizeof(out)) == OC_NI_WRONG_TYPE, "offset must be a number");
}

static void test_hash(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[2048];
    char audit[OC_NI_AUDIT_MAX];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(run_request(&dispatcher, "h0", "fs.writeFile",
        "{\"path\":\"RAM:h\",\"data\":\"12345\",\"idempotencyKey\":\"h0\"}", out, sizeof(out)) == OC_NI_OK,
        "hash fixture written");
    (void)oc_ni_take_audit(&dispatcher, audit, sizeof(audit));
    expect_true(run_request(&dispatcher, "h1", "fs.hash", "{\"path\":\"RAM:h\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\\\"sha256\\\":\\\"aaaaaaaa") && contains(out, "\\\"bytes\\\":5") &&
        contains(out, "\\\"algorithm\\\":\\\"sha256\\\""), "fs.hash reports digest and size");
    expect_true(!oc_ni_take_audit(&dispatcher, audit, sizeof(audit)), "fs.hash is read-only");
    expect_true(run_request(&dispatcher, "h2", "fs.hash", "{\"path\":\"RAM:none\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "NOT_FOUND") && contains(out, "IoErr 205"), "fs.hash of a missing file");
    expect_true(run_request(&dispatcher, "h3", "fs.hash", "{\"path\":\"none\"}", out, sizeof(out)) ==
        OC_NI_PATH_REJECTED, "fs.hash needs an absolute path");
}

static void test_app_update_dispatch(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static char many[4096];
    char out[2048];
    char audit[OC_NI_AUDIT_MAX];
    const char *manifest;
    const char *json;
    size_t out_length;
    int needs_snapshot;
    unsigned int i;
    oc_buffer buffer;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    manifest = "{\"version\":\"0.6.14-selftest\",\"idempotencyKey\":\"u1\",\"files\":["
        "{\"name\":\"OpenClawNode\",\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":157000},"
        "{\"name\":\"AmiCrab\",\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":188000},"
        "{\"name\":\"OpenClawStart\",\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":5000}],"
        "\"confirmSeconds\":90}";
    expect_true(run_request(&dispatcher, "u0", "app.update", manifest, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "approval-required: app.update") && fs.update_calls == 0, "SAFE app.update needs approved");
    (void)oc_ni_take_audit(&dispatcher, audit, sizeof(audit));
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    json = make_request("u1", "app.update", manifest);
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot, out, sizeof(out),
        &out_length) == OC_NI_OK && contains(out, "\"ok\":true"), "TRUSTED app.update runs");
    check_frame(out, "app.update ok");
    expect_true(fs.update_calls == 1 && fs.last_manifest.count == 3U &&
        strcmp(fs.last_manifest.files[1].name, "AmiCrab") == 0 && fs.last_manifest.files[0].size == 157000UL &&
        fs.last_manifest.restart == 1 && fs.last_manifest.confirm_seconds == 90UL &&
        strcmp(fs.last_manifest.version, "0.6.14-selftest") == 0, "manifest parsed");
    expect_true(dispatcher.restart_requested == 1 && contains(out, "\\\"restart\\\":true") &&
        contains(out, "0.6.14-selftest"), "restart requested after the answer");
    expect_true(oc_ni_take_audit(&dispatcher, audit, sizeof(audit)) &&
        strcmp(audit, "app.update [TRUSTED] 0.6.14-selftest (3 files): installed") == 0, "update audited");
    /* Replay: not applied twice. */
    json = make_request("u1b", "app.update", manifest);
    expect_true(oc_ni_respond(&dispatcher, json, strlen(json), &request, &needs_snapshot, out, sizeof(out),
        &out_length) == OC_NI_OK && fs.update_calls == 1 && dispatcher.restart_requested == 0,
        "app.update replay not applied twice");
    /* A failed verify is answered at once, without a restart. */
    fs.update_outcome = OC_UPDATE_VERIFY_FAILED;
    expect_true(run_request(&dispatcher, "u2", "app.update",
        "{\"version\":\"x\",\"restart\":false,\"idempotencyKey\":\"u2\",\"files\":[{\"name\":\"OpenClawNode\","
        "\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":1}]}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "FAILED_PRECONDITION") &&
        contains(out, "app.update: verify failed") && dispatcher.restart_requested == 0, "verify failure answered");
    expect_true(fs.last_manifest.restart == 0, "restart:false parsed");
    expect_true(run_request(&dispatcher, "u3", "app.update", "{\"version\":\"x\",\"idempotencyKey\":\"u3\"}",
        out, sizeof(out)) == OC_NI_MISSING_PARAM, "files required");
    expect_true(run_request(&dispatcher, "u4", "app.update",
        "{\"version\":\"x\",\"idempotencyKey\":\"u4\",\"files\":[{\"sha256\":\"00\",\"size\":1}]}",
        out, sizeof(out)) == OC_NI_MISSING_PARAM, "file name required");
    oc_buffer_init(&buffer, many, sizeof(many));
    oc_buffer_append_text(&buffer, "{\"version\":\"x\",\"idempotencyKey\":\"u5\",\"files\":[");
    for (i = 0U; i < 11U; i++) {
        if (i > 0U) oc_buffer_append_char(&buffer, ',');
        oc_buffer_append_text(&buffer, "{\"name\":\"a\",\"sha256\":\"b\",\"size\":1}");
    }
    oc_buffer_append_text(&buffer, "]}");
    expect_true(oc_buffer_finish(&buffer) && run_request(&dispatcher, "u5", "app.update", many, out, sizeof(out)) ==
        OC_NI_PARAMS_TOO_LARGE, "more than 10 files refused");
}

/* C-H1: SAFE's ask:off list is read-only and non-blocking, judged on the
 * whole line. */
static int prepare_asks_off(oc_ni_dispatcher *dispatcher, const char *id, const char *line)
{
    static char params[OC_NI_CMDLINE_MAX * 2U + 64U];
    static char out[4096];
    oc_buffer buffer;
    oc_buffer_init(&buffer, params, sizeof(params));
    oc_buffer_append_text(&buffer, "{\"command\":[\"x\"],\"rawCommand\":");
    oc_buffer_append_json_string(&buffer, line);
    oc_buffer_append_char(&buffer, '}');
    if (!oc_buffer_finish(&buffer)) { expect_true(0, "prepare params fit"); return -1; }
    if (respond_request(dispatcher, id, "system.run.prepare", params, out, sizeof(out)) != OC_NI_OK) return -1;
    if (contains(out, "\\\"ask\\\":\\\"off\\\"")) return 1;
    if (contains(out, "\\\"ask\\\":\\\"always\\\"")) return 0;
    return -1;
}

static void test_safe_allowlist_read_only(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    char out[2048];
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    expect_true(prepare_asks_off(&dispatcher, "h1", "C:List RAM:") == 1, "C:List RAM: is ask:off");
    expect_true(prepare_asks_off(&dispatcher, "h2", "c:list Work:Tools LFORMAT=%s ALL") == 1,
        "C:List with read-only keywords is ask:off (no false TO match in Tools)");
    expect_true(prepare_asks_off(&dispatcher, "h3", "C:List\tRAM:") == 1, "tab separator accepted");
    expect_true(prepare_asks_off(&dispatcher, "h4", "C:Version") == 1, "bare C:Version is ask:off");
    expect_true(prepare_asks_off(&dispatcher, "h5", "C:List RAM: TO RAM:x") == 0, "List TO needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h6", "C:List RAM: to RAM:x") == 0, "lower-case to needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h7", "C:List RAM: TO=RAM:x") == 0, "TO=file needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h8", "C:List RAM: \"TO\" RAM:x") == 0, "quoted TO needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h9", "C:List RAM: TO *") == 0, "TO console needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h10", "C:List ?") == 0, "template prompt needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h11", "C:List \"RAM:*\"x\"\"") == 0, "BCPL escape needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h12", "C:List RAM:\001") != 1, "control character is never ask:off (refused)");
    expect_true(prepare_asks_off(&dispatcher, "h13", "C:Version evil.library") == 0,
        "Version with a module name needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h14", "list RAM:") == 0,
        "bare list (resident/current directory lookup) needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h15", "version") == 0, "bare version needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h16", "C:Lists RAM:") == 0, "prefix of a name is not enough");
    expect_true(prepare_asks_off(&dispatcher, "h17", "SYS:Utilities/MultiView S:Startup-Sequence") == 0,
        "MultiView needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h18", "SYS:Utilities/Clock") == 0, "Clock needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h19", "SYS:Utilities/More S:Startup-Sequence") == 0,
        "More needs approval");
    expect_true(prepare_asks_off(&dispatcher, "h20", "SYS:Tools/Calculator") == 0, "Calculator needs approval");

    /* The run path uses the same judgement: no approval fields, no run. */
    expect_true(respond_request(&dispatcher, "h21", "system.run",
        "{\"command\":[\"C:List\",\"RAM:\",\"TO\",\"RAM:x\"],\"rawCommand\":\"C:List RAM: TO RAM:x\","
        "\"idempotencyKey\":\"h21\"}", out, sizeof(out)) == OC_NI_OK, "List TO run answered");
    expect_true(contains(out, "approval-required: system.run") && fs.run_calls == 0, "List TO run refused");
    expect_true(respond_request(&dispatcher, "h22", "system.run",
        "{\"command\":[\"C:List\",\"RAM:\"],\"rawCommand\":\"C:List RAM:\",\"idempotencyKey\":\"h22\","
        "\"systemRunPlan\":{\"commandText\":\"C:List RAM: TO RAM:x\"}}", out, sizeof(out)) == OC_NI_OK,
        "plan with TO answered");
    expect_true(contains(out, "approval-required: system.run") && fs.run_calls == 0,
        "the plan's commandText is what is judged");
    expect_true(respond_request(&dispatcher, "h23", "system.run",
        "{\"command\":[\"C:List\",\"RAM:\"],\"rawCommand\":\"C:List RAM:\",\"idempotencyKey\":\"h23\"}",
        out, sizeof(out)) == OC_NI_OK, "safe run answered");
    expect_true(contains(out, "ran:C:List RAM:") && fs.run_calls == 1, "safe run executes");

    /* TRUSTED is unchanged: the owner accepted every command. */
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(prepare_asks_off(&dispatcher, "h24", "C:List RAM: TO RAM:x") == 1, "TRUSTED keeps ask:off");
}

/* C-M6: the node's own identity, credentials, prefs and update records are
 * not reachable through fs.*, in either trust mode. */
static int fs_refused_as_state(oc_ni_dispatcher *dispatcher, const char *id, const char *command,
    const char *params)
{
    static char out[2048];
    if (respond_request(dispatcher, id, command, params, out, sizeof(out)) != OC_NI_OK) return 0;
    return contains(out, "installation state is not accessible");
}

static void test_install_state_protected(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    int trust;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    for (trust = 0; trust < 2; trust++) {
        oc_ni_dispatcher_set_trust(&dispatcher, trust ? OC_NI_TRUST_TRUSTED : OC_NI_TRUST_SAFE);
        expect_true(fs_refused_as_state(&dispatcher, "m1", "fs.readFile",
            "{\"path\":\"Work:AmiCrab/OpenClaw.identity\"}"), "identity read refused");
        expect_true(fs_refused_as_state(&dispatcher, "m2", "fs.readFile",
            "{\"path\":\"PROGDIR:credentials.occr\"}"), "node credentials read refused");
        expect_true(fs_refused_as_state(&dispatcher, "m3", "fs.readFile",
            "{\"path\":\"Work:AmiCrab/OpenClawChat.credentials.3.old\"}"), "chat credential record refused");
        expect_true(fs_refused_as_state(&dispatcher, "m4", "fs.hash",
            "{\"path\":\"Work:AmiCrab/OpenClaw.token.5\"}"), "token hash refused");
        expect_true(fs_refused_as_state(&dispatcher, "m5", "fs.readFile",
            "{\"path\":\"Work:AmiCrab/gateway-token\"}"), "gateway token refused");
        /* #4/#5: the bound token stores and their siblings. */
        expect_true(fs_refused_as_state(&dispatcher, "m5b", "fs.readFile",
            "{\"path\":\"Work:AmiCrab/OpenClaw.token.2.bind\"}"), "chat token store refused");
        expect_true(fs_refused_as_state(&dispatcher, "m5c", "fs.readFile",
            "{\"path\":\"PROGDIR:gateway-token.bind.bak\"}"), "node token store backup refused");
        expect_true(fs_refused_as_state(&dispatcher, "m5d", "fs.delete",
            "{\"path\":\"Work:AmiCrab/openclaw.TOKEN.bind.tmp\",\"approved\":true,"
            "\"idempotencyKey\":\"m5d\"}"), "token store temp sibling refused (any case)");
        expect_true(fs_refused_as_state(&dispatcher, "m6", "fs.writeFile",
            "{\"path\":\"work:amicrab/openclawnode.PREFS\",\"data\":\"EXEC=TRUSTED\",\"overwrite\":true,"
            "\"approved\":true,\"idempotencyKey\":\"m6\"}"), "prefs overwrite refused (any case)");
        expect_true(fs_refused_as_state(&dispatcher, "m7", "fs.writeFile",
            "{\"path\":\"Work:AmiCrab/OpenClawNode.prefs.tmp\",\"data\":\"x\",\"idempotencyKey\":\"m7\"}"),
            "prefs temp sibling refused");
        expect_true(fs_refused_as_state(&dispatcher, "m7s", "fs.writeFile",
            "{\"path\":\"Work:AmiCrab/OpenClawNode.prefs.setup.tmp\",\"data\":\"x\",\"idempotencyKey\":\"m7s\"}"),
            "SETUP prefs temp refused (review4 #10)");
        expect_true(fs_refused_as_state(&dispatcher, "m8", "fs.delete",
            "{\"path\":\"Work:AmiCrab/OpenClawUpdate.pending\",\"approved\":true,\"idempotencyKey\":\"m8\"}"),
            "update record delete refused");
        expect_true(fs_refused_as_state(&dispatcher, "m9", "fs.writeFile",
            "{\"path\":\"Work:AmiCrab/AmiCrabUpdate.pending\",\"data\":\"x\",\"idempotencyKey\":\"m9\"}"),
            "online update record refused");
        expect_true(fs_refused_as_state(&dispatcher, "m10", "fs.rename",
            "{\"path\":\"RAM:x\",\"toPath\":\"Work:AmiCrab/OpenClawNode.prefs\",\"approved\":true,"
            "\"idempotencyKey\":\"m10\"}"), "rename onto prefs refused");
        expect_true(fs_refused_as_state(&dispatcher, "m11", "fs.rename",
            "{\"path\":\"Work:AmiCrab/OpenClaw.identity\",\"toPath\":\"RAM:id\",\"approved\":true,"
            "\"idempotencyKey\":\"m11\"}"), "rename of identity refused");
        expect_true(fs_refused_as_state(&dispatcher, "m12", "fs.writeFile",
            "{\"path\":\"Work:AmiCrab/OpenClawChat.credentials.terminalXYZ\",\"data\":\"x\","
            "\"idempotencyKey\":\"m12\"}"), "FFS-truncated credential name refused");
        expect_true(fs_refused_as_state(&dispatcher, "m13", "fs.mkdir",
            "{\"path\":\"Work:AmiCrab/OpenClaw.identity\",\"idempotencyKey\":\"m13\"}"),
            "mkdir shadowing identity refused");
        /* Ordinary files and drawers stay usable. */
        expect_true(!fs_refused_as_state(&dispatcher, "m14", "fs.readFile",
            "{\"path\":\"Work:AmiCrab/README.txt\"}"), "README readable");
        expect_true(!fs_refused_as_state(&dispatcher, "m15", "fs.listDir",
            "{\"path\":\"Work:AmiCrab\"}"), "install drawer listable");
        expect_true(!fs_refused_as_state(&dispatcher, "m16", "fs.hash",
            "{\"path\":\"Work:AmiCrab/OpenClawNode.new\"}"), "update upload target hashable");
        expect_true(!fs_refused_as_state(&dispatcher, "m17", "fs.readFile",
            "{\"path\":\"Work:OpenClaw.identity.d/notes\"}"), "only the last component counts");
    }
    expect_true(fs.write_calls == 0 && fs.rename_calls == 0 && fs.delete_calls == 0 && fs.mkdir_calls == 0,
        "no protected request reached the platform");
}

/* C-W5: conflicting approval fields resolve to deny, in any order. */
static void test_conflicting_approvals_deny(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static const char *const conflicts[] = {
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w1\",\"approval\":\"approved\",\"approved\":false}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w2\",\"approved\":false,\"approval\":\"approved\"}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w3\",\"approved\":true,\"approvalDecision\":\"deny\"}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w4\",\"approval\":\"denied\",\"approvalDecision\":\"allow-once\"}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w5\",\"approvalDecision\":\"allow-always\",\"approved\":true,\"approval\":\"denied\"}"
    };
    char out[2048];
    const char *json;
    unsigned int i;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    for (i = 0U; i < sizeof(conflicts) / sizeof(conflicts[0]); i++) {
        char id[4];
        id[0] = 'w'; id[1] = 'c'; id[2] = (char)('0' + i); id[3] = '\0';
        json = make_request(id, "fs.delete", conflicts[i]);
        expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
            request.approval == OC_NI_APPROVAL_DENIED, "conflicting approval parses as denied");
        expect_true(respond_request(&dispatcher, id, "fs.delete", conflicts[i], out, sizeof(out)) == OC_NI_OK &&
            contains(out, "\"message\":\"denied"), "conflicting approval refused");
    }
    expect_true(fs.delete_calls == 0, "no conflicting delete reached the platform");

    /* A Gateway approvalSource does not override an explicit denial. */
    expect_true(respond_request(&dispatcher, "w6", "system.run",
        "{\"command\":[\"delete\",\"RAM:y\"],\"rawCommand\":\"delete RAM:y\",\"runId\":\"w6\","
        "\"approvalSource\":\"ask-fallback\",\"approvalDecision\":\"deny\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"message\":\"denied") && fs.run_calls == 0, "approvalSource plus deny refused");
    /* Duplicate keys are malformed JSON and never run. */
    expect_true(respond_request(&dispatcher, "w7", "fs.delete",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w7\",\"approved\":false,\"approved\":true}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":false") && fs.delete_calls == 0,
        "duplicate approval key refused");
    /* Agreeing fields still approve. */
    expect_true(respond_request(&dispatcher, "w8", "fs.delete",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"w8\",\"approved\":true,\"approvalDecision\":\"allow-once\"}",
        out, sizeof(out)) == OC_NI_OK && fs.delete_calls == 1, "agreeing approvals still approve");
}

/* "<prefix><number>" (C89: no snprintf). */
static void text_with_number(char *out, size_t capacity, const char *prefix, unsigned int number)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, prefix);
    oc_buffer_append_ulong(&buffer, (unsigned long)number);
    if (!oc_buffer_finish(&buffer)) out[0] = '\0';
}

/* fs.writeFile params for path with the given approval fields and key. */
static void write_params(char *out, size_t capacity, const char *path, const char *fields, const char *key)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, "{\"path\":");
    oc_buffer_append_json_string(&buffer, path);
    oc_buffer_append_text(&buffer, ",\"data\":\"x\",");
    oc_buffer_append_text(&buffer, fields);
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, key);
    oc_buffer_append_char(&buffer, '}');
    if (!oc_buffer_finish(&buffer)) out[0] = '\0';
}

/* #16/C-M6: Companion.prefs and the owner's custom identity, credential
 * and token paths are closed to fs.* in both trust modes. */
static void test_custom_state_protected(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_dispatcher full;
    static char long_path[OC_NI_PATH_MAX + 8U];
    char out[2048];
    int trust;
    unsigned int i;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(oc_ni_dispatcher_protect_path(&dispatcher, "DH1:Keys/my.id") == 1 &&
        oc_ni_dispatcher_protect_path(&dispatcher, "Work:Private/tok") == 1 &&
        oc_ni_dispatcher_protect_path(&dispatcher, "PROGDIR:node.creds") == 1 &&
        oc_ni_dispatcher_protect_path(&dispatcher, "Work:Keys/averylongcustomcredentialfile.occr") == 1 &&
        oc_ni_dispatcher_protect_path(&dispatcher, "") == 1 &&
        oc_ni_dispatcher_protect_path(&dispatcher, NULL) == 1 &&
        dispatcher.protected_count == 4U && !dispatcher.protect_failed, "custom paths registered");
    for (trust = 0; trust < 2; trust++) {
        oc_ni_dispatcher_set_trust(&dispatcher, trust ? OC_NI_TRUST_TRUSTED : OC_NI_TRUST_SAFE);
        expect_true(fs_refused_as_state(&dispatcher, "p1", "fs.readFile",
            "{\"path\":\"ENVARC:OpenClaw/Companion.prefs\"}"), "ENVARC Companion.prefs read refused");
        expect_true(fs_refused_as_state(&dispatcher, "p2", "fs.writeFile",
            "{\"path\":\"ENV:OpenClaw/companion.PREFS\",\"data\":\"x\",\"overwrite\":true,"
            "\"approved\":true,\"idempotencyKey\":\"p2\"}"), "ENV Companion.prefs write refused");
        expect_true(fs_refused_as_state(&dispatcher, "p3", "fs.writeFile",
            "{\"path\":\"ENVARC:OpenClaw/Companion.prefs.tmp\",\"data\":\"x\",\"idempotencyKey\":\"p3\"}"),
            "Companion.prefs temp sibling refused");
        expect_true(fs_refused_as_state(&dispatcher, "p4", "fs.readFile",
            "{\"path\":\"DH1:Keys/my.id\"}"), "custom identity read refused");
        expect_true(fs_refused_as_state(&dispatcher, "p5", "fs.hash",
            "{\"path\":\"dh1:keys/MY.ID\"}"), "custom identity refused in any case");
        expect_true(fs_refused_as_state(&dispatcher, "p6", "fs.readFile",
            "{\"path\":\"Backup:Elsewhere/my.id\"}"), "same name through another volume refused");
        expect_true(fs_refused_as_state(&dispatcher, "p7", "fs.readFile",
            "{\"path\":\"DH1:Keys/my.id.bak\"}"), "custom identity sibling refused");
        expect_true(fs_refused_as_state(&dispatcher, "p8", "fs.readFile",
            "{\"path\":\"Work:Private/tok.2\"}"), "custom token slot refused");
        expect_true(fs_refused_as_state(&dispatcher, "p9", "fs.writeFile",
            "{\"path\":\"Work:Private/node.creds.terminal\",\"data\":\"x\",\"idempotencyKey\":\"p9\"}"),
            "terminal grant of custom credentials refused");
        expect_true(fs_refused_as_state(&dispatcher, "p10", "fs.writeFile",
            "{\"path\":\"Work:averylongcustomcredentialfile.bak\",\"data\":\"x\",\"idempotencyKey\":\"p10\"}"),
            "name FFS cuts to the long custom credential refused");
        expect_true(!fs_refused_as_state(&dispatcher, "p10b", "fs.readFile",
            "{\"path\":\"Work:tokABCDEFGHIJKLMNOPQRSTUVWXYZ0123\"}"),
            "long name that FFS does not cut to the token is another file");
        expect_true(fs_refused_as_state(&dispatcher, "p11", "fs.delete",
            "{\"path\":\"Work:Private\",\"approved\":true,\"idempotencyKey\":\"p11\"}"),
            "drawer above custom token not deletable");
        expect_true(fs_refused_as_state(&dispatcher, "p12", "fs.rename",
            "{\"path\":\"work:private\",\"toPath\":\"RAM:moved\",\"approved\":true,\"idempotencyKey\":\"p12\"}"),
            "drawer above custom token not renamable");
        expect_true(fs_refused_as_state(&dispatcher, "p13", "fs.rename",
            "{\"path\":\"RAM:x\",\"toPath\":\"Work:Any/node.creds\",\"approved\":true,\"idempotencyKey\":\"p13\"}"),
            "rename onto custom credentials refused");
        /* Neighbours stay usable. */
        expect_true(!fs_refused_as_state(&dispatcher, "p14", "fs.readFile",
            "{\"path\":\"DH1:Keys/my.idx\"}"), "longer name without a dot is another file");
        expect_true(!fs_refused_as_state(&dispatcher, "p15", "fs.listDir",
            "{\"path\":\"Work:Private\"}"), "drawer itself stays listable");
        expect_true(!fs_refused_as_state(&dispatcher, "p16", "fs.readFile",
            "{\"path\":\"Work:Privates/tok-notes\"}"), "similar drawer and name untouched");
        expect_true(!fs_refused_as_state(&dispatcher, "p17", "fs.delete",
            "{\"path\":\"Work:Priv\",\"approved\":true,\"idempotencyKey\":\"p17\"}"),
            "a prefix that is not a drawer above is not protected");
    }
    expect_true(fs.write_calls == 0 && fs.rename_calls == 0, "no protected write or rename reached the platform");

    /* Fail closed when the table is full or a path cannot be kept. */
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&full, &platform);
    for (i = 0U; i < OC_NI_PROTECTED_MAX; i++) {
        char path[32];
        text_with_number(path, sizeof(path), "Work:State/f", i);
        expect_true(oc_ni_dispatcher_protect_path(&full, path) == 1, "registration fits");
    }
    expect_true(!full.protect_failed, "a full table alone does not close fs.*");
    expect_true(respond_request(&full, "q0", "fs.readFile", "{\"path\":\"RAM:ok\"}", out, sizeof(out)) ==
        OC_NI_OK && !contains(out, "could not be protected"), "fs.* open while every path fits");
    expect_true(oc_ni_dispatcher_protect_path(&full, "Work:State/one-too-many") == 0 && full.protect_failed,
        "overflow refused");
    expect_true(respond_request(&full, "q1", "fs.readFile", "{\"path\":\"RAM:ok\"}", out, sizeof(out)) ==
        OC_NI_OK && contains(out, "could not be protected"), "overflow closes fs.*");
    expect_true(respond_request(&full, "q2", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true"), "non-fs commands keep working");
    oc_ni_dispatcher_init(&full, &platform);
    memset(long_path, 'a', sizeof(long_path) - 1U);
    memcpy(long_path, "Work:", 5U);
    long_path[sizeof(long_path) - 1U] = '\0';
    expect_true(oc_ni_dispatcher_protect_path(&full, long_path) == 0 && full.protect_failed,
        "overlong path refused and closes fs.*");
    oc_ni_dispatcher_init(&full, &platform);
    expect_true(oc_ni_dispatcher_protect_path(&full, "DH1:") == 0 && full.protect_failed,
        "path without a file name refused");
}

/* Trusted approval stub: counts calls, answers `answer`. */
typedef struct approval_probe {
    int calls;
    int answer;
    char summary[OC_NI_PATH_MAX * 2U + 48U];
} approval_probe;

static int probe_approval(void *user, const struct oc_ni_request *request, const char *summary)
{
    approval_probe *probe;
    probe = (approval_probe *)user;
    /* The dispatcher always passes the request it judges. */
    if (request != NULL) probe->calls++;
    strncpy(probe->summary, summary, sizeof(probe->summary) - 1U);
    probe->summary[sizeof(probe->summary) - 1U] = '\0';
    return probe->answer;
}

static int refused_for_trust(oc_ni_dispatcher *dispatcher, const char *id, const char *command,
    const char *params)
{
    static char out[2048];
    if (respond_request(dispatcher, id, command, params, out, sizeof(out)) != OC_NI_OK) return 0;
    return contains(out, "SAFE takes no caller approval");
}

/* #13/#16/#17: in SAFE a caller's approved:true does not authorise a
 * mutation of system command/startup locations or of the node's programs,
 * and a new file there needs the same; only a trusted approval does. */
static void test_sensitive_mutations_need_trusted_approval(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static approval_probe probe;
    static const char *const writes[] = {
        "C:Evil", "c:dir", "S:User-Startup", "dh0:s/startup-sequence", "SYS:WBStartup/Evil",
        "Workbench:Devs/DOSDrivers/X", "DEVS:Monitors/X", "LIBS:evil.library", "L:Evil-Handler",
        "ENVARC:Sys/x.prefs", "ENV:Sys/x.prefs", "REXX:evil.rexx", "DH0:Expansion/Evil",
        "DH0:Prefs/Env-Archive/x", "SYS:Rexxc/rx",
        "Work:AmiCrab/Start-OpenClawNode", "Work:AmiCrab/AmiCrab.info", "Work:AmiCrab/openclawnode",
        "PROGDIR:OpenClawStart"
    };
    char params[512];
    char out[2048];
    char id[8];
    unsigned int i;
    int before;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    for (i = 0U; i < sizeof(writes) / sizeof(writes[0]); i++) {
        text_with_number(id, sizeof(id), "s", i);
        write_params(params, sizeof(params), writes[i], "\"approved\":true", id);
        expect_true(refused_for_trust(&dispatcher, id, "fs.writeFile", params), writes[i]);
        text_with_number(id, sizeof(id), "o", i);
        write_params(params, sizeof(params), writes[i],
            "\"overwrite\":true,\"approval\":\"approved\",\"approvalDecision\":\"allow-once\"", id);
        expect_true(refused_for_trust(&dispatcher, id, "fs.writeFile", params), "overwrite refused too");
    }
    expect_true(refused_for_trust(&dispatcher, "s50", "fs.mkdir",
        "{\"path\":\"SYS:WBStartup\",\"idempotencyKey\":\"s50\"}"), "mkdir WBStartup refused");
    expect_true(refused_for_trust(&dispatcher, "s51", "fs.rename",
        "{\"path\":\"RAM:x\",\"toPath\":\"C:x\",\"approved\":true,\"idempotencyKey\":\"s51\"}"),
        "rename into C: refused");
    expect_true(refused_for_trust(&dispatcher, "s52", "fs.rename",
        "{\"path\":\"S:Startup-Sequence\",\"toPath\":\"RAM:x\",\"approved\":true,\"idempotencyKey\":\"s52\"}"),
        "rename out of S: refused");
    expect_true(refused_for_trust(&dispatcher, "s53", "fs.delete",
        "{\"path\":\"LIBS:x.library\",\"approved\":true,\"idempotencyKey\":\"s53\"}"), "delete in LIBS: refused");
    expect_true(refused_for_trust(&dispatcher, "s54", "app.update",
        "{\"version\":\"9\",\"approved\":true,\"idempotencyKey\":\"s54\",\"files\":[{\"name\":\"OpenClawNode\","
        "\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":1}]}"),
        "SAFE app.update with caller approval refused");
    expect_true(fs.write_calls == 0 && fs.mkdir_calls == 0 && fs.rename_calls == 0 && fs.delete_calls == 0 &&
        fs.update_calls == 0, "no sensitive request reached the platform");

    /* Ordinary places keep SAFE's rules. */
    expect_true(respond_request(&dispatcher, "n1", "fs.writeFile",
        "{\"path\":\"RAM:notes\",\"data\":\"x\",\"idempotencyKey\":\"n1\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fs.write_calls == 1, "new file in RAM: needs no approval");
    expect_true(!refused_for_trust(&dispatcher, "n2", "fs.writeFile",
        "{\"path\":\"Work:Cfiles/x\",\"data\":\"x\",\"idempotencyKey\":\"n2\"}"), "Cfiles is not C");
    expect_true(!refused_for_trust(&dispatcher, "n3", "fs.writeFile",
        "{\"path\":\"Work:Projects/C/x\",\"data\":\"x\",\"idempotencyKey\":\"n3\"}"),
        "a nested drawer called C is ordinary");
    expect_true(!refused_for_trust(&dispatcher, "n3b", "fs.writeFile",
        "{\"path\":\"Work:Some_really_long_drawer_name_here/x\",\"data\":\"x\",\"idempotencyKey\":\"n3b\"}"),
        "a long drawer starting with S is ordinary");
    expect_true(!refused_for_trust(&dispatcher, "n4", "fs.writeFile",
        "{\"path\":\"Work:AmiCrab/OpenClawNode.new\",\"data\":\"x\",\"idempotencyKey\":\"n4\"}"),
        "update upload stays possible");
    expect_true(!refused_for_trust(&dispatcher, "n5", "fs.readFile", "{\"path\":\"S:Startup-Sequence\"}") &&
        !refused_for_trust(&dispatcher, "n6", "fs.listDir", "{\"path\":\"SYS:WBStartup\"}"),
        "reading system locations is unchanged");
    expect_true(respond_request(&dispatcher, "n7", "fs.delete",
        "{\"path\":\"RAM:notes\",\"approved\":true,\"idempotencyKey\":\"n7\"}", out, sizeof(out)) == OC_NI_OK &&
        fs.delete_calls == 1, "ordinary approved delete still runs");

    /* A trusted approval allows exactly the request it saw. */
    memset(&probe, 0, sizeof(probe));
    probe.answer = 1;
    oc_ni_dispatcher_set_trusted_approval(&dispatcher, probe_approval, &probe);
    before = fs.write_calls;
    expect_true(respond_request(&dispatcher, "t1", "fs.writeFile",
        "{\"path\":\"C:Tool\",\"data\":\"x\",\"idempotencyKey\":\"t1\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fs.write_calls == before + 1 && probe.calls == 1 &&
        strcmp(probe.summary, "fs.writeFile C:Tool") == 0, "trusted approval allows a C: write");
    expect_true(respond_request(&dispatcher, "t2", "fs.rename",
        "{\"path\":\"RAM:a\",\"toPath\":\"S:b\",\"idempotencyKey\":\"t2\"}", out, sizeof(out)) == OC_NI_OK &&
        probe.calls == 2 && strcmp(probe.summary, "fs.rename RAM:a -> S:b") == 0, "rename summary names both");
    /* A deny in the request still wins, without asking. */
    expect_true(respond_request(&dispatcher, "t3", "fs.writeFile",
        "{\"path\":\"C:Tool2\",\"data\":\"x\",\"approvalDecision\":\"deny\",\"idempotencyKey\":\"t3\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"message\":\"denied") && probe.calls == 2,
        "deny wins over a trusted approval");
    probe.answer = 0;
    before = fs.write_calls;
    expect_true(respond_request(&dispatcher, "t4", "fs.writeFile",
        "{\"path\":\"C:Tool3\",\"data\":\"x\",\"approved\":true,\"idempotencyKey\":\"t4\"}", out, sizeof(out)) ==
        OC_NI_OK && contains(out, "the owner refused it") && fs.write_calls == before && probe.calls == 3,
        "owner refusal refuses");
    probe.answer = 2;
    expect_true(respond_request(&dispatcher, "t5", "fs.writeFile",
        "{\"path\":\"C:Tool4\",\"data\":\"x\",\"idempotencyKey\":\"t5\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false") && fs.write_calls == before, "only an explicit 1 approves");
    oc_ni_dispatcher_set_trusted_approval(&dispatcher, NULL, &probe);
    expect_true(dispatcher.trusted_approval == NULL && dispatcher.trusted_approval_user == NULL,
        "trusted approval removed");

    /* TRUSTED: the owner accepted every mutation. */
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    before = fs.write_calls;
    expect_true(respond_request(&dispatcher, "t6", "fs.writeFile",
        "{\"path\":\"C:Tool5\",\"data\":\"x\",\"idempotencyKey\":\"t6\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fs.write_calls == before + 1, "TRUSTED writes C: unchanged");
}

/* #16 review 3: code-bearing resources programs load on their own (BOOPSI
 * classes, locale drivers and catalogs, fonts, keymaps, printer drivers,
 * the parked drivers in SYS:Storage) are protected like C:/LIBS:; a deny
 * still wins, TRUSTED is unchanged, reads and lookalikes stay ordinary. */
static void test_resource_locations_need_trusted_approval(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static approval_probe probe;
    static const char *const writes[] = {
        "SYS:Classes/Gadgets/evil.gadget", "Workbench:classes/datatypes/x.datatype", "CLASSES:x.class",
        "LOCALE:Languages/deutsch.language", "locale:Catalogs/deutsch/x.catalog",
        "SYS:Locale/Catalogs/deutsch/Sys/workbench.catalog", "DH0:LOCALE/Countries/x.country",
        "FONTS:topaz/11", "Fonts:evil.font", "SYS:Fonts/x.font", "Work:fonts/x/8",
        "KEYMAPS:d", "keymaps:usa", "SYS:Keymaps/x", "PRINTERS:Evil",
        "SYS:Storage/DOSDrivers/PIPE", "DH0:storage/Monitors/x", "STORAGE:Keymaps/x",
        "SYS:Classes", "Workbench:Storage"
    };
    static const char *const ordinary[] = {
        "Work:FontsBackup/x", "Work:Projects/Fonts/x", "Work:Classesx/y", "RAM:Locale_old/x",
        "Work:Docs/Storage/x", "Work:MyKeymaps/x", "FONTSX:x", "Work:x.font"
    };
    char params[512];
    char out[2048];
    char id[8];
    unsigned int i;
    int before;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    for (i = 0U; i < sizeof(writes) / sizeof(writes[0]); i++) {
        text_with_number(id, sizeof(id), "r", i);
        write_params(params, sizeof(params), writes[i], "\"approved\":true", id);
        expect_true(refused_for_trust(&dispatcher, id, "fs.writeFile", params), writes[i]);
        text_with_number(id, sizeof(id), "ro", i);
        write_params(params, sizeof(params), writes[i],
            "\"overwrite\":true,\"approval\":\"approved\",\"approvalDecision\":\"allow-once\"", id);
        expect_true(refused_for_trust(&dispatcher, id, "fs.writeFile", params), "resource overwrite refused");
    }
    expect_true(refused_for_trust(&dispatcher, "rm1", "fs.mkdir",
        "{\"path\":\"SYS:Classes/Gadgets\",\"approved\":true,\"idempotencyKey\":\"rm1\"}"),
        "mkdir in SYS:Classes refused");
    expect_true(refused_for_trust(&dispatcher, "rm2", "fs.rename",
        "{\"path\":\"RAM:x\",\"toPath\":\"LOCALE:Languages/x.language\",\"approved\":true,"
        "\"idempotencyKey\":\"rm2\"}"), "rename into LOCALE: refused");
    expect_true(refused_for_trust(&dispatcher, "rm3", "fs.rename",
        "{\"path\":\"SYS:Storage/DOSDrivers/PIPE\",\"toPath\":\"RAM:x\",\"approved\":true,"
        "\"idempotencyKey\":\"rm3\"}"), "rename out of SYS:Storage refused");
    expect_true(refused_for_trust(&dispatcher, "rm4", "fs.delete",
        "{\"path\":\"FONTS:topaz.font\",\"approved\":true,\"idempotencyKey\":\"rm4\"}"),
        "delete in FONTS: refused");
    expect_true(refused_for_trust(&dispatcher, "rm5", "fs.delete",
        "{\"path\":\"KEYMAPS:d\",\"approvalSource\":\"auto-review\",\"idempotencyKey\":\"rm5\"}"),
        "delete in KEYMAPS: with auto-review refused");
    expect_true(fs.write_calls == 0 && fs.mkdir_calls == 0 && fs.rename_calls == 0 && fs.delete_calls == 0,
        "no resource mutation reached the platform");

    for (i = 0U; i < sizeof(ordinary) / sizeof(ordinary[0]); i++) {
        text_with_number(id, sizeof(id), "rn", i);
        write_params(params, sizeof(params), ordinary[i], "\"approved\":true", id);
        expect_true(!refused_for_trust(&dispatcher, id, "fs.writeFile", params), ordinary[i]);
    }
    expect_true(!refused_for_trust(&dispatcher, "rr1", "fs.readFile", "{\"path\":\"SYS:Classes/x.class\"}") &&
        !refused_for_trust(&dispatcher, "rr2", "fs.listDir", "{\"path\":\"LOCALE:Catalogs\"}") &&
        !refused_for_trust(&dispatcher, "rr3", "fs.listDir", "{\"path\":\"SYS:Storage\"}") &&
        !refused_for_trust(&dispatcher, "rr4", "fs.stat", "{\"path\":\"FONTS:topaz.font\"}"),
        "reading resource locations is unchanged");

    /* The assign itself is a volume root and cannot be changed at all. */
    expect_true(respond_request(&dispatcher, "rv1", "fs.writeFile",
        "{\"path\":\"FONTS:\",\"data\":\"x\",\"approved\":true,\"idempotencyKey\":\"rv1\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":false"), "FONTS: root refused");

    /* Fresh fake (its file table is small); SAFE again. */
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    /* Trusted approval allows; a deny wins before the owner is asked. */
    memset(&probe, 0, sizeof(probe));
    probe.answer = 1;
    oc_ni_dispatcher_set_trusted_approval(&dispatcher, probe_approval, &probe);
    before = fs.write_calls;
    expect_true(respond_request(&dispatcher, "rt1", "fs.writeFile",
        "{\"path\":\"SYS:Classes/Gadgets/x.gadget\",\"data\":\"x\",\"idempotencyKey\":\"rt1\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":true") && fs.write_calls == before + 1 &&
        probe.calls == 1 && strcmp(probe.summary, "fs.writeFile SYS:Classes/Gadgets/x.gadget") == 0,
        "trusted approval allows a SYS:Classes write");
    expect_true(respond_request(&dispatcher, "rt2", "fs.writeFile",
        "{\"path\":\"LOCALE:x\",\"data\":\"x\",\"approvalDecision\":\"deny\",\"idempotencyKey\":\"rt2\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"message\":\"denied") && probe.calls == 1 &&
        fs.write_calls == before + 1, "deny wins over a trusted approval for LOCALE:");
    oc_ni_dispatcher_set_trusted_approval(&dispatcher, NULL, NULL);

    /* TRUSTED: unchanged, the owner accepted every mutation; deny still wins. */
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    before = fs.write_calls;
    expect_true(respond_request(&dispatcher, "rt3", "fs.writeFile",
        "{\"path\":\"FONTS:new.font\",\"data\":\"x\",\"idempotencyKey\":\"rt3\"}", out, sizeof(out)) ==
        OC_NI_OK && contains(out, "\"ok\":true") && fs.write_calls == before + 1, "TRUSTED writes FONTS:");
    before = fs.delete_calls;
    expect_true(respond_request(&dispatcher, "rt4", "fs.delete",
        "{\"path\":\"SYS:Storage/x\",\"approved\":false,\"idempotencyKey\":\"rt4\"}", out, sizeof(out)) ==
        OC_NI_OK && contains(out, "\"ok\":false") && fs.delete_calls == before,
        "TRUSTED still honours a deny");
}

/* #17: repeated or escaped keys never decide a request. */
static void test_duplicate_and_escaped_keys(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static const char *const refused[] = {
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"d1\",\"approved\":true,\"approved\":false}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"d2\",\"approvalDecision\":\"allow-once\","
        "\"approvalDecision\":\"deny\"}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"d3\",\"approved\":true,\"appro\\u0076ed\":false}",
        "{\"path\":\"Work:x\",\"idempotencyKey\":\"d4\",\"appr\\u006fved\":true}",
        "{\"path\":\"Work:x\",\"p\\u0061th\":\"C:y\",\"approved\":true,\"idempotencyKey\":\"d5\"}",
        "{\"path\":\"Work:x\",\"path\":\"Work:y\",\"approved\":true,\"idempotencyKey\":\"d6\"}",
        "{\"path\":\"Work:x\",\"approved\":true,\"idempotencyKey\":\"d7\",\"\\u0069dempotencyKey\":\"z\"}",
        "{\"path\":\"Work:x\",\"approved\":true,\"idempotencyKey\":\"d8\","
        "\"kkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkA\":1,\"kkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkB\":2}"
    };
    static char frame[1024];
    char out[2048];
    const char *json;
    unsigned int i;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    for (i = 0U; i < sizeof(refused) / sizeof(refused[0]); i++) {
        char id[4];
        id[0] = 'd'; id[1] = 'k'; id[2] = (char)('0' + i); id[3] = '\0';
        json = make_request(id, "fs.delete", refused[i]);
        expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_PARSE_ERROR,
            "repeated or escaped key is malformed");
        expect_true(respond_request(&dispatcher, id, "fs.delete", refused[i], out, sizeof(out)) == OC_NI_OK &&
            contains(out, "\"ok\":false") && contains(out, id), "malformed request answered with an error");
    }
    expect_true(fs.delete_calls == 0, "no malformed delete reached the platform");

    /* In the run plan and in a manifest entry as well. */
    expect_true(respond_request(&dispatcher, "dp", "system.run",
        "{\"command\":[\"C:List\"],\"rawCommand\":\"C:List\",\"runId\":\"dp\",\"approved\":true,"
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"commandText\":\"C:Delete SYS:#? ALL\"}}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":false") && fs.run_calls == 0,
        "duplicate plan commandText refused");
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(respond_request(&dispatcher, "dm", "app.update",
        "{\"version\":\"9\",\"idempotencyKey\":\"dm\",\"files\":[{\"name\":\"OpenClawNode\",\"name\":\"AmiCrab\","
        "\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"size\":1}]}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\"ok\":false") && fs.update_calls == 0,
        "duplicate manifest name refused");
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_SAFE);

    /* Frame and payload: duplicates there are not answered at all. */
    strcpy(frame, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"de\","
        "\"nodeId\":\"amiga-node\",\"command\":\"device.info\",\"command\":\"fs.delete\","
        "\"paramsJSON\":\"{\\\"path\\\":\\\"Work:x\\\",\\\"approved\\\":true,\\\"idempotencyKey\\\":\\\"de\\\"}\"}}");
    expect_true(oc_ni_parse_request(frame, strlen(frame), &request) == OC_NI_PARSE_ERROR,
        "duplicate envelope command refused");
    strcpy(frame, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"p\\u0061yload\":{},"
        "\"payload\":{\"id\":\"df\",\"nodeId\":\"amiga-node\",\"command\":\"device.info\"}}");
    expect_true(oc_ni_parse_request(frame, strlen(frame), &request) == OC_NI_PARSE_ERROR,
        "escaped frame key refused");
    {
        char cancel_id[OC_NI_ID_MAX];
        static const char cancel_dup[] = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\","
            "\"payload\":{\"invokeId\":\"a\",\"invokeId\":\"b\"}}";
        static const char cancel_ok[] = "{\"type\":\"event\",\"event\":\"node.invoke.cancel\","
            "\"payload\":{\"invokeId\":\"a\"}}";
        expect_true(oc_ni_parse_cancel(cancel_dup, strlen(cancel_dup), cancel_id, sizeof(cancel_id)) ==
            OC_NI_PARSE_ERROR, "repeated invokeId refused");
        expect_true(oc_ni_parse_cancel(cancel_ok, strlen(cancel_ok), cancel_id, sizeof(cancel_id)) == OC_NI_OK &&
            strcmp(cancel_id, "a") == 0, "single invokeId still cancels");
    }

    /* Honest keys, including ones with escaped non-identifier characters
     * and long keys that differ early, still parse. */
    json = make_request("dg", "fs.readFile",
        "{\"path\":\"Work:x\",\"note\\n\":1,\"q\\\"uote\":2,"
        "\"Akkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkk\":1,\"Bkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkk\":2}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        strcmp(request.path, "Work:x") == 0, "honest keys parse");
    json = make_request("dh", "fs.delete",
        "{\"path\":\"Work:x\",\"approved\":true,\"idempotencyKey\":\"dh\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        request.approval == OC_NI_APPROVAL_APPROVED, "single approval still parses");
}

/* ------------------------------------------------ C-H2 / C-M1: bounded run */

static void test_run_timeout_units(void)
{
    static oc_ni_request request;
    const char *json;
    json = make_request("t1", "system.run", "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"timeoutMs\":5000}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "run with timeout parses");
    expect_true(request.run_timeout_ms == 5000UL && request.timeout_ms == 0UL, "params timeoutMs is the run limit");
    expect_true(oc_ni_run_timeout_ms(&request) == 5000UL, "run limit from params");
    /* The envelope is the Gateway's wait: the run ends a margin before it (M1). */
    request.timeout_ms = 9000UL;
    expect_true(oc_ni_run_timeout_ms(&request) == 9000UL - OC_NI_RUN_REPLY_MARGIN_MS,
        "envelope minus margin wins over a longer params limit");
    request.timeout_ms = 60000UL;
    expect_true(oc_ni_run_timeout_ms(&request) == 5000UL, "smaller params limit wins");
    request.timeout_ms = OC_NI_RUN_REPLY_MARGIN_MS + OC_NI_RUN_TIMEOUT_MIN_MS;
    expect_true(oc_ni_run_timeout_ms(&request) == OC_NI_RUN_TIMEOUT_MIN_MS, "shortest usable envelope");
    request.timeout_ms = OC_NI_RUN_REPLY_MARGIN_MS + OC_NI_RUN_TIMEOUT_MIN_MS - 1UL;
    expect_true(oc_ni_run_timeout_ms(&request) == 0UL, "envelope too short: no limit (refused)");
    request.timeout_ms = 1UL;
    expect_true(oc_ni_run_timeout_ms(&request) == 0UL, "tiny envelope refused");
    request.timeout_ms = 9000UL;
    request.run_timeout_ms = 0UL;
    expect_true(oc_ni_run_timeout_ms(&request) == 9000UL - OC_NI_RUN_REPLY_MARGIN_MS, "envelope limit alone");
    request.timeout_ms = (unsigned long)-1;
    expect_true(oc_ni_run_timeout_ms(&request) == OC_NI_RUN_TIMEOUT_DEFAULT_MS, "huge envelope keeps the default");
    request.timeout_ms = 0UL;
    expect_true(oc_ni_run_timeout_ms(&request) == OC_NI_RUN_TIMEOUT_DEFAULT_MS, "default limit without any");
    request.run_timeout_ms = 1UL;
    expect_true(oc_ni_run_timeout_ms(&request) == OC_NI_RUN_TIMEOUT_MIN_MS, "limit clamped up");
    request.run_timeout_ms = 999999999UL;
    expect_true(oc_ni_run_timeout_ms(&request) == OC_NI_RUN_TIMEOUT_MAX_MS, "limit clamped down");
    /* timeoutMs of another command stays the envelope's business. */
    json = make_request("t2", "device.info", "{\"timeoutMs\":5000}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        request.run_timeout_ms == 0UL, "params timeoutMs ignored outside system.run");
    json = make_request("t3", "system.run", "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"timeoutMs\":\"soon\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_WRONG_TYPE, "non-numeric timeoutMs refused");
    json = make_request("t4", "device.info", "{\"timeoutTicks\":4294967295}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        request.timeout_ms >= 4294967295UL, "huge tick count saturates or fits");
}

/* A child that never ends must not hold the supervisor beyond its bound. */
static void test_run_watch_bounded(void)
{
    oc_ni_run_watch watch;
    oc_ni_run_step step;
    unsigned long now;
    unsigned int breaks;
    /* Blocking child: always alive, never writes its completion record. */
    oc_ni_run_watch_start(&watch, 5000UL, 1000UL);
    breaks = 0U;
    step = OC_NI_RUN_STEP_WAIT;
    for (now = 1000UL; now < 1000UL + 60000UL; now += 250UL) {
        step = oc_ni_run_watch_poll(&watch, now, 0, 1, 0, 0);
        if (step == OC_NI_RUN_STEP_BREAK) {
            breaks++;
            expect_true(now - 1000UL >= 5000UL && now - 1000UL < 5250UL, "break at the limit");
        }
        if (step == OC_NI_RUN_STEP_ABANDON || step == OC_NI_RUN_STEP_DONE) break;
    }
    expect_true(step == OC_NI_RUN_STEP_ABANDON, "blocking child abandoned");
    expect_true(breaks == 1U, "break sent exactly once");
    expect_true(now - 1000UL <= 5000UL + OC_NI_RUN_BREAK_GRACE_MS + 250UL, "wait bounded by limit + grace");
    expect_true(watch.timed_out && !watch.cancelled, "abandoned run counts as timed out");
    expect_true(oc_ni_run_watch_poll(&watch, now + 250UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_DONE, "finished watch stays finished");

    /* Child that honours the break. */
    oc_ni_run_watch_start(&watch, 2000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, 250UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_WAIT, "running child waits");
    expect_true(oc_ni_run_watch_poll(&watch, 2000UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_BREAK, "break at expiry");
    expect_true(oc_ni_run_watch_poll(&watch, 2250UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_WAIT, "grace waits");
    expect_true(oc_ni_run_watch_poll(&watch, 2500UL, 0, 0, 1, 0) == OC_NI_RUN_STEP_DONE, "broken child ends");
    expect_true(watch.timed_out, "ended after break still timed out");

    /* Normal completion through the record, before the limit. */
    oc_ni_run_watch_start(&watch, 2000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, 250UL, 0, 0, 0, 0) == OC_NI_RUN_STEP_WAIT, "not yet started waits");
    expect_true(oc_ni_run_watch_poll(&watch, 500UL, 1, 0, 1, 0) == OC_NI_RUN_STEP_DONE, "record ends the run");
    expect_true(!watch.timed_out && !watch.cancelled, "normal completion not timed out");

    /* Seen alive, then gone without a record (script broken by a stray break). */
    oc_ni_run_watch_start(&watch, 2000UL, 0UL);
    (void)oc_ni_run_watch_poll(&watch, 250UL, 0, 1, 0, 0);
    expect_true(oc_ni_run_watch_poll(&watch, 500UL, 0, 0, 0, 0) == OC_NI_RUN_STEP_DONE, "vanished child ends the run");

    /* Cancel: break at once, ignores later cancels, bounded grace. */
    oc_ni_run_watch_start(&watch, 60000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, 250UL, 0, 1, 0, 1) == OC_NI_RUN_STEP_BREAK, "cancel breaks at once");
    expect_true(oc_ni_run_watch_poll(&watch, 500UL, 0, 1, 0, 1) == OC_NI_RUN_STEP_WAIT, "no second break");
    expect_true(oc_ni_run_watch_poll(&watch, 250UL + OC_NI_RUN_BREAK_GRACE_MS, 0, 1, 0, 1) == OC_NI_RUN_STEP_ABANDON,
        "cancelled blocking child abandoned after grace");
    expect_true(watch.cancelled && !watch.timed_out, "cancel recorded");

    /* Never seen, output released: ends only after the start window. */
    oc_ni_run_watch_start(&watch, 60000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, OC_NI_RUN_START_WINDOW_MS - 1UL, 0, 0, 1, 0) == OC_NI_RUN_STEP_WAIT,
        "unseen released child waits inside the start window");
    expect_true(oc_ni_run_watch_poll(&watch, OC_NI_RUN_START_WINDOW_MS, 0, 0, 1, 0) == OC_NI_RUN_STEP_DONE &&
        !watch.timed_out && watch.unseen_ended, "unseen released child ends after the start window");
    oc_ni_run_watch_start(&watch, 60000UL, 0UL);
    (void)oc_ni_run_watch_poll(&watch, 250UL, 0, 1, 0, 0);
    expect_true(oc_ni_run_watch_poll(&watch, OC_NI_RUN_START_WINDOW_MS + 250UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_WAIT,
        "seen child is not ended by the start window");
    oc_ni_run_watch_start(&watch, 60000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, OC_NI_RUN_START_WINDOW_MS + 250UL, 0, 1, 1, 0) == OC_NI_RUN_STEP_WAIT,
        "a released output while the child is found ends nothing");

    /* Clock wrap between start and expiry. */
    oc_ni_run_watch_start(&watch, 1000UL, (unsigned long)-500);
    expect_true(oc_ni_run_watch_poll(&watch, 100UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_WAIT, "wrap: not yet expired");
    expect_true(oc_ni_run_watch_poll(&watch, 500UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_BREAK, "wrap: expires on time");
}

/* H1: a child that is never found is no evidence of an end. */
static void test_run_watch_never_found(void)
{
    oc_ni_run_watch watch;
    oc_ni_run_step step;
    unsigned long now;
    unsigned int breaks;
    oc_ni_run_watch_start(&watch, 10000UL, 0UL);
    breaks = 0U;
    step = OC_NI_RUN_STEP_WAIT;
    for (now = 0UL; now <= 10000UL + OC_NI_RUN_BREAK_GRACE_MS + 1000UL; now += 250UL) {
        step = oc_ni_run_watch_poll(&watch, now, 0, 0, 0, 0);
        if (step == OC_NI_RUN_STEP_DONE) break;
        if (step == OC_NI_RUN_STEP_BREAK) breaks++;
        if (step == OC_NI_RUN_STEP_ABANDON) break;
    }
    expect_true(step == OC_NI_RUN_STEP_ABANDON, "never found child is abandoned, never DONE");
    expect_true(now >= 10000UL + OC_NI_RUN_BREAK_GRACE_MS, "never found: no early end at the start window");
    expect_true(now <= 10000UL + OC_NI_RUN_BREAK_GRACE_MS + OC_NI_RUN_POLL_MS, "never found: still bounded");
    expect_true(breaks == 1U && watch.timed_out && !watch.unseen_ended, "never found: broken once, timed out");

    /* After the break, not finding a never seen child still proves nothing. */
    oc_ni_run_watch_start(&watch, 1000UL, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, 1000UL, 0, 0, 0, 0) == OC_NI_RUN_STEP_BREAK, "unseen: break at limit");
    expect_true(oc_ni_run_watch_poll(&watch, 1250UL, 0, 0, 0, 0) == OC_NI_RUN_STEP_WAIT,
        "unseen: not found after the break is no end");
    expect_true(oc_ni_run_watch_poll(&watch, 1000UL + OC_NI_RUN_BREAK_GRACE_MS, 0, 0, 0, 0) == OC_NI_RUN_STEP_ABANDON,
        "unseen: abandoned after the grace");

    /* Disconnect / shutdown arrive as cancel: the next poll breaks. */
    oc_ni_run_watch_start(&watch, OC_NI_RUN_TIMEOUT_MAX_MS, 0UL);
    expect_true(oc_ni_run_watch_poll(&watch, 250UL, 0, 1, 0, 0) == OC_NI_RUN_STEP_WAIT, "connected: keeps running");
    expect_true(oc_ni_run_watch_poll(&watch, 500UL, 0, 1, 0, 1) == OC_NI_RUN_STEP_BREAK,
        "lost connection breaks at the next poll");
    expect_true(oc_ni_run_watch_poll(&watch, 500UL + OC_NI_RUN_BREAK_GRACE_MS, 0, 1, 0, 1) == OC_NI_RUN_STEP_ABANDON &&
        watch.cancelled && !watch.timed_out, "lost connection: bounded by the grace, not the limit");
}

/* Platform double: simulates the native supervisor with a virtual clock. */
typedef struct bounded_fake {
    int calls;
    unsigned long last_timeout;
    char last_command[OC_NI_CMDLINE_MAX];
    int cwd_given;
    char last_cwd[OC_NI_CONTEXT_MAX];
    int mode;           /* 0 exits 0, 1 blocks forever, 2 ends on break, 3 cancelled, 4 exits 5,
                         * 5 returns `inject` as it is */
    unsigned long elapsed;
    int breaks;
    oc_ni_run_outcome inject;
} bounded_fake;

static int fake_run_bounded(void *user, const char *command_line, const char *cwd,
    unsigned long timeout_ms, char *out, size_t cap, size_t *len, oc_ni_run_outcome *outcome)
{
    bounded_fake *fake;
    oc_ni_run_watch watch;
    oc_ni_run_step step;
    unsigned long now;
    fake = (bounded_fake *)user;
    fake->calls++;
    fake->last_timeout = timeout_ms;
    strncpy(fake->last_command, command_line, sizeof(fake->last_command) - 1U);
    fake->cwd_given = cwd != NULL;
    fake->last_cwd[0] = '\0';
    if (cwd != NULL) {
        strncpy(fake->last_cwd, cwd, sizeof(fake->last_cwd) - 1U);
        fake->last_cwd[sizeof(fake->last_cwd) - 1U] = '\0';
    }
    fake->breaks = 0;
    if (fake->mode == 5) {
        *outcome = fake->inject;
        strcpy(out, "out");
        *len = 3U;
        (void)cap;
        return 0;
    }
    oc_ni_run_watch_start(&watch, timeout_ms, 0UL);
    step = OC_NI_RUN_STEP_WAIT;
    for (now = 0UL; ; now += 250UL) {
        int alive;
        int rc_ready;
        alive = 1;
        rc_ready = 0;
        if ((fake->mode == 0 || fake->mode == 4) && now >= 500UL) { alive = 0; rc_ready = 1; }
        if (fake->mode == 2 && fake->breaks > 0) alive = 0;
        step = oc_ni_run_watch_poll(&watch, now, rc_ready, alive, !alive, fake->mode == 3 && now >= 750UL);
        if (step == OC_NI_RUN_STEP_BREAK) fake->breaks++;
        if (step == OC_NI_RUN_STEP_DONE || step == OC_NI_RUN_STEP_ABANDON) break;
        if (now > 10UL * OC_NI_RUN_TIMEOUT_MAX_MS) return 1; /* would be unbounded */
    }
    fake->elapsed = now;
    outcome->timed_out = watch.timed_out;
    outcome->cancelled = watch.cancelled;
    outcome->abandoned = step == OC_NI_RUN_STEP_ABANDON;
    outcome->has_exit_code = step == OC_NI_RUN_STEP_DONE && !watch.broken;
    outcome->exit_code = fake->mode == 4 ? 5L : 0L;
    if (fake->mode == 2) {
        strcpy(out, "partial");
        *len = 7U;
    } else if (cap > 4U) {
        strcpy(out, outcome->abandoned ? "" : "done");
        *len = strlen(out);
    }
    return 0;
}

static void test_bounded_system_run(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);

    fake.mode = 0;
    expect_true(respond_request(&dispatcher, "b1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b1\",\"timeoutMs\":4000}", out, sizeof(out)) == OC_NI_OK,
        "bounded run answered");
    expect_true(fake.calls == 1 && fake.last_timeout == 4000UL && strcmp(fake.last_command, "Wait 600") == 0,
        "bounded callback gets the limit");
    expect_true(contains(out, "\\\"exitCode\\\":0,\\\"timedOut\\\":false,\\\"success\\\":true"), "normal run result");

    fake.mode = 1;
    expect_true(respond_request(&dispatcher, "b2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b2\",\"timeoutMs\":2000}", out, sizeof(out)) == OC_NI_OK,
        "blocking run answered");
    expect_true(fake.breaks == 1 && fake.elapsed <= 2000UL + OC_NI_RUN_BREAK_GRACE_MS + 250UL, "blocking run bounded");
    expect_true(contains(out, "\"ok\":true") &&
        contains(out, "\\\"exitCode\\\":null,\\\"timedOut\\\":true,\\\"success\\\":false"), "timedOut:true reported");
    expect_true(contains(dispatcher.audit, "timeout, still running"), "abandoned run audited");

    fake.mode = 2;
    expect_true(respond_request(&dispatcher, "b3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b3\"}", out, sizeof(out)) == OC_NI_OK,
        "broken run answered");
    expect_true(fake.last_timeout == OC_NI_RUN_TIMEOUT_DEFAULT_MS, "default limit without timeoutMs");
    expect_true(contains(out, "\\\"timedOut\\\":true") && contains(out, "partial"), "partial output kept");
    expect_true(contains(dispatcher.audit, "timeout") && !contains(dispatcher.audit, "still running"),
        "ended run audited as timeout");

    fake.mode = 3;
    expect_true(respond_request(&dispatcher, "b4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b4\"}", out, sizeof(out)) == OC_NI_OK,
        "cancelled run answered");
    expect_true(contains(out, "\"ok\":false") && contains(out, "\"code\":\"ABORTED\""), "cancel reported as ABORTED");

    fake.mode = 4;
    expect_true(respond_request(&dispatcher, "b5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Fail\",\"idempotencyKey\":\"b5\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\\\"exitCode\\\":5,\\\"timedOut\\\":false,\\\"success\\\":false"), "exit code kept");

    /* Replay of a timed-out run is not run again, and says so. */
    fake.mode = 1;
    expect_true(respond_request(&dispatcher, "b6", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b2\"}", out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 5 && contains(out, "idempotent-replay"), "timed-out run not replayed");
    expect_true(contains(out, "\"ok\":false") && contains(out, "\"code\":\"TIMEOUT\"") &&
        !contains(out, "success"), "timed-out replay is no success");
    expect_true(respond_request(&dispatcher, "b7", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b4\"}", out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 5 && contains(out, "\"code\":\"ABORTED\"") && contains(out, "idempotent-replay"),
        "cancelled replay reports the cancel");
    expect_true(respond_request(&dispatcher, "b8", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"b1\"}", out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 5 && contains(out, "\"ok\":true") && contains(out, "idempotent-replay"),
        "replay of a normal run unchanged");

    /* One shell line: a line break would hide a second command. */
    expect_true(respond_request(&dispatcher, "n1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Echo a\\nDelete RAM:x\",\"idempotencyKey\":\"n1\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST") && fake.calls == 5,
        "multi-line raw command refused");
    expect_true(respond_request(&dispatcher, "n2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Echo a\",\"idempotencyKey\":\"n2\","
        "\"systemRunPlan\":{\"commandText\":\"Echo a\\rDelete RAM:x\"}}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST") && fake.calls == 5,
        "multi-line plan refused");
    expect_true(respond_request(&dispatcher, "n3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\" .KEY x\",\"idempotencyKey\":\"n3\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST") && fake.calls == 5,
        "directive line refused by the dispatcher");
    expect_true(respond_request(&dispatcher, "n4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Ask x +\",\"idempotencyKey\":\"n4\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST") && fake.calls == 5,
        "continuation line refused by the dispatcher");
    expect_true(respond_request(&dispatcher, "n5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Echo \\u009b2J\",\"idempotencyKey\":\"n5\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST") && fake.calls == 5,
        "C1 (CSI) refused by the dispatcher");
    expect_true(respond_request(&dispatcher, "n6", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\".BRA {\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "INVALID_REQUEST"),
        "prepare refuses what run refuses");

    /* M1: an envelope too short for limit + margin never starts a run. */
    expect_true(respond_request_envelope(&dispatcher, "d1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"d1\"}",
        OC_NI_RUN_REPLY_MARGIN_MS + OC_NI_RUN_TIMEOUT_MIN_MS - 1UL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "INVALID_REQUEST") && contains(out, "timeoutMs") && fake.calls == 5,
        "too short envelope refused before launch");
    fake.mode = 0;
    expect_true(respond_request_envelope(&dispatcher, "d2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"d2\",\"timeoutMs\":60000}",
        OC_NI_RUN_REPLY_MARGIN_MS + 2500UL, out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 6 && fake.last_timeout == 2500UL, "run ends a margin before the envelope");
    fake.calls = 5; /* keep the counts below as they were */

    /* SAFE: the bound changes nothing about admission. */
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_SAFE);
    expect_true(respond_request_envelope(&dispatcher, "s0", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":\"s0\"}",
        2000UL, out, sizeof(out)) == OC_NI_OK && contains(out, "timeoutMs") && fake.calls == 5,
        "SAFE allow-listed run with a short envelope refused, not started");
    expect_true(respond_request(&dispatcher, "s1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"s1\",\"timeoutMs\":2000}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "approval-required") && fake.calls == 5, "SAFE unapproved run never starts");
    expect_true(respond_request(&dispatcher, "s2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"s2\",\"approved\":true,\"approvalDecision\":\"deny\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "PERMISSION_DENIED") && fake.calls == 5,
        "SAFE deny still wins");
    expect_true(respond_request(&dispatcher, "s3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"s3\",\"approved\":true,"
        "\"systemRunPlan\":{\"commandText\":\"Wait 1\"}}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "approval-plan-mismatch") && fake.calls == 5,
        "SAFE plan mismatch still refused");
    fake.mode = 0;
    expect_true(respond_request(&dispatcher, "s4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":\"s4\"}", out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 6 && contains(out, "\\\"success\\\":true"), "SAFE allow-listed run uses the bound");
    expect_true(respond_request(&dispatcher, "s5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"s5\",\"approved\":true,\"approvalDecision\":\"allow-once\","
        "\"systemRunPlan\":{\"commandText\":\"Wait 600\"},\"timeoutMs\":1500}", out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 7 && fake.last_timeout == 1500UL && strcmp(fake.last_command, "Wait 600") == 0,
        "SAFE approved run runs the plan under its limit");
}

/* M5: one rule for the dispatcher and the native layer. */
/*
 * #14 (native run-execute): the native lifecycle test's own system.run
 * requests, built exactly as tests/test_node_platform_amiga.c builds them
 * (envelope id, nodeId, timeoutMs and idempotencyKey; no params key),
 * replayed against the bounded dispatcher. With the old 5000 ms envelope
 * every one is refused before launch (the emulator's "native lifecycle
 * failed at run-execute"); with OC_TEST_NATIVE_RUN_ENVELOPE_MS each starts
 * with its own params limit - the native bounds stay what they were.
 */
static oc_ni_result respond_native_shaped(oc_ni_dispatcher *dispatcher, const char *id, const char *command,
    const char *params, unsigned long envelope_timeout_ms, char *out, size_t out_capacity)
{
    static oc_ni_request request;
    oc_buffer buffer;
    size_t out_length;
    int needs_snapshot;
    oc_buffer_init(&buffer, request_json, sizeof(request_json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":\"amiga-native-test\",\"command\":");
    oc_buffer_append_json_string(&buffer, command);
    oc_buffer_append_text(&buffer, ",\"timeoutMs\":");
    oc_buffer_append_ulong(&buffer, envelope_timeout_ms);
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"paramsJSON\":");
    oc_buffer_append_json_string(&buffer, params);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) request_json[0] = '\0';
    out[0] = '\0';
    return oc_ni_respond(dispatcher, request_json, strlen(request_json), &request, &needs_snapshot,
        out, out_capacity, &out_length);
}

static void test_native_harness_run_envelope(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    static const char exec_params[] =
        "{\"command\":[\"Echo\",\"NODE-RUN-OK\"],\"rawCommand\":\"Echo NODE-RUN-OK\",\"approvalDecision\":\"allow-once\","
        "\"systemRunPlan\":{\"commandText\":\"Echo NODE-RUN-OK\"}}";
    static const char wait_params[] =
        "{\"command\":[\"Wait\",\"600\"],\"rawCommand\":\"Wait 600\",\"timeoutMs\":2000,"
        "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Wait 600\"}}";
    static const char rc_params[] =
        "{\"command\":[\"Echo\",\"RC-OK\"],\"rawCommand\":\"Echo RC-OK\",\"timeoutMs\":5000,"
        "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Echo RC-OK\"}}";
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    /* As the native test: default trust, nothing set. */
    oc_ni_dispatcher_init(&dispatcher, &platform);

    /* The failure as seen on the emulator: refused, nothing started. */
    expect_true(respond_native_shaped(&dispatcher, "old-exec", "system.run", exec_params,
        OC_TEST_NATIVE_FILE_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false") && contains(out, "timeoutMs") && fake.calls == 0,
        "native #14: 5000 ms envelope refuses the approved run (cause of run-execute)");

    expect_true(respond_native_shaped(&dispatcher, "run-prep", "system.run.prepare",
        "{\"command\":[\"Echo\",\"NODE-RUN-OK\"],\"rawCommand\":\"Echo NODE-RUN-OK\"}",
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"plan\\\""),
        "native #14: prepare with the run envelope");
    fake.mode = 0;
    expect_true(respond_native_shaped(&dispatcher, "run-exec", "system.run", exec_params,
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && fake.calls == 1 && strcmp(fake.last_command, "Echo NODE-RUN-OK") == 0 &&
        fake.last_timeout == OC_TEST_NATIVE_RUN_ENVELOPE_MS - OC_NI_RUN_REPLY_MARGIN_MS,
        "native #14: allow-once run-execute starts, bounded by envelope minus margin");
    fake.mode = 1;
    expect_true(respond_native_shaped(&dispatcher, "run-wait", "system.run", wait_params,
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 2 && fake.last_timeout == 2000UL && contains(out, "\\\"timedOut\\\":true"),
        "native #14: run-timeout keeps its 2000 ms limit");
    fake.mode = 0;
    expect_true(respond_native_shaped(&dispatcher, "run-rc", "system.run", rc_params,
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        fake.calls == 3 && fake.last_timeout == OC_TEST_NATIVE_RUN_PARAMS_MAX_MS &&
        contains(out, "\\\"exitCode\\\":0,\\\"timedOut\\\":false"),
        "native #14: run-exit-code keeps its 5000 ms limit");
    /* SAFE ask:off is the absolute C:Version only (C-H1, #13): the native
     * test's former bare "version" is refused, nothing starts. */
    expect_true(respond_native_shaped(&dispatcher, "err-3-bare", "system.run",
        "{\"command\":[\"version\"],\"rawCommand\":\"version\"}",
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false") && contains(out, "approval-required") && fake.calls == 3,
        "native #14: bare version without approval refused (fail-closed allow-list)");
    expect_true(respond_native_shaped(&dispatcher, "err-3", "system.run",
        "{\"command\":[\"C:Version\"],\"rawCommand\":\"C:Version\"}",
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true") && contains(out, "exitCode") && fake.calls == 4,
        "native #14: SAFE allow-listed C:Version without approval served");
    /* Approvals are unchanged: no decision, no run. */
    expect_true(respond_native_shaped(&dispatcher, "no-appr", "system.run",
        "{\"command\":[\"Echo\",\"X\"],\"rawCommand\":\"Echo X\"}",
        OC_TEST_NATIVE_RUN_ENVELOPE_MS, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false") && fake.calls == 4,
        "native #14: unapproved non-allow-listed run still refused");
}

static void test_run_line_rules(void)
{
    expect_true(oc_ni_run_line_ok("C:List RAM:"), "plain line ok");
    expect_true(oc_ni_run_line_ok("\tEcho \"a+b\""), "tab and inner '+' ok");
    expect_true(oc_ni_run_line_ok("Echo a.b ."), "dots inside the line ok");
    expect_true(oc_ni_run_line_ok("Echo \xc3\xbc\xc2\xa0x"), "UTF-8 Latin-1 range text ok");
    expect_true(!oc_ni_run_line_ok(""), "empty refused");
    expect_true(!oc_ni_run_line_ok(" \t "), "blank refused");
    expect_true(!oc_ni_run_line_ok(NULL), "NULL refused");
    expect_true(!oc_ni_run_line_ok(".KEY a"), "leading directive refused");
    expect_true(!oc_ni_run_line_ok("  \t.BRA {"), "indented directive refused");
    expect_true(!oc_ni_run_line_ok("Ask x +"), "trailing continuation refused");
    expect_true(!oc_ni_run_line_ok("Ask x+ \t"), "continuation before blanks refused");
    expect_true(!oc_ni_run_line_ok("Echo a\nDelete x"), "LF refused");
    expect_true(!oc_ni_run_line_ok("Echo a\rDelete x"), "CR refused");
    expect_true(!oc_ni_run_line_ok("Echo \x1b[2J"), "ESC refused");
    expect_true(!oc_ni_run_line_ok("Echo \x7f"), "DEL refused");
    expect_true(!oc_ni_run_line_ok("Echo \x9b" "2J"), "raw CSI refused");
    expect_true(!oc_ni_run_line_ok("Echo \xc2\x85"), "UTF-8 NEL (C1) refused");
    expect_true(!oc_ni_run_line_ok("Echo \x80"), "0x80 refused");
    expect_true(!oc_ni_run_line_ok("Echo \x9f"), "0x9F refused");
    expect_true(oc_ni_run_line_ok("Echo \xa0"), "0xA0 ok");
}

/* M3 and replay: every way a bounded run can end, as the Gateway sees it. */
static void test_run_outcome_mapping(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    static char replay[4096];
    struct {
        const char *key;
        int has_exit_code;
        long exit_code;
        int timed_out;
        int cancelled;
        int abandoned;
        const char *expect;
        const char *replay_expect;
    } cases[] = {
        /* #55: a replay of a run that ended carries the same fields. */
        { "m1", 1, 0L, 0, 0, 0, "\\\"exitCode\\\":0,\\\"timedOut\\\":false,\\\"success\\\":true",
          "\\\"exitCode\\\":0,\\\"timedOut\\\":false,\\\"success\\\":true,\\\"stdout\\\":\\\"\\\"" },
        { "m2", 1, 7L, 0, 0, 0, "\\\"exitCode\\\":7,\\\"timedOut\\\":false,\\\"success\\\":false",
          "\\\"exitCode\\\":7,\\\"timedOut\\\":false,\\\"success\\\":false,\\\"stdout\\\":\\\"\\\"" },
        { "m3", 1, -3L, 0, 0, 0, "\\\"exitCode\\\":-3,\\\"timedOut\\\":false,\\\"success\\\":false",
          "\\\"exitCode\\\":-3,\\\"timedOut\\\":false,\\\"success\\\":false,\\\"stdout\\\":\\\"\\\"" },
        { "m4", 0, 0L, 0, 0, 0, "\\\"exitCode\\\":null,\\\"timedOut\\\":false,\\\"success\\\":false",
          "\\\"exitCode\\\":null,\\\"timedOut\\\":false,\\\"success\\\":false,\\\"stdout\\\":\\\"\\\"" },
        /* The record said 0, but the shell never left: no success (M3). */
        { "m5", 1, 0L, 0, 0, 1, "\\\"exitCode\\\":null,\\\"timedOut\\\":false,\\\"success\\\":false", "UNAVAILABLE" },
        { "m6", 0, 0L, 1, 0, 0, "\\\"exitCode\\\":null,\\\"timedOut\\\":true,\\\"success\\\":false", "TIMEOUT" },
        { "m7", 1, 0L, 1, 0, 1, "\\\"exitCode\\\":null,\\\"timedOut\\\":true,\\\"success\\\":false", "TIMEOUT" },
        { "m8", 0, 0L, 0, 1, 0, "\"code\":\"ABORTED\"", "ABORTED" },
        { "m9", 1, 0L, 0, 1, 1, "may still be running", "ABORTED" }
    };
    unsigned int i;
    char params[160];
    char replay_id[8];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    fake.mode = 5;
    for (i = 0U; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int calls;
        fake.inject.has_exit_code = cases[i].has_exit_code;
        fake.inject.exit_code = cases[i].exit_code;
        fake.inject.timed_out = cases[i].timed_out;
        fake.inject.cancelled = cases[i].cancelled;
        fake.inject.abandoned = cases[i].abandoned;
        strcpy(params, "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"");
        strcat(params, cases[i].key);
        strcat(params, "\"}");
        expect_true(respond_request(&dispatcher, cases[i].key, "system.run", params, out, sizeof(out)) == OC_NI_OK,
            "mapped run answered");
        expect_true(contains(out, cases[i].expect), cases[i].key);
        if (cases[i].abandoned)
            expect_true(!contains(out, "\\\"success\\\":true") &&
                (contains(out, "may still be running") || contains(out, "\\\"error\\\"")),
                "abandoned run carries no success and says why");
        if (cases[i].abandoned)
            expect_true(contains(dispatcher.audit, "still run"), "abandoned run audited as possibly running");
        calls = fake.calls;
        replay_id[0] = 'r';
        strcpy(replay_id + 1, cases[i].key);
        expect_true(respond_request(&dispatcher, replay_id, "system.run", params, replay, sizeof(replay)) == OC_NI_OK &&
            fake.calls == calls, "replay does not run again");
        expect_true(contains(replay, cases[i].replay_expect) && contains(replay, "idempotent-replay"),
            "replay reports the original end");
        if (cases[i].timed_out || cases[i].cancelled || cases[i].abandoned)
            expect_true(contains(replay, "\"ok\":false"), "replay of an abnormal end is no success");
        else
            expect_true(contains(replay, "\"ok\":true") && contains(replay, "\\\"truncated\\\":true") &&
                !contains(replay, "\\\"value\\\""), "#55: ended replay keeps the run's shape");
    }
}

/* Two runs in a row: an abandoned first run does not leak into the second. */
static void test_two_runs(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    fake.mode = 1;
    expect_true(respond_request(&dispatcher, "w1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"w1\",\"timeoutMs\":1000}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"timedOut\\\":true"), "first run abandoned");
    fake.mode = 0;
    expect_true(respond_request(&dispatcher, "w2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":\"w2\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 &&
        contains(out, "\\\"exitCode\\\":0,\\\"timedOut\\\":false,\\\"success\\\":true"), "second run independent");
    expect_true(respond_request(&dispatcher, "w3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Wait 600\",\"idempotencyKey\":\"w1\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && contains(out, "TIMEOUT"),
        "first run's replay still reports its timeout");
    fake.mode = 5;
    memset(&fake.inject, 0, sizeof(fake.inject));
    fake.inject.abandoned = 1;
    expect_true(respond_request(&dispatcher, "w4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Echo a\",\"idempotencyKey\":\"w4\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"success\\\":false"), "unconfirmed run");
    fake.mode = 0;
    expect_true(respond_request(&dispatcher, "w5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"Echo b\",\"idempotencyKey\":\"w5\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"success\\\":true"), "run after an unconfirmed one");
}

/* The busy answer fits OC_NI_BUSY_REPLY_MAX even for fully escaped ids. */
static void test_busy_reply_bound(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static char json[2048];
    static char out[OC_NI_BUSY_REPLY_MAX];
    char running[OC_NI_ID_MAX];
    size_t out_length;
    int cancel_running;
    unsigned int i;
    oc_buffer buffer;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    dispatcher.next_wire_request_id = (unsigned long)-1;
    oc_buffer_init(&buffer, json, sizeof(json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"");
    for (i = 0U; i < OC_NI_ID_MAX - 1U; i++) oc_buffer_append_text(&buffer, "\\u0001");
    oc_buffer_append_text(&buffer, "\",\"nodeId\":\"");
    for (i = 0U; i < OC_NI_ID_MAX - 1U; i++) oc_buffer_append_text(&buffer, "\\u0002");
    oc_buffer_append_text(&buffer, "\",\"command\":\"device.info\"}}");
    expect_true(oc_buffer_finish(&buffer), "worst-case request built");
    memset(running, 'r', sizeof(running) - 1U);
    running[sizeof(running) - 1U] = '\0';
    cancel_running = 0;
    expect_true(oc_ni_while_running(&dispatcher, json, strlen(json), running, &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_OK && out_length < sizeof(out) && contains(out, "busy"),
        "worst-case busy answer fits OC_NI_BUSY_REPLY_MAX with its message");
    /* Too many fields for the token bound: dropped, never overrun. */
    oc_buffer_init(&buffer, json, sizeof(json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"x\",\"nodeId\":\"n\",\"a\":[");
    for (i = 0U; i < 200U; i++) oc_buffer_append_text(&buffer, i == 0U ? "0" : ",0");
    oc_buffer_append_text(&buffer, "]}}");
    expect_true(oc_buffer_finish(&buffer), "wide request built");
    expect_true(oc_ni_while_running(&dispatcher, json, strlen(json), running, &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_PARSE_ERROR, "token-heavy message dropped");
    /* A large cancel is no cancel. */
    expect_true(!cancel_running, "no cancel taken");
}

static void test_while_running(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static char out[2048];
    static char cancel[256];
    const char *json;
    size_t out_length;
    int cancel_running;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    cancel_running = 0;
    strcpy(cancel, "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"invokeId\":\"other\"}}");
    expect_true(oc_ni_while_running(&dispatcher, cancel, strlen(cancel), "run-1", &cancel_running,
        out, sizeof(out), &out_length) != OC_NI_OK && !cancel_running, "foreign cancel ignored");
    strcpy(cancel, "{\"type\":\"event\",\"event\":\"node.invoke.cancel\",\"payload\":{\"invokeId\":\"run-1\"}}");
    expect_true(oc_ni_while_running(&dispatcher, cancel, strlen(cancel), "run-1", &cancel_running,
        out, sizeof(out), &out_length) != OC_NI_OK && cancel_running, "cancel of the run detected");

    cancel_running = 0;
    json = make_request("q2", "fs.listDir", "{\"path\":\"RAM:\"}");
    out[0] = '\0';
    expect_true(oc_ni_while_running(&dispatcher, json, strlen(json), "run-1", &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_OK && !cancel_running, "concurrent request answered");
    expect_true(out_length == strlen(out), "busy length matches");
    check_frame(out, "q2");
    expect_true(contains(out, "\"ok\":false") && contains(out, "busy"), "concurrent request told busy");
    expect_true(fs.delete_calls == 0 && fs.run_calls == 0, "busy request not executed");

    json = make_request("run-1", "system.run", "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\"}");
    expect_true(oc_ni_while_running(&dispatcher, json, strlen(json), "run-1", &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_DUPLICATE_ID, "running id not answered twice");

    strcpy(cancel, "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}");
    expect_true(oc_ni_while_running(&dispatcher, cancel, strlen(cancel), "run-1", &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_WRONG_TYPE, "other events dropped");
    strcpy(cancel, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"a\",\"id\":\"b\",\"nodeId\":\"n\"}}");
    expect_true(oc_ni_while_running(&dispatcher, cancel, strlen(cancel), "run-1", &cancel_running,
        out, sizeof(out), &out_length) == OC_NI_PARSE_ERROR, "duplicate id key refused");
    expect_true(oc_ni_while_running(&dispatcher, "{", 1U, "run-1", &cancel_running,
        out, sizeof(out), &out_length) != OC_NI_OK, "garbage dropped");

    /* Large upload chunk during a run: still answered busy. */
    {
        static char params[40000];
        size_t i;
        strcpy(params, "{\"path\":\"RAM:x\",\"idempotencyKey\":\"u\",\"data\":\"");
        for (i = strlen(params); i < sizeof(params) - 8U; i++) params[i] = 'A';
        strcpy(params + i, "\"}");
        json = make_request("big", "fs.writeFile", params);
        expect_true(strlen(json) > 12288U, "upload chunk is large");
        expect_true(oc_ni_while_running(&dispatcher, json, strlen(json), "run-1", &cancel_running,
            out, sizeof(out), &out_length) == OC_NI_OK && contains(out, "busy"), "large request told busy");
        check_frame(out, "big");
        expect_true(fs.write_calls == 0, "large request not executed");
    }
}

/* ------------------------------------------------------------------
 * Run evidence (M1, H1, L1, L3): a simulated CLI table behind the probe.
 * A process is "alive" in [from, until). The run's child holds the run's
 * output while it is alive; strangers never hold it. Handle and identity
 * stand for the BPTR and its fh_Type/fh_Arg1.
 * ------------------------------------------------------------------ */
typedef struct sim_proc {
    int pid;
    unsigned long cli;
    int handle;
    int ident;
    unsigned long from;
    unsigned long until;
    int holds_output;
    unsigned long end_on_break;   /* 0: ignores breaks */
    unsigned int breaks;
} sim_proc;

#define SIM_FOREVER 0xFFFFFFFFUL
#define SIM_PROCS 4U

typedef struct sim_world {
    unsigned long now;
    unsigned long cost;            /* each output check */
    sim_proc proc[SIM_PROCS];
    unsigned int count;
    int run_handle;
    int run_ident;
    int adopted_pid;               /* 0 = none */
    unsigned long adopted_cli;
    int cand_pid;
    unsigned long cand_cli;
    unsigned long rc_at;           /* 0 = never */
    long rc_code;
    unsigned long cancel_at;       /* 0 = never */
    unsigned long unknown_from;    /* output UNKNOWN from then on; 0 = never */
    unsigned long holder_until;    /* someone else holds the output until then */
    void (*after_snapshot)(struct sim_world *world);
    void (*before_signal)(struct sim_world *world);
    int reaping;                   /* adopt/signal must not be called */
    unsigned int bad_calls;
    unsigned int adopts;
} sim_world;

static int sim_alive(const sim_world *world, const sim_proc *proc)
{
    return world->now >= proc->from && world->now < proc->until;
}

static sim_proc *sim_add(sim_world *world, int pid, unsigned long cli, int handle, int ident,
    unsigned long from, unsigned long until, int holds_output)
{
    sim_proc *proc;
    proc = &world->proc[world->count++];
    memset(proc, 0, sizeof(*proc));
    proc->pid = pid;
    proc->cli = cli;
    proc->handle = handle;
    proc->ident = ident;
    proc->from = from;
    proc->until = until;
    proc->holds_output = holds_output;
    return proc;
}

static void sim_init(sim_world *world)
{
    memset(world, 0, sizeof(*world));
    world->run_handle = 0x1000;
    world->run_ident = 7;
}

static sim_proc *sim_at_cli(sim_world *world, unsigned long cli)
{
    unsigned int i;
    for (i = 0U; i < world->count; i++)
        if (world->proc[i].cli == cli && sim_alive(world, &world->proc[i])) return &world->proc[i];
    return NULL;
}

static int sim_is_child(const sim_world *world, const sim_proc *proc)
{
    return proc != NULL && proc->handle == world->run_handle && proc->ident == world->run_ident;
}

static int sim_snapshot(void *user)
{
    sim_world *world;
    int found;
    world = (sim_world *)user;
    world->cand_pid = 0;
    world->cand_cli = 0UL;
    found = 0;
    if (world->adopted_pid != 0) {
        sim_proc *proc;
        proc = sim_at_cli(world, world->adopted_cli);
        if (proc != NULL && proc->pid == world->adopted_pid && sim_is_child(world, proc)) {
            world->cand_pid = proc->pid;
            world->cand_cli = proc->cli;
            found = 1;
        }
    } else {
        unsigned long cli;
        for (cli = 1UL; cli <= 16UL && !found; cli++) {
            sim_proc *proc;
            proc = sim_at_cli(world, cli);
            if (!sim_is_child(world, proc)) continue;
            world->cand_pid = proc->pid;
            world->cand_cli = cli;
            found = 1;
        }
    }
    if (world->after_snapshot != NULL) world->after_snapshot(world);
    return found;
}

static oc_ni_run_output sim_output(void *user)
{
    sim_world *world;
    unsigned int i;
    int held;
    world = (sim_world *)user;
    world->now += world->cost;
    if (world->unknown_from != 0UL && world->now >= world->unknown_from)
        return oc_ni_run_output_from_lock(0, 218L);   /* device not mounted */
    held = world->now < world->holder_until;
    for (i = 0U; i < world->count; i++)
        if (world->proc[i].holds_output && sim_alive(world, &world->proc[i])) held = 1;
    return held ? oc_ni_run_output_from_lock(0, OC_NI_DOS_OBJECT_IN_USE) : oc_ni_run_output_from_lock(1, 0L);
}

static void sim_adopt(void *user)
{
    sim_world *world;
    world = (sim_world *)user;
    if (world->reaping) world->bad_calls++;
    world->adopted_pid = world->cand_pid;
    world->adopted_cli = world->cand_cli;
    world->adopts++;
}

static int sim_signal(void *user)
{
    sim_world *world;
    sim_proc *proc;
    world = (sim_world *)user;
    if (world->reaping) world->bad_calls++;
    if (world->before_signal != NULL) world->before_signal(world);
    proc = sim_at_cli(world, world->cand_cli);
    if (proc == NULL || proc->pid != world->cand_pid || !sim_is_child(world, proc)) return 0;
    proc->breaks++;
    if (proc->end_on_break != 0UL && world->now + proc->end_on_break < proc->until)
        proc->until = world->now + proc->end_on_break;
    return 1;
}

static int sim_wait(void *user, unsigned long wait_ms)
{
    sim_world *world;
    world = (sim_world *)user;
    world->now += wait_ms;
    return world->cancel_at != 0UL && world->now >= world->cancel_at;
}

static unsigned long sim_now(void *user)
{
    return ((sim_world *)user)->now;
}

static int sim_read_rc(void *user, int *has_code, long *code)
{
    sim_world *world;
    world = (sim_world *)user;
    if (world->rc_at == 0UL || world->now < world->rc_at) return 0;
    *has_code = 1;
    *code = world->rc_code;
    return 1;
}

static void sim_probe(oc_ni_run_probe *probe, sim_world *world)
{
    probe->user = world;
    probe->snapshot = sim_snapshot;
    probe->output = sim_output;
    probe->adopt = sim_adopt;
    probe->signal = sim_signal;
    probe->wait = sim_wait;
    probe->now_ms = sim_now;
    probe->read_rc = sim_read_rc;
}

static void sim_supervise(sim_world *world, unsigned long timeout_ms, oc_ni_run_outcome *outcome,
    oc_ni_run_supervision *result)
{
    oc_ni_run_probe probe;
    sim_probe(&probe, world);
    oc_ni_run_supervise(&probe, timeout_ms, outcome, result);
}

/* Race hooks: the child ends and a stranger takes over its CLI slot and a
 * handle at the same address with the same identity. */
static void race_child_exits(sim_world *world)
{
    if (world->proc[0].until <= world->now || world->now < 250UL) return;
    world->proc[0].until = world->now;
    (void)sim_add(world, 99, world->proc[0].cli, world->run_handle, world->run_ident, world->now, SIM_FOREVER, 0);
    world->after_snapshot = NULL;
    world->before_signal = NULL;
}

static void test_run_output_classification(void)
{
    expect_true(oc_ni_run_output_from_lock(1, 0L) == OC_NI_RUN_OUTPUT_RELEASED, "lock granted: released");
    expect_true(oc_ni_run_output_from_lock(0, OC_NI_DOS_OBJECT_IN_USE) == OC_NI_RUN_OUTPUT_HELD, "in use: held");
    expect_true(oc_ni_run_output_from_lock(0, OC_NI_DOS_OBJECT_NOT_FOUND) == OC_NI_RUN_OUTPUT_UNKNOWN,
        "missing output: unknown, not released");
    expect_true(oc_ni_run_output_from_lock(0, 218L) == OC_NI_RUN_OUTPUT_UNKNOWN, "T: gone: unknown");
    expect_true(oc_ni_run_output_from_lock(0, 0L) == OC_NI_RUN_OUTPUT_UNKNOWN, "no code: unknown");
    expect_true(oc_ni_run_output_from_lock(0, 103L) == OC_NI_RUN_OUTPUT_UNKNOWN, "no memory: unknown");
    /* L3: only "not found" means free; a genuine error is reported. */
    expect_true(oc_ni_run_name_from_lock(0, OC_NI_DOS_OBJECT_NOT_FOUND) == OC_NI_RUN_NAME_FREE, "name free");
    expect_true(oc_ni_run_name_from_lock(1, 0L) == OC_NI_RUN_NAME_TAKEN, "name exists");
    expect_true(oc_ni_run_name_from_lock(0, OC_NI_DOS_OBJECT_IN_USE) == OC_NI_RUN_NAME_TAKEN, "name locked");
    expect_true(oc_ni_run_name_from_lock(0, 218L) == OC_NI_RUN_NAME_ERROR, "T: missing is an error, not in use");
    expect_true(oc_ni_run_name_from_lock(0, 0L) == OC_NI_RUN_NAME_ERROR, "unknown failure is an error");
}

static void test_run_supervise_normal(void)
{
    static sim_world world;
    oc_ni_run_outcome outcome;
    oc_ni_run_supervision result;

    /* Seen, record written, gone, released: confirmed with its code. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 600UL, 1);
    world.rc_at = 590UL;
    world.rc_code = 5L;
    sim_supervise(&world, 10000UL, &outcome, &result);
    expect_true(result.confirmed && !outcome.abandoned && outcome.has_exit_code && outcome.exit_code == 5L &&
        world.adopted_pid == 1 && result.signals == 0U, "normal run: confirmed with its code");

    /* Fast exit with a record, never seen alive (process NULL, rc_seen). */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 20UL, 1);
    world.rc_at = 10UL;
    sim_supervise(&world, 10000UL, &outcome, &result);
    expect_true(result.confirmed && result.seen && world.adopted_pid == 0 && outcome.has_exit_code &&
        outcome.exit_code == 0L, "fast exit with record: confirmed without adoption");

    /* Break honoured: one signal, confirmed, no code. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
    world.proc[0].end_on_break = 100UL;
    sim_supervise(&world, 2000UL, &outcome, &result);
    expect_true(result.confirmed && outcome.timed_out && !outcome.has_exit_code && !outcome.abandoned &&
        world.proc[0].breaks == 1U && result.signals == 1U, "broken run: one break, confirmed, no code");
}

static void test_run_stale_handle(void)
{
    static sim_world world;
    oc_ni_run_outcome outcome;
    oc_ni_run_supervision result;
    sim_proc *stranger;

    /* M1: the child ends before the first poll without a record; a new
     * shell gets the same CLI number and a handle at the same address
     * with the same identity. It is never adopted and never signalled. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 50UL, 1);
    stranger = sim_add(&world, 2, 3UL, world.run_handle, world.run_ident, 100UL, SIM_FOREVER, 0);
    sim_supervise(&world, 2000UL, &outcome, &result);
    expect_true(stranger->breaks == 0U && world.adopted_pid == 0 && result.signals == 0U,
        "stale handle: unrelated shell neither adopted nor signalled");
    expect_true(outcome.abandoned && !outcome.has_exit_code && !result.confirmed && !result.seen,
        "stale handle: no success, nothing freed, not reapable");

    /* Same, the stranger on another CLI number. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 50UL, 1);
    stranger = sim_add(&world, 2, 1UL, world.run_handle, world.run_ident, 60UL, SIM_FOREVER, 0);
    sim_supervise(&world, 1000UL, &outcome, &result);
    expect_true(stranger->breaks == 0U && world.adopted_pid == 0 && outcome.abandoned,
        "stale handle on another CLI: not signalled");

    /* TOCTOU between snapshot and lock test: the snapshot saw the child,
     * then it ended and the stranger came; the lock test finds the output
     * released, so the candidate is not adopted. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
    world.after_snapshot = race_child_exits;
    sim_supervise(&world, 1000UL, &outcome, &result);
    expect_true(world.adopted_pid == 0 && world.proc[1].breaks == 0U && world.proc[1].pid == 99 &&
        outcome.abandoned, "race snapshot/lock: candidate dropped, stranger untouched");

    /* TOCTOU between lock test and signal: re-checked under Forbid, the
     * slot now holds another process; no signal. The child is gone and its
     * output closed, so the end is confirmed (no code: it was broken). */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
    world.before_signal = race_child_exits;
    sim_supervise(&world, 1000UL, &outcome, &result);
    expect_true(world.proc[1].pid == 99 && world.proc[1].breaks == 0U && world.proc[0].breaks == 0U &&
        result.signals == 0U, "race lock/signal: re-check refuses the stranger");
    expect_true(result.confirmed && outcome.timed_out && !outcome.has_exit_code,
        "race lock/signal: gone and released is confirmed, no code");

    /* A seen child ends; the very same process address reappears at its
     * CLI number with the run's handle (worst case). The released output
     * says it is not the child; the stale match keeps the resources. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 600UL, 1);
    stranger = sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 600UL, 20000UL, 0);
    sim_supervise(&world, 10000UL, &outcome, &result);
    expect_true(stranger->breaks == 0U && result.signals == 0U && !result.confirmed && outcome.abandoned &&
        result.seen, "reused process: never signalled, kept (seen) for a reap");
    {
        oc_ni_run_probe probe;
        sim_probe(&probe, &world);
        world.reaping = 1;
        expect_true(!oc_ni_run_end_confirmed(&probe), "reap: stale match keeps the entry");
        world.now = 20000UL;
        expect_true(oc_ni_run_end_confirmed(&probe) && world.bad_calls == 0U,
            "reap: confirmed once the stale match is gone, nothing signalled or adopted");
    }
}

static void test_run_output_unknown(void)
{
    static sim_world world;
    oc_ni_run_outcome outcome;
    oc_ni_run_supervision result;

    /* T: disappears while a seen child runs: still supervised, never
     * signalled without a held output, never freed. Bounded. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
    world.unknown_from = 600UL;
    sim_supervise(&world, 2000UL, &outcome, &result);
    expect_true(world.adopted_pid == 1 && world.proc[0].breaks == 0U && result.signals == 0U,
        "unknown output: adopted child not signalled on unknown evidence");
    expect_true(outcome.abandoned && outcome.timed_out && !result.confirmed && result.seen &&
        world.now <= 2000UL + OC_NI_RUN_SUPERVISE_EXTRA_MS, "unknown output: abandoned, kept, bounded");

    /* Unknown from the start: a handle match is never adopted. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
    world.unknown_from = 1UL;
    sim_supervise(&world, 1000UL, &outcome, &result);
    expect_true(world.adopted_pid == 0 && world.proc[0].breaks == 0U && outcome.abandoned && !result.seen,
        "unknown from start: no adoption, no signal");

    /* Reap: unknown never confirms. */
    sim_init(&world);
    world.reaping = 1;
    world.unknown_from = 1UL;
    world.now = 10UL;
    {
        oc_ni_run_probe probe;
        sim_probe(&probe, &world);
        expect_true(!oc_ni_run_end_confirmed(&probe), "reap: unknown output is no evidence");
    }
}

static void test_run_reap_evidence(void)
{
    static sim_world world;
    oc_ni_run_probe probe;
    oc_ni_run_outcome outcome;
    oc_ni_run_supervision result;

    /* rc_seen, process NULL: only known by its record and handle. */
    sim_init(&world);
    sim_probe(&probe, &world);
    world.reaping = 1;
    world.now = 100UL;
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 300UL, 1);
    expect_true(!oc_ni_run_end_confirmed(&probe), "reap NULL process: running child keeps its set");
    world.now = 400UL;
    (void)sim_add(&world, 2, 5UL, world.run_handle, world.run_ident, 350UL, 800UL, 0);
    expect_true(!oc_ni_run_end_confirmed(&probe), "reap NULL process: stale match is not confirmed");
    world.now = 900UL;
    expect_true(oc_ni_run_end_confirmed(&probe) && world.bad_calls == 0U && world.proc[1].breaks == 0U,
        "reap NULL process: confirmed when no match and released, without signals");

    /* Different identity at the same address does not count. */
    sim_init(&world);
    sim_probe(&probe, &world);
    world.reaping = 1;
    (void)sim_add(&world, 2, 5UL, world.run_handle, world.run_ident + 1, 0UL, SIM_FOREVER, 0);
    world.now = 10UL;
    expect_true(oc_ni_run_end_confirmed(&probe), "reap: other handle identity is no match");

    /* H1: gone but the output still held - nothing freed, kept seen. */
    sim_init(&world);
    (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 600UL, 1);
    world.rc_at = 590UL;
    world.holder_until = 60000UL;
    sim_supervise(&world, 10000UL, &outcome, &result);
    expect_true(!result.confirmed && outcome.abandoned && !outcome.has_exit_code && result.seen,
        "H1: output still held after the end: unconfirmed, kept");
    world.reaping = 1;
    sim_probe(&probe, &world);
    expect_true(!oc_ni_run_end_confirmed(&probe), "H1: reap waits for the release");
    world.now = 60000UL;
    expect_true(oc_ni_run_end_confirmed(&probe) && world.bad_calls == 0U, "H1: reaped after the release");
}

/* L1: worst cases stay within timeout + OC_NI_RUN_SUPERVISE_EXTRA_MS plus
 * the cost of three checks (limit poll, grace poll, last confirmation),
 * for any limit and check cost. */
static void test_run_supervise_bounds(void)
{
    static sim_world world;
    oc_ni_run_outcome outcome;
    oc_ni_run_supervision result;
    unsigned long timeout;
    unsigned long cost;
    unsigned long worst;
    unsigned long worst_cleanup;
    int beyond_one_poll;
    worst = 0UL;
    worst_cleanup = 0UL;
    beyond_one_poll = 0;
    expect_true(OC_NI_RUN_REPLY_MARGIN_MS >= OC_NI_RUN_BREAK_GRACE_MS + 2UL * OC_NI_RUN_POLL_MS +
        OC_NI_RUN_CLEANUP_MS + OC_NI_RUN_SEND_SLACK_MS, "margin: grace, two polls, cleanup and slack");
    expect_true(oc_ni_run_cleanup_wait_ms(0UL) == OC_NI_RUN_CLEANUP_STEP_MS &&
        oc_ni_run_cleanup_wait_ms(OC_NI_RUN_CLEANUP_MS - 30UL) == 30UL &&
        oc_ni_run_cleanup_wait_ms(OC_NI_RUN_CLEANUP_MS) == 0UL &&
        oc_ni_run_cleanup_wait_ms(OC_NI_RUN_CLEANUP_MS + 5000UL) == 0UL, "cleanup waits cut to the budget");
    for (cost = 0UL; cost <= 40UL; cost += 10UL) {
        for (timeout = 1000UL; timeout < 1300UL; timeout += 7UL) {
            unsigned long end;
            /* Ignores the break: abandoned at the end of the grace. */
            sim_init(&world);
            world.cost = cost;
            (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, SIM_FOREVER, 1);
            sim_supervise(&world, timeout, &outcome, &result);
            end = world.now - timeout;
            if (end > OC_NI_RUN_BREAK_GRACE_MS + OC_NI_RUN_POLL_MS + cost) beyond_one_poll = 1;
            if (end > worst) worst = end;
            expect_true(outcome.abandoned && world.proc[0].breaks == 1U, "bounds: ignored break abandoned");
            /* Ends at the last moment of the grace, but its output stays
             * held: the full cleanup budget is used. */
            sim_init(&world);
            world.cost = cost;
            (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL,
                timeout + OC_NI_RUN_BREAK_GRACE_MS + OC_NI_RUN_POLL_MS, 1);
            world.holder_until = SIM_FOREVER;
            sim_supervise(&world, timeout, &outcome, &result);
            end = world.now - timeout;
            if (end > worst) worst = end;
            expect_true(!result.confirmed && outcome.abandoned, "bounds: held output stays unconfirmed");
        }
        expect_true(worst <= OC_NI_RUN_SUPERVISE_EXTRA_MS + 3UL * cost, "bounds: within limit + extra + three checks");
    }
    expect_true(beyond_one_poll, "bounds: the second poll is really needed");
    /* The cleanup itself: never more than the budget plus one check. */
    for (cost = 1UL; cost <= 60UL; cost += 7UL) {
        unsigned long done_at;
        sim_init(&world);
        world.cost = cost;
        (void)sim_add(&world, 1, 3UL, world.run_handle, world.run_ident, 0UL, 600UL, 1);
        world.rc_at = 590UL;
        world.holder_until = SIM_FOREVER;
        sim_supervise(&world, 10000UL, &outcome, &result);
        /* DONE was observed at the first poll after 600; the cleanup took
         * the rest. */
        done_at = 0UL;
        for (;;) {
            int ended;
            done_at += OC_NI_RUN_POLL_MS;
            /* record read and snapshot happen before the check's cost */
            ended = done_at >= 590UL;
            done_at += cost;
            if (ended) break;
        }
        if (world.now - done_at > OC_NI_RUN_CLEANUP_MS + cost) worst_cleanup++;
    }
    expect_true(worst_cleanup == 0UL, "bounds: cleanup overrun at most one check");
}

/* #47: a timeout counts from oc_ni_begin, also when the clock wraps. */
static void test_timeout_clock_wrap(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    char out[512];
    char params[96];
    size_t out_length;
    const char *json;
    unsigned long near_wrap;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    near_wrap = (unsigned long)-1 - 999UL; /* 1000 ms before the clock wraps */

    /* 250 ticks = 5000 ms: an absolute deadline would wrap to 4000. */
    json = make_request("t1", "device.info", "{\"timeoutTicks\":250}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "wrap: parses");
    oc_ni_dispatcher_set_now(&dispatcher, near_wrap);
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "wrap: begins");
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK &&
        contains(out, "A1200/68030") && !contains(out, "timeout"),
        "#47: a fresh request just before the clock wraps is not expired");

    json = make_request("t2", "device.info", "{\"timeoutTicks\":250}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "wrap: parses");
    oc_ni_dispatcher_set_now(&dispatcher, near_wrap);
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "wrap: begins");
    oc_ni_dispatcher_set_now(&dispatcher, 4000UL); /* 5000 ms later, past the wrap */
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK &&
        contains(out, "A1200/68030"), "#47: exactly the limit after the wrap is still in time");

    json = make_request("t3", "device.info", "{\"timeoutTicks\":250}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "wrap: parses");
    oc_ni_dispatcher_set_now(&dispatcher, near_wrap);
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "wrap: begins");
    oc_ni_dispatcher_set_now(&dispatcher, 4001UL);
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK &&
        contains(out, "\"message\":\"timeout\""), "#47: one ms past the limit across the wrap expires");

    /* Legacy ticks that saturate: the limit is the largest one, not 0. */
    {
        oc_buffer built;
        oc_buffer_init(&built, params, sizeof(params));
        oc_buffer_append_text(&built, "{\"timeoutTicks\":");
        oc_buffer_append_ulong(&built, (unsigned long)-1 / OC_NI_MS_PER_TICK + 1UL);
        oc_buffer_append_char(&built, '}');
        if (!oc_buffer_finish(&built)) params[0] = '\0';
    }
    json = make_request("t4", "device.info", params);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        request.timeout_ms == (unsigned long)-1, "saturated ticks parse to the largest limit");
    oc_ni_dispatcher_set_now(&dispatcher, 100UL);
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "saturated: begins");
    oc_ni_dispatcher_set_now(&dispatcher, 5000UL);
    expect_true(oc_ni_execute(&dispatcher, &request, out, sizeof(out), &out_length) == OC_NI_OK &&
        contains(out, "A1200/68030"), "#47: a saturated limit never expires at once");
}

/* #54: an id answered before takes over its own slot. */
static void test_answered_id_reuses_its_slot(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static char out[1024];
    const char *json;
    char id[8];
    unsigned int i;
    unsigned int same;
    int all_answered;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);

    all_answered = 1;
    for (i = 0U; i < 3U * OC_NI_SLOTS; i++) {
        if (respond_request(&dispatcher, "again", "device.info", NULL, out, sizeof(out)) != OC_NI_OK ||
            !contains(out, "A1200/68030")) all_answered = 0;
    }
    expect_true(all_answered, "#54: a repeated id is answered every time");
    same = 0U;
    for (i = 0U; i < OC_NI_SLOTS; i++)
        if (dispatcher.slots[i].in_use && strcmp(dispatcher.slots[i].id, "again") == 0) same++;
    expect_true(same == 1U, "#54: one id never holds two slots");
    expect_true(respond_request(&dispatcher, "fresh", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "A1200/68030"), "#54: no permanent BUSY after repeated ids");

    /* Seven running invocations and the retired "again": it comes back
     * into its own slot, then a new id takes the last retired one. */
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(respond_request(&dispatcher, "again", "device.info", NULL, out, sizeof(out)) == OC_NI_OK,
        "first answer");
    id[0] = 'r';
    id[2] = '\0';
    for (i = 0U; i + 1U < OC_NI_SLOTS; i++) {
        id[1] = (char)('0' + (int)i);
        json = make_request(id, "device.info", NULL);
        expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
            oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "running slot taken");
    }
    expect_true(respond_request(&dispatcher, "again", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "A1200/68030"), "#54: repeated id answered with every other slot busy");
    expect_true(respond_request(&dispatcher, "new1", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "A1200/68030"), "retired slot reused by a new id");
    json = make_request("r0", "device.info", NULL);
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        oc_ni_begin(&dispatcher, &request) == OC_NI_DUPLICATE_ID, "a running id is still a duplicate");
}

/* #51: system.run runs in its cwd, or is refused; never elsewhere. */
static void test_run_cwd(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    fake.mode = 0;

    expect_true(respond_request(&dispatcher, "c1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c1\",\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && fake.cwd_given &&
        strcmp(fake.last_cwd, "Work:Projects") == 0 && contains(out, "\\\"success\\\":true"),
        "#51: params cwd reaches the native run");
    expect_true(respond_request(&dispatcher, "c2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c2\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && !fake.cwd_given,
        "no cwd: the node's own directory");
    expect_true(respond_request(&dispatcher, "c3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c3\",\"cwd\":null,"
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 3 && fake.cwd_given &&
        strcmp(fake.last_cwd, "RAM:") == 0, "#51: the approved plan's cwd is used without params cwd");
    expect_true(respond_request(&dispatcher, "c4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c4\",\"cwd\":\"RAM:\","
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 && strcmp(fake.last_cwd, "RAM:") == 0,
        "equal params and plan cwd run");
    expect_true(respond_request(&dispatcher, "c5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c5\",\"cwd\":\"SYS:\","
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 &&
        contains(out, "approval-plan-mismatch: cwd"), "#51: cwd other than the approved one refused");
    expect_true(respond_request(&dispatcher, "c6", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c6\",\"cwd\":\"SYS:\","
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":null}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 &&
        contains(out, "approval-plan-mismatch: cwd"), "#51: cwd the plan did not show refused");
    expect_true(respond_request(&dispatcher, "c7", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c7\",\"cwd\":\"/Users/someone\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 && contains(out, "INVALID_REQUEST") &&
        contains(out, "rejected cwd"), "#51: host path as cwd refused, not ignored");
    expect_true(respond_request(&dispatcher, "c8", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c8\",\"cwd\":\"Projects\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 && contains(out, "rejected cwd"),
        "#51: relative cwd refused");
    expect_true(respond_request(&dispatcher, "c9", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"c9\","
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"Work:a//b\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 4 && contains(out, "rejected systemRunPlan.cwd"),
        "#51: invalid plan cwd refused");
    expect_true(respond_request(&dispatcher, "p1", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"cwd\\\":\\\"Work:Projects\\\""),
        "prepare shows the cwd the run will use");
    expect_true(respond_request(&dispatcher, "p2", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"cwd\":\"/tmp\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "rejected cwd") && !contains(out, "\\\"plan\\\""),
        "#51: prepare refuses a cwd the run would refuse");

    /* Only the legacy callback: it cannot change directory, so refuse. */
    platform_init(&platform, &fs);
    fs.run_calls = 0;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(respond_request(&dispatcher, "l1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"l1\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fs.run_calls == 0 && contains(out, "UNSUPPORTED"),
        "#51: a run that cannot enter its cwd is refused, not run elsewhere");
    expect_true(respond_request(&dispatcher, "l2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"l1\"}",
        out, sizeof(out)) == OC_NI_OK && fs.run_calls == 1 && contains(out, "ran:C:List"),
        "refused run left no idempotency record");
}

/* #50: the run script sets the command's stack explicitly. */
static void test_run_script(void)
{
    char script[OC_NI_CMDLINE_MAX + 96U];
    char tiny[24];
    size_t length;
    const char *expected =
        "FailAt 2147483647\nStack 32768\nList Work:\nEcho >T:OpenClaw-Run-7.rc $RC\n";
    expect_true(OC_NI_RUN_STACK_BYTES >= 32768UL, "#50: run stack at least 32 KiB");
    length = oc_ni_run_script(script, sizeof(script), "List Work:", "T:OpenClaw-Run-7.rc");
    expect_true(length == strlen(expected) && strcmp(script, expected) == 0,
        "#50: script is FailAt, Stack, the line and the rc record");
    expect_true(oc_ni_run_script(tiny, sizeof(tiny), "List Work:", "T:OpenClaw-Run-7.rc") == 0U &&
        tiny[0] == '\0', "too small buffer refused, empty");
    expect_true(oc_ni_run_script(script, sizeof(script), "Echo a\nDelete x", "T:x.rc") == 0U,
        "multi-line command refused");
    expect_true(oc_ni_run_script(script, sizeof(script), "Echo a", "T:x\n.rc") == 0U,
        "multi-line record path refused");
    memset(script, 'A', sizeof(script));
    script[OC_NI_CMDLINE_MAX - 1U] = '\0';
    {
        char longest[OC_NI_CMDLINE_MAX + 96U];
        expect_true(oc_ni_run_script(longest, sizeof(longest), script, "T:OpenClaw-Run-4294967295.rc") > 0U,
            "longest command line fits the native script buffer");
    }
}

/* #51 review: with a cwd the program must not depend on it. */
static void test_run_cwd_program_rules(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    expect_true(oc_ni_run_line_cwd_ok("C:List"), "absolute program");
    expect_true(oc_ni_run_line_cwd_ok("  Work:Tools/Run me"), "absolute program with blanks before");
    expect_true(oc_ni_run_line_cwd_ok("\"Work:My Tool\" a b"), "quoted absolute program");
    expect_true(oc_ni_run_line_cwd_ok("\"Work:a*\"b\" x"), "quoted with an escaped quote");
    expect_true(oc_ni_run_line_cwd_ok("C:Copy a TO b"), "arguments relative to the cwd are fine");
    expect_true(!oc_ni_run_line_cwd_ok("List"), "#51: bare name refused");
    expect_true(!oc_ni_run_line_cwd_ok("Execute x"), "#51: bare Execute refused");
    expect_true(!oc_ni_run_line_cwd_ok("Stack 100000"), "#51: bare built-in refused");
    expect_true(!oc_ni_run_line_cwd_ok(":Tool"), "#51: volume-relative program refused");
    expect_true(!oc_ni_run_line_cwd_ok("bin/Tool"), "#51: cwd-relative program refused");
    expect_true(!oc_ni_run_line_cwd_ok("/Tool"), "#51: parent-relative program refused");
    expect_true(!oc_ni_run_line_cwd_ok("bin/x:y"), "#51: '/' before ':' is relative");
    expect_true(!oc_ni_run_line_cwd_ok("\"List\""), "#51: quoted bare name refused");
    expect_true(!oc_ni_run_line_cwd_ok("\"Work:Tool"), "#51: unterminated quote refused");
    expect_true(!oc_ni_run_line_cwd_ok("\"Work:Tool*"), "#51: dangling escape refused");
    expect_true(!oc_ni_run_line_cwd_ok("Wo\"rk:\" x"), "#51: quote inside a bare word refused");
    expect_true(!oc_ni_run_line_cwd_ok("C:Echo `List`"), "#51: command substitution refused");
    expect_true(!oc_ni_run_line_cwd_ok("C:List | More"), "#51: pipe refused");
    expect_true(!oc_ni_run_line_cwd_ok(""), "empty refused");
    expect_true(!oc_ni_run_line_cwd_ok(NULL), "NULL refused");

    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(respond_request(&dispatcher, "b1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"List\",\"idempotencyKey\":\"b1\",\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 && contains(out, "INVALID_REQUEST") &&
        contains(out, "absolute path such as C:List"), "#51: TRUSTED run with cwd and bare name refused");
    expect_true(respond_request(&dispatcher, "b2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"List\",\"idempotencyKey\":\"b2\",\"cwd\":null,"
        "\"systemRunPlan\":{\"commandText\":\"List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 && contains(out, "absolute path such as C:List"),
        "#51: the plan's cwd counts as explicit too");
    expect_true(respond_request(&dispatcher, "b3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"b3\",\"cwd\":\"RAM:\","
        "\"systemRunPlan\":{\"commandText\":\"List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 && contains(out, "INVALID_REQUEST"),
        "#51: the plan's (effective) line is judged, not rawCommand");
    expect_true(respond_request(&dispatcher, "b4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"List\",\"idempotencyKey\":\"b4\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && !fake.cwd_given,
        "a bare name without cwd still runs in the node's own directory");
    expect_true(respond_request(&dispatcher, "b5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"\\\"Work:My Tool\\\" a\",\"idempotencyKey\":\"b5\","
        "\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 &&
        strcmp(fake.last_command, "\"Work:My Tool\" a") == 0, "quoted absolute program runs in its cwd");
    expect_true(respond_request(&dispatcher, "q1", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"List\",\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && !contains(out, "\\\"plan\\\"") &&
        contains(out, "absolute path such as C:List"), "#51: prepare refuses a bare name with cwd");
    expect_true(respond_request(&dispatcher, "q2", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List `Echo x`\",\"cwd\":\"Work:Projects\"}",
        out, sizeof(out)) == OC_NI_OK && !contains(out, "\\\"plan\\\""),
        "#51: prepare refuses command substitution with cwd");
    expect_true(respond_request(&dispatcher, "q3", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"List\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "\\\"plan\\\""), "prepare without cwd unchanged");
}

/* #51 review: SAFE - a gated run with a cwd needs a plan with that cwd. */
static void test_run_cwd_needs_plan(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    fake.mode = 0;

    expect_true(respond_request(&dispatcher, "g1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g1\",\"cwd\":\"RAM:\","
        "\"approved\":true}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 &&
        contains(out, "approval-plan-mismatch: a cwd needs an approved systemRunPlan"),
        "#51: SAFE approved run with cwd but no plan refused");
    expect_true(respond_request(&dispatcher, "g2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g2\",\"cwd\":\"RAM:\","
        "\"approvalSource\":\"auto-review\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 &&
        contains(out, "approval-plan-mismatch: a cwd needs an approved systemRunPlan"),
        "#51: gateway-authorized run with cwd but no plan refused");
    expect_true(respond_request(&dispatcher, "g3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g3\",\"cwd\":\"RAM:\","
        "\"approvalSource\":\"ask-fallback\",\"systemRunPlan\":{\"commandText\":\"C:Delete x\",\"cwd\":null}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 0 && contains(out, "approval-plan-mismatch"),
        "#51: gateway-authorized run whose plan showed no cwd refused");
    expect_true(respond_request(&dispatcher, "g4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g4\",\"cwd\":\"RAM:\","
        "\"approvalSource\":\"auto-review\",\"systemRunPlan\":{\"commandText\":\"C:Delete x\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && strcmp(fake.last_cwd, "RAM:") == 0,
        "#51: gateway-authorized run with a matching plan runs in its cwd");
    expect_true(respond_request(&dispatcher, "g5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g5\",\"cwd\":null,"
        "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"C:Delete x\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && strcmp(fake.last_cwd, "RAM:") == 0,
        "approved plan cwd alone is bound by the plan");
    expect_true(respond_request(&dispatcher, "g6", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"g6\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && contains(out, "approval-required"),
        "unapproved gated run with cwd refused");
    expect_true(respond_request(&dispatcher, "g7", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"g7\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 3 && strcmp(fake.last_cwd, "RAM:") == 0,
        "ask:off program needs no plan for its cwd");

    /* Missing platform support: refused before any approval is asked. */
    platform_init(&platform, &fs);
    fs.run_calls = 0;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    expect_true(respond_request(&dispatcher, "m1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete x\",\"idempotencyKey\":\"m1\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fs.run_calls == 0 && contains(out, "UNSUPPORTED") &&
        !contains(out, "approval-required"), "#51: legacy-only platform refuses cwd before approval");
    expect_true(respond_request(&dispatcher, "m2", "system.run.prepare",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "UNSUPPORTED") && !contains(out, "\\\"plan\\\""),
        "#51: legacy-only platform: prepare refuses the cwd too");
    expect_true(respond_request(&dispatcher, "m3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"m3\",\"cwd\":null,"
        "\"approved\":true,\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fs.run_calls == 0 && contains(out, "UNSUPPORTED"),
        "#51: legacy-only platform refuses a plan cwd");
    platform.system_run = NULL;
    platform.system_run_bounded = NULL;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(respond_request(&dispatcher, "m4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"m4\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && contains(out, "UNSUPPORTED"),
        "#51: platform without any run refuses cwd");
}

/* #55 review: a replay is bound to the effective line and cwd. */
static void test_replay_bound_to_command(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static bounded_fake fake;
    static char out[4096];
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = NULL;
    platform.system_run_bounded = fake_run_bounded;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    expect_true(respond_request(&dispatcher, "r1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1, "original run");
    expect_true(respond_request(&dispatcher, "r2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "idempotent-replay"),
        "same line and cwd replays");
    expect_true(respond_request(&dispatcher, "r3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Delete RAM:x\",\"idempotencyKey\":\"k\",\"cwd\":\"RAM:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "INVALID_REQUEST") &&
        contains(out, "idempotency-mismatch") && !contains(out, "idempotent-replay"),
        "#55: same key, other line refused, not replayed, not run");
    expect_true(respond_request(&dispatcher, "r4", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\",\"cwd\":\"SYS:\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "idempotency-mismatch"),
        "#55: same key, other cwd refused");
    expect_true(respond_request(&dispatcher, "r5", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "idempotency-mismatch"),
        "#55: same key without the cwd refused");
    expect_true(respond_request(&dispatcher, "r6", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\",\"cwd\":null,"
        "\"systemRunPlan\":{\"commandText\":\"C:List\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "idempotent-replay"),
        "#55: the effective (plan) cwd is what counts");
    expect_true(respond_request(&dispatcher, "r7", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:List\",\"idempotencyKey\":\"k\",\"cwd\":null,"
        "\"systemRunPlan\":{\"commandText\":\"C:List Work:\",\"cwd\":\"RAM:\"}}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 1 && contains(out, "INVALID_REQUEST"),
        "#55: the effective (plan) line is what counts");
    /* A timed-out run is bound too: the mismatch wins over its replay. */
    fake.mode = 1;
    expect_true(respond_request(&dispatcher, "t1", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Wait 99\",\"idempotencyKey\":\"t\",\"timeoutMs\":2000}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2, "original run times out");
    fake.mode = 0;
    expect_true(respond_request(&dispatcher, "t2", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Wait 1\",\"idempotencyKey\":\"t\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && contains(out, "idempotency-mismatch"),
        "#55: other line with a timed-out key refused");
    expect_true(respond_request(&dispatcher, "t3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Wait 99\",\"idempotencyKey\":\"t\"}",
        out, sizeof(out)) == OC_NI_OK && fake.calls == 2 && contains(out, "TIMEOUT") &&
        contains(out, "the original run timed out"), "same line keeps the timed-out replay");
}

/* #47 review: the dispatcher clock from the E-clock, 64-bit readings. */
static void test_dispatcher_clock(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    oc_ni_clock clock;
    const unsigned long f = 709379UL; /* PAL E-clock */
    unsigned long v;
    unsigned long before;
    unsigned long hi;
    unsigned long lo;
    unsigned long i;
    int monotonic;
    char out[512];
    size_t out_length;
    const char *json;

    oc_ni_clock_init(&clock, 0UL);
    expect_true(oc_ni_clock_eclock(&clock, 0UL, 1000UL, f) == 0UL, "first reading is the base");
    expect_true(oc_ni_clock_eclock(&clock, 0UL, 1000UL + f, f) == 1000UL, "one second of ticks");
    expect_true(oc_ni_clock_eclock(&clock, 0UL, 1000UL + f + (f + 1UL) / 2UL, f) == 1500UL, "half a second more");
    expect_true(oc_ni_clock_eclock(&clock, 0UL, 1000UL + f + f, f) == 2000UL, "the remainder completes a second");
    /* Across the low word's wrap (every ~100 min at 709 kHz). */
    oc_ni_clock_init(&clock, 0UL);
    (void)oc_ni_clock_eclock(&clock, 0UL, 0xFFFFFFFFUL - f + 1UL, f);
    expect_true(oc_ni_clock_eclock(&clock, 1UL, 0UL, f) == 1000UL, "#47: low-word wrap carries");
    /* Readings hours apart: 2^32 + f ticks = 6054 s + 1 s, exactly. */
    oc_ni_clock_init(&clock, 0UL);
    (void)oc_ni_clock_eclock(&clock, 5UL, 7UL, f);
    v = oc_ni_clock_eclock(&clock, 6UL, 7UL + f, f);
    /* floor((2^32 + f) * 1000 / f), worked out off-line. */
    expect_true(v == 6055545UL, "#47: a 64-bit difference far beyond the low word");
    /* Backwards, changed and unusable frequencies only rebase. */
    before = oc_ni_clock_eclock(&clock, 6UL, 7UL + f + f, f);
    expect_true(oc_ni_clock_eclock(&clock, 6UL, 7UL, f) == before, "a reading going back does not move");
    expect_true(oc_ni_clock_eclock(&clock, 6UL, 7UL + f, f) == before + 1000UL, "then counts from there");
    before = oc_ni_clock_eclock(&clock, 6UL, 7UL + f, f);
    expect_true(oc_ni_clock_eclock(&clock, 9UL, 0UL, 0UL) == before, "frequency 0 does not move");
    expect_true(oc_ni_clock_eclock(&clock, 9UL, 0UL, OC_NI_CLOCK_MAX_FREQUENCY + 1UL) == before,
        "too high a frequency does not move");
    expect_true(oc_ni_clock_eclock(&clock, 9UL, 0UL, 3579545UL) == before, "a new frequency rebases");
    expect_true(oc_ni_clock_eclock(&clock, 9UL, 3579545UL * 2UL, 3579545UL) == before + 2000UL,
        "NTSC-rate ticks count");
    /* Monotonic in small uneven steps, with sub-second remainders. */
    oc_ni_clock_init(&clock, 0UL);
    hi = 0UL;
    lo = 0xFFFFF000UL;
    (void)oc_ni_clock_eclock(&clock, hi, lo, f);
    monotonic = 1;
    before = 0UL;
    for (i = 0UL; i < 20000UL; i++) {
        unsigned long next;
        next = (lo + 3331UL + (i % 97UL)) & 0xFFFFFFFFUL;
        if (next < lo) hi++;
        lo = next;
        v = oc_ni_clock_eclock(&clock, hi, lo, f);
        if (v < before) monotonic = 0;
        before = v;
    }
    expect_true(monotonic, "#47: never goes back");
    {
        /* All ticks since the base: they fit 32 bits here; floor(T*1000/f). */
        unsigned long ticks;
        ticks = 0UL;
        for (i = 0UL; i < 20000UL; i++) ticks += 3331UL + (i % 97UL);
        expect_true(v == (ticks / f) * 1000UL + (ticks % f) * 1000UL / f,
            "#47: no drift from the remainders");
    }
    /* The 32-bit millisecond count wraps after 49.7 days. */
    oc_ni_clock_init(&clock, 0xFFFFFFFFUL - 999UL);
    (void)oc_ni_clock_eclock(&clock, 0UL, 0UL, f);
    expect_true(oc_ni_clock_eclock(&clock, 0UL, f * 2UL, f) == 1000UL, "#47: ms wraps at 2^32");
    /* Fallback: steps back are ignored, forward steps (also across the wrap) count. */
    oc_ni_clock_init(&clock, 100UL);
    expect_true(oc_ni_clock_coarse(&clock, 50000UL) == 100UL, "coarse base");
    expect_true(oc_ni_clock_coarse(&clock, 51000UL) == 1100UL, "coarse forward");
    expect_true(oc_ni_clock_coarse(&clock, 1000UL) == 1100UL, "#47: time of day set back: no step");
    expect_true(oc_ni_clock_coarse(&clock, 1500UL) == 1600UL, "then forward again");
    expect_true(oc_ni_clock_eclock(&clock, 0UL, 0UL, f) == 1600UL, "switch to the E-clock rebases");
    expect_true(oc_ni_clock_coarse(&clock, 9999UL) == 1600UL, "switch back rebases");

    /* The dispatcher with that clock: a timeout across the 32-bit wrap. */
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_clock_init(&clock, 0xFFFFFFFFUL - 999UL);
    json = make_request("w1", "device.info", "{\"timeoutTicks\":250}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "w1 parses");
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 0UL, 0UL, f));
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "w1 begins 1 s before the wrap");
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 0UL, f * 5UL, f));
    expect_true(dispatcher.now == 4000UL && oc_ni_execute(&dispatcher, &request, out, sizeof(out),
        &out_length) == OC_NI_OK && contains(out, "A1200/68030"),
        "#47: 5 s on the 32-bit clock across its wrap is in time");
    json = make_request("w2", "device.info", "{\"timeoutTicks\":250}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "w2 parses");
    oc_ni_clock_init(&clock, 0xFFFFFFFFUL - 999UL);
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 3UL, 0UL, f));
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "w2 begins");
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 3UL, f * 5UL + f / 100UL + 1UL, f));
    expect_true(dispatcher.now == 4010UL && oc_ni_execute(&dispatcher, &request, out, sizeof(out),
        &out_length) == OC_NI_OK && contains(out, "\"message\":\"timeout\""),
        "#47: 5.01 s across the 32-bit wrap expires");
    /* A late answer (screen.snapshot) is judged on the clock after it. */
    json = make_request("w3", "screen.snapshot", "{\"timeoutTicks\":150}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK, "w3 parses");
    oc_ni_clock_init(&clock, 0xFFFFFFFFUL - 499UL);
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 0UL, 0UL, f));
    expect_true(oc_ni_begin(&dispatcher, &request) == OC_NI_OK, "w3 begins");
    oc_ni_dispatcher_set_now(&dispatcher, oc_ni_clock_eclock(&clock, 0UL, f * 4UL, f));
    {
        oc_ni_image image;
        memset(&image, 0, sizeof(image));
        expect_true(oc_ni_execute_snapshot(&dispatcher, &request, &image, 0, out, sizeof(out),
            &out_length) == OC_NI_OK && contains(out, "\"message\":\"timeout\""),
            "#47: a capture that took longer than its timeout across the wrap expires");
    }
}

/* #51 review: the script uses only the helpers the native layer checks. */
static void test_run_script_helpers(void)
{
    char script[OC_NI_CMDLINE_MAX + 96U];
    const char *line;
    unsigned int helper;
    int only_helpers;
    expect_true(oc_ni_run_script_helper(0U) != NULL && strcmp(oc_ni_run_script_helper(0U), "FailAt") == 0 &&
        strcmp(oc_ni_run_script_helper(1U), "Stack") == 0 && strcmp(oc_ni_run_script_helper(2U), "Echo") == 0 &&
        oc_ni_run_script_helper(3U) == NULL, "helper list");
    expect_true(oc_ni_run_script(script, sizeof(script), "C:List", "T:x.rc") > 0U, "script built");
    /* Every line but the request's starts with the next helper. */
    only_helpers = 1;
    helper = 0U;
    for (line = script; *line != '\0'; ) {
        const char *end;
        end = strchr(line, '\n');
        if (end == NULL) { only_helpers = 0; break; }
        if (strncmp(line, "C:List\n", 7U) != 0) {
            const char *name;
            name = oc_ni_run_script_helper(helper++);
            if (name == NULL || strncmp(line, name, strlen(name)) != 0 || line[strlen(name)] != ' ')
                only_helpers = 0;
        }
        line = end + 1;
    }
    expect_true(only_helpers && helper == 3U, "#51: the script's own commands are exactly the helpers");
}

/* ------------------------------------------- #48 #56 #57: result bounds */

/* The node session's frame buffer (OC_NODE_SESSION_JSON_CAPACITY). */
#define SESSION_FRAME 12288U

/* The payloadJSON text of an ok frame, decoded; NULL when there is none. */
static const char *result_payload(const char *out)
{
    static oc_json_token tokens[512];
    static char payload[65536];
    unsigned int count;
    unsigned int params;
    unsigned int value;
    if (oc_json_parse(out, strlen(out), tokens, 512U, 16U, &count) != OC_JSON_OK || count == 0U) return NULL;
    if (oc_json_object_get(out, tokens, count, 0U, "params", &params) != OC_JSON_OK) return NULL;
    if (oc_json_object_get(out, tokens, count, params, "payloadJSON", &value) != OC_JSON_OK ||
        tokens[value].type != OC_JSON_STRING) return NULL;
    if (oc_json_copy_string(out, &tokens[value], payload, sizeof(payload)) != OC_JSON_OK) return NULL;
    return payload;
}

/* A drawer of `count` entries, listed like amiga_list_dir does it. */
typedef struct big_dir_fake {
    unsigned int count;
    int quotes;          /* names full of '"' (escape-heavy) */
    int calls;
    size_t last_cap;
} big_dir_fake;

static void big_dir_name(const big_dir_fake *fake, unsigned int i, char name[64])
{
    char *digits;
    if (fake->quotes) {
        strcpy(name, "q\"\"\"\"\"\"\"\"\"\"000");
        digits = name + 11;
    } else {
        strcpy(name, "Entry-000.info");
        digits = name + 6;
    }
    digits[0] = (char)('0' + (i / 100U) % 10U);
    digits[1] = (char)('0' + (i / 10U) % 10U);
    digits[2] = (char)('0' + i % 10U);
}

static int big_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len, int *truncated)
{
    big_dir_fake *fake;
    oc_buffer buffer;
    unsigned int i;
    fake = (big_dir_fake *)user;
    (void)path;
    fake->calls++;
    fake->last_cap = cap;
    *truncated = 0;
    if (cap < 3U) return 1;
    oc_buffer_init(&buffer, out, cap - 1U);
    oc_buffer_append_char(&buffer, '[');
    for (i = 0U; i < fake->count; i++) {
        char name[64];
        size_t mark;
        mark = buffer.length;
        big_dir_name(fake, i, name);
        if (i > 0U) oc_buffer_append_char(&buffer, ',');
        oc_buffer_append_json_string(&buffer, name);
        if (buffer.failed) {
            buffer.failed = 0;
            buffer.length = mark;
            *truncated = 1;
            break;
        }
    }
    out[buffer.length] = ']';
    out[buffer.length + 1U] = '\0';
    *len = buffer.length + 1U;
    return 0;
}

/*
 * Checks a listing payload: either the plain array (complete) or
 * {"entries":[...],"truncated":true}; every entry whole and in order.
 * Returns the number of entries, or -1.
 */
static int check_listing(const big_dir_fake *fake, const char *payload, int expect_truncated, size_t raw_cap)
{
    static oc_json_token tokens[2048];
    unsigned int count;
    unsigned int list;
    unsigned int value;
    unsigned int i;
    unsigned int element;
    if (payload == NULL ||
        oc_json_parse(payload, strlen(payload), tokens, 2048U, 8U, &count) != OC_JSON_OK || count == 0U)
        return -1;
    if (expect_truncated) {
        if (tokens[0].type != OC_JSON_OBJECT ||
            oc_json_object_get(payload, tokens, count, 0U, "entries", &list) != OC_JSON_OK ||
            oc_json_object_get(payload, tokens, count, 0U, "truncated", &value) != OC_JSON_OK ||
            !oc_json_token_equals(payload, &tokens[value], "true")) return -1;
    } else {
        if (tokens[0].type != OC_JSON_ARRAY) return -1;
        list = 0U;
    }
    if (tokens[list].type != OC_JSON_ARRAY) return -1;
    if ((size_t)(tokens[list].end - tokens[list].start) > raw_cap) return -1;
    element = 0U;
    for (i = list + 1U; i < count && tokens[i].start < tokens[list].end; i++) {
        char want[64];
        char got[64];
        if (tokens[i].parent != (int)list) continue;
        if (tokens[i].type != OC_JSON_STRING ||
            oc_json_copy_string(payload, &tokens[i], got, sizeof(got)) != OC_JSON_OK) return -1;
        big_dir_name(fake, element, want);
        if (strcmp(want, got) != 0) return -1;
        element++;
    }
    return (int)element;
}

static void test_list_dir_entry_boundary(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static big_dir_fake fake;
    static char out[SESSION_FRAME];
    static oc_ni_request request;
    size_t out_length;
    const char *json;
    int entries;
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.fs_list_dir = big_list_dir;
    oc_ni_dispatcher_init(&dispatcher, &platform);

    /* 600 entries (about 10 KB) used to be cut mid-JSON or fail with 103. */
    fake.count = 600U;
    expect_true(respond_request(&dispatcher, "L1", "fs.listDir", "{\"path\":\"SYS:Big\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true"), "#48 600-entry listing answered ok");
    expect_true(fake.last_cap <= OC_NI_OUTPUT_MAX + 1U, "#48 platform gets the output cap");
    entries = check_listing(&fake, result_payload(out), 1, OC_NI_OUTPUT_MAX);
    expect_true(entries > 400 && entries < 600, "#48 listing ends at an entry boundary and says truncated");
    expect_true(strlen(out) < sizeof(out), "#48 listing fits the session frame");

    /* maxOutputBytes bounds the array, still whole entries. */
    expect_true(respond_request(&dispatcher, "L2", "fs.listDir", "{\"path\":\"SYS:Big\",\"maxOutputBytes\":100}",
        out, sizeof(out)) == OC_NI_OK, "#48 small maxOutputBytes answered");
    entries = check_listing(&fake, result_payload(out), 1, 100U);
    expect_true(entries >= 5 && entries <= 6, "#48 small maxOutputBytes keeps whole entries");
    expect_true(respond_request(&dispatcher, "L3", "fs.listDir", "{\"path\":\"SYS:Big\",\"maxOutputBytes\":1}",
        out, sizeof(out)) == OC_NI_OK &&
        check_listing(&fake, result_payload(out), 1, 2U) == 0, "#48 tiny maxOutputBytes: empty list, truncated");

    /* A small drawer stays the plain array scripts/remote-update.mjs reads. */
    fake.count = 5U;
    expect_true(respond_request(&dispatcher, "L4", "fs.listDir", "{\"path\":\"SYS:Small\"}", out, sizeof(out)) == OC_NI_OK &&
        check_listing(&fake, result_payload(out), 0, OC_NI_OUTPUT_MAX) == 5, "#48 complete listing is the plain array");
    fake.count = 0U;
    expect_true(respond_request(&dispatcher, "L5", "fs.listDir", "{\"path\":\"SYS:Empty\"}", out, sizeof(out)) == OC_NI_OK &&
        check_listing(&fake, result_payload(out), 0, OC_NI_OUTPUT_MAX) == 0, "#48 empty drawer is []");

    /* Names full of quotes grow four times in the frame: still whole and fitting. */
    fake.count = 600U;
    fake.quotes = 1;
    expect_true(respond_request(&dispatcher, "L6", "fs.listDir", "{\"path\":\"SYS:Quotes\"}", out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true"), "#48 escape-heavy listing answered ok");
    entries = check_listing(&fake, result_payload(out), 1, OC_NI_OUTPUT_MAX);
    expect_true(entries > 0 && entries < 600, "#48 escape-heavy listing cut between entries to fit the frame");

    /* A small output buffer: the cut follows the frame, not only maxOutputBytes. */
    fake.quotes = 0;
    json = make_request("L7", "fs.listDir", "{\"path\":\"SYS:Big\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        oc_ni_begin(&dispatcher, &request) == OC_NI_OK &&
        oc_ni_execute(&dispatcher, &request, out, 2048U, &out_length) == OC_NI_OK &&
        out_length < 2048U && contains(out, "\"ok\":true"), "#48 listing fits a 2 KB frame");
    check_frame(out, "L7");
    entries = check_listing(&fake, result_payload(out), 1, OC_NI_OUTPUT_MAX);
    expect_true(entries > 10 && entries < 200, "#48 2 KB frame holds whole entries");
}

static int json_device_info(void *user, char *out, size_t cap, size_t *len)
{
    static const char info[] = "{\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"cpu\":\"m68k\"}";
    (void)user;
    if (cap <= strlen(info)) return 1;
    strcpy(out, info);
    *len = strlen(info);
    return 0;
}

static void test_structured_results_whole(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static char out[SESSION_FRAME];
    const char *payload;
    platform_init(&platform, &fs);
    platform.device_info = json_device_info;
    oc_ni_dispatcher_init(&dispatcher, &platform);

    expect_true(respond_request(&dispatcher, "S1", "device.info", "{\"maxOutputBytes\":5}", out, sizeof(out)) == OC_NI_OK,
        "#48 device.info with small maxOutputBytes answered");
    payload = result_payload(out);
    expect_true(payload != NULL && strcmp(payload,
        "{\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"cpu\":\"m68k\"}") == 0,
        "#48 device.info JSON is never cut");
    expect_true(respond_request(&dispatcher, "S2", "system.which", "{\"bins\":[\"lha\"],\"maxOutputBytes\":4}",
        out, sizeof(out)) == OC_NI_OK && (payload = result_payload(out)) != NULL &&
        strcmp(payload, "{\"bins\":{\"lha\":\"C:lha\"}}") == 0, "#48 system.which JSON is never cut");
    expect_true(run_request(&dispatcher, "S3", "fs.writeFile",
        "{\"path\":\"RAM:j\",\"data\":\"{\\\"a\\\":1\",\"idempotencyKey\":\"S3\"}", out, sizeof(out)) == OC_NI_OK,
        "#48 JSON-looking file written");
    expect_true(respond_request(&dispatcher, "S4", "fs.hash", "{\"path\":\"RAM:j\",\"maxOutputBytes\":4}",
        out, sizeof(out)) == OC_NI_OK && (payload = result_payload(out)) != NULL &&
        contains(payload, "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"bytes\":6}"),
        "#48 fs.hash JSON is never cut");
    /* File text that looks like JSON is a value, not raw payloadJSON. */
    expect_true(respond_request(&dispatcher, "S5", "fs.readFile", "{\"path\":\"RAM:j\"}", out, sizeof(out)) == OC_NI_OK &&
        (payload = result_payload(out)) != NULL &&
        strcmp(payload, "{\"value\":\"{\\\"a\\\":1\",\"truncated\":false}") == 0,
        "#48 file text starting with { stays a string value");
    expect_true(respond_request(&dispatcher, "S6", "fs.readFile", "{\"path\":\"RAM:j\",\"maxOutputBytes\":3}",
        out, sizeof(out)) == OC_NI_OK && (payload = result_payload(out)) != NULL &&
        strcmp(payload, "{\"value\":\"{\\\"a\",\"truncated\":true}") == 0,
        "#48 cut file text keeps truncated:true");
}

static void test_nul_in_inputs_and_outputs(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static char out[SESSION_FRAME];
    oc_json_token tokens[4];
    unsigned int count;
    char text[16];
    int truncated;
    const char *payload;
    const char *json;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);

    /* The JSON layer: a C string cannot carry U+0000. */
    json = "[\"ab\\u0000cd\"]";
    expect_true(oc_json_parse(json, strlen(json), tokens, 4U, 4U, &count) == OC_JSON_OK && count == 2U,
        "#56 NUL fixture parses");
    strcpy(text, "x");
    expect_true(oc_json_copy_string(json, &tokens[1], text, sizeof(text)) == OC_JSON_INVALID && text[0] == '\0',
        "#56 oc_json_copy_string refuses \\u0000");
    expect_true(oc_json_copy_string_prefix(json, &tokens[1], text, sizeof(text), &truncated) == OC_JSON_OK &&
        strcmp(text, "ab") == 0 && !truncated, "#56 display prefix copy unchanged");

    /* Paths, data, command lines and bins: refused, nothing runs. */
    expect_true(run_request(&dispatcher, "N1", "fs.readFile", "{\"path\":\"RAM:a\\u0000b\"}", out, sizeof(out)) ==
        OC_NI_WRONG_TYPE, "#56 path with \\u0000 refused");
    expect_true(run_request(&dispatcher, "N2", "fs.writeFile",
        "{\"path\":\"RAM:n\",\"data\":\"ab\\u0000cd\",\"idempotencyKey\":\"N2\"}", out, sizeof(out)) ==
        OC_NI_WRONG_TYPE && fs.write_calls == 0, "#56 text data with \\u0000 refused, not written short");
    expect_true(run_request(&dispatcher, "N3", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\\u0000 >RAM:x\",\"idempotencyKey\":\"N3\"}", out, sizeof(out)) ==
        OC_NI_WRONG_TYPE && fs.run_calls == 0, "#56 command line with \\u0000 refused, not run");
    expect_true(run_request(&dispatcher, "N4", "system.which", "{\"bins\":[\"lh\\u0000a\"]}", out, sizeof(out)) ==
        OC_NI_WRONG_TYPE, "#56 bin with \\u0000 refused");
    /* paramsJSON itself cut at a NUL used to drop what followed. */
    strcpy(request_json, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":\"N5\","
        "\"nodeId\":\"amiga-node\",\"command\":\"fs.readFile\","
        "\"paramsJSON\":\"{\\\"path\\\":\\\"RAM:a\\\"}\\u0000{\\\"x\\\":1}\"}}");
    expect_true(oc_ni_parse_request(request_json, strlen(request_json), &request) == OC_NI_WRONG_TYPE,
        "#56 paramsJSON with \\u0000 refused");
    /* The Gateway still gets one answer. */
    expect_true(respond_request(&dispatcher, "N6", "fs.readFile", "{\"path\":\"RAM:a\\u0000b\"}", out, sizeof(out)) ==
        OC_NI_OK && contains(out, "\"ok\":false") && contains(out, "INVALID_REQUEST"),
        "#56 refusal answered as INVALID_REQUEST");

    /* Output bytes after a NUL are sent, as \u0000, not dropped. */
    expect_true(run_request(&dispatcher, "N7", "fs.writeFile",
        "{\"path\":\"RAM:z\",\"dataBase64\":\"YQBiAGM=\",\"idempotencyKey\":\"N7\"}", out, sizeof(out)) == OC_NI_OK,
        "#56 binary fixture written");
    expect_true(respond_request(&dispatcher, "N8", "fs.readFile", "{\"path\":\"RAM:z\"}", out, sizeof(out)) == OC_NI_OK &&
        (payload = result_payload(out)) != NULL &&
        strcmp(payload, "{\"value\":\"a\\u0000b\\u0000c\",\"truncated\":false}") == 0,
        "#56 text output keeps bytes after NUL");
}

/* system.run whose output is `length` copies of `pattern`. */
typedef struct noisy_run_fake {
    const char *pattern;
    size_t length;
    int calls;
} noisy_run_fake;

static int noisy_run(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code)
{
    noisy_run_fake *fake;
    size_t i;
    size_t step;
    fake = (noisy_run_fake *)user;
    (void)command_line;
    fake->calls++;
    step = strlen(fake->pattern);
    for (i = 0U; i + step <= fake->length && i + step < cap; i += step) memcpy(out + i, fake->pattern, step);
    out[i] = '\0';
    *len = i;
    *exit_code = 0L;
    return 0;
}

/* stdout decoded from a run payload, with its truncated flag. */
static int run_stdout(const char *out, char *stdout_text, size_t capacity, int *truncated)
{
    static oc_json_token tokens[64];
    const char *payload;
    unsigned int count;
    unsigned int value;
    payload = result_payload(out);
    if (payload == NULL || oc_json_parse(payload, strlen(payload), tokens, 64U, 8U, &count) != OC_JSON_OK) return 0;
    if (oc_json_object_get(payload, tokens, count, 0U, "truncated", &value) != OC_JSON_OK) return 0;
    *truncated = oc_json_token_equals(payload, &tokens[value], "true");
    if (oc_json_object_get(payload, tokens, count, 0U, "stdout", &value) != OC_JSON_OK) return 0;
    return oc_json_copy_string(payload, &tokens[value], stdout_text, capacity) == OC_JSON_OK;
}

static void test_escape_heavy_output_bounded(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static noisy_run_fake fake;
    static char out[SESSION_FRAME];
    static char text[OC_NI_SCRATCH_MAX];
    static const char *patterns[] = { "\001", "\"", "\\", "\n", "\303\244\"" };
    static const char *names[] = { "#57 control bytes", "#57 quotes", "#57 backslashes", "#57 newlines",
        "#57 UTF-8 and quotes" };
    unsigned int p;
    int truncated;
    platform_init(&platform, &fs);
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = noisy_run;
    platform.system_run_bounded = NULL;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);

    for (p = 0U; p < sizeof(patterns) / sizeof(patterns[0]); p++) {
        char id[8];
        char params[96];
        size_t i;
        int whole;
        id[0] = 'E';
        id[1] = (char)('0' + p);
        id[2] = '\0';
        strcpy(params, "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":\"");
        strcat(params, id);
        strcat(params, "\"}");
        fake.pattern = patterns[p];
        fake.length = OC_NI_OUTPUT_MAX;
        fake.calls = 0;
        expect_true(respond_request(&dispatcher, id, "system.run", params, out, sizeof(out)) == OC_NI_OK &&
            fake.calls == 1, names[p]);
        expect_true(contains(out, "\"ok\":true") && !contains(out, "too large"), "#57 ran command answered ok");
        expect_true(run_stdout(out, text, sizeof(text), &truncated) && truncated && text[0] != '\0',
            "#57 output cut and flagged truncated");
        /* Whole escapes and whole UTF-8 sequences only: a prefix of the
         * output that does not end inside a character. */
        whole = 1;
        for (i = 0U; whole && text[i] != '\0'; i++)
            if (text[i] != patterns[p][i % strlen(patterns[p])]) whole = 0;
        if (whole && i > 0U && (unsigned char)text[i - 1U] >= 0xc0U) whole = 0;
        expect_true(whole, "#57 cut at a character boundary");
    }
    /* Plenty of room: the whole output, not truncated. */
    fake.pattern = "\"";
    fake.length = 100U;
    expect_true(respond_request(&dispatcher, "E9", "system.run",
        "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":\"E9\"}", out, sizeof(out)) == OC_NI_OK &&
        run_stdout(out, text, sizeof(text), &truncated) && !truncated && strlen(text) == 100U,
        "#57 short escape-heavy output complete");
}

/* Structure of UTF-8 only: every lead byte followed by all its continuation bytes. */
static int utf8_well_formed(const char *text, size_t length)
{
    size_t i;
    i = 0U;
    while (i < length) {
        unsigned char c;
        size_t need;
        size_t k;
        c = (unsigned char)text[i];
        if (c < 0x80U) need = 1U;
        else if (c >= 0xc0U && c < 0xe0U) need = 2U;
        else if (c >= 0xe0U && c < 0xf0U) need = 3U;
        else if (c >= 0xf0U && c < 0xf8U) need = 4U;
        else return 0;
        if (i + need > length) return 0;
        for (k = 1U; k < need; k++)
            if (((unsigned char)text[i + k] & 0xc0U) != 0x80U) return 0;
        i += need;
    }
    return 1;
}

/* Output like noisy_run, but filled byte by byte up to the platform's own
 * limit, so the platform itself stops inside a character. */
static int bytewise_run(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code)
{
    noisy_run_fake *fake;
    size_t i;
    size_t step;
    fake = (noisy_run_fake *)user;
    (void)command_line;
    fake->calls++;
    step = strlen(fake->pattern);
    for (i = 0U; i < fake->length && i + 1U < cap; i++) out[i] = fake->pattern[i % step];
    out[i] = '\0';
    *len = i;
    *exit_code = 0L;
    return 0;
}

static void test_text_cut_keeps_characters(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static noisy_run_fake fake;
    static char out[SESSION_FRAME];
    static char text[OC_NI_SCRATCH_MAX];
    static char expected[256];
    static const char *patterns[] = { "\303\244", "\342\202\254", "\360\237\246\200", "a\303\244\342\202\254" };
    static const unsigned long caps[] = { 0UL, 1UL, 2UL, 3UL, 4UL, 5UL, 6UL, 7UL, 8UL, 9UL, 8191UL, 8190UL };
    /* "a", NUL, three euro signs: characters end at 1, 2, 5, 8 and 11. */
    static const unsigned char file_bytes[11] = { 'a', 0U, 0xe2U, 0x82U, 0xacU, 0xe2U, 0x82U, 0xacU, 0xe2U, 0x82U, 0xacU };
    static const size_t boundaries[] = { 0U, 1U, 2U, 5U, 8U, 11U };
    char encoded[32];
    char params[160];
    unsigned int p;
    unsigned int c;
    unsigned int sizes;
    int truncated;
    int all_ok;
    const char *payload;
    oc_buffer format;
    platform_init(&platform, &fs);
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);

    /* fs.readFile text: cut at the last whole character within maxOutputBytes,
     * the NUL kept as \u0000. */
    expect_true(oc_base64_encode(file_bytes, sizeof(file_bytes), encoded, sizeof(encoded)) == OC_BASE64_OK,
        "#48 UTF-8 fixture encoded");
    strcpy(params, "{\"path\":\"RAM:u\",\"dataBase64\":\"");
    strcat(params, encoded);
    strcat(params, "\",\"idempotencyKey\":\"U0\"}");
    expect_true(run_request(&dispatcher, "U0", "fs.writeFile", params, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":true"), "#48 UTF-8 fixture written");
    all_ok = 1;
    for (c = 1U; c <= 11U; c++) {
        size_t cut;
        size_t b;
        size_t k;
        cut = 0U;
        for (b = 0U; b < sizeof(boundaries) / sizeof(boundaries[0]); b++)
            if (boundaries[b] <= c) cut = boundaries[b];
        strcpy(expected, "{\"value\":\"");
        for (k = 0U; k < cut; k++) {
            if (file_bytes[k] == 0U) strcat(expected, "\\u0000");
            else {
                size_t at;
                at = strlen(expected);
                expected[at] = (char)file_bytes[k];
                expected[at + 1U] = '\0';
            }
        }
        strcat(expected, c < 11U ? "\",\"truncated\":true}" : "\",\"truncated\":false}");
        oc_buffer_init(&format, params, sizeof(params));
        oc_buffer_append_text(&format, "{\"path\":\"RAM:u\",\"maxOutputBytes\":");
        oc_buffer_append_ulong(&format, (unsigned long)c);
        oc_buffer_append_char(&format, '}');
        expect_true(oc_buffer_finish(&format), "#48 readFile params built");
        if (respond_request(&dispatcher, "U1", "fs.readFile", params, out, sizeof(out)) != OC_NI_OK ||
            (payload = result_payload(out)) == NULL || strcmp(payload, expected) != 0) {
            all_ok = 0;
            fprintf(stderr, "readFile cut %u: %s\n", c, payload != NULL ? payload : out);
        }
    }
    expect_true(all_ok, "#48 fs.readFile text cut never splits a UTF-8 character, NUL kept");

    /* Binary reads stay cut at the byte: bytes, not characters. */
    expect_true(respond_request(&dispatcher, "U2", "fs.readFile",
        "{\"path\":\"RAM:u\",\"encoding\":\"base64\",\"maxOutputBytes\":3}", out, sizeof(out)) == OC_NI_OK &&
        (payload = result_payload(out)) != NULL &&
        strcmp(payload, "{\"encoding\":\"base64\",\"base64\":\"YQDi\",\"bytes\":3,\"truncated\":true}") == 0,
        "#48 base64 read cut at the byte, NUL and partial sequence kept");

    /* system.run: cut by maxOutputBytes, by the default cap, and after the
     * platform already stopped inside a character at its own limit. */
    memset(&fake, 0, sizeof(fake));
    platform.user = &fake;
    platform.system_run = bytewise_run;
    platform.system_run_bounded = NULL;
    oc_ni_dispatcher_init(&dispatcher, &platform);
    oc_ni_dispatcher_set_trust(&dispatcher, OC_NI_TRUST_TRUSTED);
    all_ok = 1;
    sizes = 0U;
    for (p = 0U; p < sizeof(patterns) / sizeof(patterns[0]); p++) {
        for (c = 0U; c < sizeof(caps) / sizeof(caps[0]); c++) {
            unsigned int lengths;
            for (lengths = 0U; lengths < 2U; lengths++) {
                size_t cap;
                size_t got;
                size_t i;
                char id[16];
                fake.pattern = patterns[p];
                /* Longer than the platform buffer: the platform cuts first. */
                fake.length = lengths == 0U ? OC_NI_OUTPUT_MAX + 100U : 3U * OC_NI_SCRATCH_MAX;
                oc_buffer_init(&format, id, sizeof(id));
                oc_buffer_append_char(&format, 'R');
                oc_buffer_append_ulong(&format, (unsigned long)p);
                oc_buffer_append_char(&format, '-');
                oc_buffer_append_ulong(&format, (unsigned long)c);
                oc_buffer_append_char(&format, '-');
                oc_buffer_append_ulong(&format, (unsigned long)lengths);
                expect_true(oc_buffer_finish(&format), "#48 run id built");
                oc_buffer_init(&format, params, sizeof(params));
                oc_buffer_append_text(&format, "{\"command\":[\"x\"],\"rawCommand\":\"C:Version\",\"idempotencyKey\":");
                oc_buffer_append_json_string(&format, id);
                if (caps[c] != 0UL) {
                    oc_buffer_append_text(&format, ",\"maxOutputBytes\":");
                    oc_buffer_append_ulong(&format, caps[c]);
                }
                oc_buffer_append_char(&format, '}');
                expect_true(oc_buffer_finish(&format), "#48 run params built");
                cap = caps[c] == 0UL ? OC_NI_OUTPUT_MAX : (size_t)caps[c];
                sizes++;
                if (respond_request(&dispatcher, id, "system.run", params, out, sizeof(out)) != OC_NI_OK ||
                    !run_stdout(out, text, sizeof(text), &truncated) || !truncated) {
                    all_ok = 0;
                    fprintf(stderr, "run %s: no truncated stdout\n", id);
                    continue;
                }
                got = strlen(text);
                for (i = 0U; i < got; i++)
                    if (text[i] != patterns[p][i % strlen(patterns[p])]) break;
                if (i != got || got > cap || got + 4U <= cap || !utf8_well_formed(text, got)) {
                    all_ok = 0;
                    fprintf(stderr, "run %s: %lu bytes of cap %lu not a whole-character prefix\n",
                        id, (unsigned long)got, (unsigned long)cap);
                }
            }
        }
    }
    expect_true(all_ok && sizes == 96U, "#48 system.run stdout cut never splits a UTF-8 character");
}

/* Platform answers that break their command's promise. */
static const char *broken_output;

static int broken_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len, int *truncated)
{
    (void)user;
    (void)path;
    *truncated = 0;
    if (strlen(broken_output) >= cap) return 1;
    strcpy(out, broken_output);
    *len = strlen(out);
    return 0;
}

static int broken_device_info(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (strlen(broken_output) >= cap) return 1;
    strcpy(out, broken_output);
    *len = strlen(out);
    return 0;
}

static void test_malformed_platform_results(void)
{
    static fake_platform fs;
    static oc_ni_platform platform;
    static oc_ni_dispatcher dispatcher;
    static oc_ni_request request;
    static char out[SESSION_FRAME];
    static const char *bad_lists[] = {
        "Work:a\nWork:b",          /* not JSON */
        "[\"a\",\"b\"",            /* not closed */
        "[\"a\"]x",                /* trailing bytes */
        "[\"a\\x\"]",              /* bad escape */
        "[\"a\\u00g0\"]",          /* bad \\u escape */
        "[\"a\",]",                /* empty element */
        "[1,2]",                   /* not names */
        "{\"entries\":[]}",        /* an object */
        ""                         /* nothing */
    };
    unsigned int i;
    int all_ok;
    size_t out_length;
    const char *json;
    platform_init(&platform, &fs);
    platform.fs_list_dir = broken_list_dir;
    oc_ni_dispatcher_init(&dispatcher, &platform);

    all_ok = 1;
    for (i = 0U; i < sizeof(bad_lists) / sizeof(bad_lists[0]); i++) {
        broken_output = bad_lists[i];
        if (respond_request(&dispatcher, "B1", "fs.listDir", "{\"path\":\"SYS:Bad\"}", out, sizeof(out)) != OC_NI_OK ||
            !contains(out, "\"ok\":false") || !contains(out, "\"code\":\"UNAVAILABLE\"") ||
            !contains(out, "fs.listDir: malformed platform result") || contains(out, "too large")) {
            all_ok = 0;
            fprintf(stderr, "bad list %u: %s\n", i, out);
        }
    }
    expect_true(all_ok, "#48 malformed listing refused as malformed, not as too large");

    /* Well-formed edge cases still pass. */
    broken_output = "[\"a\\\"b\",\"\\u00e4\\/\\n\",\"\"]";
    expect_true(respond_request(&dispatcher, "B2", "fs.listDir", "{\"path\":\"SYS:Ok\"}", out, sizeof(out)) == OC_NI_OK &&
        result_payload(out) != NULL && strcmp(result_payload(out), broken_output) == 0,
        "#48 escaped names are a valid listing");

    /* A valid listing in a frame too small: a size error, and one that
     * only the caller can answer (no result written). */
    broken_output = "[\"Work:a\",\"Work:b\"]";
    json = make_request("B3", "fs.listDir", "{\"path\":\"SYS:Ok\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        oc_ni_begin(&dispatcher, &request) == OC_NI_OK &&
        oc_ni_execute(&dispatcher, &request, out, 140U, &out_length) == OC_NI_BUFFER_TOO_SMALL,
        "#48 valid listing too big for the frame is a size error");
    /* A malformed one in a small frame is still told apart (its error
     * text needs about 200 bytes). */
    broken_output = "[\"Work:a\",";
    json = make_request("B4", "fs.listDir", "{\"path\":\"SYS:Ok\"}");
    expect_true(oc_ni_parse_request(json, strlen(json), &request) == OC_NI_OK &&
        oc_ni_begin(&dispatcher, &request) == OC_NI_OK &&
        oc_ni_execute(&dispatcher, &request, out, 260U, &out_length) == OC_NI_OK &&
        contains(out, "malformed platform result"), "#48 malformed listing told apart in a small frame");

    /* device.info must be the object it promises; text is not sniffed into one. */
    platform.device_info = broken_device_info;
    broken_output = "A1200/68030";
    expect_true(respond_request(&dispatcher, "B5", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "\"ok\":false") && contains(out, "device.info: malformed platform result"),
        "#48 device.info text refused as malformed");
    broken_output = "[\"x\"]";
    expect_true(respond_request(&dispatcher, "B6", "device.info", NULL, out, sizeof(out)) == OC_NI_OK &&
        contains(out, "device.info: malformed platform result"), "#48 device.info array refused as malformed");

    /* The text snapshot fallback is text even when it looks like JSON. */
    expect_true(run_request(&dispatcher, "B7", "screen.snapshot", NULL, out, sizeof(out)) == OC_NI_OK &&
        result_payload(out) != NULL &&
        strcmp(result_payload(out), "{\"value\":\"iff:640x256x4\",\"truncated\":false}") == 0,
        "#48 text snapshot is a string value");
}

int main(void)
{
    test_path_validation();
    test_parse_request();
    test_parse_cancel();
    test_write_lifecycle();
    test_path_rejection();
    test_idempotency();
    test_truncation();
    test_cancel_and_timeout();
    test_progress_exactly_once();
    test_system_run_approval();
    test_queries_and_slots();
    test_every_error_is_answered();
    test_gateway_shaped_system_run();
    test_snapshot_result();
    test_trust_policy();
    test_chunked_write();
    test_hash();
    test_app_update_dispatch();
    test_safe_allowlist_read_only();
    test_install_state_protected();
    test_conflicting_approvals_deny();
    test_custom_state_protected();
    test_sensitive_mutations_need_trusted_approval();
    test_resource_locations_need_trusted_approval();
    test_duplicate_and_escaped_keys();
    test_run_timeout_units();
    test_run_watch_bounded();
    test_bounded_system_run();
    test_native_harness_run_envelope();
    test_while_running();
    test_run_watch_never_found();
    test_run_line_rules();
    test_run_output_classification();
    test_run_supervise_normal();
    test_run_stale_handle();
    test_run_output_unknown();
    test_run_reap_evidence();
    test_run_supervise_bounds();
    test_run_outcome_mapping();
    test_two_runs();
    test_busy_reply_bound();
    test_timeout_clock_wrap();
    test_answered_id_reuses_its_slot();
    test_run_cwd();
    test_run_script();
    test_run_cwd_program_rules();
    test_run_cwd_needs_plan();
    test_replay_bound_to_command();
    test_dispatcher_clock();
    test_run_script_helpers();
    test_list_dir_entry_boundary();
    test_structured_results_whole();
    test_nul_in_inputs_and_outputs();
    test_escape_heavy_output_bounded();
    test_text_cut_keeps_characters();
    test_malformed_platform_results();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_node_invoke: all tests passed (%u result frames validated)\n", frames_checked);
    return 0;
}
