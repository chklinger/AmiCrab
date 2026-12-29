#ifndef OPENCLAW_OC_LHA_H
#define OPENCLAW_OC_LHA_H

#include <stddef.h>

#include "openclaw/oc_update_manifest.h"

/*
 * Reading the table of an LhA archive without extracting it (0.9.38), for
 * the online update. Platform-free, host-tested (tests/test_lha.c).
 *
 * The update extracts with the user's own LhA, but before that it lists
 * the archive here and refuses it unless every entry is harmless:
 * header levels 0, 1 and 2 (what LhA, lha and LhA's -H options write),
 * methods -lh0- .. -lh7-, -lhd- (a drawer), -lz4-, -lz5-, -lzs-; every
 * name (drawer and file name joined, '\\', '/' and 0xFF as separators, an
 * Amiga file comment after a NUL dropped) a safe relative path inside the
 * archive's one top-level drawer (oc_update_name_safe: no volume ':', no
 * leading '/', no empty, "." or ".." part), each at most once, and every
 * file the signed manifest names present exactly once with its size.
 * Nothing in the archive can then land outside the private staging
 * drawer LhA extracts into, and nothing unlisted is ever installed: only
 * the manifest's files are taken from the staging drawer, after their
 * SHA-256 matched.
 */

#define OC_LHA_ENTRIES_MAX 48U
#define OC_LHA_NAME_MAX 160U
#define OC_LHA_HEADER_MAX 4096U

typedef struct oc_lha_entry {
    char path[OC_LHA_NAME_MAX];   /* '/' separated */
    unsigned long original_size;
    unsigned long packed_size;
    int is_drawer;
    int level;
} oc_lha_entry;

typedef struct oc_lha_table {
    unsigned int count;
    oc_lha_entry entries[OC_LHA_ENTRIES_MAX];
    unsigned long total_original;
} oc_lha_table;

/* Reads up to length bytes at offset; returns the bytes read (0 at the
 * end), or a negative value on an error. */
typedef long (*oc_lha_read)(void *user, unsigned long offset, unsigned char *buffer, size_t length);

typedef enum oc_lha_result {
    OC_LHA_OK = 0,
    OC_LHA_READ_FAILED = 1,
    OC_LHA_MALFORMED = 2,        /* truncated, bad header, bad checksum */
    OC_LHA_UNSUPPORTED = 3,      /* header level, method */
    OC_LHA_TOO_MANY = 4,
    OC_LHA_UNSAFE_NAME = 5,      /* a path that could leave the drawer */
    OC_LHA_OUTSIDE_DRAWER = 6,   /* not inside the manifest's drawer */
    OC_LHA_DUPLICATE = 7,
    OC_LHA_MISSING_FILE = 8,     /* a manifest file is absent or a drawer */
    OC_LHA_SIZE_MISMATCH = 9     /* a manifest file has another size */
} oc_lha_result;

/* Lists the archive of archive_size bytes. */
oc_lha_result oc_lha_list(oc_lha_read read, void *user, unsigned long archive_size, oc_lha_table *table);

/* Checks a listed table against the verified offer (see above); detail
 * names the entry. */
oc_lha_result oc_lha_check(const oc_lha_table *table, const oc_update_offer *offer, char *detail,
    size_t detail_capacity);

const char *oc_lha_result_text(oc_lha_result result);

#endif
