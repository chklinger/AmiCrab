#include <stdio.h>
#include <string.h>

#include "openclaw/oc_socket_amiga.h"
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

/* #128: the timing sums, the rate and the line, numbers only. */
static void test_timing(void)
{
    oc_update_timing t;
    unsigned long slot;
    char line[400];
    char small[16];
    slot = 0UL;
    oc_update_timing_add(&slot, 1000UL, 1040UL);
    oc_update_timing_add(&slot, 0xFFFFFFF0UL, 0x00000010UL);
    expect_true(slot == 72UL, "timing: plain and wrapped differences add");
    oc_update_timing_add(&slot, 5000UL, 4000UL);
    expect_true(slot == 72UL, "timing: a clock set back adds nothing");
    slot = 0xFFFFFFF0UL;
    oc_update_timing_add(&slot, 0UL, 0x100UL);
    expect_true(slot == 0xFFFFFFFFUL, "timing: saturates");
    oc_update_timing_add(NULL, 0UL, 1UL);

    expect_true(oc_update_timing_rate(645642UL, 20000UL) == 32282UL, "rate: 645642 bytes in 20 s");
    expect_true(oc_update_timing_rate(645642UL, 0UL) == 0UL, "rate: no time");
    expect_true(oc_update_timing_rate(400000000UL, 1UL) == 0xFFFFFFFFUL, "rate: saturates");
    expect_true(oc_update_timing_rate(10UL, 5000000UL) == 0UL, "rate: long and tiny");
    expect_true(oc_update_timing_rate(4294967295UL, 4294967295UL) == 1000UL, "rate: both at the limit");

    memset(&t, 0, sizeof(t));
    t.connections = 2UL;
    t.connect_ms = 120UL;
    t.tls_ms = 9000UL;
    t.receive_ms = 20000UL;
    t.bytes = 645642UL;
    t.progress_reports = 21UL;
    t.piece = 16384UL;
    t.socket_result = 0;
    expect_true(oc_update_timing_format(&t, line, sizeof(line)), "format: fits");
    expect_true(strncmp(line, "conn=2 connect=120 tls=9000 ", 28U) == 0, "format: starts with the connection");
    expect_true(strstr(line, " piece=16384 bytes=645642 rate=32282 ") != NULL, "format: bytes and rate");
    expect_true(strstr(line, " prog=0/21 ") != NULL, "format: reports");
    expect_true(strstr(line, "http") == NULL && strchr(line, ':') == NULL && strchr(line, '/') == strstr(line, "/21"),
        "format: no host, no path");
    expect_true(!oc_update_timing_format(&t, small, sizeof(small)) && strlen(small) < sizeof(small),
        "format: too small, still terminated");
    expect_true(!oc_update_timing_format(NULL, line, sizeof(line)) && line[0] == '\0', "format: no timing");
    expect_true(strstr(line, "kept=") == NULL, "format: nothing kept, no kept fields");
    t.kept = 1U;
    t.tls_kept = 2U;
    t.fallbacks = 1U;
    expect_true(oc_update_timing_format(&t, line, sizeof(line)) &&
        strstr(line, " kept=1 tlskept=2 fallback=1") != NULL, "format: kept, tls kept, fallback");
    t.kept = 0U;
    t.tls_kept = 0U;
    t.fallbacks = 0U;
    expect_true(oc_update_timing_format(&t, line, sizeof(line)) && strstr(line, "hold=") == NULL &&
        strstr(line, "held=") == NULL, "format: nothing held, no hold fields");
    t.hold = 2U;
    expect_true(oc_update_timing_format(&t, line, sizeof(line)) && strstr(line, " sock=0 hold=2") != NULL,
        "format: the CHECK's hold");
    t.hold = 0U;
    t.kept = 2U;
    t.held = 2U;
    expect_true(oc_update_timing_format(&t, line, sizeof(line)) && strstr(line, " kept=2 held=2") != NULL,
        "format: requests on held connections");
    t.kept = 0U;
    t.held = 0U;
    t.fallbacks = 0U;
    expect_true(!oc_update_timing_format(&t, NULL, 10U), "format: no buffer");
}

