#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_socket_amiga.h"
#include "openclaw/oc_update_net.h"
#include "openclaw/oc_update_online.h"
#include "openclaw/oc_update_prefs.h"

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

/* --- timing and progress (#128) --------------------------------------------- */

void oc_update_timing_add(unsigned long *slot, unsigned long start_ms, unsigned long end_ms)
{
    unsigned long spent;
    if (slot == NULL) return;
    spent = (end_ms - start_ms) & 0xFFFFFFFFUL;
    if (spent >= 0x80000000UL) return;
    if (spent > 0xFFFFFFFFUL - *slot) *slot = 0xFFFFFFFFUL;
    else *slot += spent;
}

unsigned long oc_update_timing_rate(unsigned long bytes, unsigned long ms)
{
    unsigned long whole;
    unsigned long rest;
    unsigned long part;
    if (ms == 0UL) return 0UL;
    whole = bytes / ms;
    rest = bytes % ms;
    if (whole > 0xFFFFFFFFUL / 1000UL) return 0xFFFFFFFFUL;
    whole *= 1000UL;
    /* rest < ms; rest * 1000 fits while ms < 4294967 (71 minutes). */
    if (rest > 0xFFFFFFFFUL / 1000UL) part = rest / (ms / 1000UL);
    else part = rest * 1000UL / ms;
    if (part > 0xFFFFFFFFUL - whole) return 0xFFFFFFFFUL;
    return whole + part;
}

static void timing_field(oc_buffer *buffer, const char *name, unsigned long value)
{
    oc_buffer_append_text(buffer, name);
    oc_buffer_append_ulong(buffer, value);
}

int oc_update_timing_format(const oc_update_timing *t, char *out, size_t capacity)
{
    oc_buffer buffer;
    if (out == NULL || capacity == 0U) return 0;
    if (t == NULL) {
        out[0] = '\0';
        return 0;
    }
    oc_buffer_init(&buffer, out, capacity);
    timing_field(&buffer, "conn=", t->connections);
    timing_field(&buffer, " connect=", t->connect_ms);
    timing_field(&buffer, " tls=", t->tls_ms);
    timing_field(&buffer, " send=", t->send_ms);
    timing_field(&buffer, " first=", t->first_ms);
    timing_field(&buffer, " recv=", t->receive_ms);
    timing_field(&buffer, " write=", t->write_ms);
    timing_field(&buffer, " sha=", t->hash_ms);
    timing_field(&buffer, " prog=", t->progress_ms);
    timing_field(&buffer, "/", t->progress_reports);
    timing_field(&buffer, " reads=", t->reads);
    timing_field(&buffer, " piece=", t->piece);
    timing_field(&buffer, " bytes=", t->bytes);
    timing_field(&buffer, " rate=", oc_update_timing_rate(t->bytes, t->receive_ms));
    timing_field(&buffer, " verify=", t->verify_ms);
    timing_field(&buffer, " extract=", t->extract_ms);
    timing_field(&buffer, " total=", t->total_ms);
    timing_field(&buffer, " sock=", t->socket_result < 0 ? 0UL : (unsigned long)t->socket_result);
    if (t->kept != 0U) timing_field(&buffer, " kept=", (unsigned long)t->kept);
    if (t->tls_kept != 0U) timing_field(&buffer, " tlskept=", (unsigned long)t->tls_kept);
    if (t->fallbacks != 0U) timing_field(&buffer, " fallback=", (unsigned long)t->fallbacks);
    if (t->hold != 0U) timing_field(&buffer, " hold=", (unsigned long)t->hold);
    if (t->held != 0U) timing_field(&buffer, " held=", (unsigned long)t->held);
    if (!oc_buffer_finish(&buffer)) {
        out[capacity - 1U] = '\0';
        return 0;
    }
    return 1;
}

int oc_update_progress_due(unsigned long bytes, unsigned long reported_bytes, unsigned long now_ticks,
    unsigned long reported_ticks, unsigned long min_bytes, unsigned long min_ticks)
{
    unsigned long since;
    if (bytes < reported_bytes || bytes - reported_bytes < min_bytes) return 0;
    if (min_ticks == 0UL) return 1;
    since = (now_ticks - reported_ticks) & 0xFFFFFFFFUL;
    /* A clock set back reads as a huge difference: due. */
    return since >= min_ticks;
}

oc_update_host_kind oc_update_host_kind_of(const char *host)
{
    if (host == NULL) return OC_UPDATE_HOST_OTHER;
    if (strcmp(host, "github.com") == 0) return OC_UPDATE_HOST_GITHUB;
    if (oc_update_github_host(host)) return OC_UPDATE_HOST_ASSETS;
    return OC_UPDATE_HOST_OTHER;
}

int oc_update_hold_wanted(int source, int any_source, int keep_alive, int offer, int held)
{
    if (!keep_alive || !offer || !held) return 0;
    return source == OC_UPDATE_SOURCE_GITHUB || (any_source && source == OC_UPDATE_SOURCE_HTTP);
}

