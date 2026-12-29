/*
 * #98: what the generated uninstaller leaves in a drawer.
 *
 * Host only (POSIX). Builds Uninstall-AmiCrab for "Work:AmiCrab", maps that
 * drawer to a fresh mkdtemp directory under $TMPDIR and carries out its
 * Delete lines there: "FORCE" lines remove one named regular file, the
 * others an empty directory, exactly as AmigaDOS Delete without ALL does.
 * The drawer holds every file AmiCrab itself creates - including the ".bak"
 * of an interrupted credential or prefs write, the online update's record
 * and result and the terminal grant marker - next to foreign files and a
 * randomly named online-update staging drawer. Afterwards every own file
 * must be gone, every foreign file, ENVARC-like name and the staging drawer
 * must still be there, and without foreign files only the uninstaller
 * itself (removed by its finish process) may be left.
 */
#if defined(__linux__)
#define _XOPEN_SOURCE 700 /* mkdtemp, lstat under -std=c89 (macOS has them by default) */
#endif
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "openclaw/oc_credstore.h"
#include "openclaw/oc_install.h"
#include "openclaw/oc_term_grant.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_online.h"
#include "openclaw/oc_version.h"

#define DRAWER "Work:AmiCrab"
/* Mirrors OC_UPDATE_RESULT_NAME (oc_update_online_amiga.h) and
 * UPDATE_RESULT_NAME (openclaw_start.c), whose headers need the Amiga
 * includes; the Makefile rule greps both for this literal (#98). */
#define RESULT_NAME "AmiCrabUpdate.result"

static int failures;
static char root[512];

