#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_lha.h"

static unsigned long le16(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8);
}

static unsigned long le32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
        ((unsigned long)p[3] << 24);
}

static int read_exact(oc_lha_read read, void *user, unsigned long offset, unsigned char *buffer, size_t length)
{
    size_t done;
    done = 0U;
    while (done < length) {
        long got;
        got = read(user, offset + (unsigned long)done, buffer + done, length - done);
        if (got < 0L) return -1;
        if (got == 0L) return 0;
        done += (size_t)got;
    }
    return 1;
}

static int method_ok(const unsigned char *m, int *is_drawer)
{
    *is_drawer = 0;
    if (m[0] != '-' || m[4] != '-') return 0;
    if (m[1] == 'l' && m[2] == 'h') {
        if (m[3] == 'd') {
            *is_drawer = 1;
            return 1;
        }
        return m[3] >= '0' && m[3] <= '7';
    }
    if (m[1] == 'l' && m[2] == 'z') return m[3] == '4' || m[3] == '5' || m[3] == 's';
    return 0;
}

/* Appends raw name bytes, turning every separator into '/'; a NUL ends
 * the name (an Amiga file comment follows it). 0 when it does not fit or
 * holds a control byte. */
static int append_name(char *out, size_t capacity, size_t *used, const unsigned char *raw, size_t length,
    int separator_after)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = raw[i];
        if (c == 0U) break;
        if (c == 0xffU || c == '\\') c = '/';
        if (c < 0x20U || c == 0x7fU) return 0;
        if (*used + 2U >= capacity) return 0;
        out[(*used)++] = (char)c;
    }
    if (separator_after && *used > 0U && out[*used - 1U] != '/') {
        if (*used + 2U >= capacity) return 0;
        out[(*used)++] = '/';
    }
    out[*used] = '\0';
    return 1;
}

