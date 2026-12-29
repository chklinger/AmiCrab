#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_send.h"
#include "openclaw/oc_sha256.h"

/*
 * Record layout (see oc_chat_send.h), every line ending in '\n':
 *
 *   AmiCrab unsent 1
 *   scope <profile scope>
 *   chat <session key>
 *   order <saved FIFO order>
 *   written <0|1>
 *   items <0..4>
 *   text <n>            followed by n bytes of UTF-8 and '\n'
 *   item <kind> <n> <width> <height>
 *   label <shown name>  followed by n bytes and '\n'   (per item)
 *   sum <SHA-256 of everything before this line, 64 hex digits>
 *
 * and nothing after it.
 */

#define MAGIC "AmiCrab unsent 1"
/* The longest line: "scope " + scope + '\n'. */
#define LINE_CAPACITY (OC_CHAT_UNSENT_SCOPE_CAPACITY + 16U)

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    if (capacity == 0U) return;
    if (text == NULL) text = "";
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

static char *put_number(char *output, unsigned long value)
{
    char reversed[24];
    unsigned int used;
    used = 0U;
    do {
        reversed[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL);
    while (used != 0U) *output++ = reversed[--used];
    *output = '\0';
    return output;
}

/* Strict decimal: digits only, no sign, no overflow. */
static int parse_number(const char *text, unsigned long *value)
{
    unsigned long result;
    if (text == NULL || *text == '\0') return 0;
    result = 0UL;
    for (; *text != '\0'; text++) {
        unsigned long digit;
        if (*text < '0' || *text > '9') return 0;
        digit = (unsigned long)(*text - '0');
        if (result > (~0UL - digit) / 10UL) return 0;
        result = result * 10UL + digit;
    }
    *value = result;
    return 1;
}

/* --- writing ------------------------------------------------------------ */

typedef struct writer {
    FILE *file;
    oc_sha256 sha;
    int ok;
} writer;

static void put_bytes(writer *w, const void *data, size_t length)
{
    if (!w->ok || length == 0U) return;
    if (fwrite(data, 1U, length, w->file) != length) {
        w->ok = 0;
        return;
    }
    oc_sha256_update(&w->sha, (const unsigned char *)data, length);
}

static void put_text(writer *w, const char *text)
{
    put_bytes(w, text, strlen(text));
}

static void put_field(writer *w, const char *name, const char *value)
{
    put_text(w, name);
    put_text(w, " ");
    put_text(w, value);
    put_text(w, "\n");
}

static void put_number_field(writer *w, const char *name, unsigned long value)
{
    char digits[24];
    (void)put_number(digits, value);
    put_field(w, name, digits);
}

static int line_safe(const char *text)
{
    return text != NULL && strchr(text, '\n') == NULL && strchr(text, '\r') == NULL;
}

int oc_chat_unsent_write(FILE *file, const oc_chat_unsent_record *record)
{
    static const char hex[] = "0123456789abcdef";
    writer w;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    char sum[2U * OC_SHA256_DIGEST_BYTES + 1U];
    char line[64];
    char *end;
    unsigned int i;
    if (file == NULL || record == NULL || record->count > OC_CHAT_ATTACH_PER_MESSAGE ||
        !line_safe(record->scope) || !line_safe(record->session_key) || record->session_key[0] == '\0')
        return 0;
    for (i = 0U; i < record->count; i++)
        if (record->items[i].data == NULL || !line_safe(record->items[i].label)) return 0;
    w.file = file;
    w.ok = 1;
    oc_sha256_init(&w.sha);
    put_text(&w, MAGIC "\n");
    put_field(&w, "scope", record->scope);
    put_field(&w, "chat", record->session_key);
    put_number_field(&w, "order", record->order);
    put_number_field(&w, "written", record->maybe_written ? 1UL : 0UL);
    put_number_field(&w, "items", (unsigned long)record->count);
    put_number_field(&w, "text", (unsigned long)strlen(record->text));
    put_text(&w, record->text);
    put_text(&w, "\n");
    for (i = 0U; i < record->count; i++) {
        const oc_chat_attach_restored *item;
        item = &record->items[i];
        memcpy(line, "item ", 5U);
        end = put_number(line + 5, (unsigned long)item->kind);
        *end++ = ' ';
        end = put_number(end, (unsigned long)item->length);
        *end++ = ' ';
        end = put_number(end, item->width);
        *end++ = ' ';
        end = put_number(end, item->height);
        *end++ = '\n';
        *end = '\0';
        put_text(&w, line);
        put_field(&w, "label", item->label);
        put_bytes(&w, item->data, item->length);
        put_text(&w, "\n");
    }
    oc_sha256_final(&w.sha, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        sum[2U * i] = hex[digest[i] >> 4];
        sum[2U * i + 1U] = hex[digest[i] & 0x0FU];
    }
    sum[2U * OC_SHA256_DIGEST_BYTES] = '\0';
    if (w.ok && (fputs("sum ", file) == EOF || fputs(sum, file) == EOF || fputc('\n', file) == EOF))
        w.ok = 0;
    if (w.ok && fflush(file) != 0) w.ok = 0;
    return w.ok;
}

/* --- reading ------------------------------------------------------------ */

typedef struct reader {
    FILE *file;
    oc_sha256 sha;
    /* Everything but the "written" line: what the message is, so the two
     * records a crash may leave of one message compare equal. */
    oc_sha256 content;
    int content_on;
} reader;

static void feed(reader *r, const unsigned char *data, size_t length)
{
    oc_sha256_update(&r->sha, data, length);
    if (r->content_on) oc_sha256_update(&r->content, data, length);
}

/* How a record is read: its header only; whole, the attachment bytes in
 * io's memory; or whole for its checksum alone, the attachment bytes only
 * streamed (no allocation: a 128-byte buffer). */
#define READ_HEADER 0
#define READ_FULL 1
#define READ_VERIFY 2

/* One line without its '\n' into line (capacity bytes); 0 at EOF, for a
 * NUL byte, or when it does not fit. */
static int get_line(reader *r, char *line, size_t capacity, int hash)
{
    size_t used;
    int c;
    used = 0U;
    for (;;) {
        c = fgetc(r->file);
        if (c == EOF || c == '\0') return 0;
        if (hash) {
            unsigned char byte;
            byte = (unsigned char)c;
            feed(r, &byte, 1U);
        }
        if (c == '\n') break;
        if (used + 1U >= capacity) return 0;
        line[used++] = (char)c;
    }
    line[used] = '\0';
    return 1;
}

static int get_bytes(reader *r, unsigned char *output, size_t length)
{
    if (length == 0U) return 1;
    if (fread(output, 1U, length, r->file) != length) return 0;
    feed(r, output, length);
    return 1;
}

static int skip_bytes(reader *r, size_t length)
{
    unsigned char chunk[128];
    while (length != 0U) {
        size_t part;
        part = length < sizeof(chunk) ? length : sizeof(chunk);
        if (!get_bytes(r, chunk, part)) return 0;
        length -= part;
    }
    return 1;
}

/* "name value": the value, or NULL when the line is another one. */
static const char *field(const char *line, const char *name)
{
    size_t length;
    length = strlen(name);
    if (strncmp(line, name, length) != 0 || line[length] != ' ') return NULL;
    return line + length + 1U;
}

static int number_field(reader *r, const char *name, unsigned long *value)
{
    char line[64];
    const char *text;
    if (!get_line(r, line, sizeof(line), 1)) return 0;
    text = field(line, name);
    return text != NULL && parse_number(text, value);
}

/* "item <kind> <length> <width> <height>" */
static int item_line(const char *line, oc_chat_attach_restored *item)
{
    char part[24];
    unsigned long values[4];
    unsigned int k;
    const char *in;
    in = field(line, "item");
    if (in == NULL) return 0;
    for (k = 0U; k < 4U; k++) {
        size_t used;
        used = 0U;
        while (*in != '\0' && *in != ' ') {
            if (used + 1U >= sizeof(part)) return 0;
            part[used++] = *in++;
        }
        part[used] = '\0';
        if (!parse_number(part, &values[k])) return 0;
        if (k < 3U) {
            if (*in != ' ') return 0;
            in++;
        }
    }
    if (*in != '\0' || values[0] > 1UL) return 0;
    item->kind = values[0] == 0UL ? OC_CHAT_ATTACH_PICTURE : OC_CHAT_ATTACH_FILE;
    if (values[1] == 0UL || values[1] > (item->kind == OC_CHAT_ATTACH_PICTURE
            ? OC_CHAT_ATTACH_BYTES_MAX : OC_CHAT_ATTACH_FILE_BYTES_MAX))
        return 0;
    item->length = (size_t)values[1];
    item->width = values[2];
    item->height = values[3];
    return 1;
}

static void release_items(const oc_chat_unsent_io *io, oc_chat_unsent_record *record)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_ATTACH_PER_MESSAGE; i++) {
        if (record->items[i].data != NULL && io != NULL && io->release != NULL)
            io->release(io->user, record->items[i].data, record->items[i].length);
        record->items[i].data = NULL;
    }
}

