#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_png.h"
#include "openclaw/oc_websocket.h"

/*
 * Pictures attached to chat messages (oc_chat_attach.h): ownership from
 * the review to the written message, and the bytes of the chat.send
 * request. Pinned on purpose: a picture belongs to exactly one chat and
 * is never shown for another; it is freed exactly once on every path; a
 * message that was written (also uncertainly) gives its picture up and is
 * never written again; the streamed request is byte-identical however it
 * is cut into pieces.
 *
 * With a directory argument the test also writes real client frames
 * (<name>.frame: header, masked payload), their pictures (<name>.png) and
 * what each must say (<name>.expect: chat, run id, file name, text/empty);
 * scripts/check-attach-wire.mjs unmasks them and compares the PNG bytes.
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

/* Every release is counted; a double release would be caught by ASan. */
static unsigned int released;
static unsigned long released_bytes;

static void release(void *user, unsigned char *data, size_t length)
{
    CHECK(user == (void *)&released);
    released++;
    released_bytes += (unsigned long)length;
    free(data);
}

/* --- a real PNG ---------------------------------------------------------- */

typedef struct png_buffer {
    unsigned char *data;
    size_t length;
    size_t capacity;
} png_buffer;

static int png_sink(void *user, const unsigned char *data, size_t length)
{
    png_buffer *buffer;
    buffer = (png_buffer *)user;
    if (buffer->length + length > buffer->capacity) {
        size_t capacity;
        unsigned char *grown;
        capacity = buffer->capacity != 0U ? buffer->capacity * 2U : 4096U;
        while (capacity < buffer->length + length) capacity *= 2U;
        grown = (unsigned char *)realloc(buffer->data, capacity);
        if (grown == NULL) return 0;
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
    return 1;
}

/* An RGB picture (noise > 0: incompressible rows, for a large PNG). */
static unsigned char *make_png(unsigned long width, unsigned long height, int noise, size_t *length)
{
    static oc_png_encoder encoder;
    png_buffer buffer;
    unsigned char *row;
    unsigned long x;
    unsigned long y;
    unsigned long seed;
    memset(&buffer, 0, sizeof(buffer));
    row = (unsigned char *)malloc((size_t)(width * 3UL));
    CHECK(row != NULL);
    CHECK(oc_png_begin(&encoder, width, height, 8U, 2U, NULL, 0U, png_sink, &buffer) == OC_PNG_OK);
    seed = 12345UL;
    for (y = 0UL; y < height; y++) {
        for (x = 0UL; x < width * 3UL; x++) {
            seed = (seed * 1103515245UL + 12345UL) & 0x7fffffffUL;
            row[x] = (unsigned char)(noise ? (seed >> 16) & 255UL : (x + y) & 255UL);
        }
        CHECK(oc_png_row(&encoder, row) == OC_PNG_OK);
    }
    CHECK(oc_png_end(&encoder) == OC_PNG_OK);
    free(row);
    *length = buffer.length;
    return buffer.data;
}

static unsigned char *small_png(size_t *length)
{
    return make_png(13UL, 7UL, 0, length);
}

/* --- ownership ----------------------------------------------------------- */

static void test_adopt_and_draft(void)
{
    oc_chat_attach table;
    const oc_chat_attach_item *item;
    unsigned char *png;
    unsigned char *junk;
    size_t length;
    unsigned long id;
    unsigned long second;
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    CHECK(oc_chat_attach_used(&table) == 0U && oc_chat_attach_bytes(&table) == 0UL);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main") == NULL);

    png = small_png(&length);
    CHECK(oc_chat_attach_is_png(png, length) == 1);
    CHECK(oc_chat_attach_is_png(png, 20U) == 0);
    CHECK(oc_chat_attach_is_png(NULL, length) == 0);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &id) ==
        OC_CHAT_ATTACH_OK);
    CHECK(id != 0UL && released == 0U);
    item = oc_chat_attach_draft(&table, "agent:main:main");
    CHECK(item != NULL && item->id == id && item->data == png && item->length == length);
    CHECK(item != NULL && item->width == 13UL && item->height == 7UL);
    CHECK(item != NULL && strcmp(item->name, "amicrab-screenshot-1.png") == 0);
    CHECK(oc_chat_attach_find(&table, id) == item);
    /* No other chat sees it; the Gateway's alias of the same chat does. */
    CHECK(oc_chat_attach_draft(&table, "agent:main:other") == NULL);
    CHECK(oc_chat_attach_draft(&table, "") == NULL);
    CHECK(oc_chat_attach_draft(&table, NULL) == NULL);
    CHECK(oc_chat_attach_draft(&table, "main") == item);

    /* A new picture for the chat is appended (0.9.32): nothing is freed. */
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &second) ==
        OC_CHAT_ATTACH_OK);
    CHECK(second > id && released == 0U && oc_chat_attach_used(&table) == 2U);
    CHECK(oc_chat_attach_find(&table, id) != NULL);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main")->id == id);
    {
        const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
        CHECK(oc_chat_attach_drafts(&table, "agent:main:main", items, OC_CHAT_ATTACH_PER_MESSAGE) == 2U);
        CHECK(items[0]->id == id && items[1]->id == second && items[1]->data == png);
        CHECK(strcmp(items[1]->name, "amicrab-screenshot-2.png") == 0);
        CHECK(oc_chat_attach_drafts(&table, "agent:main:other", items, 4U) == 0U);
        CHECK(oc_chat_attach_drafts(&table, "agent:main:main", NULL, 0U) == 2U);
    }
    /* Removed one by one: only the named picture, only of that chat. */
    CHECK(oc_chat_attach_remove(&table, "agent:main:other", id) == 0);
    CHECK(oc_chat_attach_remove(&table, "agent:main:main", 999UL) == 0);
    CHECK(oc_chat_attach_remove(&table, "agent:main:main", id) == 1);
    CHECK(released == 1U && oc_chat_attach_find(&table, id) == NULL);
    CHECK(oc_chat_attach_remove(&table, "agent:main:main", id) == 0 && released == 1U);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main")->id == second);

    /* Refused pictures are released at once and change nothing. */
    junk = (unsigned char *)malloc(64U);
    memset(junk, 'x', 64U);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", junk, 64U, 1UL, 1UL, &id) ==
        OC_CHAT_ATTACH_UNSUPPORTED);
    CHECK(id == 0UL && released == 2U);
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "", png, length, 13UL, 7UL, &id) == OC_CHAT_ATTACH_INVALID);
    CHECK(released == 3U);
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:x", png, length, 0UL, 7UL, &id) ==
        OC_CHAT_ATTACH_UNSUPPORTED);
    CHECK(released == 4U);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:x", NULL, 10U, 1UL, 1UL, &id) ==
        OC_CHAT_ATTACH_INVALID);
    CHECK(released == 4U);
    released = 1U;
    CHECK(oc_chat_attach_adopt(NULL, "agent:main:x", NULL, 10U, 1UL, 1UL, &id) ==
        OC_CHAT_ATTACH_INVALID);
    CHECK(oc_chat_attach_used(&table) == 1U);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main")->id == second);

    CHECK(oc_chat_attach_remove_draft(&table, "agent:main:other") == 0U);
    CHECK(oc_chat_attach_remove_draft(&table, "agent:main:main") == 1U);
    CHECK(released == 2U && oc_chat_attach_used(&table) == 0U);
    CHECK(oc_chat_attach_remove_draft(&table, "agent:main:main") == 0U);
    oc_chat_attach_clear(&table);
    CHECK(released == 2U);
}

