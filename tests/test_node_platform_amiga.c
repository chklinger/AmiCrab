#include <stdio.h>
#include <string.h>

#include <proto/dos.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_node_platform_amiga.h"
#include "openclaw/oc_png.h"
#include <exec/memory.h>
#include <proto/exec.h>

#include "node_run_envelope.h"

static char request_json[6144];

/* Why the last run()/answer() failed, printed by REQUIRE_STEP (#14). */
static const char *last_stage = "none";
static int last_code;
static const oc_ni_dispatcher *last_dispatcher;

/* system.run needs a Gateway wait that covers its reply margin (#14 M1). */
static unsigned long envelope_ms(const char *command)
{
    return strncmp(command, "system.run", 10U) == 0 && (command[10] == '\0' || command[10] == '.')
        ? OC_TEST_NATIVE_RUN_ENVELOPE_MS : OC_TEST_NATIVE_FILE_ENVELOPE_MS;
}

static const char *make_request(const char *id, const char *command, const char *params)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, request_json, sizeof(request_json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":\"amiga-native-test\",\"command\":");
    oc_buffer_append_json_string(&buffer, command);
    oc_buffer_append_text(&buffer, ",\"timeoutMs\":");
    oc_buffer_append_ulong(&buffer, envelope_ms(command));
    oc_buffer_append_text(&buffer, ",\"idempotencyKey\":");
    oc_buffer_append_json_string(&buffer, id);
    if (params != NULL) {
        oc_buffer_append_text(&buffer, ",\"paramsJSON\":");
        oc_buffer_append_json_string(&buffer, params);
    }
    oc_buffer_append_text(&buffer, "}}");
    return oc_buffer_finish(&buffer) ? request_json : NULL;
}

static int run(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *command,
    const char *params,
    char *output,
    size_t output_capacity)
{
    const char *json;
    static oc_ni_request request;
    size_t output_length;
    last_dispatcher = dispatcher;
    dispatcher->detail[0] = '\0';
    last_code = 0;
    output[0] = '\0';
    json = make_request(id, command, params);
    if (json == NULL) {
        last_stage = "make-request";
        return 0;
    }
    last_stage = "parse";
    if ((last_code = (int)oc_ni_parse_request(json, strlen(json), &request)) != OC_NI_OK) return 0;
    last_stage = "begin";
    if ((last_code = (int)oc_ni_begin(dispatcher, &request)) != OC_NI_OK) return 0;
    last_stage = "execute";
    if ((last_code = (int)oc_ni_execute(dispatcher, &request, output, output_capacity, &output_length)) != OC_NI_OK)
        return 0;
    last_stage = "result";
    return strstr(output, "\"ok\":true") != NULL;
}

/*
 * #48: a fs.listDir result frame of the 600-entry drawer. The payload must be
 * the plain array (complete) or {"entries":[...],"truncated":true}; every
 * element a whole "Entry-NNN.info" name (NNN < 600) seen once; the array
 * within `raw_cap` bytes. Returns the number of names, or -1.
 */
static oc_json_token listing_tokens[1100];
static char listing_payload[OC_NI_SCRATCH_MAX];

