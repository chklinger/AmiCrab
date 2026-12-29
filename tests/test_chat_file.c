#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_text_ids.h"

/*
 * Reading a file to attach (oc_chat_attach.h, oc_chat_file.c) against a fake file system:
 * only regular files, the size checked before memory is taken, bounded
 * reads, a file that shrinks or grows while read is refused, nothing
 * stays open or allocated on any path; and the status text after a drop
 * names files by their own name only.
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

typedef struct fake_fs {
    /* The file: what open answers, its claimed size and its real bytes. */
    oc_chat_file_result open_result;
    unsigned long claimed;
    unsigned long real;
    /* read fails (-1) once this many bytes were handed out. */
    long fail_after;
    int no_memory;
    /* Bookkeeping. */
    int open;
    unsigned long position;
    unsigned long largest_read;
    unsigned int opens;
    unsigned int closes;
    unsigned int allocations;
    unsigned int releases;
    unsigned long allocated;
    char last_path[OC_CHAT_FILE_PATH_CAPACITY];
} fake_fs;

static int handle_token;

static oc_chat_file_result fake_open(void *user, const char *path, void **handle, unsigned long *size)
{
    fake_fs *fs;
    fs = (fake_fs *)user;
    strncpy(fs->last_path, path, sizeof(fs->last_path) - 1U);
    if (fs->open_result != OC_CHAT_FILE_OK) return fs->open_result;
    fs->opens++;
    fs->open = 1;
    fs->position = 0UL;
    *handle = &handle_token;
    *size = fs->claimed;
    return OC_CHAT_FILE_OK;
}

static unsigned char byte_at(unsigned long at)
{
    return (unsigned char)((at * 7UL + (at >> 9)) & 0xffUL);
}

static long fake_read(void *user, void *handle, unsigned char *output, unsigned long length)
{
    fake_fs *fs;
    unsigned long count;
    unsigned long i;
    fs = (fake_fs *)user;
    CHECK(handle == &handle_token && fs->open);
    if (length > fs->largest_read) fs->largest_read = length;
    if (fs->fail_after >= 0L && fs->position >= (unsigned long)fs->fail_after) return -1L;
    count = fs->real - fs->position < length ? fs->real - fs->position : length;
    for (i = 0UL; i < count; i++) output[i] = byte_at(fs->position + i);
    fs->position += count;
    return (long)count;
}

static void fake_close(void *user, void *handle)
{
    fake_fs *fs;
    fs = (fake_fs *)user;
    CHECK(handle == &handle_token && fs->open);
    fs->open = 0;
    fs->closes++;
}

static unsigned char *fake_allocate(void *user, unsigned long size)
{
    fake_fs *fs;
    fs = (fake_fs *)user;
    if (fs->no_memory) return NULL;
    fs->allocations++;
    fs->allocated = size;
    return (unsigned char *)malloc(size);
}

static void fake_release(void *user, unsigned char *data, unsigned long size)
{
    fake_fs *fs;
    fs = (fake_fs *)user;
    CHECK(size == fs->allocated);
    fs->releases++;
    free(data);
}

static void setup(fake_fs *fs, oc_chat_file_io *io, unsigned long claimed, unsigned long real)
{
    memset(fs, 0, sizeof(*fs));
    fs->claimed = claimed;
    fs->real = real;
    fs->fail_after = -1L;
    io->user = fs;
    io->open = fake_open;
    io->read = fake_read;
    io->close = fake_close;
    io->allocate = fake_allocate;
    io->release = fake_release;
}

/* Nothing open, nothing held after any result but OK. */
static void check_clean(const fake_fs *fs, oc_chat_file_result result)
{
    CHECK(!fs->open);
    CHECK(fs->opens == fs->closes);
    if (result != OC_CHAT_FILE_OK) CHECK(fs->allocations == fs->releases);
}