static oc_chat_unsent_read_result read_record(FILE *file, const char *expected_scope,
    int mode, const oc_chat_unsent_io *io, oc_chat_unsent_record *record,
    unsigned char *content_digest)
{
    /* Static: the window task is the only reader, and the line holds no
     * message text (that is read with get_bytes). */
    static char line[LINE_CAPACITY];
    static const char hex[] = "0123456789abcdef";
    reader r;
    const char *value;
    unsigned long number;
    unsigned long text_length;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    oc_chat_unsent_read_result result;
    if (file == NULL || record == NULL) return OC_CHAT_UNSENT_READ_BAD;
    memset(record, 0, sizeof(*record));
    r.file = file;
    oc_sha256_init(&r.sha);
    oc_sha256_init(&r.content);
    r.content_on = 1;
    if (!get_line(&r, line, sizeof(line), 1) || strcmp(line, MAGIC) != 0) return OC_CHAT_UNSENT_READ_BAD;
    if (!get_line(&r, line, sizeof(line), 1) || (value = field(line, "scope")) == NULL ||
        strlen(value) >= sizeof(record->scope))
        return OC_CHAT_UNSENT_READ_BAD;
    copy_bounded(record->scope, sizeof(record->scope), value);
    if (!get_line(&r, line, sizeof(line), 1) || (value = field(line, "chat")) == NULL ||
        value[0] == '\0' || strlen(value) >= sizeof(record->session_key))
        return OC_CHAT_UNSENT_READ_BAD;
    copy_bounded(record->session_key, sizeof(record->session_key), value);
    if (!number_field(&r, "order", &record->order)) return OC_CHAT_UNSENT_READ_BAD;
    r.content_on = 0;
    if (!number_field(&r, "written", &number) || number > 1UL) return OC_CHAT_UNSENT_READ_BAD;
    r.content_on = 1;
    record->maybe_written = number == 1UL;
    if (!number_field(&r, "items", &number) || number > OC_CHAT_ATTACH_PER_MESSAGE)
        return OC_CHAT_UNSENT_READ_BAD;
    record->count = (unsigned int)number;
    if (mode == READ_HEADER) return OC_CHAT_UNSENT_READ_OK;
    if (expected_scope != NULL && strcmp(record->scope, expected_scope) != 0)
        return OC_CHAT_UNSENT_READ_OTHER;
    if (!number_field(&r, "text", &text_length) || text_length >= sizeof(record->text) ||
        !get_bytes(&r, (unsigned char *)record->text, (size_t)text_length))
        return OC_CHAT_UNSENT_READ_BAD;
    record->text[text_length] = '\0';
    /* UTF-8 text without NUL bytes; a message has text or an attachment. */
    if (strlen(record->text) != (size_t)text_length || !get_line(&r, line, sizeof(line), 1) ||
        line[0] != '\0' || (text_length == 0UL && record->count == 0U))
        return OC_CHAT_UNSENT_READ_BAD;
    result = OC_CHAT_UNSENT_READ_OK;
    for (i = 0U; i < record->count; i++) {
        oc_chat_attach_restored *item;
        item = &record->items[i];
        if (!get_line(&r, line, sizeof(line), 1) || !item_line(line, item) ||
            !get_line(&r, line, sizeof(line), 1) || (value = field(line, "label")) == NULL ||
            strlen(value) >= sizeof(item->label)) {
            result = OC_CHAT_UNSENT_READ_BAD;
            break;
        }
        copy_bounded(item->label, sizeof(item->label), value);
        if (mode == READ_VERIFY) {
            if (!skip_bytes(&r, item->length) || !get_line(&r, line, sizeof(line), 1) ||
                line[0] != '\0') {
                result = OC_CHAT_UNSENT_READ_BAD;
                break;
            }
            continue;
        }
        item->data = io != NULL && io->alloc != NULL ? io->alloc(io->user, item->length) : NULL;
        if (item->data == NULL) {
            result = OC_CHAT_UNSENT_READ_NO_MEMORY;
            break;
        }
        if (!get_bytes(&r, item->data, item->length) || !get_line(&r, line, sizeof(line), 1) ||
            line[0] != '\0') {
            result = OC_CHAT_UNSENT_READ_BAD;
            break;
        }
    }
    if (result == OC_CHAT_UNSENT_READ_OK) {
        oc_sha256_final(&r.sha, digest);
        if (content_digest != NULL) oc_sha256_final(&r.content, content_digest);
        if (!get_line(&r, line, sizeof(line), 0) || (value = field(line, "sum")) == NULL ||
            strlen(value) != 2U * OC_SHA256_DIGEST_BYTES || fgetc(file) != EOF) {
            result = OC_CHAT_UNSENT_READ_BAD;
        } else {
            for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++)
                if (value[2U * i] != hex[digest[i] >> 4] || value[2U * i + 1U] != hex[digest[i] & 0x0FU])
                    result = OC_CHAT_UNSENT_READ_BAD;
        }
    }
    if (result != OC_CHAT_UNSENT_READ_OK) {
        release_items(io, record);
        /* The text may be private; a refused record leaves none of it. */
        memset(record->text, 0, sizeof(record->text));
    }
    /* A check keeps no text either. */
    if (mode == READ_VERIFY) memset(record->text, 0, sizeof(record->text));
    return result;
}