/* "agent:main:<letter><digit>" */
static void chat_key(char *key, char letter, unsigned int number)
{
    strcpy(key, "agent:main:");
    key[11] = letter;
    key[12] = (char)('0' + (int)(number % 10U));
    key[13] = '\0';
}

static void test_bounds(void)
{
    oc_chat_attach table;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned long kept[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned char *png;
    unsigned char *big;
    size_t length;
    size_t big_length;
    unsigned long id;
    unsigned int i;
    char key[32];
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    /* Four per message: the fifth is refused, the draft stays intact. */
    for (i = 0U; i < OC_CHAT_ATTACH_PER_MESSAGE; i++) {
        png = small_png(&length);
        CHECK(oc_chat_attach_room(&table, "agent:main:main", length) == OC_CHAT_ATTACH_OK);
        CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &kept[i]) ==
            OC_CHAT_ATTACH_OK);
    }
    CHECK(oc_chat_attach_room(&table, "agent:main:main", 100U) == OC_CHAT_ATTACH_LIMIT);
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &id) ==
        OC_CHAT_ATTACH_LIMIT);
    CHECK(id == 0UL && released == 1U);
    CHECK(oc_chat_attach_drafts(&table, "agent:main:main", items, OC_CHAT_ATTACH_PER_MESSAGE) ==
        OC_CHAT_ATTACH_PER_MESSAGE);
    for (i = 0U; i < OC_CHAT_ATTACH_PER_MESSAGE; i++) CHECK(items[i]->id == kept[i]);
    /* Another chat still has room. */
    CHECK(oc_chat_attach_room(&table, "agent:main:other", 100U) == OC_CHAT_ATTACH_OK);
    /* Capacity of the table across chats. */
    for (i = OC_CHAT_ATTACH_PER_MESSAGE; i < OC_CHAT_ATTACH_CAPACITY; i++) {
        chat_key(key, 'c', i);
        png = small_png(&length);
        CHECK(oc_chat_attach_adopt(&table, key, png, length, 13UL, 7UL, &id) == OC_CHAT_ATTACH_OK);
    }
    CHECK(oc_chat_attach_used(&table) == OC_CHAT_ATTACH_CAPACITY);
    CHECK(oc_chat_attach_room(&table, "agent:main:more", 100U) == OC_CHAT_ATTACH_FULL);
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:more", png, length, 13UL, 7UL, &id) ==
        OC_CHAT_ATTACH_FULL);
    CHECK(released == 2U);
    chat_key(key, 'c', OC_CHAT_ATTACH_PER_MESSAGE + 1U);
    oc_chat_attach_drop_session(&table, key);
    CHECK(released == 3U && oc_chat_attach_used(&table) == OC_CHAT_ATTACH_CAPACITY - 1U);
    oc_chat_attach_drop_drafts(&table);
    CHECK(oc_chat_attach_used(&table) == 0U && released == 2U + OC_CHAT_ATTACH_CAPACITY);
    CHECK(oc_chat_attach_room(NULL, "agent:main:main", 1U) == OC_CHAT_ATTACH_INVALID);
    CHECK(oc_chat_attach_room(&table, "", 1U) == OC_CHAT_ATTACH_INVALID);

    /* One picture above the limit; and the total budget: four of the
     * largest. The table reads only the PNG's head and trusts the length,
     * so small buffers stand in for 2 MiB pictures (the Amiga that runs
     * this test may have less free memory than the budget). */
    released = 0U;
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:big", png, (size_t)OC_CHAT_ATTACH_BYTES_MAX + 1U,
        13UL, 7UL, &id) == OC_CHAT_ATTACH_UNSUPPORTED);
    CHECK(released == 1U);
    big_length = (size_t)OC_CHAT_ATTACH_BYTES_MAX;
    for (i = 0U; i < 5U; i++) {
        chat_key(key, 'b', i);
        big = small_png(&length);
        CHECK(big != NULL);
        if (big == NULL) break;
        CHECK(oc_chat_attach_adopt(&table, i < 4U ? "agent:main:big" : key, big, big_length, 13UL,
            7UL, &id) == (i < 4U ? OC_CHAT_ATTACH_OK : OC_CHAT_ATTACH_FULL));
    }
    CHECK(oc_chat_attach_bytes(&table) == OC_CHAT_ATTACH_TOTAL_MAX);
    CHECK(oc_chat_attach_room(&table, "agent:main:other", 1U) == OC_CHAT_ATTACH_FULL);
    CHECK(released == 2U);
    released_bytes = 0UL;
    oc_chat_attach_clear(&table);
    CHECK(released == 6U && oc_chat_attach_bytes(&table) == 0UL);
    CHECK(released_bytes == OC_CHAT_ATTACH_TOTAL_MAX);
}

/* Senden to the written message: every outbox outcome. */
static unsigned long queue_picture(oc_chat_attach *table, oc_chat_outbox *box, const char *key,
    const char *text, unsigned int *slot)
{
    unsigned char *png;
    size_t length;
    unsigned long id;
    unsigned long committed;
    png = small_png(&length);
    CHECK(oc_chat_attach_adopt(table, key, png, length, 13UL, 7UL, &id) == OC_CHAT_ATTACH_OK);
    committed = oc_chat_attach_commit(table, key);
    /* The message's group: never a picture's id. */
    CHECK(committed != 0UL && committed != id && oc_chat_attach_find(table, committed) == NULL);
    CHECK(oc_chat_attach_find(table, id)->group == committed);
    CHECK(oc_chat_attach_draft(table, key) == NULL);
    CHECK(oc_chat_outbox_enqueue_with(box, key, text, committed, 1UL, slot) == OC_CHAT_OUTBOX_OK);
    CHECK(box->entries[*slot].attachment == committed);
    return committed;
}

/* The first picture of a group (or NULL). */
static const oc_chat_attach_item *group_first(const oc_chat_attach *table, unsigned long group)
{
    const oc_chat_attach_item *first;
    first = NULL;
    if (oc_chat_attach_group(table, group, &first, 1U) == 0U) return NULL;
    return first;
}

