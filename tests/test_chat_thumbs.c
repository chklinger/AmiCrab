/*
 * Screenshot previews in the transcript (0.9.30): the figure marker
 * (oc_transcript_figure), the preview cache and its matching with the
 * history (oc_chat_thumbs), image blocks of history pages (oc_chat), and
 * the figure lines of the shown text (oc_chat_transcript).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_chat_thumbs.h"
#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_figure.h"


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

/* --- pixels with an owner count ------------------------------------------ */

static long live_pixels;
static unsigned long released_bytes;

static unsigned char *pixels(unsigned int width, unsigned int height, unsigned char shade)
{
    unsigned char *rgb;
    rgb = (unsigned char *)malloc((size_t)width * height * 3U);
    if (rgb != NULL) {
        memset(rgb, shade, (size_t)width * height * 3U);
        live_pixels++;
    }
    return rgb;
}

static void release_pixels(void *user, unsigned char *rgb, unsigned long bytes)
{
    (void)user;
    free(rgb);
    live_pixels--;
    released_bytes += bytes;
}

static void release_png(void *user, unsigned char *data, size_t length)
{
    (void)user;
    (void)length;
    free(data);
}

/* A PNG's signature and IHDR, padded to the 45 bytes oc_chat_attach_is_png
 * wants at the least (the table never decodes it). */
#define PNG_BYTES 48U
static unsigned char *png(void)
{
    static const unsigned char head[] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
        0, 0, 0, 4, 0, 0, 0, 4, 8, 2, 0, 0, 0, 0, 0, 0, 0
    };
    unsigned char *data;
    data = (unsigned char *)calloc(PNG_BYTES, 1U);
    if (data != NULL) memcpy(data, head, sizeof(head));
    return data;
}

/* --- the figure marker --------------------------------------------------- */

static void test_figure(void)
{
    char marker[OC_FIGURE_MARKER_CAPACITY];
    char line[1024];
    char out[1024];
    unsigned long id;
    unsigned int height;
    size_t length;
    size_t marker_length;
    CHECK(oc_figure_format(marker, sizeof(marker), 0UL, 10U) == 0U && marker[0] == '\0');
    CHECK(oc_figure_format(marker, sizeof(marker), 7UL, 0U) == 0U);
    CHECK(oc_figure_format(marker, sizeof(marker), 7UL, OC_FIGURE_HEIGHT_MAX + 1U) == 0U);
    CHECK(oc_figure_format(marker, 8U, 7UL, 10U) == 0U);
    length = oc_figure_format(marker, sizeof(marker), 4294967295UL, 1024U);
    CHECK(length == strlen(marker) && length == 17U && length < OC_FIGURE_MARKER_CAPACITY);
    length = oc_figure_format(marker, sizeof(marker), 12UL, 120U);
    CHECK(length == 8U && memcmp(marker, "\03612:120\037", 8U) == 0);
    format(line, "%s[Screenshot]", marker);
    CHECK(oc_figure_parse(line, strlen(line), &id, &height, &marker_length) == 1 && id == 12UL &&
        height == 120U && marker_length == 8U);
    /* Broken or forged markers are no figures. */
    CHECK(!oc_figure_parse("\036:120\037x", 7U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\0360:120\037x", 8U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\03612:0\037x", 7U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\03612:1025\037x", 10U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\03612:120x", 8U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\03612;120\037", 8U, &id, &height, NULL));
    CHECK(!oc_figure_parse("\03699999999999:12\037", 16U, &id, &height, NULL));
    CHECK(!oc_figure_parse("x\03612:120\037", 9U, &id, &height, NULL));
    /* A marker cut by the line's length is none either. */
    CHECK(!oc_figure_parse(line, 6U, &id, &height, NULL));
    CHECK(oc_figure_rows(120U, 8U) == 15U && oc_figure_rows(121U, 8U) == 16U &&
        oc_figure_rows(1U, 8U) == 1U && oc_figure_rows(120U, 0U) == 0U &&
        oc_figure_rows(1024U, 1U) == OC_FIGURE_ROWS_MAX);
    /* The clipboard and the proofs get the text without markers. */
    format(line, "Du:\nhallo\n%s[Screenshot]\n\n\036x\037y", marker);
    length = oc_figure_strip(out, sizeof(out), line, strlen(line));
    CHECK(strcmp(out, "Du:\nhallo\n[Screenshot]\n\nxy") == 0 && length == strlen(out));
    CHECK(oc_figure_stripped_length(line, strlen(line)) == length);
    CHECK(oc_figure_strip(out, 4U, line, strlen(line)) == 3U && strcmp(out, "Du:") == 0);
    strcpy(out, "a\036b\037c");
    CHECK(oc_figure_scrub(out) == 2U && strcmp(out, "a?b?c") == 0);
}

/* --- the cache -------------------------------------------------------------- */

static void test_cache_bounds(void)
{
    oc_chat_thumbs thumbs;
    unsigned int i;
    oc_chat_thumbs_init(&thumbs, release_pixels, NULL);
    /* Bad sizes and keys are refused and released at once. */
    CHECK(!oc_chat_thumbs_adopt(&thumbs, 1UL, "main", pixels(161U, 10U, 1), 161U, 10U, 640UL, 40UL));
    CHECK(!oc_chat_thumbs_adopt(&thumbs, 1UL, "main", pixels(10U, 121U, 1), 10U, 121U, 40UL, 640UL));
    CHECK(!oc_chat_thumbs_adopt(&thumbs, 0UL, "main", pixels(10U, 10U, 1), 10U, 10U, 40UL, 40UL));
    CHECK(!oc_chat_thumbs_adopt(&thumbs, 1UL, "", pixels(10U, 10U, 1), 10U, 10U, 40UL, 40UL));
    CHECK(live_pixels == 0L && oc_chat_thumbs_used(&thumbs) == 0U);
    /* The chat that took it sees it, no other. */
    CHECK(oc_chat_thumbs_adopt(&thumbs, 1UL, "main", pixels(160U, 64U, 1), 160U, 64U, 640UL, 256UL));
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "main") != NULL);
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "agent:main:main") != NULL);
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "other") == NULL);
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, NULL) == NULL);
    CHECK(oc_chat_thumbs_find(&thumbs, 2UL, "main") == NULL);
    /* Drafts and messages being written are never pushed out. */
    for (i = 2U; i <= OC_CHAT_THUMBS_CAPACITY; i++)
        CHECK(oc_chat_thumbs_adopt(&thumbs, i, "main", pixels(160U, 120U, 2), 160U, 120U,
            640UL, 480UL));
    CHECK(oc_chat_thumbs_used(&thumbs) == OC_CHAT_THUMBS_CAPACITY);
    CHECK(oc_chat_thumbs_bytes(&thumbs) <= OC_CHAT_THUMBS_BYTES_MAX);
    CHECK(!oc_chat_thumbs_adopt(&thumbs, 20UL, "main", pixels(160U, 120U, 3), 160U, 120U,
        640UL, 480UL));
    CHECK(live_pixels == (long)OC_CHAT_THUMBS_CAPACITY);
    /* Written previews may go: the refused first, then the least recently
     * shown. */
    for (i = 1U; i <= 4U; i++) oc_chat_thumbs_sending(&thumbs, i, "", 0UL, 1);
    oc_chat_thumbs_written(&thumbs, 1UL, OC_CHAT_THUMB_ACCEPTED);
    oc_chat_thumbs_written(&thumbs, 2UL, OC_CHAT_THUMB_ACCEPTED);
    oc_chat_thumbs_written(&thumbs, 3UL, OC_CHAT_THUMB_NOT_TAKEN);
    oc_chat_thumbs_written(&thumbs, 4UL, OC_CHAT_THUMB_UNANSWERED);
    oc_chat_thumbs_touch(&thumbs, 1UL);
    CHECK(oc_chat_thumbs_adopt(&thumbs, 21UL, "main", pixels(160U, 120U, 4), 160U, 120U,
        640UL, 480UL));
    CHECK(oc_chat_thumbs_find(&thumbs, 3UL, "main") == NULL);
    CHECK(oc_chat_thumbs_adopt(&thumbs, 22UL, "main", pixels(160U, 120U, 4), 160U, 120U,
        640UL, 480UL));
    CHECK(oc_chat_thumbs_find(&thumbs, 2UL, "main") == NULL);
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "main") != NULL);
    CHECK(oc_chat_thumbs_adopt(&thumbs, 23UL, "main", pixels(160U, 120U, 4), 160U, 120U,
        640UL, 480UL));
    CHECK(oc_chat_thumbs_find(&thumbs, 4UL, "main") == NULL);
    CHECK(oc_chat_thumbs_used(&thumbs) == OC_CHAT_THUMBS_CAPACITY &&
        oc_chat_thumbs_bytes(&thumbs) <= OC_CHAT_THUMBS_BYTES_MAX);
    /* Another chat's previews go with that chat; everything at the end. */
    CHECK(oc_chat_thumbs_adopt(&thumbs, 1UL, "other", pixels(8U, 8U, 5), 8U, 8U, 8UL, 8UL));
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "main") == NULL &&
        oc_chat_thumbs_find(&thumbs, 1UL, "other") != NULL);
    oc_chat_thumbs_drop_session(&thumbs, "other");
    CHECK(oc_chat_thumbs_find(&thumbs, 1UL, "other") == NULL);
    oc_chat_thumbs_clear(&thumbs);
    CHECK(live_pixels == 0L && oc_chat_thumbs_used(&thumbs) == 0U &&
        oc_chat_thumbs_bytes(&thumbs) == 0UL);
}