static int check_big_listing(const char *frame, size_t raw_cap, int *truncated)
{
    unsigned char seen[600];
    unsigned int count;
    unsigned int params;
    unsigned int value;
    unsigned int list;
    unsigned int i;
    int names;
    if (oc_json_parse(frame, strlen(frame), listing_tokens, 1100U, 16U, &count) != OC_JSON_OK || count == 0U ||
        oc_json_object_get(frame, listing_tokens, count, 0U, "params", &params) != OC_JSON_OK ||
        oc_json_object_get(frame, listing_tokens, count, params, "payloadJSON", &value) != OC_JSON_OK ||
        listing_tokens[value].type != OC_JSON_STRING ||
        oc_json_copy_string(frame, &listing_tokens[value], listing_payload, sizeof(listing_payload)) != OC_JSON_OK)
        return -1;
    if (oc_json_parse(listing_payload, strlen(listing_payload), listing_tokens, 1100U, 8U, &count) != OC_JSON_OK ||
        count == 0U) return -1;
    if (listing_tokens[0].type == OC_JSON_ARRAY) {
        list = 0U;
        *truncated = 0;
    } else if (listing_tokens[0].type == OC_JSON_OBJECT &&
        oc_json_object_get(listing_payload, listing_tokens, count, 0U, "entries", &list) == OC_JSON_OK &&
        oc_json_object_get(listing_payload, listing_tokens, count, 0U, "truncated", &value) == OC_JSON_OK &&
        oc_json_token_equals(listing_payload, &listing_tokens[value], "true") &&
        listing_tokens[list].type == OC_JSON_ARRAY) {
        *truncated = 1;
    } else return -1;
    if ((size_t)(listing_tokens[list].end - listing_tokens[list].start) > raw_cap) return -1;
    memset(seen, 0, sizeof(seen));
    names = 0;
    for (i = list + 1U; i < count && listing_tokens[i].start < listing_tokens[list].end; i++) {
        char name[32];
        unsigned int number;
        if (listing_tokens[i].parent != (int)list) continue;
        if (listing_tokens[i].type != OC_JSON_STRING ||
            oc_json_copy_string(listing_payload, &listing_tokens[i], name, sizeof(name)) != OC_JSON_OK ||
            strlen(name) != 14U || strncmp(name, "Entry-", 6U) != 0 || strcmp(name + 9, ".info") != 0 ||
            name[6] < '0' || name[6] > '9' || name[7] < '0' || name[7] > '9' || name[8] < '0' || name[8] > '9')
            return -1;
        number = (unsigned int)(name[6] - '0') * 100U + (unsigned int)(name[7] - '0') * 10U +
            (unsigned int)(name[8] - '0');
        if (number >= 600U || seen[number]) return -1;
        seen[number] = 1U;
        names++;
    }
    return names;
}

static unsigned long bench_bytes;

static int bench_sink(void *user, const unsigned char *data, size_t length)
{
    (void)user;
    (void)data;
    bench_bytes += (unsigned long)length;
    return 1;
}

static unsigned long ticks_now(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Minute * 3000UL + (unsigned long)stamp.ds_Tick;
}

/* Encoder alone on a synthetic text-like screen, without screen reads. */
static void bench_encoder(unsigned long width, unsigned long height, unsigned int depth)
{
    static const unsigned char palette[768];
    static unsigned char rows[12][1024];
    oc_png_encoder *encoder;
    unsigned char pens[1024];
    unsigned long x;
    unsigned long y;
    unsigned long start;
    encoder = (oc_png_encoder *)AllocVec(sizeof(oc_png_encoder), MEMF_ANY);
    if (encoder == NULL || width > 1024UL) return;
    for (y = 0UL; y < 12UL; y++) {
        for (x = 0UL; x < width; x++)
            pens[x] = (unsigned char)((y < 8UL && x % 9UL < 8UL &&
                ((x * 7UL + y * 13UL + (x / 9UL) * 5UL) % 5UL) < 2UL) ? 1U : 0U);
        oc_png_pack_row(pens, width, depth, rows[y]);
    }
    bench_bytes = 0UL;
    start = ticks_now();
    (void)oc_png_begin(encoder, width, height, depth, 3U, palette, 1U << depth, bench_sink, NULL);
    for (y = 0UL; y < height; y++) (void)oc_png_row(encoder, rows[(y + y / 12UL) % 12UL]);
    (void)oc_png_end(encoder);
    printf("native encoder only: %lux%lu depth %u png_bytes=%lu repeated_rows=%lu ticks=%lu\n",
        width, height, depth, bench_bytes, encoder->repeated_rows, ticks_now() - start);
    FreeVec(encoder);
}

