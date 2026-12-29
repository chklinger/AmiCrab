#include <stdio.h>
#include <string.h>

#include "openclaw/oc_screen_mode.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static oc_screen_mode mode_of(unsigned long id, unsigned long width,
    unsigned long height, unsigned int depth)
{
    oc_screen_mode mode;
    oc_screen_mode_clear(&mode);
    mode.set = 1;
    mode.display_id = id;
    mode.width = width;
    mode.height = height;
    mode.depth = depth;
    return mode;
}

static void test_parse_format(void)
{
    oc_screen_mode mode;
    char text[OC_SCREEN_MODE_TEXT_CAPACITY];
    char small[8];

    expect_true(oc_screen_mode_parse("0x50031004,800,600,8", &mode) && mode.set &&
        mode.display_id == 0x50031004UL && mode.width == 800UL &&
        mode.height == 600UL && mode.depth == 8U, "RTG 800x600 mode parses");
    expect_true(oc_screen_mode_parse("0X00029004,640,512,4", &mode) &&
        mode.display_id == 0x00029004UL, "upper-case prefix parses");
    expect_true(oc_screen_mode_parse("0xabcdef01,1024,768,24", &mode) &&
        mode.display_id == 0xABCDEF01UL, "lower-case hex parses");
    expect_true(oc_screen_mode_format(&mode, text, sizeof(text)) &&
        strcmp(text, "0xABCDEF01,1024,768,24") == 0, "format is canonical");
    mode = mode_of(0x00000000UL, 640UL, 200UL, 2U);
    expect_true(oc_screen_mode_format(&mode, text, sizeof(text)) &&
        strcmp(text, "0x00000000,640,200,2") == 0, "zero ID keeps 8 digits");
    expect_true(oc_screen_mode_parse(text, &mode) && mode.display_id == 0UL,
        "LORES_KEY-like zero ID is a legal stored mode");
    expect_true(!oc_screen_mode_format(&mode, small, sizeof(small)) && small[0] == '\0',
        "format refuses a too-small buffer");

    /* Every malformed shape leaves no mode behind. */
    expect_true(!oc_screen_mode_parse("", &mode) && !mode.set, "empty fails");
    expect_true(!oc_screen_mode_parse(NULL, &mode) && !mode.set, "NULL fails");
    expect_true(!oc_screen_mode_parse("50031004,800,600,8", &mode), "missing 0x fails");
    expect_true(!oc_screen_mode_parse("0x5003104,800,600,8", &mode), "7 hex digits fail");
    expect_true(!oc_screen_mode_parse("0x500310040,800,600,8", &mode), "9 hex digits fail");
    expect_true(!oc_screen_mode_parse("0x5003100G,800,600,8", &mode), "non-hex fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,600", &mode), "missing depth fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,600,8,1", &mode), "extra field fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,600,8 ", &mode), "trailing space fails");
    expect_true(!oc_screen_mode_parse("0x50031004,-800,600,8", &mode), "negative fails");
    expect_true(!oc_screen_mode_parse("0x50031004,,600,8", &mode), "empty field fails");
    expect_true(!oc_screen_mode_parse("0x50031004,100000,600,8", &mode), "6 digits fail");
    expect_true(!oc_screen_mode_parse("0xFFFFFFFF,800,600,8", &mode), "INVALID_ID fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,600,1", &mode), "1 bitplane fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,600,33", &mode), "depth 33 fails");
    expect_true(!oc_screen_mode_parse("0x50031004,319,600,8", &mode), "width 319 fails");
    expect_true(!oc_screen_mode_parse("0x50031004,800,199,8", &mode), "height 199 fails");
    expect_true(!oc_screen_mode_parse("0x50031004,16385,600,8", &mode), "width 16385 fails");
    expect_true(oc_screen_mode_parse("0x50031004,16384,16384,32", &mode),
        "largest plausible mode parses");
    expect_true(oc_screen_mode_format(&mode, text, sizeof(text)) &&
        strlen(text) + 1U == OC_SCREEN_MODE_TEXT_CAPACITY - 6U,
        "largest text fits the capacity");
}

