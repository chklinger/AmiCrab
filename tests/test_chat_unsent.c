#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__VBCC__) && !defined(AMIGA)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_chat_send.h"

/*
 * #122 (after 1.0.23): unsent messages survive a restart, separately per
 * profile and chat, with their attachments, and are never sent twice;
 * #82: Abbrechen never merges or drops attachment groups.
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

#if defined(__VBCC__) || defined(AMIGA)
#define BASE "T:oc-unsent-test."
#else
#define BASE "build/host/oc-unsent-test."
#endif

#define CHAT_A "agent:main:amiga-a"
#define CHAT_B "agent:main:amiga-b"
#define SCOPE_1 "0 0 18789 192.168.1.10 gw-one "
#define SCOPE_2 "1 1 443 example.invalid gw-two AB:CD"

static unsigned long allocated;
static unsigned long released;

static unsigned char *test_alloc(void *user, size_t length)
{
    (void)user;
    allocated++;
    return (unsigned char *)malloc(length != 0U ? length : 1U);
}

static void test_free(void *user, unsigned char *data, size_t length)
{
    (void)user;
    (void)length;
    released++;
    free(data);
}

static void release_attach(void *user, unsigned char *data, size_t length)
{
    test_free(user, data, length);
}

static oc_chat_unsent_io io_of(void)
{
    oc_chat_unsent_io io;
    memset(&io, 0, sizeof(io));
    io.alloc = test_alloc;
    io.release = test_free;
    return io;
}

/* A minimal "PNG" as oc_chat_attach_is_png accepts it; tag marks it. */
static unsigned char *make_png(unsigned char tag, size_t *length)
{
    static const unsigned char head[16] = {
        0x89U, 'P', 'N', 'G', 0x0dU, 0x0aU, 0x1aU, 0x0aU,
        0U, 0U, 0U, 13U, 'I', 'H', 'D', 'R'
    };
    unsigned char *data;
    *length = 64U;
    data = test_alloc(NULL, *length);
    memset(data, 0, *length);
    memcpy(data, head, sizeof(head));
    data[40] = tag;
    /* Bytes that look like record syntax must not matter. */
    data[41] = '\n';
    data[42] = 's';
    data[43] = 0U;
    return data;
}

static unsigned char *make_file(const char *text, size_t *length)
{
    unsigned char *data;
    *length = strlen(text);
    data = test_alloc(NULL, *length);
    memcpy(data, text, *length);
    return data;
}

static void remove_all(void)
{
    oc_chat_unsent_store store;
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned int i;
    (void)oc_chat_unsent_init(&store, BASE);
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        oc_chat_unsent_path(&store, i, path);
        (void)remove(path);
        oc_chat_unsent_temp_path(&store, i, path);
        (void)remove(path);
        oc_chat_unsent_own_path(&store, i, path);
        (void)remove(path);
    }
}

/*
 * Two AmiCrab processes on one machine: a shared table of claimed side
 * files, as exclusive locks on AmigaOS behave. user is the process.
 */
#define CLAIMS 64U
static char claim_path[CLAIMS][OC_CHAT_UNSENT_PATH_CAPACITY];
static const void *claim_owner[CLAIMS];
static unsigned long claim_calls;

static int test_claim(void *user, const char *path, unsigned long *handle)
{
    unsigned int i;
    unsigned int free_slot;
    claim_calls++;
    free_slot = CLAIMS;
    for (i = 0U; i < CLAIMS; i++) {
        if (claim_owner[i] == NULL) {
            if (free_slot == CLAIMS) free_slot = i;
            continue;
        }
        if (strcmp(claim_path[i], path) == 0) return 0;
    }
    if (free_slot == CLAIMS) return 0;
    strcpy(claim_path[free_slot], path);
    claim_owner[free_slot] = user;
    *handle = (unsigned long)free_slot + 1UL;
    return 1;
}

static void test_unclaim(void *user, const char *path, unsigned long handle)
{
    unsigned int i;
    i = (unsigned int)(handle - 1UL);
    CHECK(i < CLAIMS && claim_owner[i] == user && strcmp(claim_path[i], path) == 0);
    if (i < CLAIMS) claim_owner[i] = NULL;
}

static unsigned int claims_of(const void *user)
{
    unsigned int i;
    unsigned int count;
    count = 0U;
    for (i = 0U; i < CLAIMS; i++)
        if (claim_owner[i] == user && user != NULL) count++;
    return count;
}

/* The other process ends: its claims go. */
static void release_owner(const void *user)
{
    unsigned int i;
    for (i = 0U; i < CLAIMS; i++)
        if (claim_owner[i] == user) claim_owner[i] = NULL;
}

static oc_chat_unsent_io process_io(const void *process)
{
    oc_chat_unsent_io io;
    io.alloc = test_alloc;
    io.release = test_free;
    io.claim = test_claim;
    io.unclaim = test_unclaim;
    io.user = (void *)process;
    return io;
}

static unsigned int files_on_disk(void)
{
    oc_chat_unsent_store store;
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned int i;
    unsigned int count;
    (void)oc_chat_unsent_init(&store, BASE);
    count = 0U;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        FILE *file;
        oc_chat_unsent_path(&store, i, path);
        file = fopen(path, "rb");
        if (file == NULL) continue;
        fclose(file);
        count++;
    }
    return count;
}

/* Slot of the chat's message with this text, or OC_CHAT_OUTBOX_CAPACITY. */
static unsigned int find_text(const oc_chat_outbox *box, const char *key, const char *text)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (box->entries[i].state != OC_CHAT_OUTBOX_FREE &&
            oc_chat_session_keys_match(box->entries[i].session_key, key) &&
            strcmp(box->entries[i].text, text) == 0)
            return i;
    return OC_CHAT_OUTBOX_CAPACITY;
}

static oc_chat_unsent_record record;

