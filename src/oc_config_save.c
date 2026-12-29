#include <string.h>

#include "openclaw/oc_config_save.h"

/*
 * Static: the Amiga's stack is small, and only the window's task saves,
 * under the program's file lock over the whole call (oc_config_save.h).
 * The snapshots hold the complete old texts for the put-back, the merged
 * buffers a partial save's new texts, save_check a file read back after a
 * failed write.
 */
typedef struct save_snapshot {
    char text[OC_CONFIG_FILE_CAPACITY];
    size_t length;
    /* 1 the old text is in text, 0 there was no file, -1 unreadable. */
    int had;
} save_snapshot;

static save_snapshot env_old;
static save_snapshot envarc_old;
static char env_new[OC_CONFIG_FILE_CAPACITY];
static char envarc_new[OC_CONFIG_FILE_CAPACITY];
static char save_check[OC_CONFIG_FILE_CAPACITY];

/* The longest text the read takes back (a full buffer is oversized). */
#define SAVE_TEXT_MAX (OC_CONFIG_FILE_CAPACITY - 2U)

static int io_valid(const oc_config_save_io *io)
{
    return io != NULL && io->read != NULL && io->write != NULL && io->remove != NULL &&
        io->set_env != NULL && io->remove_env != NULL;
}

/* The file's complete text into snapshot; returns snapshot->had. */
static int take_snapshot(const oc_config_save_io *io, const char *path, save_snapshot *snapshot)
{
    int read;
    snapshot->length = 0U;
    snapshot->text[0] = '\0';
    read = io->read(io->user, path, snapshot->text, sizeof(snapshot->text), &snapshot->length);
    if (read == 1 && snapshot->length <= SAVE_TEXT_MAX) {
        snapshot->had = 1;
        return 1;
    }
    snapshot->length = 0U;
    snapshot->text[0] = '\0';
    snapshot->had = read == 0 ? 0 : -1;
    return snapshot->had;
}

/* After a failed write: does path still hold what the snapshot found? An
 * unknown old text (-1) never counts as unchanged. */
static int unchanged(const oc_config_save_io *io, const char *path, const save_snapshot *snapshot)
{
    size_t length;
    int read;
    if (snapshot->had < 0) return 0;
    length = 0U;
    read = io->read(io->user, path, save_check, sizeof(save_check), &length);
    if (snapshot->had == 0) return read == 0;
    return read == 1 && length == snapshot->length &&
        memcmp(save_check, snapshot->text, length) == 0;
}

/* ENVARC: back as the snapshot found it: 1 done. */
static int put_back_envarc(const oc_config_save_io *io, const char *path)
{
    if (envarc_old.had == 1)
        return io->write(io->user, path, envarc_old.text, envarc_old.length) != 0;
    if (envarc_old.had == 0) return io->remove(io->user, path) != 0;
    return 0;
}

/* ENV: back as the snapshot found it: 1 done. Only a known old state is
 * restored; an unknown one (never reached: the save stops before writing)
 * is not removed. */
static int put_back_env(const oc_config_save_io *io)
{
    if (env_old.had == 1) return io->set_env(io->user, env_old.text, env_old.length) != 0;
    if (env_old.had == 0) return io->remove_env(io->user) != 0;
    return 0;
}

/* A write of ENVARC: failed: put back only when it changed. 1 as before. */
static int settle_envarc(const oc_config_save_io *io, const char *path)
{
    if (unchanged(io, path, &envarc_old)) return 1;
    return put_back_envarc(io, path);
}

/* SetVar failed: ENV: may be partly written or gone. 1 as before. */
static int settle_env(const oc_config_save_io *io, const char *env_path)
{
    if (unchanged(io, env_path, &env_old)) return 1;
    return put_back_env(io);
}

/* ENV: set to text; on failure ENV: and, when it was written, ENVARC: put
 * back. Both put-backs are tried even when the first fails. */