/* A draft preview lives exactly as long as its picture is unsent. */
static void test_drafts(void)
{
    oc_chat_attach attach;
    oc_chat_thumbs thumbs;
    unsigned long id;
    unsigned long second;
    unsigned long group;
    oc_chat_attach_init(&attach, release_png, NULL);
    oc_chat_thumbs_init(&thumbs, release_pixels, NULL);
    CHECK(oc_chat_attach_adopt(&attach, "main", png(), PNG_BYTES, 4UL, 4UL, &id) == OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_thumbs_adopt(&thumbs, id, "main", pixels(4U, 4U, 9), 4U, 4U, 4UL, 4UL));
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 0U);
    /* Queued with a message, it stays. */
    group = oc_chat_attach_commit(&attach, "main");
    CHECK(group != 0UL && group != id && oc_chat_attach_find(&attach, id)->group == group);
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 0U);
    CHECK(oc_chat_attach_uncommit(&attach, group) == 1);
    /* A second picture joins the draft; the first, removed, goes. */
    CHECK(oc_chat_attach_adopt(&attach, "main", png(), PNG_BYTES, 4UL, 4UL, &second) == OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_thumbs_adopt(&thumbs, second, "main", pixels(4U, 4U, 9), 4U, 4U, 4UL, 4UL));
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 0U);
    CHECK(oc_chat_attach_remove(&attach, "main", id) == 1);
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 1U);
    CHECK(oc_chat_thumbs_find(&thumbs, id, "main") == NULL &&
        oc_chat_thumbs_find(&thumbs, second, "main") != NULL);
    /* Being written: the picture may be freed, the preview stays. */
    group = oc_chat_attach_commit(&attach, "main");
    CHECK(group != 0UL && oc_chat_attach_find(&attach, second)->group == group);
    oc_chat_thumbs_sending(&thumbs, second, "x", 3UL, 1);
    oc_chat_attach_clear(&attach);
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 0U);
    CHECK(oc_chat_thumbs_find(&thumbs, second, "main")->state == OC_CHAT_THUMB_SENDING);
    /* Not a byte left: a draft again, which follows its picture. */
    oc_chat_thumbs_written(&thumbs, second, OC_CHAT_THUMB_UNSENT);
    CHECK(oc_chat_thumbs_find(&thumbs, second, "main")->state == OC_CHAT_THUMB_DRAFT);
    CHECK(oc_chat_thumbs_keep_drafts(&thumbs, &attach) == 1U);
    CHECK(live_pixels == 0L);
    oc_chat_thumbs_clear(&thumbs);
}

/* --- history pages with pictures ----------------------------------------- */

#define TOKENS 2048U
static oc_json_token tokens[TOKENS];
static char page_text[8192];
static char json[8192];

static const char *user_label(void)
{
    return oc_text(MSG_SPEAKER_USER);
}

/* One user message: text (NULL: none) and images, of which the first may
 * name a size. */
static void add_user(char *out, unsigned long seq, const char *text, unsigned int images,
    unsigned long width, unsigned long height)
{
    unsigned int i;
    char block[1024];
    strcat(out, out[strlen(out) - 1U] == '[' ? "" : ",");
    format(block, "{\"role\":\"user\",\"__openclaw\":{\"seq\":%lu},\"content\":[", seq);
    strcat(out, block);
    if (text != NULL) {
        format(block, "{\"type\":\"text\",\"text\":\"%s\"}", text);
        strcat(out, block);
    }
    for (i = 0U; i < images; i++) {
        if (text != NULL || i != 0U) strcat(out, ",");
        if (i == 0U && width != 0UL)
            format(block, "{\"type\":\"image\",\"omitted\":true,\"bytes\":3473,\"mimeType\":"
                "\"image/png\",\"width\":%lu,\"height\":%lu}", width, height);
        else
            strcpy(block, "{\"type\":\"image\",\"omitted\":true,\"bytes\":3473,\"mimeType\":\"image/png\"}");
        strcat(out, block);
    }
    strcat(out, "]}");
}

static void add_assistant(char *out, unsigned long seq, const char *text)
{
    char block[1024];
    strcat(out, out[strlen(out) - 1U] == '[' ? "" : ",");
    format(block, "{\"role\":\"assistant\",\"__openclaw\":{\"seq\":%lu},\"content\":"
        "[{\"type\":\"text\",\"text\":\"%s\"},{\"type\":\"image\",\"omitted\":true}]}", seq, text);
    strcat(out, block);
}

static void begin_page(void)
{
    strcpy(json, "{\"type\":\"res\",\"id\":\"h\",\"ok\":true,\"payload\":{\"hasMore\":false,\"messages\":[");
}

static int merge_page(oc_chat_transcript *ct, oc_chat_history_page *page)
{
    strcat(json, "]}}");
    if (oc_chat_decode_history_page(json, strlen(json), "h", 0UL, tokens, TOKENS, user_label(),
            "Assistant", page_text, sizeof(page_text), page) != OC_OK)
        return 0;
    return oc_ct_set_tail(ct, page, page_text) != OC_HISTORY_NO_MEMORY;
}

static void test_history_images(void)
{
    oc_chat_transcript ct;
    static oc_chat_history_page page;
    oc_chat_outbox outbox;
    char *text;
    char expected[1024];
    oc_ct_init(&ct);
    oc_chat_outbox_init(&outbox);
    begin_page();
    add_user(json, 1UL, NULL, 1U, 640UL, 256UL);
    add_user(json, 2UL, "ok", 1U, 0UL, 0UL);
    add_user(json, 3UL, "drei", 3U, 0UL, 0UL);
    add_assistant(json, 4UL, "Antwort");
    add_user(json, 5UL, "nur Text", 0U, 0UL, 0UL);
    CHECK(merge_page(&ct, &page));
    /* A picture alone is a message now; the assistant's images stay out. */
    CHECK(page.count == 5U);
    CHECK(page.entries[0].user && page.entries[0].images == 1U &&
        page.entries[0].image_width == 640UL && page.entries[0].image_height == 256UL);
    CHECK(page.entries[1].images == 1U && page.entries[1].image_width == 0UL);
    CHECK(page.entries[2].images == 3U);
    CHECK(!page.entries[3].user && page.entries[3].images == 0U);
    CHECK(page.entries[4].user && page.entries[4].images == 0U);
    CHECK(ct.history.count == 5U && ct.history.items[0].images == 1U &&
        ct.history.items[0].image_width == 640UL && ct.history.items[2].images == 3U);
    text = oc_ct_contents(&ct, &outbox, "main", NULL);
    CHECK(text != NULL);
    /* Every image on a line of its own (0.9.32). */
    format(expected, "%s%s:\n%s\n\n%s:\nok\n%s\n\n%s:\ndrei\n%s\n%s\n%s\n\nAssistant:\nAntwort\n\n"
        "%s:\nnur Text\n\n", oc_ct_marker(&ct), user_label(), oc_text(MSG_HISTORY_IMAGE), user_label(),
        oc_text(MSG_HISTORY_IMAGE), user_label(), oc_text(MSG_HISTORY_IMAGE), oc_text(MSG_HISTORY_IMAGE),
        oc_text(MSG_HISTORY_IMAGE), user_label());
    CHECK(text != NULL && strcmp(text, expected) == 0);
    if (text != NULL && strcmp(text, expected) != 0) printf("got:\n%s\nwanted:\n%s\n", text, expected);
    free(text);
    /* The older formatter for other callers is unchanged: no picture-only
     * message, no marks. */
    {
        unsigned int included;
        int truncated;
        char formatted[1024];
        CHECK(oc_chat_format_history(json, strlen(json), "h", tokens, TOKENS, user_label(),
            "Assistant", formatted, sizeof(formatted), &included, &truncated) == OC_OK &&
            included == 4U && strstr(formatted, "[") == NULL);
    }
    oc_ct_free(&ct);
}

/* --- matching -------------------------------------------------------------- */

typedef struct fixture {
    oc_chat_transcript ct;
    oc_chat_thumbs thumbs;
    oc_chat_history_page page;
    oc_chat_outbox outbox;
} fixture;

static void fixture_init(fixture *f)
{
    oc_ct_init(&f->ct);
    oc_chat_thumbs_init(&f->thumbs, release_pixels, NULL);
    oc_chat_outbox_init(&f->outbox);
}

static void fixture_free(fixture *f)
{
    oc_ct_free(&f->ct);
    oc_chat_thumbs_clear(&f->thumbs);
}

/* A written screenshot message: preview id with text, sent after seq. */
static void sent(fixture *f, unsigned long id, const char *session, const char *text,
    unsigned long baseline, int known, oc_chat_thumb_result result)
{
    CHECK(oc_chat_thumbs_adopt(&f->thumbs, id, session, pixels(160U, 64U, (unsigned char)id),
        160U, 64U, 640UL, 256UL));
    oc_chat_thumbs_sending(&f->thumbs, id, text, baseline, known);
    oc_chat_thumbs_written(&f->thumbs, id, result);
}