static void test_kind(void)
{
    int custom;
    custom = 7;
    expect_true(oc_screen_kind_parse("WORKBENCH", &custom) && custom == 0, "WORKBENCH");
    expect_true(oc_screen_kind_parse("CUSTOM", &custom) && custom == 1, "CUSTOM");
    custom = 7;
    expect_true(!oc_screen_kind_parse("custom", &custom) && custom == 7,
        "kind is case-sensitive and unchanged on failure");
    expect_true(!oc_screen_kind_parse("", &custom) && !oc_screen_kind_parse(NULL, &custom),
        "empty kind fails");
    expect_true(strcmp(oc_screen_kind_text(0), "WORKBENCH") == 0 &&
        strcmp(oc_screen_kind_text(1), "CUSTOM") == 0, "kind text");
}

static void test_check(void)
{
    oc_screen_mode mode;
    oc_screen_caps caps;

    memset(&caps, 0, sizeof(caps));
    caps.available = 1;
    caps.min_width = 320UL;
    caps.min_height = 200UL;
    caps.max_width = 1600UL;
    caps.max_height = 1200UL;
    caps.max_depth = 8U;
    mode = mode_of(0x50031004UL, 800UL, 600UL, 8U);
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_OK, "fitting mode is OK");
    expect_true(oc_screen_mode_check(NULL, &caps) == OC_SCREEN_NOT_SET, "no mode");
    oc_screen_mode_clear(&mode);
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_NOT_SET, "cleared mode");
    mode = mode_of(0x50031004UL, 800UL, 600UL, 1U);
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_INVALID, "implausible mode");
    mode = mode_of(0x50031004UL, 800UL, 600UL, 8U);
    caps.available = 0;
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_UNAVAILABLE,
        "missing monitor driver means unavailable");
    expect_true(oc_screen_mode_check(&mode, NULL) == OC_SCREEN_UNAVAILABLE,
        "no capabilities means unavailable");
    caps.available = 1;
    mode.depth = 16U;
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_TOO_DEEP, "too deep");
    mode.depth = 8U;
    mode.width = 2048UL;
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_BAD_SIZE, "too wide");
    mode.width = 800UL;
    caps.min_height = 640UL;
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_BAD_SIZE, "too low");
    /* graphics.library may leave limits zero: they do not refuse anything. */
    memset(&caps, 0, sizeof(caps));
    caps.available = 1;
    expect_true(oc_screen_mode_check(&mode, &caps) == OC_SCREEN_OK,
        "unreported limits do not refuse a plausible mode");
}

static void test_texts(void)
{
    char text[OC_SCREEN_MESSAGE_CAPACITY];
    char tiny[10];
    oc_screen_mode mode;
    oc_screen_result result;

    for (result = OC_SCREEN_NOT_SET; result <= OC_SCREEN_WINDOW_FAILED;
            result = (oc_screen_result)((int)result + 1)) {
        oc_screen_fallback_text(result, 0L, text, sizeof(text));
        expect_true(strncmp(text, "Own screen: ", 12U) == 0 &&
            strstr(text, "Using Workbench") != NULL &&
            strstr(text, "Settings > Chat") != NULL &&
            strlen(text) < sizeof(text) - 1U,
            "every fallback names the reason, the Workbench and the fix");
    }
    oc_screen_fallback_text(OC_SCREEN_UNAVAILABLE, 0L, text, sizeof(text));
    expect_true(strstr(text, "not available") != NULL, "unavailable reason");
    oc_screen_fallback_text(OC_SCREEN_OPEN_FAILED, 4L, text, sizeof(text));
    expect_true(strstr(text, "memory") != NULL, "chip memory open error");
    oc_screen_fallback_text(OC_SCREEN_OPEN_FAILED, 6L, text, sizeof(text));
    expect_true(strstr(text, "could not be opened") != NULL, "other open error");
    oc_screen_fallback_text(OC_SCREEN_WINDOW_FAILED, 0L, text, sizeof(text));
    expect_true(strstr(text, "chat window") != NULL, "window failure reason");
    oc_screen_fallback_text(OC_SCREEN_WINDOW_FAILED, 0L, tiny, sizeof(tiny));
    expect_true(strlen(tiny) == sizeof(tiny) - 1U, "fallback text is bounded");

    mode = mode_of(0x50031004UL, 800UL, 600UL, 8U);
    oc_screen_mode_describe(&mode, "UAEGFX: 800x600 8bit", text, sizeof(text));
    expect_true(strcmp(text, "800 x 600, 8 bit (UAEGFX: 800x600 8bit)") == 0,
        "mode summary with name");
    oc_screen_mode_describe(&mode, "", text, sizeof(text));
    expect_true(strcmp(text, "800 x 600, 8 bit") == 0, "mode summary without name");
    oc_screen_mode_clear(&mode);
    oc_screen_mode_describe(&mode, "x", text, sizeof(text));
    expect_true(strcmp(text, "No mode chosen") == 0, "no mode summary");
    mode = mode_of(0x50031004UL, 800UL, 600UL, 8U);
    oc_screen_mode_describe(&mode, "a long monitor name", tiny, sizeof(tiny));
    expect_true(strlen(tiny) == sizeof(tiny) - 1U, "summary is bounded");
}

