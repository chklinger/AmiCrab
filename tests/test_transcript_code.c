#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_code.h"
#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_layout.h"

/*
 * Markdown fenced code blocks in the transcript (0.9.38): the rewrite of
 * the shown text (oc_transcript_code.h), the box drawing that reaches it
 * through oc_utf8_to_amiga, the fixed-width wrap of code lines with its
 * hit testing (oc_transcript_layout.h) and the plain text the clipboard
 * gets (oc_figure_strip).
 */

static int failures;
static unsigned long checks;

static void expect_true(int condition, const char *message)
{
    checks++;
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

static void expect_text(const char *actual, const char *expected, const char *message)
{
    checks++;
    if (actual == NULL || strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL: %s\n  expected [%s]\n  actual   [%s]\n", message, expected,
            actual != NULL ? actual : "(null)");
        failures++;
    }
}

/* render(text) as a new string (the test's own buffer). */
static char *render(const char *text)
{
    size_t size;
    char *output;
    size = oc_code_rendered_length(text, NULL);
    output = (char *)malloc(size + 1U);
    if (output == NULL) return NULL;
    if (oc_code_render(output, size + 1U, text) != size && size != 0U) {
        free(output);
        return NULL;
    }
    output[size] = '\0';
    return output;
}

static void expect_render(const char *text, const char *expected, const char *message)
{
    char *output;
    output = render(text);
    expect_text(output, expected, message);
    free(output);
}

#define M "\035"

static void test_fences_hidden(void)
{
    unsigned long lines;
    expect_render("Assistant:\nSo:\n```python\ndef f(x):\n    return x\n```\nDone.\n\n",
        "Assistant:\nSo:\n" M "def f(x):\n" M "    return x\nDone.\n\n",
        "fence and language word are dropped, code lines are marked");
    expect_render("```\n\n  a  b\n\n```\n", M "\n" M "  a  b\n" M "\n",
        "blank lines and inner spaces are kept");
    expect_render("~~~ text\nx\n~~~\n", M "x\n", "a tilde fence");
    expect_render("````\n```\nstill code\n````\nout\n", M "```\n" M "still code\nout\n",
        "a shorter fence inside a longer one is code");
    expect_render("~~~\n```\n~~~\n", M "```\n", "a backtick line inside a tilde block is code");
    expect_render("```bash  \nls\n```   \n", M "ls\n", "blanks after the fences");
    expect_render("```js\nx\n``` not a close\n```\n", M "x\n" M "``` not a close\n",
        "a fence with text after it does not close");
    expect_render("Use ```x``` inline.\n", "Use ```x``` inline.\n",
        "inline triple backticks are not a fence");
    expect_render("```a`b\nx\n", "```a`b\nx\n", "a backtick info string with a backtick");
    expect_render("``\nx\n``\n", "``\nx\n``\n", "two backticks are no fence");
    expect_render("   ```\n     indented\n   x\n  y\n   ```\n",
        M "  indented\n" M "x\n" M "y\n",
        "the fence's indentation is removed from its lines, no more");
    expect_render("         ```\nx\n", "         ```\nx\n",
        "more than OC_CODE_FENCE_INDENT_MAX spaces is no fence");
    expect_render("```\n\tif\n\t\tx;\na\tb\n```\n", M "    if\n" M "        x;\n" M "a   b\n",
        "tabs become spaces to the next multiple of four columns");
    expect_render("```\r\nx = 1\r\n```\r\nafter\r\n", M "x = 1\nafter\r\n",
        "carriage returns are dropped inside, plain text is untouched");
    expect_render("plain \344\366\374\337 text\n", "plain \344\366\374\337 text\n",
        "normal text and umlauts are untouched");
    expect_render("```\nGr\366\337e: 4 KiB\n```\n", M "Gr\366\337e: 4 KiB\n",
        "umlauts inside a block are kept");
    expect_render("a" M "b\n```\nc" M "d\n```\n", "a?b\n" M "c?d\n",
        "stray marks become '?' inside and outside blocks");
    expect_render("```\n```\nx\n", "x\n", "an empty block shows nothing");
    expect_render("```\nlast line", M "last line", "a last line without a line end");
    (void)oc_code_rendered_length("```\na\nb\n```\nc\n```\nd\n", &lines);
    expect_true(lines == 3UL, "marked lines are counted across blocks");
    (void)oc_code_rendered_length("no code", &lines);
    expect_true(lines == 0UL, "no marked lines without a block");
}

