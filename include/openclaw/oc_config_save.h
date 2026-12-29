#ifndef OPENCLAW_OC_CONFIG_SAVE_H
#define OPENCLAW_OC_CONFIG_SAVE_H

#include <stddef.h>

#include "openclaw/oc_config.h"

/*
 * The Companion.prefs save as one transaction over ENV: and ENVARC:
 * (1.0.20, B-W5, #11), independent of AmigaDOS so the host tests can
 * inject every failure (oc_config_amiga.c supplies the real file and
 * SetVar calls).
 *
 * Before anything is written, the complete old text of each file the save
 * will write is read (ENVARC: for Save, ENV: always). ENVARC: is written
 * first (atomically, by the io's write), ENV: second (SetVar, which is not
 * atomic: a failure may leave ENV: partly written or gone). When a write
 * fails, the file is read back: if it still holds its old text (or is
 * still absent), nothing is put back; otherwise it gets its old text again,
 * or is removed when there was none. When ENV: fails after ENVARC: was
 * written, ENVARC: is put back too. So a failed save leaves both files as
 * they were, also a partial one, and the result is IO_ERROR.
 *
 * ROLLBACK_FAILED: a put-back failed as well; ENV: or ENVARC: may hold the
 * new or a partial text. The caller must say so (the user saves again).
 *
 * A file whose state is unknown is never written or removed: when ENV:
 * (Use and Save) or ENVARC: (Save) exists but cannot be read (oversized,
 * a read error, also a transient one), the save stops before any write
 * (INVALID): it could not be put back, and a removal could delete an
 * intact file. A missing file is fine (read returns 0 only for a file that
 * really does not exist, never for a failed open). A text the read could
 * not take back (OC_CONFIG_FILE_CAPACITY - 1 bytes or more) is never
 * written (INVALID).
 *
 * "Use" (save_envarc 0) reads, writes and removes only ENV:; ENVARC: is
 * never read or touched.
 *
 * Locking and reentrancy: the functions keep their texts in static
 * buffers (the Amiga's stack is small) and are not reentrant. The caller
 * holds the program's file lock (oc_chat_amiga_files_obtain) over the
 * whole call, so no other task reads or writes ENV: or ENVARC: between
 * the snapshot, the writes and the put-back; the io's calls may take the
 * same lock again (it nests). Only the window's task saves.
 */

typedef struct oc_config_save_io {
    void *user;
    /* 1 read (output NUL-terminated, *length set), 0 no such file (and
     * only then: a file that exists but cannot be opened is -1), -1
     * unreadable or too large: a file of capacity - 1 bytes or more does
     * not fit (the real read treats a full buffer as oversized). */
    int (*read)(void *user, const char *path, char *output, size_t capacity,
        size_t *length);
    /* Replaces the file atomically: 1 done, 0 failed (the file is read
     * back then and put back when it changed). */
    int (*write)(void *user, const char *path, const char *data, size_t length);
    /* 1 when the file is gone afterwards (also when there was none). */
    int (*remove)(void *user, const char *path);
    /* Sets ENV: to length bytes of text: 1 done, 0 failed, ENV: possibly
     * partly written or gone. */
    int (*set_env)(void *user, const char *text, size_t length);
    /* Removes the ENV: variable: 1 when it is gone afterwards. */
    int (*remove_env)(void *user);
} oc_config_save_io;

typedef enum oc_config_save_result {
    OC_CONFIG_SAVE_OK = 0,
    OC_CONFIG_SAVE_NOT_FOUND = 1,
    OC_CONFIG_SAVE_INVALID = 2,
    OC_CONFIG_SAVE_IO_ERROR = 3,
    /* A write failed and a file could not be put back either. */
    OC_CONFIG_SAVE_ROLLBACK_FAILED = 4
} oc_config_save_result;

/*
 * Full save of text (Settings "Save" with save_envarc, "Use" without:
 * then only ENV: is set and ENVARC: is never read or touched). env_path is
 * where ENV: is read for its snapshot.
 */
oc_config_save_result oc_config_save_full(const oc_config_save_io *io,
    const char *env_path, const char *envarc_path, const char *text, int save_envarc);

/*
 * Partial save: the Screenshot options' lines (shot) or else the window
 * box (box) merged into each of ENV: (read from env_path, set through
 * set_env) and ENVARC: that exists, each its own text; a missing ENVARC:
 * is not created and a missing ENV: is not set. Both texts are read and
 * merged before anything is written: an unreadable or unmergeable file
 * writes nothing (INVALID); neither file: NOT_FOUND.
 */
oc_config_save_result oc_config_save_part(const oc_config_save_io *io,
    const char *env_path, const char *envarc_path, const oc_shot_options *shot,
    const oc_app_config *box);

#endif
