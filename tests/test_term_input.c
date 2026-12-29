/*
 * Keyboard, paste and colours of the terminal window (1.0.17):
 *   - raw key codes to named keys; cursor keys in normal and application
 *     mode and with modifiers; F1..F12 (Shift+F1/F2 as F11/F12), Help,
 *     Del, Insert, Home, End, Page Up/Down; Tab and Shift+Tab, Backspace
 *     and Ctrl+Backspace, Return, Esc; the keys that stay with the window;
 *   - the keymap's Latin-1 text as UTF-8, Ctrl+C/D control codes, Ctrl+
 *     Space as NUL, the keymap's CSI never sent;
 *   - paste: UTF-8, line ends as CR, no control character but TAB (no
 *     escape sequence can be pasted), bracketed paste, chunked output;
 *   - colours: the ANSI colours on the classic four-colour Workbench and
 *     on obtained pens, default colours, bold, reverse, conceal and the
 *     contrast rule; since 1.0.19 the WCAG contrast ratio (cyan and white
 *     on grey made readable), the Workbench, Light and Dark schemes on
 *     four pens and on a deep screen, every pair readable or the best.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_term_keys.h"
#include "openclaw/oc_term_pens.h"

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

static int sequence_is(oc_term_key key, unsigned int mods, int app, const char *expected)
{
    char out[OC_TERM_KEY_SEQUENCE_MAX];
    int n = oc_term_key_sequence(key, mods, app, out, sizeof(out));
    return n == (int)strlen(expected) && memcmp(out, expected, (size_t)n) == 0;
}

static void test_raw(void)
{
    CHECK(oc_term_key_from_raw(0x4CU) == OC_TERM_KEY_UP);
    CHECK(oc_term_key_from_raw(0x4FU | 0x80U) == OC_TERM_KEY_LEFT);
    CHECK(oc_term_key_from_raw(0x50U) == OC_TERM_KEY_F1 && oc_term_key_from_raw(0x59U) == OC_TERM_KEY_F10);
    CHECK(oc_term_key_from_raw(0x5FU) == OC_TERM_KEY_HELP && oc_term_key_from_raw(0x46U) == OC_TERM_KEY_DELETE);
    CHECK(oc_term_key_from_raw(0x41U) == OC_TERM_KEY_BACKSPACE && oc_term_key_from_raw(0x42U) == OC_TERM_KEY_TAB);
    CHECK(oc_term_key_from_raw(0x44U) == OC_TERM_KEY_RETURN && oc_term_key_from_raw(0x43U) == OC_TERM_KEY_RETURN);
    CHECK(oc_term_key_from_raw(0x45U) == OC_TERM_KEY_ESCAPE);
    CHECK(oc_term_key_from_raw(0x70U) == OC_TERM_KEY_HOME && oc_term_key_from_raw(0x71U) == OC_TERM_KEY_END);
    CHECK(oc_term_key_from_raw(0x48U) == OC_TERM_KEY_PAGE_UP && oc_term_key_from_raw(0x49U) == OC_TERM_KEY_PAGE_DOWN);
    CHECK(oc_term_key_from_raw(0x20U) == OC_TERM_KEY_NONE && oc_term_key_from_raw(0x33U) == OC_TERM_KEY_NONE);
}

static void test_sequences(void)
{
    char out[4];
    CHECK(sequence_is(OC_TERM_KEY_UP, 0U, 0, "\033[A"));
    CHECK(sequence_is(OC_TERM_KEY_DOWN, 0U, 1, "\033OB"));
    CHECK(sequence_is(OC_TERM_KEY_RIGHT, OC_TERM_MOD_CTRL, 0, "\033[1;5C"));
    CHECK(sequence_is(OC_TERM_KEY_LEFT, OC_TERM_MOD_ALT, 1, "\033[1;3D"));
    CHECK(sequence_is(OC_TERM_KEY_LEFT, OC_TERM_MOD_SHIFT, 0, "\033[1;2D"));
    CHECK(sequence_is(OC_TERM_KEY_HOME, 0U, 0, "\033[H") && sequence_is(OC_TERM_KEY_END, 0U, 1, "\033OF"));
    CHECK(sequence_is(OC_TERM_KEY_F1, 0U, 0, "\033OP") && sequence_is(OC_TERM_KEY_F4, 0U, 0, "\033OS"));
    CHECK(sequence_is(OC_TERM_KEY_F1, OC_TERM_MOD_SHIFT, 0, "\033[23~"));
    CHECK(sequence_is(OC_TERM_KEY_F2, OC_TERM_MOD_SHIFT, 0, "\033[24~"));
    CHECK(sequence_is(OC_TERM_KEY_F3, OC_TERM_MOD_CTRL, 0, "\033[1;5R"));
    CHECK(sequence_is(OC_TERM_KEY_F5, 0U, 0, "\033[15~") && sequence_is(OC_TERM_KEY_F10, 0U, 0, "\033[21~"));
    CHECK(sequence_is(OC_TERM_KEY_F12, OC_TERM_MOD_SHIFT, 0, "\033[24;2~"));
    CHECK(sequence_is(OC_TERM_KEY_HELP, 0U, 0, "\033[28~"));
    CHECK(sequence_is(OC_TERM_KEY_DELETE, 0U, 0, "\033[3~") && sequence_is(OC_TERM_KEY_INSERT, 0U, 0, "\033[2~"));
    CHECK(sequence_is(OC_TERM_KEY_PAGE_UP, 0U, 0, "\033[5~") && sequence_is(OC_TERM_KEY_PAGE_DOWN, 0U, 0, "\033[6~"));
    CHECK(sequence_is(OC_TERM_KEY_TAB, 0U, 0, "\t") && sequence_is(OC_TERM_KEY_TAB, OC_TERM_MOD_SHIFT, 0, "\033[Z"));
    CHECK(sequence_is(OC_TERM_KEY_BACKSPACE, 0U, 0, "\177") && sequence_is(OC_TERM_KEY_BACKSPACE, OC_TERM_MOD_CTRL, 0, "\b"));
    CHECK(sequence_is(OC_TERM_KEY_RETURN, 0U, 0, "\r") && sequence_is(OC_TERM_KEY_ESCAPE, 0U, 0, "\033"));
    /* The window keeps Shift+Up/Down and Shift+Page Up/Down. */
    CHECK(oc_term_key_sequence(OC_TERM_KEY_UP, OC_TERM_MOD_SHIFT, 0, out, sizeof(out)) == OC_TERM_KEY_RESULT_PAGE_UP);
    CHECK(oc_term_key_sequence(OC_TERM_KEY_DOWN, OC_TERM_MOD_SHIFT, 0, out, sizeof(out)) == OC_TERM_KEY_RESULT_PAGE_DOWN);
    CHECK(oc_term_key_sequence(OC_TERM_KEY_PAGE_UP, OC_TERM_MOD_SHIFT, 0, out, sizeof(out)) == OC_TERM_KEY_RESULT_PAGE_UP);
    CHECK(oc_term_key_sequence(OC_TERM_KEY_NONE, 0U, 0, out, sizeof(out)) == 0);
    /* Too small an output writes nothing. */
    CHECK(oc_term_key_sequence(OC_TERM_KEY_F5, 0U, 0, out, 3U) == 0);
}

