#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat_strip.h"

/*
 * The screenshot strip below the composer (oc_chat_strip.h): its height
 * from the font, the slots side by side, the hit test, the fit of a
 * preview, the scaling, and the selection across attach/remove/chat
 * changes. Pinned on purpose: up to four previews fit a 640x256 window
 * with topaz/8; Remove never takes out a picture the user did not mean
 * (the selected one, else the newest); another chat never inherits a
 * selection.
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

static void test_height(void)
{
    CHECK(oc_chat_strip_height(8U) == 22U);
    CHECK(oc_chat_strip_height(0U) == 22U);
    CHECK(oc_chat_strip_height(6U) == OC_CHAT_STRIP_HEIGHT_MIN);
    CHECK(oc_chat_strip_height(13U) == 32U);
    CHECK(oc_chat_strip_height(24U) == OC_CHAT_STRIP_HEIGHT_MAX);
    /* A 256- or 512-line chipset screen: two pixels above the button row. */
    CHECK(oc_chat_strip_height_for(8U, 256UL) == 16U);
    CHECK(oc_chat_strip_height_for(8U, 399UL) == 16U);
    CHECK(oc_chat_strip_height_for(11U, 256UL) == 19U);
    CHECK(oc_chat_strip_height_for(0U, 200UL) == 16U);
    CHECK(oc_chat_strip_height_for(8U, 400UL) == 22U);
    CHECK(oc_chat_strip_height_for(8U, 600UL) == 22U);
    CHECK(oc_chat_strip_height_for(8U, 0UL) == 22U);
    {
        /* Four still fit side by side in the small strip, each framed. */
        oc_chat_strip_layout layout;
        CHECK(oc_chat_strip_place(0L, 0L, 300U, 14U, 4U, &layout) == 1);
        CHECK(layout.slots[0].height == 12U && layout.slots[0].width == 16U);
        CHECK(layout.slots[3].left + (long)layout.slots[3].width < 300L);
    }
}

static void test_place(void)
{
    oc_chat_strip_layout layout;
    unsigned int i;
    /* Nothing attached: the text takes the whole area. */
    CHECK(oc_chat_strip_place(10L, 200L, 300U, 22U, 0U, &layout) == 1);
    CHECK(layout.count == 0U && layout.text.left == 10L && layout.text.width == 300U);
    CHECK(oc_chat_strip_hit(&layout, 12L, 205L) == -1);

    /* Four on a topaz/8 strip of a 640x256 window: 20 x 26 each. */
    CHECK(oc_chat_strip_place(10L, 200L, 300U, 22U, 4U, &layout) == 1);
    CHECK(layout.count == 4U);
    for (i = 0U; i < 4U; i++) {
        CHECK(layout.slots[i].height == 20U && layout.slots[i].width == 26U);
        CHECK(layout.slots[i].top == 201L);
        CHECK(layout.slots[i].left == 11L + (long)(i * 30U));
    }
    /* Side by side, in order, never overlapping; text after them. */
    CHECK(layout.text.left == 11L + 4L * 26L + 3L * 4L + 4L);
    CHECK(layout.text.width == 300U - (unsigned int)(layout.text.left - 10L));
    CHECK(oc_chat_strip_hit(&layout, 11L, 201L) == 0);
    CHECK(oc_chat_strip_hit(&layout, 36L, 220L) == 0);
    CHECK(oc_chat_strip_hit(&layout, 37L, 210L) == -1);  /* the gap */
    CHECK(oc_chat_strip_hit(&layout, 41L, 210L) == 1);
    CHECK(oc_chat_strip_hit(&layout, 101L, 210L) == 3);
    CHECK(oc_chat_strip_hit(&layout, 101L, 221L) == -1); /* below */
    CHECK(oc_chat_strip_hit(&layout, 101L, 200L) == -1); /* the pad */
    CHECK(oc_chat_strip_hit(NULL, 11L, 201L) == -1);

    /* A narrow strip shrinks the slots, then gives up. */
    CHECK(oc_chat_strip_place(0L, 0L, 80U, 22U, 4U, &layout) == 1);
    CHECK(layout.slots[0].width == (80U - 2U - 12U) / 4U);
    CHECK(layout.slots[3].left + (long)layout.slots[3].width <= 80L);
    CHECK(layout.text.width == 0U);
    CHECK(oc_chat_strip_place(0L, 0L, 50U, 22U, 4U, &layout) == 0 && layout.count == 0U);
    CHECK(layout.text.width == 50U);
    CHECK(oc_chat_strip_place(0L, 0L, 300U, 10U, 1U, &layout) == 0);
    CHECK(oc_chat_strip_place(0L, 0L, 300U, 22U, 5U, &layout) == 0);
    CHECK(oc_chat_strip_place(0L, 0L, 300U, 22U, 1U, NULL) == 0);
}

