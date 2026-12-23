/*
 * Host test of the UI text table: built-in English, catalog overrides with
 * placeholder checks, the per-key fallback (missing key, missing catalog),
 * template filling, and the Latin-1 to UTF-8 conversion.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_text.h"

static int failures;

static void expect(int condition, const char *what)
{
    if (!condition) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* A fake catalog: a few German strings, one bad template, one empty. */
static const char *fake_catalog(void *context, unsigned long id)
{
    (void)context;
    if (id == MSG_READY) return "Bereit";
    if (id == MSG_MENU_ABOUT) return "\334ber OpenClaw ...";
    if (id == MSG_MORE_COUNT) return "Weitere laden ... (%s von %s)";
    /* Wrong number of %s: must stay English. */
    if (id == MSG_TEST_RESULT) return "Test: %s %s";
    /* A printf conversion: must stay English. */
    if (id == MSG_RETRY_IN) return "Neuer Versuch in %d s";
    if (id == MSG_ERROR) return "";
    return NULL;
}

static const char *every_key(void *context, unsigned long id)
{
    (void)context;
    return oc_text_builtin[id - 1UL];
}

int main(void)
{
    char buffer[128];
    char number[12];
    const char *arguments[3];
    unsigned long id;
    unsigned long installed;

    /* Built-in English for every id; nothing empty, nothing unknown. */
    for (id = 1UL; id <= OC_TEXT_COUNT; id++) {
        expect(oc_text(id) == oc_text_builtin[id - 1UL], "built-in text by default");
        expect(oc_text(id)[0] != '\0', "no empty built-in string");
        expect(oc_text_compatible(oc_text(id), oc_text(id)), "built-in templates are well formed");
    }
    expect(strcmp(oc_text(0UL), "") == 0, "id 0 is empty");
    expect(strcmp(oc_text(OC_TEXT_COUNT + 1UL), "") == 0, "unknown id is empty");
    expect(strcmp(oc_text(MSG_READY), "Ready") == 0, "English default");
    expect(strcmp(oc_text(MSG_SPEAKER_USER), "You") == 0, "English speaker label");
    expect(oc_text_installed() == 0UL, "no catalog installed");

    /* Catalog: valid strings replace, invalid ones and missing keys fall back. */
    installed = oc_text_install(fake_catalog, NULL);
    expect(installed == 3UL, "three compatible catalog strings");
    expect(strcmp(oc_text(MSG_READY), "Bereit") == 0, "catalog string used");
    expect(strcmp(oc_text(MSG_MENU_ABOUT), "\334ber OpenClaw ...") == 0, "Latin-1 catalog string");
    expect(strcmp(oc_text(MSG_TEST_RESULT), "Test: %s") == 0, "extra %s rejected");
    expect(strcmp(oc_text(MSG_RETRY_IN), "No connection; retrying in %s s") == 0, "%d rejected");
    expect(strcmp(oc_text(MSG_ERROR), "Error") == 0, "empty catalog text rejected");
    expect(strcmp(oc_text(MSG_SEND_FAILED), "The message could not be sent") == 0,
        "missing key falls back to English");
    (void)oc_text_format(buffer, sizeof(buffer), MSG_MORE_COUNT,
        oc_text_number(number, 64UL), "150");
    expect(strcmp(buffer, "Weitere laden ... (64 von 150)") == 0, "catalog template filled");

    /* A catalog with the built-in pointers themselves installs nothing. */
    expect(oc_text_install(every_key, NULL) == 0UL, "identical pointers are not overrides");
    expect(strcmp(oc_text(MSG_READY), "Ready") == 0, "install replaces the previous catalog");

    /* Reset (catalog closed, or no locale.library): English again. */
    (void)oc_text_install(fake_catalog, NULL);
    oc_text_reset();
    expect(strcmp(oc_text(MSG_READY), "Ready") == 0, "reset restores English");
    expect(oc_text_installed() == 0UL, "reset clears the count");
    expect(oc_text_install(NULL, NULL) == 0UL, "no lookup, no catalog");

    /* Templates. */
    arguments[0] = "a";
    arguments[1] = NULL;
    arguments[2] = "c";
    expect(oc_text_fill(buffer, sizeof(buffer), "%s-%s-%s-%s", arguments, 3U) == 5U,
        "missing and NULL arguments are empty");
    expect(strcmp(buffer, "a--c-") == 0, "arguments in order");
    expect(oc_text_fill(buffer, sizeof(buffer), "100%% %s", arguments, 1U) == 6U &&
        strcmp(buffer, "100% a") == 0, "%% is a percent sign");
    expect(oc_text_fill(buffer, 6U, "abc %s", arguments, 1U) == 5U &&
        strcmp(buffer, "abc a") == 0, "exact fit");
    expect(oc_text_fill(buffer, 4U, "abc %s", arguments, 1U) == 3U &&
        strcmp(buffer, "abc") == 0, "truncation keeps the terminator");
    arguments[0] = "%s%s";
    expect(oc_text_fill(buffer, sizeof(buffer), "<%s>", arguments, 1U) == 6U &&
        strcmp(buffer, "<%s%s>") == 0, "arguments are not templates");
    expect(oc_text_fill(buffer, 1U, "abc", NULL, 0U) == 0U && buffer[0] == '\0', "capacity 1");
    expect(oc_text_fill(NULL, 0U, "abc", NULL, 0U) == 0U, "no buffer");
    expect(!oc_text_compatible("%s", "x"), "placeholder count must match");
    expect(!oc_text_compatible("%", "x%"), "a lone percent sign is not allowed");
    expect(oc_text_compatible("%% %s", "%s"), "%% is not a placeholder");
    expect(strcmp(oc_text_number(number, 0UL), "0") == 0, "number 0");
    expect(strcmp(oc_text_number(number, 4294967295UL), "4294967295") == 0, "largest number");

    /* Latin-1 to UTF-8, truncated only on character boundaries. */
    expect(oc_text_latin1_to_utf8(buffer, sizeof(buffer), "Gr\366\337e") == 7U &&
        strcmp(buffer, "Gr\303\266\303\237e") == 0, "umlauts become UTF-8");
    expect(oc_text_latin1_to_utf8(buffer, 3U, "a\344b") == 1U && strcmp(buffer, "a") == 0,
        "no half character at the end");
    (void)oc_text_install(fake_catalog, NULL);
    expect(strcmp(oc_text_utf8(buffer, sizeof(buffer), MSG_MENU_ABOUT), "\303\234ber OpenClaw ...") == 0,
        "catalog text as UTF-8");
    oc_text_reset();

    if (failures != 0) {
        printf("test_text: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_text: all tests passed (%lu strings)\n", (unsigned long)OC_TEXT_COUNT);
    return 0;
}