static void test_text(void)
{
    static const unsigned char ctrl_c[] = { 0x03 };
    static const unsigned char ctrl_d[] = { 0x04 };
    static const unsigned char umlaut[] = { 'a', 0xE4, 0xFF };
    static const unsigned char csi[] = { 0x9B, 'A' };
    static const unsigned char space[] = { ' ' };
    char out[16];
    CHECK(oc_term_key_text(ctrl_c, 1U, OC_TERM_MOD_CTRL, out, sizeof(out)) == 1U && out[0] == 0x03);
    CHECK(oc_term_key_text(ctrl_d, 1U, OC_TERM_MOD_CTRL, out, sizeof(out)) == 1U && out[0] == 0x04);
    CHECK(oc_term_key_text(umlaut, 3U, 0U, out, sizeof(out)) == 5U && memcmp(out, "a\xC3\xA4\xC3\xBF", 5U) == 0);
    CHECK(oc_term_key_text(csi, 2U, 0U, out, sizeof(out)) == 1U && out[0] == 'A');
    CHECK(oc_term_key_text(space, 1U, OC_TERM_MOD_CTRL, out, sizeof(out)) == 1U && out[0] == '\0');
    CHECK(oc_term_key_text(space, 1U, 0U, out, sizeof(out)) == 1U && out[0] == ' ');
    CHECK(oc_term_key_text(umlaut, 3U, 0U, out, 4U) == 0U);
}

