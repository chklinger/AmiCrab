#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_install.h"
#include "openclaw/oc_version.h"

static int failures;

static void expect_true(int condition, const char *what)
{
    if (!condition) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static int starts_with(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static int contains(const char *text, const char *needle)
{
    return strstr(text, needle) != NULL;
}

static unsigned int count(const char *text, const char *needle)
{
    unsigned int n;
    const char *at;
    n = 0U;
    for (at = strstr(text, needle); at != NULL; at = strstr(at + 1, needle)) n++;
    return n;
}

/* Every non-comment line names only paths inside DRAWER, always quoted. */
static int paths_scoped(const char *text, const char *drawer)
{
    const char *line;
    char prefix[OC_INSTALL_DRAWER_MAX + 4U];
    size_t length;
    snprintf(prefix, sizeof(prefix), "\"%s", drawer);
    length = strlen(prefix);
    for (line = text; *line != '\0'; ) {
        const char *end;
        const char *quote;
        end = strchr(line, '\n');
        if (end == NULL) return 0;
        while (*line == ' ') line++;
        if (line[0] != ';' && strncmp(line, "Echo ", 5U) != 0) {
            for (quote = line; quote < end; ) {
                const char *close;
                quote = memchr(quote, '"', (size_t)(end - quote));
                if (quote == NULL) break;
                if (strncmp(quote, prefix, length) != 0) return 0;
                close = memchr(quote + 1, '"', (size_t)(end - quote - 1));
                if (close == NULL) return 0;
                quote = close + 1;
            }
        }
        line = end + 1;
    }
    return 1;
}

static void test_drawers(void)
{
    char long_name[OC_INSTALL_DRAWER_MAX + 8U];
    expect_true(oc_install_drawer_ok("SYS:Tools/AmiCrab"), "default drawer");
    expect_true(oc_install_drawer_ok(OC_INSTALL_DEFAULT_DRAWER), "OC_INSTALL_DEFAULT_DRAWER");
    expect_true(strcmp(OC_INSTALL_DEFAULT_DRAWER, "SYS:Tools/AmiCrab") == 0, "proposed drawer");
    expect_true(oc_install_drawer_ok("Work:My Tools/Ami Crab"), "spaces");
    expect_true(oc_install_drawer_ok("Data 2:Programme/Christians AmiCrab"), "spaces in volume");
    expect_true(oc_install_drawer_ok("Work:Tools-neu/Ami_Crab.2 +x,y=z&@!"), "other punctuation kept");
    expect_true(oc_install_drawer_ok("Work:Programme/\xc4pfel \xfc"), "Latin-1 letters kept");
    expect_true(oc_install_drawer_ok("Work:"), "volume root");
    expect_true(!oc_install_drawer_ok("Tools/AmiCrab"), "relative refused");
    expect_true(!oc_install_drawer_ok(":Tools"), "no volume refused");
    expect_true(!oc_install_drawer_ok("Work:A/"), "trailing slash refused");
    expect_true(!oc_install_drawer_ok("Work:A "), "trailing space refused");
    expect_true(!oc_install_drawer_ok("Work:/A"), "parent part refused");
    expect_true(!oc_install_drawer_ok("Work:A//B"), "empty part refused");
    expect_true(!oc_install_drawer_ok("Work:A:B"), "second colon refused");
    expect_true(!oc_install_drawer_ok("Work:\"A\""), "quote refused");
    expect_true(!oc_install_drawer_ok("Work:A*B"), "asterisk refused");
    expect_true(!oc_install_drawer_ok("Work:A\nB"), "newline refused");
    /* 1.0.20 (C-M4): AmigaDOS pattern, quoting and script characters. */
    {
        static const char refused[] = "#?*()|~[]%\"'`$";
        char name[32];
        unsigned int i;
        for (i = 0U; refused[i] != '\0'; i++) {
            strcpy(name, "Work:Tools/A");
            name[12] = refused[i];
            name[13] = 'B';
            name[14] = '\0';
            if (oc_install_drawer_ok(name)) {
                fprintf(stderr, "FAIL: drawer with '%c' accepted\n", refused[i]);
                failures++;
            }
        }
    }
    expect_true(!oc_install_drawer_ok("Work:Tools (neu)/AmiCrab"), "parentheses refused");
    expect_true(!oc_install_drawer_ok("Work:#?/AmiCrab"), "wildcard refused");
    expect_true(!oc_install_drawer_ok("Data 2:Programme/Christian's AmiCrab"), "apostrophe (pattern escape) refused");
    expect_true(!oc_install_drawer_ok("Work:$HOME/AmiCrab"), "variable refused");
    expect_true(!oc_install_drawer_ok("Work:A\x9b" "1mB"), "CSI refused");
    expect_true(!oc_install_drawer_ok(NULL) && !oc_install_drawer_ok(""), "empty refused");
    memset(long_name, 'a', sizeof(long_name));
    memcpy(long_name, "Work:", 5U);
    long_name[OC_INSTALL_DRAWER_MAX] = '\0';
    expect_true(oc_install_drawer_ok(long_name), "maximum length");
    long_name[OC_INSTALL_DRAWER_MAX] = 'a';
    long_name[OC_INSTALL_DRAWER_MAX + 1U] = '\0';
    expect_true(!oc_install_drawer_ok(long_name), "too long");
    expect_true(oc_install_drawer_is_root("Work:") && !oc_install_drawer_is_root("Work:A"), "root");
}

static void test_join(void)
{
    char out[64];
    expect_true(oc_install_join(out, sizeof(out), "Work:", "x") && strcmp(out, "Work:x") == 0, "join root");
    expect_true(oc_install_join(out, sizeof(out), "Work:My Tools/AmiCrab", "Help/deutsch") &&
        strcmp(out, "Work:My Tools/AmiCrab/Help/deutsch") == 0, "join drawer");
    expect_true(!oc_install_join(out, 8U, "Work:My Tools", "x"), "join too long");
}

static void test_start_stop(const char *drawer)
{
    static char text[OC_INSTALL_SCRIPT_MAX];
    char line[1024];
    size_t length;
    length = oc_install_script_text(OC_INSTALL_SCRIPT_START_NODE, drawer, OC_APP_VERSION, text, sizeof(text));
    expect_true(length == strlen(text) && length != 0U, "start script built");
    expect_true(starts_with(text, "; AmiCrab " OC_APP_VERSION " background node launcher\n"), "start header names the version");
    snprintf(line, sizeof(line),
        "\n\"%s/OpenClawStart\" START \"%s/OpenClawNode\" - 18789 \"%s/OpenClaw.identity\" "
        "\"%s/credentials.occr\" local-gateway \"%s/gateway-token\"\n", drawer, drawer, drawer, drawer, drawer);
    expect_true(contains(text, line), "start command quotes every path in the drawer");
    expect_true(strlen(line) < 1024U - 64U, "node argument line fits OC_LAUNCH_ARGUMENTS_MAX");
    snprintf(line, sizeof(line), ";   Execute \"%s/Start-OpenClawNode\"\n", drawer);
    expect_true(contains(text, line), "autostart hint names this drawer");
    expect_true(!contains(text, "SYS:Tools/OpenClaw") || strncmp(drawer, "SYS:Tools/OpenClaw", 18U) == 0,
        "no old fixed drawer");
    expect_true(!contains(text, "\nRun "), "no Run background Shell");
    expect_true(paths_scoped(text, drawer), "start paths scoped");

    length = oc_install_script_text(OC_INSTALL_SCRIPT_STOP_NODE, drawer, OC_APP_VERSION, text, sizeof(text));
    snprintf(line, sizeof(line), "\n\"%s/OpenClawStart\" STOP\n", drawer);
    expect_true(length != 0U && contains(text, line), "stop script");
    expect_true(paths_scoped(text, drawer), "stop paths scoped");
}

static void test_uninstall(const char *drawer, int root)
{
    static char text[OC_INSTALL_SCRIPT_MAX];
    char line[512];
    char p[256];
    char q[256];
    const char *last_delete;
    size_t length;
    length = oc_install_script_text(OC_INSTALL_SCRIPT_UNINSTALL, drawer, OC_APP_VERSION, text, sizeof(text));
    expect_true(length != 0U && text[length - 1U] == '\n', "uninstaller built");
    expect_true(starts_with(text, "; AmiCrab " OC_APP_VERSION " uninstaller\n"), "uninstaller header");
    expect_true(paths_scoped(text, drawer), "uninstaller touches only the drawer");
    expect_true(!contains(text, "#?") && !contains(text, " ALL"), "no patterns, no recursive delete");
    expect_true(!contains(text, "ENVARC:") || contains(text, "; and autostart"), "prefs only mentioned");
    (void)oc_install_join(p, sizeof(p), drawer, "OpenClawStart");
    snprintf(line, sizeof(line), "If EXISTS \"%s\"\n  \"%s\" STOP\nEndIf\n", p, p);
    expect_true(contains(text, line), "node stopped first");
    expect_true(strstr(text, line) < strstr(text, "Delete"), "stop before any delete");
    (void)oc_install_join(q, sizeof(q), drawer, "AmiCrab");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "program removed");
    (void)oc_install_join(q, sizeof(q), drawer, "AmiCrab.info");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "icon removed");
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClawChat.credentials.5");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "profile credentials removed");
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClawChat.credentials.3.old");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "re-pair record removed");
    /* #4/#5: the bound token stores and every sibling hold secrets. */
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClaw.token.4.bind");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "profile token store removed");
    (void)oc_install_join(q, sizeof(q), drawer, "gateway-token.bind.bak");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "node token store backup removed");
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClaw.token.bind.tmp");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "token store temp removed");
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClaw.token.bak");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "old token backup removed");
    (void)oc_install_join(q, sizeof(q), drawer, "credentials.occr.tmp");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "node credential sibling removed");
    (void)oc_install_join(q, sizeof(q), drawer, "OpenClawNode.bak");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "update backups removed");
    (void)oc_install_join(q, sizeof(q), drawer, "Catalogs/deutsch/OpenClaw.catalog");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "catalog removed");
    /* 0.9.24: the licence texts are installed, so they are removed too,
     * with the leftovers a remote update of them may leave. */
    (void)oc_install_join(q, sizeof(q), drawer, "LICENSE");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "LICENSE removed");
    (void)oc_install_join(q, sizeof(q), drawer, "THIRD-PARTY-NOTICES.txt");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "THIRD-PARTY-NOTICES.txt removed");
    (void)oc_install_join(q, sizeof(q), drawer, "LICENSE.new");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "LICENSE update leftover removed");
    (void)oc_install_join(q, sizeof(q), drawer, "THIRD-PARTY-NOTICES.txt.bak");
    snprintf(line, sizeof(line), "Delete >NIL: \"%s\" FORCE QUIET\n", q);
    expect_true(contains(text, line), "notices update leftover removed");
    /* Execute keeps the uninstaller open: a separate process deletes it and
     * then the drawer (only when empty, never a volume root). */
    (void)oc_install_join(q, sizeof(q), drawer, "Uninstall-AmiCrab");
    snprintf(line, sizeof(line), "Echo >>T:AmiCrab-Uninstall-Finish \"Delete >NIL: *\"%s*\" FORCE QUIET\"\n", q);
    /* 0.9.25: FailAt 21 first, so a drawer that is not empty (its Delete
     * fails) still reaches the icon step. */
    expect_true(contains(text, "Echo >T:AmiCrab-Uninstall-Finish \"FailAt 21\"\n"
        "Echo >>T:AmiCrab-Uninstall-Finish \"Wait 2\"\n"), "finish script: FailAt 21, then a pause");
    expect_true(contains(text, line), "uninstaller removed by the finish process");
    expect_true(count(text, "Delete >NIL: \"") > 50U && !contains(text, "/Uninstall-AmiCrab\" FORCE QUIET\nAvail"),
        "everything else deleted directly");
    last_delete = strstr(text, "Run >NIL: Execute T:AmiCrab-Uninstall-Finish\n");
    expect_true(last_delete != NULL && strstr(text, "Avail FLUSH >NIL:\n") < last_delete &&
        strstr(text, "Echo >T:AmiCrab-Uninstall-Finish") < last_delete, "finish process started last");
    snprintf(line, sizeof(line), "Echo >>T:AmiCrab-Uninstall-Finish \"Delete >NIL: *\"%s*\" QUIET\"\n", drawer);
    if (root) {
        expect_true(!contains(text, line), "a volume root is never deleted");
        expect_true(!contains(text, ".info*\" FORCE QUIET\"") && !contains(text, "Disk.info"),
            "a volume root keeps its Disk.info");
    } else {
        char icon_lines[3 * OC_INSTALL_DRAWER_MAX + 256U];
        const char *drawer_delete;
        expect_true(contains(text, line) && !contains(text, " ALL"), "empty drawer removed, never with ALL");
        expect_true(contains(text, "deleted when nothing else is left in it."), "kept when not empty");
        /* 0.9.25: the drawer icon only after the drawer itself is gone. */
        drawer_delete = strstr(text, line);
        snprintf(icon_lines, sizeof(icon_lines),
            "Echo >>T:AmiCrab-Uninstall-Finish \"If NOT EXISTS *\"%s*\"\"\n"
            "Echo >>T:AmiCrab-Uninstall-Finish \"  Delete >NIL: *\"%s.info*\" FORCE QUIET\"\n"
            "Echo >>T:AmiCrab-Uninstall-Finish \"EndIf\"\n", drawer, drawer);
        expect_true(contains(text, icon_lines), "drawer icon removed with the drawer");
        expect_true(drawer_delete != NULL && strstr(text, icon_lines) > drawer_delete,
            "drawer icon step after the drawer delete");
        snprintf(line, sizeof(line), "Delete >NIL: \"%s.info\" FORCE QUIET\n", drawer);
        expect_true(!contains(text, line), "drawer icon never deleted directly");
    }
    /* The help is AmiCrab.guide; the OpenClaw.guide of earlier versions
     * that an update in place left behind is removed as well (0.9.23). */
    expect_true(contains(text, "AmiCrab.guide\" FORCE QUIET") && contains(text, "/deutsch/AmiCrab.guide\" FORCE QUIET"),
        "uninstaller removes the AmiCrab help");
    expect_true(contains(text, "OpenClaw.guide\" FORCE QUIET") && contains(text, "/deutsch/OpenClaw.guide\" FORCE QUIET"),
        "uninstaller removes the help of earlier versions");
    /* review4 #10: SETUP's own prefs temporary goes too. */
    expect_true(contains(text, "OpenClawNode.prefs.tmp\" FORCE QUIET") &&
        contains(text, "OpenClawNode.prefs.setup.tmp\" FORCE QUIET"), "uninstaller removes both prefs temporaries");
    /* The old fixed drawer and the retired names appear nowhere. */
    expect_true(!contains(text, "SYS:Tools/OpenClaw"), "no fixed drawer");
    expect_true(!contains(text, "/OpenClaw\"") && !contains(text, "Uninstall-OpenClaw"), "no retired names");
}

