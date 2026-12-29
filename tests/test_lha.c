#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_lha.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* ------------------------------------------------ archive builder (-lh0-) */

static unsigned char archive[65536];
static size_t archive_length;

static void put16(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 255UL);
    p[1] = (unsigned char)((v >> 8) & 255UL);
}

static void put32(unsigned char *p, unsigned long v)
{
    put16(p, v & 0xffffUL);
    put16(p + 2, v >> 16);
}

/* Level 0 or 1: name holds the whole path ('\\' separated for level 0). */
static void add_level01(int level, const char *method, const char *name, const char *data, const char *ext_dir)
{
    unsigned char *h;
    size_t n;
    size_t size;
    size_t base;
    size_t i;
    size_t ext;
    unsigned char sum;
    h = archive + archive_length;
    n = strlen(name);
    base = 22U + n + 2U + (level == 1 ? 3U : 0U);
    ext = 0U;
    memset(h, 0, base);
    memcpy(h + 2, method, 5U);
    size = strlen(data);
    put32(h + 11, (unsigned long)size);
    h[19] = 0x20U;
    h[20] = (unsigned char)level;
    h[21] = (unsigned char)n;
    memcpy(h + 22, name, n);
    h[22 + n + 2] = 'A';
    if (level == 1 && ext_dir != NULL) {
        size_t d;
        unsigned char *e;
        d = strlen(ext_dir);
        put16(h + base - 2U, (unsigned long)(d + 3U));
        e = h + base;
        e[0] = 0x02U;
        memcpy(e + 1, ext_dir, d);
        for (i = 0U; i < d; i++) if (e[1 + i] == '/') e[1 + i] = 0xffU;
        put16(e + 1 + d, 0UL);
        ext = d + 3U;
    }
    put32(h + 7, (unsigned long)(size + ext));
    h[0] = (unsigned char)(base - 2U);
    sum = 0U;
    for (i = 2U; i < base; i++) sum = (unsigned char)(sum + h[i]);
    h[1] = sum;
    memcpy(h + base + ext, data, size);
    archive_length += base + ext + size;
}

/* Level 2 with a file name and an optional drawer extended header. */
static void add_level2(const char *method, const char *dir, const char *file, const char *data)
{
    unsigned char *h;
    size_t p;
    size_t size;
    size_t i;
    h = archive + archive_length;
    memset(h, 0, 512U);
    memcpy(h + 2, method, 5U);
    size = strlen(data);
    put32(h + 7, (unsigned long)size);
    put32(h + 11, (unsigned long)size);
    h[20] = 2U;
    h[23] = 'A';
    p = 24U;
    /* file name header */
    put16(h + p, (unsigned long)(strlen(file) + 3U));
    p += 2U;
    h[p] = 0x01U;
    memcpy(h + p + 1, file, strlen(file));
    p += 1U + strlen(file);
    if (dir != NULL) {
        put16(h + p, (unsigned long)(strlen(dir) + 3U));
        p += 2U;
        h[p] = 0x02U;
        memcpy(h + p + 1, dir, strlen(dir));
        for (i = 0U; i < strlen(dir); i++) if (h[p + 1 + i] == '/') h[p + 1 + i] = 0xffU;
        p += 1U + strlen(dir);
    }
    put16(h + p, 0UL);
    p += 2U;
    put16(h, (unsigned long)p);
    memcpy(h + p, data, size);
    archive_length += p + size;
}

static void finish(void)
{
    archive[archive_length++] = 0U;
}

static long mem_read(void *user, unsigned long offset, unsigned char *buffer, size_t length)
{
    (void)user;
    if (offset >= archive_length) return 0L;
    if (length > archive_length - offset) length = archive_length - (size_t)offset;
    memcpy(buffer, archive + offset, length);
    return (long)length;
}

static oc_lha_result list(oc_lha_table *table)
{
    return oc_lha_list(mem_read, NULL, (unsigned long)archive_length, table);
}

#define D "AmiCrab-0.9.38-Workbench"

