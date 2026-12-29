/*
 * The attachment row's pixel icons and hover hints (0.9.40, larger icons
 * since 1.0.16):
 *   - the art: four distinct 30 x 12 icons (1.0.17: the terminal) in exactly the four Workbench
 *     colours, each with an outline, a pressed state that differs in every
 *     pixel (the complement) and maps back again, larger than the 18 x 10
 *     of 0.9.40 and using the width of the art;
 *   - the image height: the art row for row on hires PAL/NTSC (tall
 *     pixels, a 16-pixel row), rows repeated on square pixels as far as
 *     the row has room, never taller than the row allows;
 *   - the planar data an Intuition Image needs, for the Workbench pens
 *     0..3 (two planes) and for pens of a deeper or RTG screen, at every
 *     height;
 *   - the hover hint: shown on a button, the kept status back when the
 *     pointer leaves, a real status in between wins and is not hidden
 *     again by the same hint; the texts per button and state.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_hint.h"
#include "openclaw/oc_chat_icons.h"
#include "openclaw/oc_text_ids.h"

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

static void test_art(void)
{
    unsigned int icon;
    unsigned int other;
    for (icon = 0U; icon < OC_CHAT_ICONS; icon++) {
        unsigned int used[OC_CHAT_ICON_COLOURS];
        unsigned int x;
        unsigned int y;
        int pressed_differs;
        memset(used, 0, sizeof(used));
        pressed_differs = 1;
        for (y = 0U; y < OC_CHAT_ICON_HEIGHT; y++) {
            for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++) {
                unsigned int c;
                unsigned int p;
                c = oc_chat_icon_colour((oc_chat_icon)icon, 0, x, y);
                p = oc_chat_icon_colour((oc_chat_icon)icon, 1, x, y);
                CHECK(c < OC_CHAT_ICON_COLOURS);
                used[c]++;
                if (c == p) pressed_differs = 0;
                /* The complement: grey <-> blue, black <-> white. */
                CHECK(p == 3U - c);
            }
        }
        CHECK(pressed_differs);
        /* Larger than 0.9.40's 18 x 10: the art reaches past column 24 and
         * row 10, and its outline is in the first and the last row. */
        {
            unsigned int right;
            unsigned int top_ink;
            unsigned int bottom_ink;
            right = 0U;
            top_ink = 0U;
            bottom_ink = 0U;
            for (y = 0U; y < OC_CHAT_ICON_HEIGHT; y++)
                for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++)
                    if (oc_chat_icon_colour((oc_chat_icon)icon, 0, x, y) != OC_CHAT_ICON_BACKGROUND) {
                        if (x > right) right = x;
                        if (y == 0U) top_ink++;
                        if (y == OC_CHAT_ICON_HEIGHT - 1U) bottom_ink++;
                    }
            CHECK(right >= 25U);
            CHECK(top_ink >= 8U);
            CHECK(bottom_ink >= 14U);
        }
        /* Every icon has a black outline, white highlights and blue. */
        CHECK(used[OC_CHAT_ICON_SHADOW] >= 40U);
        CHECK(used[OC_CHAT_ICON_SHINE] >= 16U);
        CHECK(used[OC_CHAT_ICON_FILL] >= 16U);
        CHECK(used[OC_CHAT_ICON_BACKGROUND] >= 20U);
        /* Outside the art: background (released), blue (pressed). */
        CHECK(oc_chat_icon_colour((oc_chat_icon)icon, 0, OC_CHAT_ICON_WIDTH, 0U) ==
            OC_CHAT_ICON_BACKGROUND);
        CHECK(oc_chat_icon_colour((oc_chat_icon)icon, 1, 0U, OC_CHAT_ICON_HEIGHT) ==
            OC_CHAT_ICON_FILL);
        /* Distinct from the other icons. */
        for (other = icon + 1U; other < OC_CHAT_ICONS; other++) {
            unsigned int differ;
            differ = 0U;
            for (y = 0U; y < OC_CHAT_ICON_HEIGHT; y++)
                for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++)
                    if (oc_chat_icon_colour((oc_chat_icon)icon, 0, x, y) !=
                        oc_chat_icon_colour((oc_chat_icon)other, 0, x, y))
                        differ++;
            CHECK(differ >= 80U);
        }
    }
    /* Landmarks: the camera's lens glint and flash window, the trash
     * can's handle, the folded corner of the front page. */
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_CAMERA, 0, 10U, 5U) == OC_CHAT_ICON_SHINE);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_CAMERA, 0, 14U, 6U) == OC_CHAT_ICON_FILL);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_CAMERA, 0, 24U, 6U) == OC_CHAT_ICON_SHINE);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_TRASH, 0, 11U, 0U) == OC_CHAT_ICON_SHADOW);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_TRASH, 0, 14U, 1U) == OC_CHAT_ICON_BACKGROUND);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_FILES, 0, 22U, 5U) == OC_CHAT_ICON_SHINE);
    CHECK(oc_chat_icon_colour(OC_CHAT_ICON_FILES, 0, 27U, 11U) == OC_CHAT_ICON_BACKGROUND);
    CHECK(oc_chat_icon_colour((oc_chat_icon)7, 0, 1U, 1U) == OC_CHAT_ICON_BACKGROUND);
}