static unsigned long matched_seq(fixture *f, unsigned long id, const char *session)
{
    const oc_chat_thumb *thumb;
    thumb = oc_chat_thumbs_find(&f->thumbs, id, session);
    return thumb != NULL && thumb->state == OC_CHAT_THUMB_MATCHED ? thumb->seq : 0UL;
}

static void test_match_single(void)
{
    static fixture f;
    char *text;
    char marker[OC_FIGURE_MARKER_CAPACITY];
    char expected[1024];
    fixture_init(&f);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    CHECK(merge_page(&f.ct, &f.page));
    sent(&f, 7UL, "main", "", oc_ct_known_newest(&f.ct), 1, OC_CHAT_THUMB_ACCEPTED);
    /* Before the history holds it, nothing is matched. */
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    add_user(json, 2UL, NULL, 1U, 640UL, 256UL);
    add_assistant(json, 3UL, "Bild erhalten");
    CHECK(merge_page(&f.ct, &f.page));
    /* Another chat's history never takes it. */
    CHECK(oc_chat_thumbs_match(&f.thumbs, "other", &f.ct.history) == 0U);
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 7UL, "main") == 2UL);
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    (void)oc_figure_format(marker, sizeof(marker), 7UL, 64U);
    format(expected, "%sAssistant:\nBereit\n\n%s:\n%s%s\n\nAssistant:\nBild erhalten\n\n",
        oc_ct_marker(&f.ct), user_label(), marker, oc_text(MSG_SHOT_MARK));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
    /* The same text with another chat open shows no picture. */
    text = oc_ct_contents(&f.ct, &f.outbox, "other", &f.thumbs);
    CHECK(text != NULL && strchr(text, OC_FIGURE_BEGIN) == NULL &&
        strstr(text, oc_text(MSG_HISTORY_IMAGE)) != NULL);
    free(text);
    /* The chat starts anew with the same key: seq 2 is another message. */
    oc_ct_reset_history(&f.ct);
    begin_page();
    add_user(json, 2UL, "anders", 1U, 640UL, 256UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "main", &f.ct.history.items[0]) == NULL);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(text != NULL && strchr(text, OC_FIGURE_BEGIN) == NULL);
    free(text);
    fixture_free(&f);
}

/* Two screenshots without text in a row: paired in order. */
static void test_match_consecutive(void)
{
    static fixture f;
    fixture_init(&f);
    begin_page();
    add_assistant(json, 4UL, "Bereit");
    add_user(json, 5UL, NULL, 1U, 0UL, 0UL);
    add_assistant(json, 6UL, "alt");
    CHECK(merge_page(&f.ct, &f.page));
    /* The older picture-only message (seq 5) is before both baselines. */
    sent(&f, 10UL, "main", "", 6UL, 1, OC_CHAT_THUMB_ACCEPTED);
    sent(&f, 11UL, "main", "  ", 6UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_assistant(json, 4UL, "Bereit");
    add_user(json, 5UL, NULL, 1U, 0UL, 0UL);
    add_assistant(json, 6UL, "alt");
    add_user(json, 7UL, NULL, 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    /* Only one is in the history yet; both acknowledged: the first. */
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 10UL, "main") == 7UL && matched_seq(&f, 11UL, "main") == 0UL);
    begin_page();
    add_assistant(json, 4UL, "Bereit");
    add_user(json, 5UL, NULL, 1U, 0UL, 0UL);
    add_assistant(json, 6UL, "alt");
    add_user(json, 7UL, NULL, 1U, 0UL, 0UL);
    add_assistant(json, 8UL, "eins");
    add_user(json, 9UL, "", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 10UL, "main") == 7UL && matched_seq(&f, 11UL, "main") == 9UL);
    fixture_free(&f);
}

/* Whenever the pairing could be wrong, nothing is matched. */
static void test_match_unsafe(void)
{
    static fixture f;
    /* More candidates than previews (another client sent the same). */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 4UL, "x", 1U, 0UL, 0UL);
    add_user(json, 5UL, "x", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    fixture_free(&f);
    /* Fewer candidates while one message went unanswered. */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_UNANSWERED);
    sent(&f, 2UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 4UL, "x", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    /* Both arrived: now the counts agree. */
    begin_page();
    add_user(json, 4UL, "x", 1U, 0UL, 0UL);
    add_user(json, 6UL, "x", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 2U);
    CHECK(matched_seq(&f, 1UL, "main") == 4UL && matched_seq(&f, 2UL, "main") == 6UL);
    fixture_free(&f);
    /* Sent while another chat was open: what came before is unknown. */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 0UL, 0, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 4UL, "x", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    fixture_free(&f);
    /* Another text, another size, no image, or older than the send. */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 2UL, "x", 1U, 0UL, 0UL);
    add_user(json, 4UL, "y", 1U, 0UL, 0UL);
    add_user(json, 5UL, "x", 1U, 320UL, 120UL);
    add_user(json, 6UL, "x", 0U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    fixture_free(&f);
    /* A refused message is never looked for. */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_NOT_TAKEN);
    sent(&f, 2UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 4UL, "x", 1U, 640UL, 256UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 2UL, "main") == 4UL && matched_seq(&f, 1UL, "main") == 0UL);
    fixture_free(&f);
    /* The same in another chat stays apart. */
    fixture_init(&f);
    sent(&f, 1UL, "main", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    sent(&f, 2UL, "other", "x", 3UL, 1, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 4UL, "x", 1U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 1UL, "main") == 4UL && matched_seq(&f, 2UL, "other") == 0UL);
    fixture_free(&f);
}

/* --- the shown text ------------------------------------------------------ */

static void test_own_and_pending(void)
{
    static fixture f;
    oc_chat_attach attach;
    char marker[OC_FIGURE_MARKER_CAPACITY];
    char expected[1024];
    unsigned long id;
    unsigned int slot;
    char *text;
    fixture_init(&f);
    oc_chat_attach_init(&attach, release_png, NULL);
    /* The own entry with its preview: no text, then with text. */
    (void)oc_figure_format(marker, sizeof(marker), 9UL, 64U);
    CHECK(oc_ct_append_own_figure(&f.ct, "Du", "", 1, 9UL, 64U) == 1);
    format(expected, "Du:\n%s%s\n\n", marker, oc_text(MSG_SHOT_MARK));
    CHECK(strcmp(oc_ct_local(&f.ct), expected) == 0);
    oc_ct_local_set(&f.ct, "");
    CHECK(oc_ct_append_own_figure(&f.ct, "Du", "a\036b\037c", 1, 9UL, 64U) == 1);
    format(expected, "Du:\na?b?c\n%s%s\n\n", marker, oc_text(MSG_SHOT_MARK));
    CHECK(strcmp(oc_ct_local(&f.ct), expected) == 0);
    /* Without a preview: the mark alone, as before. */
    oc_ct_local_set(&f.ct, "");
    CHECK(oc_ct_append_own_figure(&f.ct, "Du", "hi", 1, 0UL, 0U) == 1);
    format(expected, "Du:\nhi\n%s\n\n", oc_text(MSG_SHOT_MARK));
    CHECK(strcmp(oc_ct_local(&f.ct), expected) == 0);
    /* No text entry, live reply or notice can forge a figure. */
    oc_ct_local_set(&f.ct, "");
    CHECK(oc_ct_append_entry(&f.ct, "OpenClaw", "\03612:120\037x", NULL));
    CHECK(oc_ct_live_add(&f.ct, "\03613:8\037y"));
    CHECK(strchr(oc_ct_local(&f.ct), OC_FIGURE_BEGIN) == NULL &&
        strchr(oc_ct_local(&f.ct), OC_FIGURE_END) == NULL);
    oc_ct_local_set(&f.ct, "");
    /* A queued message shows its preview only in its own chat. */
    CHECK(oc_chat_attach_adopt(&attach, "main", png(), PNG_BYTES, 640UL, 256UL, &id) == OC_CHAT_ATTACH_OK);
    CHECK(oc_chat_thumbs_adopt(&f.thumbs, id, "main", pixels(160U, 64U, 3), 160U, 64U, 640UL, 256UL));
    CHECK(oc_chat_outbox_enqueue_with(&f.outbox, "main", "", oc_chat_attach_commit(&attach, "main"),
        0UL, &slot) == OC_CHAT_OUTBOX_OK);
    text = oc_ct_contents_with(&f.ct, &f.outbox, "main", &f.thumbs, &attach);
    (void)oc_figure_format(marker, sizeof(marker), id, 64U);
    format(expected, "%s:\n%s%s\n\n", oc_text(MSG_SPEAKER_USER_QUEUED), marker, oc_text(MSG_SHOT_MARK));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
    text = oc_ct_contents_with(&f.ct, &f.outbox, "other", &f.thumbs, &attach);
    CHECK(text == NULL || strchr(text, OC_FIGURE_BEGIN) == NULL);
    free(text);
    /* Without the cache the mark stays. */
    text = oc_ct_contents_with(&f.ct, &f.outbox, "main", NULL, &attach);
    format(expected, "%s:\n%s\n\n", oc_text(MSG_SPEAKER_USER_QUEUED), oc_text(MSG_SHOT_MARK));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
    oc_chat_attach_clear(&attach);
    fixture_free(&f);
}