static void test_window_box(void)
{
    long left;
    long top;
    unsigned long width;
    unsigned long height;
    /* 800x600 with a 10-line bar: the window starts below the title bar. */
    expect_true(oc_screen_window_box(800UL, 600UL, 10UL, &left, &top, &width, &height) &&
        left == 0L && top == 11L && width == 800UL && height == 589UL,
        "800x600 own screen window fills everything below the title bar");
    expect_true(oc_screen_window_box(640UL, 200UL, 10UL, &left, &top, &width, &height) &&
        top == 11L && height == 189UL, "NTSC hires still fits");
    expect_true(!oc_screen_window_box(319UL, 600UL, 10UL, &left, &top, &width, &height),
        "too narrow for the chat window");
    expect_true(!oc_screen_window_box(800UL, 11UL, 10UL, &left, &top, &width, &height),
        "no room below the bar");
    expect_true(!oc_screen_window_box(800UL, 150UL, 10UL, &left, &top, &width, &height),
        "too little room below the bar");
    expect_true(!oc_screen_window_box(800UL, 600UL, 10UL, NULL, &top, &width, &height),
        "NULL output refused");
}

/* #63: the settings window's seven tabs on a 640-pixel screen. */
static void test_tab_row(void)
{
    /* "Connection" ... "About" in topaz 8 (8 pixels a character) and in a
     * wider screen font (11). */
    static const unsigned long topaz[7] = { 80UL, 64UL, 40UL, 32UL, 56UL, 64UL, 40UL };
    static const unsigned long wide[7] = { 110UL, 88UL, 55UL, 44UL, 77UL, 88UL, 55UL };
    unsigned long min_width;
    min_width = 0UL;
    /* The screen font fits: its row as before (16 + titles + 22 each). */
    expect_true(oc_screen_tab_row(topaz, topaz, 7U, 640UL, &min_width) == 0 && min_width == 546UL,
        "topaz row fits PAL hires");
    expect_true(oc_screen_tab_row(wide, topaz, 7U, 800UL, &min_width) == 0 && min_width == 687UL,
        "wide font fits an 800-pixel screen");
    /* A wider screen font on 640 pixels: the row (687) would be cut to
     * 616 and lose its last tab; the titles take topaz 8 instead. */
    expect_true(oc_screen_tab_row(wide, topaz, 7U, 640UL, &min_width) == 1 && min_width == 546UL,
        "wide font on PAL falls back to topaz");
    /* Even topaz too wide: still the narrower font, at most the room. */
    expect_true(oc_screen_tab_row(wide, topaz, 7U, 512UL, &min_width) == 1 && min_width == 488UL,
        "narrow screen: topaz, cut to the room");
    /* No narrower fallback (or none at all): the room. */
    expect_true(oc_screen_tab_row(topaz, topaz, 7U, 512UL, &min_width) == 0 && min_width == 488UL,
        "same font is no fallback");
    expect_true(oc_screen_tab_row(wide, NULL, 7U, 640UL, &min_width) == 0 && min_width == 616UL,
        "no fallback font");
    expect_true(oc_screen_tab_row(NULL, topaz, 7U, 640UL, &min_width) == 0 && min_width == 616UL,
        "no widths");
    expect_true(oc_screen_tab_row(wide, topaz, 7U, 20UL, &min_width) == 1 && min_width == 0UL,
        "no room at all");
    expect_true(oc_screen_tab_row(topaz, topaz, 7U, 640UL, NULL) == 0, "NULL output refused");
}

