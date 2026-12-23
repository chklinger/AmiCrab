#include <stdio.h>
#include <string.h>

#include "openclaw/oc_charset.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    char amiga[256];
    char utf8[256];
    size_t length;
    const char expected_german[] = "best\344tigt: \304\326\334 \344\366\374 \337";
    const char native_german[] = "Gr\374\337e aus K\366ln";
    const char expected_utf8[] = "Gr\303\274\303\237e aus K\303\266ln";

    expect_true(oc_utf8_to_amiga(
        "best\303\244tigt: \303\204\303\226\303\234 \303\244\303\266\303\274 \303\237",
        amiga, sizeof(amiga), &length), "German UTF-8 converts");
    expect_true(strcmp(amiga, expected_german) == 0 &&
        length == strlen(expected_german), "German characters use Amiga bytes");

    expect_true(oc_utf8_to_amiga(
        "Sehr gut! \360\237\216\211 \360\237\221\273 \342\200\224 \342\200\234Hallo\342\200\235 \342\202\254",
        amiga, sizeof(amiga), NULL), "Unicode fallbacks convert");
    expect_true(strcmp(amiga, "Sehr gut! * :-) - \"Hallo\" EUR") == 0,
        "Emoji and typography have readable fallbacks");

    expect_true(oc_amiga_to_utf8(native_german, utf8, sizeof(utf8), &length),
        "Amiga input converts");
    expect_true(strcmp(utf8, expected_utf8) == 0 && length == strlen(expected_utf8),
        "Amiga input becomes valid UTF-8");

    expect_true(!oc_utf8_to_amiga("\303\244", amiga, 1U, NULL),
        "UTF-8 conversion rejects full output");
    expect_true(!oc_amiga_to_utf8("\344", utf8, 2U, NULL),
        "Amiga conversion rejects partial UTF-8");

    if (failures != 0U) return 1;
    printf("charset tests passed\n");
    return 0;
}