/* The local entry and the matched history message are the same bytes:
 * the refresh after the reply does not move anything on the screen. */
static void test_refresh_same_text(void)
{
    static fixture f;
    char *before;
    char *after;
    char *own;
    fixture_init(&f);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    CHECK(merge_page(&f.ct, &f.page));
    oc_ct_settle_local(&f.ct);
    sent(&f, 3UL, "main", "ok", 1UL, 1, OC_CHAT_THUMB_ACCEPTED);
    CHECK(oc_ct_append_own_figure(&f.ct, user_label(), "ok", 1, 3UL, 64U));
    own = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(oc_ct_append_entry(&f.ct, "Assistant", "Bild erhalten", NULL));
    before = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    add_user(json, 2UL, "ok", 1U, 640UL, 256UL);
    add_assistant(json, 3UL, "Bild erhalten");
    CHECK(merge_page(&f.ct, &f.page));
    oc_ct_settle_local(&f.ct);
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    after = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(before != NULL && after != NULL && strcmp(before, after) == 0);
    CHECK(own != NULL && strncmp(own, after, strlen(own)) == 0);
    free(own);
    free(before);
    free(after);
    fixture_free(&f);
}

/* --- the installed Gateway's wire (0.9.31) -------------------------------- */

/*
 * A user message as the installed Gateway's chat.history returns it: the
 * caption as a content STRING ("" without one), the sent idempotencyKey
 * and the picture as a media fact under __openclaw, with its layout slot.
 * key NULL: no key; block 1: the picture also as a content image block.
 */
static void add_real_user(char *out, unsigned long seq, const char *text, const char *key,
    unsigned long width, unsigned long height, int block)
{
    char part[1024];
    strcat(out, out[strlen(out) - 1U] == '[' ? "" : ",");
    if (block)
        format(part, "{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"%s\"},"
            "{\"type\":\"image\",\"omitted\":true,\"mimeType\":\"image/png\"}],", text);
    else
        format(part, "{\"role\":\"user\",\"content\":\"%s\",", text);
    strcat(out, part);
    strcat(out, "\"__openclaw\":{");
    format(part, "\"seq\":%lu,", seq);
    strcat(out, part);
    if (key != NULL) {
        format(part, "\"idempotencyKey\":\"%s\",", key);
        strcat(out, part);
    }
    format(part, "\"media\":[{\"url\":\"/api/chat/media/outgoing/agent%%3Amain%%3Amain/m%lu/full\","
        "\"contentType\":\"image/png\",\"kind\":\"image\",\"fileName\":\"amicrab-screenshot-%lu.png\","
        "\"sizeBytes\":3473,\"width\":%lu,\"height\":%lu}],", seq, seq, width, height);
    strcat(out, part);
    strcat(out, "\"mediaImageLayout\":{\"slots\":[{\"kind\":\"image\",\"factIndex\":0}]}}}");
}

static void test_real_wire_decode(void)
{
    oc_chat_transcript ct;
    static oc_chat_history_page page;
    oc_chat_outbox outbox;
    char *text;
    char expected[1024];
    oc_ct_init(&ct);
    oc_chat_outbox_init(&outbox);
    begin_page();
    add_real_user(json, 2UL, "", "amiga-fe8bc168-1a2b3c4d-1", 640UL, 256UL, 0);
    add_assistant(json, 3UL, "Bild erhalten");
    add_real_user(json, 4UL, "ok", "amiga-fe8bc5d1-5e6f7a8b-2", 800UL, 600UL, 1);
    add_real_user(json, 5UL, "",
        "amiga-0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 8UL, 8UL, 0);
    CHECK(merge_page(&ct, &page));
    CHECK(page.count == 4U);
    /* The empty string content with a media fact is a picture message. */
    CHECK(page.entries[0].user && page.entries[0].images == 1U &&
        page.entries[0].image_width == 640UL && page.entries[0].image_height == 256UL);
    CHECK(page.entries[0].has_key && strcmp(page.entries[0].key, "amiga-fe8bc168-1a2b3c4d-1") == 0);
    /* Block and media fact are the same picture: counted once. */
    CHECK(page.entries[2].images == 1U && page.entries[2].image_width == 800UL);
    CHECK(page.entries[2].has_key && strcmp(page.entries[2].key, "amiga-fe8bc5d1-5e6f7a8b-2") == 0);
    /* A key that does not fit is there but empty (it never matches). */
    CHECK(page.entries[3].has_key && page.entries[3].key[0] == '\0');
    CHECK(!page.entries[1].has_key);
    CHECK(ct.history.items[0].has_key && strcmp(ct.history.items[0].key, page.entries[0].key) == 0);
    text = oc_ct_contents(&ct, &outbox, "main", NULL);
    format(expected, "%s%s:\n%s\n\nAssistant:\nBild erhalten\n\n%s:\nok\n%s\n\n%s:\n%s\n\n",
        oc_ct_marker(&ct), user_label(), oc_text(MSG_HISTORY_IMAGE), user_label(),
        oc_text(MSG_HISTORY_IMAGE), user_label(), oc_text(MSG_HISTORY_IMAGE));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    if (text != NULL && strcmp(text, expected) != 0) printf("got:\n%s\nwanted:\n%s\n", text, expected);
    free(text);
    oc_ct_free(&ct);
}

static void sent_key(fixture *f, unsigned long id, const char *text, unsigned long baseline,
    const char *key, oc_chat_thumb_result result)
{
    CHECK(oc_chat_thumbs_adopt(&f->thumbs, id, "main", pixels(160U, 64U, (unsigned char)id),
        160U, 64U, 640UL, 256UL));
    oc_chat_thumbs_sending_key(&f->thumbs, id, text, baseline, 1, key);
    oc_chat_thumbs_written(&f->thumbs, id, result);
}

/* After the assistant's reply the history replaces the own entry: the
 * picture-only messages keep their own previews, by their keys, also with
 * a same-looking message of another client in between. */
static void test_real_wire_match(void)
{
    static fixture f;
    char *before;
    char *after;
    char marker[OC_FIGURE_MARKER_CAPACITY];
    fixture_init(&f);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    CHECK(merge_page(&f.ct, &f.page));
    oc_ct_settle_local(&f.ct);
    sent_key(&f, 1UL, "", 1UL, "amiga-aaaaaaaa-11111111-1", OC_CHAT_THUMB_ACCEPTED);
    CHECK(oc_ct_append_own_figure(&f.ct, user_label(), "", 1, 1UL, 64U));
    CHECK(oc_ct_append_entry(&f.ct, "Assistant", "Bild 640x256 erhalten", NULL));
    before = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    /* The reply's refresh: our message, then the reply. */
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    add_real_user(json, 2UL, "", "amiga-aaaaaaaa-11111111-1", 640UL, 256UL, 0);
    add_assistant(json, 3UL, "Bild 640x256 erhalten");
    CHECK(merge_page(&f.ct, &f.page));
    oc_ct_settle_local(&f.ct);
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 1UL, "main") == 2UL);
    after = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(before != NULL && after != NULL && strcmp(before, after) == 0);
    if (before != NULL && after != NULL && strcmp(before, after) != 0)
        printf("before:\n%s\nafter:\n%s\n", before, after);
    free(before);
    free(after);
    /* Two more in a row, a foreign one of the same look between them,
     * and the history listing them out of their sending order. */
    sent_key(&f, 2UL, "", 3UL, "amiga-bbbbbbbb-22222222-2", OC_CHAT_THUMB_ACCEPTED);
    sent_key(&f, 3UL, "", 3UL, "amiga-cccccccc-33333333-3", OC_CHAT_THUMB_UNANSWERED);
    begin_page();
    add_assistant(json, 1UL, "Bereit");
    add_real_user(json, 2UL, "", "amiga-aaaaaaaa-11111111-1", 640UL, 256UL, 0);
    add_assistant(json, 3UL, "Bild 640x256 erhalten");
    add_real_user(json, 4UL, "", "amiga-cccccccc-33333333-3", 640UL, 256UL, 0);
    add_real_user(json, 5UL, "", "ios-foreign-key-000000000000", 640UL, 256UL, 0);
    add_real_user(json, 6UL, "", "amiga-bbbbbbbb-22222222-2", 640UL, 256UL, 0);
    add_assistant(json, 7UL, "Bild 640x256 erhalten");
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 2U);
    CHECK(matched_seq(&f, 1UL, "main") == 2UL && matched_seq(&f, 2UL, "main") == 6UL &&
        matched_seq(&f, 3UL, "main") == 4UL);
    after = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    (void)oc_figure_format(marker, sizeof(marker), 2UL, 64U);
    CHECK(after != NULL && strstr(after, marker) != NULL);
    /* The foreign message keeps its plain mark: three figures, four images. */
    {
        size_t figures;
        const char *at;
        figures = 0U;
        for (at = after; at != NULL && (at = strchr(at, OC_FIGURE_BEGIN)) != NULL; at++) figures++;
        CHECK(figures == 3U);
        CHECK(after != NULL && strstr(after, oc_text(MSG_HISTORY_IMAGE)) != NULL);
    }
    free(after);
    /* Another chat never takes them, even with the same keys. */
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "other", &f.ct.history.items[1]) == NULL);
    fixture_free(&f);
}

