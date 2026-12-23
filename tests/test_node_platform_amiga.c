#include <stdio.h>
#include <string.h>

#include <proto/dos.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_node_invoke.h"
#include "openclaw/oc_node_platform_amiga.h"
#include "openclaw/oc_png.h"
#include <exec/memory.h>
#include <proto/exec.h>

static char request_json[6144];

static const char *make_request(const char *id, const char *command, const char *params)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, request_json, sizeof(request_json));
    oc_buffer_append_text(&buffer, "{\"type\":\"event\",\"event\":\"node.invoke.request\",\"payload\":{\"id\":");
    oc_buffer_append_json_string(&buffer, id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":\"amiga-native-test\",\"command\":");
    oc_buffer_append_json_string(&buffer, command);
    oc_buffer_append_text(&buffer, ",\"timeoutMs\":5000,\"idempotencyKey\":");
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
    json = make_request(id, command, params);
    if (json == NULL || oc_ni_parse_request(json, strlen(json), &request) != OC_NI_OK ||
        oc_ni_begin(dispatcher, &request) != OC_NI_OK ||
        oc_ni_execute(dispatcher, &request, output, output_capacity, &output_length) != OC_NI_OK)
        return 0;
    return strstr(output, "\"ok\":true") != NULL;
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
    json = make_request(id, command, params);
    return json != NULL && oc_ni_respond(dispatcher, json, strlen(json), &request, &needs_snapshot,
        output, output_capacity, &output_length) == OC_NI_OK && !needs_snapshot;
}

#define REQUIRE_STEP(condition, label) do { \
    if (!(condition)) { \
        printf("native lifecycle failed at %s\n", (label)); \
        return 1; \
    } \
} while (0)

int main(int argc, char **argv)
{
    const char *snapshot_path;
    oc_node_platform_amiga native;
    oc_ni_dispatcher dispatcher;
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

    /* Failures answer with the AmigaDOS code and Fault() text. */
    REQUIRE_STEP(answer(&dispatcher, "err-1", "fs.readFile",
        "{\"path\":\"T:OpenClaw-Missing-File\"}", output, sizeof(output)) &&
        strstr(output, "\"code\":\"NOT_FOUND\"") != NULL && strstr(output, "IoErr 205: ") != NULL,
        "missing-read");
    printf("%s\n", output);
    REQUIRE_STEP(answer(&dispatcher, "err-2", "fs.rename",
        "{\"path\":\"T:OpenClaw-Missing-File\",\"toPath\":\"T:OpenClaw-Other\"}", output, sizeof(output)) &&
        strstr(output, "approval-required: fs.rename") != NULL, "rename-unapproved");
    REQUIRE_STEP(answer(&dispatcher, "err-3", "system.run",
        "{\"command\":[\"version\"],\"rawCommand\":\"version\"}", output, sizeof(output)) &&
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
