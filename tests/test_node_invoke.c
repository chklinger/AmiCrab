#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_amiga_path.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_png.h"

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
    if (cap < 16U) return 1;
    strcpy(out, "A1200/68030");
    *len = strlen(out);
    return 0;
}

static int fake_device_status(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    if (cap < 16U) return 1;
    strcpy(out, "chip:512k ok");
    *len = strlen(out);
    return 0;
}

static int fake_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len)
{
    fake_platform *fs;
    size_t prefix;
    size_t used;
    unsigned int i;
    fs = (fake_platform *)user;
    prefix = strlen(path);
    used = 0U;
    out[0] = '\0';
    for (i = 0U; i < FAKE_FILES; i++) {
        const fake_file *file;
        size_t name_length;
        file = &fs->files[i];
        if (!file->used || strncmp(file->path, path, prefix) != 0) continue;
        name_length = strlen(file->path);
        if (used + name_length + 1U >= cap) return 1;
        if (used > 0U) out[used++] = '\n';
        strcpy(out + used, file->path);
        used += name_length;
    }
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
    expect_true(request.max_output_bytes == 100UL && request.timeout_ticks == 5UL, "numeric params parsed");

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
    oc_ni_dispatcher_set_now(&dispatcher, 106UL);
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
        "{\"command\":[\"list\",\"Work:\"],\"rawCommand\":\"list Work:\","
        "\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"}",
        out, sizeof(out)) == OC_NI_OK, "prepare runs");
    expect_true(contains(out, "\\\"plan\\\"") && contains(out, "list Work:") &&
        contains(out, "main") && contains(out, "agent:main:main"),
        "prepare returns an interoperable approval plan");
    expect_true(contains(out, "\\\"ask\\\":\\\"off\\\""),
        "allowlisted read-only command does not prompt");

    expect_true(run_request(&dispatcher, "prep-gui", "system.run.prepare",
        "{\"command\":[\"SYS:Tools/TextEdit\",\"S:User-Startup\"],"
        "\"rawCommand\":\"SYS:Tools/TextEdit S:User-Startup\"}",
        out, sizeof(out)) == OC_NI_OK, "allowlisted GUI prepare runs");
    expect_true(contains(out, "\\\"ask\\\":\\\"off\\\""),
        "allowlisted GUI application does not prompt");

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
        "{\"command\":[\"version\"],\"rawCommand\":\"version\","
        "\"systemRunPlan\":{\"argv\":[\"version\"],\"cwd\":null,\"commandText\":\"version\","
        "\"commandPreview\":null,\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"},"
        "\"timeoutMs\":30000,\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\","
        "\"runId\":\"5f0c7c1e-3b0f-4a43-9a7e-1d1f3c0e9b11\",\"suppressNotifyOnExit\":true}",
        out, sizeof(out)) == OC_NI_OK, "preapproved run answered");
    expect_true(contains(out, "ran:version") && fs.run_calls == 1, "preapproved run executes");

    /* Direct `openclaw nodes invoke --command system.run` of a safe command. */
    expect_true(respond_request(&dispatcher, "g2", "system.run",
        "{\"command\":[\"list\",\"RAM:\"],\"rawCommand\":\"list RAM:\",\"idempotencyKey\":\"g2\"}",
        out, sizeof(out)) == OC_NI_OK, "direct safe run answered");
    expect_true(contains(out, "ran:list RAM:") && fs.run_calls == 2, "direct safe run executes");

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
        "{\"command\":[\"version\"],\"rawCommand\":\"version\",\"runId\":\"g5\","
        "\"approved\":null,\"approvalDecision\":null}", out, sizeof(out)) == OC_NI_OK, "null approvals answered");
    expect_true(contains(out, "ran:version") && fs.run_calls == 5, "null approvals mean absent");

    /* The plan binds the command. */
    expect_true(respond_request(&dispatcher, "g6", "system.run",
        "{\"command\":[\"delete\",\"RAM:z\"],\"rawCommand\":\"delete RAM:other\","
        "\"systemRunPlan\":{\"argv\":[\"delete\",\"RAM:z\"],\"commandText\":\"delete RAM:z\"},"
        "\"runId\":\"approval-3\",\"approved\":true,\"approvalDecision\":\"allow-once\"}",
        out, sizeof(out)) == OC_NI_OK, "mismatched plan answered");
    expect_true(contains(out, "approval-plan-mismatch") && fs.run_calls == 5, "mismatched plan refused");

    /* Gateway-shaped prepare. */
    expect_true(respond_request(&dispatcher, "g7", "system.run.prepare",
        "{\"command\":[\"version\"],\"security\":\"full\",\"ask\":\"on-miss\",\"rawCommand\":\"version\","
        "\"agentId\":\"main\",\"sessionKey\":\"agent:main:main\"}", out, sizeof(out)) == OC_NI_OK,
        "prepare answered");
    expect_true(contains(out, "\\\"ask\\\":\\\"off\\\""), "version is ask:off");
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
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_node_invoke: all tests passed (%u result frames validated)\n", frames_checked);
    return 0;
}