/* Keys are trusted over looks: a keyed history never pairs by text. */
static void test_real_wire_no_guess(void)
{
    static fixture f;
    fixture_init(&f);
    sent_key(&f, 1UL, "", 1UL, "amiga-dddddddd-44444444-1", OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_real_user(json, 2UL, "", "ios-foreign-key-111111111111", 640UL, 256UL, 0);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    /* A history without keys (an older Gateway) still pairs by the rule. */
    oc_ct_reset_history(&f.ct);
    begin_page();
    add_user(json, 2UL, NULL, 1U, 640UL, 256UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 1U);
    CHECK(matched_seq(&f, 1UL, "main") == 2UL);
    fixture_free(&f);
    /* A preview sent without a known key pairs a keyed message never. */
    fixture_init(&f);
    sent_key(&f, 1UL, "", 1UL, NULL, OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_real_user(json, 2UL, "", "amiga-eeeeeeee-55555555-1", 640UL, 256UL, 0);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 0U);
    fixture_free(&f);
}

/* --- pictures loaded from the Gateway (0.9.31) ----------------------------- */

static void add_media_user(char *out, unsigned long seq, const char *id, const char *url,
    const char *type)
{
    char part[1024];
    strcat(out, out[strlen(out) - 1U] == '[' ? "" : ",");
    format(part, "{\"role\":\"user\",\"content\":\"\",\"__openclaw\":{\"seq\":%lu,\"id\":\"%s\","
        "\"media\":[{\"url\":\"%s\",\"contentType\":\"%s\",\"kind\":\"image\",\"width\":320,"
        "\"height\":200}],\"mediaImageLayout\":{\"slots\":[{\"kind\":\"image\",\"factIndex\":0}]}}}",
        seq, id, url, type);
    strcat(out, part);
}

/* Source `index` of a decoded page entry's media list. */
static const char *entry_media(const oc_chat_history_page *page, unsigned int entry,
    unsigned int index)
{
    return oc_chat_media_at(page->media + page->entries[entry].media_offset,
        page->entries[entry].media_count, index);
}

static void test_media_refs(void)
{
    oc_chat_transcript ct;
    static oc_chat_history_page page;
    oc_ct_init(&ct);
    begin_page();
    add_media_user(json, 2UL, "msg-2", "media://inbound/pc-upload_1.jpg", "image/jpeg");
    add_media_user(json, 3UL, "msg-3", "media://inbound/a3000.png", "image/png");
    add_media_user(json, 4UL, "msg-4", "media://inbound/photo.webp", "image/webp");
    add_media_user(json, 5UL, "msg-5", "http://evil.example/x.png", "image/png");
    add_media_user(json, 6UL, "msg-6", "media://inbound/../x.png", "image/png");
    add_media_user(json, 7UL, "msg/7", "media://inbound/ok.png", "image/png");
    add_media_user(json, 8UL, "msg-8", "/api/chat/media/outgoing/agent%3Amain/m8/full", "image/png");
    CHECK(merge_page(&ct, &page));
    CHECK(page.count == 7U);
    CHECK(strcmp(entry_media(&page, 0U, 0U), "media://inbound/pc-upload_1.jpg") == 0 &&
        strcmp(page.entries[0].message_id, "msg-2") == 0 && page.entries[0].media_count == 1U);
    CHECK(strcmp(entry_media(&page, 1U, 0U), "media://inbound/a3000.png") == 0);
    /* Not decodable, not the Gateway's inbound media, or no safe id: none. */
    CHECK(page.entries[2].media_count == 0U && page.entries[2].message_id[0] == '\0');
    CHECK(entry_media(&page, 3U, 0U)[0] == '\0' && page.entries[3].media_count == 0U);
    CHECK(entry_media(&page, 4U, 0U)[0] == '\0');
    CHECK(page.entries[5].media_count == 0U && page.entries[5].message_id[0] == '\0');
    CHECK(entry_media(&page, 6U, 0U)[0] == '\0');
    CHECK(ct.history.items[0].images == 1U && strcmp(ct.history.items[1].message_id, "msg-3") == 0);
    CHECK(strcmp(oc_history_item_media(&ct.history.items[0], 0U),
        "media://inbound/pc-upload_1.jpg") == 0);
    CHECK(oc_history_item_media(&ct.history.items[0], 1U)[0] == '\0');
    CHECK(oc_history_item_media(&ct.history.items[2], 0U)[0] == '\0');
    oc_ct_free(&ct);
}

static void test_loaded(void)
{
    static fixture f;
    char *text;
    char pending[OC_FIGURE_MARKER_CAPACITY];
    char marker[OC_FIGURE_MARKER_CAPACITY];
    unsigned long id;
    unsigned long seq;
    unsigned int i;
    fixture_init(&f);
    begin_page();
    add_media_user(json, 2UL, "msg-2", "media://inbound/pc.jpg", "image/jpeg");
    add_media_user(json, 3UL, "msg-3", "media://inbound/webp.webp", "image/webp");
    CHECK(merge_page(&f.ct, &f.page));
    /* Loadable: a placeholder with its seq; the webp one is plain. */
    CHECK(oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[0]));
    CHECK(!oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[1]));
    CHECK(!oc_chat_thumbs_wants(&f.thumbs, "", &f.ct.history.items[0]));
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    (void)oc_figure_format_pending(pending, sizeof(pending), 2UL);
    CHECK(text != NULL && strstr(text, pending) != NULL);
    {
        size_t marker_length;
        const char *at;
        at = text != NULL ? strstr(text, pending) : NULL;
        CHECK(at != NULL && oc_figure_parse_pending(at, strlen(at), &seq, &marker_length) && seq == 2UL &&
            strncmp(at + marker_length, oc_text(MSG_HISTORY_IMAGE), strlen(oc_text(MSG_HISTORY_IMAGE))) == 0);
        CHECK(!oc_figure_parse(at, strlen(at), NULL, NULL, NULL));
    }
    /* The clipboard gets "[Image]" only. */
    {
        char plain[1024];
        (void)oc_figure_strip(plain, sizeof(plain), text, strlen(text));
        CHECK(strchr(plain, OC_FIGURE_BEGIN) == NULL && strchr(plain, '?') == NULL);
    }
    free(text);
    /* Loaded: the figure replaces the placeholder, in that chat only. */
    id = oc_chat_thumbs_adopt_loaded(&f.thumbs, "main", &f.ct.history.items[0],
        pixels(160U, 100U, 9), 160U, 100U);
    CHECK(id >= OC_CHAT_THUMBS_REMOTE_ID);
    CHECK(!oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[0]));
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "main", &f.ct.history.items[0]) != NULL);
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "other", &f.ct.history.items[0]) == NULL);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    (void)oc_figure_format(marker, sizeof(marker), id, 100U);
    CHECK(text != NULL && strstr(text, marker) != NULL && strstr(text, pending) == NULL);
    free(text);
    /* A message that now names another picture shows no old one. */
    {
        const char *kept;
        kept = f.ct.history.items[0].media;
        f.ct.history.items[0].media = "media://inbound/other.jpg";
        CHECK(oc_chat_thumbs_for_item(&f.thumbs, "main", &f.ct.history.items[0]) == NULL);
        f.ct.history.items[0].media = kept;
    }
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "main", &f.ct.history.items[0]) != NULL);
    strcpy(f.ct.history.items[0].message_id, "msg-9");
    CHECK(oc_chat_thumbs_for_item(&f.thumbs, "main", &f.ct.history.items[0]) == NULL);
    strcpy(f.ct.history.items[0].message_id, "msg-2");
    /* A failure is remembered: no new attempt, the plain mark. */
    oc_chat_thumbs_clear(&f.thumbs);
    CHECK(oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[0]));
    oc_chat_thumbs_load_failed(&f.thumbs, "main", &f.ct.history.items[0]);
    CHECK(!oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[0]));
    CHECK(oc_chat_thumbs_wants(&f.thumbs, "other", &f.ct.history.items[0]));
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(text != NULL && strchr(text, OC_FIGURE_BEGIN) == NULL);
    free(text);
    /* Another Gateway forgets failures too. */
    oc_chat_thumbs_clear(&f.thumbs);
    CHECK(oc_chat_thumbs_wants(&f.thumbs, "main", &f.ct.history.items[0]));
    /* Room: never push out a picture the shown text names. */
    oc_chat_thumbs_building(&f.thumbs);
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        CHECK(oc_chat_thumbs_adopt_loaded(&f.thumbs, "main", &f.ct.history.items[0],
            pixels(16U, 10U, 1), 16U, 10U) != 0UL);
    }
    /* Just loaded: shown by the next build, not pushed out before. */
    CHECK(!oc_chat_thumbs_room(&f.thumbs));
    oc_chat_thumbs_building(&f.thumbs);
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) oc_chat_thumbs_touch(&f.thumbs, f.thumbs.items[i].id);
    CHECK(!oc_chat_thumbs_room(&f.thumbs));
    CHECK(oc_chat_thumbs_adopt_loaded(&f.thumbs, "main", &f.ct.history.items[0],
        pixels(16U, 10U, 1), 16U, 10U) == 0UL);
    CHECK(oc_chat_thumbs_used(&f.thumbs) == OC_CHAT_THUMBS_CAPACITY);
    oc_chat_thumbs_building(&f.thumbs);
    CHECK(oc_chat_thumbs_room(&f.thumbs));
    fixture_free(&f);
}

