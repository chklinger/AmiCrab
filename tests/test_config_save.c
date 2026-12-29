#include <stdio.h>
#include <string.h>

#include "openclaw/oc_config.h"
#include "openclaw/oc_config_save.h"

/*
 * 1.0.20, B-W5 (#11): the Companion.prefs save over ENV: and ENVARC: with
 * every step's failure injected. ENVARC: is written first; when a write
 * fails, what it changed is put back (the old bytes, or removed when the
 * file did not exist): ENVARC: after a failed (also a partial) write or a
 * failed ENV:, ENV: after a SetVar that left it partly written or gone,
 * for the full and the partial saves. A failed put-back is reported as
 * ROLLBACK_FAILED. "Use" never reads or touches ENVARC:. Nothing touches a
 * real file system: the io is an in-memory pair of files whose read has
 * the real read's limit (a file of capacity - 1 bytes is oversized).
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

#define ENV_PATH "ENV:OpenClaw/Companion.prefs"
#define ENVARC_PATH "ENVARC:OpenClaw/Companion.prefs"

typedef struct fake_file {
    int exists;
    int unreadable;
    char data[OC_CONFIG_FILE_CAPACITY + 16U];
    size_t length;
} fake_file;

typedef struct fake_io {
    fake_file env;
    fake_file envarc;
    /* Writes to ENVARC: numbered from 1; this one fails (0: none). */
    unsigned int fail_write_at;
    /* The failing write leaves half the new bytes (not atomic). */
    int partial_write;
    unsigned int writes;
    int fail_remove;
    /* set_env calls numbered from 1; this one fails (0: none), and
     * fail_set_env_also a second one (a failing put-back). */
    unsigned int fail_set_env;
    unsigned int fail_set_env_also;
    /* Reads of ENV: numbered from 1; this one fails like a transient read
     * error (0: none), the file itself stays intact. */
    unsigned int fail_read_env_at;
    unsigned int reads_env;
    /* What a failing set_env leaves: 0 ENV: as it was, 1 half the new
     * bytes, 2 ENV: gone. */
    int set_env_damage;
    int fail_remove_env;
    unsigned int reads_envarc;
    unsigned int touches_envarc;
    unsigned int removes;
    unsigned int set_envs;
    unsigned int remove_envs;
    /* Order of the mutating calls: 'W' write, 'R' remove, 'E' set_env,
     * 'D' remove_env. */
    char trace[16];
} fake_io;

static fake_io fake;

static void trace(char step)
{
    size_t used = strlen(fake.trace);
    if (used + 1U < sizeof(fake.trace)) {
        fake.trace[used] = step;
        fake.trace[used + 1U] = '\0';
    }
}

static fake_file *file_of(const char *path)
{
    if (strcmp(path, ENV_PATH) == 0) return &fake.env;
    if (strcmp(path, ENVARC_PATH) == 0) return &fake.envarc;
    return NULL;
}

static void put(fake_file *file, const char *text)
{
    file->exists = 1;
    file->unreadable = 0;
    file->length = strlen(text);
    memcpy(file->data, text, file->length + 1U);
}

static int same(const fake_file *file, const char *text)
{
    return file->exists && file->length == strlen(text) &&
        memcmp(file->data, text, file->length) == 0;
}

static int fake_read(void *user, const char *path, char *output, size_t capacity,
    size_t *length)
{
    fake_file *file;
    (void)user;
    file = file_of(path);
    if (file == &fake.envarc) fake.reads_envarc++;
    if (file == &fake.env && ++fake.reads_env == fake.fail_read_env_at) return -1;
    if (file == NULL || !file->exists) return 0;
    /* As read_file_locked: a file that fills capacity - 1 is oversized. */
    if (file->unreadable || file->length >= capacity - 1U) return -1;
    memcpy(output, file->data, file->length);
    output[file->length] = '\0';
    *length = file->length;
    return 1;
}

static int fake_write(void *user, const char *path, const char *data, size_t length)
{
    fake_file *file;
    (void)user;
    trace('W');
    file = file_of(path);
    if (file != &fake.envarc) return 0;
    fake.touches_envarc++;
    fake.writes++;
    if (length >= sizeof(file->data)) return 0;
    if (fake.writes == fake.fail_write_at) {
        if (fake.partial_write) {
            file->exists = 1;
            file->unreadable = 0;
            memcpy(file->data, data, length / 2U);
            file->data[length / 2U] = '\0';
            file->length = length / 2U;
        }
        return 0;
    }
    file->exists = 1;
    file->unreadable = 0;
    memcpy(file->data, data, length);
    file->data[length] = '\0';
    file->length = length;
    return 1;
}