static void test_record_roundtrip(void)
{
    oc_chat_unsent_record in;
    oc_chat_unsent_io io;
    FILE *file;
    size_t length;
    unsigned char *png;
    unsigned char *note;
    long size;
    long i;
    io = io_of();
    memset(&in, 0, sizeof(in));
    strcpy(in.scope, SCOPE_1);
    strcpy(in.session_key, CHAT_A);
    strcpy(in.text, "Nachtrag \xc3\xa4 mit\nzwei Zeilen");
    in.order = 7UL;
    in.maybe_written = 1;
    in.count = 2U;
    png = make_png(1U, &length);
    in.items[0].kind = OC_CHAT_ATTACH_PICTURE;
    in.items[0].data = png;
    in.items[0].length = length;
    in.items[0].width = 320UL;
    in.items[0].height = 200UL;
    note = make_file("sum 0\nitem 1 2 3 4\n", &length);
    in.items[1].kind = OC_CHAT_ATTACH_FILE;
    in.items[1].data = note;
    in.items[1].length = length;
    strcpy(in.items[1].label, "notes.txt");
    remove_all();
    file = fopen(BASE "0", "wb");
    CHECK(file != NULL);
    if (file == NULL) return;
    CHECK(oc_chat_unsent_write(file, &in));
    fclose(file);
    /* Read back exactly. */
    file = fopen(BASE "0", "rb");
    CHECK(oc_chat_unsent_read(file, SCOPE_1, 1, &io, &record) == OC_CHAT_UNSENT_READ_OK);
    fclose(file);
    CHECK(strcmp(record.session_key, CHAT_A) == 0);
    CHECK(strcmp(record.text, in.text) == 0);
    CHECK(record.order == 7UL && record.maybe_written && record.count == 2U);
    CHECK(record.items[0].kind == OC_CHAT_ATTACH_PICTURE && record.items[0].width == 320UL &&
        record.items[0].height == 200UL && record.items[0].length == in.items[0].length &&
        memcmp(record.items[0].data, png, record.items[0].length) == 0);
    CHECK(record.items[1].kind == OC_CHAT_ATTACH_FILE && strcmp(record.items[1].label, "notes.txt") == 0 &&
        record.items[1].length == in.items[1].length &&
        memcmp(record.items[1].data, note, record.items[1].length) == 0);
    test_free(NULL, record.items[0].data, 0U);
    test_free(NULL, record.items[1].data, 0U);
    /* Another profile's record: refused before anything is allocated. */
    allocated = released = 0UL;
    file = fopen(BASE "0", "rb");
    CHECK(oc_chat_unsent_read(file, SCOPE_2, 1, &io, &record) == OC_CHAT_UNSENT_READ_OTHER);
    fclose(file);
    CHECK(allocated == 0UL);
    /* Header only: no allocation, no text. */
    file = fopen(BASE "0", "rb");
    CHECK(oc_chat_unsent_read(file, NULL, 0, &io, &record) == OC_CHAT_UNSENT_READ_OK);
    fclose(file);
    CHECK(allocated == 0UL && strcmp(record.scope, SCOPE_1) == 0 && record.text[0] == '\0');
    /* Every single changed byte is refused, and nothing stays allocated. */
    file = fopen(BASE "0", "rb");
    fseek(file, 0L, SEEK_END);
    size = ftell(file);
    fclose(file);
    for (i = 0L; i < size; i += 7L) {
        FILE *rw;
        int c;
        rw = fopen(BASE "0", "rb+");
        fseek(rw, i, SEEK_SET);
        c = fgetc(rw);
        fseek(rw, i, SEEK_SET);
        fputc(c ^ 0x20, rw);
        fclose(rw);
        rw = fopen(BASE "0", "rb");
        CHECK(oc_chat_unsent_read(rw, SCOPE_1, 1, &io, &record) != OC_CHAT_UNSENT_READ_OK);
        fclose(rw);
        CHECK(record.text[0] == '\0');
        rw = fopen(BASE "0", "rb+");
        fseek(rw, i, SEEK_SET);
        fputc(c, rw);
        fclose(rw);
    }
    CHECK(allocated == released);
    /* Trailing bytes are refused too. */
    file = fopen(BASE "0", "ab");
    fputc('x', file);
    fclose(file);
    file = fopen(BASE "0", "rb");
    CHECK(oc_chat_unsent_read(file, SCOPE_1, 1, &io, &record) == OC_CHAT_UNSENT_READ_BAD);
    fclose(file);
    CHECK(allocated == released);
    /* A record never carries a line break in its fields. */
    strcpy(in.session_key, "agent:main:x\nscope 1");
    file = fopen(BASE "1", "wb");
    CHECK(!oc_chat_unsent_write(file, &in));
    fclose(file);
    test_free(NULL, png, 0U);
    test_free(NULL, note, 0U);
    remove_all();
}

static void test_persistable(void)
{
    oc_chat_outbox_entry entry;
    int written;
    memset(&entry, 0, sizeof(entry));
    entry.state = OC_CHAT_OUTBOX_QUEUED;
    CHECK(oc_chat_unsent_persistable(&entry, &written) && !written);
    entry.state = OC_CHAT_OUTBOX_HELD;
    CHECK(oc_chat_unsent_persistable(&entry, &written) && !written);
    entry.maybe_written = 1;
    CHECK(oc_chat_unsent_persistable(&entry, &written) && written);
    entry.maybe_written = 0;
    entry.state = OC_CHAT_OUTBOX_SENDING;
    CHECK(oc_chat_unsent_persistable(&entry, &written) && written);
    entry.state = OC_CHAT_OUTBOX_UNCERTAIN;
    entry.reason = OC_CHAT_OUTBOX_REASON_NO_ACK;
    CHECK(oc_chat_unsent_persistable(&entry, &written) && written);
    /* Acknowledged: it arrived; nothing to keep. */
    entry.reason = OC_CHAT_OUTBOX_REASON_LINK;
    CHECK(!oc_chat_unsent_persistable(&entry, &written));
    entry.reason = OC_CHAT_OUTBOX_REASON_NO_REPLY;
    CHECK(!oc_chat_unsent_persistable(&entry, &written));
    entry.state = OC_CHAT_OUTBOX_WAITING;
    CHECK(!oc_chat_unsent_persistable(&entry, &written));
    entry.state = OC_CHAT_OUTBOX_FREE;
    CHECK(!oc_chat_unsent_persistable(&entry, &written));
}

/* The window's state of one run of AmiCrab. */
typedef struct run_state {
    oc_chat_send send;
    oc_chat_attach attach;
    oc_chat_unsent_store store;
} run_state;

static void run_start(run_state *run)
{
    oc_chat_send_init(&run->send);
    oc_chat_attach_init(&run->attach, release_attach, NULL);
    CHECK(oc_chat_unsent_init(&run->store, BASE));
}

static void run_exit(run_state *run, const char *scope, oc_chat_unsent_report *report)
{
    oc_chat_unsent_save(&run->store, scope, &run->send.outbox, &run->attach, &record, report);
    oc_chat_unsent_release_claims(&run->store);
    oc_chat_attach_clear(&run->attach);
}

static unsigned long attach_three(run_state *run, const char *key, unsigned char first_tag)
{
    unsigned int i;
    for (i = 0U; i < 3U; i++) {
        size_t length;
        unsigned char *png;
        png = make_png((unsigned char)(first_tag + i), &length);
        CHECK(oc_chat_attach_adopt(&run->attach, key, png, length, 10UL, 10UL, NULL) == OC_CHAT_ATTACH_OK);
    }
    return oc_chat_attach_commit(&run->attach, key);
}

/* What the worker answers for the SEND of slot. */
static void send_now(run_state *run, unsigned int slot, const char *run_id, oc_chat_send_result result)
{
    CHECK(oc_chat_send_begin(&run->send, slot, run_id, 100UL));
    CHECK(oc_chat_send_take(&run->send, &slot));
    (void)oc_chat_send_finished(&run->send, slot, result, "", 100UL);
}