static void test_queue_lifetime(void)
{
    oc_chat_attach table;
    oc_chat_outbox box;
    unsigned int slot;
    unsigned int next;
    unsigned long group;
    unsigned long picture;
    unsigned int result;
    static const oc_chat_send_result written[3] = {
        OC_CHAT_SEND_RESULT_ACCEPTED, OC_CHAT_SEND_RESULT_REJECTED, OC_CHAT_SEND_RESULT_UNCERTAIN
    };
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    oc_chat_outbox_init(&box);
    CHECK(oc_chat_attach_commit(&table, "agent:main:main") == 0UL);
    /* A picture alone is a message; an empty text without one is not. */
    CHECK(oc_chat_outbox_enqueue_with(&box, "agent:main:main", "", 0UL, 1UL, &slot) ==
        OC_CHAT_OUTBOX_INVALID);

    for (result = 0U; result < 3U; result++) {
        released = 0U;
        group = queue_picture(&table, &box, "agent:main:main", "", &slot);
        picture = group_first(&table, group)->id;
        CHECK(oc_chat_attach_sync(&table, &box) == 0U);
        CHECK(oc_chat_outbox_next(&box, &next) == 1 && next == slot);
        CHECK(oc_chat_outbox_begin_send(&box, slot, "run-1", 2UL) == 1);
        /* While the worker reads the bytes they stay. */
        CHECK(oc_chat_attach_sync(&table, &box) == 0U);
        CHECK(oc_chat_attach_find(&table, picture) != NULL && released == 0U);
        (void)oc_chat_outbox_send_result(&box, slot, written[result], "run-1", 3UL);
        /* Written (also uncertainly): the picture is given up, once. */
        CHECK(oc_chat_attach_sync(&table, &box) == 1U);
        CHECK(released == 1U && oc_chat_attach_find(&table, picture) == NULL);
        CHECK(oc_chat_attach_sync(&table, &box) == 0U && released == 1U);
        oc_chat_outbox_init(&box);
    }

    /* Never written: kept for the retry, through HELD, until discarded. */
    released = 0U;
    group = queue_picture(&table, &box, "agent:main:main", "look", &slot);
    picture = group_first(&table, group)->id;
    for (result = 0U; result < OC_CHAT_OUTBOX_UNSENT_ATTEMPTS; result++) {
        CHECK(oc_chat_outbox_next(&box, &next) == 1);
        CHECK(oc_chat_outbox_begin_send(&box, slot, "run-2", 2UL) == 1);
        (void)oc_chat_outbox_send_result(&box, slot, OC_CHAT_SEND_RESULT_UNSENT, "", 3UL);
        CHECK(oc_chat_attach_sync(&table, &box) == 0U);
    }
    CHECK(box.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    CHECK(box.entries[slot].attachment == group && oc_chat_attach_find(&table, picture) != NULL);
    /* Back to the composer: the picture is the chat's draft again. */
    CHECK(oc_chat_attach_uncommit(&table, group) == 1);
    CHECK(oc_chat_outbox_discard(&box, slot) == 1);
    CHECK(oc_chat_attach_sync(&table, &box) == 0U && released == 0U);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main") != NULL);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main") != NULL &&
        oc_chat_attach_draft(&table, "agent:main:main")->id == picture);
    CHECK(oc_chat_attach_draft(&table, "agent:main:main") != NULL &&
        oc_chat_attach_draft(&table, "agent:main:main")->group == 0UL);
    CHECK(oc_chat_attach_uncommit(&table, group) == 0);

    /* Queued again (a new group), then the message is discarded: freed. */
    group = oc_chat_attach_commit(&table, "agent:main:main");
    CHECK(group != 0UL && group_first(&table, group) != NULL && group_first(&table, group)->id == picture);
    CHECK(oc_chat_outbox_enqueue_with(&box, "agent:main:main", "look", group, 4UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_discard(&box, slot) == 1);
    CHECK(oc_chat_attach_sync(&table, &box) == 1U && released == 1U);

    /* A held message returns before a picture attached since, as long as
     * the draft can take it (four at most). */
    released = 0U;
    group = queue_picture(&table, &box, "agent:main:main", "one", &slot);
    picture = group_first(&table, group)->id;
    {
        unsigned char *png;
        size_t length;
        unsigned long draft;
        const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
        unsigned int i;
        png = small_png(&length);
        CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &draft) ==
            OC_CHAT_ATTACH_OK);
        CHECK(oc_chat_attach_uncommit(&table, group) == 1);
        CHECK(oc_chat_attach_drafts(&table, "agent:main:main", items, 4U) == 2U);
        CHECK(items[0]->id == picture && items[1]->id == draft);
        group = oc_chat_attach_commit(&table, "agent:main:main");
        CHECK(oc_chat_attach_group(&table, group, items, 4U) == 2U);
        CHECK(oc_chat_attach_group(&table, group, NULL, 0U) == 2U);
        box.entries[slot].attachment = group;
        /* Four new draft pictures: the held two do not fit any more. */
        for (i = 0U; i < 4U; i++) {
            png = small_png(&length);
            CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 13UL, 7UL, &draft) ==
                OC_CHAT_ATTACH_OK);
        }
        CHECK(oc_chat_attach_uncommit(&table, group) == 0);
        CHECK(oc_chat_attach_find(&table, picture)->state == OC_CHAT_ATTACH_QUEUED);
        CHECK(oc_chat_attach_drafts(&table, "agent:main:main", NULL, 0U) == 4U);
        CHECK(oc_chat_attach_remove_draft(&table, "agent:main:main") == 4U && released == 4U);
    }
    /* Cancelled before the ACK: the whole group is gone. */
    CHECK(oc_chat_outbox_next(&box, &next) == 1);
    CHECK(oc_chat_outbox_begin_send(&box, slot, "run-3", 5UL) == 1);
    (void)oc_chat_outbox_send_result(&box, slot, OC_CHAT_SEND_RESULT_CANCELLED, "", 6UL);
    CHECK(oc_chat_attach_sync(&table, &box) == 2U && released == 6U);
    /* Without an outbox every queued picture is orphaned. */
    queue_picture(&table, &box, "agent:main:main", "x", &slot);
    CHECK(oc_chat_attach_sync(&table, NULL) == 1U && released == 7U);
    CHECK(oc_chat_attach_used(&table) == 0U);
    CHECK(oc_chat_attach_uncommit(&table, 999UL) == 0);
    CHECK(oc_chat_attach_uncommit(&table, 0UL) == 0);
    CHECK(oc_chat_attach_find(&table, 0UL) == NULL);
    CHECK(oc_chat_attach_group(&table, 0UL, NULL, 0U) == 0U);
}