oc_chat_unsent_read_result oc_chat_unsent_read(FILE *file, const char *expected_scope,
    int with_items, const oc_chat_unsent_io *io, oc_chat_unsent_record *record)
{
    return read_record(file, expected_scope, with_items ? READ_FULL : READ_HEADER, io, record, NULL);
}

/* --- the store ---------------------------------------------------------- */

int oc_chat_unsent_init(oc_chat_unsent_store *store, const char *base)
{
    if (store == NULL) return 0;
    memset(store, 0, sizeof(*store));
    if (base == NULL || base[0] == '\0' || strlen(base) >= sizeof(store->base)) return 0;
    copy_bounded(store->base, sizeof(store->base), base);
    return 1;
}

void oc_chat_unsent_set_io(oc_chat_unsent_store *store, const oc_chat_unsent_io *io)
{
    if (store == NULL) return;
    if (io == NULL) memset(&store->io, 0, sizeof(store->io));
    else store->io = *io;
}

static void path_with(const oc_chat_unsent_store *store, unsigned int n, const char *suffix,
    char *output)
{
    char *end;
    size_t length;
    length = strlen(store->base);
    memcpy(output, store->base, length);
    end = put_number(output + length, (unsigned long)n);
    memcpy(end, suffix, strlen(suffix) + 1U);
}

