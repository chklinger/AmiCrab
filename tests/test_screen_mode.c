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

int main(void)
{
    test_parse_format();
    test_kind();
    test_check();
    test_texts();
    test_window_box();
    if (failures != 0U) {
        printf("test_screen_mode: %u failure(s)\n", failures);
        return 1;
    }
    printf("test_screen_mode: OK\n");
    return 0;
}