static int fake_remove(void *user, const char *path)
{
    fake_file *file;
    (void)user;
    trace('R');
    fake.removes++;
    file = file_of(path);
    if (file == &fake.envarc) fake.touches_envarc++;
    if (file == NULL || fake.fail_remove) return 0;
    file->exists = 0;
    file->length = 0U;
    file->data[0] = '\0';
    return 1;
}

static int fake_set_env(void *user, const char *text, size_t length)
{
    (void)user;
    trace('E');
    fake.set_envs++;
    if (fake.set_envs == fake.fail_set_env || fake.set_envs == fake.fail_set_env_also) {
        if (fake.set_env_damage == 1) {
            fake.env.exists = 1;
            fake.env.unreadable = 0;
            memcpy(fake.env.data, text, length / 2U);
            fake.env.data[length / 2U] = '\0';
            fake.env.length = length / 2U;
        } else if (fake.set_env_damage == 2) {
            fake.env.exists = 0;
            fake.env.length = 0U;
        }
        return 0;
    }
    if (length >= sizeof(fake.env.data)) return 0;
    fake.env.exists = 1;
    fake.env.unreadable = 0;
    memcpy(fake.env.data, text, length);
    fake.env.data[length] = '\0';
    fake.env.length = length;
    return 1;
}

static int fake_remove_env(void *user)
{
    (void)user;
    trace('D');
    fake.remove_envs++;
    if (fake.fail_remove_env) return 0;
    fake.env.exists = 0;
    fake.env.unreadable = 0;
    fake.env.length = 0U;
    fake.env.data[0] = '\0';
    return 1;
}

static void fill(fake_file *file, char byte, size_t length)
{
    memset(file->data, byte, length);
    file->data[length] = '\0';
    file->length = length;
    file->exists = 1;
    file->unreadable = 0;
}

static int filled(const fake_file *file, char byte, size_t length)
{
    size_t i;
    if (!file->exists || file->length != length) return 0;
    for (i = 0U; i < length; i++)
        if (file->data[i] != byte) return 0;
    return 1;
}

static const oc_config_save_io io = {
    NULL, fake_read, fake_write, fake_remove, fake_set_env, fake_remove_env
};

static void reset(void)
{
    memset(&fake, 0, sizeof(fake));
}

static const char old_saved[] =
    "HOST=saved.example\r\nPORT=18789\nFOREIGN=kept by another version\nWINDOW=1,2,600,200\n";
static const char old_used[] = "HOST=used.example\nPORT=18789\nTERMLINES=5000\nWINDOW=1,2,600,200\n";
static const char new_text[] = "HOST=new.example\nPORT=18790\n";

