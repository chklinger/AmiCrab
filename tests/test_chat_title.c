#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_title.h"
#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_text.h"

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

#define NEW_A "agent:main:ios-amiga-00112233445566778899aabbccddeeff"
#define NEW_B "agent:main:ios-amiga-ffeeddccbbaa99887766554433221100"
#define OLD_C "agent:main:amiga-00112233445566778899aabbccddeeff"

#define TOKENS 1024U
static oc_json_token tokens[TOKENS];
static oc_chat_session_entry page[16];
static oc_session_roster roster;
static char json[4096];

/* sessions.list response with the given rows, decoded into page. */
static unsigned int decode(const char *rows)
{
    unsigned int count;
    oc_chat_sessions_page facts;
    snprintf(json, sizeof(json),
        "{\"type\":\"res\",\"id\":\"7\",\"ok\":true,\"payload\":{\"sessions\":[%s]}}", rows);
    count = 0U;
    if (oc_chat_decode_sessions_page(json, strlen(json), "7", tokens, TOKENS, page, 16U, &count,
            &facts) != OC_OK)
        return 999U;
    return count;
}

static const oc_chat_session_entry *in_roster(const char *key)
{
    unsigned int i;
    for (i = 0U; i < roster.count; i++)
        if (strcmp(roster.entries[i].key, key) == 0) return &roster.entries[i];
    return NULL;
}

static void load_roster(const char *rows)
{
    unsigned int count;
    oc_chat_sessions_page facts;
    memset(&facts, 0, sizeof(facts));
    count = decode(rows);
    oc_session_roster_reset(&roster);
    oc_session_roster_merge(&roster, page, count, &facts, 0);
}

static void test_keys(void)
{
    unsigned char random[16];
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned int i;
    /* The Gateway's autoTitleSessionKind: dashboard:, ios-, node- after the agent. */
    CHECK(oc_chat_title_key(NEW_A));
    CHECK(oc_chat_title_key("agent:ops:ios-6f1c2a9e-0000-4000-8000-000000000000"));
    CHECK(oc_chat_title_key("agent:main:dashboard:6f1c2a9e"));
    CHECK(oc_chat_title_key("agent:main:node-1234567890ab"));
    CHECK(oc_chat_title_key("AGENT:Main:IOS-abc"));
    CHECK(oc_chat_title_key("ios-amiga-0011"));
    CHECK(!oc_chat_title_key(OLD_C));
    CHECK(!oc_chat_title_key("agent:main:main"));
    CHECK(!oc_chat_title_key("main"));
    CHECK(!oc_chat_title_key("agent:main:telegram:direct:42"));
    CHECK(!oc_chat_title_key("agent:main:subagent:ios-x"));
    CHECK(!oc_chat_title_key("agent::ios-x"));
    CHECK(!oc_chat_title_key("agent:main:ios-"));
    CHECK(!oc_chat_title_key("agent:main:dashboard:"));
    CHECK(!oc_chat_title_key("agent:main:iosx-1"));
    CHECK(!oc_chat_title_key(""));
    CHECK(!oc_chat_title_key(NULL));
    /* A new Amiga chat key is one the Gateway names. */
    for (i = 0U; i < 16U; i++) random[i] = (unsigned char)(i * 17U);
    CHECK(oc_chat_new_session_key(key, sizeof(key), "agent:ops:amiga-0a", random) == OC_OK);
    CHECK(strcmp(key, "agent:ops:ios-amiga-00112233445566778899aabbccddeeff") == 0);
    CHECK(oc_chat_title_key(key));
    CHECK(oc_chat_new_session_key(key, sizeof(key), "main", random) == OC_OK);
    CHECK(oc_chat_title_key(key));
}