static void test_depth(void)
{
    unsigned long workbench[4] = { 0UL, 1UL, 2UL, 3UL };
    unsigned long deep[4] = { 0UL, 1UL, 2UL, 200UL };
    unsigned long mid[4] = { 4UL, 1UL, 2UL, 7UL };
    unsigned long bad[4] = { 0UL, 1UL, 256UL, 3UL };
    unsigned long mono[4] = { 0UL, 1UL, 1UL, 0UL };
    CHECK(oc_chat_icon_depth(workbench) == 2U);
    CHECK(oc_chat_icon_depth(mid) == 3U);
    CHECK(oc_chat_icon_depth(deep) == 8U);
    CHECK(oc_chat_icon_depth(mono) == 1U);
    CHECK(oc_chat_icon_depth(bad) == 0U);
    CHECK(oc_chat_icon_depth(NULL) == 0U);
    CHECK(oc_chat_icon_words(2U, OC_CHAT_ICON_HEIGHT) == 2U * 12U * 2U);
    CHECK(oc_chat_icon_words(8U, 18U) == 8U * 18U * 2U);
    CHECK(OC_CHAT_ICON_ROW_WORDS == 2U);
    CHECK(OC_CHAT_ICON_WIDTH == 30U && OC_CHAT_ICON_HEIGHT == 12U);
    /* The button is a wide rectangle around the icon. */
    CHECK(OC_CHAT_ICON_BUTTON_WIDTH >= OC_CHAT_ICON_WIDTH + 10U);
}