void oc_chat_unsent_path(const oc_chat_unsent_store *store, unsigned int n, char *output)
{
    path_with(store, n, "", output);
}

void oc_chat_unsent_own_path(const oc_chat_unsent_store *store, unsigned int n, char *output)
{
    path_with(store, n, ".own", output);
}

void oc_chat_unsent_temp_path(const oc_chat_unsent_store *store, unsigned int n, char *output)
{
    path_with(store, n, ".tmp", output);
}

int oc_chat_unsent_persistable(const oc_chat_outbox_entry *entry, int *maybe_written)
{
    int written;
    if (maybe_written != NULL) *maybe_written = 0;
    if (entry == NULL) return 0;
    switch (entry->state) {
    case OC_CHAT_OUTBOX_QUEUED:
        written = 0;
        break;
    case OC_CHAT_OUTBOX_HELD:
        written = entry->maybe_written;
        break;
    case OC_CHAT_OUTBOX_SENDING:
        written = 1;
        break;
    case OC_CHAT_OUTBOX_UNCERTAIN:
        /* Only without any receipt; an acknowledged run has arrived. */
        if (entry->reason != OC_CHAT_OUTBOX_REASON_NO_ACK) return 0;
        written = 1;
        break;
    default:
        return 0;
    }
    if (maybe_written != NULL) *maybe_written = written;
    return 1;
}

static int file_exists(const char *path)
{
    FILE *file;
    file = fopen(path, "rb");
    if (file == NULL) return 0;
    fclose(file);
    return 1;
}

