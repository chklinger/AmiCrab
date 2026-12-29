#ifndef OPENCLAW_OC_UPDATE_ONLINE_H
#define OPENCLAW_OC_UPDATE_ONLINE_H

#include <stddef.h>

#include "openclaw/oc_lha.h"
#include "openclaw/oc_update.h"
#include "openclaw/oc_update_manifest.h"

/*
 * The plan of AmiCrab's online update (0.9.38), platform-free and
 * host-tested (tests/test_update_online.c). The worker
 * (src/oc_update_online_amiga.c) carries it out:
 *
 *   1. read and verify the manifest (oc_update_manifest_verify) and judge
 *      it against the running version (oc_update_judge);
 *   2. after the user chose Update: find LhA, check the free space of the
 *      install volume (oc_update_space_needed), create a fresh private
 *      staging drawer in the install drawer (oc_update_stage_name; it must
 *      not exist yet), download the archive into it with progress,
 *      compare its size and SHA-256 with the manifest;
 *   3. list the archive (oc_lha_list, oc_lha_check) and only then let LhA
 *      extract it into <stage>/x;
 *   4. move exactly the manifest's files from the staging drawer to
 *      <install>/<name>.new and swap them with oc_update_apply_ex under
 *      the record AmiCrabUpdate.pending (backups <name>.bak; header
 *      "<new> <old>", "S" after the complete swap);
 *   5. restart: OpenClawStart UPDATEWATCH starts the new AmiCrab, which
 *      confirms by deleting the record once its window is open; when it
 *      does not within the time or ends before, the watchdog rolls back
 *      and starts the previous AmiCrab. At every start AmiCrab itself
 *      also looks at a record left behind (oc_update_startup_action), so
 *      an update interrupted by a reset or a power cut is finished or
 *      undone without any network, Gateway or node.
 * The staging drawer is deleted afterwards (only the files this update
 * wrote into it).
 */

#define OC_UPDATE_STAGE_PREFIX "AmiCrabUpdate."
#define OC_UPDATE_STAGE_NAME_MAX 32U
#define OC_UPDATE_EXTRACT_DIR "x"
/* Room kept free on the volume beyond what the update writes. */
#define OC_UPDATE_SPACE_MARGIN (128UL * 1024UL)
#define OC_UPDATE_CONFIRM_SECONDS 90UL
#define OC_UPDATE_HEADER_MAX 48U

/* The swap's manifest from a verified offer: scope ONLINE, every file on
 * the online list, AmiCrab among them. 0 with a reason otherwise. */
int oc_update_online_manifest(const oc_update_offer *offer, oc_update_manifest *manifest, char *detail,
    size_t detail_capacity);

/* "<new> <old>" for the record, e.g. "0.9.38+2 0.9.38+1". */
int oc_update_online_header(const oc_update_version *offered, const oc_update_version *running, char *out,
    size_t capacity);

/* Bytes the update needs free on the install volume: the archive, every
 * extracted file, the margin (the swap itself renames, it copies nothing). */
unsigned long oc_update_space_needed(const oc_update_offer *offer, const oc_lha_table *table);

/* "AmiCrabUpdate.<8 hex digits of seed>". */
int oc_update_stage_name(unsigned long seed, char *out, size_t capacity);

/* LhA's command line: "<lha>" -I -Qa -N x "<archive>" "<dest>/". 0 when
 * a path holds a quote, a control byte or the line does not fit. */
int oc_update_lha_command(const char *lha, const char *archive, const char *dest, char *out, size_t capacity);

/* Where LhA may be, in order (the LHA= setting comes first when set). */
extern const char *const oc_update_lha_places[];
extern const unsigned int oc_update_lha_place_count;

typedef struct oc_update_pending_info {
    int valid;
    oc_update_version offered;
    oc_update_version previous;
    int complete;         /* the "S" line */
    unsigned int files;   /* R and N lines */
} oc_update_pending_info;

/* Parses AmiCrabUpdate.pending. */
void oc_update_pending_parse(const char *text, size_t length, oc_update_pending_info *info);

typedef enum oc_update_startup {
    OC_UPDATE_STARTUP_NONE = 0,      /* no record */
    OC_UPDATE_STARTUP_CONFIRM = 1,   /* this is the new version: delete the record */
    OC_UPDATE_STARTUP_ROLLBACK = 2,  /* swap not complete, or the old one runs */
    OC_UPDATE_STARTUP_LEAVE = 3      /* a record of other versions: leave it */
} oc_update_startup;

oc_update_startup oc_update_startup_action(int record_exists, const oc_update_pending_info *info,
    const oc_update_version *running);

/*
 * The headline for the watchdog's AmiCrabUpdate.result note at this start
 * (review3 #5): UNDONE (also an untagged note of an older watchdog, as
 * before), UNDO_FAILED or NOT_UNDONE. NONE: only log it. A note that the
 * update was not undone, or that undoing failed, is superseded when this
 * start itself confirmed or rolled back the record (its own message is
 * the current state).
 */
oc_update_note_kind oc_update_note_headline(const char *note, oc_update_startup action);

#endif
