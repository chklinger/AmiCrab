#include <stdio.h>
#include <string.h>

#include "openclaw/oc_update_online.h"
#include "openclaw/oc_update_prefs.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

#define SHA "4444444444444444444444444444444444444444444444444444444444444444"

static void offer_with(oc_update_offer *offer, const char *const *paths, unsigned int count)
{
    unsigned int i;
    memset(offer, 0, sizeof(*offer));
    (void)oc_update_version_parse_full("0.9.38+2", &offer->version);
    strcpy(offer->archive, "AmiCrab-0.9.38-Workbench.lha");
    offer->archive_size = 500000UL;
    strcpy(offer->drawer, "AmiCrab-0.9.38-Workbench");
    for (i = 0U; i < count; i++) {
        strcpy(offer->files[i].path, paths[i]);
        offer->files[i].size = 1000UL + i;
        strcpy(offer->files[i].sha256, SHA);
    }
    offer->file_count = count;
}

static void test_online_manifest(void)
{
    static const char *const good[] = { "AmiCrab", "OpenClawNode", "OpenClawStart", "Catalogs/deutsch/OpenClaw.catalog" };
    static const char *const icon[] = { "AmiCrab", "AmiCrab.info" };
    static const char *const no_program[] = { "OpenClawNode" };
    static const char *const prefs[] = { "AmiCrab", "OpenClawNode.prefs" };
    oc_update_offer offer;
    oc_update_manifest manifest;
    char detail[128];
    offer_with(&offer, good, 4U);
    expect_true(oc_update_online_manifest(&offer, &manifest, detail, sizeof(detail)) && manifest.count == 4U &&
        manifest.scope == OC_UPDATE_SCOPE_ONLINE && strcmp(manifest.version, "0.9.38+2") == 0 &&
        strcmp(manifest.files[3].name, "Catalogs/deutsch/OpenClaw.catalog") == 0 && manifest.files[3].size == 1003UL,
        "online manifest");
    offer_with(&offer, icon, 2U);
    expect_true(!oc_update_online_manifest(&offer, &manifest, detail, sizeof(detail)) &&
        strstr(detail, "AmiCrab.info") != NULL && manifest.count == 0U, "icon refused, named");
    offer_with(&offer, prefs, 2U);
    expect_true(!oc_update_online_manifest(&offer, &manifest, detail, sizeof(detail)), "prefs refused");
    offer_with(&offer, no_program, 1U);
    expect_true(!oc_update_online_manifest(&offer, &manifest, detail, sizeof(detail)) &&
        strstr(detail, "AmiCrab") != NULL, "AmiCrab required");
}

static void test_plan_helpers(void)
{
    static const char *const good[] = { "AmiCrab", "OpenClawNode" };
    oc_update_offer offer;
    oc_lha_table table;
    oc_update_version a;
    oc_update_version b;
    char text[256];
    offer_with(&offer, good, 2U);
    expect_true(oc_update_space_needed(&offer, NULL) == 500000UL + 2001UL + OC_UPDATE_SPACE_MARGIN,
        "space before the archive");
    memset(&table, 0, sizeof(table));
    table.total_original = 900000UL;
    expect_true(oc_update_space_needed(&offer, &table) == 500000UL + 900000UL + OC_UPDATE_SPACE_MARGIN,
        "space with the archive table");
    expect_true(oc_update_stage_name(0x1a2b3c4dUL, text, sizeof(text)) && strcmp(text, "AmiCrabUpdate.1a2b3c4d") == 0,
        "stage name");
    expect_true(!oc_update_stage_name(1UL, text, 10U), "stage name too long");
    expect_true(oc_update_lha_command("C:LhA", "Work:AmiCrab/AmiCrabUpdate.1/a.lha", "Work:AmiCrab/AmiCrabUpdate.1/x",
        text, sizeof(text)) &&
        strcmp(text, "\"C:LhA\" -I -Qa -N x \"Work:AmiCrab/AmiCrabUpdate.1/a.lha\" \"Work:AmiCrab/AmiCrabUpdate.1/x/\"") == 0,
        "LhA command");
    expect_true(!oc_update_lha_command("C:LhA", "a\"; Delete SYS:#? ALL", "RAM:x", text, sizeof(text)) && text[0] == '\0',
        "quote in a path refused");
    expect_true(!oc_update_lha_command("C:LhA", "a\nb", "RAM:x", text, sizeof(text)) &&
        !oc_update_lha_command("", "a", "RAM:x", text, sizeof(text)) &&
        !oc_update_lha_command("C:LhA", "a*b", "RAM:x", text, sizeof(text)) &&
        !oc_update_lha_command("C:LhA", "a", "RAM:x", text, 20U), "other refusals");
    (void)oc_update_version_parse_full("0.9.38+2", &a);
    (void)oc_update_version_parse_full("0.9.38+1", &b);
    expect_true(oc_update_online_header(&a, &b, text, sizeof(text)) && strcmp(text, "0.9.38+2 0.9.38+1") == 0, "header");
    expect_true(oc_update_lha_place_count == 4U && strcmp(oc_update_lha_places[0], "C:LhA") == 0, "LhA places");
}