static void test_height(void)
{
    unsigned int y;
    /* Hires PAL 640 x 256 (pixels twice as tall as wide, 22 x 44 ticks)
     * and its 16-pixel row: the art row for row, the row is not made
     * taller (12 + the frame's 4 = 16). */
    CHECK(oc_chat_icon_height_for(22UL, 44UL, 640UL, 256UL, 16U) == 12U);
    CHECK(OC_CHAT_ICON_HEIGHT + OC_CHAT_ICON_FRAME_ROWS <= 16U);
    /* Hires NTSC 640 x 200 likewise. */
    CHECK(oc_chat_icon_height_for(22UL, 44UL, 640UL, 200UL, 16U) == 12U);
    /* Unknown ticks: judged from the size. */
    CHECK(oc_chat_icon_height_for(0UL, 0UL, 640UL, 256UL, 16U) == 12U);
    CHECK(oc_chat_icon_height_for(0UL, 0UL, 800UL, 600UL, 22U) == 18U);
    /* RTG 800 x 600 (square pixels) and its 22-pixel row: as tall as the
     * row has room for, 18 (24 wanted). */
    CHECK(oc_chat_icon_height_for(22UL, 22UL, 800UL, 600UL, 22U) == 18U);
    /* A tall row (larger font): the full 24 rows, never more. */
    CHECK(oc_chat_icon_height_for(22UL, 22UL, 1024UL, 768UL, 30U) == 24U);
    /* Pixels four times as tall as wide: never fewer rows than the art;
     * pixels wider than tall: never more than twice the art. */
    CHECK(oc_chat_icon_height_for(11UL, 44UL, 1024UL, 768UL, 40U) == 12U);
    CHECK(oc_chat_icon_height_for(88UL, 11UL, 1024UL, 768UL, 40U) == 24U);
    /* Hires interlace PAL 640 x 512 (22 x 22). */
    CHECK(oc_chat_icon_height_for(22UL, 22UL, 640UL, 512UL, 22U) == 18U);
    /* A row too small for even the art: the art as it is. */
    CHECK(oc_chat_icon_height_for(22UL, 22UL, 800UL, 600UL, 10U) == 12U);
    CHECK(oc_chat_icon_height_for(22UL, 22UL, 800UL, 600UL, 0U) == 12U);
    /* Rows repeated evenly: 18 rows show every art row, in order, each
     * once or twice. */
    {
        unsigned int seen[OC_CHAT_ICON_HEIGHT];
        unsigned int last;
        memset(seen, 0, sizeof(seen));
        last = 0U;
        for (y = 0U; y < 18U; y++) {
            unsigned int row;
            row = oc_chat_icon_art_row(y, 18U);
            CHECK(row < OC_CHAT_ICON_HEIGHT);
            CHECK(row >= last);
            last = row;
            seen[row]++;
        }
        for (y = 0U; y < OC_CHAT_ICON_HEIGHT; y++) CHECK(seen[y] == 1U || seen[y] == 2U);
        CHECK(oc_chat_icon_art_row(0U, 18U) == 0U);
        CHECK(oc_chat_icon_art_row(17U, 18U) == OC_CHAT_ICON_HEIGHT - 1U);
    }
    for (y = 0U; y < OC_CHAT_ICON_HEIGHT; y++) CHECK(oc_chat_icon_art_row(y, 12U) == y);
    for (y = 0U; y < 24U; y++) CHECK(oc_chat_icon_art_row(y, 24U) == y / 2U);
    CHECK(oc_chat_icon_art_row(99U, 12U) == OC_CHAT_ICON_HEIGHT - 1U);
}

static void test_planar(void)
{
    static const unsigned int heights[3] = { 12U, 18U, 24U };
    unsigned long workbench[4] = { 0UL, 1UL, 2UL, 3UL };
    unsigned long rtg[4] = { 0UL, 1UL, 2UL, 129UL };
    unsigned short words[8U * OC_CHAT_ICON_MAX_HEIGHT * OC_CHAT_ICON_ROW_WORDS];
    unsigned int icon;
    unsigned int h;
    for (h = 0U; h < 3U; h++) {
        unsigned int height;
        height = heights[h];
        for (icon = 0U; icon < OC_CHAT_ICONS; icon++) {
            int pressed;
            for (pressed = 0; pressed < 2; pressed++) {
                unsigned int x;
                unsigned int y;
                int same;
                int clear;
                CHECK(oc_chat_icon_planar((oc_chat_icon)icon, pressed, workbench, 2U, height, words,
                    sizeof(words) / sizeof(words[0])));
                same = 1;
                clear = 1;
                for (y = 0U; y < height; y++) {
                    for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++)
                        if (oc_chat_icon_planar_pen(words, 2U, height, x, y) !=
                            workbench[oc_chat_icon_colour((oc_chat_icon)icon, pressed, x,
                                oc_chat_icon_art_row(y, height))])
                            same = 0;
                    /* The padding bits right of pixel 29 stay clear. */
                    if ((words[y * 2U + 1U] & 0x0003U) != 0U ||
                        (words[height * 2U + y * 2U + 1U] & 0x0003U) != 0U)
                        clear = 0;
                }
                CHECK(same);
                CHECK(clear);
                CHECK(oc_chat_icon_planar((oc_chat_icon)icon, pressed, rtg, 8U, height, words,
                    sizeof(words) / sizeof(words[0])));
                same = 1;
                for (y = 0U; y < height; y++)
                    for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++)
                        if (oc_chat_icon_planar_pen(words, 8U, height, x, y) !=
                            rtg[oc_chat_icon_colour((oc_chat_icon)icon, pressed, x,
                                oc_chat_icon_art_row(y, height))])
                            same = 0;
                CHECK(same);
            }
        }
    }
    /* The camera's top row, planar by hand: pixels 11..18 black (pen 1)
     * in plane 0, nothing in plane 1. */
    CHECK(oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 12U, words, 48U));
    CHECK(words[0] == 0x001FU);
    CHECK(words[1] == 0xE000U);
    CHECK(words[12U * OC_CHAT_ICON_ROW_WORDS] == 0U);
    /* Refused: too small, too shallow for the pens, no depth, a height
     * out of range. */
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 12U, words, 47U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 18U, words, 71U));
    CHECK(oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 18U, words, 72U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, rtg, 2U, 12U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 0U, 12U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 9U, 12U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 11U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, workbench, 2U, 25U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICONS, 0, workbench, 2U, 12U, words, 384U));
    CHECK(!oc_chat_icon_planar(OC_CHAT_ICON_CAMERA, 0, NULL, 2U, 12U, words, 384U));
    CHECK(oc_chat_icon_planar_pen(words, 2U, 12U, 30U, 0U) == 0UL);
    CHECK(oc_chat_icon_planar_pen(words, 2U, 12U, 0U, 12U) == 0UL);
}