oc_lha_result oc_lha_list(oc_lha_read read, void *user, unsigned long archive_size, oc_lha_table *table)
{
    static unsigned char header[OC_LHA_HEADER_MAX];
    unsigned long offset;
    if (read == NULL || table == NULL) return OC_LHA_READ_FAILED;
    memset(table, 0, sizeof(*table));
    offset = 0UL;
    for (;;) {
        oc_lha_entry entry;
        char file_name[OC_LHA_NAME_MAX];
        char drawer_name[OC_LHA_NAME_MAX];
        size_t file_used;
        size_t drawer_used;
        unsigned long header_size;
        unsigned long data_size;
        unsigned long ext_total;
        unsigned long pos;
        unsigned long next;
        int level;
        int got;
        if (offset >= archive_size) break;     /* no end mark: accepted (LhA writes one) */
        got = read_exact(read, user, offset, header, 1U);
        if (got < 0) return OC_LHA_READ_FAILED;
        if (got == 0) break;
        if (header[0] == 0U) break;            /* end of archive */
        if (offset + 22UL > archive_size) return OC_LHA_MALFORMED;
        got = read_exact(read, user, offset, header, 22U);
        if (got <= 0) return got < 0 ? OC_LHA_READ_FAILED : OC_LHA_MALFORMED;
        memset(&entry, 0, sizeof(entry));
        if (!method_ok(header + 2, &entry.is_drawer)) return OC_LHA_UNSUPPORTED;
        level = header[20];
        entry.level = level;
        entry.original_size = le32(header + 11);
        file_used = drawer_used = 0U;
        file_name[0] = drawer_name[0] = '\0';
        ext_total = 0UL;
        if (level == 0 || level == 1) {
            unsigned long name_length;
            unsigned char sum;
            unsigned long i;
            header_size = (unsigned long)header[0] + 2UL;
            if (header_size < 24UL || header_size > OC_LHA_HEADER_MAX || offset + header_size > archive_size)
                return OC_LHA_MALFORMED;
            if (read_exact(read, user, offset, header, (size_t)header_size) <= 0) return OC_LHA_MALFORMED;
            sum = 0U;
            for (i = 2UL; i < header_size; i++) sum = (unsigned char)(sum + header[i]);
            if (sum != header[1]) return OC_LHA_MALFORMED;
            name_length = header[21];
            if (22UL + name_length + 2UL > header_size) return OC_LHA_MALFORMED;
            if (!append_name(file_name, sizeof(file_name), &file_used, header + 22, (size_t)name_length, 0))
                return OC_LHA_UNSAFE_NAME;
            data_size = le32(header + 7);
            pos = offset + header_size;
            if (level == 1) {
                if (header_size < 22UL + name_length + 5UL) return OC_LHA_MALFORMED;
                next = le16(header + header_size - 2UL);
                /* Extended headers: [type][data][next size 2]. */
                while (next != 0UL) {
                    unsigned char ext[OC_LHA_NAME_MAX + 3U];
                    if (next < 3UL || next > sizeof(ext) || pos + next > archive_size) return OC_LHA_MALFORMED;
                    if (read_exact(read, user, pos, ext, (size_t)next) <= 0) return OC_LHA_MALFORMED;
                    if (ext[0] == 0x01U) {
                        file_used = 0U;
                        if (!append_name(file_name, sizeof(file_name), &file_used, ext + 1, (size_t)next - 3U, 0))
                            return OC_LHA_UNSAFE_NAME;
                    } else if (ext[0] == 0x02U) {
                        drawer_used = 0U;
                        if (!append_name(drawer_name, sizeof(drawer_name), &drawer_used, ext + 1,
                                (size_t)next - 3U, 1))
                            return OC_LHA_UNSAFE_NAME;
                    }
                    ext_total += next;
                    pos += next;
                    next = le16(ext + next - 2UL);
                    if (ext_total > OC_LHA_HEADER_MAX) return OC_LHA_MALFORMED;
                }
                if (data_size < ext_total) return OC_LHA_MALFORMED;
                data_size -= ext_total;
            }
        } else if (level == 2) {
            header_size = le16(header);
            if (header_size < 26UL || header_size > OC_LHA_HEADER_MAX || offset + header_size > archive_size)
                return OC_LHA_MALFORMED;
            if (read_exact(read, user, offset, header, (size_t)header_size) <= 0) return OC_LHA_MALFORMED;
            data_size = le32(header + 7);
            pos = 24UL;
            next = le16(header + pos);
            pos += 2UL;
            /* Extended headers: [type][data][next size 2], inside the header. */
            while (next != 0UL) {
                const unsigned char *ext;
                if (next < 3UL || pos + next > header_size) return OC_LHA_MALFORMED;
                ext = header + pos;
                if (ext[0] == 0x01U) {
                    file_used = 0U;
                    if (!append_name(file_name, sizeof(file_name), &file_used, ext + 1, (size_t)next - 3U, 0))
                        return OC_LHA_UNSAFE_NAME;
                } else if (ext[0] == 0x02U) {
                    drawer_used = 0U;
                    if (!append_name(drawer_name, sizeof(drawer_name), &drawer_used, ext + 1, (size_t)next - 3U, 1))
                        return OC_LHA_UNSAFE_NAME;
                }
                pos += next;
                next = le16(ext + (size_t)next - 2U);
            }
            pos = offset + header_size;
        } else {
            return OC_LHA_UNSUPPORTED;
        }
        {
            oc_buffer path;
            oc_buffer_init(&path, entry.path, sizeof(entry.path));
            oc_buffer_append_text(&path, drawer_name);
            oc_buffer_append_text(&path, file_name);
            if (!oc_buffer_finish(&path)) return OC_LHA_UNSAFE_NAME;
        }
        /* A drawer entry may end in '/'. */
        if (entry.is_drawer) {
            size_t n;
            n = strlen(entry.path);
            while (n > 0U && entry.path[n - 1U] == '/') entry.path[--n] = '\0';
        }
        if (entry.path[0] == '\0') return OC_LHA_UNSAFE_NAME;
        entry.packed_size = data_size;
        if (pos + data_size < pos || pos + data_size > archive_size) return OC_LHA_MALFORMED;
        if (table->count >= OC_LHA_ENTRIES_MAX) return OC_LHA_TOO_MANY;
        if (!entry.is_drawer) {
            if (entry.original_size > OC_UPDATE_FILE_SIZE_MAX) return OC_LHA_MALFORMED;
            table->total_original += entry.original_size;
        }
        table->entries[table->count++] = entry;
        offset = pos + data_size;
    }
    return OC_LHA_OK;
}