static void test_startup(void)
{
    oc_update_pending_info info;
    oc_update_version v1;
    oc_update_version v2;
    oc_update_version other;
    static const char complete[] = "0.9.38+2 0.9.38+1\nR AmiCrab\nN Help/deutsch/AmiCrab.guide\nS\n";
    static const char partial[] = "0.9.38+2 0.9.38+1\nR AmiCrab\n";
    (void)oc_update_version_parse_full("0.9.38+1", &v1);
    (void)oc_update_version_parse_full("0.9.38+2", &v2);
    (void)oc_update_version_parse_full("0.9.40", &other);
    oc_update_pending_parse(complete, strlen(complete), &info);
    expect_true(info.valid && info.complete && info.files == 2U && info.offered.build == 2U && info.previous.build == 1U,
        "record parsed");
    expect_true(oc_update_startup_action(0, &info, &v2) == OC_UPDATE_STARTUP_NONE, "no record");
    expect_true(oc_update_startup_action(1, &info, &v2) == OC_UPDATE_STARTUP_CONFIRM, "new one confirms");
    expect_true(oc_update_startup_action(1, &info, &v1) == OC_UPDATE_STARTUP_ROLLBACK, "old one rolls back");
    expect_true(oc_update_startup_action(1, &info, &other) == OC_UPDATE_STARTUP_LEAVE, "other version leaves it");
    oc_update_pending_parse(partial, strlen(partial), &info);
    expect_true(info.valid && !info.complete, "partial record");
    expect_true(oc_update_startup_action(1, &info, &v2) == OC_UPDATE_STARTUP_ROLLBACK, "interrupted swap rolls back");
    oc_update_pending_parse("garbage", 7U, &info);
    expect_true(!info.valid && oc_update_startup_action(1, &info, &v2) == OC_UPDATE_STARTUP_ROLLBACK, "unreadable record");
    oc_update_pending_parse("0.6.14\nR AmiCrab\n", 17U, &info);
    expect_true(!info.valid, "a node record is not an online record");
}