/* #128: a report after 8 KiB more AND a second; 0 ticks = by bytes (1.0.25). */
static void test_progress_due(void)
{
    expect_true(!oc_update_progress_due(8191UL, 0UL, 1000UL, 0UL, 8192UL, 50UL), "due: too few bytes");
    expect_true(!oc_update_progress_due(16384UL, 0UL, 49UL, 0UL, 8192UL, 50UL), "due: too soon");
    expect_true(oc_update_progress_due(16384UL, 0UL, 50UL, 0UL, 8192UL, 50UL), "due: both");
    expect_true(oc_update_progress_due(8192UL, 0UL, 0UL, 0UL, 8192UL, 0UL), "due: legacy by bytes alone");
    expect_true(!oc_update_progress_due(8191UL, 0UL, 0UL, 0UL, 8192UL, 0UL), "due: legacy below 8 KiB");
    expect_true(oc_update_progress_due(16384UL, 0UL, 10UL, 0xFFFFFFF0UL, 8192UL, 25UL), "due: wrapped ticks");
    expect_true(oc_update_progress_due(16384UL, 0UL, 10UL, 100UL, 8192UL, 50UL), "due: clock set back");
    expect_true(!oc_update_progress_due(10UL, 20UL, 1000UL, 0UL, 8192UL, 50UL), "due: bytes went back");
    {
        /* 645642 bytes at 32 KiB/s in 16 KiB pieces: about one report a
         * second (the 1.0.25 rule: 78). */
        unsigned long bytes;
        unsigned long reported;
        unsigned long reported_ticks;
        unsigned long ticks;
        unsigned int reports;
        unsigned int legacy;
        unsigned long legacy_reported;
        bytes = 0UL;
        reported = 0UL;
        reported_ticks = 0UL;
        legacy_reported = 0UL;
        reports = 0U;
        legacy = 0U;
        while (bytes < 645642UL) {
            bytes += 16384UL;
            if (bytes > 645642UL) bytes = 645642UL;
            ticks = bytes * 50UL / 32768UL;
            if (oc_update_progress_due(bytes, reported, ticks, reported_ticks, 8192UL, 50UL)) {
                reported = bytes;
                reported_ticks = ticks;
                reports++;
            }
        }
        for (bytes = 4096UL; bytes <= 645642UL; bytes += 4096UL)
            if (oc_update_progress_due(bytes, legacy_reported, 0UL, 0UL, 8192UL, 0UL)) {
                legacy_reported = bytes;
                legacy++;
            }
        expect_true(reports >= 15U && reports <= 21U, "due: about one report a second");
        expect_true(legacy == 78U, "due: the 1.0.25 rule reports 78 times");
    }
}

/* #128: one connection in at most three PAL-wide lines, numbers and names only. */
/* #128 1.0.25+3: when a failed request goes out once more. */
static void test_retry_after(void)
{
    static const int all_fresh[] = { OC_SOCKET_CREATE_FAILED, OC_SOCKET_RESOLVE_FAILED, OC_SOCKET_CONNECT_FAILED,
        OC_SOCKET_IO_FAILED, OC_SOCKET_CLOSED, OC_SOCKET_TLS_UNAVAILABLE, OC_SOCKET_TLS_HANDSHAKE_FAILED };
    static const int stands[] = { OC_SOCKET_OK, OC_SOCKET_INVALID_ARGUMENT, OC_SOCKET_LIBRARY_UNAVAILABLE,
        OC_SOCKET_CANCELLED, OC_SOCKET_TIMEOUT, OC_SOCKET_TLS_CERTIFICATE_MISSING, OC_SOCKET_TLS_FINGERPRINT_INVALID,
        OC_SOCKET_TLS_FINGERPRINT_MISMATCH, OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED };
    unsigned int i;
    /* Kept-alive connection closed before an answer: fresh, as in +2. */
    expect_true(oc_update_retry_after(1, 0, 0, 0, 0, OC_SOCKET_CLOSED) == OC_UPDATE_RETRY_FRESH, "retry: kept closed");
    expect_true(oc_update_retry_after(1, 1, 1, 0, 0, OC_SOCKET_IO_FAILED) == OC_UPDATE_RETRY_FRESH,
        "retry: kept connection also after a fallback");
    expect_true(oc_update_retry_after(1, 1, 0, 1, 0, OC_SOCKET_CLOSED) == OC_UPDATE_RETRY_NONE, "retry: answered stands");
    expect_true(oc_update_retry_after(1, 1, 0, 0, 1, OC_SOCKET_CLOSED) == OC_UPDATE_RETRY_NONE, "retry: stopped stands");
    for (i = 0U; i < sizeof(all_fresh) / sizeof(all_fresh[0]); i++) {
        expect_true(oc_update_retry_after(0, 1, 0, 0, 0, all_fresh[i]) == OC_UPDATE_RETRY_ALL_FRESH,
            "retry: kept state failure: all fresh");
        expect_true(oc_update_retry_after(0, 1, 1, 0, 0, all_fresh[i]) == OC_UPDATE_RETRY_NONE,
            "retry: only one fallback");
        expect_true(oc_update_retry_after(0, 0, 0, 0, 0, all_fresh[i]) == OC_UPDATE_RETRY_NONE,
            "retry: without kept state as before");
        expect_true(oc_update_retry_after(0, 1, 0, 1, 0, all_fresh[i]) == OC_UPDATE_RETRY_NONE,
            "retry: kept state, answered: stands");
        expect_true(oc_update_retry_after(0, 1, 0, 0, 1, all_fresh[i]) == OC_UPDATE_RETRY_NONE,
            "retry: kept state, cancelled or out of time: stands");
    }
    for (i = 0U; i < sizeof(stands) / sizeof(stands[0]); i++)
        expect_true(oc_update_retry_after(0, 1, 0, 0, 0, stands[i]) == OC_UPDATE_RETRY_NONE,
            "retry: certificate verdict, cancel, timeout stand");
}