/* A picture still in the own entry is shown, so loads never push it out. */
static void test_loaded_keeps_own(void)
{
    static fixture f;
    char *text;
    unsigned int i;
    fixture_init(&f);
    begin_page();
    add_media_user(json, 2UL, "msg-2", "media://inbound/pc.jpg", "image/jpeg");
    CHECK(merge_page(&f.ct, &f.page));
    sent_key(&f, 1UL, "", 2UL, "amiga-ffffffff-66666666-1", OC_CHAT_THUMB_ACCEPTED);
    CHECK(oc_ct_append_own_figure(&f.ct, user_label(), "", 1, 1UL, 64U));
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    free(text);
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY + 2U; i++)
        (void)oc_chat_thumbs_adopt_loaded(&f.thumbs, "main", &f.ct.history.items[0],
            pixels(16U, 10U, 1), 16U, 10U);
    CHECK(oc_chat_thumbs_find(&f.thumbs, 1UL, "main") != NULL);
    fixture_free(&f);
}

/* --- several pictures in one message (0.9.32) ------------------------------ */

/* The own entry and a queued message show every picture, in order. */
static void test_multi_own_and_pending(void)
{
    static fixture f;
    oc_chat_attach attach;
    char first[OC_FIGURE_MARKER_CAPACITY];
    char third[OC_FIGURE_MARKER_CAPACITY];
    char expected[1024];
    unsigned long ids[3];
    unsigned long thumb_ids[3];
    unsigned int heights[3];
    unsigned long group;
    unsigned int slot;
    unsigned int i;
    char *text;
    fixture_init(&f);
    oc_chat_attach_init(&attach, release_png, NULL);
    for (i = 0U; i < 3U; i++)
        CHECK(oc_chat_attach_adopt(&attach, "main", png(), PNG_BYTES, 640UL, 256UL, &ids[i]) ==
            OC_CHAT_ATTACH_OK);
    /* The middle one has no preview (no memory for it): its mark. */
    CHECK(oc_chat_thumbs_adopt(&f.thumbs, ids[0], "main", pixels(160U, 64U, 3), 160U, 64U, 640UL, 256UL));
    CHECK(oc_chat_thumbs_adopt(&f.thumbs, ids[2], "main", pixels(160U, 40U, 5), 160U, 40U, 640UL, 160UL));
    group = oc_chat_attach_commit(&attach, "main");
    CHECK(oc_chat_outbox_enqueue_with(&f.outbox, "main", "drei Bilder", group, 0UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    (void)oc_figure_format(first, sizeof(first), ids[0], 64U);
    (void)oc_figure_format(third, sizeof(third), ids[2], 40U);
    text = oc_ct_contents_with(&f.ct, &f.outbox, "main", &f.thumbs, &attach);
    format(expected, "%s:\ndrei Bilder\n%s%s\n%s\n%s%s\n\n", oc_text(MSG_SPEAKER_USER_QUEUED),
        first, oc_text(MSG_SHOT_MARK), oc_text(MSG_SHOT_MARK), third, oc_text(MSG_SHOT_MARK));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    if (text != NULL && strcmp(text, expected) != 0) printf("got:\n%s\nwanted:\n%s\n", text, expected);
    free(text);
    /* Another chat sees none of them. */
    text = oc_ct_contents_with(&f.ct, &f.outbox, "other", &f.thumbs, &attach);
    CHECK(text == NULL || (strchr(text, OC_FIGURE_BEGIN) == NULL && strstr(text, "drei") == NULL));
    free(text);
    /* Written: the own entry with every picture, in order. */
    for (i = 0U; i < 3U; i++) {
        const oc_chat_thumb *thumb;
        thumb = oc_chat_thumbs_find(&f.thumbs, ids[i], "main");
        thumb_ids[i] = thumb != NULL ? thumb->id : 0UL;
        heights[i] = thumb != NULL ? thumb->height : 0U;
    }
    CHECK(oc_ct_append_own_figures(&f.ct, "Du", "drei Bilder", 3U, thumb_ids, heights) == 1);
    format(expected, "Du:\ndrei Bilder\n%s%s\n%s\n%s%s\n\n", first, oc_text(MSG_SHOT_MARK),
        oc_text(MSG_SHOT_MARK), third, oc_text(MSG_SHOT_MARK));
    CHECK(strcmp(oc_ct_local(&f.ct), expected) == 0);
    oc_ct_local_set(&f.ct, "");
    /* Pictures only, no text. */
    CHECK(oc_ct_append_own_figures(&f.ct, "Du", "", 2U, thumb_ids, heights) == 1);
    format(expected, "Du:\n%s%s\n%s\n\n", first, oc_text(MSG_SHOT_MARK), oc_text(MSG_SHOT_MARK));
    CHECK(strcmp(oc_ct_local(&f.ct), expected) == 0);
    oc_ct_local_set(&f.ct, "");
    CHECK(oc_ct_append_own_figures(&f.ct, "Du", "x", OC_CT_PICTURES_MAX + 1U, thumb_ids, heights) == 0);
    CHECK(oc_ct_append_own_figures(&f.ct, "Du", "x", 2U, NULL, heights) == 0);
    CHECK(strcmp(oc_ct_local(&f.ct), "") == 0);
    oc_chat_attach_clear(&attach);
    fixture_free(&f);
}

/* One user message with `count` image media facts, a key and a text. */
static void add_media_many(char *out, unsigned long seq, const char *id, const char *key,
    const char *text, const char *const *urls, const char *const *types, unsigned int count)
{
    char part[1024];
    unsigned int i;
    strcat(out, out[strlen(out) - 1U] == '[' ? "" : ",");
    format(part, "{\"role\":\"user\",\"content\":\"%s\",\"__openclaw\":{\"seq\":%lu,\"id\":\"%s\",",
        text, seq, id);
    strcat(out, part);
    if (key != NULL) {
        format(part, "\"idempotencyKey\":\"%s\",", key);
        strcat(out, part);
    }
    strcat(out, "\"media\":[");
    for (i = 0U; i < count; i++) {
        format(part, "%s{\"url\":\"%s\",\"contentType\":\"%s\",\"kind\":\"image\",\"width\":640,"
            "\"height\":256}", i != 0U ? "," : "", urls[i], types[i]);
        strcat(out, part);
    }
    strcat(out, "]}}");
}

/* By key: picture i of the message shows the preview sent as picture i. */
static void test_multi_key_match(void)
{
    static fixture f;
    static const char *const urls[3] = {
        "media://inbound/a1.png", "media://inbound/a2.png", "media://inbound/a3.png"
    };
    static const char *const types[3] = { "image/png", "image/png", "image/png" };
    unsigned long ids[3] = { 11UL, 12UL, 13UL };
    char expected[1024];
    char markers[3][OC_FIGURE_MARKER_CAPACITY];
    unsigned int i;
    char *text;
    fixture_init(&f);
    for (i = 0U; i < 3U; i++)
        CHECK(oc_chat_thumbs_adopt(&f.thumbs, ids[i], "main", pixels(160U, 64U, (unsigned char)i),
            160U, (unsigned int)(60U + i), 640UL, 256UL));
    oc_chat_thumbs_sending_message(&f.thumbs, ids, 3U, "", 1UL, 1, "amiga-key-3");
    for (i = 0U; i < 3U; i++) {
        CHECK(oc_chat_thumbs_find(&f.thumbs, ids[i], "main")->index == i);
        CHECK(oc_chat_thumbs_find(&f.thumbs, ids[i], "main")->order ==
            oc_chat_thumbs_find(&f.thumbs, ids[0], "main")->order);
        oc_chat_thumbs_written(&f.thumbs, ids[i], OC_CHAT_THUMB_ACCEPTED);
    }
    begin_page();
    add_media_many(json, 2UL, "msg-2", "amiga-key-3", "", urls, types, 3U);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(f.ct.history.items[0].images == 3U && f.ct.history.items[0].media_count == 3U);
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 3U);
    for (i = 0U; i < 3U; i++) {
        const oc_chat_thumb *thumb;
        thumb = oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], i);
        CHECK(thumb != NULL && thumb->id == ids[i]);
        (void)oc_figure_format(markers[i], sizeof(markers[i]), ids[i], 60U + i);
    }
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 3U) == NULL);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "other", &f.ct.history.items[0], 1U) == NULL);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    format(expected, "%s%s:\n%s%s\n%s%s\n%s%s\n\n", oc_ct_marker(&f.ct), user_label(),
        markers[0], oc_text(MSG_SHOT_MARK), markers[1], oc_text(MSG_SHOT_MARK),
        markers[2], oc_text(MSG_SHOT_MARK));
    CHECK(text != NULL && strcmp(text, expected) == 0);
    if (text != NULL && strcmp(text, expected) != 0) printf("got:\n%s\nwanted:\n%s\n", text, expected);
    free(text);
    /* The same key with fewer images now: the missing picture is not shown. */
    oc_ct_reset_history(&f.ct);
    begin_page();
    add_media_many(json, 2UL, "msg-2", "amiga-key-3", "", urls, types, 2U);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 1U) != NULL);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 2U) == NULL);
    fixture_free(&f);
}