static void test_open_block_ends_with_message(void)
{
    char figure[OC_FIGURE_MARKER_CAPACITY];
    char text[256];
    char expected[256];
    size_t length;
    expect_render("Assistant:\n```c\nint x;\n\nYou:\nhi\n\n",
        "Assistant:\n" M "int x;\n" M "\nYou:\nhi\n\n",
        "an open block ends at the next speaker heading");
    expect_render("Assistant (live):\n```\nstreaming\n", "Assistant (live):\n" M "streaming\n",
        "a streamed open block shows its lines");
    expect_render("```\nx\nYou (waiting):\nq\n", M "x\nYou (waiting):\nq\n",
        "the heading of a waiting message ends a block");
    expect_render("```\nx\nOpenClaw:\nq\n", M "x\nOpenClaw:\nq\n",
        "a notice heading ends a block");
    expect_render("```\nYou: not a heading\n```\n", M "You: not a heading\n",
        "a line that only starts like a heading stays code");
    length = oc_figure_format(figure, sizeof(figure), 7UL, 40U);
    expect_true(length != 0U, "figure marker");
    strcpy(text, "You:\n```\nls -l\n");
    strcat(text, figure);
    strcat(text, "[Screenshot]\n\n");
    strcpy(expected, "You:\n" M "ls -l\n");
    strcat(expected, figure);
    strcat(expected, "[Screenshot]\n\n");
    expect_render(text, expected, "a figure line ends an open block and keeps its marker");
}

/* While a reply streams, every longer text renders its complete lines the
 * same way: the wrap cache only rewraps the tail. */
static void test_streaming_prefix(void)
{
    static const char reply[] =
        "Assistant (live):\nHere:\n```sh\nmake test\n  make amiga\n\n```\nThat is all.\n";
    size_t cut;
    int stable;
    char *full;
    full = render(reply);
    stable = full != NULL;
    for (cut = 0U; cut <= sizeof(reply) - 1U && stable; cut++) {
        char part[sizeof(reply)];
        char *shown;
        size_t line_end;
        memcpy(part, reply, cut);
        part[cut] = '\0';
        /* Only whole lines are compared: the last one may still grow. */
        line_end = cut;
        while (line_end > 0U && part[line_end - 1U] != '\n') line_end--;
        part[line_end] = '\0';
        shown = render(part);
        if (shown == NULL) {
            stable = 0;
            break;
        }
        /* A line that was code stays code while the block is open; the
         * closing fence never changes earlier lines. */
        if (strncmp(shown, full, strlen(shown)) != 0) {
            fprintf(stderr, "prefix %lu: [%s]\n", (unsigned long)cut, shown);
            stable = 0;
        }
        free(shown);
    }
    expect_true(stable, "every line-complete prefix renders as a prefix of the whole");
    free(full);
}

static void test_render_owned(void)
{
    char *text;
    char *result;
    text = (char *)malloc(32U);
    strcpy(text, "no fence " M " here\n");
    result = oc_code_render_owned(text);
    expect_true(result == text, "without a fence the text itself is kept");
    expect_text(result, "no fence ? here\n", "and its stray mark is replaced in place");
    free(result);
    text = (char *)malloc(32U);
    strcpy(text, "``` only `` ``\n");
    result = oc_code_render_owned(text);
    expect_true(result == text, "inline backticks keep the text itself");
    free(result);
    text = (char *)malloc(32U);
    strcpy(text, "a\n```\nb\n```\n");
    result = oc_code_render_owned(text);
    expect_text(result, "a\n" M "b\n", "a block gives a new string");
    free(result);
    expect_true(oc_code_render_owned(NULL) == NULL, "NULL stays NULL");
    expect_true(oc_code_render(NULL, 0U, "x") == 0U, "no output buffer");
    {
        char small[4];
        expect_true(oc_code_render(small, sizeof(small), "```\nabcdef\n```\n") == 0U &&
            small[0] == '\0', "a too small buffer gives an empty string");
    }
    expect_true(oc_code_line(M "x", 2U) && !oc_code_line("x", 1U) && !oc_code_line(M, 0U),
        "oc_code_line");
}

/* The sample of an updater's dialog, as a model writes it (UTF-8). */
static const char dialog_utf8[] =
    "Assistant:\n"
    "Das Update sieht so aus:\n"
    "```text\n"
    "\342\224\214\342\224\200 AmiCrab Update \342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\220\n"
    "\342\224\202 Version 0.9.38 verf\303\274gbar \342\224\202\n"
    "\342\224\234\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\200\342\224\244\n"
    "\342\225\221 [Ja]  [Sp\303\244ter]      \342\225\221\n"
    "\342\225\232\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\220\342\225\235\n"
    "\342\225\255\342\225\256 \342\225\260\342\225\257 \342\225\261\342\225\262\342\225\263 \342\226\210\342\226\221\342\226\222\342\226\223 \342\226\262\342\226\274\342\227\200\342\226\266 \342\206\221\342\206\223\n"
    "```\n"
    "Gr\303\266\303\237e: 412 KiB \342\200\223 fertig.\n";