/* Several pictures in one message: one group, written once, in order. */
static void test_queue_many(void)
{
    oc_chat_attach table;
    oc_chat_outbox box;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned long ids[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned long group;
    unsigned long other;
    unsigned int slot;
    unsigned int other_slot;
    unsigned int next;
    unsigned int i;
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    oc_chat_outbox_init(&box);
    for (i = 0U; i < OC_CHAT_ATTACH_PER_MESSAGE; i++) {
        unsigned char *png;
        size_t length;
        png = make_png(10UL + i, 7UL, 0, &length);
        CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, length, 10UL + i, 7UL, &ids[i]) ==
            OC_CHAT_ATTACH_OK);
    }
    /* The second is removed before Senden: three go, in their order. */
    CHECK(oc_chat_attach_remove(&table, "agent:main:main", ids[1]) == 1 && released == 1U);
    group = oc_chat_attach_commit(&table, "agent:main:main");
    CHECK(oc_chat_attach_drafts(&table, "agent:main:main", NULL, 0U) == 0U);
    CHECK(oc_chat_attach_group(&table, group, items, OC_CHAT_ATTACH_PER_MESSAGE) == 3U);
    CHECK(items[0]->id == ids[0] && items[1]->id == ids[2] && items[2]->id == ids[3]);
    CHECK(items[0]->width == 10UL && items[1]->width == 12UL && items[2]->width == 13UL);
    CHECK(oc_chat_outbox_enqueue_with(&box, "agent:main:main", "", group, 1UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    /* A new draft meanwhile is the next message's, never this one's. */
    other = queue_picture(&table, &box, "agent:main:main", "next", &other_slot);
    CHECK(other != group && oc_chat_attach_group(&table, other, NULL, 0U) == 1U);
    CHECK(oc_chat_attach_group(&table, group, NULL, 0U) == 3U);
    CHECK(oc_chat_outbox_next(&box, &next) == 1 && next == slot);
    CHECK(oc_chat_outbox_begin_send(&box, slot, "run-many", 2UL) == 1);
    CHECK(oc_chat_attach_sync(&table, &box) == 0U);
    /* Never written: all three stay for the retry. */
    (void)oc_chat_outbox_send_result(&box, slot, OC_CHAT_SEND_RESULT_UNSENT, "", 3UL);
    CHECK(oc_chat_attach_sync(&table, &box) == 0U && oc_chat_attach_group(&table, group, NULL, 0U) == 3U);
    CHECK(oc_chat_outbox_next(&box, &next) == 1 && next == slot);
    CHECK(oc_chat_outbox_begin_send(&box, slot, "run-many", 4UL) == 1);
    (void)oc_chat_outbox_send_result(&box, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "run-many", 5UL);
    /* Written: the three go at once; the next message keeps its own. */
    CHECK(oc_chat_attach_sync(&table, &box) == 3U && released == 4U);
    CHECK(oc_chat_attach_group(&table, group, NULL, 0U) == 0U);
    CHECK(oc_chat_attach_group(&table, other, NULL, 0U) == 1U);
    oc_chat_attach_clear(&table);
    CHECK(released == 5U);
}

/* Two chats: each message carries only its own picture. */
static void test_no_cross_chat(void)
{
    oc_chat_attach table;
    oc_chat_outbox box;
    unsigned int slot_a;
    unsigned int slot_b;
    unsigned int plain;
    unsigned long a;
    unsigned long b;
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    oc_chat_outbox_init(&box);
    a = queue_picture(&table, &box, "agent:main:a", "for a", &slot_a);
    b = queue_picture(&table, &box, "agent:main:b", "for b", &slot_b);
    CHECK(a != b);
    CHECK(strcmp(group_first(&table, box.entries[slot_a].attachment)->session_key,
        "agent:main:a") == 0);
    CHECK(strcmp(group_first(&table, box.entries[slot_b].attachment)->session_key,
        "agent:main:b") == 0);
    /* A later plain message of chat a carries nothing. */
    CHECK(oc_chat_attach_commit(&table, "agent:main:a") == 0UL);
    CHECK(oc_chat_outbox_enqueue(&box, "agent:main:a", "plain", 2UL, &plain) == OC_CHAT_OUTBOX_OK);
    CHECK(box.entries[plain].attachment == 0UL);
    /* A slot reused after a discard starts without a picture. */
    CHECK(oc_chat_outbox_discard(&box, slot_b) == 1);
    CHECK(oc_chat_attach_sync(&table, &box) == 1U && group_first(&table, b) == NULL);
    CHECK(oc_chat_outbox_enqueue(&box, "agent:main:b", "again", 3UL, &slot_b) == OC_CHAT_OUTBOX_OK);
    CHECK(box.entries[slot_b].attachment == 0UL);
    CHECK(group_first(&table, a) != NULL);
    oc_chat_attach_clear(&table);
    CHECK(released == 2U);
}

/* --- the request --------------------------------------------------------- */

static unsigned char *read_all(oc_chat_attach_stream *stream, size_t piece, size_t *length)
{
    unsigned char *out;
    size_t total;
    size_t done;
    size_t count;
    total = oc_chat_attach_stream_total(stream);
    out = (unsigned char *)malloc(total + 1U);
    done = 0U;
    for (;;) {
        size_t room;
        room = total - done < piece ? total - done : piece;
        /* One byte beyond the end must never be produced. */
        count = oc_chat_attach_stream_read(stream, out + done, room != 0U ? room : 1U);
        if (count == 0U) break;
        done += count;
        if (done > total) break;
    }
    *length = done;
    return out;
}

static void test_stream(void)
{
    static const size_t pieces[] = { 1U, 2U, 3U, 4U, 5U, 7U, 64U, 1000U, 16384U };
    static const size_t sizes[] = { 0U, 1U, 2U, 3U, 4U, 5U, 6U, 57U, 58U, 59U, 300U };
    char head[512];
    unsigned char data[300];
    char *reference;
    unsigned int s;
    unsigned int p;
    size_t i;
    for (i = 0U; i < sizeof(data); i++) data[i] = (unsigned char)(i * 7U + 3U);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "agent:main:main",
        "say \"hi\"", "amiga-1-2-3", "amicrab-screenshot-1.png", 640UL, 512UL) == OC_OK);
    CHECK(strcmp(head, "{\"type\":\"req\",\"id\":\"7\",\"method\":\"chat.send\",\"params\":{"
        "\"sessionKey\":\"agent:main:main\",\"message\":\"say \\\"hi\\\"\","
        "\"idempotencyKey\":\"amiga-1-2-3\",\"attachments\":[{\"type\":\"image\","
        "\"mimeType\":\"image/png\",\"fileName\":\"amicrab-screenshot-1.png\","
        "\"width\":640,\"height\":512,\"content\":\"") == 0);
    for (s = 0U; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
        size_t encoded;
        size_t expected;
        encoded = OC_BASE64_ENCODED_LENGTH(sizes[s]);
        expected = strlen(head) + encoded + strlen(OC_CHAT_ATTACH_TAIL);
        reference = (char *)malloc(expected + 1U);
        memcpy(reference, head, strlen(head));
        CHECK(oc_base64_encode(data, sizes[s], reference + strlen(head), encoded + 1U) ==
            OC_BASE64_OK);
        memcpy(reference + strlen(head) + encoded, OC_CHAT_ATTACH_TAIL,
            strlen(OC_CHAT_ATTACH_TAIL) + 1U);
        for (p = 0U; p < sizeof(pieces) / sizeof(pieces[0]); p++) {
            oc_chat_attach_stream stream;
            unsigned char *out;
            unsigned char extra;
            size_t length;
            oc_chat_attach_stream_init(&stream, head, data, sizes[s]);
            CHECK(oc_chat_attach_stream_total(&stream) == expected);
            out = read_all(&stream, pieces[p], &length);
            CHECK(length == expected);
            CHECK(length == expected && memcmp(out, reference, expected) == 0);
            CHECK(oc_chat_attach_stream_read(&stream, &extra, 1U) == 0U);
            free(out);
        }
        free(reference);
    }
    /* Refused heads. */
    CHECK(oc_build_chat_send_attachment_head(head, 40U, "7", "k", "", "r", "n.png", 1UL, 1UL) !=
        OC_OK);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "", "", "r", "n.png",
        1UL, 1UL) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "k", NULL, "r", "n.png",
        1UL, 1UL) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "k", "", "", "n.png",
        1UL, 1UL) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "k", "", "r", "",
        1UL, 1UL) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "k", "", "r", "n.png",
        0UL, 1UL) == OC_INVALID_ARGUMENT);
    /* An empty message is allowed: the picture alone is sent. */
    CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "7", "k", "", "r", "n.png",
        1UL, 1UL) == OC_OK);
    CHECK(oc_chat_attach_stream_total(NULL) == 0U);
    CHECK(oc_chat_attach_stream_read(NULL, data, 4U) == 0U);
}

/* Several pictures: the stream is the text with each picture's base64 at
 * its cut, byte for byte however it is read; one picture equals the
 * one-picture head and tail. */