/* Record n becomes this process's (oc_chat_unsent.h: one process per record). */
static int lock_file(oc_chat_unsent_store *store, unsigned int n)
{
    char own[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned long handle;
    if (store->locked[n]) return 1;
    handle = 0UL;
    if (store->io.claim != NULL) {
        oc_chat_unsent_own_path(store, n, own);
        if (!store->io.claim(store->io.user, own, &handle)) return 0;
    }
    store->locked[n] = 1;
    store->lock_handle[n] = handle;
    return 1;
}

/*
 * The store's order lock ("<base>order.own", claimed like a record): held
 * by a save while it picks new saved orders and writes their records, so
 * two AmiCrab saving at once never give two messages one order. Rewrites
 * keep their order and need no lock.
 */
static void order_path(const oc_chat_unsent_store *store, char *output)
{
    size_t length;
    length = strlen(store->base);
    memcpy(output, store->base, length);
    memcpy(output + length, "order.own", 10U);
}

static int lock_order(oc_chat_unsent_store *store)
{
    char own[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned long handle;
    if (store->order_locked) return 1;
    handle = 0UL;
    if (store->io.claim != NULL) {
        order_path(store, own);
        if (!store->io.claim(store->io.user, own, &handle)) return 0;
    }
    store->order_locked = 1;
    store->order_handle = handle;
    return 1;
}

static void unlock_order(oc_chat_unsent_store *store)
{
    char own[OC_CHAT_UNSENT_PATH_CAPACITY];
    if (!store->order_locked) return;
    if (store->io.unclaim != NULL) {
        order_path(store, own);
        store->io.unclaim(store->io.user, own, store->order_handle);
    }
    store->order_locked = 0;
    store->order_handle = 0UL;
}

static void unlock_file(oc_chat_unsent_store *store, unsigned int n)
{
    char own[OC_CHAT_UNSENT_PATH_CAPACITY];
    if (!store->locked[n]) return;
    if (store->io.unclaim != NULL) {
        oc_chat_unsent_own_path(store, n, own);
        store->io.unclaim(store->io.user, own, store->lock_handle[n]);
    }
    store->locked[n] = 0;
    store->lock_handle[n] = 0UL;
}

/* A record name no process uses: claimed for this one, and still free. */
static int free_file(oc_chat_unsent_store *store, unsigned int *n)
{
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned int i;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        if (store->claim[i] != 0UL || store->locked[i]) continue;
        oc_chat_unsent_path(store, i, path);
        if (file_exists(path) || !lock_file(store, i)) continue;
        /* Another process may have written it before the claim. */
        if (file_exists(path)) {
            unlock_file(store, i);
            continue;
        }
        *n = i;
        return 1;
    }
    return 0;
}

static int claimed_file(const oc_chat_unsent_store *store, unsigned long order, unsigned int *n)
{
    unsigned int i;
    if (order == 0UL) return 0;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        if (store->claim[i] != order) continue;
        *n = i;
        return 1;
    }
    return 0;
}

static void forget_claim(oc_chat_unsent_store *store, unsigned int n)
{
    store->claim[n] = 0UL;
    store->claim_written[n] = 0;
    store->claim_saved[n] = 0UL;
}

/* Removes record n while it is still claimed, then gives the claim back.
 * 1 when the record is gone. */
static int drop_file(oc_chat_unsent_store *store, unsigned int n)
{
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    int gone;
    oc_chat_unsent_path(store, n, path);
    gone = remove(path) == 0 || !file_exists(path);
    if (!gone) return 0;
    unlock_file(store, n);
    forget_claim(store, n);
    return 1;
}

/* The message's record: its text and whatever pictures its group still has. */
static void fill_record(const char *scope, const oc_chat_outbox_entry *entry, unsigned long saved,
    int maybe_written, const oc_chat_attach *table, oc_chat_unsent_record *record)
{
    const oc_chat_attach_item *items[OC_CHAT_ATTACH_PER_MESSAGE];
    unsigned int count;
    unsigned int i;
    memset(record, 0, sizeof(*record));
    copy_bounded(record->scope, sizeof(record->scope), scope);
    copy_bounded(record->session_key, sizeof(record->session_key), entry->session_key);
    copy_bounded(record->text, sizeof(record->text), entry->text);
    record->order = saved;
    record->maybe_written = maybe_written;
    count = entry->attachment != 0UL
        ? oc_chat_attach_group(table, entry->attachment, items, OC_CHAT_ATTACH_PER_MESSAGE) : 0U;
    if (count > OC_CHAT_ATTACH_PER_MESSAGE) count = OC_CHAT_ATTACH_PER_MESSAGE;
    record->count = count;
    for (i = 0U; i < count; i++) {
        record->items[i].kind = items[i]->kind;
        /* Only read: oc_chat_unsent_write never changes the bytes. */
        record->items[i].data = items[i]->data;
        record->items[i].length = items[i]->length;
        record->items[i].width = items[i]->width;
        record->items[i].height = items[i]->height;
        copy_bounded(record->items[i].label, sizeof(record->items[i].label),
            items[i]->kind == OC_CHAT_ATTACH_FILE ? items[i]->label : "");
    }
}

static void scrub_record(oc_chat_unsent_record *record)
{
    memset(record, 0, sizeof(*record));
}

/* The largest saved order of the profile's readable records (headers only;
 * another process's are read too, they only raise the bound). */
static unsigned long saved_max(const oc_chat_unsent_store *store, const char *scope,
    oc_chat_unsent_record *record)
{
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    unsigned long max;
    unsigned int i;
    max = 0UL;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        FILE *file;
        oc_chat_unsent_read_result result;
        oc_chat_unsent_path(store, i, path);
        file = fopen(path, "rb");
        if (file == NULL) continue;
        result = oc_chat_unsent_read(file, NULL, 0, NULL, record);
        fclose(file);
        if (result == OC_CHAT_UNSENT_READ_OK && strcmp(record->scope, scope) == 0 && record->order > max)
            max = record->order;
    }
    scrub_record(record);
    return max;
}

/* Writes the message to a new record and only then drops its earlier one;
 * saved is its FIFO order in the record. */
