/*
 * The masked Gateway token field (1.0.20, #35):
 *   - the gadget only ever holds mask characters, the token is kept apart;
 *   - typing (insert and replace mode, also a typed mask character),
 *     Backspace/Del and their whole-run forms, a block delete, Right-Amiga-X
 *     and Return give the token the gadget's edit would give in the clear;
 *   - fail closed: any other result is understood only when it cannot be
 *     read two ways (an empty field, the whole field replaced without a
 *     mask character); a partial paste (it may hold mask characters, so
 *     "abcd" with bc replaced by "*X" must not become abXd), an undo to
 *     another length or two new runs are refused and leave token and gadget
 *     as they were;
 *   - text that reached the gadget without the hook is taken over only in
 *     the same two cases, any mix wipes the token; edits are in place and
 *     wipe what they leave behind; the capacity is never exceeded.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_secret_field.h"

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL line %d: %s\n", line, text);
    }
}

#define CAP 193U

/*
 * The model of a string gadget: the shown text is always the mask of the
 * hidden one; an edit builds the planned result from the shown text the
 * way Intuition does and hands it to the hook logic.
 */
typedef struct field {
    char hidden[CAP];
    char shown[CAP];
    size_t cursor;
} field;

static void field_init(field *f, const char *token)
{
    memset(f, 0, sizeof(*f));
    strcpy(f->hidden, token);
    oc_secret_field_mask(f->shown, sizeof(f->shown), f->hidden);
    f->cursor = strlen(f->shown);
}

static int all_masked(const field *f)
{
    return oc_secret_field_masked(f->shown, f->hidden);
}

/* Replaces [from, from + deleted) of the shown text with text; the cursor
 * then stands at cursor. Returns the hook's verdict, applied like
 * Intuition (SGA_USE cleared: the old contents stay). */
static int field_edit(field *f, size_t from, size_t deleted, const char *text, size_t cursor,
    oc_secret_field_op op)
{
    char planned[CAP];
    size_t length;
    size_t inserted;
    length = strlen(f->shown);
    inserted = strlen(text);
    memcpy(planned, f->shown, from);
    memcpy(planned + from, text, inserted);
    memcpy(planned + from + inserted, f->shown + from + deleted, length - from - deleted + 1U);
    if (!oc_secret_field_edit(f->hidden, sizeof(f->hidden), planned, strlen(planned), cursor, op))
        return 0;
    strcpy(f->shown, planned);
    f->cursor = cursor;
    return 1;
}

static void type_text(field *f, const char *text)
{
    while (*text != '\0') {
        char one[2];
        one[0] = *text++;
        one[1] = '\0';
        CHECK(field_edit(f, f->cursor, 0U, one, f->cursor + 1U, OC_SECRET_FIELD_INSERT));
    }
}

static void test_mask(void)
{
    char out[8];
    CHECK(oc_secret_field_masked("", ""));
    CHECK(oc_secret_field_masked("***", "abc"));
    CHECK(!oc_secret_field_masked("**", "abc"));
    CHECK(!oc_secret_field_masked("****", "abc"));
    CHECK(!oc_secret_field_masked("*b*", "abc"));
    CHECK(!oc_secret_field_masked(NULL, "abc"));
    oc_secret_field_mask(out, sizeof(out), "secret");
    CHECK(strcmp(out, "******") == 0);
    oc_secret_field_mask(out, 4U, "secret");
    CHECK(strcmp(out, "***") == 0);
    oc_secret_field_mask(out, sizeof(out), NULL);
    CHECK(out[0] == '\0');
}

static void test_typing(void)
{
    field f;
    field_init(&f, "");
    type_text(&f, "tok3n-AB");
    CHECK(strcmp(f.hidden, "tok3n-AB") == 0);
    CHECK(strcmp(f.shown, "********") == 0);
    CHECK(strchr(f.shown, 't') == NULL);
    /* In the middle, and a mask character as part of the token. */
    f.cursor = 3U;
    type_text(&f, "*x");
    CHECK(strcmp(f.hidden, "tok*x3n-AB") == 0);
    CHECK(all_masked(&f));
    /* At the start. */
    f.cursor = 0U;
    type_text(&f, "Q");
    CHECK(strcmp(f.hidden, "Qtok*x3n-AB") == 0);
    /* Replace mode: over a character and past the end. */
    CHECK(field_edit(&f, 1U, 1U, "T", 2U, OC_SECRET_FIELD_REPLACE));
    CHECK(strcmp(f.hidden, "QTok*x3n-AB") == 0);
    CHECK(field_edit(&f, 11U, 0U, "!", 12U, OC_SECRET_FIELD_REPLACE));
    CHECK(strcmp(f.hidden, "QTok*x3n-AB!") == 0);
    CHECK(all_masked(&f));
}