static void expect_true(int condition, const char *what)
{
    if (!condition) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

/* Every file AmiCrab writes into its drawer (slot names x suffixes and
 * the fixed names); the uninstaller must remove each one. */
static const char *const own_files[] = {
    "AmiCrab", "OpenClawNode", "OpenClawStart", "AmiCrab.info", "README.txt",
    "AmiCrab.guide", "Credits.txt", "LICENSE", "THIRD-PARTY-NOTICES.txt",
    "OpenClaw.guide", "Start-OpenClawNode", "Stop-OpenClawNode",
    "OpenClaw.identity", "OpenClaw.identity.tmp",
    "OpenClawNode.prefs", "OpenClawNode.prefs.tmp", "OpenClawNode.prefs.setup.tmp",
    "OpenClawNode.prefs" OC_UPDATE_BACKUP_SUFFIX,
    OC_UPDATE_PENDING_NAME, OC_UPDATE_ONLINE_PENDING_NAME, RESULT_NAME,
    "OpenClaw.token", "OpenClaw.token.bak", "OpenClaw.token.bind", "OpenClaw.token.5.bind.bak",
    "gateway-token", "gateway-token.tmp", "gateway-token.bind.tmp",
    "OpenClawChat.credentials", "OpenClawChat.credentials" OC_CREDSTORE_BACKUP_SUFFIX,
    "OpenClawChat.credentials" OC_CREDSTORE_TEMP_SUFFIX,
    "OpenClawChat.credentials" OC_CREDSTORE_OLD_SUFFIX,
    "OpenClawChat.credentials" OC_TERM_GRANT_SUFFIX,
    "OpenClawChat.credentials.2", "OpenClawChat.credentials.2.bak",
    "OpenClawChat.credentials.2" OC_TERM_GRANT_SUFFIX,
    "OpenClawChat.credentials.3.adp", "OpenClawChat.credentials.4.act",
    "OpenClawChat.credentials.5", "OpenClawChat.credentials.5.bak",
    "credentials.occr", "credentials.occr" OC_CREDSTORE_BACKUP_SUFFIX, "credentials.occr.old",
    "AmiCrab.new", "AmiCrab.bak", "OpenClawNode.bak", "LICENSE.new",
    "Help/deutsch/AmiCrab.guide", "Help/deutsch/OpenClaw.guide",
    "Catalogs/deutsch/OpenClaw.catalog", "Catalogs/deutsch/OpenClaw.catalog.bak",
    NULL
};

/* Not AmiCrab's (or not identifiable as such without a pattern): kept. */
static const char *const foreign_files[] = {
    "MyNotes.txt", "OpenClawChat.credentials.6", "OpenClawChat.credentials.bak2",
    "AmiCrabUpdate.notes", "Companion.prefs", "OpenClawNode.prefs.bak.old",
    "Help/deutsch/Mine.guide", NULL
};
#define STAGE_FILE "AmiCrabUpdate.0badf00d/AmiCrab"

static void host_path(char *out, size_t capacity, const char *name)
{
    (void)snprintf(out, capacity, "%s/%s", root, name);
}

static void make_parents(const char *name)
{
    char path[1024];
    char *slash;
    host_path(path, sizeof(path), name);
    for (slash = strchr(path + strlen(root) + 1U, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        (void)mkdir(path, 0700);
        *slash = '/';
    }
}

static void touch(const char *name)
{
    char path[1024];
    FILE *file;
    make_parents(name);
    host_path(path, sizeof(path), name);
    file = fopen(path, "wb");
    expect_true(file != NULL, "fixture written");
    if (file != NULL) {
        (void)fputs("fixture\n", file);
        (void)fclose(file);
    }
}

static int exists(const char *name)
{
    char path[1024];
    struct stat st;
    host_path(path, sizeof(path), name);
    return lstat(path, &st) == 0;
}

/* "Delete >NIL: "<drawer>/<name>" [FORCE ]QUIET": only names inside the
 * drawer, never a pattern; a FORCE line removes a regular file, the other
 * an empty directory. Returns the number of lines carried out. */
static unsigned int run_deletes(const char *script)
{
    static const char head[] = "Delete >NIL: \"" DRAWER "/";
    const char *line;
    unsigned int done;
    done = 0U;
    for (line = script; line != NULL && *line != '\0'; ) {
        const char *end = strchr(line, '\n');
        size_t length = end != NULL ? (size_t)(end - line) : strlen(line);
        if (length > sizeof(head) - 1U && strncmp(line, head, sizeof(head) - 1U) == 0) {
            char name[512];
            char path[1024];
            const char *close_quote;
            const char *start = line + sizeof(head) - 1U;
            struct stat st;
            int force;
            close_quote = memchr(start, '"', length - (size_t)(start - line));
            expect_true(close_quote != NULL, "quoted target");
            if (close_quote == NULL || (size_t)(close_quote - start) >= sizeof(name)) break;
            memcpy(name, start, (size_t)(close_quote - start));
            name[close_quote - start] = '\0';
            expect_true(strchr(name, '#') == NULL && strchr(name, '?') == NULL && strchr(name, '*') == NULL &&
                strstr(name, "..") == NULL && name[0] != '/', "plain name inside the drawer");
            force = strncmp(close_quote, "\" FORCE QUIET", 13U) == 0;
            expect_true(force || strncmp(close_quote, "\" QUIET", 7U) == 0, "known Delete form");
            host_path(path, sizeof(path), name);
            if (lstat(path, &st) == 0) {
                if (S_ISDIR(st.st_mode)) (void)rmdir(path); /* Delete without ALL: only when empty. */
                else if (force) (void)unlink(path);
            }
            done++;
        }
        line = end != NULL ? end + 1 : NULL;
    }
    return done;
}

static unsigned int left_in(const char *relative, char *first, size_t capacity)
{
    char path[1024];
    DIR *dir;
    struct dirent *entry;
    unsigned int n;
    n = 0U;
    if (relative[0] == '\0') (void)snprintf(path, sizeof(path), "%s", root);
    else host_path(path, sizeof(path), relative);
    dir = opendir(path);
    if (dir == NULL) return 0U;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        if (n == 0U && first != NULL) (void)snprintf(first, capacity, "%s", entry->d_name);
        n++;
    }
    (void)closedir(dir);
    return n;
}

static void clean_tree(const char *path)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    if (dir == NULL) {
        (void)unlink(path);
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[1024];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        (void)snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        clean_tree(child);
    }
    (void)closedir(dir);
    (void)rmdir(path);
}