static void test_paste(void)
{
    static const unsigned char text[] = "ls\r\ncd \xE4\x1B[31m\nx\ty\rz\x07";
    char out[64];
    size_t offset;
    int start;
    int end;
    size_t n;
    offset = 0U;
    start = end = 1;
    n = oc_term_paste_chunk(text, sizeof(text) - 1U, &offset, 0, &start, &end, out, sizeof(out));
    CHECK(n == strlen("ls\rcd \xC3\xA4[31m\rx\ty\rz") && memcmp(out, "ls\rcd \xC3\xA4[31m\rx\ty\rz", n) == 0);
    CHECK(offset == sizeof(text) - 1U && !start && !end);
    CHECK(memchr(out, 0x1B, n) == NULL);
    /* Bracketed, in small pieces. */
    {
        char all[128];
        size_t used = 0U;
        unsigned int rounds = 0U;
        offset = 0U;
        start = end = 1;
        while ((start || end || offset < sizeof(text) - 1U) && rounds < 100U) {
            n = oc_term_paste_chunk(text, sizeof(text) - 1U, &offset, 1, &start, &end, out, 7U);
            memcpy(all + used, out, n);
            used += n;
            rounds++;
        }
        all[used] = '\0';
        CHECK(rounds < 100U);
        CHECK(strcmp(all, "\033[200~ls\rcd \xC3\xA4[31m\rx\ty\rz\033[201~") == 0);
    }
}

/* Text of every colour pair is readable, or the best the palette has. */
static int all_pairs_readable(const oc_term_pens *pens)
{
    oc_term_cell c;
    unsigned int f;
    unsigned int b;
    unsigned int fg;
    unsigned int bg;
    int ok = 1;
    for (f = 0U; f <= 16U; f++) {
        for (b = 0U; b <= 16U; b++) {
            unsigned int a;
            for (a = 0U; a < 4U; a++) {
                unsigned int i;
                unsigned int best = 0U;
                c.ch = 'x';
                c.fg = (unsigned char)f;
                c.bg = (unsigned char)b;
                c.attr = (unsigned char)((a & 1U ? OC_TERM_ATTR_BOLD : 0U) | (a & 2U ? OC_TERM_ATTR_REVERSE : 0U));
                oc_term_pens_cell(pens, &c, 0, &fg, &bg);
                if (fg == bg) ok = 0;
                if (oc_term_pens_readable(pens->rgb[fg], pens->rgb[bg], OC_TERM_CONTRAST_TENTHS)) continue;
                if ((fg == pens->text && bg == pens->back) || (fg == pens->back && bg == pens->text)) continue;
                /* Not readable: then nothing on that background is. */
                for (i = 0U; i < pens->count; i++)
                    if (i != bg && oc_term_pens_readable(pens->rgb[i], pens->rgb[bg], OC_TERM_CONTRAST_TENTHS)) best = 1U;
                if (best) ok = 0;
            }
        }
    }
    return ok;
}