static void test_deleting(void)
{
    field f;
    field_init(&f, "abcdefgh");
    /* Backspace at 3 removes c; Del at 3 removes d. */
    CHECK(field_edit(&f, 2U, 1U, "", 2U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "abdefgh") == 0);
    CHECK(field_edit(&f, 2U, 1U, "", 2U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "abefgh") == 0);
    /* Shift-Del: to the end; Shift-Backspace: to the start. */
    CHECK(field_edit(&f, 4U, 2U, "", 4U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "abef") == 0);
    CHECK(field_edit(&f, 0U, 2U, "", 0U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "ef") == 0);
    CHECK(all_masked(&f));
    /* Block delete of a marked run in the middle. */
    field_init(&f, "0123456789");
    CHECK(field_edit(&f, 3U, 4U, "", 3U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "012789") == 0);
    /* Right-Amiga-X. */
    CHECK(field_edit(&f, 0U, 6U, "", 0U, OC_SECRET_FIELD_OTHER));
    CHECK(f.hidden[0] == '\0' && f.shown[0] == '\0');
    /* A delete whose cursor cannot be right is refused, nothing changes. */
    field_init(&f, "abcd");
    CHECK(!field_edit(&f, 3U, 1U, "", 4U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "abcd") == 0 && strcmp(f.shown, "****") == 0);
}