oc_update_retry oc_update_retry_after(int was_kept, int on_keep, int fallback_used, int answered, int stopped,
    int socket_result)
{
    if (answered || stopped) return OC_UPDATE_RETRY_NONE;
    /* A kept-alive connection the server closed meanwhile (as in +2). */
    if (was_kept) return OC_UPDATE_RETRY_FRESH;
    if (!on_keep || fallback_used) return OC_UPDATE_RETRY_NONE;
    switch ((oc_socket_result)socket_result) {
    case OC_SOCKET_CREATE_FAILED:
    case OC_SOCKET_RESOLVE_FAILED:
    case OC_SOCKET_CONNECT_FAILED:
    case OC_SOCKET_IO_FAILED:
    case OC_SOCKET_CLOSED:
    case OC_SOCKET_TLS_UNAVAILABLE:
    case OC_SOCKET_TLS_HANDSHAKE_FAILED:
        return OC_UPDATE_RETRY_ALL_FRESH;
    default:
        /* A certificate verdict, a cancel, a timeout or a bad call stands. */
        return OC_UPDATE_RETRY_NONE;
    }
}

static void conn_long(oc_buffer *buffer, const char *name, long value)
{
    oc_buffer_append_text(buffer, name);
    if (value < 0L) {
        oc_buffer_append_char(buffer, '-');
        return;
    }
    oc_buffer_append_ulong(buffer, (unsigned long)value);
}

/* Ends the line begun at *line: 0 when it is longer than 77. */
static int conn_line_ok(const char *line)
{
    return strlen(line) <= 77U;
}

int oc_update_conn_format(const oc_update_conn *c, unsigned int number, char *out, size_t capacity)
{
    static const char *const kinds[] = { "other", "gh", "assets" };
    oc_buffer buffer;
    size_t starts[3];
    unsigned int lines;
    unsigned int i;
    int ok;
    if (out == NULL || capacity == 0U) return 0;
    out[0] = '\0';
    if (c == NULL) return 0;
    lines = 0U;
    oc_buffer_init(&buffer, out, capacity);
    starts[lines++] = 0U;
    oc_buffer_append_char(&buffer, '#');
    oc_buffer_append_ulong(&buffer, (unsigned long)number);
    oc_buffer_append_char(&buffer, ' ');
    oc_buffer_append_text(&buffer, (unsigned int)c->host < 3U ? kinds[c->host] : "other");
    if (c->kept) {
        /* 1.0.25+4: held = left open by the CHECK for this job. */
        oc_buffer_append_text(&buffer, c->held ? " kept held (no connect, no TLS)" : " kept (no connect, no TLS)");
    } else {
        timing_field(&buffer, " tcp=", c->tcp_ms);
        if (c->secure) {
            if (c->tls_kept) {
                /* AmiSSL and the context of an earlier connection; the
                 * handshake and its chain check are this one's own. */
                oc_buffer_append_text(&buffer, " ssl=kept");
            } else {
                timing_field(&buffer, " o=", c->open_ms);
                timing_field(&buffer, " x=", c->ctx_ms);
                timing_field(&buffer, " ca=", c->ca_ms);
            }
            timing_field(&buffer, " hs=", c->hs_ms);
            timing_field(&buffer, " c=", c->hs_cpu_ms);
            timing_field(&buffer, " w=", c->hs_wait_ms);
        }
    }
    if (c->secure && !c->kept) {
        oc_buffer_append_char(&buffer, '\n');
        starts[lines++] = strlen(out);
        oc_buffer_append_text(&buffer, "   ");
        oc_buffer_append_text(&buffer, c->version);
        oc_buffer_append_char(&buffer, ' ');
        oc_buffer_append_text(&buffer, c->cipher);
        conn_long(&buffer, " ca#=", c->store_ca);
        conn_long(&buffer, "/", c->store_end);
        timing_field(&buffer, " r=", c->rounds);
        timing_field(&buffer, " su=", c->setup_ms);
        if (c->reused) oc_buffer_append_text(&buffer, " res");
        if (c->fallback) oc_buffer_append_text(&buffer, " fb");
    }
    oc_buffer_append_char(&buffer, '\n');
    starts[lines++] = strlen(out);
    timing_field(&buffer, "   h=", c->http < 0 ? 0UL : (unsigned long)c->http);
    timing_field(&buffer, " first=", c->first_ms);
    timing_field(&buffer, " recv=", c->recv_ms);
    timing_field(&buffer, " b=", c->bytes);
    ok = oc_buffer_finish(&buffer);
    if (!ok) {
        out[capacity - 1U] = '\0';
        return 0;
    }
    /* Each line fits a PAL Shell window. */
    for (i = 0U; i < lines; i++) {
        char *end;
        end = strchr(out + starts[i], '\n');
        if (end != NULL) *end = '\0';
        if (!conn_line_ok(out + starts[i])) ok = 0;
        if (end != NULL) *end = '\n';
    }
    return ok;
}