static void test_load(void)
{
    fake_fs fs;
    oc_chat_file_io io;
    unsigned char *data;
    unsigned long length;
    unsigned long i;
    int same;
    oc_chat_file_result result;
    /* A file of 100 000 bytes: read in bounded pieces, exactly its bytes. */
    setup(&fs, &io, 100000UL, 100000UL);
    result = oc_chat_file_load(&io, "Work:Docs/a.txt", OC_CHAT_ATTACH_FILE_BYTES_MAX, &data, &length);
    CHECK(result == OC_CHAT_FILE_OK && length == 100000UL && data != NULL);
    CHECK(fs.largest_read <= OC_CHAT_FILE_PIECE && fs.allocated == 100000UL);
    same = data != NULL;
    for (i = 0UL; same && i < length; i++) same = data[i] == byte_at(i);
    CHECK(same);
    check_clean(&fs, result);
    CHECK(fs.releases == 0U);
    free(data);
    /* Exactly at the limit is fine, one byte above is refused before memory. */
    setup(&fs, &io, 4096UL, 4096UL);
    result = oc_chat_file_load(&io, "x", 4096UL, &data, &length);
    CHECK(result == OC_CHAT_FILE_OK && length == 4096UL);
    free(data);
    setup(&fs, &io, 4097UL, 4097UL);
    result = oc_chat_file_load(&io, "x", 4096UL, &data, &length);
    CHECK(result == OC_CHAT_FILE_TOO_LARGE && data == NULL && length == 0UL && fs.allocations == 0U);
    check_clean(&fs, result);
    /* Empty. */
    setup(&fs, &io, 0UL, 0UL);
    result = oc_chat_file_load(&io, "x", 4096UL, &data, &length);
    CHECK(result == OC_CHAT_FILE_EMPTY && fs.allocations == 0U);
    check_clean(&fs, result);
    /* Shrank while read: refused, memory back. */
    setup(&fs, &io, 70000UL, 69999UL);
    result = oc_chat_file_load(&io, "x", OC_CHAT_ATTACH_FILE_BYTES_MAX, &data, &length);
    CHECK(result == OC_CHAT_FILE_CHANGED && data == NULL && fs.releases == 1U);
    check_clean(&fs, result);
    /* Grew while read: the one byte too many is noticed. */
    setup(&fs, &io, 70000UL, 70001UL);
    result = oc_chat_file_load(&io, "x", OC_CHAT_ATTACH_FILE_BYTES_MAX, &data, &length);
    CHECK(result == OC_CHAT_FILE_CHANGED && data == NULL && fs.releases == 1U);
    check_clean(&fs, result);
    /* A read error in the middle and at the final probe. */
    setup(&fs, &io, 70000UL, 70000UL);
    fs.fail_after = 40000L;
    result = oc_chat_file_load(&io, "x", OC_CHAT_ATTACH_FILE_BYTES_MAX, &data, &length);
    CHECK(result == OC_CHAT_FILE_UNREADABLE && fs.releases == 1U);
    check_clean(&fs, result);
    setup(&fs, &io, 70000UL, 70000UL);
    fs.fail_after = 70000L;
    result = oc_chat_file_load(&io, "x", OC_CHAT_ATTACH_FILE_BYTES_MAX, &data, &length);
    CHECK(result == OC_CHAT_FILE_UNREADABLE && fs.releases == 1U);
    check_clean(&fs, result);
    /* No memory. */
    setup(&fs, &io, 10UL, 10UL);
    fs.no_memory = 1;
    result = oc_chat_file_load(&io, "x", 4096UL, &data, &length);
    CHECK(result == OC_CHAT_FILE_NO_MEMORY && data == NULL);
    check_clean(&fs, result);
    /* What open refuses comes back as it is; nothing is open. */
    setup(&fs, &io, 10UL, 10UL);
    fs.open_result = OC_CHAT_FILE_NOT_REGULAR;
    CHECK(oc_chat_file_load(&io, "Work:Drawer", 4096UL, &data, &length) == OC_CHAT_FILE_NOT_REGULAR);
    check_clean(&fs, OC_CHAT_FILE_NOT_REGULAR);
    fs.open_result = OC_CHAT_FILE_NOT_FOUND;
    CHECK(oc_chat_file_load(&io, "Work:gone", 4096UL, &data, &length) == OC_CHAT_FILE_NOT_FOUND);
    fs.open_result = OC_CHAT_FILE_INVALID;
    CHECK(oc_chat_file_load(&io, "Work:odd", 4096UL, &data, &length) == OC_CHAT_FILE_UNREADABLE);
    check_clean(&fs, OC_CHAT_FILE_UNREADABLE);
    /* Bad arguments. */
    CHECK(oc_chat_file_load(NULL, "x", 1UL, &data, &length) == OC_CHAT_FILE_INVALID);
    CHECK(oc_chat_file_load(&io, "", 1UL, &data, &length) == OC_CHAT_FILE_INVALID);
    CHECK(oc_chat_file_load(&io, "x", 0UL, &data, &length) == OC_CHAT_FILE_INVALID);
    CHECK(oc_chat_file_load(&io, "x", 1UL, NULL, &length) == OC_CHAT_FILE_INVALID);
}

