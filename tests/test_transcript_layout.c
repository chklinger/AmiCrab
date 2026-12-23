#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_layout.h"

static int failures;

static void expect_true(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

/* Proportional test font: 8 px, 'i' 3 px, bold own role +1 px. */
static void setup(oc_transcript_layout *layout, int width)
{
    unsigned int byte;
    oc_tl_init(layout);
    for (byte = 0U; byte < 256U; byte++) {
        layout->advance[OC_TL_ROLE_NORMAL][byte] = byte == 'i' ? 3 : 8;
        layout->advance[OC_TL_ROLE_OWN][byte] = byte == 'i' ? 4 : 9;
    }
    layout->limit[OC_TL_ROLE_NORMAL] = width;
    layout->limit[OC_TL_ROLE_OWN] = width - 4;
}

static int same_layout(const oc_transcript_layout *a, const oc_transcript_layout *b)
{
    unsigned long index;
    if (a->count != b->count || !a->valid || !b->valid) return 0;
    for (index = 0UL; index < a->count; index++) {
        if (a->lines[index].start != b->lines[index].start ||
                a->lines[index].length != b->lines[index].length ||
                a->lines[index].role != b->lines[index].role)
            return 0;
    }
    return 1;
}

static void test_roles_and_wrap(void)
{
    oc_transcript_layout layout;
    const char *text = "[Begin]\n\nYou:\nHallo Welt das ist ein Test\n\nAssistant:\nAntwort\n";
    unsigned long index;
    int own_seen;
    setup(&layout, 80);
    expect_true(oc_tl_wrap_all(&layout, text), "wrap succeeds");
    own_seen = 0;
    for (index = 0UL; index < layout.count; index++) {
        const oc_tl_line *line;
        line = &layout.lines[index];
        if (line->role == OC_TL_ROLE_OWN) own_seen = 1;
        expect_true(oc_tl_line_width(&layout, text, index) <=
            layout.limit[line->role] || line->length == 1U, "line fits its role width");
        if (line->length != 0U && strncmp(text + line->start, "Assistant:", 10U) == 0)
            expect_true(line->role == OC_TL_ROLE_NORMAL, "Assistant header is normal");
    }
    expect_true(own_seen, "own role is detected");
    /* Trailing newline yields a final empty line, as the old painter did. */
    expect_true(layout.lines[layout.count - 1UL].length == 0U, "trailing empty line");
    expect_true(layout.lines[layout.count - 1UL].start == strlen(text), "empty line at end");
    oc_tl_free(&layout);
}

static void test_word_wrap_at_space(void)
{
    oc_transcript_layout layout;
    const char *text = "aaaa bbbb cccc";
    setup(&layout, 80); /* 10 normal glyphs */
    expect_true(oc_tl_wrap_all(&layout, text), "wrap");
    expect_true(layout.count == 2UL, "two visual lines");
    expect_true(layout.lines[0].start == 0UL && layout.lines[0].length == 9U,
        "first line ends before the breaking space");
    expect_true(layout.lines[1].start == 10UL && layout.lines[1].length == 4U,
        "second line starts after the space");
    oc_tl_free(&layout);
}

static void test_hit_and_span(void)
{
    oc_transcript_layout layout;
    const char *text = "abcdef\nYou:\nxyz";
    int x0;
    int x1;
    setup(&layout, 200);
    expect_true(oc_tl_wrap_all(&layout, text), "wrap");
    expect_true(oc_tl_offset_at(&layout, text, 0UL, 0) == 0U, "x 0 -> byte 0");
    expect_true(oc_tl_offset_at(&layout, text, 0UL, 3) == 0U, "left half of glyph");
    expect_true(oc_tl_offset_at(&layout, text, 0UL, 4) == 1U, "right half of glyph");
    expect_true(oc_tl_offset_at(&layout, text, 0UL, 1000) == 6U, "past end -> line end");
    expect_true(oc_tl_offset_at(&layout, text, 2UL, 9) == 13U, "own role advance used");
    expect_true(oc_tl_offset_at(&layout, text, 99UL, 0) == strlen(text), "below text");
    expect_true(oc_tl_span(&layout, text, 0UL, 2U, 4U, &x0, &x1) && x0 == 16 && x1 == 32,
        "span of selected bytes");
    expect_true(oc_tl_span(&layout, text, 2UL, 0U, 14U, &x0, &x1) && x0 == 0 && x1 == 18,
        "own role span uses own advances");
    expect_true(!oc_tl_span(&layout, text, 1UL, 0U, 5U, &x0, &x1), "unselected line");
    oc_tl_free(&layout);
}

/* Incremental updates must equal a full rewrap, for streaming and edits. */
static void test_incremental_matches_full(void)
{
    oc_transcript_layout incremental;
    oc_transcript_layout full;
    char previous[4096];
    char current[4096];
    unsigned int step;
    unsigned long first;
    unsigned long seed;
    setup(&incremental, 120);
    setup(&full, 120);
    strcpy(previous, "[Beginning of the conversation]\n\nYou:\nFrage eins\n\nAssistant (live):\n");
    expect_true(oc_tl_wrap_all(&incremental, previous), "initial wrap");
    seed = 12345UL;
    for (step = 0U; step < 400U; step++) {
        size_t length;
        unsigned int action;
        seed = seed * 1103515245UL + 12345UL;
        action = (unsigned int)((seed >> 16) % 10UL);
        strcpy(current, previous);
        length = strlen(current);
        if (action < 6U && length + 40U < sizeof(current)) {
            static const char *pieces[] = { "Wort ", "lang", "i", " ", "\n",
                "\n\nYou:\n", "\n\nAssistant:\n", "x" };
            strcat(current, pieces[(seed >> 8) % 8UL]);
        } else if (action < 8U && length > 10U) {
            current[length - 1U - (size_t)((seed >> 4) % 5UL)] = '\0';
        } else if (length > 20U) {
            current[length / 2U] = (char)('a' + (int)((seed >> 3) % 26UL));
        }
        expect_true(oc_tl_update(&incremental, previous, current, &first),
            "incremental update");
        expect_true(oc_tl_wrap_all(&full, current), "full wrap");
        expect_true(same_layout(&incremental, &full), "incremental equals full");
        if (strcmp(previous, current) == 0)
            expect_true(first == OC_TL_NONE, "unchanged text has no dirty line");
        else
            expect_true(first <= incremental.count, "dirty line in range");
        strcpy(previous, current);
        if (failures != 0) break;
    }
    oc_tl_free(&incremental);
    oc_tl_free(&full);
}

static void test_append_dirties_only_tail(void)
{
    oc_transcript_layout layout;
    const char *old_text = "eins\nzwei\ndrei\nvier";
    const char *new_text = "eins\nzwei\ndrei\nvier und mehr";
    unsigned long first;
    setup(&layout, 400);
    expect_true(oc_tl_wrap_all(&layout, old_text), "wrap");
    expect_true(oc_tl_update(&layout, old_text, new_text, &first), "update");
    expect_true(first == 3UL, "only the changed last line is dirty");
    oc_tl_free(&layout);
}

static void test_long_paragraph_dirties_last_line(void)
{
    oc_transcript_layout layout;
    char old_text[512];
    char new_text[512];
    unsigned long first;
    unsigned int word;
    old_text[0] = '\0';
    strcpy(old_text, "Assistant (live):\n");
    for (word = 0U; word < 30U; word++) strcat(old_text, "wort ");
    strcpy(new_text, old_text);
    strcat(new_text, "neu");
    setup(&layout, 120);
    expect_true(oc_tl_wrap_all(&layout, old_text), "wrap");
    expect_true(layout.count > 4UL, "paragraph spans several lines");
    expect_true(oc_tl_update(&layout, old_text, new_text, &first), "update");
    expect_true(first + 2UL >= layout.count && first > 1UL,
        "streamed text dirties only the paragraph tail");
    oc_tl_free(&layout);
}

static void test_palette(void)
{
    static const unsigned long workbench[8] = {
        0x959595UL, 0x000000UL, 0xFFFFFFUL, 0x3B67A2UL,
        0x7B7B7BUL, 0xAFAFAFUL, 0xAA907CUL, 0xFFA997UL
    };
    expect_true(oc_palette_nearest(workbench, 8U, 0x000000UL) == 1U, "black");
    expect_true(oc_palette_nearest(workbench, 8U, 0xFFFFFFUL) == 2U, "white");
    expect_true(oc_palette_nearest(workbench, 8U, 0x0000C0UL) == 3U, "blue-ish");
    expect_true(oc_palette_nearest(workbench, 8U, 0x00B020UL) != 2U,
        "old default green does not map to white");
    expect_true(oc_palette_nearest(workbench, 8U, 0x959595UL) == 0U, "exact grey");
    expect_true(oc_palette_offer_count(1U) == 2U, "depth 1");
    expect_true(oc_palette_offer_count(2U) == 4U, "depth 2");
    expect_true(oc_palette_offer_count(3U) == 8U, "depth 3");
    expect_true(oc_palette_offer_count(8U) == 16U, "depth 8");
    expect_true(oc_palette_offer_count(24U) == 16U, "rtg depth");
}

/* German catalog labels: the headings the window writes are recognized. */
static const char *german_labels(void *context, unsigned long id)
{
    (void)context;
    if (id == MSG_SPEAKER_USER) return "Du";
    if (id == MSG_SPEAKER_ASSISTANT) return "Assistent";
    if (id == MSG_SPEAKER_ASSISTANT_LIVE) return "Assistent (laufend)";
    return NULL;
}

static void test_localized_labels(void)
{
    expect_true(oc_tl_physical_role("You:", 4U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN,
        "English own heading");
    expect_true(oc_tl_physical_role("Du:", 3U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "German heading is plain text while English is active");
    expect_true(oc_text_install(german_labels, NULL) == 3UL, "German labels installed");
    expect_true(oc_tl_physical_role("Du:", 3U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN,
        "German own heading");
    expect_true(oc_tl_physical_role("Assistent (laufend):", 20U, OC_TL_ROLE_OWN) == OC_TL_ROLE_NORMAL,
        "German live heading");
    expect_true(oc_tl_physical_role("You:", 4U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "English heading is plain text while German is active");
    expect_true(oc_tl_physical_role("Du: x", 5U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "a heading is the whole line");
    expect_true(oc_tl_speaker_line("OpenClaw:", 9U), "OpenClaw heading in every language");
    oc_text_reset();
}

int main(void)
{
    test_localized_labels();
    test_roles_and_wrap();
    test_word_wrap_at_space();
    test_hit_and_span();
    test_incremental_matches_full();
    test_append_dirties_only_tail();
    test_long_paragraph_dirties_last_line();
    test_palette();
    if (failures != 0) {
        fprintf(stderr, "test_transcript_layout: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_transcript_layout: all tests passed\n");
    return 0;
}