static void test_fit(void)
{
    unsigned int w;
    unsigned int h;
    /* The 160 x 120 review preview in a 24 x 18 frame inside. */
    CHECK(oc_chat_strip_fit(160UL, 120UL, 24U, 18U, &w, &h) == 1 && w == 24U && h == 18U);
    /* A wide window grab keeps its aspect. */
    CHECK(oc_chat_strip_fit(160UL, 40UL, 24U, 18U, &w, &h) == 1 && w == 24U && h == 6U);
    /* A tall one. */
    CHECK(oc_chat_strip_fit(40UL, 120UL, 24U, 18U, &w, &h) == 1 && w == 6U && h == 18U);
    /* Never 0 pixels. */
    CHECK(oc_chat_strip_fit(160UL, 1UL, 24U, 18U, &w, &h) == 1 && w == 24U && h == 1U);
    CHECK(oc_chat_strip_fit(0UL, 120UL, 24U, 18U, &w, &h) == 0 && w == 0U && h == 0U);
    CHECK(oc_chat_strip_fit(160UL, 120UL, 0U, 18U, &w, &h) == 0);
    CHECK(oc_chat_strip_fit(160UL, 120UL, 24U, 18U, NULL, &h) == 0);
}

static void test_scale(void)
{
    unsigned char source[4 * 2 * 3];
    unsigned char out[2 * 1 * 3];
    unsigned char big[160 * 120 * 3];
    unsigned char small[24 * 18 * 3];
    unsigned int i;
    /* 4 x 2 -> 2 x 1: each output pixel the mean of a 2 x 2 block. */
    for (i = 0U; i < sizeof(source); i++) source[i] = 0U;
    source[0] = 10U; source[3] = 20U; source[12] = 30U; source[15] = 40U;   /* red, left block */
    source[7] = 200U; source[10] = 200U; source[19] = 0U; source[22] = 100U; /* green, right */
    CHECK(oc_chat_strip_scale(source, 4U, 2U, out, 2U, 1U) == 1);
    CHECK(out[0] == 25U && out[1] == 0U && out[2] == 0U);
    CHECK(out[3] == 0U && out[4] == 125U && out[5] == 0U);
    /* The real sizes; a flat colour stays exactly that colour. */
    for (i = 0U; i < sizeof(big); i += 3U) {
        big[i] = 0x11U;
        big[i + 1U] = 0x88U;
        big[i + 2U] = 0xeeU;
    }
    memset(small, 0, sizeof(small));
    CHECK(oc_chat_strip_scale(big, 160U, 120U, small, 24U, 18U) == 1);
    for (i = 0U; i < sizeof(small); i += 3U)
        if (small[i] != 0x11U || small[i + 1U] != 0x88U || small[i + 2U] != 0xeeU) break;
    CHECK(i == sizeof(small));
    /* Enlarging repeats pixels. */
    CHECK(oc_chat_strip_scale(out, 2U, 1U, source, 4U, 2U) == 1);
    CHECK(source[0] == 25U && source[3] == 25U && source[6 + 1] == 125U && source[12] == 25U);
    CHECK(oc_chat_strip_scale(NULL, 4U, 2U, out, 2U, 1U) == 0);
    CHECK(oc_chat_strip_scale(source, 0U, 2U, out, 2U, 1U) == 0);
    CHECK(oc_chat_strip_scale(source, 4U, 2U, out, 0U, 1U) == 0);
}