static void test_restart_restores_per_profile_and_chat(void)
{
    run_state run;
    oc_chat_unsent_io io;
    oc_chat_unsent_report report;
    unsigned int slot;
    unsigned int list[OC_CHAT_OUTBOX_CAPACITY];
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned long group;
    unsigned int i;
    io = io_of();
    remove_all();
    allocated = released = 0UL;
    /* First run, profile 1. A in chat A goes out and is acknowledged
     * (its reply runs); "Nachtrag" is written but its receipt never
     * comes; "dritte" waits behind it ("You (waiting)"). In chat B a
     * message with three pictures could not be written (HELD). */
    run_start(&run);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "erste", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    send_now(&run, slot, "run-1", OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "Nachtrag", 2UL, &slot) == OC_CHAT_OUTBOX_OK);
    /* #122: the running reply does not hold the Nachtrag back. */
    CHECK(oc_chat_send_next(&run.send, 2UL, &i) && i == slot);
    send_now(&run, slot, "run-2", OC_CHAT_SEND_RESULT_UNCERTAIN);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "dritte", 3UL, &slot) == OC_CHAT_OUTBOX_OK);
    group = attach_three(&run, CHAT_B, 10U);
    CHECK(group != 0UL);
    CHECK(oc_chat_outbox_enqueue_with(&run.send.outbox, CHAT_B, "mit Bildern", group, 4UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    for (i = 0U; i < OC_CHAT_OUTBOX_UNSENT_ATTEMPTS; i++) {
        CHECK(oc_chat_outbox_begin_send(&run.send.outbox, slot, "run-b", 5UL));
        (void)oc_chat_outbox_send_result(&run.send.outbox, slot, OC_CHAT_SEND_RESULT_UNSENT, "", 5UL);
    }
    CHECK(run.send.outbox.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    run_exit(&run, SCOPE_1, &report);
    /* "erste" arrived (WAITING): not saved; the other three are. */
    CHECK(report.saved == 3U && report.failed == 0U);
    CHECK(files_on_disk() == 3U);
    CHECK(allocated == released);
    /* Second run with profile 2: nothing of profile 1 shows, nothing on
     * disk changes. */
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_2, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 0U && report.kept == 0U && report.unreadable == 0U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 0U);
    run_exit(&run, SCOPE_2, &report);
    CHECK(report.saved == 0U);
    CHECK(files_on_disk() == 3U);
    /* Third run with profile 1: everything back in its chat. */
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 3U && report.restored_unconfirmed == 1U && report.kept == 0U);
    CHECK(oc_chat_unsent_claimed(&run.store) == 3U);
    CHECK(oc_chat_outbox_list(&run.send.outbox, CHAT_A, list, OC_CHAT_OUTBOX_CAPACITY) == 2U);
    /* In their FIFO order, both held, the Nachtrag as maybe written. */
    CHECK(strcmp(run.send.outbox.entries[list[0]].text, "Nachtrag") == 0);
    CHECK(run.send.outbox.entries[list[0]].state == OC_CHAT_OUTBOX_HELD);
    CHECK(run.send.outbox.entries[list[0]].maybe_written && run.send.outbox.entries[list[0]].restored);
    CHECK(strcmp(run.send.outbox.entries[list[1]].text, "dritte") == 0);
    CHECK(!run.send.outbox.entries[list[1]].maybe_written && run.send.outbox.entries[list[1]].restored);
    slot = find_text(&run.send.outbox, CHAT_B, "mit Bildern");
    CHECK(slot < OC_CHAT_OUTBOX_CAPACITY);
    if (slot >= OC_CHAT_OUTBOX_CAPACITY) return;
    /* The three pictures as one group of B, in order, not a draft. */
    CHECK(oc_chat_attach_group(&run.attach, run.send.outbox.entries[slot].attachment, items,
        OC_CHAT_ATTACH_PER_MESSAGE) == 3U);
    CHECK(items[0]->data[40] == 10U && items[1]->data[40] == 11U && items[2]->data[40] == 12U);
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_B, NULL, 0U) == 0U);
    CHECK(oc_chat_outbox_find_run(&run.send.outbox, CHAT_A, "run-2", NULL) == 0);
    /* Nothing goes by itself: not now, not after a reconnect. */
    CHECK(!oc_chat_send_next(&run.send, 1UL, &i));
    CHECK(oc_chat_send_retry_held(&run.send, NULL) == 0U);
    CHECK(!oc_chat_send_next(&run.send, 1UL, &i));
    /* A's Senden sends "dritte" (the maybe written one never: it neither
     * goes nor holds the queue). */
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&run.send, 1UL, &i) && strcmp(run.send.outbox.entries[i].text, "dritte") == 0);
    /* Sending it rewrites its file as maybe written (a crash now never
     * offers it as unsent), the acknowledgement removes the file. */
    CHECK(oc_chat_send_begin(&run.send, i, "run-3", 2UL));
    CHECK(oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record) == 1U);
    CHECK(files_on_disk() == 3U);
    CHECK(oc_chat_send_take(&run.send, &slot));
    (void)oc_chat_send_finished(&run.send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "", 3UL);
    CHECK(oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record) == 1U);
    CHECK(files_on_disk() == 2U);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 0U);
    /* B's message goes with B's Senden, with its pictures. */
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_B) == 1U);
    CHECK(oc_chat_send_next(&run.send, 4UL, &i) &&
        strcmp(run.send.outbox.entries[i].text, "mit Bildern") == 0);
    CHECK(oc_chat_attach_group(&run.attach, run.send.outbox.entries[i].attachment, NULL, 0U) == 3U);
    run_exit(&run, SCOPE_1, &report);
    /* Saved again: the maybe written Nachtrag and the unanswered B. */
    CHECK(report.saved == 2U && report.failed == 0U);
    CHECK(files_on_disk() == 2U);
    remove_all();
    CHECK(allocated == released);
}