static void test_use(void)
{
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) == OC_CONFIG_SAVE_OK);
    CHECK(same(&fake.env, new_text));
    CHECK(same(&fake.envarc, old_saved));
    CHECK(fake.reads_envarc == 0U);
    CHECK(strcmp(fake.trace, "E") == 0);

    /* Use whose ENV: fails: ENVARC: is neither read nor touched. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.env, old_used));
    CHECK(same(&fake.envarc, old_saved));
    CHECK(fake.reads_envarc == 0U);
    CHECK(strcmp(fake.trace, "E") == 0);
}

static void test_save(void)
{
    /* Success: ENVARC: first, then ENV:. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_OK);
    CHECK(same(&fake.envarc, new_text));
    CHECK(same(&fake.env, new_text));
    CHECK(strcmp(fake.trace, "WE") == 0);

    /* ENV: fails: ENVARC: gets its old bytes back (CR LF, foreign key). */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved));
    CHECK(same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "WEW") == 0);

    /* ENV: fails and there was no ENVARC: before: it is removed again. */
    reset();
    put(&fake.env, old_used);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(!fake.envarc.exists);
    CHECK(same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "WER") == 0);

    /* ... and the put-back write fails too: reported, ENVARC: new. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    fake.fail_write_at = 2U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(same(&fake.envarc, new_text));
    CHECK(same(&fake.env, old_used));

    /* ... or the removal of the new ENVARC: fails. */
    reset();
    put(&fake.env, old_used);
    fake.fail_set_env = 1U;
    fake.fail_remove = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(same(&fake.envarc, new_text));
    CHECK(same(&fake.env, old_used));

    /* ENVARC: write fails: ENV: is not set, nothing to put back. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_write_at = 1U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved));
    CHECK(same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "W") == 0);

    /* An ENVARC: that cannot be read could not be put back: untouched. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.envarc.unreadable = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    CHECK(same(&fake.env, old_used));

    /* Oversized: capacity - 1 bytes fill the real read's buffer. */
    reset();
    put(&fake.env, old_used);
    fill(&fake.envarc, 'A', OC_CONFIG_FILE_CAPACITY - 1U);
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    CHECK(fake.envarc.length == OC_CONFIG_FILE_CAPACITY - 1U);

    /* The largest readable original (capacity - 2) comes back byte for
     * byte, ENVARC: and ENV: alike. */
    reset();
    fill(&fake.env, 'C', OC_CONFIG_FILE_CAPACITY - 2U);
    fill(&fake.envarc, 'B', OC_CONFIG_FILE_CAPACITY - 2U);
    fake.fail_set_env = 1U;
    fake.set_env_damage = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(filled(&fake.envarc, 'B', OC_CONFIG_FILE_CAPACITY - 2U));
    CHECK(filled(&fake.env, 'C', OC_CONFIG_FILE_CAPACITY - 2U));

    /* A later save works normally (no state left from the failure). */
    fake.fail_set_env = 0;
    fake.trace[0] = '\0';
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_OK);
    CHECK(same(&fake.envarc, new_text) && same(&fake.env, new_text));

    /* Bad arguments write nothing. */
    reset();
    CHECK(oc_config_save_full(NULL, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(oc_config_save_full(&io, ENV_PATH, NULL, new_text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(oc_config_save_full(&io, NULL, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, NULL, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
}

static void box_of(oc_app_config *config)
{
    oc_config_defaults(config);
    config->win_left = 40L;
    config->win_top = 50L;
    config->win_width = 640UL;
    config->win_height = 220UL;
}

static int has_line(const fake_file *file, const char *line)
{
    return file->exists && strstr(file->data, line) != NULL;
}

static void test_part(void)
{
    oc_app_config box;
    oc_shot_options shot;
    box_of(&box);
    oc_shot_options_defaults(&shot);
    shot.mode = OC_SHOT_MODE_WINDOW;
    shot.delay = 7U;
    shot.hide = 0;

    /* Success: each file keeps its own lines, only WINDOW= changes. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) == OC_CONFIG_SAVE_OK);
    CHECK(has_line(&fake.env, "TERMLINES=5000") && has_line(&fake.env, "WINDOW=40,50,640,220"));
    CHECK(!has_line(&fake.envarc, "TERMLINES=") &&
        has_line(&fake.envarc, "FOREIGN=kept by another version") &&
        has_line(&fake.envarc, "WINDOW=40,50,640,220"));
    CHECK(strcmp(fake.trace, "WE") == 0);

    /* Window box, ENV: fails: ENVARC: gets its old bytes back. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved));
    CHECK(same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "WEW") == 0);

    /* Screenshot options, ENV: fails: the same. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, &shot, NULL) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved));
    CHECK(same(&fake.env, old_used));

    /* ... with a failing put-back: reported. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    fake.fail_write_at = 2U;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, &shot, NULL) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(has_line(&fake.envarc, "SHOTDELAY=7"));
    CHECK(same(&fake.env, old_used));

    /* No ENVARC:: none is created, and an ENV: failure removes nothing. */
    reset();
    put(&fake.env, old_used);
    fake.fail_set_env = 1U;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(!fake.envarc.exists);
    CHECK(fake.removes == 0U && fake.writes == 0U);
    CHECK(strcmp(fake.trace, "E") == 0);

    /* Only ENVARC: (no ENV:): it is merged and written, ENV: not set. */
    reset();
    put(&fake.envarc, old_saved);
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) == OC_CONFIG_SAVE_OK);
    CHECK(has_line(&fake.envarc, "WINDOW=40,50,640,220"));
    CHECK(!fake.env.exists && fake.set_envs == 0U);

    /* ENVARC: write fails: ENV: not set. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_write_at = 1U;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved) && same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "W") == 0);

    /* Unreadable ENV: or ENVARC:: nothing written. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.env.unreadable = 1;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    fake.env.unreadable = 0;
    fake.envarc.unreadable = 1;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    CHECK(same(&fake.env, old_used));

    /* Not mergeable (no window box): nothing written. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    box.win_width = 0UL;
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    box.win_width = 640UL;

    /* Neither file: NOT_FOUND, nothing written. */
    reset();
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
        OC_CONFIG_SAVE_NOT_FOUND);
    CHECK(fake.trace[0] == '\0');
    CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, NULL) ==
        OC_CONFIG_SAVE_INVALID);
}

/* SetVar is not atomic: a failing one may leave ENV: partly written or
 * gone. ENV: gets its old text back (or goes when there was none), for Use
 * and Save; Use still never reads or touches ENVARC:. */