static void test_stream_many(void)
{
    static const size_t pieces[] = { 1U, 3U, 4U, 7U, 64U, 4096U };
    static const size_t sizes[4] = { 0U, 5U, 58U, 300U };
    static const char *const names[4] = {
        "amicrab-screenshot-1.png", "amicrab-screenshot-2.png", "amicrab-screenshot-3.png",
        "amicrab-screenshot-4.png"
    };
    unsigned char data[4][300];
    const unsigned char *pointers[4];
    oc_chat_send_picture pictures[4];
    size_t lengths[4];
    size_t cuts[4];
    char text[2048];
    char head[1024];
    size_t text_length;
    unsigned int count;
    unsigned int i;
    unsigned int p;
    memset(pictures, 0, sizeof(pictures));
    for (i = 0U; i < 4U; i++) {
        size_t k;
        for (k = 0U; k < sizeof(data[i]); k++) data[i][k] = (unsigned char)(k * (i + 3U) + i);
        pointers[i] = data[i];
        lengths[i] = sizes[i];
        pictures[i].file_name = names[i];
        pictures[i].width = 640UL + i;
        pictures[i].height = 256UL + i;
    }
    for (count = 1U; count <= 4U; count++) {
        char *reference;
        size_t expected;
        size_t from;
        size_t used;
        CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "agent:main:main", "vier",
            "amiga-9", pictures, count, cuts, &text_length) == OC_OK);
        CHECK(text_length == strlen(text));
        /* Each cut follows that picture's head; the text ends with the tail. */
        for (i = 0U; i < count; i++) {
            CHECK(cuts[i] >= 11U && memcmp(text + cuts[i] - 11U, "\"content\":\"", 11U) == 0);
            CHECK(strstr(text, names[i]) != NULL && strstr(text, names[i]) < text + cuts[i]);
            if (i != 0U) CHECK(memcmp(text + cuts[i - 1U], "\"},{\"type\":\"image\"", 18U) == 0);
        }
        CHECK(strcmp(text + cuts[count - 1U], OC_CHAT_ATTACH_TAIL) == 0);
        if (count == 1U) {
            CHECK(oc_build_chat_send_attachment_head(head, sizeof(head), "9", "agent:main:main",
                "vier", "amiga-9", names[0], 640UL, 256UL) == OC_OK);
            CHECK(strlen(head) == cuts[0] && memcmp(head, text, cuts[0]) == 0);
        }
        expected = text_length;
        for (i = 0U; i < count; i++) expected += OC_BASE64_ENCODED_LENGTH(sizes[i]);
        reference = (char *)malloc(expected + 1U);
        from = 0U;
        used = 0U;
        for (i = 0U; i < count; i++) {
            memcpy(reference + used, text + from, cuts[i] - from);
            used += cuts[i] - from;
            CHECK(oc_base64_encode(data[i], sizes[i], reference + used,
                OC_BASE64_ENCODED_LENGTH(sizes[i]) + 1U) == OC_BASE64_OK);
            used += OC_BASE64_ENCODED_LENGTH(sizes[i]);
            from = cuts[i];
        }
        memcpy(reference + used, text + from, text_length - from);
        used += text_length - from;
        CHECK(used == expected);
        for (p = 0U; p < sizeof(pieces) / sizeof(pieces[0]); p++) {
            oc_chat_attach_stream stream;
            unsigned char *out;
            unsigned char extra;
            size_t length;
            CHECK(oc_chat_attach_stream_init_many(&stream, text, text_length, cuts, pointers,
                lengths, count) == 1);
            CHECK(oc_chat_attach_stream_total(&stream) == expected);
            out = read_all(&stream, pieces[p], &length);
            CHECK(length == expected && memcmp(out, reference, expected) == 0);
            CHECK(oc_chat_attach_stream_read(&stream, &extra, 1U) == 0U);
            free(out);
        }
        free(reference);
    }
    /* Refused. */
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", "", "r", pictures, 0U, cuts,
        &text_length) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", "", "r", pictures, 5U, cuts,
        &text_length) == OC_INVALID_ARGUMENT);
    pictures[2].width = 0UL;
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", "", "r", pictures, 3U, cuts,
        &text_length) == OC_INVALID_ARGUMENT);
    pictures[2].width = 1UL;
    pictures[1].file_name = "";
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", "", "r", pictures, 3U, cuts,
        &text_length) == OC_INVALID_ARGUMENT);
    pictures[1].file_name = names[1];
    CHECK(oc_build_chat_send_pictures(text, 100U, "9", "k", "", "r", pictures, 3U, cuts,
        &text_length) != OC_OK && text_length == 0U);
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", NULL, "r", pictures, 1U, cuts,
        &text_length) == OC_INVALID_ARGUMENT);
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "9", "k", "", "r", pictures, 1U, NULL,
        &text_length) == OC_INVALID_ARGUMENT);
    {
        oc_chat_attach_stream stream;
        size_t bad[2] = { 10U, 5U };
        CHECK(oc_chat_attach_stream_init_many(&stream, text, 20U, bad, pointers, lengths, 2U) == 0);
        CHECK(oc_chat_attach_stream_total(&stream) == 0U);
        bad[0] = 30U;
        CHECK(oc_chat_attach_stream_init_many(&stream, text, 20U, bad, pointers, lengths, 1U) == 0);
        CHECK(oc_chat_attach_stream_init_many(&stream, text, 20U, cuts, pointers, lengths, 5U) == 0);
        CHECK(oc_chat_attach_stream_init_many(&stream, text, 20U, NULL, NULL, NULL, 0U) == 1);
        CHECK(oc_chat_attach_stream_total(&stream) == 20U);
        CHECK(oc_chat_attach_stream_init_many(NULL, text, 20U, NULL, NULL, NULL, 0U) == 0);
    }
}

static void test_header(void)
{
    static const unsigned char mask[4] = { 0x11U, 0x22U, 0x33U, 0x44U };
    unsigned char header[OC_WS_CLIENT_HEADER_MAX];
    unsigned char bytes[6] = { 1U, 2U, 3U, 4U, 5U, 6U };
    size_t length;
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, 5U, mask, header, sizeof(header), &length) ==
        OC_WS_OK);
    CHECK(length == 6U && header[0] == 0x81U && header[1] == 0x85U && header[2] == 0x11U);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, 300U, mask, header, sizeof(header), &length) ==
        OC_WS_OK);
    CHECK(length == 8U && header[1] == 0xfeU && header[2] == 1U && header[3] == 44U);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, 70000U, mask, header, sizeof(header),
        &length) == OC_WS_OK);
    CHECK(length == 14U && header[1] == 0xffU && header[2] == 0U && header[5] == 0U);
    CHECK(header[6] == 0U && header[7] == 1U && header[8] == 0x11U && header[9] == 0x70U);
    CHECK(header[10] == 0x11U && header[13] == 0x44U);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_PING, 5U, mask, header, sizeof(header), &length) ==
        OC_WS_INVALID);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, 5U, mask, header, 13U, &length) ==
        OC_WS_BUFFER_TOO_SMALL);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, 5U, NULL, header, sizeof(header), &length) ==
        OC_WS_INVALID);
    /* A piece is masked by its position in the payload. */
    oc_ws_mask_piece(bytes, 2U, mask, 0U);
    oc_ws_mask_piece(bytes + 2U, 4U, mask, 2U);
    CHECK(bytes[0] == (1U ^ 0x11U) && bytes[1] == (2U ^ 0x22U) && bytes[2] == (3U ^ 0x33U));
    CHECK(bytes[3] == (4U ^ 0x44U) && bytes[4] == (5U ^ 0x11U) && bytes[5] == (6U ^ 0x22U));
    oc_ws_mask_piece(NULL, 2U, mask, 0U);
}


/* --- files (0.9.35) ------------------------------------------------------ */