static void test_restart_crash_and_capacity(void)
{
    run_state run;
    oc_chat_unsent_io io;
    oc_chat_unsent_report report;
    unsigned int slot;
    unsigned int i;
    char text[16];
    io = io_of();
    remove_all();
    allocated = released = 0UL;
    /* A restored message whose file was rewritten as maybe written is
     * restored as such after a crash (no exit save). */
    run_start(&run);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "einmal", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_exit(&run, SCOPE_1, &report);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 1U);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&run.send, 1UL, &slot));
    CHECK(oc_chat_send_begin(&run.send, slot, "run-x", 1UL));
    (void)oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record);
    oc_chat_attach_clear(&run.attach);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 1U && report.restored_unconfirmed == 1U);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 0U);
    /* The user takes it: it leaves, and so does its file. */
    CHECK(oc_chat_send_unsent_pick(&run.send, CHAT_A, &slot));
    CHECK(oc_chat_send_held_take(&run.send, slot, OC_CHAT_HELD_RETURNED));
    CHECK(oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record) == 1U);
    CHECK(files_on_disk() == 0U);
    run_exit(&run, SCOPE_1, &report);
    CHECK(files_on_disk() == 0U);
    /* More saved messages than a chat may hold: the rest stays on disk
     * and comes back once there is room; nothing is dropped. */
    for (i = 0U; i < 2U; i++) {
        unsigned int k;
        run_start(&run);
        for (k = 0U; k < OC_CHAT_OUTBOX_PER_SESSION; k++) {
            strcpy(text, "m0-0");
            text[1] = (char)('0' + (int)i);
            text[3] = (char)('0' + (int)k);
            CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, text, 1UL, &slot) == OC_CHAT_OUTBOX_OK);
        }
        run_exit(&run, SCOPE_1, &report);
        CHECK(report.saved == OC_CHAT_OUTBOX_PER_SESSION);
    }
    CHECK(files_on_disk() == 2U * OC_CHAT_OUTBOX_PER_SESSION);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == OC_CHAT_OUTBOX_PER_SESSION && report.kept == OC_CHAT_OUTBOX_PER_SESSION);
    /* The first run's messages, in order. */
    CHECK(find_text(&run.send.outbox, CHAT_A, "m0-0") < OC_CHAT_OUTBOX_CAPACITY);
    CHECK(find_text(&run.send.outbox, CHAT_A, "m0-3") < OC_CHAT_OUTBOX_CAPACITY);
    CHECK(find_text(&run.send.outbox, CHAT_A, "m1-0") == OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&run, SCOPE_1, &report);
    CHECK(files_on_disk() == 2U * OC_CHAT_OUTBOX_PER_SESSION);
    /* The user removes those four; the next start brings the rest. */
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    while (oc_chat_send_unsent_pick(&run.send, CHAT_A, &slot))
        CHECK(oc_chat_send_held_take(&run.send, slot, OC_CHAT_HELD_RETURNED));
    run_exit(&run, SCOPE_1, &report);
    CHECK(files_on_disk() == OC_CHAT_OUTBOX_PER_SESSION);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == OC_CHAT_OUTBOX_PER_SESSION && report.kept == 0U);
    CHECK(find_text(&run.send.outbox, CHAT_A, "m1-2") < OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&run, SCOPE_1, &report);
    /* A crash between a rewrite's rename and the removal of the earlier
     * file leaves two records of one message: it is restored once, as
     * maybe written, and the stale file goes. */
    remove_all();
    run_start(&run);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "doppelt", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_exit(&run, SCOPE_1, &report);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&run.send, 1UL, &slot));
    CHECK(oc_chat_send_begin(&run.send, slot, "run-d", 1UL));
    {
        FILE *in;
        FILE *out;
        char path[OC_CHAT_UNSENT_PATH_CAPACITY];
        int c;
        /* Keep a copy of the unwritten record, then let the rewrite run. */
        oc_chat_unsent_path(&run.store, 0U, path);
        in = fopen(path, "rb");
        out = fopen(BASE "20", "wb");
        CHECK(in != NULL && out != NULL);
        while (in != NULL && out != NULL && (c = fgetc(in)) != EOF) fputc(c, out);
        if (in != NULL) fclose(in);
        if (out != NULL) fclose(out);
    }
    CHECK(oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record) == 1U);
    CHECK(files_on_disk() == 2U);
    oc_chat_attach_clear(&run.attach);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 1U && report.restored_unconfirmed == 1U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 1U && files_on_disk() == 1U);
    run_exit(&run, SCOPE_1, &report);
    /* A damaged file is left alone and never read as a message. */
    remove_all();
    {
        FILE *file;
        file = fopen(BASE "5", "wb");
        fputs("AmiCrab unsent 1\nscope " SCOPE_1 "\nchat x\n", file);
        fclose(file);
    }
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 0U && report.unreadable == 1U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 0U);
    /* Its name is not taken for a new record either. */
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "neu", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_exit(&run, SCOPE_1, &report);
    CHECK(report.saved == 1U && files_on_disk() == 2U);
    remove_all();
    CHECK(allocated == released);
}

static void test_park_for_profile_switch(void)
{
    run_state run;
    oc_chat_unsent_io io;
    oc_chat_unsent_report report;
    unsigned int slot;
    unsigned long group;
    io = io_of();
    remove_all();
    allocated = released = 0UL;
    run_start(&run);
    group = attach_three(&run, CHAT_B, 20U);
    CHECK(oc_chat_outbox_enqueue_with(&run.send.outbox, CHAT_B, "", group, 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "offen", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    /* Something on the Gateway's side: no parking. */
    CHECK(oc_chat_send_begin(&run.send, slot, "run-p", 1UL));
    CHECK(oc_chat_send_busy_pending(&run.send));
    CHECK(!oc_chat_unsent_park(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report));
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 2U && files_on_disk() == 0U);
    CHECK(oc_chat_send_take(&run.send, &slot));
    (void)oc_chat_send_finished(&run.send, slot, OC_CHAT_SEND_RESULT_UNSENT, "", 1UL);
    CHECK(!oc_chat_send_busy_pending(&run.send));
    CHECK(oc_chat_send_pending(&run.send));
    /* Only unsent messages: parked for profile 1, the outbox is empty. */
    CHECK(oc_chat_unsent_park(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report));
    CHECK(report.saved == 2U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 0U && !oc_chat_send_pending(&run.send));
    CHECK(oc_chat_unsent_claimed(&run.store) == 0U && files_on_disk() == 2U);
    /* The pictures go with the next sync, the files stay. */
    CHECK(oc_chat_attach_sync(&run.attach, &run.send.outbox) == 3U);
    /* Profile 2 sees none of them, and its exit keeps them. */
    oc_chat_unsent_restore(&run.store, SCOPE_2, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 0U);
    (void)oc_chat_unsent_sync(&run.store, SCOPE_2, &run.send.outbox, &run.attach, &record);
    CHECK(files_on_disk() == 2U);
    /* Back to profile 1: both return, the picture-only message with its
     * three pictures. */
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 2U);
    CHECK(oc_chat_send_unsent_pick(&run.send, CHAT_B, &slot));
    CHECK(oc_chat_attach_group(&run.attach, run.send.outbox.entries[slot].attachment, NULL, 0U) == 3U);
    run_exit(&run, SCOPE_1, &report);
    CHECK(report.saved == 2U && files_on_disk() == 2U);
    remove_all();
    CHECK(allocated == released);
}

/*
 * #82 against #122: three unsent pictures and two new draft pictures.
 * Abbrechen neither merges nor drops a group; the explicit "Unsent
 * message to input" refuses while the draft could not take all of them,
 * and with one draft picture returns all four in order.
 */