static int store_entry(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox_entry *entry, unsigned long saved, int maybe_written,
    const oc_chat_attach *table, oc_chat_unsent_record *record)
{
    char temp[OC_CHAT_UNSENT_PATH_CAPACITY];
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    FILE *file;
    unsigned int target;
    unsigned int earlier;
    int ok;
    if (!free_file(store, &target)) return 0;
    fill_record(scope, entry, saved, maybe_written, table, record);
    oc_chat_unsent_temp_path(store, target, temp);
    oc_chat_unsent_path(store, target, path);
    (void)remove(temp);
    file = fopen(temp, "wb");
    if (file == NULL) {
        scrub_record(record);
        unlock_file(store, target);
        return 0;
    }
    ok = oc_chat_unsent_write(file, record);
    if (fclose(file) != 0) ok = 0;
    scrub_record(record);
    /* The target does not exist: no rename ever replaces a record. */
    if (!ok || rename(temp, path) != 0) {
        (void)remove(temp);
        unlock_file(store, target);
        return 0;
    }
    if (claimed_file(store, entry->order, &earlier) && !drop_file(store, earlier)) {
        /* The earlier record could not go: it stays the message's (a
         * second record of the same saved order is resolved at the next
         * restore), the new one is given up again. */
        (void)remove(path);
        unlock_file(store, target);
        return 0;
    }
    store->claim[target] = entry->order;
    store->claim_written[target] = maybe_written;
    store->claim_saved[target] = saved;
    return 1;
}

static const oc_chat_outbox_entry *entry_of(const oc_chat_outbox *box, unsigned long order)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (box->entries[i].state != OC_CHAT_OUTBOX_FREE && box->entries[i].order == order)
            return &box->entries[i];
    return NULL;
}

unsigned int oc_chat_unsent_pending(const oc_chat_outbox *box)
{
    unsigned int i;
    unsigned int count;
    if (box == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        if (oc_chat_unsent_persistable(&box->entries[i], NULL)) count++;
    return count;
}

void oc_chat_unsent_save(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, oc_chat_unsent_record *record,
    oc_chat_unsent_report *report)
{
    unsigned int i;
    unsigned long base;
    int ordered;
    if (report != NULL) memset(report, 0, sizeof(*report));
    if (store == NULL || scope == NULL || box == NULL || record == NULL) {
        if (report != NULL) report->failed = oc_chat_unsent_pending(box);
        return;
    }
    /* New messages come after everything this profile has on disk, read
     * under the order lock: another AmiCrab's save of new messages ends
     * before this one picks its orders (and the other way round). While
     * another holds it, new messages fail now (the window stays open, a
     * retry follows); rewrites of claimed records still go. */
    ordered = lock_order(store);
    base = ordered ? saved_max(store, scope, record) : 0UL;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        unsigned long saved;
        unsigned int n;
        int written;
        int earlier;
        if (!oc_chat_unsent_persistable(&box->entries[i], &written)) continue;
        earlier = claimed_file(store, box->entries[i].order, &n);
        /* A record that already says it all is kept as it is. */
        if (earlier && store->claim_written[n] == written) {
            if (report != NULL) report->saved++;
            continue;
        }
        if (!earlier && !ordered) {
            if (report != NULL) report->failed++;
            continue;
        }
        saved = earlier ? store->claim_saved[n] : base + box->entries[i].order;
        if (store_entry(store, scope, &box->entries[i], saved, written, table, record)) {
            if (report != NULL) report->saved++;
        } else if (report != NULL) {
            report->failed++;
        }
    }
    unlock_order(store);
    (void)oc_chat_unsent_sync(store, scope, box, table, record);
}

unsigned int oc_chat_unsent_sync(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, oc_chat_unsent_record *record)
{
    unsigned int i;
    unsigned int changed;
    if (store == NULL || box == NULL) return 0U;
    changed = 0U;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        const oc_chat_outbox_entry *entry;
        int written;
        if (store->claim[i] == 0UL) continue;
        entry = entry_of(box, store->claim[i]);
        if (entry == NULL || !oc_chat_unsent_persistable(entry, &written)) {
            if (drop_file(store, i)) changed++;
        } else if (written && !store->claim_written[i] && scope != NULL && record != NULL) {
            if (store_entry(store, scope, entry, store->claim_saved[i], written, table, record))
                changed++;
            else if (drop_file(store, i))
                changed++;
        }
    }
    return changed;
}