static void test_other(void)
{
    field f;
    char planned[CAP];
    /* Return and cursor moves keep the token. */
    field_init(&f, "keep");
    CHECK(field_edit(&f, 0U, 0U, "", 1U, OC_SECRET_FIELD_KEEP));
    CHECK(strcmp(f.hidden, "keep") == 0);
    /* A paste into an empty field, and over the whole field. */
    field_init(&f, "");
    CHECK(field_edit(&f, 0U, 0U, "0123456789abcdef", 16U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "0123456789abcdef") == 0);
    CHECK(all_masked(&f));
    field_init(&f, "ab");
    CHECK(field_edit(&f, 0U, 2U, "XYZ", 3U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "XYZ") == 0 && strcmp(f.shown, "***") == 0);
    /* The review's case: bc of abcd replaced by "*X" shows "**X*", just
     * like X over c would; refused, never stored as abXd. */
    field_init(&f, "abcd");
    CHECK(!field_edit(&f, 1U, 2U, "*X", 3U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abcd") == 0 && strcmp(f.shown, "****") == 0);
    CHECK(!field_edit(&f, 2U, 1U, "X", 3U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abcd") == 0);
    /* A paste at the end or over a part: refused alike. */
    field_init(&f, "ab");
    CHECK(!field_edit(&f, 2U, 0U, "CDE", 5U, OC_SECRET_FIELD_OTHER));
    CHECK(!field_edit(&f, 1U, 1U, "xy", 3U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "ab") == 0 && all_masked(&f));
    /* Mask characters pasted over mask characters: refused. */
    field_init(&f, "abcd");
    CHECK(!field_edit(&f, 1U, 2U, "**", 3U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abcd") == 0);
    /* An insert that does not fit the cursor: refused. */
    field_init(&f, "ab");
    CHECK(!field_edit(&f, 1U, 0U, "Z", 0U, OC_SECRET_FIELD_INSERT));
    CHECK(strcmp(f.hidden, "ab") == 0);
    /* A typed character with a foreign one elsewhere: refused. */
    field_init(&f, "abc");
    strcpy(planned, "q***Z");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 5U, 5U, OC_SECRET_FIELD_INSERT));
    strcpy(planned, "q**");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 3U, 3U, OC_SECRET_FIELD_KEEP));
    strcpy(planned, "q*");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 2U, 2U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(f.hidden, "abc") == 0);
    /* Undo to the masked old contents of another length: refused. */
    strcpy(planned, "*****");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 5U, 5U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abc") == 0 && strcmp(planned, "*****") == 0);
    /* Two separate new runs: refused. */
    strcpy(planned, "x***y");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 5U, 5U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abc") == 0 && strcmp(planned, "x***y") == 0);
    /* More kept characters than there were: refused. */
    strcpy(planned, "****z");
    CHECK(!oc_secret_field_edit(f.hidden, sizeof(f.hidden), planned, 5U, 5U, OC_SECRET_FIELD_OTHER));
    CHECK(strcmp(f.hidden, "abc") == 0);
}

/* Edits are in place; what a shorter token leaves behind is wiped. */
static void test_wipe(void)
{
    char hidden[16];
    char planned[16];
    size_t i;
    memset(hidden, 'Z', sizeof(hidden));
    strcpy(hidden, "abcdefgh");
    strcpy(planned, "**");
    CHECK(oc_secret_field_edit(hidden, sizeof(hidden), planned, 2U, 2U, OC_SECRET_FIELD_DELETE));
    CHECK(strcmp(hidden, "ab") == 0);
    for (i = 2U; i <= 8U; i++) CHECK(hidden[i] == '\0');
    CHECK(hidden[9] == 'Z');
    strcpy(planned, "");
    CHECK(oc_secret_field_edit(hidden, sizeof(hidden), planned, 0U, 0U, OC_SECRET_FIELD_OTHER));
    CHECK(hidden[0] == '\0' && hidden[1] == '\0' && hidden[2] == '\0');
    memset(hidden, 'Q', sizeof(hidden));
    oc_secret_field_wipe(hidden, sizeof(hidden));
    for (i = 0U; i < sizeof(hidden); i++) CHECK(hidden[i] == '\0');
    oc_secret_field_wipe(NULL, 4U);
}

static void test_capacity(void)
{
    char hidden[8];
    char planned[16];
    strcpy(hidden, "abcdef");
    strcpy(planned, "*******");
    /* Seven characters fit in eight bytes. */
    CHECK(oc_secret_field_edit(hidden, sizeof(hidden), planned, 7U, 7U, OC_SECRET_FIELD_INSERT));
    CHECK(strcmp(hidden, "abcdef*") == 0 && strcmp(planned, "*******") == 0);
    strcpy(hidden, "abcdefg");
    strcpy(planned, "*******h");
    CHECK(!oc_secret_field_edit(hidden, sizeof(hidden), planned, 8U, 8U, OC_SECRET_FIELD_INSERT));
    CHECK(strcmp(hidden, "abcdefg") == 0);
    CHECK(!oc_secret_field_edit(NULL, sizeof(hidden), planned, 1U, 1U, OC_SECRET_FIELD_INSERT));
    CHECK(!oc_secret_field_edit(hidden, 0U, planned, 1U, 1U, OC_SECRET_FIELD_INSERT));
    CHECK(!oc_secret_field_edit(hidden, 4096U, planned, 1U, 1U, OC_SECRET_FIELD_INSERT));
    /* A hidden text longer than its capacity says is refused. */
    CHECK(!oc_secret_field_edit(hidden, 4U, planned, 1U, 1U, OC_SECRET_FIELD_INSERT));
}

static void test_sync(void)
{
    char hidden[CAP];
    size_t i;
    strcpy(hidden, "abc");
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "***") == 0);
    CHECK(strcmp(hidden, "abc") == 0);
    /* No hook at all: everything typed in the clear, also over a token. */
    hidden[0] = '\0';
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "plain") == 1);
    CHECK(strcmp(hidden, "plain") == 0);
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "other") == 1);
    CHECK(strcmp(hidden, "other") == 0);
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "") == 1);
    CHECK(hidden[0] == '\0');
    /* Pasted past the hook into a token: cannot be told apart, wiped. */
    strcpy(hidden, "abc");
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "***def") == 2);
    for (i = 0U; i < sizeof(hidden); i++) CHECK(hidden[i] == '\0');
    strcpy(hidden, "abcd");
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "**X*") == 2);
    CHECK(hidden[0] == '\0');
    strcpy(hidden, "abc");
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), "*") == 2);
    CHECK(hidden[0] == '\0' && hidden[1] == '\0' && hidden[2] == '\0');
    /* Longer than the token may be: wiped. */
    {
        char small[4];
        strcpy(small, "ab");
        CHECK(oc_secret_field_sync(small, sizeof(small), "wxyz") == 2);
        CHECK(small[0] == '\0' && small[3] == '\0');
    }
    strcpy(hidden, "abc");
    CHECK(oc_secret_field_sync(hidden, sizeof(hidden), NULL) == 1);
    CHECK(hidden[0] == '\0');
    CHECK(oc_secret_field_sync(NULL, 4U, "x") == 0);
}