static void offer_for(oc_update_offer *offer)
{
    memset(offer, 0, sizeof(*offer));
    strcpy(offer->drawer, D);
    offer->file_count = 2U;
    strcpy(offer->files[0].path, "AmiCrab");
    offer->files[0].size = 3UL;
    strcpy(offer->files[1].path, "Catalogs/deutsch/OpenClaw.catalog");
    offer->files[1].size = 4UL;
}

static void good_archive(void)
{
    archive_length = 0U;
    add_level01(1, "-lhd-", "", "", D "/");
    add_level01(1, "-lh5-", "AmiCrab", "gui", D "/");
    add_level2("-lh0-", D "/Catalogs/deutsch", "OpenClaw.catalog", "catx");
    add_level01(0, "-lh0-", D "\\README.txt", "readme", NULL);
    finish();
}

static void test_good(void)
{
    static oc_lha_table table;
    static oc_update_offer offer;
    char detail[128];
    good_archive();
    expect_true(list(&table) == OC_LHA_OK && table.count == 4U, "lists all levels");
    expect_true(table.entries[0].is_drawer && strcmp(table.entries[0].path, D) == 0, "drawer entry");
    expect_true(strcmp(table.entries[1].path, D "/AmiCrab") == 0 && table.entries[1].original_size == 3UL &&
        table.entries[1].level == 1, "level 1 with drawer header");
    expect_true(strcmp(table.entries[2].path, D "/Catalogs/deutsch/OpenClaw.catalog") == 0 && table.entries[2].level == 2,
        "level 2 with drawer header");
    expect_true(strcmp(table.entries[3].path, D "/README.txt") == 0 && table.entries[3].level == 0, "level 0 backslash");
    expect_true(table.total_original == 13UL, "total size");
    offer_for(&offer);
    expect_true(oc_lha_check(&table, &offer, detail, sizeof(detail)) == OC_LHA_OK, "table fits the offer");
    offer.files[0].size = 4UL;
    expect_true(oc_lha_check(&table, &offer, detail, sizeof(detail)) == OC_LHA_SIZE_MISMATCH, "size differs");
    offer_for(&offer);
    strcpy(offer.files[1].path, "Help/deutsch/AmiCrab.guide");
    expect_true(oc_lha_check(&table, &offer, detail, sizeof(detail)) == OC_LHA_MISSING_FILE &&
        strstr(detail, "Help/deutsch/AmiCrab.guide") != NULL, "missing file named");
    offer_for(&offer);
    strcpy(offer.drawer, "Other");
    expect_true(oc_lha_check(&table, &offer, detail, sizeof(detail)) == OC_LHA_OUTSIDE_DRAWER, "other drawer");
}

static void expect_list_or_check(oc_lha_result wanted, const char *name)
{
    static oc_lha_table table;
    static oc_update_offer offer;
    oc_lha_result result;
    char detail[128];
    result = list(&table);
    if (result == OC_LHA_OK) {
        offer_for(&offer);
        result = oc_lha_check(&table, &offer, detail, sizeof(detail));
    }
    expect_true(result == wanted, name);
}