int oc_chat_unsent_before_write(oc_chat_unsent_store *store, const char *scope,
    const oc_chat_outbox *box, const oc_chat_attach *table, unsigned int slot,
    oc_chat_unsent_record *record)
{
    unsigned int n;
    const oc_chat_outbox_entry *entry;
    if (store == NULL || box == NULL || slot >= OC_CHAT_OUTBOX_CAPACITY) return 1;
    entry = &box->entries[slot];
    if (!claimed_file(store, entry->order, &n) || store->claim_written[n]) return 1;
    /* Rewritten as maybe written keeps it across a crash; removed at least
     * never offers it as unsent again. */
    if (scope != NULL && record != NULL &&
            store_entry(store, scope, entry, store->claim_saved[n], 1, table, record))
        return 1;
    return drop_file(store, n);
}

int oc_chat_unsent_park(oc_chat_unsent_store *store, const char *scope, oc_chat_outbox *box,
    const oc_chat_attach *table, oc_chat_unsent_record *record, oc_chat_unsent_report *report)
{
    unsigned int i;
    unsigned int n;
    oc_chat_unsent_report local;
    if (report == NULL) report = &local;
    memset(report, 0, sizeof(*report));
    if (store == NULL || box == NULL || !oc_chat_outbox_parkable(box)) return 0;
    oc_chat_unsent_save(store, scope, box, table, record, report);
    if (report->failed != 0U) return 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (box->entries[i].state == OC_CHAT_OUTBOX_FREE) continue;
        /* The record stays for its profile; this process lets it go. */
        if (claimed_file(store, box->entries[i].order, &n)) {
            unlock_file(store, n);
            forget_claim(store, n);
        }
        (void)oc_chat_outbox_discard(box, i);
    }
    return oc_chat_outbox_used(box) == 0U;
}

void oc_chat_unsent_release_claims(oc_chat_unsent_store *store)
{
    unsigned int i;
    if (store == NULL) return;
    unlock_order(store);
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        unlock_file(store, i);
        forget_claim(store, i);
    }
}

unsigned int oc_chat_unsent_claimed(const oc_chat_unsent_store *store)
{
    unsigned int i;
    unsigned int count;
    if (store == NULL) return 0U;
    count = 0U;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++)
        if (store->claim[i] != 0UL) count++;
    return count;
}

typedef struct found_record {
    unsigned int file;
    unsigned long order;
    /* The message may have been written: its own record says so, or a
     * twin of it does (also a damaged one, left on disk). */
    int maybe_written;
} found_record;

/* Record n's checksum, read without allocating: 1 intact (content: its
 * digest without the "written" line), 0 damaged, -1 not readable now. */
static int verify_file(const oc_chat_unsent_store *store, unsigned int n, const char *scope,
    oc_chat_unsent_record *record, unsigned char *content)
{
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    FILE *file;
    oc_chat_unsent_read_result result;
    oc_chat_unsent_path(store, n, path);
    file = fopen(path, "rb");
    if (file == NULL) return -1;
    result = read_record(file, scope, READ_VERIFY, NULL, record, content);
    fclose(file);
    scrub_record(record);
    return result == OC_CHAT_UNSENT_READ_OK ? 1 : 0;
}

/* A record of a twin pair that is not used: left on disk, unclaimed. */
static void leave_file(oc_chat_unsent_store *store, unsigned int n, int verified,
    oc_chat_unsent_report *report)
{
    if (verified < 0) report->kept++;
    else report->unreadable++;
    unlock_file(store, n);
}