/* #128 1.0.25+4: which CHECK keeps its connections for the answer. */
static void test_hold_wanted(void)
{
    expect_true(oc_update_hold_wanted(OC_UPDATE_SOURCE_GITHUB, 0, 1, 1, 1), "hold: GitHub, offer, something held");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_GITHUB, 0, 0, 1, 1), "hold: not without keep-alive");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_GITHUB, 0, 1, 0, 1), "hold: no offer (current, ignored)");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_GITHUB, 0, 1, 1, 0), "hold: nothing left open");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_HTTP, 0, 1, 1, 1), "hold: URL source unchanged (AmiCrab)");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_DRAWER, 0, 1, 1, 1), "hold: drawer never");
    expect_true(oc_update_hold_wanted(OC_UPDATE_SOURCE_HTTP, 1, 1, 1, 1), "hold: URL source for QA only");
    expect_true(!oc_update_hold_wanted(OC_UPDATE_SOURCE_DRAWER, 1, 1, 1, 1), "hold: drawer never, also for QA");
    expect_true(!oc_update_hold_wanted(99, 1, 1, 1, 1), "hold: unknown source");
}

static void test_conn_format(void)
{
    oc_update_conn c;
    char out[400];
    char *line;
    unsigned int lines;
    memset(&c, 0, sizeof(c));
    c.host = OC_UPDATE_HOST_GITHUB;
    c.secure = 1;
    c.tcp_ms = 760UL;
    c.open_ms = 120UL;
    c.ctx_ms = 40UL;
    c.ca_ms = 21000UL;
    c.setup_ms = 20UL;
    c.hs_ms = 6000UL;
    c.hs_cpu_ms = 5200UL;
    c.hs_wait_ms = 800UL;
    c.rounds = 9UL;
    c.store_ca = 140L;
    c.store_end = 142L;
    strcpy(c.version, "TLSv1.3");
    strcpy(c.cipher, "TLS_CHACHA20_POLY1305_SHA256");
    c.http = 302;
    c.first_ms = 400UL;
    c.recv_ms = 20UL;
    c.bytes = 0UL;
    expect_true(oc_update_conn_format(&c, 1U, out, sizeof(out)), "conn: fits");
    expect_true(strncmp(out, "#1 gh tcp=760 o=120 x=40 ca=21000 hs=6000 c=5200 w=800\n", 55U) == 0, "conn: first line");
    expect_true(strstr(out, "\n   TLSv1.3 TLS_CHACHA20_POLY1305_SHA256 ca#=140/142 r=9 su=20\n") != NULL, "conn: TLS line");
    expect_true(strstr(out, "\n   h=302 first=400 recv=20 b=0") != NULL && out[strlen(out) - 1U] != '\n', "conn: HTTP line");
    lines = 0U;
    for (line = out; line != NULL; line = strchr(line, '\n') != NULL ? strchr(line, '\n') + 1 : NULL) {
        size_t n;
        n = strchr(line, '\n') != NULL ? (size_t)(strchr(line, '\n') - line) : strlen(line);
        expect_true(n <= 77U, "conn: PAL width");
        lines++;
    }
    expect_true(lines == 3U, "conn: three lines");
    expect_true(strstr(out, "github") == NULL && strchr(out, ':') == NULL, "conn: no host name");

    c.tcp_ms = c.open_ms = c.ctx_ms = c.ca_ms = c.hs_ms = c.hs_cpu_ms = c.hs_wait_ms = 4294967295UL;
    c.store_ca = -1L;
    expect_true(!oc_update_conn_format(&c, 6U, out, sizeof(out)) && strstr(out, "ca#=-/142") != NULL,
        "conn: too wide is reported, still written");
    memset(&c, 0, sizeof(c));
    c.host = OC_UPDATE_HOST_GITHUB;
    c.secure = 1;
    c.kept = 1;
    c.http = 302;
    expect_true(oc_update_conn_format(&c, 2U, out, sizeof(out)) &&
        strcmp(out, "#2 gh kept (no connect, no TLS)\n   h=302 first=0 recv=0 b=0") == 0, "conn: kept");
    c.held = 1;
    expect_true(oc_update_conn_format(&c, 1U, out, sizeof(out)) &&
        strcmp(out, "#1 gh kept held (no connect, no TLS)\n   h=302 first=0 recv=0 b=0") == 0, "conn: held from the CHECK");
    c.held = 0;
    /* 1.0.25+3: AmiSSL and context kept, the handshake its own; a fallback. */
    memset(&c, 0, sizeof(c));
    c.host = OC_UPDATE_HOST_ASSETS;
    c.secure = 1;
    c.tls_kept = 1;
    c.fallback = 1;
    c.tcp_ms = 20UL;
    c.hs_ms = 11200UL;
    c.hs_cpu_ms = 11180UL;
    c.hs_wait_ms = 20UL;
    c.rounds = 2UL;
    c.store_ca = 0L;
    c.store_end = 1L;
    strcpy(c.version, "TLSv1.3");
    strcpy(c.cipher, "TLS_AES_128_GCM_SHA256");
    c.http = 200;
    c.bytes = 2567UL;
    expect_true(oc_update_conn_format(&c, 3U, out, sizeof(out)), "conn: tls kept fits");
    expect_true(strcmp(out, "#3 assets tcp=20 ssl=kept hs=11200 c=11180 w=20\n"
        "   TLSv1.3 TLS_AES_128_GCM_SHA256 ca#=0/1 r=2 su=0 fb\n"
        "   h=200 first=0 recv=0 b=2567") == 0, "conn: tls kept and fallback");
    memset(&c, 0, sizeof(c));
    c.host = OC_UPDATE_HOST_OTHER;
    c.http = 200;
    c.bytes = 2567UL;
    expect_true(oc_update_conn_format(&c, 1U, out, sizeof(out)) &&
        strcmp(out, "#1 other tcp=0\n   h=200 first=0 recv=0 b=2567") == 0, "conn: plain http");
    expect_true(!oc_update_conn_format(&c, 1U, out, 10U) && strlen(out) < 10U, "conn: small buffer");
    expect_true(!oc_update_conn_format(NULL, 1U, out, sizeof(out)) && out[0] == '\0', "conn: none");
    expect_true(oc_update_host_kind_of("github.com") == OC_UPDATE_HOST_GITHUB &&
        oc_update_host_kind_of("release-assets.githubusercontent.com") == OC_UPDATE_HOST_ASSETS &&
        oc_update_host_kind_of("objects.githubusercontent.com") == OC_UPDATE_HOST_ASSETS &&
        oc_update_host_kind_of("192.168.0.2") == OC_UPDATE_HOST_OTHER &&
        oc_update_host_kind_of(NULL) == OC_UPDATE_HOST_OTHER, "host kinds");
}

int main(void)
{
    test_hold_wanted();
    test_conn_format();
    test_retry_after();
    test_timing();
    test_progress_due();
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