static void test_names(void)
{
    /* The suffixes the writers use are the ones listed (#98). */
    expect_true(strcmp(OC_CREDSTORE_BACKUP_SUFFIX, ".bak") == 0, "credential backup suffix");
    expect_true(strcmp(OC_UPDATE_BACKUP_SUFFIX, ".bak") == 0, "prefs backup suffix");
    expect_true(strcmp(OC_UPDATE_ONLINE_PENDING_NAME, "AmiCrabUpdate.pending") == 0, "online record name");
    expect_true(strcmp(OC_TERM_GRANT_SUFFIX, ".terminal") == 0, "terminal grant suffix");
    expect_true(strncmp(OC_UPDATE_STAGE_PREFIX, STAGE_FILE, strlen(OC_UPDATE_STAGE_PREFIX)) == 0,
        "staging drawer fixture uses the real prefix");
    /* The new secret-bearing names fit a 30-character FFS name. */
    expect_true(strlen("OpenClawChat.credentials.5.bak") <= 30U && strlen("OpenClawNode.prefs.bak") <= 30U &&
        strlen("AmiCrabUpdate.pending") <= 30U && strlen(RESULT_NAME) <= 30U, "names fit FFS");
}

static void run_case(int with_foreign)
{
    static char text[OC_INSTALL_SCRIPT_MAX];
    char first[256];
    size_t length;
    unsigned int i;
    unsigned int deletes;
    char tmpl[600];
    const char *tmp = getenv("TMPDIR");
    if (tmp == NULL || tmp[0] == '\0' || strlen(tmp) + 32U > sizeof(tmpl)) {
        expect_true(0, "TMPDIR set");
        return;
    }
    (void)snprintf(tmpl, sizeof(tmpl), "%s%soc-uninst98-XXXXXX", tmp, tmp[strlen(tmp) - 1U] == '/' ? "" : "/");
    if (mkdtemp(tmpl) == NULL) {
        expect_true(0, "mkdtemp");
        return;
    }
    (void)snprintf(root, sizeof(root), "%s", tmpl);
    for (i = 0U; own_files[i] != NULL; i++) touch(own_files[i]);
    touch("Uninstall-AmiCrab");
    if (with_foreign) {
        for (i = 0U; foreign_files[i] != NULL; i++) touch(foreign_files[i]);
        touch(STAGE_FILE);
    }
    length = oc_install_script_text(OC_INSTALL_SCRIPT_UNINSTALL, DRAWER, OC_APP_VERSION, text, sizeof(text));
    expect_true(length != 0U, "uninstaller built");
    deletes = run_deletes(text);
    expect_true(deletes > 50U, "Delete lines carried out");
    for (i = 0U; own_files[i] != NULL; i++) {
        if (exists(own_files[i])) {
            failures++;
            printf("FAIL: own file left: %s\n", own_files[i]);
        }
    }
    if (with_foreign) {
        for (i = 0U; foreign_files[i] != NULL; i++) {
            if (!exists(foreign_files[i])) {
                failures++;
                printf("FAIL: foreign file deleted: %s\n", foreign_files[i]);
            }
        }
        expect_true(exists(STAGE_FILE), "staging drawer and its content kept (no pattern)");
        expect_true(exists("Help/deutsch"), "help drawer with a foreign file kept");
    } else {
        /* Only the uninstaller is left; its finish process deletes it and
         * then the empty drawer. */
        expect_true(left_in("", first, sizeof(first)) == 1U && strcmp(first, "Uninstall-AmiCrab") == 0,
            "drawer empty except the uninstaller");
        expect_true(!exists("Help") && !exists("Catalogs"), "empty help and catalog drawers removed");
    }
    clean_tree(root);
}

int main(void)
{
    test_names();
    run_case(0);
    run_case(1);
    if (failures != 0) {
        printf("test_install_leftovers: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_install_leftovers: all passed\n");
    return 0;
}