static unsigned long batch_text(const oc_chat_file_batch *batch, char *first, char *second)
{
    return oc_chat_file_batch_text(batch, first, second, OC_CHAT_ATTACH_LABEL_CAPACITY);
}

static void test_batch(void)
{
    oc_chat_file_batch batch;
    char first[OC_CHAT_ATTACH_LABEL_CAPACITY];
    char second[OC_CHAT_ATTACH_LABEL_CAPACITY];
    char line[256];
    oc_chat_file_batch_init(&batch);
    CHECK(batch_text(&batch, first, second) == 0UL);
    /* One file: its own name, never the drawer. */
    oc_chat_file_batch_note(&batch, "Work:Secret/Drawer/notes.txt", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_ATTACHED && strcmp(first, "notes.txt") == 0);
    CHECK(oc_text_format(line, sizeof(line), MSG_FILE_ATTACHED, first, second) != NULL);
    CHECK(strstr(line, "notes.txt") != NULL && strstr(line, "Secret") == NULL && strstr(line, "Work:") == NULL);
    oc_chat_file_batch_note(&batch, "Work:b.lha", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILES_ATTACHED && strcmp(first, "2") == 0);
    /* Two more than fit: counted. */
    oc_chat_file_batch_note(&batch, "Work:c", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_LIMIT);
    oc_chat_file_batch_note(&batch, "Work:d", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_LIMIT);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_LEFT_OUT && strcmp(first, "2") == 0 &&
        strcmp(second, "2") == 0);
    /* A failure is told first, by name. */
    oc_chat_file_batch_note(&batch, "DH0:Drawer", OC_CHAT_FILE_NOT_REGULAR, OC_CHAT_ATTACH_OK);
    oc_chat_file_batch_note(&batch, "DH0:other", OC_CHAT_FILE_EMPTY, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_NOT_REGULAR && strcmp(first, "Drawer") == 0);
    /* Only refusals. */
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:e", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_LIMIT);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_LIMIT);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:e", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_FULL);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_TOO_MANY);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:big.adf", OC_CHAT_FILE_TOO_LARGE, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_TOO_LARGE && strcmp(first, "big.adf") == 0 &&
        strcmp(second, "4096") == 0);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:x", OC_CHAT_FILE_OK, OC_CHAT_ATTACH_TOO_LARGE);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_TOO_LARGE);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:x", OC_CHAT_FILE_CHANGED, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_CHANGED);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:x", OC_CHAT_FILE_NO_MEMORY, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_NO_MEMORY);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:x", OC_CHAT_FILE_NOT_FOUND, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_NOT_FOUND);
    oc_chat_file_batch_init(&batch);
    oc_chat_file_batch_note(&batch, "RAM:x", OC_CHAT_FILE_UNREADABLE, OC_CHAT_ATTACH_OK);
    CHECK(batch_text(&batch, first, second) == MSG_FILE_UNREADABLE);
    /* Every text names at most the file. */
    CHECK(strchr(first, ':') == NULL);
}