static void test_decode_flags(void)
{
    unsigned int count;
    count = decode(
        "{\"key\":\"" NEW_A "\",\"derivedTitle\":\"Wie spaet ist es\"},"
        "{\"key\":\"" NEW_B "\",\"displayName\":\"Uhrzeit in Berlin\",\"derivedTitle\":\"x\"},"
        "{\"key\":\"" OLD_C "\",\"label\":\"Mein Chat\",\"displayName\":\"Auto\"},"
        "{\"key\":\"agent:main:a\",\"label\":\"agent:main:a\",\"derivedTitle\":\"Vorschau\"},"
        "{\"key\":\"agent:main:b\",\"label\":\"  \",\"displayName\":\"Name\"},"
        "{\"key\":\"agent:main:c\"}");
    CHECK(count == 6U);
    /* derivedTitle is a preview: titled, not named. */
    CHECK((page[0].flags & OC_CHAT_SESSION_TITLED) != 0U);
    CHECK((page[0].flags & OC_CHAT_SESSION_NAMED) == 0U);
    CHECK(strcmp(page[0].label, "Wie spaet ist es") == 0);
    CHECK((page[1].flags & OC_CHAT_SESSION_NAMED) != 0U);
    CHECK(strcmp(page[1].label, "Uhrzeit in Berlin") == 0);
    /* An explicit label wins over the automatic displayName. */
    CHECK((page[2].flags & OC_CHAT_SESSION_NAMED) != 0U);
    CHECK(strcmp(page[2].label, "Mein Chat") == 0);
    /* A label repeating the key is no name; the preview shows. */
    CHECK((page[3].flags & OC_CHAT_SESSION_NAMED) == 0U);
    CHECK(strcmp(page[3].label, "Vorschau") == 0);
    CHECK((page[4].flags & OC_CHAT_SESSION_NAMED) != 0U);
    CHECK(strcmp(page[4].label, "Name") == 0);
    CHECK((page[5].flags & (OC_CHAT_SESSION_NAMED | OC_CHAT_SESSION_TITLED)) == 0U);
}

static void test_watch_flow(void)
{
    oc_chat_title title;
    unsigned int count;
    oc_chat_title_init(&title);
    load_roster("{\"key\":\"agent:main:main\"},{\"key\":\"" NEW_A "\"},{\"key\":\"" NEW_B "\"}");
    CHECK(roster.count == 3U);
    /* Not named yet: the first message arms a watch, no check is due yet. */
    CHECK(oc_chat_title_sent(&title, NEW_A, in_roster(NEW_A), 100UL));
    CHECK(oc_chat_title_count(&title) == 1U);
    CHECK(title.armed == 1UL);
    CHECK(!oc_chat_title_due(&title, 100UL));
    CHECK(!oc_chat_title_due(&title, 100UL + OC_CHAT_TITLE_FIRST_S - 1UL));
    CHECK(oc_chat_title_due(&title, 100UL + OC_CHAT_TITLE_FIRST_S));
    /* A second message keeps the schedule and adds no watch. */
    CHECK(oc_chat_title_sent(&title, NEW_A, in_roster(NEW_A), 105UL));
    CHECK(oc_chat_title_count(&title) == 1U && title.armed == 1UL);
    /* The run ended: checked shortly after. */
    oc_chat_title_run_end(&title, NEW_A, 110UL);
    CHECK(!oc_chat_title_due(&title, 111UL));
    CHECK(oc_chat_title_due(&title, 110UL + OC_CHAT_TITLE_AFTER_END_S));
    /* Another chat's end changes nothing. */
    oc_chat_title_run_end(&title, NEW_B, 110UL);
    CHECK(oc_chat_title_count(&title) == 1U);
    oc_chat_title_check_started(&title, 112UL);
    CHECK(title.checked == 1UL && title.watches[0].checks == 1U);
    CHECK(!oc_chat_title_due(&title, 112UL));
    /* Still only the preview: the watch stays, the roster is not touched. */
    count = decode("{\"key\":\"" NEW_A "\",\"derivedTitle\":\"Hallo\",\"titlePending\":true},"
        "{\"key\":\"agent:main:other\",\"label\":\"Neu\"}");
    CHECK(!oc_chat_title_apply(&title, &roster, page, count));
    CHECK(oc_chat_title_count(&title) == 1U);
    CHECK(roster.count == 3U);
    CHECK((in_roster(NEW_A)->flags & OC_CHAT_SESSION_TITLED) == 0U);
    /* Retry after the backoff. */
    CHECK(!oc_chat_title_due(&title, 112UL + oc_chat_title_retry_s(1U) - 1UL));
    CHECK(oc_chat_title_due(&title, 112UL + oc_chat_title_retry_s(1U)));
    oc_chat_title_check_started(&title, 117UL);
    /* The Gateway saved its title: the row is renamed in place. */
    count = decode("{\"key\":\"agent:main:other\",\"label\":\"Neu\"},"
        "{\"key\":\"" NEW_A "\",\"displayName\":\"Wetter in Berlin\",\"derivedTitle\":\"Hallo\"}");
    CHECK(oc_chat_title_apply(&title, &roster, page, count));
    CHECK(oc_chat_title_count(&title) == 0U);
    CHECK(title.named == 1UL);
    CHECK(strcmp(in_roster(NEW_A)->label, "Wetter in Berlin") == 0);
    CHECK((in_roster(NEW_A)->flags & (OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_NAMED)) ==
        (OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_NAMED));
    /* Order and membership of the roster are unchanged. */
    CHECK(roster.count == 3U);
    CHECK(strcmp(roster.entries[1].key, NEW_A) == 0);
    CHECK(in_roster("agent:main:other") == NULL);
    CHECK(!oc_chat_title_due(&title, 999UL));
    /* Named now: later messages start nothing (no further Gateway title). */
    CHECK(!oc_chat_title_sent(&title, NEW_A, in_roster(NEW_A), 200UL));
    CHECK(oc_chat_title_count(&title) == 0U);
    /* Applying the same name again is no change. */
    CHECK(!oc_chat_title_apply(&title, &roster, page, count));
}