static void test_refusals(void)
{
    static char text[OC_INSTALL_SCRIPT_MAX];
    char small[64];
    expect_true(oc_install_script_text(OC_INSTALL_SCRIPT_START_NODE, "Tools", "1", text, sizeof(text)) == 0U &&
        text[0] == '\0', "relative drawer refused");
    expect_true(oc_install_script_text(OC_INSTALL_SCRIPT_START_NODE, "Work:A", "", text, sizeof(text)) == 0U,
        "version required");
    expect_true(oc_install_script_text(OC_INSTALL_SCRIPT_COUNT, "Work:A", "1", text, sizeof(text)) == 0U,
        "unknown script");
    expect_true(oc_install_script_text(OC_INSTALL_SCRIPT_UNINSTALL, "Work:A", "1", small, sizeof(small)) == 0U &&
        small[0] == '\0', "short buffer refused, nothing partial");
    expect_true(strcmp(oc_install_script_name(OC_INSTALL_SCRIPT_START_NODE), "Start-OpenClawNode") == 0 &&
        strcmp(oc_install_script_name(OC_INSTALL_SCRIPT_STOP_NODE), "Stop-OpenClawNode") == 0 &&
        strcmp(oc_install_script_name(OC_INSTALL_SCRIPT_UNINSTALL), "Uninstall-AmiCrab") == 0 &&
        oc_install_script_name(OC_INSTALL_SCRIPT_COUNT) == NULL, "script names");
}