/* #63: the whole settings window, both directions, on PAL 640 x 256. */
static void test_prefs_font(void)
{
    /* German proof in topaz 8: 550 x 254 fits, no fallback. */
    expect_true(oc_screen_prefs_font(640UL, 256UL, 550UL, 254UL, 550UL, 254UL) == 0,
        "fitting screen font kept");
    expect_true(oc_screen_prefs_font(640UL, 256UL, 640UL, 256UL, 500UL, 200UL) == 0,
        "exactly the screen kept");
    /* A taller font: one line more than PAL has. */
    expect_true(oc_screen_prefs_font(640UL, 256UL, 560UL, 290UL, 550UL, 254UL) == 1,
        "taller font falls back");
    /* A wider font: wider than 640, height fits. */
    expect_true(oc_screen_prefs_font(640UL, 256UL, 700UL, 250UL, 550UL, 240UL) == 1,
        "wider font falls back");
    /* Even topaz too big, but less so: still the fallback. */
    expect_true(oc_screen_prefs_font(640UL, 200UL, 700UL, 300UL, 600UL, 254UL) == 1,
        "less overflow falls back");
    /* topaz no better (a screen font as small as topaz): kept. */
    expect_true(oc_screen_prefs_font(640UL, 200UL, 550UL, 254UL, 550UL, 254UL) == 0,
        "no better fallback kept");
    expect_true(oc_screen_prefs_font(640UL, 200UL, 550UL, 254UL, 560UL, 260UL) == 0,
        "worse fallback kept");
    /* Fallback not measured. */
    expect_true(oc_screen_prefs_font(640UL, 256UL, 700UL, 300UL, 0UL, 0UL) == 0,
        "unmeasured fallback kept");
}

/* 1.0.22 #63: screen font, topaz 8, topaz 8 compact, with the real 3.2
 * bottom border (10 lines) the AmigaOS PAL proofs measured. */
static void test_prefs_layout(void)
{
    unsigned long w[OC_SCREEN_PREFS_LAYOUTS];
    unsigned long h[OC_SCREEN_PREFS_LAYOUTS];
    /* topaz 8 screen font: the screen font fits. */
    w[0] = 558UL; h[0] = 254UL; w[1] = 558UL; h[1] = 254UL; w[2] = 558UL; h[2] = 239UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_SCREEN,
        "layout: fitting screen font");
    /* topaz 11: the screen font is too tall, topaz 8 fits exactly. */
    w[0] = 558UL; h[0] = 301UL; w[1] = 558UL; h[1] = 256UL; w[2] = 558UL; h[2] = 241UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_TOPAZ,
        "layout: topaz 8 fits exactly");
    /* Helvetica 15 / Times 18 title bars: topaz 8 passes 256 by 4 / 7
     * lines, the compact row fits. */
    w[0] = 544UL; h[0] = 365UL; w[1] = 558UL; h[1] = 260UL; w[2] = 558UL; h[2] = 245UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_COMPACT,
        "layout: helvetica 15 compact");
    w[0] = 618UL; h[0] = 413UL; w[1] = 558UL; h[1] = 263UL; w[2] = 558UL; h[2] = 248UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_COMPACT,
        "layout: times 18 compact");
    /* Nothing fits: the smallest overflow, the earlier on a tie. */
    w[0] = 700UL; h[0] = 300UL; w[1] = 600UL; h[1] = 280UL; w[2] = 600UL; h[2] = 265UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_COMPACT,
        "layout: least overflow");
    w[1] = 600UL; h[1] = 265UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_TOPAZ,
        "layout: tie keeps the earlier");
    /* Unmeasured variants are never chosen. */
    w[0] = 700UL; h[0] = 300UL; w[1] = 0UL; h[1] = 0UL; w[2] = 0UL; h[2] = 0UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_SCREEN,
        "layout: only the screen font measured");
    w[0] = 0UL; h[0] = 0UL; w[1] = 0UL; h[1] = 0UL; w[2] = 558UL; h[2] = 300UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_COMPACT,
        "layout: only compact measured");
    w[2] = 0UL; h[2] = 0UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 3U) == OC_SCREEN_PREFS_SCREEN,
        "layout: nothing measured");
    expect_true(oc_screen_prefs_layout(640UL, 256UL, NULL, h, 3U) == OC_SCREEN_PREFS_SCREEN,
        "layout: NULL widths");
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 0U) == OC_SCREEN_PREFS_SCREEN,
        "layout: no variants");
}

/* #124: the short variant (hotkeys on the Appearance page) is the last one
 * tried. NTSC 640 x 200 measurements of 1.0.23: 558 x 254 in both fonts,
 * 558 x 239 compact; short is four 15-line rows lower. */