/* Without keys (older Gateways) the first picture decides; the others
 * follow it to the same message and nothing else. */
static void test_multi_rule_match(void)
{
    static fixture f;
    unsigned long ids[2] = { 21UL, 22UL };
    unsigned long other[1] = { 23UL };
    unsigned int i;
    fixture_init(&f);
    for (i = 0U; i < 2U; i++)
        CHECK(oc_chat_thumbs_adopt(&f.thumbs, ids[i], "main", pixels(160U, 64U, 1), 160U, 64U,
            i == 0U ? 640UL : 320UL, i == 0U ? 256UL : 200UL));
    CHECK(oc_chat_thumbs_adopt(&f.thumbs, other[0], "main", pixels(160U, 64U, 2), 160U, 64U,
        640UL, 256UL));
    oc_chat_thumbs_sending_message(&f.thumbs, ids, 2U, "zwei", 1UL, 1, NULL);
    oc_chat_thumbs_sending_message(&f.thumbs, other, 1U, "eins", 1UL, 1, NULL);
    oc_chat_thumbs_written(&f.thumbs, ids[0], OC_CHAT_THUMB_ACCEPTED);
    oc_chat_thumbs_written(&f.thumbs, ids[1], OC_CHAT_THUMB_ACCEPTED);
    oc_chat_thumbs_written(&f.thumbs, other[0], OC_CHAT_THUMB_ACCEPTED);
    begin_page();
    add_user(json, 2UL, "zwei", 2U, 640UL, 256UL);
    add_user(json, 3UL, "eins", 1U, 640UL, 256UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_match(&f.thumbs, "main", &f.ct.history) == 3U);
    CHECK(matched_seq(&f, ids[0], "main") == 2UL && matched_seq(&f, ids[1], "main") == 2UL);
    CHECK(matched_seq(&f, other[0], "main") == 3UL);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 0U)->id == ids[0]);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 1U)->id == ids[1]);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[1], 1U) == NULL);
    /* The message, refreshed with one image less, drops the second. */
    oc_ct_reset_history(&f.ct);
    begin_page();
    add_user(json, 2UL, "zwei", 1U, 640UL, 256UL);
    CHECK(merge_page(&f.ct, &f.page));
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 0U) != NULL);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", &f.ct.history.items[0], 1U) == NULL);
    fixture_free(&f);
}

/* History pictures load one by one: same message id, each its own source. */
static void test_multi_loaded(void)
{
    static fixture f;
    static const char *const urls[3] = {
        "media://inbound/m1.png", "media://inbound/m2.webp", "media://inbound/m3.jpg"
    };
    static const char *const types[3] = { "image/png", "image/webp", "image/jpeg" };
    char pending0[OC_FIGURE_MARKER_CAPACITY];
    char pending2[OC_FIGURE_MARKER_CAPACITY];
    char marker[OC_FIGURE_MARKER_CAPACITY];
    unsigned long seq;
    unsigned long id;
    unsigned int index;
    const oc_history_item *item;
    char *text;
    char *at;
    fixture_init(&f);
    begin_page();
    add_media_many(json, 4UL, "msg-4", NULL, "Bilder", urls, types, 3U);
    CHECK(merge_page(&f.ct, &f.page));
    item = &f.ct.history.items[0];
    CHECK(item->images == 3U && item->media_count == 3U);
    CHECK(strcmp(oc_history_item_media(item, 0U), urls[0]) == 0);
    /* The webp in the middle cannot be decoded: no source, its place kept. */
    CHECK(oc_history_item_media(item, 1U)[0] == '\0');
    CHECK(strcmp(oc_history_item_media(item, 2U), urls[2]) == 0);
    CHECK(oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 0U));
    CHECK(!oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 1U));
    CHECK(oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 2U));
    CHECK(!oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 3U));
    (void)oc_figure_format_pending_at(pending0, sizeof(pending0), 4UL, 0U);
    (void)oc_figure_format_pending_at(pending2, sizeof(pending2), 4UL, 2U);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(text != NULL && strstr(text, pending0) != NULL && strstr(text, pending2) != NULL);
    /* In order: picture 0, the plain mark of 1, picture 2. */
    at = text != NULL ? strstr(text, "Bilder\n") : NULL;
    CHECK(at != NULL && strncmp(at + 7, pending0, strlen(pending0)) == 0);
    at = at != NULL ? strchr(at + 7, '\n') : NULL;
    CHECK(at != NULL && strncmp(at + 1, oc_text(MSG_HISTORY_IMAGE), strlen(oc_text(MSG_HISTORY_IMAGE))) == 0);
    at = at != NULL ? strchr(at + 1, '\n') : NULL;
    CHECK(at != NULL && strncmp(at + 1, pending2, strlen(pending2)) == 0);
    CHECK(at != NULL && oc_figure_parse_pending_at(at + 1, strlen(at + 1), &seq, &index, NULL) &&
        seq == 4UL && index == 2U);
    free(text);
    /* Picture 2 arrives first: only its line changes. */
    id = oc_chat_thumbs_adopt_loaded_at(&f.thumbs, "main", item, 2U, pixels(160U, 90U, 7), 160U, 90U);
    CHECK(id >= OC_CHAT_THUMBS_REMOTE_ID);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", item, 2U)->id == id);
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", item, 0U) == NULL);
    CHECK(oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 0U));
    CHECK(!oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 2U));
    /* No load for a picture without a source. */
    CHECK(oc_chat_thumbs_adopt_loaded_at(&f.thumbs, "main", item, 1U, pixels(4U, 4U, 1), 4U, 4U) == 0UL);
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    (void)oc_figure_format(marker, sizeof(marker), id, 90U);
    CHECK(text != NULL && strstr(text, pending0) != NULL && strstr(text, pending2) == NULL &&
        strstr(text, marker) != NULL);
    free(text);
    /* A failure of picture 0 leaves picture 2 alone. */
    oc_chat_thumbs_load_failed_at(&f.thumbs, "main", item, 0U);
    CHECK(!oc_chat_thumbs_wants_at(&f.thumbs, "main", item, 0U));
    CHECK(oc_chat_thumbs_for_item_at(&f.thumbs, "main", item, 2U) != NULL);
    fixture_free(&f);
    CHECK(live_pixels == 0L);
}

/* prefix followed by number in decimal and suffix (C89: no snprintf). */
static void numbered(char *output, const char *prefix, unsigned int number, const char *suffix)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + number % 10U);
        number /= 10U;
    } while (number != 0U);
    strcpy(output, prefix);
    output += strlen(output);
    while (used > 0U) *output++ = digits[--used];
    strcpy(output, suffix);
}

/* #28: more failing pictures than the old 16-entry ring. After the first
 * pass none is asked for again, however often the view passes over them;
 * a full memory starts no further load at all. */
static void test_failures_kept(void)
{
    static oc_chat_thumbs thumbs;
    static oc_history_item items[OC_CHAT_THUMBS_FAILED_MAX + 4U];
    static char sources[OC_CHAT_THUMBS_FAILED_MAX + 4U][32];
    unsigned int count;
    unsigned int pass;
    unsigned int i;
    unsigned int asked;
    oc_chat_thumbs_init(&thumbs, release_pixels, NULL);
    count = (unsigned int)(sizeof(items) / sizeof(items[0]));
    for (i = 0U; i < count; i++) {
        memset(&items[i], 0, sizeof(items[i]));
        items[i].seq = 100UL + i;
        items[i].images = 1U;
        items[i].media_count = 1U;
        numbered(sources[i], "media://inbound/f", i, ".jpg");
        items[i].media = sources[i];
        numbered(items[i].message_id, "fail-", i, "");
    }
    /* 20 items: the pump's loop, each failure remembered. */
    asked = 0U;
    for (pass = 0U; pass < 4U; pass++)
        for (i = 0U; i < 20U; i++)
            if (oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U)) {
                asked++;
                CHECK(pass == 0U);
                oc_chat_thumbs_load_failed_at(&thumbs, "main", &items[i], 0U);
            }
    CHECK(asked == 20U);
    CHECK(thumbs.failed_count == 20U);
    /* The same failure twice takes one entry. */
    oc_chat_thumbs_load_failed_at(&thumbs, "main", &items[0], 0U);
    CHECK(thumbs.failed_count == 20U);
    /* Another chat has failures of its own. */
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "other", &items[0], 0U));
    /* Fill the memory: the oldest failure is still known, and nothing
     * new is asked for once it is full. */
    for (i = 20U; i < OC_CHAT_THUMBS_FAILED_MAX; i++) {
        CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U));
        oc_chat_thumbs_load_failed_at(&thumbs, "main", &items[i], 0U);
    }
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX);
    for (i = 0U; i < count; i++) CHECK(!oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U));
    oc_chat_thumbs_load_failed_at(&thumbs, "main", &items[count - 1U], 0U);
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX);
    CHECK(!oc_chat_thumbs_wants_at(&thumbs, "main", &items[0], 0U));
    /* Another Gateway starts over. */
    oc_chat_thumbs_clear(&thumbs);
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[0], 0U));
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[count - 1U], 0U));
}