/* review3 #5: the headline the chat shows for the watchdog's note. */
static void test_note_headline(void)
{
    static const char legacy[] = "the new AmiCrab did not start; the previous version is installed again";
    static const char undone[] = "UNDONE: the new AmiCrab could not be started; the previous version is installed again";
    static const char failed[] = "UNDO FAILED: the new AmiCrab could not be started; see AmiCrabUpdate.pending, T:AmiCrabUpdate.log";
    static const char stuck[] = "NOT UNDONE: a running AmiCrab did not confirm within 90 s and ignored CTRL-C; the new one was not started."
        " Quit and restart AmiCrab to finish the update";
    /* Undone (and the old untagged note): always the rollback headline. */
    expect_true(oc_update_note_headline(legacy, OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_UNDONE, "headline: legacy");
    expect_true(oc_update_note_headline(undone, OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_UNDONE, "headline: undone");
    expect_true(oc_update_note_headline(undone, OC_UPDATE_STARTUP_CONFIRM) == OC_UPDATE_NOTE_UNDONE,
        "headline: undone, unchanged by the record");
    /* Undo failed / not undone: shown as such, never as "undone"... */
    expect_true(oc_update_note_headline(failed, OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_UNDO_FAILED,
        "headline: undo failed");
    expect_true(oc_update_note_headline(failed, OC_UPDATE_STARTUP_LEAVE) == OC_UPDATE_NOTE_UNDO_FAILED,
        "headline: undo failed, record left");
    expect_true(oc_update_note_headline(stuck, OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_NOT_UNDONE,
        "headline: not undone");
    /* ... unless this start decided the record itself. */
    expect_true(oc_update_note_headline(stuck, OC_UPDATE_STARTUP_CONFIRM) == OC_UPDATE_NOTE_NONE,
        "headline: not undone, confirmed now");
    expect_true(oc_update_note_headline(stuck, OC_UPDATE_STARTUP_ROLLBACK) == OC_UPDATE_NOTE_NONE,
        "headline: not undone, rolled back now");
    expect_true(oc_update_note_headline(failed, OC_UPDATE_STARTUP_ROLLBACK) == OC_UPDATE_NOTE_NONE,
        "headline: undo failed, retried now");
    expect_true(oc_update_note_headline("", OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_NONE, "headline: empty");
    expect_true(oc_update_note_headline(NULL, OC_UPDATE_STARTUP_NONE) == OC_UPDATE_NOTE_NONE, "headline: NULL");
}

static void test_prefs(void)
{
    oc_update_prefs prefs;
    oc_update_version running;
    oc_update_version offered;
    char text[OC_UPDATE_PREFS_MAX];
    static const char file[] =
        "; x\r\nFORMAT=1\r\nCHECK=weekly\nSOURCE=HTTP\nURL=http://192.0.2.10:19380/amicrab/\nDRAWER=NAS:Updates\n"
        "LHA=Work:C/LhA\nIGNORE=0.9.39+0\nLAST=17890\nUNKNOWN=1\n";
    oc_update_prefs_defaults(&prefs);
    expect_true(prefs.schedule == OC_UPDATE_SCHEDULE_DAILY && prefs.source == OC_UPDATE_SOURCE_GITHUB &&
        !prefs.ignore_set && !prefs.last_set, "defaults");
    oc_update_prefs_parse(file, strlen(file), &prefs);
    expect_true(prefs.schedule == OC_UPDATE_SCHEDULE_WEEKLY && prefs.source == OC_UPDATE_SOURCE_HTTP &&
        strcmp(prefs.url, "http://192.0.2.10:19380/amicrab/") == 0 && strcmp(prefs.drawer, "NAS:Updates") == 0 &&
        strcmp(prefs.lha, "Work:C/LhA") == 0 && prefs.ignore_set && prefs.ignore.patch == 39U && prefs.last_set &&
        prefs.last_day == 17890UL, "parse");
    expect_true(oc_update_prefs_write(&prefs, text, sizeof(text)) &&
        strcmp(text, "; AmiCrab online update\nFORMAT=1\nCHECK=WEEKLY\nSOURCE=HTTP\n"
            "URL=http://192.0.2.10:19380/amicrab/\nDRAWER=NAS:Updates\nLHA=Work:C/LhA\nIGNORE=0.9.39+0\nLAST=17890\n") == 0,
        "write");
    {
        static const char bad[] = "CHECK=sometimes\nSOURCE=ftp\nIGNORE=x\nLAST=-1\nURL=a\x01" "b\n";
        oc_update_prefs_parse(bad, sizeof(bad) - 1U, &prefs);
    }
    expect_true(prefs.schedule == OC_UPDATE_SCHEDULE_DAILY && prefs.source == OC_UPDATE_SOURCE_GITHUB &&
        !prefs.ignore_set && !prefs.last_set && prefs.url[0] == '\0', "bad values keep defaults");
    oc_update_prefs_parse(NULL, 0U, &prefs);
    expect_true(prefs.schedule == OC_UPDATE_SCHEDULE_DAILY, "no file");
    expect_true(!oc_update_prefs_write(&prefs, text, 20U), "write too small");

    /* Schedule. */
    oc_update_prefs_defaults(&prefs);
    expect_true(oc_update_check_due(&prefs, 100UL), "daily, never checked");
    prefs.last_set = 1;
    prefs.last_day = 100UL;
    expect_true(!oc_update_check_due(&prefs, 100UL) && oc_update_check_due(&prefs, 101UL), "daily");
    expect_true(oc_update_check_due(&prefs, 99UL), "clock went back");
    prefs.schedule = OC_UPDATE_SCHEDULE_WEEKLY;
    expect_true(!oc_update_check_due(&prefs, 106UL) && oc_update_check_due(&prefs, 107UL), "weekly");
    prefs.schedule = OC_UPDATE_SCHEDULE_STARTUP;
    expect_true(oc_update_check_due(&prefs, 100UL), "startup");
    prefs.schedule = OC_UPDATE_SCHEDULE_OFF;
    expect_true(!oc_update_check_due(&prefs, 1000UL), "off");

    /* Judging an offer: never a downgrade, ignore only for the automatic check. */
    oc_update_prefs_defaults(&prefs);
    (void)oc_update_version_parse_full("0.9.38+1", &running);
    (void)oc_update_version_parse_full("0.9.38+2", &offered);
    expect_true(oc_update_judge(&running, &offered, &prefs, 0) == OC_UPDATE_VERDICT_OFFER, "newer build offered");
    expect_true(oc_update_judge(&offered, &running, &prefs, 1) == OC_UPDATE_VERDICT_CURRENT, "older never offered");
    expect_true(oc_update_judge(&running, &running, &prefs, 1) == OC_UPDATE_VERDICT_CURRENT, "same never offered");
    prefs.ignore_set = 1;
    prefs.ignore = offered;
    expect_true(oc_update_judge(&running, &offered, &prefs, 0) == OC_UPDATE_VERDICT_IGNORED &&
        oc_update_judge(&running, &offered, &prefs, 1) == OC_UPDATE_VERDICT_OFFER, "ignore: automatic only");
    (void)oc_update_version_parse_full("0.9.39", &offered);
    expect_true(oc_update_judge(&running, &offered, &prefs, 0) == OC_UPDATE_VERDICT_OFFER, "a newer one than ignored");
    expect_true(strcmp(oc_update_schedule_name(OC_UPDATE_SCHEDULE_WEEKLY), "WEEKLY") == 0 &&
        strcmp(oc_update_source_name(OC_UPDATE_SOURCE_DRAWER), "DRAWER") == 0, "names");
}

int main(void)
{
    test_online_manifest();
    test_plan_helpers();
    test_startup();
    test_note_headline();
    test_prefs();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_update_online: all tests passed\n");
    return 0;
}