static void test_82_groups_never_merge(void)
{
    run_state run;
    oc_chat_abort_input input;
    unsigned int slot;
    unsigned int held;
    unsigned int i;
    unsigned long group;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t length;
    unsigned char *png;
    allocated = released = 0UL;
    run_start(&run);
    group = attach_three(&run, CHAT_A, 30U);
    CHECK(oc_chat_outbox_enqueue_with(&run.send.outbox, CHAT_A, "drei Bilder", group, 1UL, &held) ==
        OC_CHAT_OUTBOX_OK);
    for (i = 0U; i < OC_CHAT_OUTBOX_UNSENT_ATTEMPTS; i++) {
        CHECK(oc_chat_send_next(&run.send, 100UL * (i + 1U), &slot) && slot == held);
        send_now(&run, slot, "run-u", OC_CHAT_SEND_RESULT_UNSENT);
    }
    CHECK(run.send.outbox.entries[held].state == OC_CHAT_OUTBOX_HELD);
    /* Two new pictures in the draft meanwhile. */
    for (i = 0U; i < 2U; i++) {
        png = make_png((unsigned char)(40U + i), &length);
        CHECK(oc_chat_attach_adopt(&run.attach, CHAT_A, png, length, 5UL, 5UL, NULL) == OC_CHAT_ATTACH_OK);
    }
    /* Abbrechen: nothing runs, so nothing of the message moves. */
    memset(&input, 0, sizeof(input));
    input.open_key = CHAT_A;
    CHECK(oc_chat_send_abort_plan(&run.send, &input, &slot) == OC_CHAT_ABORT_NONE);
    input.session_running = 1;
    input.command_active = 1;
    CHECK(oc_chat_send_abort_plan(&run.send, &input, &slot) == OC_CHAT_ABORT_COMMAND);
    CHECK(oc_chat_attach_group(&run.attach, group, NULL, 0U) == 3U);
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_A, NULL, 0U) == 2U);
    CHECK(run.send.outbox.entries[held].state == OC_CHAT_OUTBOX_HELD);
    /* The explicit way refuses (five would not fit), everything stays. */
    CHECK(oc_chat_send_unsent_pick(&run.send, CHAT_A, &slot) && slot == held);
    CHECK(!oc_chat_attach_uncommit_fits(&run.attach, group));
    CHECK(!oc_chat_attach_uncommit(&run.attach, group));
    CHECK(oc_chat_attach_group(&run.attach, group, NULL, 0U) == 3U);
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_A, NULL, 0U) == 2U);
    /* A sync keeps the held group's pictures. */
    CHECK(oc_chat_attach_sync(&run.attach, &run.send.outbox) == 0U);
    /* With one draft picture removed: 3 + 1, all four back in order. */
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_A, items, OC_CHAT_ATTACH_PER_MESSAGE) == 2U);
    CHECK(oc_chat_attach_remove(&run.attach, CHAT_A, items[1]->id));
    CHECK(oc_chat_attach_uncommit_fits(&run.attach, group));
    CHECK(oc_chat_send_held_take(&run.send, held, OC_CHAT_HELD_RETURNED));
    CHECK(oc_chat_attach_uncommit(&run.attach, group));
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_A, items, OC_CHAT_ATTACH_PER_MESSAGE) == 4U);
    CHECK(items[0]->data[40] == 30U && items[1]->data[40] == 31U && items[2]->data[40] == 32U &&
        items[3]->data[40] == 40U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 0U);
    oc_chat_attach_clear(&run.attach);
    /* A full outbox refuses the message; its pictures stay the draft's. */
    run_start(&run);
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        char key[32];
        strcpy(key, "agent:main:full-0");
        key[16] = (char)('0' + (int)i);
        CHECK(oc_chat_outbox_enqueue(&run.send.outbox, key, "x", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    }
    group = attach_three(&run, CHAT_A, 50U);
    CHECK(oc_chat_outbox_enqueue_with(&run.send.outbox, CHAT_A, "voll", group, 1UL, &slot) ==
        OC_CHAT_OUTBOX_FULL);
    CHECK(oc_chat_attach_uncommit(&run.attach, group));
    CHECK(oc_chat_attach_drafts(&run.attach, CHAT_A, NULL, 0U) == 3U);
    oc_chat_attach_clear(&run.attach);
    CHECK(allocated == released);
}

/* A restored group never becomes a draft or joins one. */
static void test_restore_group_is_its_own(void)
{
    oc_chat_attach table;
    oc_chat_attach_restored items[OC_CHAT_ATTACH_PER_MESSAGE + 1U];
    oc_chat_attach_result result;
    unsigned long group;
    size_t length;
    unsigned int i;
    allocated = released = 0UL;
    oc_chat_attach_init(&table, release_attach, NULL);
    /* Two draft pictures of the same chat are there already. */
    for (i = 0U; i < 2U; i++) {
        unsigned char *png;
        png = make_png((unsigned char)i, &length);
        CHECK(oc_chat_attach_adopt(&table, CHAT_A, png, length, 1UL, 1UL, NULL) == OC_CHAT_ATTACH_OK);
    }
    memset(items, 0, sizeof(items));
    for (i = 0U; i < 3U; i++) {
        items[i].kind = OC_CHAT_ATTACH_PICTURE;
        items[i].data = make_png((unsigned char)(60U + i), &items[i].length);
        items[i].width = 2UL;
        items[i].height = 2UL;
    }
    group = oc_chat_attach_restore(&table, CHAT_A, items, 3U, &result);
    CHECK(group != 0UL && result == OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_attach_group(&table, group, NULL, 0U) == 3U);
    CHECK(oc_chat_attach_drafts(&table, CHAT_A, NULL, 0U) == 2U);
    /* No room for four more (8 at most): all refused and released. */
    for (i = 0U; i < 4U; i++) {
        items[i].kind = OC_CHAT_ATTACH_FILE;
        items[i].data = make_file("abc", &items[i].length);
        strcpy(items[i].label, "Work:Drawer/a.txt");
    }
    CHECK(oc_chat_attach_restore(&table, CHAT_A, items, 4U, &result) == 0UL && result == OC_CHAT_ATTACH_FULL);
    CHECK(items[0].data == NULL && oc_chat_attach_used(&table) == 5U);
    /* A stored file name is cleaned like a dropped file's. */
    items[0].kind = OC_CHAT_ATTACH_FILE;
    items[0].data = make_file("abc", &items[0].length);
    strcpy(items[0].label, "Work:Drawer/a.txt");
    group = oc_chat_attach_restore(&table, CHAT_B, items, 1U, &result);
    CHECK(group != 0UL);
    {
        const oc_chat_attach_item *item;
        CHECK(oc_chat_attach_group(&table, group, &item, 1U) == 1U);
        CHECK(strcmp(item->label, "a.txt") == 0 && strcmp(item->mime, "text/plain") == 0);
    }
    /* Not a PNG, too many, empty: refused, released. */
    items[0].kind = OC_CHAT_ATTACH_PICTURE;
    items[0].data = make_file("no png", &items[0].length);
    CHECK(oc_chat_attach_restore(&table, CHAT_B, items, 1U, &result) == 0UL &&
        result == OC_CHAT_ATTACH_UNSUPPORTED);
    for (i = 0U; i < OC_CHAT_ATTACH_PER_MESSAGE + 1U; i++) items[i].data = make_file("x", &items[i].length);
    CHECK(oc_chat_attach_restore(&table, CHAT_B, items, OC_CHAT_ATTACH_PER_MESSAGE + 1U, &result) == 0UL &&
        result == OC_CHAT_ATTACH_LIMIT);
    CHECK(oc_chat_attach_drop_group(&table, group) == 1U);
    oc_chat_attach_clear(&table);
    CHECK(allocated == released);
}

/*
 * Review of #122: two AmiCrab processes never restore (and so never send)
 * the same record; the second one keeps working otherwise.
 */
