#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_update_online.h"

const char *const oc_update_lha_places[] = {
    "C:LhA",
    "SYS:C/LhA",
    "SYS:Utilities/LhA",
    "SYS:Tools/LhA"
};
const unsigned int oc_update_lha_place_count = 4U;

static void say(char *detail, size_t capacity, const char *first, const char *second)
{
    oc_buffer buffer;
    if (detail == NULL || capacity == 0U) return;
    oc_buffer_init(&buffer, detail, capacity);
    oc_buffer_append_text(&buffer, first);
    if (second != NULL) oc_buffer_append_text(&buffer, second);
    if (!oc_buffer_finish(&buffer)) detail[capacity - 1U] = '\0';
}

int oc_update_online_manifest(const oc_update_offer *offer, oc_update_manifest *manifest, char *detail,
    size_t detail_capacity)
{
    unsigned int i;
    int has_program;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (offer == NULL || manifest == NULL) return 0;
    memset(manifest, 0, sizeof(*manifest));
    if (offer->file_count == 0U || offer->file_count > OC_UPDATE_FILES_MAX) {
        say(detail, detail_capacity, "too many files in the update", NULL);
        return 0;
    }
    manifest->scope = OC_UPDATE_SCOPE_ONLINE;
    if (!oc_update_version_format(&offer->version, 1, manifest->version, sizeof(manifest->version))) return 0;
    has_program = 0;
    for (i = 0U; i < offer->file_count; i++) {
        const oc_update_manifest_file *file;
        file = &offer->files[i];
        if (oc_update_scope_kind(OC_UPDATE_SCOPE_ONLINE, file->path) < 0) {
            say(detail, detail_capacity, "the update may not replace ", file->path);
            memset(manifest, 0, sizeof(*manifest));
            return 0;
        }
        if (strlen(file->path) >= sizeof(manifest->files[i].name)) return 0;
        strcpy(manifest->files[i].name, file->path);
        strcpy(manifest->files[i].sha256, file->sha256);
        manifest->files[i].size = file->size;
        if (strcmp(file->path, "AmiCrab") == 0) has_program = 1;
    }
    manifest->count = offer->file_count;
    if (!has_program) {
        say(detail, detail_capacity, "the update does not contain AmiCrab", NULL);
        memset(manifest, 0, sizeof(*manifest));
        return 0;
    }
    if (oc_update_validate(manifest, detail, detail_capacity) != OC_UPDATE_OK) {
        memset(manifest, 0, sizeof(*manifest));
        return 0;
    }
    return 1;
}

int oc_update_online_header(const oc_update_version *offered, const oc_update_version *running, char *out,
    size_t capacity)
{
    char a[OC_UPDATE_VERSION_TEXT + 8U];
    char b[OC_UPDATE_VERSION_TEXT + 8U];
    oc_buffer buffer;
    if (offered == NULL || running == NULL || out == NULL) return 0;
    if (!oc_update_version_format(offered, 1, a, sizeof(a)) || !oc_update_version_format(running, 1, b, sizeof(b)))
        return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, a);
    oc_buffer_append_char(&buffer, ' ');
    oc_buffer_append_text(&buffer, b);
    return oc_buffer_finish(&buffer);
}

unsigned long oc_update_space_needed(const oc_update_offer *offer, const oc_lha_table *table)
{
    unsigned long need;
    if (offer == NULL) return 0UL;
    need = offer->archive_size + OC_UPDATE_SPACE_MARGIN;
    if (table != NULL) need += table->total_original;
    else {
        unsigned int i;
        /* Before the archive is there: at least the listed files. */
        for (i = 0U; i < offer->file_count; i++) need += offer->files[i].size;
    }
    return need;
}

int oc_update_stage_name(unsigned long seed, char *out, size_t capacity)
{
    static const char digits[] = "0123456789abcdef";
    oc_buffer buffer;
    char hex[9];
    unsigned int i;
    for (i = 0U; i < 8U; i++) hex[i] = digits[(seed >> (28U - i * 4U)) & 15UL];
    hex[8] = '\0';
    if (out == NULL) return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, OC_UPDATE_STAGE_PREFIX);
    oc_buffer_append_text(&buffer, hex);
    return oc_buffer_finish(&buffer);
}