static void test_escapes(void)
{
    static const char *const bad[] = {
        D "/../../S/Startup-Sequence",
        D "/Catalogs/../../x",
        "SYS:S/Startup-Sequence",
        D "/a:b",
        "/AmiCrab",
        D "//AmiCrab",
        D "/./AmiCrab",
        D "/Ami Crab",
        D "/Ami#?Crab"
    };
    size_t i;
    for (i = 0U; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char name[64];
        good_archive();
        archive_length--;
        add_level01(1, "-lh5-", bad[i], "x", NULL);
        finish();
        snprintf(name, sizeof(name), "unsafe name %u refused", (unsigned int)i);
        expect_list_or_check(OC_LHA_UNSAFE_NAME, name);
    }
    good_archive();
    archive_length--;
    add_level2("-lh5-", "..", "x", "y");
    finish();
    expect_list_or_check(OC_LHA_UNSAFE_NAME, "level 2 parent drawer refused");
    good_archive();
    archive_length--;
    add_level01(1, "-lh5-", "Other/x", "x", NULL);
    finish();
    expect_list_or_check(OC_LHA_OUTSIDE_DRAWER, "outside the drawer refused");
    good_archive();
    archive_length--;
    add_level01(1, "-lh5-", D, "x", NULL);
    finish();
    expect_list_or_check(OC_LHA_OUTSIDE_DRAWER, "a file named like the drawer refused");
    good_archive();
    archive_length--;
    add_level01(1, "-lh5-", "AmiCrab", "gui", D "/");
    finish();
    expect_list_or_check(OC_LHA_DUPLICATE, "duplicate entry refused");
    good_archive();
    archive_length--;
    add_level01(1, "-lh5-", "Ami\x01" "Crab", "gui", D "/");
    finish();
    expect_list_or_check(OC_LHA_UNSAFE_NAME, "control byte refused");
}

static void test_malformed(void)
{
    static oc_lha_table table;
    size_t i;
    good_archive();
    archive[15] ^= 0x55U;   /* the time field of the first header */
    expect_true(list(&table) == OC_LHA_MALFORMED, "checksum");
    good_archive();
    archive_length = 30U;
    expect_true(list(&table) == OC_LHA_MALFORMED, "truncated");
    good_archive();
    memcpy(archive + 2, "-pm0-", 5U);
    expect_true(list(&table) == OC_LHA_UNSUPPORTED, "unknown method");
    archive_length = 0U;
    add_level2("-lh0-", NULL, "x", "y");
    archive[20] = 3U;
    finish();
    expect_true(list(&table) == OC_LHA_UNSUPPORTED, "level 3");
    archive_length = 0U;
    for (i = 0U; i < OC_LHA_ENTRIES_MAX + 1U; i++) {
        char name[16];
        snprintf(name, sizeof(name), "f%u", (unsigned int)i);
        add_level2("-lh0-", D, name, "y");
    }
    finish();
    expect_true(list(&table) == OC_LHA_TOO_MANY, "entry limit");
    archive_length = 0U;
    add_level2("-lh0-", D, "x", "data");
    put32(archive + 7, 1000UL);
    finish();
    expect_true(list(&table) == OC_LHA_MALFORMED, "data beyond the end");
    /* Amiga file comment after a NUL in a level 0 name is dropped. */
    archive_length = 0U;
    add_level01(0, "-lh0-", D "\\AmiCrab", "gui", NULL);
    finish();
    expect_true(list(&table) == OC_LHA_OK && strcmp(table.entries[0].path, D "/AmiCrab") == 0, "plain level 0");
}

/* Optional: a real archive made by LhA on an Amiga (OC_LHA_REAL=path). */
static long file_read(void *user, unsigned long offset, unsigned char *buffer, size_t length)
{
    FILE *file;
    file = (FILE *)user;
    if (fseek(file, (long)offset, SEEK_SET) != 0) return -1L;
    return (long)fread(buffer, 1U, length, file);
}

static void test_real(void)
{
    static oc_lha_table table;
    const char *path;
    FILE *file;
    long size;
    unsigned int i;
    path = getenv("OC_LHA_REAL");
    if (path == NULL || path[0] == '\0') return;
    file = fopen(path, "rb");
    expect_true(file != NULL, "real archive opens");
    if (file == NULL) return;
    (void)fseek(file, 0L, SEEK_END);
    size = ftell(file);
    expect_true(oc_lha_list(file_read, file, (unsigned long)size, &table) == OC_LHA_OK && table.count > 0U,
        "real archive lists");
    fclose(file);
    for (i = 0U; i < table.count; i++)
        printf("  %c L%d %8lu %s\n", table.entries[i].is_drawer ? 'd' : '-', table.entries[i].level,
            table.entries[i].original_size, table.entries[i].path);
}

int main(void)
{
    test_good();
    test_escapes();
    test_malformed();
    test_real();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_lha: all tests passed\n");
    return 0;
}