void oc_chat_unsent_restore(oc_chat_unsent_store *store, const char *scope,
    oc_chat_outbox *box, oc_chat_attach *table, const oc_chat_unsent_io *io,
    unsigned long now, oc_chat_unsent_record *record, oc_chat_unsent_report *report)
{
    found_record found[OC_CHAT_UNSENT_FILES];
    char path[OC_CHAT_UNSENT_PATH_CAPACITY];
    oc_chat_unsent_report local;
    unsigned int count;
    unsigned int i;
    if (report == NULL) report = &local;
    memset(report, 0, sizeof(*report));
    if (store == NULL || scope == NULL || box == NULL || table == NULL || record == NULL) return;
    if (io != NULL) store->io = *io;
    /* This profile's records, in their saved order (FIFO per chat). Each
     * is claimed before it is read: one another AmiCrab holds is left. */
    count = 0U;
    for (i = 0U; i < OC_CHAT_UNSENT_FILES; i++) {
        FILE *file;
        oc_chat_unsent_read_result result;
        unsigned char old_content[OC_SHA256_DIGEST_BYTES];
        unsigned char new_content[OC_SHA256_DIGEST_BYTES];
        unsigned long order;
        int written;
        int new_ok;
        int handled;
        unsigned int j;
        if (store->claim[i] != 0UL || store->locked[i]) continue;
        oc_chat_unsent_path(store, i, path);
        if (!file_exists(path)) continue;
        if (!lock_file(store, i)) {
            report->in_use++;
            continue;
        }
        file = fopen(path, "rb");
        if (file == NULL) {
            unlock_file(store, i);
            continue;
        }
        result = oc_chat_unsent_read(file, NULL, 0, &store->io, record);
        fclose(file);
        if (result != OC_CHAT_UNSENT_READ_OK) {
            report->unreadable++;
            unlock_file(store, i);
            continue;
        }
        if (strcmp(record->scope, scope) != 0) {
            unlock_file(store, i);
            continue;
        }
        /*
         * The saved order is unique per profile (picked under the order
         * lock) and kept when a record is rewritten: a second record with
         * it is normally the same message, left by a crash between a
         * rewrite's rename and the removal of the earlier record. Nothing
         * goes on the order alone: only when both checksums hold and both
         * say the same message (chat, text, every attachment) does one go,
         * and the one that may have been written wins. A damaged record is
         * never removed and never removes an intact one; its "written"
         * still counts (a message that may have arrived is never offered
         * as unwritten again). Different messages are both restored.
         */
        order = record->order;
        written = record->maybe_written;
        new_ok = 2;
        handled = 0;
        for (j = 0U; j < count && !handled; j++) {
            int old_ok;
            if (found[j].order != order) continue;
            if (new_ok == 2) new_ok = verify_file(store, i, scope, record, new_content);
            old_ok = verify_file(store, found[j].file, scope, record, old_content);
            handled = 1;
            if (old_ok == 1 && new_ok == 1 &&
                    memcmp(old_content, new_content, sizeof(old_content)) == 0) {
                unsigned int stale;
                if (written && !found[j].maybe_written) {
                    stale = found[j].file;
                    found[j].file = i;
                    found[j].maybe_written = 1;
                } else {
                    stale = i;
                }
                if (!drop_file(store, stale)) unlock_file(store, stale);
            } else if (new_ok != 1) {
                /* This one is not used; the earlier one stays the message. */
                if (written) found[j].maybe_written = 1;
                leave_file(store, i, new_ok, report);
            } else if (old_ok != 1) {
                unsigned int stale;
                stale = found[j].file;
                found[j].file = i;
                found[j].maybe_written = found[j].maybe_written || written;
                leave_file(store, stale, old_ok, report);
            } else {
                /* Both intact, different messages: not twins. */
                handled = 0;
            }
        }
        if (handled) continue;
        j = count++;
        while (j > 0U && found[j - 1U].order > order) {
            found[j] = found[j - 1U];
            j--;
        }
        found[j].file = i;
        found[j].order = order;
        found[j].maybe_written = written;
    }
    for (i = 0U; i < count; i++) {
        FILE *file;
        oc_chat_unsent_read_result result;
        oc_chat_attach_result attached;
        unsigned long group;
        unsigned int slot;
        unsigned int n;
        int written;
        n = found[i].file;
        oc_chat_unsent_path(store, n, path);
        file = fopen(path, "rb");
        if (file == NULL) {
            report->kept++;
            unlock_file(store, n);
            continue;
        }
        result = oc_chat_unsent_read(file, scope, 1, &store->io, record);
        fclose(file);
        if (result != OC_CHAT_UNSENT_READ_OK) {
            if (result == OC_CHAT_UNSENT_READ_NO_MEMORY) report->kept++;
            else report->unreadable++;
            unlock_file(store, n);
            continue;
        }
        attached = OC_CHAT_ATTACH_OK;
        group = oc_chat_attach_restore(table, record->session_key, record->items, record->count,
            &attached);
        if (record->count != 0U && group == 0UL) {
            /* All bytes were released. No room now: later; refused bytes
             * (no PNG, too large): never restorable. */
            if (attached == OC_CHAT_ATTACH_FULL) report->kept++;
            else report->unreadable++;
            scrub_record(record);
            unlock_file(store, n);
            continue;
        }
        /* A twin's "may have been written" holds for the message too; the
         * claim keeps what the file says, so the next sync or save rewrites
         * it to say so. */
        written = record->maybe_written || found[i].maybe_written;
        if (oc_chat_outbox_restore(box, record->session_key, record->text, group,
                written, now, &slot) != OC_CHAT_OUTBOX_OK) {
            (void)oc_chat_attach_drop_group(table, group);
            report->kept++;
            scrub_record(record);
            unlock_file(store, n);
            continue;
        }
        /* The claim stays: the message is this process's now. */
        store->claim[n] = box->entries[slot].order;
        store->claim_written[n] = record->maybe_written;
        store->claim_saved[n] = found[i].order;
        report->restored++;
        if (written) report->restored_unconfirmed++;
        scrub_record(record);
    }
}