static void test_env_damage(void)
{
    int damage;
    for (damage = 1; damage <= 2; damage++) {
        /* Use. */
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        fake.set_env_damage = damage;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) ==
            OC_CONFIG_SAVE_IO_ERROR);
        CHECK(same(&fake.env, old_used));
        CHECK(same(&fake.envarc, old_saved));
        CHECK(fake.reads_envarc == 0U && fake.touches_envarc == 0U);
        CHECK(strcmp(fake.trace, "EE") == 0);

        /* Save: ENV: and ENVARC: both back. */
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        fake.set_env_damage = damage;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
            OC_CONFIG_SAVE_IO_ERROR);
        CHECK(same(&fake.env, old_used));
        CHECK(same(&fake.envarc, old_saved));
        CHECK(strcmp(fake.trace, "WEEW") == 0);

        /* No ENV: before: the partial one is removed again. */
        reset();
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        fake.set_env_damage = damage;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
            OC_CONFIG_SAVE_IO_ERROR);
        CHECK(!fake.env.exists);
        CHECK(same(&fake.envarc, old_saved));
        CHECK(strcmp(fake.trace, damage == 1 ? "WEDW" : "WEW") == 0);
    }

    /* The put-back of ENV: fails too: reported; ENVARC: is put back all
     * the same. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    fake.fail_set_env_also = 2U;
    fake.set_env_damage = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(same(&fake.envarc, old_saved));
    CHECK(strcmp(fake.trace, "WEEW") == 0);

    /* Use, the same: reported, ENVARC: untouched. */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_set_env = 1U;
    fake.fail_set_env_also = 2U;
    fake.set_env_damage = 2;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(same(&fake.envarc, old_saved) && fake.touches_envarc == 0U);

    /* No ENV: before and its removal fails: reported. */
    reset();
    fake.fail_set_env = 1U;
    fake.set_env_damage = 1;
    fake.fail_remove_env = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(strcmp(fake.trace, "ED") == 0);

}

/* #11 review: an ENV: in an unknown state (unreadable, oversized, a
 * transient read error) stops Use and Save before any write or removal;
 * a following SetVar failure can then never delete an intact ENV:. A
 * missing ENV: stays fine. */
static void test_env_unknown(void)
{
    int save_envarc;
    for (save_envarc = 0; save_envarc <= 1; save_envarc++) {
        /* Unreadable. */
        reset();
        put(&fake.env, old_used);
        fake.env.unreadable = 1;
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, save_envarc) ==
            OC_CONFIG_SAVE_INVALID);
        CHECK(fake.trace[0] == '\0' && fake.remove_envs == 0U);
        fake.env.unreadable = 0;
        CHECK(same(&fake.env, old_used) && same(&fake.envarc, old_saved));

        /* Oversized (capacity - 1 bytes). */
        reset();
        fill(&fake.env, 'Z', OC_CONFIG_FILE_CAPACITY - 1U);
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, save_envarc) ==
            OC_CONFIG_SAVE_INVALID);
        CHECK(fake.trace[0] == '\0');
        CHECK(filled(&fake.env, 'Z', OC_CONFIG_FILE_CAPACITY - 1U) &&
            same(&fake.envarc, old_saved));

        /* A transient read error of an intact ENV:, then a SetVar that
         * would fail: nothing is written, nothing removed. */
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_read_env_at = 1U;
        fake.fail_set_env = 1U;
        fake.set_env_damage = 2;
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, save_envarc) ==
            OC_CONFIG_SAVE_INVALID);
        CHECK(fake.trace[0] == '\0' && fake.set_envs == 0U && fake.remove_envs == 0U);
        CHECK(same(&fake.env, old_used) && same(&fake.envarc, old_saved));
        /* The next try, with the error gone, saves normally. */
        fake.fail_read_env_at = 0U;
        fake.fail_set_env = 0U;
        fake.trace[0] = '\0';
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, save_envarc) ==
            OC_CONFIG_SAVE_OK);
        CHECK(same(&fake.env, new_text));
        CHECK(same(&fake.envarc, save_envarc ? new_text : old_saved));

        /* Missing ENV: is allowed: written, and removed again on failure. */
        reset();
        put(&fake.envarc, old_saved);
        CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, save_envarc) ==
            OC_CONFIG_SAVE_OK);
        CHECK(same(&fake.env, new_text));
    }

    /* The partial save: a transient ENV: read error writes nothing. */
    {
        oc_app_config box;
        oc_config_defaults(&box);
        box.win_left = 1L;
        box.win_top = 2L;
        box.win_width = 300UL;
        box.win_height = 100UL;
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_read_env_at = 1U;
        CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
            OC_CONFIG_SAVE_INVALID);
        CHECK(fake.trace[0] == '\0');
        CHECK(same(&fake.env, old_used) && same(&fake.envarc, old_saved));
    }

    /* A read-back error after a failed SetVar of a missing ENV: the old
     * state was known (missing), so the removal is right. */
    reset();
    fake.fail_set_env = 1U;
    fake.set_env_damage = 1;
    fake.fail_read_env_at = 2U;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 0) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(!fake.env.exists && strcmp(fake.trace, "ED") == 0);
}

