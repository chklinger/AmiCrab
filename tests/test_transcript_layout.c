#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_transcript_code.h"


/* sprintf for the tests (C89 has no snprintf and sprintf is avoided):
 * %s and %lu only; output holds 1024 bytes. */
#include <stdarg.h>
static void format(char *output, const char *pattern, ...)
{
    va_list arguments;
    size_t used;
    used = 0U;
    va_start(arguments, pattern);
    while (*pattern != '\0' && used + 1U < 1024U) {
        if (pattern[0] == '%' && pattern[1] == 's') {
            const char *text;
            text = va_arg(arguments, const char *);
            while (*text != '\0' && used + 1U < 1024U) output[used++] = *text++;
            pattern += 2;
        } else if (pattern[0] == '%' && pattern[1] == 'l' && pattern[2] == 'u') {
            char digits[12];
            unsigned long value;
            size_t count;
            value = va_arg(arguments, unsigned long);
            count = 0U;
            do {
                digits[count++] = (char)('0' + (int)(value % 10UL));
                value /= 10UL;
            } while (value != 0UL);
            while (count != 0U && used + 1U < 1024U) output[used++] = digits[--count];
            pattern += 3;
        } else {
            output[used++] = *pattern++;
        }
    }
    va_end(arguments);
    output[used] = '\0';
}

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
                a->lines[index].role != b->lines[index].role ||
                a->lines[index].figure != b->lines[index].figure)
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
    if (id == MSG_SPEAKER_USER_QUEUED) return "Du (wartet)";
    if (id == MSG_SPEAKER_USER_HELD) return "Du (nicht gesendet, angehalten)";
    return NULL;
}