static void test_longest(void)
{
    static char text[OC_INSTALL_SCRIPT_MAX];
    char drawer[OC_INSTALL_DRAWER_MAX + 1U];
    unsigned int i;
    memset(drawer, 'x', sizeof(drawer));
    memcpy(drawer, "Work:", 5U);
    drawer[OC_INSTALL_DRAWER_MAX] = '\0';
    for (i = 0U; i < (unsigned int)OC_INSTALL_SCRIPT_COUNT; i++)
        expect_true(oc_install_script_text((oc_install_script)i, drawer, "0.9.22-selftest", text, sizeof(text)) != 0U,
            "longest drawer fits every script");
}

static void expect_exec(const char *in, int trusted, const char *want, const char *what)
{
    char out[256];
    size_t length;
    length = oc_install_set_exec(in, strlen(in), trusted, out, sizeof(out));
    expect_true(length == strlen(want) && strcmp(out, want) == 0, what);
}

static void test_set_exec(void)
{
    char small[12];
    expect_exec("", 0, "EXEC=SAFE\n", "new prefs");
    expect_exec("EXEC=SAFE\nHOST=127.0.0.1\nPORT=18977\n", 0,
        "EXEC=SAFE\nHOST=127.0.0.1\nPORT=18977\n", "same mode: byte-identical");
    expect_exec("EXEC=SAFE\nHOST=gw.example\nPORT=18789\nTLS=1\nDEVICENAME=A1200\nFOREIGN=x\n", 1,
        "EXEC=TRUSTED\nHOST=gw.example\nPORT=18789\nTLS=1\nDEVICENAME=A1200\nFOREIGN=x\n",
        "mode changed, every other line kept");
    expect_exec("HOST=h\nexec=trusted\r\nPORT=1", 0, "HOST=h\nEXEC=SAFE\r\nPORT=1", "any case, own line ending");
    expect_exec("HOST=h\nPORT=1", 1, "HOST=h\nPORT=1\nEXEC=TRUSTED\n", "appended after a last line without newline");
    expect_exec("EXEC=SAFE\nHOST=h\nEXEC=TRUSTED\n", 1, "EXEC=TRUSTED\nHOST=h\n", "duplicate EXEC dropped");
    expect_exec("EXECUTOR=1\n", 0, "EXECUTOR=1\nEXEC=SAFE\n", "only EXEC= itself");
    expect_true(oc_install_set_exec("HOST=127.0.0.1\n", 15U, 1, small, sizeof(small)) == 0U, "does not fit");
}