static void boxes_for(oc_chat_hint_box boxes[OC_CHAT_HINT_TARGETS])
{
    memset(boxes, 0, sizeof(boxes[0]) * OC_CHAT_HINT_TARGETS);
    boxes[OC_CHAT_HINT_SHOT].present = 1;
    boxes[OC_CHAT_HINT_SHOT].left = 300L;
    boxes[OC_CHAT_HINT_SHOT].top = 200L;
    boxes[OC_CHAT_HINT_SHOT].width = 26L;
    boxes[OC_CHAT_HINT_SHOT].height = 14L;
    boxes[OC_CHAT_HINT_FILE] = boxes[OC_CHAT_HINT_SHOT];
    boxes[OC_CHAT_HINT_FILE].left = 326L;
    boxes[OC_CHAT_HINT_REMOVE] = boxes[OC_CHAT_HINT_SHOT];
    boxes[OC_CHAT_HINT_REMOVE].left = 600L;
}

static void test_hint_targets(void)
{
    oc_chat_hint_box boxes[OC_CHAT_HINT_TARGETS];
    boxes_for(boxes);
    CHECK(oc_chat_hint_target_at(boxes, 300L, 200L) == OC_CHAT_HINT_SHOT);
    CHECK(oc_chat_hint_target_at(boxes, 325L, 213L) == OC_CHAT_HINT_SHOT);
    CHECK(oc_chat_hint_target_at(boxes, 326L, 213L) == OC_CHAT_HINT_FILE);
    CHECK(oc_chat_hint_target_at(boxes, 351L, 205L) == OC_CHAT_HINT_FILE);
    CHECK(oc_chat_hint_target_at(boxes, 352L, 205L) == OC_CHAT_HINT_NONE);
    CHECK(oc_chat_hint_target_at(boxes, 610L, 205L) == OC_CHAT_HINT_REMOVE);
    CHECK(oc_chat_hint_target_at(boxes, 610L, 214L) == OC_CHAT_HINT_NONE);
    CHECK(oc_chat_hint_target_at(boxes, 299L, 205L) == OC_CHAT_HINT_NONE);
    boxes[OC_CHAT_HINT_REMOVE].present = 0;
    CHECK(oc_chat_hint_target_at(boxes, 610L, 205L) == OC_CHAT_HINT_NONE);
    boxes[OC_CHAT_HINT_SHOT].width = 0L;
    CHECK(oc_chat_hint_target_at(boxes, 305L, 205L) == OC_CHAT_HINT_NONE);
    CHECK(oc_chat_hint_target_at(NULL, 305L, 205L) == OC_CHAT_HINT_NONE);
}