static oc_config_save_result set_env_or_put_back(const oc_config_save_io *io,
    const char *env_path, const char *envarc_path, const char *text, size_t length,
    int envarc_written)
{
    int restored;
    if (io->set_env(io->user, text, length)) return OC_CONFIG_SAVE_OK;
    restored = settle_env(io, env_path);
    if (envarc_written && !put_back_envarc(io, envarc_path)) restored = 0;
    return restored ? OC_CONFIG_SAVE_IO_ERROR : OC_CONFIG_SAVE_ROLLBACK_FAILED;
}

oc_config_save_result oc_config_save_full(const oc_config_save_io *io,
    const char *env_path, const char *envarc_path, const char *text, int save_envarc)
{
    size_t length;
    if (!io_valid(io) || env_path == NULL || text == NULL ||
        (save_envarc && envarc_path == NULL))
        return OC_CONFIG_SAVE_INVALID;
    length = strlen(text);
    /* A file the next read would refuse could never be put back. */
    if (length > SAVE_TEXT_MAX) return OC_CONFIG_SAVE_INVALID;
    envarc_old.had = 0;
    if (save_envarc && take_snapshot(io, envarc_path, &envarc_old) < 0)
        return OC_CONFIG_SAVE_INVALID;
    /* An ENV: in an unknown state (unreadable, oversized, a transient read
     * error) could not be put back: Use and Save stop before any write. */
    if (take_snapshot(io, env_path, &env_old) < 0) return OC_CONFIG_SAVE_INVALID;
    if (save_envarc && !io->write(io->user, envarc_path, text, length))
        return settle_envarc(io, envarc_path) ? OC_CONFIG_SAVE_IO_ERROR
                                              : OC_CONFIG_SAVE_ROLLBACK_FAILED;
    return set_env_or_put_back(io, env_path, envarc_path, text, length, save_envarc);
}

static oc_config_result merge_lines(const char *text, size_t length,
    const oc_shot_options *shot, const oc_app_config *box, char *output)
{
    if (shot != NULL)
        return oc_config_set_shot_defaults(text, length, shot, output, OC_CONFIG_FILE_CAPACITY);
    return oc_config_set_window_box(text, length, box, output, OC_CONFIG_FILE_CAPACITY);
}

/* snapshot merged into output: 1 done (and short enough to read back). */
static int merge_snapshot(const save_snapshot *snapshot, const oc_shot_options *shot,
    const oc_app_config *box, char *output)
{
    return merge_lines(snapshot->text, snapshot->length, shot, box, output) == OC_CONFIG_OK &&
        strlen(output) <= SAVE_TEXT_MAX;
}

oc_config_save_result oc_config_save_part(const oc_config_save_io *io,
    const char *env_path, const char *envarc_path, const oc_shot_options *shot,
    const oc_app_config *box)
{
    int env;
    int envarc;
    if (!io_valid(io) || env_path == NULL || envarc_path == NULL ||
        (shot == NULL && box == NULL))
        return OC_CONFIG_SAVE_INVALID;
    env = take_snapshot(io, env_path, &env_old);
    if (env < 0 || (env == 1 && !merge_snapshot(&env_old, shot, box, env_new)))
        return OC_CONFIG_SAVE_INVALID;
    envarc = take_snapshot(io, envarc_path, &envarc_old);
    if (envarc < 0 || (envarc == 1 && !merge_snapshot(&envarc_old, shot, box, envarc_new)))
        return OC_CONFIG_SAVE_INVALID;
    if (env == 0 && envarc == 0) return OC_CONFIG_SAVE_NOT_FOUND;
    if (envarc == 1 && !io->write(io->user, envarc_path, envarc_new, strlen(envarc_new)))
        return settle_envarc(io, envarc_path) ? OC_CONFIG_SAVE_IO_ERROR
                                              : OC_CONFIG_SAVE_ROLLBACK_FAILED;
    if (env == 1)
        return set_env_or_put_back(io, env_path, envarc_path, env_new, strlen(env_new),
            envarc == 1);
    return OC_CONFIG_SAVE_OK;
}