static void test_prefs_layout_short(void)
{
    unsigned long w[OC_SCREEN_PREFS_LAYOUTS];
    unsigned long h[OC_SCREEN_PREFS_LAYOUTS];
    unsigned int i;
    expect_true(OC_SCREEN_PREFS_LAYOUTS == 4U && OC_SCREEN_PREFS_SHORT == 3U,
        "short: fourth and last variant");
    /* NTSC topaz 8: only short fits. */
    w[0] = 558UL; h[0] = 254UL; w[1] = 558UL; h[1] = 254UL;
    w[2] = 558UL; h[2] = 239UL; w[3] = 558UL; h[3] = 179UL;
    expect_true(oc_screen_prefs_layout(640UL, 200UL, w, h, 4U) == OC_SCREEN_PREFS_SHORT,
        "short: ntsc topaz 8");
    /* NTSC with a Times 18 title bar (9 lines more): short still fits. */
    w[0] = 618UL; h[0] = 413UL; w[1] = 558UL; h[1] = 263UL;
    w[2] = 558UL; h[2] = 248UL; w[3] = 558UL; h[3] = 188UL;
    expect_true(oc_screen_prefs_layout(640UL, 200UL, w, h, 4U) == OC_SCREEN_PREFS_SHORT,
        "short: ntsc times 18");
    /* PAL keeps what it had: the earlier variants fit first. */
    w[0] = 558UL; h[0] = 254UL; w[1] = 558UL; h[1] = 254UL;
    w[2] = 558UL; h[2] = 239UL; w[3] = 558UL; h[3] = 179UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 4U) == OC_SCREEN_PREFS_SCREEN,
        "short: pal topaz 8 keeps the screen font");
    w[0] = 618UL; h[0] = 413UL; w[1] = 558UL; h[1] = 263UL;
    w[2] = 558UL; h[2] = 248UL; w[3] = 558UL; h[3] = 188UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 4U) == OC_SCREEN_PREFS_COMPACT,
        "short: pal times 18 keeps compact");
    w[0] = 544UL; h[0] = 365UL; w[1] = 558UL; h[1] = 256UL;
    w[2] = 558UL; h[2] = 241UL; w[3] = 558UL; h[3] = 181UL;
    expect_true(oc_screen_prefs_layout(640UL, 256UL, w, h, 4U) == OC_SCREEN_PREFS_TOPAZ,
        "short: pal exact topaz 8 keeps topaz");
    /* Bigger screens: the screen font. */
    w[0] = 618UL; h[0] = 413UL;
    expect_true(oc_screen_prefs_layout(800UL, 600UL, w, h, 4U) == OC_SCREEN_PREFS_SCREEN,
        "short: 800 x 600 screen font");
    /* Nothing fits: short overflows least; unmeasured short is skipped. */
    w[0] = 700UL; h[0] = 300UL; w[1] = 600UL; h[1] = 280UL;
    w[2] = 600UL; h[2] = 265UL; w[3] = 600UL; h[3] = 205UL;
    expect_true(oc_screen_prefs_layout(640UL, 200UL, w, h, 4U) == OC_SCREEN_PREFS_SHORT,
        "short: least overflow");
    w[3] = 0UL; h[3] = 0UL;
    expect_true(oc_screen_prefs_layout(640UL, 200UL, w, h, 4U) == OC_SCREEN_PREFS_COMPACT,
        "short: not measured, not chosen");
    /* Which variant does what. */
    expect_true(!oc_screen_prefs_status_beside(OC_SCREEN_PREFS_SCREEN) &&
        !oc_screen_prefs_status_beside(OC_SCREEN_PREFS_TOPAZ) &&
        oc_screen_prefs_status_beside(OC_SCREEN_PREFS_COMPACT) &&
        oc_screen_prefs_status_beside(OC_SCREEN_PREFS_SHORT) &&
        !oc_screen_prefs_status_beside(OC_SCREEN_PREFS_LAYOUTS), "short: status beside");
    for (i = 0U; i <= OC_SCREEN_PREFS_LAYOUTS; i++)
        expect_true(oc_screen_prefs_hotkeys_apart(i) == (i == OC_SCREEN_PREFS_SHORT),
            "short: only short moves the hotkeys");
}

int main(void)
{
    test_parse_format();
    test_kind();
    test_check();
    test_texts();
    test_window_box();
    test_tab_row();
    test_prefs_font();
    test_prefs_layout();
    test_prefs_layout_short();
    if (failures != 0U) {
        printf("test_screen_mode: %u failure(s)\n", failures);
        return 1;
    }
    printf("test_screen_mode: OK\n");
    return 0;
}