static void test_hint_flow(void)
{
    oc_chat_hint hint;
    oc_chat_hint_init(&hint);
    /* Moving about outside the buttons draws nothing. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_NONE) == OC_CHAT_HINT_KEEP);
    /* Onto the camera: its hint; resting there: nothing more. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_SHOT) == OC_CHAT_HINT_SHOW);
    CHECK(hint.shown);
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_SHOT) == OC_CHAT_HINT_KEEP);
    /* Straight to the next button: its hint. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_FILE) == OC_CHAT_HINT_SHOW);
    /* Off the buttons: the kept status again. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_NONE) == OC_CHAT_HINT_RESTORE);
    CHECK(!hint.shown);
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_NONE) == OC_CHAT_HINT_KEEP);
    /* A status arrives while the hint is drawn: it wins, and leaving the
     * button then does not draw anything (the status is already there). */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_REMOVE) == OC_CHAT_HINT_SHOW);
    oc_chat_hint_status_drawn(&hint);
    CHECK(!hint.shown);
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_REMOVE) == OC_CHAT_HINT_KEEP);
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_NONE) == OC_CHAT_HINT_KEEP);
    /* Back onto it later: the hint again. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_REMOVE) == OC_CHAT_HINT_SHOW);
    /* The window loses the pointer: restore once. */
    CHECK(oc_chat_hint_leave(&hint) == OC_CHAT_HINT_RESTORE);
    CHECK(oc_chat_hint_leave(&hint) == OC_CHAT_HINT_KEEP);
    CHECK(hint.hovering == OC_CHAT_HINT_NONE);
    /* After a leave the same button shows its hint again. */
    CHECK(oc_chat_hint_pointer(&hint, OC_CHAT_HINT_REMOVE) == OC_CHAT_HINT_SHOW);
    /* Nonsense targets count as none. */
    CHECK(oc_chat_hint_pointer(&hint, (oc_chat_hint_target)9) == OC_CHAT_HINT_RESTORE);
    CHECK(oc_chat_hint_pointer(NULL, OC_CHAT_HINT_SHOT) == OC_CHAT_HINT_KEEP);
    CHECK(oc_chat_hint_leave(NULL) == OC_CHAT_HINT_KEEP);
}

static void test_hint_texts(void)
{
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_SHOT, 0, 0) == MSG_ATTACH_HINT_SHOT);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_FILE, 0, 0) == MSG_ATTACH_HINT_FILE);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_FILE, 1, 1) == MSG_ATTACH_HINT_FILE_DROP);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_REMOVE, 1, 0) == MSG_ATTACH_HINT_REMOVE);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_REMOVE, 0, 1) == MSG_ATTACH_HINT_REMOVE_NONE);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_NONE, 1, 1) == 0UL);
    /* 1.0.17: the Gateway terminal. */
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_TERMINAL, 0, 0) == MSG_ATTACH_HINT_TERMINAL);
    CHECK(oc_chat_hint_text(OC_CHAT_HINT_TERMINAL, 1, 1) == MSG_ATTACH_HINT_TERMINAL);
}

static void test_label_keys(void)
{
    char key[2];
    oc_chat_icon_label_key("Sc_reenshot", key);
    CHECK(strcmp(key, "r") == 0);
    oc_chat_icon_label_key("_Terminal", key);
    CHECK(strcmp(key, "t") == 0);
    oc_chat_icon_label_key("Fi_le...", key);
    CHECK(strcmp(key, "l") == 0);
    oc_chat_icon_label_key("Da_tei...", key);
    CHECK(strcmp(key, "t") == 0);
    oc_chat_icon_label_key("_Entfernen", key);
    CHECK(strcmp(key, "e") == 0);
    oc_chat_icon_label_key("Remove", key);
    CHECK(key[0] == '\0' && key[1] == '\0');
    oc_chat_icon_label_key("End_", key);
    CHECK(key[0] == '\0');
    oc_chat_icon_label_key(NULL, key);
    CHECK(key[0] == '\0');
}

int main(void)
{
    test_label_keys();
    test_art();
    test_depth();
    test_height();
    test_planar();
    test_hint_targets();
    test_hint_flow();
    test_hint_texts();
    if (failures != 0U) {
        printf("oc_chat_icons: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_chat_icons tests passed (%u checks)\n", checks);
    return 0;
}