/* Production path: any answer counts; the caller checks its contents. */
static int answer(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *command,
    const char *params,
    char *output,
    size_t output_capacity)
{
    static oc_ni_request request;
    const char *json;
    size_t output_length;
    int needs_snapshot;
    last_dispatcher = dispatcher;
    dispatcher->detail[0] = '\0';
    last_stage = "respond";
    last_code = 0;
    output[0] = '\0';
    json = make_request(id, command, params);
    if (json == NULL) return 0;
    last_code = (int)oc_ni_respond(dispatcher, json, strlen(json), &request, &needs_snapshot,
        output, output_capacity, &output_length);
    return last_code == OC_NI_OK && !needs_snapshot;
}

/* The exact reason on the next emulator run: stage, result code, the
 * dispatcher's rejection detail and the start of the answer (#14). */
static void report_failure(const char *output)
{
    printf("  stage=%s code=%d\n", last_stage, last_code);
    if (last_dispatcher != NULL && last_dispatcher->detail[0] != '\0')
        printf("  detail=%.200s\n", last_dispatcher->detail);
    printf("  output=%.600s\n", output != NULL ? output : "");
}

#define REQUIRE_STEP(condition, label) do { \
    if (!(condition)) { \
        printf("native lifecycle failed at %s\n", (label)); \
        report_failure(output); \
        return 1; \
    } \
} while (0)