static unsigned char *make_bytes(size_t length, unsigned int seed)
{
    unsigned char *data;
    size_t i;
    data = (unsigned char *)malloc(length != 0U ? length : 1U);
    if (data == NULL) return NULL;
    for (i = 0U; i < length; i++) data[i] = (unsigned char)((i * 131U + seed * 17U + (i >> 7)) & 0xffU);
    return data;
}

static void test_file_names(void)
{
    char label[OC_CHAT_ATTACH_LABEL_CAPACITY];
    char tiny[8];
    /* Only the file's own name: never the drawer or the volume. */
    CHECK(oc_chat_attach_label("Work:Docs/Read Me.txt", label, sizeof(label)) == 11U);
    CHECK(strcmp(label, "Read Me.txt") == 0);
    CHECK(oc_chat_attach_label("RAM:x.lha", label, sizeof(label)) == 5U && strcmp(label, "x.lha") == 0);
    CHECK(oc_chat_attach_label("DH0:", label, sizeof(label)) == 3U && strcmp(label, "DH0") == 0);
    CHECK(oc_chat_attach_label("Work:Drawer/", label, sizeof(label)) == 6U && strcmp(label, "Drawer") == 0);
    CHECK(oc_chat_attach_label("Work:A/B", label, sizeof(label)) == 1U && strcmp(label, "B") == 0);
    CHECK(oc_chat_attach_label(":", label, sizeof(label)) == 4U && strcmp(label, "file") == 0);
    CHECK(oc_chat_attach_label(NULL, label, sizeof(label)) == 4U && strcmp(label, "file") == 0);
    /* Control characters (C0, DEL, C1) go, Latin-1 letters stay. */
    CHECK(oc_chat_attach_label("a\tb\x7f\x85\x1b[0m.txt", label, sizeof(label)) == 9U);
    CHECK(strcmp(label, "ab[0m.txt") == 0);
    CHECK(oc_chat_attach_label("  Gr\xf6\xdf" "e.txt  ", label, sizeof(label)) == 9U);
    CHECK(strcmp(label, "Gr\xf6\xdf" "e.txt") == 0);
    /* Bounded. */
    CHECK(oc_chat_attach_label("abcdefghijkl", tiny, sizeof(tiny)) == 7U && strcmp(tiny, "abcdefg") == 0);
    CHECK(oc_chat_attach_label("abc", tiny, 4U) == 0U && tiny[0] == '\0');
    CHECK(strcmp(oc_chat_attach_mime("notes.TXT"), "text/plain") == 0);
    CHECK(strcmp(oc_chat_attach_mime("a.b.json"), "application/json") == 0);
    CHECK(strcmp(oc_chat_attach_mime("game.lha"), "application/x-lha") == 0);
    CHECK(strcmp(oc_chat_attach_mime("shot.png"), "image/png") == 0);
    CHECK(strcmp(oc_chat_attach_mime("pic.iff"), "application/octet-stream") == 0);
    CHECK(strcmp(oc_chat_attach_mime("ReadMe"), "application/octet-stream") == 0);
    CHECK(strcmp(oc_chat_attach_mime("trailing."), "application/octet-stream") == 0);
    CHECK(strcmp(oc_chat_attach_mime("x.txtx"), "application/octet-stream") == 0);
    CHECK(strcmp(oc_chat_attach_mime(NULL), "application/octet-stream") == 0);
}

static void test_files(void)
{
    oc_chat_attach table;
    oc_chat_outbox box;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned char *png;
    unsigned char *data;
    size_t png_length;
    unsigned long id;
    unsigned long first;
    unsigned long group;
    unsigned int slot;
    released = 0U;
    released_bytes = 0UL;
    oc_chat_attach_init(&table, release, &released);
    /* A file joins the draft with its own name and type; the wire name is UTF-8. */
    data = make_bytes(300U, 1U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:main", data, 300U,
        "Work:Briefe/Gr\xf6\xdf" "e.txt", &first) == OC_CHAT_ATTACH_OK);
    CHECK(first != 0UL);
    items[0] = oc_chat_attach_find(&table, first);
    CHECK(items[0] != NULL && items[0]->kind == OC_CHAT_ATTACH_FILE);
    CHECK(items[0] != NULL && strcmp(items[0]->label, "Gr\xf6\xdf" "e.txt") == 0);
    CHECK(items[0] != NULL && strcmp(items[0]->name, "Gr\xc3\xb6\xc3\x9f" "e.txt") == 0);
    CHECK(items[0] != NULL && strcmp(items[0]->mime, "text/plain") == 0);
    CHECK(items[0] != NULL && items[0]->width == 0UL && oc_chat_attach_item_sendable(items[0]));
    CHECK(strchr(items[0]->name, ':') == NULL && strchr(items[0]->name, '/') == NULL);
    /* Mixed with screenshots, in the order attached, up to four in all. */
    png = small_png(&png_length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, png_length, 4UL, 3UL, &id) ==
        OC_CHAT_ATTACH_OK);
    items[1] = oc_chat_attach_find(&table, id);
    CHECK(items[1] != NULL && items[1]->kind == OC_CHAT_ATTACH_PICTURE &&
        strcmp(items[1]->mime, "image/png") == 0 && oc_chat_attach_item_sendable(items[1]));
    data = make_bytes(10U, 2U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:main", data, 10U, "b.bin", &id) ==
        OC_CHAT_ATTACH_OK);
    data = make_bytes(11U, 3U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:main", data, 11U, "c", &id) ==
        OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_attach_draft_files(&table, "agent:main:main") == 3U);
    CHECK(oc_chat_attach_drafts(&table, "agent:main:main", items, 4U) == 4U);
    CHECK(items[0]->id == first && items[1]->kind == OC_CHAT_ATTACH_PICTURE &&
        strcmp(items[3]->label, "c") == 0 && strcmp(items[3]->mime, "application/octet-stream") == 0);
    /* A fifth of either kind is refused and released; the draft stays. */
    released = 0U;
    data = make_bytes(5U, 4U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:main", data, 5U, "d.txt", &id) ==
        OC_CHAT_ATTACH_LIMIT && id == 0UL && released == 1U);
    png = small_png(&png_length);
    CHECK(oc_chat_attach_adopt(&table, "agent:main:main", png, png_length, 4UL, 3UL, &id) ==
        OC_CHAT_ATTACH_LIMIT && released == 2U);
    CHECK(oc_chat_attach_drafts(&table, "agent:main:main", NULL, 0U) == 4U);
    /* Empty and too large files are refused with their own result. */
    data = make_bytes(0U, 0U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:other", data, 0U, "e", &id) ==
        OC_CHAT_ATTACH_EMPTY && released == 3U);
    data = make_bytes(1U, 0U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:other", data,
        (size_t)OC_CHAT_ATTACH_FILE_BYTES_MAX + 1U, "big", &id) == OC_CHAT_ATTACH_TOO_LARGE &&
        released == 4U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:other", NULL, 3U, "n", &id) ==
        OC_CHAT_ATTACH_INVALID);
    data = make_bytes(3U, 0U);
    CHECK(oc_chat_attach_adopt_file(&table, "", data, 3U, "n", &id) == OC_CHAT_ATTACH_INVALID &&
        released == 5U);
    /* Another chat never sees them. */
    CHECK(oc_chat_attach_drafts(&table, "agent:main:other", NULL, 0U) == 0U);
    CHECK(oc_chat_attach_draft_files(&table, "agent:main:other") == 0U);
    /* Senden: one group in order; a write keeps them for the retry until it
     * was written, then they are freed exactly once. */
    oc_chat_outbox_init(&box);
    group = oc_chat_attach_commit(&table, "agent:main:main");
    CHECK(group != 0UL && oc_chat_attach_drafts(&table, "agent:main:main", NULL, 0U) == 0U);
    CHECK(oc_chat_outbox_enqueue_with(&box, "agent:main:main", "", group, 0UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_attach_group(&table, group, items, 4U) == 4U && items[0]->id == first);
    CHECK(oc_chat_attach_sync(&table, &box) == 0U);
    /* Back to the draft (never written), before anything attached since. */
    data = make_bytes(7U, 9U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:main", data, 7U, "later.txt", &id) ==
        OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_attach_uncommit(&table, group) == 0);
    CHECK(oc_chat_attach_remove(&table, "agent:main:main", id) == 1);
    CHECK(oc_chat_attach_uncommit(&table, group) == 1);
    CHECK(oc_chat_attach_drafts(&table, "agent:main:main", items, 4U) == 4U && items[0]->id == first);
    group = oc_chat_attach_commit(&table, "agent:main:main");
    box.entries[slot].attachment = group;
    box.entries[slot].state = OC_CHAT_OUTBOX_WAITING; /* written: acknowledged */
    released = 0U;
    released_bytes = 0UL;
    CHECK(oc_chat_attach_sync(&table, &box) == 4U && released == 4U);
    CHECK(released_bytes == 300UL + (unsigned long)png_length + 10UL + 11UL);
    CHECK(oc_chat_attach_used(&table) == 0U);
    /* The budget counts files' bytes: two of 4 MiB fill it. */
    released = 0U;
    data = make_bytes(OC_CHAT_ATTACH_FILE_BYTES_MAX, 5U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:a", data, OC_CHAT_ATTACH_FILE_BYTES_MAX,
        "one", &id) == OC_CHAT_ATTACH_OK);
    data = make_bytes(OC_CHAT_ATTACH_FILE_BYTES_MAX, 6U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:b", data, OC_CHAT_ATTACH_FILE_BYTES_MAX,
        "two", &id) == OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_attach_room(&table, "agent:main:c", 1U) == OC_CHAT_ATTACH_FULL);
    data = make_bytes(1U, 7U);
    CHECK(oc_chat_attach_adopt_file(&table, "agent:main:c", data, 1U, "three", &id) ==
        OC_CHAT_ATTACH_FULL && released == 1U);
    oc_chat_attach_drop_session(&table, "agent:main:a");
    CHECK(released == 2U && oc_chat_attach_used(&table) == 1U);
    oc_chat_attach_clear(&table);
    CHECK(released == 3U);
}