static void test_not_watched(void)
{
    oc_chat_title title;
    oc_chat_session_entry named;
    oc_chat_title_init(&title);
    /* Older Amiga keys, the main chat and channel chats are not named by the Gateway. */
    CHECK(!oc_chat_title_sent(&title, OLD_C, NULL, 1UL));
    CHECK(!oc_chat_title_sent(&title, "agent:main:main", NULL, 1UL));
    CHECK(!oc_chat_title_sent(&title, "agent:main:telegram:direct:42", NULL, 1UL));
    /* An explicitly renamed chat keeps its name. */
    memset(&named, 0, sizeof(named));
    strcpy(named.key, NEW_A);
    strcpy(named.label, "Mein Name");
    named.flags = OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_NAMED;
    CHECK(!oc_chat_title_sent(&title, NEW_A, &named, 1UL));
    /* A preview is not a name. */
    named.flags = OC_CHAT_SESSION_TITLED;
    CHECK(oc_chat_title_sent(&title, NEW_A, &named, 1UL));
    /* Unknown row (beyond the first page): watched. */
    CHECK(oc_chat_title_sent(&title, NEW_B, NULL, 1UL));
    CHECK(oc_chat_title_count(&title) == 2U);
    CHECK(title.armed == 2UL);
}

static void test_explicit_rename(void)
{
    oc_chat_title title;
    unsigned int count;
    oc_chat_title_init(&title);
    load_roster("{\"key\":\"" NEW_A "\"}");
    CHECK(oc_chat_title_sent(&title, NEW_A, in_roster(NEW_A), 0UL));
    /* The user renamed before the Gateway's title: the rename's roster
     * shows the label, which ends the watch (the Gateway never overwrites it). */
    count = decode("{\"key\":\"" NEW_A "\",\"label\":\"Von Hand\"}");
    oc_session_roster_merge(&roster, page, count, NULL, 0);
    CHECK(!oc_chat_title_apply(&title, NULL, page, count));
    CHECK(oc_chat_title_count(&title) == 0U);
    CHECK(strcmp(in_roster(NEW_A)->label, "Von Hand") == 0);
    /* Forget ends a watch directly. */
    CHECK(oc_chat_title_sent(&title, NEW_B, NULL, 0UL));
    CHECK(oc_chat_title_watching(&title, NEW_B));
    oc_chat_title_forget(&title, "AGENT:MAIN:IOS-AMIGA-FFEEDDCCBBAA99887766554433221100");
    CHECK(!oc_chat_title_watching(&title, NEW_B));
    CHECK(oc_chat_title_count(&title) == 0U);
}