static void test_two_processes(void)
{
    static run_state one;
    static run_state two;
    static const char first[] = "first";
    static const char second[] = "second";
    oc_chat_unsent_io io1;
    oc_chat_unsent_io io2;
    oc_chat_unsent_report report;
    unsigned int slot;
    remove_all();
    allocated = released = 0UL;
    memset(claim_owner, 0, sizeof(claim_owner));
    io1 = process_io(first);
    io2 = process_io(second);
    /* An earlier run left two unsent messages of profile 1. */
    run_start(&one);
    oc_chat_unsent_set_io(&one.store, &io1);
    CHECK(oc_chat_outbox_enqueue(&one.send.outbox, CHAT_A, "nur einmal", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&one.send.outbox, CHAT_B, "auch einmal", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_exit(&one, SCOPE_1, &report);
    CHECK(report.saved == 2U && claims_of(first) == 0U);
    /* Process one starts and takes both. */
    run_start(&one);
    oc_chat_unsent_set_io(&one.store, &io1);
    oc_chat_unsent_restore(&one.store, SCOPE_1, &one.send.outbox, &one.attach, &io1, 1UL, &record, &report);
    CHECK(report.restored == 2U && claims_of(first) == 2U);
    /* Process two, same profile: sees both in use, restores none; its own
     * new message is saved under another name. */
    run_start(&two);
    oc_chat_unsent_set_io(&two.store, &io2);
    oc_chat_unsent_restore(&two.store, SCOPE_1, &two.send.outbox, &two.attach, &io2, 1UL, &record, &report);
    CHECK(report.restored == 0U && report.in_use == 2U);
    CHECK(oc_chat_outbox_used(&two.send.outbox) == 0U);
    CHECK(oc_chat_outbox_enqueue(&two.send.outbox, CHAT_A, "von zwei", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    /* One sends "nur einmal": its record says maybe written before the
     * write, and is gone after the acknowledgement. */
    CHECK(oc_chat_send_retry_held(&one.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&one.send, 1UL, &slot));
    CHECK(oc_chat_send_begin(&one.send, slot, "run-1", 1UL));
    CHECK(oc_chat_unsent_before_write(&one.store, SCOPE_1, &one.send.outbox, &one.attach, slot, &record));
    CHECK(oc_chat_send_take(&one.send, &slot));
    (void)oc_chat_send_finished(&one.send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "", 2UL);
    (void)oc_chat_unsent_sync(&one.store, SCOPE_1, &one.send.outbox, &one.attach, &record);
    CHECK(files_on_disk() == 1U && claims_of(first) == 1U);
    /* Two quits: "von zwei" saved; one's records stay one's. */
    run_exit(&two, SCOPE_1, &report);
    CHECK(report.saved == 1U && report.failed == 0U && claims_of(second) == 0U);
    CHECK(files_on_disk() == 2U);
    /* Two starts again while one runs: only "von zwei" comes back. */
    run_start(&two);
    oc_chat_unsent_restore(&two.store, SCOPE_1, &two.send.outbox, &two.attach, &io2, 1UL, &record, &report);
    CHECK(report.restored == 1U && report.in_use == 1U);
    CHECK(find_text(&two.send.outbox, CHAT_A, "von zwei") < OC_CHAT_OUTBOX_CAPACITY);
    CHECK(find_text(&two.send.outbox, CHAT_B, "auch einmal") == OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&two, SCOPE_1, &report);
    run_exit(&one, SCOPE_1, &report);
    CHECK(claims_of(first) == 0U && claims_of(second) == 0U);
    /* Neither ever offers "nur einmal" again. */
    run_start(&two);
    oc_chat_unsent_restore(&two.store, SCOPE_1, &two.send.outbox, &two.attach, &io2, 1UL, &record, &report);
    CHECK(report.restored == 2U);
    CHECK(find_text(&two.send.outbox, CHAT_A, "nur einmal") == OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&two, SCOPE_1, &report);
    remove_all();
    CHECK(allocated == released);
}

/*
 * Review of #122: a failed save is reported (the window then stays
 * open), and a record that cannot be changed stops the write.
 */
static void test_save_failures(void)
{
    static run_state run;
    static run_state other;
    static const char first[] = "first";
    static const char second[] = "second";
    oc_chat_unsent_io io1;
    oc_chat_unsent_io io2;
    oc_chat_unsent_report report;
    unsigned int slot;
    unsigned int i;
    remove_all();
    allocated = released = 0UL;
    memset(claim_owner, 0, sizeof(claim_owner));
    io1 = process_io(first);
    io2 = process_io(second);
    /* No scratch record (no memory): every pending message counts failed. */
    run_start(&run);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "a", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_unsent_pending(&run.send.outbox) == 1U);
    oc_chat_unsent_save(&run.store, SCOPE_1, &run.send.outbox, &run.attach, NULL, &report);
    CHECK(report.failed == 1U && report.saved == 0U);
    /* Not writable (a drawer that does not exist). */
    CHECK(oc_chat_unsent_init(&run.store, "build/host/no-such-drawer/x."));
    oc_chat_unsent_save(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report);
    CHECK(report.failed == 1U && report.saved == 0U);
    /* Every record name in use by another process: failed, not dropped;
     * a retry after that process let go succeeds. */
    CHECK(oc_chat_unsent_init(&run.store, BASE));
    oc_chat_unsent_set_io(&run.store, &io1);
    run_start(&other);
    oc_chat_unsent_set_io(&other.store, &io2);
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        char own[OC_CHAT_UNSENT_PATH_CAPACITY];
        unsigned long handle;
        oc_chat_unsent_own_path(&other.store, i, own);
        CHECK(test_claim((void *)second, own, &handle));
    }
    oc_chat_unsent_save(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report);
    CHECK(report.failed == 1U && files_on_disk() == 0U);
    release_owner(second);
    oc_chat_unsent_save(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report);
    CHECK(report.failed == 0U && report.saved == 1U && files_on_disk() == 1U);
    /* Saving again changes nothing on disk (the record says it all). */
    oc_chat_unsent_save(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record, &report);
    CHECK(report.saved == 1U && files_on_disk() == 1U);
    run_exit(&run, SCOPE_1, &report);
    /* Before the write of a restored message: rewritten as maybe written
     * when possible, else removed; never left saying "unwritten". */
    run_start(&run);
    oc_chat_unsent_set_io(&run.store, &io1);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io1, 1UL, &record, &report);
    CHECK(report.restored == 1U);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&run.send, 1UL, &slot));
    CHECK(oc_chat_send_begin(&run.send, slot, "run-x", 1UL));
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        char own[OC_CHAT_UNSENT_PATH_CAPACITY];
        unsigned long handle;
        oc_chat_unsent_own_path(&other.store, i, own);
        (void)test_claim((void *)second, own, &handle);
    }
    {
        /* Rewrite impossible (no free name); removal still possible: the
         * record goes, so it can never offer the message as unsent. */
        CHECK(oc_chat_unsent_before_write(&run.store, SCOPE_1, &run.send.outbox, &run.attach, slot,
            &record));
        CHECK(files_on_disk() == 0U);
    }
    release_owner(second);
    oc_chat_unsent_release_claims(&run.store);
    oc_chat_attach_clear(&run.attach);