static void test_file_builder(void)
{
    char text[1024];
    size_t cuts[4];
    size_t length;
    oc_chat_send_picture parts[2];
    static const char expected[] =
        "{\"type\":\"req\",\"id\":\"7\",\"method\":\"chat.send\",\"params\":{\"sessionKey\":\"agent:main:main\","
        "\"message\":\"hi\",\"idempotencyKey\":\"amiga-1\",\"attachments\":["
        "{\"type\":\"file\",\"mimeType\":\"text/plain\",\"fileName\":\"a \\\"b\\\".txt\",\"origin\":\"file\","
        "\"sizeBytes\":12,\"content\":\"\"},"
        "{\"type\":\"image\",\"mimeType\":\"image/png\",\"fileName\":\"amicrab-screenshot-2.png\","
        "\"width\":4,\"height\":3,\"content\":\"\"}]}}";
    memset(parts, 0, sizeof(parts));
    parts[0].file = 1;
    parts[0].file_name = "a \"b\".txt";
    parts[0].mime_type = "text/plain";
    parts[0].size_bytes = 12UL;
    parts[1].file_name = "amicrab-screenshot-2.png";
    parts[1].width = 4UL;
    parts[1].height = 3UL;
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "agent:main:main", "hi", "amiga-1",
        parts, 2U, cuts, &length) == OC_OK);
    CHECK(length == strlen(expected) && strcmp(text, expected) == 0);
    CHECK(cuts[0] < cuts[1] && text[cuts[0] - 1U] == '"' && text[cuts[0]] == '"');
    /* A file needs a sound type and its size; a picture its pixels. */
    parts[0].mime_type = "text/plain\"";
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_INVALID_ARGUMENT);
    parts[0].mime_type = "textplain";
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_INVALID_ARGUMENT);
    parts[0].mime_type = "/plain";
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_INVALID_ARGUMENT);
    parts[0].mime_type = NULL;
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_INVALID_ARGUMENT);
    parts[0].mime_type = "application/x-lha";
    parts[0].size_bytes = 0UL;
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_INVALID_ARGUMENT);
    parts[0].size_bytes = 1UL;
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "7", "k", "", "r", parts, 1U, cuts,
        &length) == OC_OK);
    /* Too small a buffer is an error, never a cut request. */
    CHECK(oc_build_chat_send_pictures(text, 60U, "7", "k", "", "r", parts, 1U, cuts, &length) !=
        OC_OK && length == 0U);
}

/* --- frames for scripts/check-attach-wire.mjs ----------------------------- */

static void write_file(const char *dir, const char *name, const char *suffix,
    const unsigned char *data, size_t length)
{
    char path[512];
    FILE *file;
    if (strlen(dir) + strlen(name) + strlen(suffix) + 2U > sizeof(path)) return;
    strcpy(path, dir);
    strcat(path, "/");
    strcat(path, name);
    strcat(path, suffix);
    file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file == NULL) return;
    CHECK(fwrite(data, 1U, length, file) == length);
    fclose(file);
}

/* The frame exactly as the worker writes it: the header, then the payload
 * read in wire-buffer pieces and masked piece by piece. `count` pictures
 * of widths[i] x heights[i] go with the message, in this order. */
/* One attachment of a mixed frame: a file of `bytes` bytes named `file`
 * (NULL: a screenshot of widths[i] x heights[i]). */
static void write_frame_mixed(const char *dir, const char *name, const char *session_key,
    const char *message, const char *run, unsigned int count, const unsigned long *widths,
    const unsigned long *heights, const char *const *files, const size_t *bytes, int noise,
    size_t wire_capacity);

static void write_frame_many(const char *dir, const char *name, const char *session_key,
    const char *message, const char *run, unsigned int count, const unsigned long *widths,
    const unsigned long *heights, int noise, size_t wire_capacity)
{
    write_frame_mixed(dir, name, session_key, message, run, count, widths, heights, NULL, NULL,
        noise, wire_capacity);
}