static void test_give_up(void)
{
    oc_chat_title title;
    unsigned long now;
    unsigned int n;
    oc_chat_title_init(&title);
    CHECK(oc_chat_title_sent(&title, NEW_A, NULL, 0UL));
    now = 0UL;
    n = 0U;
    /* Never named: exactly OC_CHAT_TITLE_CHECKS reads, then given up. */
    while (now < 1000UL) {
        CHECK(!oc_chat_title_tick(&title, now) || oc_chat_title_count(&title) == 0U);
        if (oc_chat_title_count(&title) == 0U) break;
        if (oc_chat_title_due(&title, now)) {
            oc_chat_title_check_started(&title, now);
            n++;
        }
        now++;
    }
    CHECK(n == OC_CHAT_TITLE_CHECKS);
    CHECK(title.checked == (unsigned long)OC_CHAT_TITLE_CHECKS);
    CHECK(title.given_up == 1UL);
    CHECK(oc_chat_title_count(&title) == 0U);
    CHECK(now < OC_CHAT_TITLE_LIMIT_S);
    /* No link at all: the watch ends at the absolute limit. */
    CHECK(oc_chat_title_sent(&title, NEW_A, NULL, 10UL));
    CHECK(!oc_chat_title_tick(&title, 10UL + OC_CHAT_TITLE_LIMIT_S - 1UL));
    CHECK(oc_chat_title_tick(&title, 10UL + OC_CHAT_TITLE_LIMIT_S));
    CHECK(oc_chat_title_count(&title) == 0U);
    CHECK(title.given_up == 2UL);
    /* Reset (another Gateway) drops every watch. */
    CHECK(oc_chat_title_sent(&title, NEW_A, NULL, 0UL));
    oc_chat_title_reset(&title);
    CHECK(oc_chat_title_count(&title) == 0U);
    CHECK(title.armed == 3UL);
}

static void test_bounds(void)
{
    oc_chat_title title;
    char key[64];
    unsigned int i;
    oc_chat_title_init(&title);
    for (i = 0U; i < OC_CHAT_TITLE_WATCHES; i++) {
        snprintf(key, sizeof(key), "agent:main:ios-amiga-%010u", i);
        CHECK(oc_chat_title_sent(&title, key, NULL, 0UL));
    }
    /* Give watch 2 checks so it is the one closest to giving up. */
    title.watches[2].checks = 3U;
    CHECK(oc_chat_title_sent(&title, "agent:main:ios-amiga-9999999999", NULL, 0UL));
    CHECK(oc_chat_title_count(&title) == OC_CHAT_TITLE_WATCHES);
    CHECK(!oc_chat_title_watching(&title, "agent:main:ios-amiga-0000000002"));
    CHECK(oc_chat_title_watching(&title, "agent:main:ios-amiga-9999999999"));
    CHECK(oc_chat_title_watching(&title, "agent:main:ios-amiga-0000000001"));
    CHECK(title.given_up == 1UL);
    /* NULL safety. */
    CHECK(!oc_chat_title_sent(NULL, NEW_A, NULL, 0UL));
    CHECK(!oc_chat_title_apply(&title, &roster, NULL, 0U));
    CHECK(oc_chat_title_count(NULL) == 0U);
}

static void test_tree_title(void)
{
    char out[OC_SESSION_TREE_TITLE_CAPACITY];
    oc_chat_session_entry entry;
    /* An unnamed new chat reads as a new session, like the macOS sidebar. */
    oc_session_key_title(NEW_A, out, sizeof(out));
    CHECK(strcmp(out, oc_text(MSG_TREE_NEW)) == 0);
    oc_session_key_title("agent:main:ios-6f1c2a9e-0000-4000-8000-000000000000", out, sizeof(out));
    CHECK(strcmp(out, oc_text(MSG_TREE_NEW)) == 0);
    /* Named or older keys keep their key-derived titles. */
    oc_session_key_title("agent:main:ios-preview", out, sizeof(out));
    CHECK(strcmp(out, "ios-preview") == 0);
    oc_session_key_title(OLD_C, out, sizeof(out));
    CHECK(strcmp(out, "amiga-...eeff") == 0);
    /* The saved name shows once it is there. */
    memset(&entry, 0, sizeof(entry));
    strcpy(entry.key, NEW_A);
    strcpy(entry.label, "Wetter in Berlin");
    entry.flags = OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_NAMED;
    oc_session_display_title(&entry, out, sizeof(out));
    CHECK(strcmp(out, "Wetter in Berlin") == 0);
}

int main(void)
{
    test_keys();
    test_decode_flags();
    test_watch_flow();
    test_not_watched();
    test_explicit_rename();
    test_give_up();
    test_bounds();
    test_tree_title();
    if (failures != 0U) {
        printf("test_chat_title: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_title: %u checks passed\n", checks);
    return 0;
}