#if !defined(__VBCC__) && !defined(AMIGA)
    /* Neither possible (no free name, and the record cannot be removed:
     * here a non-empty drawer stands in for it): 0, the message must not
     * be written; the caller keeps it unsent. */
    remove_all();
    run_start(&run);
    oc_chat_unsent_set_io(&run.store, &io1);
    CHECK(oc_chat_outbox_enqueue(&run.send.outbox, CHAT_A, "fest", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_exit(&run, SCOPE_1, &report);
    run_start(&run);
    oc_chat_unsent_set_io(&run.store, &io1);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io1, 1UL, &record, &report);
    CHECK(report.restored == 1U);
    CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 1U);
    CHECK(oc_chat_send_next(&run.send, 1UL, &slot));
    CHECK(oc_chat_send_begin(&run.send, slot, "run-y", 1UL));
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        char own[OC_CHAT_UNSENT_PATH_CAPACITY];
        unsigned long handle;
        oc_chat_unsent_own_path(&other.store, i, own);
        (void)test_claim((void *)second, own, &handle);
    }
    {
        char path[OC_CHAT_UNSENT_PATH_CAPACITY];
        char inner[OC_CHAT_UNSENT_PATH_CAPACITY + 8U];
        FILE *file;
        oc_chat_unsent_path(&run.store, 0U, path);
        CHECK(remove(path) == 0);
        CHECK(mkdir(path, 0700) == 0);
        strcpy(inner, path);
        strcat(inner, "/x");
        file = fopen(inner, "wb");
        CHECK(file != NULL);
        if (file != NULL) fclose(file);
        CHECK(!oc_chat_unsent_before_write(&run.store, SCOPE_1, &run.send.outbox, &run.attach, slot,
            &record));
        (void)remove(inner);
        (void)rmdir(path);
    }
    release_owner(second);
    oc_chat_unsent_release_claims(&run.store);
    oc_chat_attach_clear(&run.attach);
#endif
    remove_all();
    CHECK(allocated == released);
}

/* --- Review of #122 (2): one order per message, damaged twins ---------- */

/* Writes record n directly: attachment a file with file_text, or a
 * picture tagged png_tag (0: none). */
static void put_record(unsigned int n, const char *chat, const char *text, unsigned long order,
    int written, const char *file_text, unsigned char png_tag)
{
    static oc_chat_unsent_record out;
    oc_chat_unsent_store store;
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    FILE *file;
    memset(&out, 0, sizeof(out));
    strcpy(out.scope, SCOPE_1);
    strcpy(out.session_key, chat);
    strcpy(out.text, text);
    out.order = order;
    out.maybe_written = written;
    if (file_text != NULL) {
        out.items[0].kind = OC_CHAT_ATTACH_FILE;
        out.items[0].data = make_file(file_text, &out.items[0].length);
        strcpy(out.items[0].label, "a.txt");
        out.count = 1U;
    } else if (png_tag != 0U) {
        out.items[0].kind = OC_CHAT_ATTACH_PICTURE;
        out.items[0].data = make_png(png_tag, &out.items[0].length);
        out.items[0].width = 10UL;
        out.items[0].height = 10UL;
        out.count = 1U;
    }
    (void)oc_chat_unsent_init(&store, BASE);
    oc_chat_unsent_path(&store, n, path);
    file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        CHECK(oc_chat_unsent_write(file, &out));
        fclose(file);
    }
    if (out.count != 0U) test_free(NULL, out.items[0].data, out.items[0].length);
    memset(&out, 0, sizeof(out));
}

/* A byte of record n's picture flips (the header stays readable). */
static void damage_picture(unsigned int n)
{
    static unsigned char bytes[2048];
    oc_chat_unsent_store store;
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    FILE *file;
    size_t length;
    size_t i;
    (void)oc_chat_unsent_init(&store, BASE);
    oc_chat_unsent_path(&store, n, path);
    file = fopen(path, "rb");
    CHECK(file != NULL);
    if (file == NULL) return;
    length = fread(bytes, 1U, sizeof(bytes), file);
    fclose(file);
    for (i = 0U; i + 4U < length && memcmp(bytes + i, "IHDR", 4U) != 0; i++)
        ;
    CHECK(i + 20U < length);
    if (i + 20U >= length) return;
    bytes[i + 10U] ^= 0x5AU;
    file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file == NULL) return;
    CHECK(fwrite(bytes, 1U, length, file) == length);
    fclose(file);
}

static unsigned long order_of(unsigned int n)
{
    static oc_chat_unsent_record head;
    oc_chat_unsent_store store;
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    FILE *file;
    unsigned long order;
    (void)oc_chat_unsent_init(&store, BASE);
    oc_chat_unsent_path(&store, n, path);
    file = fopen(path, "rb");
    if (file == NULL) return 0UL;
    order = oc_chat_unsent_read(file, NULL, 0, NULL, &head) == OC_CHAT_UNSENT_READ_OK ? head.order : 0UL;
    fclose(file);
    return order;
}

/*
 * Two AmiCrab saving at once never give two messages one saved order (an
 * order lock), and two records of one order are one message only when
 * both are intact and say the same: no other message is ever removed.
 */
