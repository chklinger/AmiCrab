#ifndef OPENCLAW_OC_TEST_TMPFILE_H
#define OPENCLAW_OC_TEST_TMPFILE_H

#include <stdio.h>

/*
 * A scratch file for the unit tests: written, rewound, read back, closed.
 *
 * On a host this is tmpfile(). The vbcc C library's tmpfile() returns NULL
 * on AmigaOS, so there the file is one of a few fixed names in T: opened
 * for update. AmigaDOS opens a new file exclusively, so a name that is
 * still open is skipped and the next one is taken; a closed one is
 * overwritten. The names are deleted when the test ends.
 */
#if defined(__VBCC__) || defined(AMIGA)

#include <stdlib.h>
#include <string.h>

#define OC_TEST_TMPFILE_NAMES 8U

static void oc_test_tmpfile_name(char *name, unsigned int index)
{
    strcpy(name, "T:oc-unit-test-0.tmp");
    name[15] = (char)('0' + (int)index);
}

static void oc_test_tmpfile_cleanup(void)
{
    char name[32];
    unsigned int i;
    for (i = 0U; i < OC_TEST_TMPFILE_NAMES; i++) {
        oc_test_tmpfile_name(name, i);
        (void)remove(name);
    }
}

static FILE *oc_test_tmpfile(void)
{
    static int registered;
    char name[32];
    unsigned int i;
    FILE *file;
    if (!registered) {
        registered = 1;
        (void)atexit(oc_test_tmpfile_cleanup);
    }
    for (i = 0U; i < OC_TEST_TMPFILE_NAMES; i++) {
        oc_test_tmpfile_name(name, i);
        file = fopen(name, "wb+");
        if (file != NULL) return file;
    }
    return NULL;
}

#else

static FILE *oc_test_tmpfile(void)
{
    return tmpfile();
}

#endif

#endif