static void test_localized_labels(void)
{
    expect_true(oc_tl_physical_role("You:", 4U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN,
        "English own heading");
    expect_true(oc_tl_physical_role("Du:", 3U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "German heading is plain text while English is active");
    expect_true(oc_text_install(german_labels, NULL) == 5UL, "German labels installed");
    expect_true(oc_tl_physical_role("Du:", 3U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN,
        "German own heading");
    expect_true(oc_tl_physical_role("Assistent (laufend):", 20U, OC_TL_ROLE_OWN) == OC_TL_ROLE_NORMAL,
        "German live heading");
    expect_true(oc_tl_physical_role("You:", 4U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "English heading is plain text while German is active");
    expect_true(oc_tl_physical_role("Du: x", 5U, OC_TL_ROLE_NORMAL) == OC_TL_ROLE_NORMAL,
        "a heading is the whole line");
    expect_true(oc_tl_speaker_line("OpenClaw:", 9U), "OpenClaw heading in every language");
    /* #31: the German waiting and held headings are own, also after the
     * assistant's answer, and so are their bodies. */
    {
        static const char german_waiting[] = "Du (wartet):";
        static const char german_held[] = "Du (nicht gesendet, angehalten):";
        static const char text[] = "Du:\nFrage\n\nAssistent:\nAntwort\n\nDu (wartet):\noffen\n\n"
            "Du (nicht gesendet, angehalten):\ngehalten\n";
        oc_transcript_layout layout;
        unsigned long index;
        unsigned int seen;
        expect_true(oc_tl_physical_role(german_waiting, sizeof(german_waiting) - 1U,
            OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN, "German waiting heading is own");
        expect_true(oc_tl_physical_role(german_held, sizeof(german_held) - 1U,
            OC_TL_ROLE_NORMAL) == OC_TL_ROLE_OWN, "German held heading is own");
        expect_true(oc_transcript_speaker(german_held, sizeof(german_held) - 1U) == OC_SPEAKER_OWN,
            "German held: one list");
        expect_true(oc_tl_physical_role("You (waiting):", 14U, OC_TL_ROLE_NORMAL) ==
            OC_TL_ROLE_NORMAL, "English waiting is plain text while German is active");
        setup(&layout, 400);
        expect_true(oc_tl_wrap_all(&layout, text), "German pending wrap succeeds");
        seen = 0U;
        for (index = 0UL; index < layout.count; index++) {
            const oc_tl_line *line;
            line = &layout.lines[index];
            if (line->length == 5U && strncmp(text + line->start, "offen", 5U) == 0) {
                expect_true(line->role == OC_TL_ROLE_OWN, "German waiting body is own");
                seen |= 1U;
            }
            if (line->length == 8U && strncmp(text + line->start, "gehalten", 8U) == 0) {
                expect_true(line->role == OC_TL_ROLE_OWN, "German held body is own");
                seen |= 2U;
            }
            if (line->length == 7U && strncmp(text + line->start, "Antwort", 7U) == 0)
                expect_true(line->role == OC_TL_ROLE_NORMAL, "German answer stays normal");
        }
        expect_true(seen == 3U, "German pending lines found");
        oc_tl_free(&layout);
    }
    oc_text_reset();
}

/* #31: an own message still waiting or held after the assistant's answer
 * is drawn as own, not in the assistant's colour it used to inherit. */
static void test_pending_after_answer(void)
{
    oc_transcript_layout layout;
    const char *text = "You:\nFrage\n\nAssistant:\nAntwort\n\nYou (waiting):\nnoch offen\n\n"
        "You (not sent, on hold):\ngehalten\n\nAssistant (live):\nweiter\n";
    unsigned long index;
    unsigned int seen;
    setup(&layout, 400);
    expect_true(oc_tl_wrap_all(&layout, text), "pending wrap succeeds");
    seen = 0U;
    for (index = 0UL; index < layout.count; index++) {
        const oc_tl_line *line;
        const char *at;
        line = &layout.lines[index];
        at = text + line->start;
        if (line->length == 14U && strncmp(at, "You (waiting):", 14U) == 0) {
            expect_true(line->role == OC_TL_ROLE_OWN, "waiting heading is own");
            seen |= 1U;
        }
        if (line->length == 10U && strncmp(at, "noch offen", 10U) == 0) {
            expect_true(line->role == OC_TL_ROLE_OWN, "waiting body is own after an answer");
            seen |= 2U;
        }
        if (line->length == 8U && strncmp(at, "gehalten", 8U) == 0) {
            expect_true(line->role == OC_TL_ROLE_OWN, "held body is own");
            seen |= 4U;
        }
        if (line->length == 6U && strncmp(at, "weiter", 6U) == 0) {
            expect_true(line->role == OC_TL_ROLE_NORMAL, "live answer after held is normal");
            seen |= 8U;
        }
        if (line->length == 7U && strncmp(at, "Antwort", 7U) == 0)
            expect_true(line->role == OC_TL_ROLE_NORMAL, "answer stays normal");
    }
    expect_true(seen == 15U, "all pending lines found");
    expect_true(oc_tl_speaker_line("You (waiting):", 14U), "waiting is a heading");
    expect_true(oc_tl_speaker_line("You (not sent, on hold):", 24U), "held is a heading");
    expect_true(oc_transcript_speaker("You (waiting):", 14U) == OC_SPEAKER_OWN, "one list: own");
    expect_true(oc_transcript_speaker("OpenClaw:", 9U) == OC_SPEAKER_OTHER, "one list: other");
    expect_true(oc_transcript_speaker("You (waiting)", 13U) == OC_SPEAKER_NONE, "colon needed");
    expect_true(oc_transcript_speaker(":", 1U) == OC_SPEAKER_NONE, "bare colon");
    oc_tl_free(&layout);
}

/* #32: a prefix measured once by the window rewraps exactly as before. */
static void test_update_at(void)
{
    static const char *const steps[] = {
        "You:\nHallo\n",
        "You:\nHallo\n\nAssistant:\nAntwort",
        "You:\nHallo\n\nAssistant:\nAntwort mit vielen Woertern die umbrechen muessen\n",
        "Older\n\nYou:\nHallo\n\nAssistant:\nAntwort mit vielen Woertern die umbrechen muessen\n",
        "Older\n\nYou:\nHallo\n\nAssistant:\nAntwort mit vielen Woertern die umbrechen muessen\n",
        ""
    };
    oc_transcript_layout a;
    oc_transcript_layout b;
    unsigned int i;
    setup(&a, 120);
    setup(&b, 120);
    expect_true(oc_tl_wrap_all(&a, steps[0]) && oc_tl_wrap_all(&b, steps[0]), "start wraps");
    for (i = 1U; i < (unsigned int)(sizeof(steps) / sizeof(steps[0])); i++) {
        unsigned long first_a;
        unsigned long first_b;
        size_t prefix;
        prefix = 0U;
        while (steps[i - 1U][prefix] != '\0' && steps[i - 1U][prefix] == steps[i][prefix]) prefix++;
        expect_true(oc_tl_update(&a, steps[i - 1U], steps[i], &first_a), "update");
        expect_true(oc_tl_update_at(&b, steps[i - 1U], strlen(steps[i - 1U]), steps[i],
            strlen(steps[i]), prefix, &first_b), "update_at");
        expect_true(first_a == first_b && same_layout(&a, &b), "same rewrap with the known prefix");
    }
    oc_tl_free(&a);
    oc_tl_free(&b);
}

/* #32: a prefix beyond either measured length is never trusted. The texts
 * live in heap blocks of exactly their size, so the sanitizer build sees any
 * read past a terminator; the result is the full wrap of the new text. */
static void test_update_at_invalid_prefix(void)
{
    static const char old_source[] = "You:\nHallo\n";
    static const char new_source[] = "You:\nHallo Welt\n\nAssistant:\nAntwort\n";
    oc_transcript_layout layout;
    oc_transcript_layout full;
    char *old_text;
    char *new_text;
    unsigned long first;
    size_t old_length;
    size_t new_length;
    old_length = sizeof(old_source) - 1U;
    new_length = sizeof(new_source) - 1U;
    old_text = (char *)malloc(old_length + 1U);
    new_text = (char *)malloc(new_length + 1U);
    expect_true(old_text != NULL && new_text != NULL, "texts allocated");
    if (old_text == NULL || new_text == NULL) {
        free(old_text);
        free(new_text);
        return;
    }
    memcpy(old_text, old_source, old_length + 1U);
    memcpy(new_text, new_source, new_length + 1U);
    setup(&layout, 120);
    setup(&full, 120);
    expect_true(oc_tl_wrap_all(&full, new_text), "reference wrap");
    /* Beyond the old text only, beyond both, and the largest size_t. */
    expect_true(oc_tl_wrap_all(&layout, old_text), "old wrap");
    expect_true(oc_tl_update_at(&layout, old_text, old_length, new_text, new_length,
        old_length + 1U, &first), "prefix past the old text");
    expect_true(first == 0UL && same_layout(&layout, &full), "past the old text: full wrap");
    expect_true(oc_tl_wrap_all(&layout, old_text), "old wrap again");
    expect_true(oc_tl_update_at(&layout, old_text, old_length, new_text, new_length,
        new_length + 64U, &first), "prefix past both texts");
    expect_true(first == 0UL && same_layout(&layout, &full), "past both: full wrap");
    expect_true(oc_tl_wrap_all(&layout, old_text), "old wrap once more");
    expect_true(oc_tl_update_at(&layout, old_text, old_length, new_text, new_length,
        (size_t)-1, &first), "largest prefix");
    expect_true(first == 0UL && same_layout(&layout, &full), "largest prefix: full wrap");
    /* Past the new text while the old one is longer (text shrank). */
    expect_true(oc_tl_update_at(&layout, new_text, new_length, old_text, old_length,
        old_length + 1U, &first), "prefix past the shorter new text");
    expect_true(oc_tl_wrap_all(&full, old_text) && first == 0UL && same_layout(&layout, &full),
        "shrunk text: full wrap");
    /* Equal lengths and prefix: unchanged, nothing rewrapped. */
    expect_true(oc_tl_update_at(&layout, old_text, old_length, old_text, old_length, old_length,
        &first) && first == OC_TL_NONE, "equal texts by their lengths");
    /* NULL new text counts as empty whatever length is passed. */
    expect_true(oc_tl_update_at(&layout, old_text, old_length, NULL, 999U, 3U, &first),
        "NULL new text");
    expect_true(first == 0UL && layout.valid, "NULL new text: full wrap of the empty text");
    oc_tl_free(&layout);
    oc_tl_free(&full);
    free(old_text);
    free(new_text);
}

/* A figure line: its label wraps like text and its picture's rows follow,
 * as many as the marker's height needs in rows of row_height pixels. */
static void test_figure_rows(void)
{
    oc_transcript_layout layout;
    oc_transcript_layout full;
    char marker[OC_FIGURE_MARKER_CAPACITY];
    char text[1024];
    char longer[1024];
    unsigned long index;
    unsigned long label;
    unsigned long first;
    unsigned long id;
    unsigned int height;
    unsigned int row;
    unsigned int rows;
    (void)oc_figure_format(marker, sizeof(marker), 42UL, 20U);
    format(text, "You:\nhallo\n%s[Screenshot]\n\nAssistant:\nok\n", marker);
    setup(&layout, 200);
    layout.row_height = 8U;
    expect_true(oc_tl_wrap_all(&layout, text), "figure text wraps");
    label = OC_TL_NONE;
    rows = 0U;
    for (index = 0UL; index < layout.count; index++) {
        const oc_tl_line *line;
        line = &layout.lines[index];
        if (line->figure == 0U && line->length == 12U &&
                memcmp(text + line->start, "[Screenshot]", 12U) == 0)
            label = index;
        if (line->figure != 0U) {
            rows++;
            expect_true(line->length == 0U && line->role == OC_TL_ROLE_OWN,
                "a picture row holds no bytes and keeps the speaker's role");
            expect_true(oc_tl_figure_row(&layout, text, index, &id, &height, &row) &&
                id == 42UL && height == 20U && row == (unsigned int)(index - label - 1UL),
                "a picture row names its figure and its row");
            expect_true(oc_tl_line_width(&layout, text, index) == 0, "a picture row has no text width");
            {
                int x0;
                int x1;
                expect_true(!oc_tl_span(&layout, text, index, 0U, strlen(text), &x0, &x1),
                    "a picture row is never marked");
            }
        }
    }
    expect_true(label != OC_TL_NONE, "the label is shown without the marker");
    expect_true(rows == 3U && label + 3UL < layout.count &&
        layout.lines[label + 1UL].figure == 1U && layout.lines[label + 3UL].figure == 3U,
        "20 pixels in rows of 8 take three rows below the label");
    expect_true(!oc_tl_figure_row(&layout, text, label, &id, &height, &row),
        "the label line is text");
    expect_true(layout.lines[label].role == OC_TL_ROLE_OWN, "the label keeps the user's colour");
    for (index = 1UL; index < layout.count; index++)
        expect_true(layout.lines[index].start >= layout.lines[index - 1UL].start,
            "line starts stay in order for the incremental rewrap");
    /* A click on the picture lands at the end of its line. */
    expect_true(oc_tl_offset_at(&layout, text, label + 2UL, 30) ==
        (size_t)(strchr(text + layout.lines[label].start, '\n') - text), "a click on the picture lands at the end of the figure line");
    /* No font yet: no rows. */
    layout.row_height = 0U;
    expect_true(oc_tl_wrap_all(&layout, text), "rewrap without a row height");
    for (index = 0UL; index < layout.count; index++)
        expect_true(layout.lines[index].figure == 0U, "no picture rows without a row height");
    /* Appending below a figure keeps its rows, and the incremental result
     * equals a full wrap. */
    layout.row_height = 8U;
    expect_true(oc_tl_wrap_all(&layout, text), "rewrap");
    format(longer, "%sYou:\n%s[Screenshot]\n\n", text, marker);
    longer[strlen(text) + 5U + 1U] = '7';
    expect_true(oc_tl_update(&layout, text, longer, &first), "incremental update");
    expect_true(first > label + 3UL, "the figure above stays drawn");
    setup(&full, 200);
    full.row_height = 8U;
    expect_true(oc_tl_wrap_all(&full, longer), "full wrap");
    expect_true(same_layout(&layout, &full), "incremental figure wrap equals a full wrap");
    /* Changing only the picture (its id) rewraps that figure. */
    strcpy(text, longer);
    text[strchr(text, OC_FIGURE_BEGIN) - text + 1] = '5';
    expect_true(oc_tl_update(&layout, longer, text, &first), "picture change");
    expect_true(first <= label + 1UL, "a changed picture is redrawn from its figure");
    /* A picture still to be loaded: its label, no rows, the marker hidden. */
    {
        char pending[OC_FIGURE_MARKER_CAPACITY];
        char shown[128];
        unsigned long seq;
        (void)oc_figure_format_pending(pending, sizeof(pending), 77UL);
        format(shown, "You:\n%s[Image]\n\n", pending);
        expect_true(oc_tl_wrap_all(&layout, shown), "pending wrap");
        expect_true(layout.count == 4UL && layout.lines[1].length == 7U &&
            memcmp(shown + layout.lines[1].start, "[Image]", 7U) == 0 &&
            layout.lines[1].figure == 0U && layout.lines[2].figure == 0U,
            "a pending picture shows its label only");
        expect_true(oc_figure_parse_pending(pending, strlen(pending), &seq, NULL) && seq == 77UL,
            "pending marker names its seq");
    }
    oc_tl_free(&layout);
    oc_tl_free(&full);
}

int main(void)
{
    test_localized_labels();
    test_roles_and_wrap();
    test_pending_after_answer();
    test_update_at();
    test_update_at_invalid_prefix();
    test_word_wrap_at_space();
    test_hit_and_span();
    test_incremental_matches_full();
    test_append_dirties_only_tail();
    test_long_paragraph_dirties_last_line();
    test_palette();
    test_figure_rows();
    if (failures != 0) {
        fprintf(stderr, "test_transcript_layout: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_transcript_layout: all tests passed\n");
    return 0;
}