static void test_box_drawing(void)
{
    char converted[1024];
    char *shown;
    expect_true(oc_utf8_to_amiga(dialog_utf8, converted, sizeof(converted), NULL),
        "the dialog converts");
    shown = render(converted);
    expect_text(shown,
        "Assistant:\n"
        "Das Update sieht so aus:\n"
        M "+- AmiCrab Update -----+\n"
        M "| Version 0.9.38 verf\374gbar |\n"
        M "+----------------------+\n"
        M "| [Ja]  [Sp\344ter]      |\n"
        M "+======================+\n"
        M "++ ++ /\\X #.:# ^v<> ^v\n"
        "Gr\366\337e: 412 KiB - fertig.\n",
        "box drawing becomes + - = | / \\ X, blocks # . :, arrows ^ v < >; umlauts stay");
    free(shown);
    expect_true(oc_utf8_to_amiga("\342\224\200\342\224\201\342\224\204\342\225\214\342\225\264\342\225\276",
        converted, sizeof(converted), NULL) && strcmp(converted, "------") == 0,
        "light, heavy and dashed horizontals and half lines are '-'");
    expect_true(oc_utf8_to_amiga("\342\224\202\342\224\203\342\224\206\342\225\216\342\225\265\342\225\277",
        converted, sizeof(converted), NULL) && strcmp(converted, "||||||") == 0,
        "verticals and half lines are '|'");
    expect_true(oc_utf8_to_amiga("\342\224\274\342\225\254\342\224\254\342\225\244",
        converted, sizeof(converted), NULL) && strcmp(converted, "++++") == 0,
        "crosses and tees are '+'");
    expect_true(oc_utf8_to_amiga("\342\227\217", converted, sizeof(converted), NULL) &&
        strcmp(converted, "?") == 0, "other symbols stay '?'");
}

/* Proportional text font (most glyphs 6 px, 'i' 2 px) and a fixed-width
 * code font of 8 px with an indent of 8 px. */
static void setup(oc_transcript_layout *layout, int width)
{
    unsigned int byte;
    oc_tl_init(layout);
    for (byte = 0U; byte < 256U; byte++) {
        layout->advance[0][byte] = (short)(byte == 'i' ? 2 : 6);
        layout->advance[1][byte] = (short)(byte == 'i' ? 3 : 7);
        layout->code_advance[byte] = 8;
    }
    layout->limit[0] = width;
    layout->limit[1] = width;
    layout->code_indent = 8;
    layout->row_height = 10U;
}

static size_t line_text(const oc_transcript_layout *layout, const char *text, unsigned long line,
    char *output)
{
    memcpy(output, text + layout->lines[line].start, layout->lines[line].length);
    output[layout->lines[line].length] = '\0';
    return layout->lines[line].length;
}

static void test_code_wrap(void)
{
    oc_transcript_layout layout;
    char line[256];
    const char *text;
    int x0;
    int x1;
    /* 8 + 9 * 8 = 80 px: nine code columns per row. */
    setup(&layout, 80);
    text = "Assistant:\n" M "  ab   cdefgh\n" M "\n" M "if x\nplain words wrap here\n";
    expect_true(oc_tl_wrap_all(&layout, text), "wrap");
    /* Assistant: | "  ab   cd" | "efgh" | "" | "if x" | plain ... */
    expect_true(layout.count >= 6UL, "line count");
    expect_true(!layout.lines[0].code && layout.lines[1].code && layout.lines[2].code &&
        layout.lines[3].code && layout.lines[4].code && !layout.lines[5].code, "code flags");
    line_text(&layout, text, 1UL, line);
    expect_text(line, "  ab   cd", "a code row keeps indentation and inner spaces");
    line_text(&layout, text, 2UL, line);
    expect_text(line, "efgh", "it breaks at the column edge, no word moved");
    expect_true(layout.lines[3].length == 0U && layout.lines[3].start ==
        (unsigned long)(strstr(text, M "\n" M "if") - text) + 1UL,
        "a blank code line keeps its row, after its mark");
    line_text(&layout, text, 4UL, line);
    expect_text(line, "if x", "code ignores the proportional 'i'");
    line_text(&layout, text, 5UL, line);
    expect_text(line, "plain words", "plain text still wraps at words");
    expect_true(oc_tl_line_width(&layout, text, 2UL) == 8 + 4 * 8,
        "a code row's width counts its indent and fixed columns");
    expect_true(oc_tl_line_width(&layout, text, 3UL) == 8, "a blank code row is its indent");
    expect_true(oc_tl_offset_at(&layout, text, 1UL, 0) == layout.lines[1].start,
        "a click in the indent hits the first column");
    expect_true(oc_tl_offset_at(&layout, text, 1UL, 8 + 2 * 8 + 5) == layout.lines[1].start + 3UL,
        "a click hits its fixed column");
    expect_true(oc_tl_span(&layout, text, 1UL, layout.lines[1].start + 2U,
        layout.lines[1].start + 4U, &x0, &x1) && x0 == 8 + 16 && x1 == 8 + 32,
        "a marked span is shifted by the indent");
    oc_tl_free(&layout);
    /* Narrower than the indent: one column per row, never stuck. */
    setup(&layout, 4);
    expect_true(oc_tl_wrap_all(&layout, M "abc") && layout.count == 3UL,
        "a very narrow view still advances one column per row");
    oc_tl_free(&layout);
}