static int listed(const char *const *list, const char *name)
{
    unsigned int i;
    for (i = 0U; list[i] != NULL; i++)
        if (strcmp(list[i], name) == 0) return 1;
    return 0;
}

/* 0.9.24: LICENSE and THIRD-PARTY-NOTICES.txt are installed data (rwd,
 * not executable after OpenClawStart SETUP), never programs or retired. */
static void test_package_lists(void)
{
    expect_true(listed(oc_install_data, "LICENSE"), "LICENSE is installed data");
    expect_true(listed(oc_install_data, "THIRD-PARTY-NOTICES.txt"), "notices are installed data");
    expect_true(listed(oc_install_data, "Credits.txt"), "Credits.txt stays installed data");
    expect_true(!listed(oc_install_programs, "LICENSE") && !listed(oc_install_programs, "THIRD-PARTY-NOTICES.txt"),
        "licence texts are not programs");
    expect_true(!listed(oc_install_retired_data, "LICENSE") &&
        !listed(oc_install_retired_data, "THIRD-PARTY-NOTICES.txt"), "licence texts are not retired");
    expect_true(!listed(oc_install_data, "THIRD-PARTY-NOTICES.md"), "the package name is .txt");
}

/* 0.9.25: the drawer's own icon lies next to it in the parent. */
static void test_drawer_icon_path(void)
{
    char out[OC_INSTALL_DRAWER_MAX + 8U];
    char small[12];
    char drawer[OC_INSTALL_DRAWER_MAX + 1U];
    expect_true(oc_install_drawer_icon_path(out, sizeof(out), "SYS:Tools/AmiCrab") &&
        strcmp(out, "SYS:Tools/AmiCrab.info") == 0, "drawer icon path");
    expect_true(oc_install_drawer_icon_path(out, sizeof(out), "Work:My Tools/Ami Crab") &&
        strcmp(out, "Work:My Tools/Ami Crab.info") == 0, "drawer icon path with spaces");
    expect_true(oc_install_drawer_icon_path(out, sizeof(out), "Work:AmiCrab") &&
        strcmp(out, "Work:AmiCrab.info") == 0, "drawer in a volume root");
    expect_true(!oc_install_drawer_icon_path(out, sizeof(out), "Work:") && out[0] == '\0',
        "a volume root has no drawer icon");
    expect_true(!oc_install_drawer_icon_path(out, sizeof(out), "Tools/AmiCrab"), "relative refused");
    expect_true(!oc_install_drawer_icon_path(out, sizeof(out), NULL), "NULL refused");
    expect_true(!oc_install_drawer_icon_path(small, sizeof(small), "Work:AmiCrab"), "short buffer refused");
    memset(drawer, 'x', sizeof(drawer));
    memcpy(drawer, "Work:", 5U);
    drawer[OC_INSTALL_DRAWER_MAX] = '\0';
    expect_true(oc_install_drawer_icon_path(out, sizeof(out), drawer) &&
        strlen(out) == OC_INSTALL_DRAWER_MAX + 5U, "longest drawer fits");
}

int main(void)
{
    test_package_lists();
    test_drawer_icon_path();
    test_set_exec();
    test_drawers();
    test_join();
    test_start_stop("SYS:Tools/AmiCrab");
    test_start_stop("Work:My Tools/Ami Crab");
    test_uninstall("SYS:Tools/AmiCrab", 0);
    test_uninstall("Work:My Tools/Ami Crab", 0);
    test_uninstall("Work:", 1);
    test_refusals();
    test_longest();
    if (failures != 0) {
        printf("test_install: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_install: all passed\n");
    return 0;
}