static void test_pens(void)
{
    /* The classic Workbench: grey, black, white, blue. */
    static const unsigned long workbench[4] = { 0xAAAAAAUL, 0x000000UL, 0xFFFFFFUL, 0x6688BBUL };
    oc_term_pens pens;
    oc_term_cell c;
    unsigned int fg;
    unsigned int bg;
    unsigned int i;
    unsigned int text;
    unsigned int back;
    unsigned long rgb[34];
    unsigned long t_rgb;
    unsigned long b_rgb;
    int exact_fg[16];
    int exact_bg[16];
    /* Luminance and the contrast ratio. */
    CHECK(oc_term_pens_luminance(0x000000UL) == 0U && oc_term_pens_luminance(0xFFFFFFUL) == 65535U);
    CHECK(oc_term_pens_readable(0x000000UL, 0xFFFFFFUL, 209U) && !oc_term_pens_readable(0x000000UL, 0xFFFFFFUL, 211U));
    CHECK(!oc_term_pens_readable(0x00CDCDUL, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS));
    CHECK(!oc_term_pens_readable(0xE5E5E5UL, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS));
    CHECK(oc_term_pens_readable(0x000000UL, 0xAAAAAAUL, 45U));
    /* Cyan and white on grey become a darker cyan and grey that read. */
    {
        unsigned long cyan = oc_term_pens_readable_rgb(0x00CDCDUL, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS);
        unsigned long white = oc_term_pens_readable_rgb(0xE5E5E5UL, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS);
        unsigned long blue = oc_term_pens_readable_rgb(0x0000EEUL, 0x000000UL, OC_TERM_CONTRAST_TENTHS);
        CHECK(oc_term_pens_readable(cyan, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS));
        CHECK((cyan >> 16) == 0UL && ((cyan >> 8) & 0xFFUL) == (cyan & 0xFFUL) && (cyan & 0xFFUL) > 0x40UL);
        CHECK(oc_term_pens_readable(white, 0xAAAAAAUL, OC_TERM_CONTRAST_TENTHS) && white < 0x808080UL);
        /* Blue on black gets lighter, still blue. */
        CHECK(oc_term_pens_readable(blue, 0x000000UL, OC_TERM_CONTRAST_TENTHS) &&
            (blue & 0xFFUL) > ((blue >> 16) & 0xFFUL) && blue != 0x0000EEUL);
        CHECK(oc_term_pens_readable_rgb(0xCD0000UL, 0xFFFFFFUL, OC_TERM_CONTRAST_TENTHS) == 0xCD0000UL);
    }
    /* Workbench scheme on four colours: default text black on grey. */
    CHECK(oc_term_pens_init(&pens, workbench, 4U, 1U, 0U, NULL, NULL));
    CHECK(pens.ansi[0] == 1U && pens.ansi[15] == 2U && (pens.ansi[4] == 3U || pens.ansi[12] == 3U));
    c.ch = 'x';
    c.attr = 0U;
    c.fg = c.bg = OC_TERM_COLOUR_DEFAULT;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(fg == 1U && bg == 0U);
    oc_term_pens_cell(&pens, &c, 1, &fg, &bg);
    CHECK(fg == 0U && bg == 1U);
    c.attr = OC_TERM_ATTR_REVERSE;
    oc_term_pens_cell(&pens, &c, 1, &fg, &bg);
    CHECK(fg == 1U && bg == 0U);
    /* Cyan and (bold) white text on the grey: drawn in black now. */
    c.attr = 0U;
    c.fg = 6U;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(fg == 1U && bg == 0U);
    c.attr = OC_TERM_ATTR_BOLD;
    c.fg = 7U;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(fg == 1U && bg == 0U);
    /* White on blue stays white; reverse cyan is a blue background. */
    c.attr = 0U;
    c.fg = 7U;
    c.bg = 4U;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(bg == 3U && fg == 2U);
    c.attr = OC_TERM_ATTR_REVERSE;
    c.fg = 6U;
    c.bg = OC_TERM_COLOUR_DEFAULT;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(bg == 3U && fg != 3U);
    c.attr = OC_TERM_ATTR_CONCEAL;
    c.fg = 1U;
    c.bg = OC_TERM_COLOUR_DEFAULT;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(fg == bg);
    CHECK(all_pairs_readable(&pens));
    /* Light and Dark on the same four pens. */
    oc_term_pens_scheme_entries(workbench, 4U, OC_TERM_SCHEME_LIGHT, 1U, 0U, &text, &back);
    CHECK(text == 1U && back == 2U);
    CHECK(oc_term_pens_init(&pens, workbench, 4U, text, back, NULL, NULL));
    c.attr = 0U;
    c.fg = 4U;
    c.bg = OC_TERM_COLOUR_DEFAULT;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    /* Blue reads on white: the four-colour Light scheme keeps blue. */
    CHECK(fg == 3U && bg == 2U);
    CHECK(all_pairs_readable(&pens));
    oc_term_pens_scheme_entries(workbench, 4U, OC_TERM_SCHEME_DARK, 1U, 0U, &text, &back);
    CHECK(text == 2U && back == 1U);
    CHECK(oc_term_pens_init(&pens, workbench, 4U, text, back, NULL, NULL));
    c.fg = 6U;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(bg == 1U && (fg == 3U || fg == 0U));
    CHECK(all_pairs_readable(&pens));
    oc_term_pens_scheme_entries(workbench, 4U, OC_TERM_SCHEME_WORKBENCH, 1U, 0U, &text, &back);
    CHECK(text == 1U && back == 0U);
    oc_term_pens_scheme_entries(workbench, 1U, OC_TERM_SCHEME_DARK, 1U, 0U, &text, &back);
    CHECK(text == 1U && back == 0U);
    /* A deep screen, each scheme: obtained text pens readable on the
     * background, background pens as they are, the scheme's two. */
    for (i = 0U; i < OC_TERM_SCHEMES; i++) {
        unsigned int k;
        if (!oc_term_pens_scheme_rgb((oc_term_scheme)i, &t_rgb, &b_rgb)) {
            t_rgb = 0x000000UL;
            b_rgb = 0xAAAAAAUL;
        }
        for (k = 0U; k < 16U; k++) {
            rgb[k] = oc_term_pens_readable_rgb(oc_term_pens_ansi_rgb(k), b_rgb, OC_TERM_CONTRAST_TENTHS);
            rgb[16U + k] = oc_term_pens_ansi_rgb(k);
            exact_fg[k] = (int)k;
            exact_bg[k] = (int)(16U + k);
        }
        rgb[32] = t_rgb;
        rgb[33] = b_rgb;
        CHECK(oc_term_pens_init(&pens, rgb, 34U, 32U, 33U, exact_fg, exact_bg));
        for (k = 0U; k < 16U; k++) {
            c.attr = 0U;
            c.fg = (unsigned char)k;
            c.bg = OC_TERM_COLOUR_DEFAULT;
            oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
            /* Every ANSI colour as text on the scheme's background: its own
             * (adjusted) pen, and readable. */
            CHECK(bg == 33U && fg == k && oc_term_pens_readable(rgb[fg], rgb[bg], OC_TERM_CONTRAST_TENTHS));
            c.fg = OC_TERM_COLOUR_DEFAULT;
            c.bg = (unsigned char)k;
            oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
            CHECK(bg == 16U + k);
        }
        /* Black on cyan and white on blue keep their own colours, also
         * where the scheme's text pens were made lighter or darker. */
        c.attr = 0U;
        c.fg = 0U;
        c.bg = 6U;
        oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
        CHECK(fg == 16U && bg == 22U);
        c.fg = 7U;
        c.bg = 4U;
        oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
        CHECK(fg == 23U && bg == 20U);
        CHECK(all_pairs_readable(&pens));
    }
    CHECK(oc_term_pens_scheme_rgb(OC_TERM_SCHEME_DARK, &t_rgb, &b_rgb) && b_rgb == 0UL &&
        oc_term_pens_readable(t_rgb, b_rgb, OC_TERM_TEXT_CONTRAST_TENTHS));
    CHECK(oc_term_pens_scheme_rgb(OC_TERM_SCHEME_LIGHT, &t_rgb, &b_rgb) && b_rgb == 0xFFFFFFUL);
    CHECK(!oc_term_pens_scheme_rgb(OC_TERM_SCHEME_WORKBENCH, &t_rgb, &b_rgb));
    /* The 1.0.17 deep-screen layout (16 pens and the screen's two). */
    for (i = 0U; i < 16U; i++) {
        rgb[i] = oc_term_pens_ansi_rgb(i);
        exact_fg[i] = (int)i;
    }
    rgb[16] = 0x000000UL;
    rgb[17] = 0xAAAAAAUL;
    CHECK(oc_term_pens_init(&pens, rgb, 18U, 16U, 17U, exact_fg, exact_fg));
    for (i = 0U; i < 16U; i++) CHECK(pens.ansi[i] == i && pens.ansi_bg[i] == i);
    c.attr = 0U;
    c.fg = 7U;
    c.bg = 4U;
    oc_term_pens_cell(&pens, &c, 0, &fg, &bg);
    CHECK(fg == 7U && bg == 4U);
    CHECK(all_pairs_readable(&pens));
    CHECK(!oc_term_pens_init(&pens, rgb, 0U, 0U, 0U, NULL, NULL));
    CHECK(!oc_term_pens_init(&pens, rgb, 18U, 18U, 0U, NULL, NULL));
    CHECK(!oc_term_pens_init(&pens, rgb, OC_TERM_PENS_MAX + 1U, 0U, 0U, NULL, NULL));
}

int main(void)
{
    test_raw();
    test_sequences();
    test_text();
    test_paste();
    test_pens();
    if (failures != 0U) {
        printf("oc_term_input: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_term_input tests passed (%u checks)\n", checks);
    return 0;
}