static void say(char *detail, size_t capacity, const char *what, const char *name)
{
    oc_buffer buffer;
    if (detail == NULL || capacity == 0U) return;
    oc_buffer_init(&buffer, detail, capacity);
    oc_buffer_append_text(&buffer, what);
    if (name != NULL) oc_buffer_append_text(&buffer, name);
    if (!oc_buffer_finish(&buffer)) detail[capacity - 1U] = '\0';
}

oc_lha_result oc_lha_check(const oc_lha_table *table, const oc_update_offer *offer, char *detail,
    size_t detail_capacity)
{
    size_t drawer_length;
    unsigned int i;
    unsigned int j;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (table == NULL || offer == NULL || !oc_update_name_safe(offer->drawer, 0)) return OC_LHA_MALFORMED;
    drawer_length = strlen(offer->drawer);
    for (i = 0U; i < table->count; i++) {
        const oc_lha_entry *entry;
        entry = &table->entries[i];
        if (!oc_update_name_safe(entry->path, 1)) {
            say(detail, detail_capacity, "unsafe archive name: ", entry->path);
            return OC_LHA_UNSAFE_NAME;
        }
        if (strcmp(entry->path, offer->drawer) != 0 &&
            (strncmp(entry->path, offer->drawer, drawer_length) != 0 || entry->path[drawer_length] != '/')) {
            say(detail, detail_capacity, "archive entry outside the drawer: ", entry->path);
            return OC_LHA_OUTSIDE_DRAWER;
        }
        if (!entry->is_drawer && strcmp(entry->path, offer->drawer) == 0) {
            say(detail, detail_capacity, "archive entry outside the drawer: ", entry->path);
            return OC_LHA_OUTSIDE_DRAWER;
        }
        for (j = 0U; j < i; j++)
            if (strcmp(table->entries[j].path, entry->path) == 0) {
                say(detail, detail_capacity, "archive entry twice: ", entry->path);
                return OC_LHA_DUPLICATE;
            }
    }
    for (i = 0U; i < offer->file_count; i++) {
        const oc_update_manifest_file *file;
        int found;
        file = &offer->files[i];
        found = 0;
        for (j = 0U; j < table->count && !found; j++) {
            const oc_lha_entry *entry;
            entry = &table->entries[j];
            if (strncmp(entry->path, offer->drawer, drawer_length) != 0 || entry->path[drawer_length] != '/' ||
                strcmp(entry->path + drawer_length + 1U, file->path) != 0)
                continue;
            if (entry->is_drawer) break;
            if (entry->original_size != file->size) {
                say(detail, detail_capacity, "size in the archive differs: ", file->path);
                return OC_LHA_SIZE_MISMATCH;
            }
            found = 1;
        }
        if (!found) {
            say(detail, detail_capacity, "file missing in the archive: ", file->path);
            return OC_LHA_MISSING_FILE;
        }
    }
    say(detail, detail_capacity, "archive table checked", NULL);
    return OC_LHA_OK;
}

const char *oc_lha_result_text(oc_lha_result result)
{
    switch (result) {
    case OC_LHA_OK: return "ok";
    case OC_LHA_READ_FAILED: return "read failed";
    case OC_LHA_MALFORMED: return "malformed archive";
    case OC_LHA_UNSUPPORTED: return "unsupported archive format";
    case OC_LHA_TOO_MANY: return "too many archive entries";
    case OC_LHA_UNSAFE_NAME: return "unsafe archive name";
    case OC_LHA_OUTSIDE_DRAWER: return "archive entry outside the drawer";
    case OC_LHA_DUPLICATE: return "archive entry twice";
    case OC_LHA_MISSING_FILE: return "file missing in the archive";
    case OC_LHA_SIZE_MISMATCH: return "file size in the archive differs";
    default: return "archive error";
    }
}