static int box_is(const oc_chat_file_req_box *box, long left, long top, long width, long height)
{
    return box->left == left && box->top == top && box->width == width && box->height == height;
}

/* 0.9.36: the requester's box for the screen, always fully on it. */
static void test_req_geometry(void)
{
    oc_chat_file_req_box box;
    /* Small AGA Workbench (640 x 256, 11-pixel bar): 320 x 200 near the window. */
    oc_chat_file_req_geometry(640L, 256L, 11L, 24L, 35L, 0L, 0L, &box);
    CHECK(box_is(&box, 24L, 35L, 320L, 200L));
    /* Anchored near the lower right corner: pushed back onto the screen. */
    oc_chat_file_req_geometry(640L, 256L, 11L, 600L, 240L, 0L, 0L, &box);
    CHECK(box_is(&box, 320L, 56L, 320L, 200L));
    /* A window above the bar: never over the title bar while it fits. */
    oc_chat_file_req_geometry(640L, 256L, 11L, -40L, 0L, 0L, 0L, &box);
    CHECK(box_is(&box, 0L, 11L, 320L, 200L));
    /* 640 x 512 (interlaced): taller. */
    oc_chat_file_req_geometry(640L, 512L, 11L, 24L, 24L, 0L, 0L, &box);
    CHECK(box_is(&box, 24L, 24L, 320L, 341L));
    /* RTG 800 x 600 and 1024 x 768: a comfortable list. */
    oc_chat_file_req_geometry(800L, 600L, 11L, 100L, 80L, 0L, 0L, &box);
    CHECK(box_is(&box, 100L, 80L, 400L, 400L));
    oc_chat_file_req_geometry(1024L, 768L, 11L, 900L, 700L, 0L, 0L, &box);
    CHECK(box_is(&box, 512L, 256L, 512L, 512L));
    /* Large RTG: capped, not the whole screen. */
    oc_chat_file_req_geometry(1920L, 1080L, 20L, 24L, 24L, 0L, 0L, &box);
    CHECK(box_is(&box, 24L, 24L, 640L, 520L));
    /* NTSC 640 x 200: too low for 200 below the bar, so over it. */
    oc_chat_file_req_geometry(640L, 200L, 11L, 24L, 24L, 0L, 0L, &box);
    CHECK(box_is(&box, 24L, 0L, 320L, 200L));
    /* A 320 x 200 screen: exactly the screen. */
    oc_chat_file_req_geometry(320L, 200L, 11L, 24L, 24L, 0L, 0L, &box);
    CHECK(box_is(&box, 0L, 0L, 320L, 200L));
    /* The size the user left it at is used again ... */
    oc_chat_file_req_geometry(800L, 600L, 11L, 100L, 80L, 560L, 430L, &box);
    CHECK(box_is(&box, 100L, 80L, 560L, 430L));
    /* ... also smaller than the first one ... */
    oc_chat_file_req_geometry(800L, 600L, 11L, 100L, 80L, 300L, 180L, &box);
    CHECK(box_is(&box, 100L, 80L, 300L, 180L));
    /* ... but clamped onto a smaller screen (below the bar). */
    oc_chat_file_req_geometry(640L, 256L, 11L, 24L, 24L, 700L, 450L, &box);
    CHECK(box_is(&box, 0L, 11L, 640L, 245L));
    /* A nonsense remembered size is ignored. */
    oc_chat_file_req_geometry(800L, 600L, 11L, 100L, 80L, 10L, 900L, &box);
    CHECK(box_is(&box, 100L, 80L, 400L, 400L));
    /* No screen size: the old fixed box. */
    oc_chat_file_req_geometry(0L, 0L, 11L, 24L, 24L, 0L, 0L, &box);
    CHECK(box_is(&box, 24L, 24L, 320L, 200L));
    oc_chat_file_req_geometry(800L, 600L, 11L, 24L, 24L, 0L, 0L, NULL);
}

int main(void)
{
    test_load();
    test_batch();
    test_req_geometry();
    if (failures != 0U) {
        printf("oc_chat_file: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_chat_file tests passed (%u checks)\n", checks);
    return 0;
}