/*
 * #28: a start that found no memory or worker process is not the picture's
 * failure. It never enters the failure memory (also not when that is one
 * short of full or full), it asks to wait a bounded, growing, never zero
 * time (no busy retry), and after the wait the same pictures are asked for
 * again in their order; a refused request is remembered as before.
 */
static void test_deferred_start(void)
{
    static oc_chat_thumbs thumbs;
    static oc_history_item items[OC_CHAT_THUMBS_FAILED_MAX + 4U];
    static char sources[OC_CHAT_THUMBS_FAILED_MAX + 4U][32];
    unsigned int count;
    unsigned int deferred;
    unsigned int pass;
    unsigned int i;
    unsigned long wait;
    unsigned long last;
    unsigned int asked;
    oc_chat_thumbs_init(&thumbs, release_pixels, NULL);
    count = (unsigned int)(sizeof(items) / sizeof(items[0]));
    for (i = 0U; i < count; i++) {
        memset(&items[i], 0, sizeof(items[i]));
        items[i].seq = 500UL + i;
        items[i].images = 1U;
        items[i].media_count = 1U;
        numbered(sources[i], "media://inbound/d", i, ".jpg");
        items[i].media = sources[i];
        numbered(items[i].message_id, "defer-", i, "");
    }
    /* The pump over 20 pictures while every start is deferred: the first
     * wanted one is tried, the pump waits, nothing is remembered. */
    deferred = 0U;
    last = 0UL;
    for (pass = 0U; pass < 40U; pass++) {
        asked = 0U;
        for (i = 0U; i < 20U; i++) {
            if (!oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U)) continue;
            asked++;
            wait = oc_chat_thumbs_start_ended(&thumbs, "main", &items[i], 0U,
                OC_CHAT_THUMBS_START_DEFERRED, &deferred);
            CHECK(i == 0U);
            CHECK(wait >= OC_CHAT_THUMBS_RETRY_MIN && wait <= OC_CHAT_THUMBS_RETRY_MAX);
            CHECK(wait >= last);
            last = wait;
            if (wait != 0UL) break;
        }
        CHECK(asked == 1U);
    }
    CHECK(thumbs.failed_count == 0U);
    CHECK(deferred == OC_CHAT_THUMBS_DEFERRED_MAX);
    CHECK(last == OC_CHAT_THUMBS_RETRY_MAX);
    /* Growth: 1 s, 2 s, 4 s ... capped. */
    deferred = 0U;
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_DEFERRED, &deferred) == OC_CHAT_THUMBS_RETRY_MIN);
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_DEFERRED, &deferred) == 2UL * OC_CHAT_THUMBS_RETRY_MIN);
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_DEFERRED, &deferred) == 4UL * OC_CHAT_THUMBS_RETRY_MIN);
    /* A start that runs resets the wait; the picture stays wanted until
     * its load ends. */
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_STARTED, &deferred) == 0UL);
    CHECK(deferred == 0U);
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_DEFERRED, &deferred) == OC_CHAT_THUMBS_RETRY_MIN);
    CHECK(thumbs.failed_count == 0U);
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[0], 0U));
    /* Refused: remembered, no wait, the pump goes on with the next. */
    deferred = 3U;
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[0], 0U,
        OC_CHAT_THUMBS_START_REFUSED, &deferred) == 0UL);
    CHECK(thumbs.failed_count == 1U && deferred == 3U);
    CHECK(!oc_chat_thumbs_wants_at(&thumbs, "main", &items[0], 0U));
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[1], 0U));
    /* One short of full: deferred starts of every other picture leave the
     * last place free for a real failure. */
    for (i = 1U; i < OC_CHAT_THUMBS_FAILED_MAX - 1U; i++)
        oc_chat_thumbs_load_failed_at(&thumbs, "main", &items[i], 0U);
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX - 1U);
    for (i = OC_CHAT_THUMBS_FAILED_MAX - 1U; i < count; i++) {
        CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U));
        CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[i], 0U,
            OC_CHAT_THUMBS_START_DEFERRED, &deferred) != 0UL);
    }
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX - 1U);
    for (i = OC_CHAT_THUMBS_FAILED_MAX - 1U; i < count; i++)
        CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U));
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[count - 1U], 0U,
        OC_CHAT_THUMBS_START_REFUSED, &deferred) == 0UL);
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX);
    /* Full: nothing is wanted, so the pump starts nothing and arms no
     * timer (no polling); a stray deferred start changes nothing. */
    asked = 0U;
    for (i = 0U; i < count; i++)
        if (oc_chat_thumbs_wants_at(&thumbs, "main", &items[i], 0U)) asked++;
    CHECK(asked == 0U);
    CHECK(oc_chat_thumbs_start_ended(&thumbs, "main", &items[1], 0U,
        OC_CHAT_THUMBS_START_DEFERRED, &deferred) != 0UL);
    CHECK(thumbs.failed_count == OC_CHAT_THUMBS_FAILED_MAX);
    oc_chat_thumbs_clear(&thumbs);
    CHECK(oc_chat_thumbs_wants_at(&thumbs, "main", &items[0], 0U));
}

/* A message naming more pictures than are listed shows the rest's count. */
static void test_multi_many(void)
{
    static fixture f;
    char *text;
    char count[64];
    unsigned int lines;
    const char *at;
    fixture_init(&f);
    begin_page();
    add_user(json, 2UL, "viele", OC_CHAT_MEDIA_PER_MESSAGE + 3U, 0UL, 0UL);
    CHECK(merge_page(&f.ct, &f.page));
    text = oc_ct_contents(&f.ct, &f.outbox, "main", &f.thumbs);
    CHECK(text != NULL);
    lines = 0U;
    for (at = text; at != NULL && (at = strstr(at, oc_text(MSG_HISTORY_IMAGE))) != NULL; at++) lines++;
    CHECK(lines == OC_CHAT_MEDIA_PER_MESSAGE);
    CHECK(oc_text_format(count, sizeof(count), MSG_HISTORY_IMAGES, "3", NULL));
    CHECK(text != NULL && strstr(text, count) != NULL);
    free(text);
    fixture_free(&f);
}

/* The pending marker of a later picture. */
static void test_multi_pending_marker(void)
{
    char marker[OC_FIGURE_MARKER_CAPACITY];
    unsigned long seq;
    unsigned int index;
    size_t length;
    CHECK(oc_figure_format_pending_at(marker, sizeof(marker), 7UL, 0U) != 0U);
    CHECK(strcmp(marker, "\036?7\037") == 0);
    CHECK(oc_figure_format_pending_at(marker, sizeof(marker), 4294967295UL, 3U) != 0U);
    CHECK(strcmp(marker, "\036?4294967295.3\037") == 0);
    CHECK(oc_figure_parse_pending_at(marker, strlen(marker), &seq, &index, &length) &&
        seq == 4294967295UL && index == 3U && length == strlen(marker));
    /* The 0.9.31 reader of the same line still finds the seq. */
    CHECK(oc_figure_parse_pending(marker, strlen(marker), &seq, NULL) && seq == 4294967295UL);
    CHECK(oc_figure_format_pending_at(marker, sizeof(marker), 7UL, OC_FIGURE_INDEX_MAX + 1U) == 0U);
    CHECK(!oc_figure_parse_pending_at("\036?7.0\037", 5U, &seq, &index, NULL));
    CHECK(!oc_figure_parse_pending_at("\036?7.\037", 5U, &seq, &index, NULL));
    CHECK(!oc_figure_parse_pending_at("\036?7.64\037", 7U, &seq, &index, NULL));
    CHECK(!oc_figure_parse_pending_at("\036?7.2x\037", 7U, &seq, &index, NULL));
    CHECK(oc_figure_parse_pending_at("\036?7.63\037", 7U, &seq, &index, NULL) && index == 63U);
    /* Stripped for the clipboard like the first picture's marker. */
    CHECK(oc_figure_stripped_length("\036?7.2\037[Bild]", 12U) == 6U);
}

int main(void)
{
    oc_text_reset();
    test_figure();
    test_cache_bounds();
    test_drafts();
    test_history_images();
    test_match_single();
    test_match_consecutive();
    test_match_unsafe();
    test_own_and_pending();
    test_refresh_same_text();
    test_real_wire_decode();
    test_real_wire_match();
    test_multi_own_and_pending();
    test_multi_key_match();
    test_multi_rule_match();
    test_multi_loaded();
    test_multi_many();
    test_multi_pending_marker();
    test_real_wire_no_guess();
    test_media_refs();
    test_loaded();
    test_loaded_keeps_own();
    test_failures_kept();
    test_deferred_start();
    CHECK(live_pixels == 0L);
    if (failures != 0U) {
        printf("oc_chat_thumbs: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_chat_thumbs tests passed (%u checks)\n", checks);
    return 0;
}