static void test_concurrent_save_orders(void)
{
    static run_state one;
    static run_state two;
    static const char first[] = "first";
    static const char second[] = "second";
    oc_chat_unsent_io io1;
    oc_chat_unsent_io io2;
    oc_chat_unsent_report report;
    char lock[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned long handle;
    unsigned int slot;
    remove_all();
    allocated = released = 0UL;
    memset(claim_owner, 0, sizeof(claim_owner));
    io1 = process_io(first);
    io2 = process_io(second);
    strcpy(lock, BASE);
    strcat(lock, "order.own");
    /* Both have their first message in the same chat (same outbox order). */
    run_start(&one);
    oc_chat_unsent_set_io(&one.store, &io1);
    CHECK(oc_chat_outbox_enqueue(&one.send.outbox, CHAT_A, "von eins", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    run_start(&two);
    oc_chat_unsent_set_io(&two.store, &io2);
    CHECK(oc_chat_outbox_enqueue(&two.send.outbox, CHAT_A, "von zwei", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(one.send.outbox.entries[0].order == two.send.outbox.entries[0].order);
    /* One is in the middle of its save: two's new message fails now (its
     * window stays open), nothing is written, no claim stays. */
    CHECK(test_claim((void *)first, lock, &handle));
    oc_chat_unsent_save(&two.store, SCOPE_1, &two.send.outbox, &two.attach, &record, &report);
    CHECK(report.failed == 1U && report.saved == 0U && files_on_disk() == 0U);
    CHECK(claims_of(second) == 0U && oc_chat_unsent_claimed(&two.store) == 0U);
    /* One's save ends (its record written meanwhile); two retries. */
    put_record(0U, CHAT_A, "von eins", 1UL, 0, NULL, 0U);
    test_unclaim((void *)first, lock, handle);
    oc_chat_outbox_init(&one.send.outbox);
    oc_chat_unsent_save(&two.store, SCOPE_1, &two.send.outbox, &two.attach, &record, &report);
    CHECK(report.failed == 0U && report.saved == 1U && files_on_disk() == 2U);
    CHECK(claims_of(second) == 1U);
    /* Another order than one's record. */
    CHECK(order_of(0U) == 1UL && order_of(1U) == 2UL);
    run_exit(&two, SCOPE_1, &report);
    run_exit(&one, SCOPE_1, &report);
    CHECK(claims_of(first) == 0U && claims_of(second) == 0U);
    /* The next start restores both; neither removes the other. */
    run_start(&one);
    oc_chat_unsent_set_io(&one.store, &io1);
    oc_chat_unsent_restore(&one.store, SCOPE_1, &one.send.outbox, &one.attach, &io1, 1UL, &record, &report);
    CHECK(report.restored == 2U && files_on_disk() == 2U);
    CHECK(find_text(&one.send.outbox, CHAT_A, "von eins") < OC_CHAT_OUTBOX_CAPACITY);
    CHECK(find_text(&one.send.outbox, CHAT_A, "von zwei") < OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&one, SCOPE_1, &report);
    CHECK(report.saved == 2U && report.failed == 0U && files_on_disk() == 2U);
    /* Records of one order left by a build without the lock: different
     * text, or the same text with another attachment, are different
     * messages: all are restored, none removed. */
    remove_all();
    put_record(3U, CHAT_A, "eins", 7UL, 0, NULL, 0U);
    put_record(9U, CHAT_A, "zwei", 7UL, 0, NULL, 0U);
    put_record(12U, CHAT_B, "gleich", 8UL, 0, "abc", 0U);
    put_record(14U, CHAT_B, "gleich", 8UL, 1, "abd", 0U);
    put_record(15U, CHAT_B, "gleich", 8UL, 0, NULL, 61U);
    run_start(&one);
    oc_chat_unsent_set_io(&one.store, &io1);
    oc_chat_unsent_restore(&one.store, SCOPE_1, &one.send.outbox, &one.attach, &io1, 1UL, &record, &report);
    CHECK(report.restored == 5U && report.restored_unconfirmed == 1U && report.unreadable == 0U);
    CHECK(files_on_disk() == 5U && claims_of(first) == 5U);
    CHECK(find_text(&one.send.outbox, CHAT_A, "eins") < OC_CHAT_OUTBOX_CAPACITY);
    CHECK(find_text(&one.send.outbox, CHAT_A, "zwei") < OC_CHAT_OUTBOX_CAPACITY);
    run_exit(&one, SCOPE_1, &report);
    CHECK(report.saved == 5U && files_on_disk() == 5U);
    CHECK(claims_of(first) == 0U);
    remove_all();
    CHECK(allocated == released);
}

/*
 * A crash twin whose copy is damaged: the intact record is never removed
 * for it, and when the damaged one says "may have been written" the
 * message comes back as maybe written (never sent again by AmiCrab).
 */
static void test_damaged_twin(void)
{
    static run_state run;
    static const unsigned int intact_at[2] = { 2U, 13U };
    static const unsigned int damaged_at[2] = { 11U, 1U };
    oc_chat_unsent_io io;
    oc_chat_unsent_report report;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned int slot;
    unsigned int k;
    io = io_of();
    allocated = released = 0UL;
    for (k = 0U; k < 2U; k++) {
        int pass;
        remove_all();
        /* The unwritten original and its rewrite as maybe written, whose
         * picture is damaged (checked before anything goes; the damaged
         * one lies before or after the intact one). */
        put_record(intact_at[k], CHAT_A, "mit Bild", 4UL, 0, NULL, 70U);
        put_record(damaged_at[k], CHAT_A, "mit Bild", 4UL, 1, NULL, 70U);
        damage_picture(damaged_at[k]);
        for (pass = 0; pass < 2; pass++) {
            run_start(&run);
            oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record,
                &report);
            CHECK(report.restored == 1U && report.restored_unconfirmed == 1U && report.unreadable == 1U);
            CHECK(files_on_disk() == 2U);
            slot = find_text(&run.send.outbox, CHAT_A, "mit Bild");
            CHECK(slot < OC_CHAT_OUTBOX_CAPACITY);
            if (slot >= OC_CHAT_OUTBOX_CAPACITY) return;
            CHECK(run.send.outbox.entries[slot].maybe_written);
            CHECK(oc_chat_attach_group(&run.attach, run.send.outbox.entries[slot].attachment, items,
                OC_CHAT_ATTACH_PER_MESSAGE) == 1U && items[0]->data[40] == 70U);
            /* Neither Senden nor a retry sends it. */
            CHECK(oc_chat_send_retry_held(&run.send, CHAT_A) == 0U);
            CHECK(!oc_chat_send_next(&run.send, 1UL, &slot));
            /* Saved as maybe written: the intact record says so now; the
             * damaged one stays, untouched. */
            run_exit(&run, SCOPE_1, &report);
            CHECK(report.saved == 1U && report.failed == 0U && files_on_disk() == 2U);
        }
        /* The user takes it into the input: its record goes, the damaged
         * one stays and is never offered. */
        run_start(&run);
        oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
        CHECK(report.restored == 1U);
        CHECK(oc_chat_send_unsent_pick(&run.send, CHAT_A, &slot));
        CHECK(oc_chat_send_held_take(&run.send, slot, OC_CHAT_HELD_RETURNED));
        (void)oc_chat_unsent_sync(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &record);
        run_exit(&run, SCOPE_1, &report);
        CHECK(files_on_disk() == 1U);
        run_start(&run);
        oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
        CHECK(report.restored == 0U && report.unreadable == 1U);
        run_exit(&run, SCOPE_1, &report);
    }
    /* The original damaged, its intact rewrite says maybe written. */
    remove_all();
    put_record(4U, CHAT_A, "Text", 5UL, 0, NULL, 71U);
    put_record(6U, CHAT_A, "Text", 5UL, 1, NULL, 71U);
    damage_picture(4U);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 1U && report.restored_unconfirmed == 1U && report.unreadable == 1U);
    CHECK(files_on_disk() == 2U);
    run_exit(&run, SCOPE_1, &report);
    /* Both damaged: nothing restored, nothing removed. */
    remove_all();
    put_record(4U, CHAT_A, "Text", 5UL, 0, NULL, 72U);
    put_record(6U, CHAT_A, "Text", 5UL, 1, NULL, 72U);
    damage_picture(4U);
    damage_picture(6U);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 0U && report.unreadable == 2U && files_on_disk() == 2U);
    CHECK(oc_chat_outbox_used(&run.send.outbox) == 0U);
    run_exit(&run, SCOPE_1, &report);
    /* Intact twins (the crash case) still go down to one. */
    remove_all();
    put_record(4U, CHAT_A, "Text", 5UL, 0, NULL, 73U);
    put_record(6U, CHAT_A, "Text", 5UL, 1, NULL, 73U);
    run_start(&run);
    oc_chat_unsent_restore(&run.store, SCOPE_1, &run.send.outbox, &run.attach, &io, 1UL, &record, &report);
    CHECK(report.restored == 1U && report.restored_unconfirmed == 1U && files_on_disk() == 1U);
    CHECK(order_of(6U) == 5UL);
    run_exit(&run, SCOPE_1, &report);
    remove_all();
    CHECK(allocated == released);
}

int main(void)
{
    test_record_roundtrip();
    test_persistable();
    test_restart_restores_per_profile_and_chat();
    test_restart_crash_and_capacity();
    test_park_for_profile_switch();
    test_82_groups_never_merge();
    test_restore_group_is_its_own();
    test_two_processes();
    test_save_failures();
    test_concurrent_save_orders();
    test_damaged_twin();
    remove_all();
    printf("test_chat_unsent: %u checks, %u failures\n", checks, failures);
    return failures == 0U ? 0 : 1;
}