static void test_code_and_figures(void)
{
    oc_transcript_layout layout;
    char text[256];
    char marker[OC_FIGURE_MARKER_CAPACITY];
    unsigned long i;
    unsigned long figures;
    unsigned long code;
    setup(&layout, 200);
    (void)oc_figure_format(marker, sizeof(marker), 3UL, 35U);
    strcpy(text, "You:\n" M "make\n");
    strcat(text, marker);
    strcat(text, "[Screenshot]\n" M "next\n\n");
    expect_true(oc_tl_wrap_all(&layout, text), "wrap with figure");
    figures = 0UL;
    code = 0UL;
    for (i = 0UL; i < layout.count; i++) {
        if (layout.lines[i].figure != 0U) figures++;
        if (layout.lines[i].code) code++;
        expect_true(!(layout.lines[i].code && layout.lines[i].figure != 0U),
            "no row is both code and picture");
    }
    expect_true(figures == 4UL, "the picture keeps its rows (35 px in 10 px rows)");
    expect_true(code == 2UL, "both code lines are code rows");
    oc_tl_free(&layout);
}

/* Streaming: the incremental rewrap gives what a full wrap gives. */
static void test_code_incremental(void)
{
    static const char *steps[] = {
        "Assistant (live):\n",
        "Assistant (live):\n```\n",
        "Assistant (live):\n" M "for i in 1 2 3\n",
        "Assistant (live):\n" M "for i in 1 2 3\n" M "  echo $i\n",
        "Assistant (live):\n" M "for i in 1 2 3\n" M "  echo $i\n" M "done\nok\n",
        "Assistant (live):\n" M "for i in 1 2 3\n" M "  echo $i\n" M "done\nok then\n\nYou:\nx\n",
    };
    oc_transcript_layout incremental;
    oc_transcript_layout full;
    unsigned int step;
    int same;
    setup(&incremental, 60);
    setup(&full, 60);
    same = oc_tl_wrap_all(&incremental, steps[0]);
    for (step = 1U; step < sizeof(steps) / sizeof(steps[0]) && same; step++) {
        unsigned long first;
        unsigned long i;
        same = oc_tl_update(&incremental, steps[step - 1U], steps[step], &first) &&
            oc_tl_wrap_all(&full, steps[step]) && incremental.count == full.count;
        for (i = 0UL; same && i < full.count; i++)
            same = incremental.lines[i].start == full.lines[i].start &&
                incremental.lines[i].length == full.lines[i].length &&
                incremental.lines[i].role == full.lines[i].role &&
                incremental.lines[i].code == full.lines[i].code;
    }
    expect_true(same, "incremental code rewrap matches the full wrap");
    oc_tl_free(&incremental);
    oc_tl_free(&full);
}

static void test_copy_strips_marks(void)
{
    static const char shown[] = "Assistant:\n" M "  x = 1\n" M "\n" M "y\nok\n";
    char plain[sizeof(shown)];
    size_t written;
    written = oc_figure_strip(plain, sizeof(plain), shown, sizeof(shown) - 1U);
    expect_text(plain, "Assistant:\n  x = 1\n\ny\nok\n",
        "the clipboard gets the code without marks, indentation and blank lines kept");
    expect_true(written == strlen(plain) &&
        oc_figure_stripped_length(shown, sizeof(shown) - 1U) == written,
        "stripped length agrees");
}

int main(void)
{
    test_fences_hidden();
    test_open_block_ends_with_message();
    test_streaming_prefix();
    test_render_owned();
    test_box_drawing();
    test_code_wrap();
    test_code_and_figures();
    test_code_incremental();
    test_copy_strips_marks();
    if (failures != 0) {
        fprintf(stderr, "test_transcript_code: %d of %lu checks failed\n", failures, checks);
        return 1;
    }
    printf("test_transcript_code: all %lu checks passed\n", checks);
    return 0;
}