/* A failing ENVARC: write that left part of the new text (not atomic):
 * ENVARC: is put back; ENV: is never set. */
static void test_envarc_damage(void)
{
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_write_at = 1U;
    fake.partial_write = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved) && same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "WW") == 0);

    /* No ENVARC: before: the partial one is removed. */
    reset();
    put(&fake.env, old_used);
    fake.fail_write_at = 1U;
    fake.partial_write = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_IO_ERROR);
    CHECK(!fake.envarc.exists && same(&fake.env, old_used));
    CHECK(strcmp(fake.trace, "WR") == 0);

    /* With an old text the put-back rewrites it (a failing remove does not
     * matter) ... */
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    fake.fail_write_at = 1U;
    fake.partial_write = 1;
    fake.fail_remove = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) == OC_CONFIG_SAVE_IO_ERROR);
    CHECK(same(&fake.envarc, old_saved));
    /* ... without one the removal of the partial file fails: reported,
     * ENV: untouched. */
    reset();
    put(&fake.env, old_used);
    fake.fail_write_at = 1U;
    fake.partial_write = 1;
    fake.fail_remove = 1;
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, new_text, 1) ==
        OC_CONFIG_SAVE_ROLLBACK_FAILED);
    CHECK(same(&fake.env, old_used) && fake.set_envs == 0U);

    /* The partial save: a partial ENVARC: write is put back too. */
    {
        oc_app_config box;
        oc_config_defaults(&box);
        box.win_left = 1L;
        box.win_top = 2L;
        box.win_width = 300UL;
        box.win_height = 100UL;
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_write_at = 1U;
        fake.partial_write = 1;
        CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
            OC_CONFIG_SAVE_IO_ERROR);
        CHECK(same(&fake.envarc, old_saved) && same(&fake.env, old_used));
        CHECK(strcmp(fake.trace, "WW") == 0);
        /* ... a damaged ENV: in a partial save comes back, ENVARC: too. */
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        fake.set_env_damage = 1;
        CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
            OC_CONFIG_SAVE_IO_ERROR);
        CHECK(same(&fake.envarc, old_saved) && same(&fake.env, old_used));
        CHECK(strcmp(fake.trace, "WEEW") == 0);
        /* ... and its put-back failing is reported. */
        reset();
        put(&fake.env, old_used);
        put(&fake.envarc, old_saved);
        fake.fail_set_env = 1U;
        fake.fail_set_env_also = 2U;
        fake.set_env_damage = 2;
        CHECK(oc_config_save_part(&io, ENV_PATH, ENVARC_PATH, NULL, &box) ==
            OC_CONFIG_SAVE_ROLLBACK_FAILED);
        CHECK(same(&fake.envarc, old_saved));
    }
}

/* A text the read could not take back is never written: it could not be
 * loaded or put back later. */
static void test_readable_size(void)
{
    static char text[OC_CONFIG_FILE_CAPACITY];
    memset(text, 'X', OC_CONFIG_FILE_CAPACITY - 1U);
    text[OC_CONFIG_FILE_CAPACITY - 1U] = '\0';
    reset();
    put(&fake.env, old_used);
    put(&fake.envarc, old_saved);
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, text, 1) == OC_CONFIG_SAVE_INVALID);
    CHECK(fake.trace[0] == '\0');
    text[OC_CONFIG_FILE_CAPACITY - 2U] = '\0';
    CHECK(oc_config_save_full(&io, ENV_PATH, ENVARC_PATH, text, 1) == OC_CONFIG_SAVE_OK);
    CHECK(filled(&fake.envarc, 'X', OC_CONFIG_FILE_CAPACITY - 2U));
    CHECK(filled(&fake.env, 'X', OC_CONFIG_FILE_CAPACITY - 2U));
}

int main(void)
{
    test_use();
    test_save();
    test_part();
    test_env_damage();
    test_env_unknown();
    test_envarc_damage();
    test_readable_size();
    if (failures != 0U) {
        printf("test_config_save: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_config_save: %u checks passed\n", checks);
    return 0;
}