static int quotable(const char *text)
{
    size_t i;
    if (text == NULL || text[0] == '\0') return 0;
    for (i = 0U; text[i] != '\0'; i++) {
        unsigned char c;
        c = (unsigned char)text[i];
        if (c < 0x20U || c == 0x7fU || c == '"' || c == '*' || c == '\n') return 0;
    }
    return 1;
}

int oc_update_lha_command(const char *lha, const char *archive, const char *dest, char *out, size_t capacity)
{
    oc_buffer buffer;
    size_t n;
    if (out == NULL || capacity == 0U) return 0;
    out[0] = '\0';
    if (!quotable(lha) || !quotable(archive) || !quotable(dest)) return 0;
    n = strlen(dest);
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_char(&buffer, '"');
    oc_buffer_append_text(&buffer, lha);
    oc_buffer_append_text(&buffer, "\" -I -Qa -N x \"");
    oc_buffer_append_text(&buffer, archive);
    oc_buffer_append_text(&buffer, "\" \"");
    oc_buffer_append_text(&buffer, dest);
    if (dest[n - 1U] != '/' && dest[n - 1U] != ':') oc_buffer_append_char(&buffer, '/');
    oc_buffer_append_char(&buffer, '"');
    if (!oc_buffer_finish(&buffer)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

void oc_update_pending_parse(const char *text, size_t length, oc_update_pending_info *info)
{
    size_t start;
    size_t end;
    int line;
    if (info == NULL) return;
    memset(info, 0, sizeof(*info));
    if (text == NULL) return;
    line = 0;
    for (start = 0U; start < length; start = end + 1U) {
        char buffer[OC_UPDATE_HEADER_MAX];
        size_t n;
        end = start;
        while (end < length && text[end] != '\n') end++;
        n = end - start;
        line++;
        if (line == 1) {
            char *blank;
            if (n == 0U || n >= sizeof(buffer)) return;
            memcpy(buffer, text + start, n);
            buffer[n] = '\0';
            blank = strchr(buffer, ' ');
            if (blank == NULL) return;
            *blank = '\0';
            if (!oc_update_version_parse_full(buffer, &info->offered) ||
                !oc_update_version_parse_full(blank + 1, &info->previous))
                return;
            info->valid = 1;
            continue;
        }
        if (n == 1U && text[start] == 'S') info->complete = 1;
        else if (n > 2U && (text[start] == 'R' || text[start] == 'N') && text[start + 1U] == ' ') info->files++;
    }
}

oc_update_startup oc_update_startup_action(int record_exists, const oc_update_pending_info *info,
    const oc_update_version *running)
{
    if (!record_exists) return OC_UPDATE_STARTUP_NONE;
    if (info == NULL || running == NULL) return OC_UPDATE_STARTUP_LEAVE;
    /* A record that cannot be read was not written completely: the swap
     * had not started (it is written before the first rename) or the
     * files are mixed; undoing is right in both cases (R/N lines only,
     * idempotent). */
    if (!info->valid) return OC_UPDATE_STARTUP_ROLLBACK;
    if (!info->complete) return OC_UPDATE_STARTUP_ROLLBACK;
    if (oc_update_version_compare(running, &info->offered) == 0) return OC_UPDATE_STARTUP_CONFIRM;
    if (oc_update_version_compare(running, &info->previous) == 0) return OC_UPDATE_STARTUP_ROLLBACK;
    return OC_UPDATE_STARTUP_LEAVE;
}

oc_update_note_kind oc_update_note_headline(const char *note, oc_update_startup action)
{
    oc_update_note_kind kind;
    kind = oc_update_note_classify(note);
    switch (kind) {
    case OC_UPDATE_NOTE_LEGACY:
    case OC_UPDATE_NOTE_UNDONE:
        return OC_UPDATE_NOTE_UNDONE;
    case OC_UPDATE_NOTE_UNDO_FAILED:
    case OC_UPDATE_NOTE_NOT_UNDONE:
        if (action == OC_UPDATE_STARTUP_CONFIRM || action == OC_UPDATE_STARTUP_ROLLBACK)
            return OC_UPDATE_NOTE_NONE;
        return kind;
    default:
        return OC_UPDATE_NOTE_NONE;
    }
}