static void test_selection(void)
{
    oc_chat_strip_state state;
    static const unsigned long one[1] = { 5UL };
    static const unsigned long two[2] = { 5UL, 7UL };
    static const unsigned long four[4] = { 5UL, 7UL, 9UL, 11UL };
    static const unsigned long three_mid[3] = { 5UL, 9UL, 11UL };
    static const unsigned long three_end[3] = { 5UL, 7UL, 9UL };
    oc_chat_strip_state_init(&state);
    CHECK(oc_chat_strip_remove_target(&state) == 0UL);
    CHECK(oc_chat_strip_selected_position(&state) == 0U);
    CHECK(oc_chat_strip_update(&state, NULL, 0U, 1) == 0);
    /* Attached one, then a second: appended, nothing selected. */
    CHECK(oc_chat_strip_update(&state, one, 1U, 1) == 1);
    CHECK(oc_chat_strip_remove_target(&state) == 5UL);
    CHECK(oc_chat_strip_update(&state, two, 2U, 1) == 1);
    CHECK(oc_chat_strip_update(&state, two, 2U, 1) == 0);
    /* Without a selection Remove takes the newest. */
    CHECK(oc_chat_strip_remove_target(&state) == 7UL);
    CHECK(oc_chat_strip_update(&state, four, 4U, 1) == 1);
    /* A click selects; again on it changes nothing. */
    CHECK(oc_chat_strip_select(&state, 1) == 1 && state.selected == 7UL);
    CHECK(oc_chat_strip_select(&state, 1) == 0);
    CHECK(oc_chat_strip_selected_position(&state) == 2U);
    CHECK(oc_chat_strip_remove_target(&state) == 7UL);
    CHECK(oc_chat_strip_select(&state, 4) == 0 && oc_chat_strip_select(&state, -1) == 0);
    /* The selected one removed: its successor takes the selection. */
    CHECK(oc_chat_strip_update(&state, three_mid, 3U, 1) == 1);
    CHECK(state.selected == 9UL && oc_chat_strip_selected_position(&state) == 2U);
    /* Another picture removed: the selection stays on its picture. */
    CHECK(oc_chat_strip_update(&state, one, 1U, 1) == 1);
    CHECK(state.selected == 5UL);
    CHECK(oc_chat_strip_update(&state, four, 4U, 1) == 1);
    CHECK(oc_chat_strip_select(&state, 3) == 1);
    /* The last one removed: the one before it. */
    CHECK(oc_chat_strip_update(&state, three_end, 3U, 1) == 1 && state.selected == 9UL);
    /* Another chat: no selection crosses over. */
    CHECK(oc_chat_strip_update(&state, three_end, 3U, 0) == 1 && state.selected == 0UL);
    CHECK(oc_chat_strip_remove_target(&state) == 9UL);
    CHECK(oc_chat_strip_select(&state, 0) == 1);
    /* Everything sent: nothing left to select. */
    CHECK(oc_chat_strip_update(&state, NULL, 0U, 1) == 1 && state.selected == 0UL);
    CHECK(state.count == 0U && oc_chat_strip_remove_target(&state) == 0UL);
    CHECK(oc_chat_strip_update(NULL, one, 1U, 1) == 0);
}

/* A file's page fits its frame for every slot the strip makes (0.9.35). */
static void test_page(void)
{
    oc_chat_strip_box page;
    unsigned int fold;
    unsigned int w;
    unsigned int h;
    CHECK(!oc_chat_strip_page(4U, 20U, &page, &fold) && fold == 0U);
    CHECK(!oc_chat_strip_page(20U, 5U, &page, &fold));
    CHECK(oc_chat_strip_page(26U, 18U, &page, &fold));
    CHECK(page.height == 16U && page.width == 12U && page.left == 7L && page.top == 1L && fold == 4U);
    for (w = 5U; w <= 60U; w++)
        for (h = 6U; h <= 40U; h++) {
            CHECK(oc_chat_strip_page(w, h, &page, &fold));
            CHECK(page.left >= 0L && page.top >= 0L &&
                page.left + (long)page.width <= (long)w && page.top + (long)page.height <= (long)h);
            CHECK(fold >= 2U && fold < page.width && fold < page.height);
        }
}

int main(void)
{
    test_page();
    test_height();
    test_place();
    test_fit();
    test_scale();
    test_selection();
    if (failures != 0U) {
        printf("oc_chat_strip: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_chat_strip tests passed (%u checks)\n", checks);
    return 0;
}