int main(int argc, char **argv)
{
    const char *snapshot_path;
    oc_node_platform_amiga native;
    /* Large (scratch, idempotency records with their run line and cwd):
     * not on the process stack. */
    static oc_ni_dispatcher dispatcher;
    char output[8192];
    const char *dir;
    const char *first;
    const char *second;
    const char *binary;
    BPTR unexpected;
    snapshot_path = argc > 1 ? argv[1] : NULL;
    dir = "T:OpenClaw-RW-Test";
    first = "T:OpenClaw-RW-Test/first.txt";
    second = "T:OpenClaw-RW-Test/second.txt";
    binary = "T:OpenClaw-RW-Test/binary.bin";
    DeleteFile((STRPTR)first);
    DeleteFile((STRPTR)second);
    DeleteFile((STRPTR)binary);
    DeleteFile((STRPTR)dir);
    oc_node_platform_amiga_init(&native);
    oc_ni_dispatcher_init(&dispatcher, &native.callbacks);
    REQUIRE_STEP(run(&dispatcher, "rw-1", "fs.mkdir",
        "{\"path\":\"T:OpenClaw-RW-Test\"}", output, sizeof(output)), "mkdir");
    REQUIRE_STEP(run(&dispatcher, "rw-2", "fs.writeFile",
        "{\"path\":\"T:OpenClaw-RW-Test/first.txt\",\"data\":\"alpha\"}", output, sizeof(output)), "create");
    REQUIRE_STEP(run(&dispatcher, "rw-3", "fs.readFile",
        "{\"path\":\"T:OpenClaw-RW-Test/first.txt\"}", output, sizeof(output)) &&
        strstr(output, "alpha") != NULL, "read-created");
    REQUIRE_STEP(run(&dispatcher, "rw-4", "fs.rename",
        "{\"path\":\"T:OpenClaw-RW-Test/first.txt\",\"toPath\":\"T:OpenClaw-RW-Test/second.txt\",\"approval\":\"approved\"}", output, sizeof(output)), "rename");
    REQUIRE_STEP(run(&dispatcher, "rw-5", "fs.writeFile",
        "{\"path\":\"T:OpenClaw-RW-Test/second.txt\",\"data\":\"beta\",\"overwrite\":true,\"approval\":\"approved\"}", output, sizeof(output)), "overwrite");
    REQUIRE_STEP(run(&dispatcher, "rw-6", "fs.readFile",
        "{\"path\":\"T:OpenClaw-RW-Test/second.txt\"}", output, sizeof(output)) &&
        strstr(output, "beta") != NULL, "read-overwritten");
    REQUIRE_STEP(run(&dispatcher, "rw-7", "fs.listDir",
        "{\"path\":\"T:OpenClaw-RW-Test\"}", output, sizeof(output)) &&
        strstr(output, "second.txt") != NULL, "list");
    REQUIRE_STEP(run(&dispatcher, "bin-1", "fs.writeFile",
        "{\"path\":\"T:OpenClaw-RW-Test/binary.bin\",\"dataBase64\":\"AP8Q\"}", output, sizeof(output)), "binary-create");
    REQUIRE_STEP(run(&dispatcher, "bin-2", "fs.readFile",
        "{\"path\":\"T:OpenClaw-RW-Test/binary.bin\",\"encoding\":\"base64\"}", output, sizeof(output)) &&
        strstr(output, "AP8Q") != NULL, "binary-read");
    REQUIRE_STEP(run(&dispatcher, "bin-3", "fs.delete",
        "{\"path\":\"T:OpenClaw-RW-Test/binary.bin\",\"approval\":\"approved\"}", output, sizeof(output)), "binary-delete");
    REQUIRE_STEP(run(&dispatcher, "which-1", "system.which",
        "{\"bins\":[\"List\",\"DefinitelyMissingCommand\"]}", output, sizeof(output)) &&
        strstr(output, "C:List") != NULL && strstr(output, "DefinitelyMissingCommand\\\"") == NULL, "which");
    REQUIRE_STEP(run(&dispatcher, "run-prep", "system.run.prepare",
        "{\"command\":[\"Echo\",\"NODE-RUN-OK\"],\"rawCommand\":\"Echo NODE-RUN-OK\"}", output, sizeof(output)) &&
        strstr(output, "\\\"plan\\\"") != NULL, "run-prepare");
    REQUIRE_STEP(run(&dispatcher, "run-exec", "system.run",
        "{\"command\":[\"Echo\",\"NODE-RUN-OK\"],\"rawCommand\":\"Echo NODE-RUN-OK\",\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Echo NODE-RUN-OK\"}}", output, sizeof(output)) &&
        strstr(output, "NODE-RUN-OK") != NULL, "run-execute");
    REQUIRE_STEP(run(&dispatcher, "rw-8", "fs.delete",
        "{\"path\":\"T:OpenClaw-RW-Test/second.txt\",\"approval\":\"approved\"}", output, sizeof(output)), "delete");
    if (!DeleteFile((STRPTR)dir)) {
        printf("native cleanup failed: %ld\n", IoErr());
        return 1;
    }
    unexpected = Lock((STRPTR)first, ACCESS_READ);
    if (unexpected != 0) {
        UnLock(unexpected);
        printf("native delete verification failed\n");
        return 1;
    }
    unexpected = Lock((STRPTR)second, ACCESS_READ);
    if (unexpected != 0) {
        UnLock(unexpected);
        printf("native delete verification failed\n");
        return 1;
    }
    printf("native AmigaDOS mkdir/create/read/list/rename/overwrite/delete: OK\n");
    printf("native binary Base64 write/read including NUL and 0xff: OK\n");
    printf("native approved system.run with captured output: OK\n");

    /* C-H2: a command that does not end is broken at its limit. */
    {
        struct DateStamp before;
        struct DateStamp after;
        long elapsed_ticks;
        DateStamp(&before);
        REQUIRE_STEP(run(&dispatcher, "run-wait", "system.run",
            "{\"command\":[\"Wait\",\"600\"],\"rawCommand\":\"Wait 600\",\"timeoutMs\":2000,"
            "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Wait 600\"}}",
            output, sizeof(output)) &&
            strstr(output, "\\\"timedOut\\\":true") != NULL, "run-timeout");
        DateStamp(&after);
        elapsed_ticks = (after.ds_Days - before.ds_Days) * 86400L * 50L +
            (after.ds_Minute - before.ds_Minute) * 3000L + (after.ds_Tick - before.ds_Tick);
        REQUIRE_STEP(elapsed_ticks < (2000L + (long)OC_NI_RUN_REPLY_MARGIN_MS + 1000L) / 20L, "run-timeout-bounded");
        REQUIRE_STEP(run(&dispatcher, "run-rc", "system.run",
            "{\"command\":[\"Echo\",\"RC-OK\"],\"rawCommand\":\"Echo RC-OK\",\"timeoutMs\":5000,"
            "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Echo RC-OK\"}}",
            output, sizeof(output)) &&
            strstr(output, "\\\"exitCode\\\":0,\\\"timedOut\\\":false") != NULL &&
            strstr(output, "RC-OK") != NULL, "run-exit-code");
        REQUIRE_STEP(answer(&dispatcher, "run-nl", "system.run",
            "{\"command\":[\"Echo\"],\"rawCommand\":\"Echo a\\nDelete RAM:x\",\"approvalDecision\":\"allow-once\","
            "\"systemRunPlan\":{\"commandText\":\"Echo a\\nDelete RAM:x\"}}",
            output, sizeof(output)) && strstr(output, "\"ok\":false") != NULL, "run-line-break-refused");
        REQUIRE_STEP(answer(&dispatcher, "run-dot", "system.run",
            "{\"command\":[\"x\"],\"rawCommand\":\".KEY x\",\"approvalDecision\":\"allow-once\","
            "\"systemRunPlan\":{\"commandText\":\".KEY x\"}}",
            output, sizeof(output)) && strstr(output, "\"ok\":false") != NULL, "run-directive-refused");
        /* H1: a set that already exists (an older child's) is skipped and
         * left alone; two runs in a row do not see each other's output. */
        {
            char stale[48];
            BPTR file;
            BPTR lock;
            unsigned long next;
            next = native.run_counter + 1UL;
            sprintf(stale, "T:OpenClaw-Run-%lu.rc", next);
            file = Open((STRPTR)stale, MODE_NEWFILE);
            REQUIRE_STEP(file != 0, "stale-create");
            (void)FPuts(file, (STRPTR)"0\n");
            Close(file);
            REQUIRE_STEP(run(&dispatcher, "run-two-1", "system.run",
                "{\"command\":[\"Echo\",\"TWO-1\"],\"rawCommand\":\"Echo TWO-1\",\"timeoutMs\":5000,"
                "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Echo TWO-1\"}}",
                output, sizeof(output)) &&
                strstr(output, "\\\"exitCode\\\":0,\\\"timedOut\\\":false") != NULL &&
                strstr(output, "TWO-1") != NULL, "run-skips-stale-set");
            REQUIRE_STEP(native.run_counter > next, "run-number-skipped");
            lock = Lock((STRPTR)stale, SHARED_LOCK);
            REQUIRE_STEP(lock != 0, "stale-set-kept");
            UnLock(lock);
            (void)DeleteFile((STRPTR)stale);
            REQUIRE_STEP(run(&dispatcher, "run-two-2", "system.run",
                "{\"command\":[\"Echo\",\"TWO-2\"],\"rawCommand\":\"Echo TWO-2\",\"timeoutMs\":5000,"
                "\"approvalDecision\":\"allow-once\",\"systemRunPlan\":{\"commandText\":\"Echo TWO-2\"}}",
                output, sizeof(output)) &&
                strstr(output, "TWO-2") != NULL && strstr(output, "TWO-1") == NULL, "run-second-own-output");
            REQUIRE_STEP(native.runs_abandoned == 0UL, "no-run-left-behind");
            sprintf(stale, "T:OpenClaw-Run-%lu.out", native.run_counter);
            lock = Lock((STRPTR)stale, SHARED_LOCK);
            if (lock != 0) UnLock(lock);
            REQUIRE_STEP(lock == 0, "confirmed-run-files-removed");
        }
        printf("native bounded system.run (timeout %ld ticks, exit code, one line, fresh sets): OK\n", elapsed_ticks);
    }

    /* Failures answer with the AmigaDOS code and Fault() text. */
    REQUIRE_STEP(answer(&dispatcher, "err-1", "fs.readFile",
        "{\"path\":\"T:OpenClaw-Missing-File\"}", output, sizeof(output)) &&
        strstr(output, "\"code\":\"NOT_FOUND\"") != NULL && strstr(output, "IoErr 205: ") != NULL,
        "missing-read");
    printf("%s\n", output);
    REQUIRE_STEP(answer(&dispatcher, "err-2", "fs.rename",
        "{\"path\":\"T:OpenClaw-Missing-File\",\"toPath\":\"T:OpenClaw-Other\"}", output, sizeof(output)) &&
        strstr(output, "approval-required: fs.rename") != NULL, "rename-unapproved");
    /* SAFE ask:off is the absolute C:Version only (C-H1, #13); a bare
     * name could resolve to a file in the current directory. */
    REQUIRE_STEP(answer(&dispatcher, "err-3-bare", "system.run",
        "{\"command\":[\"version\"],\"rawCommand\":\"version\"}", output, sizeof(output)) &&
        strstr(output, "\"ok\":false") != NULL && strstr(output, "approval-required") != NULL,
        "run-bare-name-unapproved-refused");
    REQUIRE_STEP(answer(&dispatcher, "err-3", "system.run",
        "{\"command\":[\"C:Version\"],\"rawCommand\":\"C:Version\"}", output, sizeof(output)) &&
        strstr(output, "\"ok\":true") != NULL && strstr(output, "exitCode") != NULL, "run-safe-unapproved");
    printf("native error results with IoErr/Fault text and Gateway-shaped system.run: OK\n");

    /* Lock leak check: after reads and writes the drawer can be deleted. */
    REQUIRE_STEP(run(&dispatcher, "lk-1", "fs.mkdir", "{\"path\":\"T:OpenClaw-Lock\"}", output, sizeof(output)), "lock-mkdir");
    REQUIRE_STEP(run(&dispatcher, "lk-2", "fs.writeFile", "{\"path\":\"T:OpenClaw-Lock/a\",\"data\":\"x\"}", output, sizeof(output)), "lock-write");
    REQUIRE_STEP(run(&dispatcher, "lk-3", "fs.readFile", "{\"path\":\"T:OpenClaw-Lock/a\"}", output, sizeof(output)), "lock-read");
    REQUIRE_STEP(run(&dispatcher, "lk-4", "fs.listDir", "{\"path\":\"T:OpenClaw-Lock\"}", output, sizeof(output)), "lock-list");
    REQUIRE_STEP(run(&dispatcher, "lk-5", "fs.delete", "{\"path\":\"T:OpenClaw-Lock/a\",\"approved\":true}", output, sizeof(output)), "lock-delete-file");
    REQUIRE_STEP(run(&dispatcher, "lk-6", "fs.delete", "{\"path\":\"T:OpenClaw-Lock\",\"approved\":true}", output, sizeof(output)), "lock-delete-dir");
    printf("native no lock left after mkdir/write/read/list (drawer deletable): OK\n");

    /* #48: a 600-entry drawer (about 10 KB of names) is listed up to an
     * entry boundary and flagged truncated, not cut mid-JSON or IoErr 103. */
    {
        static char big[12288];
        char name[48];
        unsigned int i;
        BPTR lock;
        int created;
        lock = CreateDir((STRPTR)"T:OpenClaw-Big");
        if (lock != 0) UnLock(lock);
        created = 1;
        for (i = 0U; i < 600U && created; i++) {
            BPTR file;
            strcpy(name, "T:OpenClaw-Big/Entry-000.info");
            name[21] = (char)('0' + (i / 100U) % 10U);
            name[22] = (char)('0' + (i / 10U) % 10U);
            name[23] = (char)('0' + i % 10U);
            file = Open((STRPTR)name, MODE_NEWFILE);
            if (file == 0) created = 0;
            else Close(file);
        }
        if (created) {
            int names;
            int truncated;
            /* Default cap: whole, distinct, valid names up to the 8 KiB cap. */
            names = -1;
            truncated = 0;
            if (run(&dispatcher, "big-1", "fs.listDir", "{\"path\":\"T:OpenClaw-Big\"}", big, sizeof(big)))
                names = check_big_listing(big, OC_NI_OUTPUT_MAX, &truncated);
            printf("native 600-entry listing: %d names, truncated=%d\n", names, truncated);
            created = names > 400 && names < 600 && truncated;
            /* A small maxOutputBytes: still whole names, still flagged. */
            names = -1;
            if (created &&
                run(&dispatcher, "big-2", "fs.listDir", "{\"path\":\"T:OpenClaw-Big\",\"maxOutputBytes\":100}",
                    big, sizeof(big)))
                names = check_big_listing(big, 100U, &truncated);
            created = created && names >= 5 && names <= 6 && truncated;
        }
        for (i = 0U; i < 600U; i++) {
            strcpy(name, "T:OpenClaw-Big/Entry-000.info");
            name[21] = (char)('0' + (i / 100U) % 10U);
            name[22] = (char)('0' + (i / 10U) % 10U);
            name[23] = (char)('0' + i % 10U);
            DeleteFile((STRPTR)name);
        }
        DeleteFile((STRPTR)"T:OpenClaw-Big");
        REQUIRE_STEP(created, "big-list-truncated");
        printf("native 600-entry listing ends at an entry boundary, truncated: OK\n");
    }

    {
        oc_node_snapshot snapshot;
        int code;
        code = oc_node_platform_amiga_snapshot(&native, 0UL, 0UL, &snapshot);
        if (code != 0 || snapshot.png_length < 64U || snapshot.png[1] != 'P') {
            printf("native screen snapshot failed: %d\n", code);
            return 1;
        }
        printf("native snapshot: screen %lux%lux%u rtg=%d planar_direct=%d repeated_rows=%lu image %lux%lu png type %u depth %u colors %lu "
            "png_bytes=%lu raw_bytes=%lu ticks=%lu\n",
            snapshot.screen_width, snapshot.screen_height, snapshot.screen_depth, snapshot.rtg,
            snapshot.planar_direct, snapshot.repeated_rows, snapshot.width, snapshot.height, snapshot.color_type, snapshot.bit_depth, snapshot.colors,
            (unsigned long)snapshot.png_length, snapshot.encoder_bytes, snapshot.ticks);
        if (snapshot_path != NULL) {
            BPTR file;
            file = Open((STRPTR)snapshot_path, MODE_NEWFILE);
            if (file != 0) {
                (void)Write(file, snapshot.png, (LONG)snapshot.png_length);
                Close(file);
            }
        }
        oc_node_snapshot_free(&snapshot);
        /* The same capture through graphics.library's ReadPixelLine8, for
         * the timing comparison and as a pixel cross-check of the direct
         * planar path (both PNGs must be identical). */
        {
            oc_node_snapshot slow;
            native.snapshot_use_readpixel = 1;
            code = oc_node_platform_amiga_snapshot(&native, 0UL, 0UL, &slow);
            native.snapshot_use_readpixel = 0;
            if (code == 0) {
                printf("native snapshot via ReadPixelLine8: png_bytes=%lu ticks=%lu\n",
                    (unsigned long)slow.png_length, slow.ticks);
                if (snapshot_path != NULL) {
                    char slow_path[256];
                    BPTR file;
                    strcpy(slow_path, snapshot_path);
                    strcat(slow_path, ".readpixel.png");
                    file = Open((STRPTR)slow_path, MODE_NEWFILE);
                    if (file != 0) {
                        (void)Write(file, slow.png, (LONG)slow.png_length);
                        Close(file);
                    }
                }
            }
            oc_node_snapshot_free(&slow);
        }
        code = oc_node_platform_amiga_snapshot(&native, 160UL, 0UL, &snapshot);
        if (code != 0 || snapshot.width != 160UL) {
            printf("native scaled snapshot failed: %d\n", code);
            return 1;
        }
        printf("native scaled snapshot: image %lux%lu png_bytes=%lu ticks=%lu\n", snapshot.width,
            snapshot.height, (unsigned long)snapshot.png_length, snapshot.ticks);
        oc_node_snapshot_free(&snapshot);
    }
    bench_encoder(640UL, 256UL, 2U);
    bench_encoder(1024UL, 768UL, 8U);
    printf("native full-resolution PNG screen snapshot: OK\n");
    return 0;
}