/*
 * The token field's edit hook, key by key as Intuition runs it (#129): the
 * hook first takes over text that reached the gadget without it, by
 * syncing the hidden token with the gadget's text before this edit
 * (StringInfo->Buffer), then applies the planned edit (WorkBuffer).
 * SGWork->PrevBuffer is no such text: it is the undo copy, the text when
 * the gadget became active, and stays so for the whole activation. Synced
 * against it, every second key read as a cleared field and wiped the
 * token (1.0.20 to 1.0.26: a typed token never reached the Gateway).
 */
typedef struct gadget {
    char hidden[CAP];
    char buffer[CAP];   /* StringInfo->Buffer: what the gadget shows */
    char undo[CAP];     /* SGWork->PrevBuffer: the text at activation */
    size_t cursor;
} gadget;

static void gadget_activate(gadget *g)
{
    strcpy(g->undo, g->buffer);
    g->cursor = strlen(g->buffer);
}

/* One key; before is the text the hook syncs with. Returns 1 when the
 * gadget took the edit (SGA_USE), as the hook in openclaw_prefs.c does. */
static int gadget_key(gadget *g, const char *before, const char *typed, size_t deleted,
    oc_secret_field_op op)
{
    char work[CAP];
    size_t from;
    int synced;
    synced = oc_secret_field_sync(g->hidden, sizeof(g->hidden), before);
    if (synced == 2) {
        g->buffer[0] = '\0';
        g->cursor = 0U;
        return 0;
    }
    from = op == OC_SECRET_FIELD_DELETE ? g->cursor - deleted : g->cursor;
    memcpy(work, g->buffer, from);
    strcpy(work + from, typed);
    strcat(work, g->buffer + from + deleted);
    if (!oc_secret_field_edit(g->hidden, sizeof(g->hidden), work, strlen(work),
            from + strlen(typed), op)) {
        if (synced == 1) oc_secret_field_mask(g->buffer, sizeof(g->buffer), g->hidden);
        g->cursor = strlen(g->buffer);
        return 0;
    }
    strcpy(g->buffer, work);
    g->cursor = from + strlen(typed);
    return 1;
}

static void test_hook_sequence(void)
{
    static const char token[] = "0123456789abcdef0123456789abcdef";
    gadget g;
    size_t i;
    char one[2];
    /* Typed into the empty field of a first start: all 32 characters. */
    memset(&g, 0, sizeof(g));
    gadget_activate(&g);
    one[1] = '\0';
    for (i = 0U; token[i] != '\0'; i++) {
        one[0] = token[i];
        CHECK(gadget_key(&g, g.buffer, one, 0U, OC_SECRET_FIELD_INSERT));
    }
    CHECK(strcmp(g.hidden, token) == 0);
    CHECK(strlen(g.buffer) == 32U && oc_secret_field_masked(g.buffer, g.hidden));
    CHECK(strpbrk(g.buffer, "0123456789abcdef") == NULL);
    /* Backspace in the same activation removes only the last character. */
    CHECK(gadget_key(&g, g.buffer, "", 1U, OC_SECRET_FIELD_DELETE));
    CHECK(strlen(g.hidden) == 31U && strncmp(g.hidden, token, 31U) == 0);
    CHECK(oc_secret_field_masked(g.buffer, g.hidden));
    /* Activated again (the mask is shown) and typed on. */
    gadget_activate(&g);
    one[0] = 'f';
    CHECK(gadget_key(&g, g.buffer, one, 0U, OC_SECRET_FIELD_INSERT));
    CHECK(strcmp(g.hidden, token) == 0);
    /* The 1.0.26 defect: synced with the undo copy, the second key wipes. */
    memset(&g, 0, sizeof(g));
    gadget_activate(&g);
    one[0] = 'a';
    CHECK(gadget_key(&g, g.undo, one, 0U, OC_SECRET_FIELD_INSERT));
    one[0] = 'b';
    CHECK(!gadget_key(&g, g.undo, one, 0U, OC_SECRET_FIELD_INSERT));
    CHECK(g.hidden[0] == '\0' && g.buffer[0] == '\0');
}

int main(void)
{
    test_mask();
    test_typing();
    test_deleting();
    test_other();
    test_wipe();
    test_capacity();
    test_sync();
    test_hook_sequence();
    if (failures != 0U) {
        printf("oc_secret_field: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_secret_field tests passed (%u checks)\n", checks);
    return 0;
}