static void write_frame_mixed(const char *dir, const char *name, const char *session_key,
    const char *message, const char *run, unsigned int count, const unsigned long *widths,
    const unsigned long *heights, const char *const *files, const size_t *bytes, int noise,
    size_t wire_capacity)
{
    static const unsigned char mask[4] = { 0xa5U, 0x3cU, 0x0fU, 0x96U };
    oc_chat_attach table;
    oc_chat_attach_stream stream;
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    oc_chat_send_picture pictures[OC_CHAT_ATTACH_PER_MESSAGE];
    const unsigned char *data[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t lengths[OC_CHAT_ATTACH_PER_MESSAGE];
    size_t cuts[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned char *frame;
    unsigned char *wire;
    char text[4096];
    char expect[2048];
    char suffix[16];
    size_t text_length;
    size_t total;
    size_t header;
    size_t sent;
    unsigned long group;
    unsigned int i;
    released = 0U;
    oc_chat_attach_init(&table, release, &released);
    for (i = 0U; i < count; i++) {
        unsigned char *png;
        size_t png_length;
        unsigned long id;
        if (files != NULL && files[i] != NULL) {
            CHECK(oc_chat_attach_adopt_file(&table, session_key, make_bytes(bytes[i], i + 1U),
                bytes[i], files[i], &id) == OC_CHAT_ATTACH_OK);
            continue;
        }
        png = make_png(widths[i], heights[i], noise, &png_length);
        CHECK(oc_chat_attach_adopt(&table, session_key, png, png_length, widths[i], heights[i],
            &id) == OC_CHAT_ATTACH_OK);
    }
    group = oc_chat_attach_commit(&table, session_key);
    CHECK(oc_chat_attach_group(&table, group, items, OC_CHAT_ATTACH_PER_MESSAGE) == count);
    for (i = 0U; i < count; i++) {
        CHECK(oc_chat_attach_item_sendable(items[i]));
        memset(&pictures[i], 0, sizeof(pictures[i]));
        pictures[i].file_name = items[i]->name;
        pictures[i].width = items[i]->width;
        pictures[i].height = items[i]->height;
        pictures[i].file = items[i]->kind == OC_CHAT_ATTACH_FILE;
        pictures[i].mime_type = items[i]->mime;
        pictures[i].size_bytes = (unsigned long)items[i]->length;
        data[i] = items[i]->data;
        lengths[i] = items[i]->length;
    }
    CHECK(oc_build_chat_send_pictures(text, sizeof(text), "42", session_key, message, run,
        pictures, count, cuts, &text_length) == OC_OK);
    CHECK(oc_chat_attach_stream_init_many(&stream, text, text_length, cuts, data, lengths, count));
    total = oc_chat_attach_stream_total(&stream);
    frame = (unsigned char *)malloc(total + OC_WS_CLIENT_HEADER_MAX);
    wire = (unsigned char *)malloc(wire_capacity);
    CHECK(oc_ws_build_client_header(OC_WS_OPCODE_TEXT, total, mask, frame,
        OC_WS_CLIENT_HEADER_MAX, &header) == OC_WS_OK);
    sent = 0U;
    while (sent < total) {
        size_t piece;
        piece = total - sent < wire_capacity ? total - sent : wire_capacity;
        CHECK(oc_chat_attach_stream_read(&stream, wire, piece) == piece);
        oc_ws_mask_piece(wire, piece, mask, sent);
        memcpy(frame + header + sent, wire, piece);
        sent += piece;
    }
    write_file(dir, name, ".frame", frame, header + total);
    /* What the frame must say, for the checker: chat, run, the file names
     * in order (one per line after the text kind), each with <name>.<i>.png. */
    strcpy(expect, session_key);
    strcat(expect, "\n");
    strcat(expect, run);
    strcat(expect, "\n");
    strcat(expect, message[0] == '\0' ? "empty" : "text");
    strcat(expect, "\n");
    for (i = 0U; i < count; i++) {
        /* A file: "file<TAB>type<TAB>name", its bytes in <name>.<i>.bin. */
        if (items[i]->kind == OC_CHAT_ATTACH_FILE) {
            strcat(expect, "file\t");
            strcat(expect, items[i]->mime);
            strcat(expect, "\t");
        }
        strcat(expect, items[i]->name);
        strcat(expect, "\n");
        suffix[0] = '.';
        suffix[1] = (char)('0' + (int)i);
        strcpy(suffix + 2, items[i]->kind == OC_CHAT_ATTACH_FILE ? ".bin" : ".png");
        write_file(dir, name, suffix, items[i]->data, items[i]->length);
    }
    write_file(dir, name, ".expect", (const unsigned char *)expect, strlen(expect));
    free(wire);
    free(frame);
    oc_chat_attach_clear(&table);
    CHECK(released == count);
}

static void write_frame(const char *dir, const char *name, const char *session_key,
    const char *message, const char *run, unsigned long width, unsigned long height, int noise,
    size_t wire_capacity)
{
    write_frame_many(dir, name, session_key, message, run, 1U, &width, &height, noise,
        wire_capacity);
}

int main(int argc, char **argv)
{
    test_adopt_and_draft();
    test_bounds();
    test_queue_lifetime();
    test_queue_many();
    test_no_cross_chat();
    test_stream();
    test_stream_many();
    test_header();
    test_file_names();
    test_files();
    test_file_builder();
    if (argc > 1) {
        /* Short header, 16-bit length, 64-bit length; text with quotes,
         * UTF-8 and none at all; pieces smaller and larger than the head. */
        write_frame(argv[1], "tiny-with-text", "agent:main:main",
            "Was zeigt \"das\" Bild? \xc3\xa4\xc3\xb6\xc3\xbc", "amiga-1-2-3", 13UL, 7UL, 0, 64U);
        write_frame(argv[1], "picture-only", "agent:main:dashboard:3", "", "amiga-9-9-9",
            64UL, 48UL, 0, 16384U);
        write_frame(argv[1], "large-noise", "agent:main:main", "big", "amiga-4-5-6",
            320UL, 200UL, 1, 16384U);
        /* Several pictures in one chat.send (0.9.32): two with text, four
         * of distinct sizes without, four large ones in small pieces. */
        {
            static const unsigned long widths[4] = { 64UL, 13UL, 320UL, 40UL };
            static const unsigned long heights[4] = { 48UL, 7UL, 200UL, 30UL };
            write_frame_many(argv[1], "two-with-text", "agent:main:main",
                "Zwei Bilder Ã¤", "amiga-2-2-2", 2U, widths, heights, 0, 4096U);
            write_frame_many(argv[1], "four-only", "agent:main:dashboard:3", "",
                "amiga-4-4-4", 4U, widths, heights, 0, 16384U);
            write_frame_many(argv[1], "four-noise", "agent:main:main", "vier", "amiga-4-4-5",
                4U, widths, heights, 1, 61U);
        }
        /* Files (0.9.35): alone, mixed with screenshots in any order, a
         * name in UTF-8 with quotes, a file of 1 byte and one of 4 MiB. */
        {
            static const unsigned long widths[4] = { 64UL, 0UL, 13UL, 0UL };
            static const unsigned long heights[4] = { 48UL, 0UL, 7UL, 0UL };
            static const char *const mixed[4] = { NULL, "Gr\xf6\xdf" "e \"Liste\".txt", NULL,
                "Archiv.lha" };
            static const size_t mixed_bytes[4] = { 0U, 1500U, 0U, 70000U };
            static const char *const only[1] = { "ReadMe" };
            static const size_t only_bytes[1] = { 1U };
            static const char *const big[2] = { "disk.adf", "notes.json" };
            static const size_t big_bytes[2] = { (size_t)OC_CHAT_ATTACH_FILE_BYTES_MAX, 2049U };
            write_frame_mixed(argv[1], "mixed-four", "agent:main:main", "Dateien und Bilder",
                "amiga-5-5-5", 4U, widths, heights, mixed, mixed_bytes, 0, 4096U);
            write_frame_mixed(argv[1], "file-only", "agent:main:dashboard:3", "", "amiga-5-5-6",
                1U, widths, heights, only, only_bytes, 0, 16384U);
            write_frame_mixed(argv[1], "files-large", "agent:main:main", "gross", "amiga-5-5-7",
                2U, widths, heights, big, big_bytes, 0, 61U);
        }
    }
    if (failures != 0U) {
        printf("oc_chat_attach: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_chat_attach tests passed (%u checks)\n", checks);
    return 0;
}
