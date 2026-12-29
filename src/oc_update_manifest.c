#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_sha256.h"
#include "openclaw/oc_update_manifest.h"

/* Vendored Monocypher's Ed25519 (vendor/monocypher, as in oc_identity.c:
   its header is not C89-clean, so the prototype is restated). */
extern int crypto_ed25519_check(
    const unsigned char signature[64],
    const unsigned char public_key[32],
    const unsigned char *message,
    size_t message_size);

/* Context + manifest body for the signature check; one check at a time
 * (the update worker), no large stack frame on the Amiga. */
static unsigned char oc_update_signed[sizeof(OC_UPDATE_SIGN_CONTEXT) + OC_UPDATE_MANIFEST_MAX];

static void say(char *detail, size_t capacity, const char *first, const char *second)
{
    oc_buffer buffer;
    if (detail == NULL || capacity == 0U) return;
    oc_buffer_init(&buffer, detail, capacity);
    oc_buffer_append_text(&buffer, first);
    if (second != NULL) oc_buffer_append_text(&buffer, second);
    if (!oc_buffer_finish(&buffer)) detail[capacity - 1U] = '\0';
}

static int parse_number(const char *text, size_t length, unsigned long limit, unsigned long *value)
{
    unsigned long number;
    size_t i;
    if (length == 0U || length > 10U) return 0;
    if (text[0] == '0' && length > 1U) return 0;
    number = 0UL;
    for (i = 0U; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') return 0;
        if (number > (limit - (unsigned long)(text[i] - '0')) / 10UL) return 0;
        number = number * 10UL + (unsigned long)(text[i] - '0');
    }
    *value = number;
    return 1;
}

static int parse_version_n(const char *text, size_t length, oc_update_version *version)
{
    unsigned long parts[3];
    size_t start;
    size_t i;
    unsigned int part;
    start = 0U;
    part = 0U;
    for (i = 0U; i <= length; i++) {
        if (i == length || text[i] == '.') {
            if (part >= 3U || !parse_number(text + start, i - start, 9999UL, &parts[part])) return 0;
            part++;
            start = i + 1U;
        }
    }
    if (part != 3U) return 0;
    version->major = (unsigned int)parts[0];
    version->minor = (unsigned int)parts[1];
    version->patch = (unsigned int)parts[2];
    version->build = 0U;
    return 1;
}

int oc_update_version_parse(const char *text, oc_update_version *version)
{
    if (text == NULL || version == NULL) return 0;
    return parse_version_n(text, strlen(text), version);
}

int oc_update_version_parse_full(const char *text, oc_update_version *version)
{
    const char *plus;
    unsigned long build;
    if (text == NULL || version == NULL) return 0;
    plus = strchr(text, '+');
    if (plus == NULL) return parse_version_n(text, strlen(text), version);
    if (!parse_version_n(text, (size_t)(plus - text), version)) return 0;
    if (!parse_number(plus + 1, strlen(plus + 1), 65535UL, &build)) return 0;
    version->build = (unsigned int)build;
    return 1;
}

int oc_update_version_compare(const oc_update_version *a, const oc_update_version *b)
{
    if (a->major != b->major) return a->major < b->major ? -1 : 1;
    if (a->minor != b->minor) return a->minor < b->minor ? -1 : 1;
    if (a->patch != b->patch) return a->patch < b->patch ? -1 : 1;
    if (a->build != b->build) return a->build < b->build ? -1 : 1;
    return 0;
}

int oc_update_version_format(const oc_update_version *version, int with_build, char *out, size_t capacity)
{
    oc_buffer buffer;
    if (version == NULL || out == NULL || capacity == 0U) return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_ulong(&buffer, (unsigned long)version->major);
    oc_buffer_append_char(&buffer, '.');
    oc_buffer_append_ulong(&buffer, (unsigned long)version->minor);
    oc_buffer_append_char(&buffer, '.');
    oc_buffer_append_ulong(&buffer, (unsigned long)version->patch);
    if (with_build) {
        oc_buffer_append_char(&buffer, '+');
        oc_buffer_append_ulong(&buffer, (unsigned long)version->build);
    }
    return oc_buffer_finish(&buffer);
}

void oc_update_key_id(const unsigned char key[OC_UPDATE_KEY_BYTES], char out[OC_UPDATE_KEY_ID_HEX])
{
    static const char digits[] = "0123456789abcdef";
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned int i;
    oc_sha256_digest(key, OC_UPDATE_KEY_BYTES, digest);
    for (i = 0U; i < 8U; i++) {
        out[i * 2U] = digits[digest[i] >> 4];
        out[i * 2U + 1U] = digits[digest[i] & 15U];
    }
    out[16] = '\0';
}

static int name_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '.' || c == '_' || c == '-';
}

static int name_safe_n(const char *name, size_t length, int allow_slash)
{
    size_t start;
    size_t i;
    if (name == NULL || length == 0U) return 0;
    start = 0U;
    for (i = 0U; i <= length; i++) {
        if (i == length || name[i] == '/') {
            size_t part;
            if (i < length && !allow_slash) return 0;
            part = i - start;
            if (part == 0U) return 0;
            if (part == 1U && name[start] == '.') return 0;
            if (part == 2U && name[start] == '.' && name[start + 1U] == '.') return 0;
            start = i + 1U;
        } else if (!name_char(name[i])) {
            return 0;
        }
    }
    return 1;
}

int oc_update_name_safe(const char *name, int allow_slash)
{
    if (name == NULL) return 0;
    return name_safe_n(name, strlen(name), allow_slash);
}

static int hex_lower(const char *text, size_t length, size_t digits)
{
    size_t i;
    if (length != digits) return 0;
    for (i = 0U; i < length; i++) {
        char c;
        c = text[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return 1;
}

static int hex_value(char c)
{
    return c <= '9' ? c - '0' : c - 'a' + 10;
}

/* The line reader: one LF-terminated line, every byte checked. */
typedef struct manifest_reader {
    const char *text;
    size_t length;
    size_t offset;
    const char *line;
    size_t line_length;
} manifest_reader;

/* Printable ISO-8859-1: 0x20..0x7e and 0xa0..0xff. */
static int printable(unsigned char c)
{
    return (c >= 0x20U && c <= 0x7eU) || c >= 0xa0U;
}

static int next_line(manifest_reader *reader)
{
    size_t end;
    end = reader->offset;
    while (end < reader->length && reader->text[end] != '\n') {
        if (!printable((unsigned char)reader->text[end])) return 0;
        end++;
    }
    if (end >= reader->length) return 0;   /* no final LF */
    reader->line = reader->text + reader->offset;
    reader->line_length = end - reader->offset;
    reader->offset = end + 1U;
    return 1;
}

/* "key value" with exactly one blank and a value of plain characters. */
static int keyed(manifest_reader *reader, const char *key, const char **value, size_t *value_length)
{
    size_t key_length;
    size_t i;
    if (!next_line(reader)) return 0;
    key_length = strlen(key);
    if (reader->line_length < key_length + 2U || memcmp(reader->line, key, key_length) != 0 ||
        reader->line[key_length] != ' ')
        return 0;
    *value = reader->line + key_length + 1U;
    *value_length = reader->line_length - key_length - 1U;
    for (i = 0U; i < *value_length; i++)
        if ((unsigned char)(*value)[i] <= 0x20U || (unsigned char)(*value)[i] > 0x7eU) return 0;
    return 1;
}

static int copy_value(char *out, size_t capacity, const char *value, size_t length)
{
    if (length >= capacity) return 0;
    memcpy(out, value, length);
    out[length] = '\0';
    return 1;
}

static int keyed_name(manifest_reader *reader, const char *key, char *out, size_t capacity)
{
    const char *value;
    size_t length;
    return keyed(reader, key, &value, &length) && name_safe_n(value, length, 0) &&
        copy_value(out, capacity, value, length);
}

static int keyed_number(manifest_reader *reader, const char *key, unsigned long limit, unsigned long *number)
{
    const char *value;
    size_t length;
    return keyed(reader, key, &value, &length) && parse_number(value, length, limit, number);
}

static int keyed_hex(manifest_reader *reader, const char *key, char *out, size_t digits)
{
    const char *value;
    size_t length;
    return keyed(reader, key, &value, &length) && hex_lower(value, length, digits) &&
        copy_value(out, digits + 1U, value, length);
}

/* "file <path> <size> <sha256>" */
static int file_line(manifest_reader *reader, oc_update_manifest_file *file)
{
    const char *line;
    size_t length;
    size_t first;
    size_t second;
    size_t blanks;
    size_t i;
    if (!next_line(reader) || reader->line_length < 6U || memcmp(reader->line, "file ", 5U) != 0) return 0;
    line = reader->line + 5U;
    length = reader->line_length - 5U;
    blanks = 0U;
    first = second = 0U;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)line[i];
        if (c == ' ') {
            if (blanks == 0U) first = i;
            else second = i;
            blanks++;
        } else if (c > 0x7eU) {
            return 0;
        }
    }
    if (blanks != 2U) return 0;
    if (!name_safe_n(line, first, 1) || !copy_value(file->path, sizeof(file->path), line, first)) return 0;
    if (!parse_number(line + first + 1U, second - first - 1U, OC_UPDATE_FILE_SIZE_MAX, &file->size) ||
        file->size == 0UL)
        return 0;
    if (!hex_lower(line + second + 1U, length - second - 1U, 64U)) return 0;
    memcpy(file->sha256, line + second + 1U, 64U);
    file->sha256[64] = '\0';
    return 1;
}

static oc_update_manifest_result fail(oc_update_offer *offer, char *detail, size_t capacity,
    oc_update_manifest_result result, const char *reason, const char *what)
{
    memset(offer, 0, sizeof(*offer));
    say(detail, capacity, reason, what);
    return result;
}

oc_update_manifest_result oc_update_manifest_verify(
    const char *text,
    size_t length,
    const oc_update_trust *trust,
    oc_update_offer *offer,
    char *detail,
    size_t detail_capacity)
{
    manifest_reader reader;
    const char *value;
    size_t value_length;
    size_t signed_length;
    unsigned long number;
    unsigned char signature[OC_UPDATE_SIGNATURE_BYTES];
    char key_id[OC_UPDATE_KEY_ID_HEX];
    char hex[129];
    unsigned int i;
    unsigned int j;
    if (detail != NULL && detail_capacity > 0U) detail[0] = '\0';
    if (text == NULL || trust == NULL || offer == NULL) return OC_UPDATE_MANIFEST_INVALID_ARGUMENT;
    memset(offer, 0, sizeof(*offer));
    if (length > OC_UPDATE_MANIFEST_MAX)
        return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_TOO_LARGE, "manifest too large", NULL);
    memset(&reader, 0, sizeof(reader));
    reader.text = text;
    reader.length = length;
#define MALFORMED(what) return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_MALFORMED, \
        "manifest malformed at ", what)
    if (!next_line(&reader) || reader.line_length != strlen(OC_UPDATE_MANIFEST_FORMAT) ||
        memcmp(reader.line, OC_UPDATE_MANIFEST_FORMAT, reader.line_length) != 0)
        MALFORMED("format line");
    if (!keyed(&reader, "channel", &value, &value_length) || !copy_value(offer->channel,
            sizeof(offer->channel), value, value_length) ||
        (strcmp(offer->channel, OC_UPDATE_CHANNEL_RELEASE) != 0 && strcmp(offer->channel, OC_UPDATE_CHANNEL_TEST) != 0))
        MALFORMED("channel");
    if (!keyed_hex(&reader, "key", offer->key_id, 16U)) MALFORMED("key");
    if (!keyed(&reader, "version", &value, &value_length) || !parse_version_n(value, value_length, &offer->version))
        MALFORMED("version");
    if (!keyed_number(&reader, "build", 65535UL, &number)) MALFORMED("build");
    offer->version.build = (unsigned int)number;
    (void)oc_update_version_format(&offer->version, 0, offer->version_text, sizeof(offer->version_text));
    if (!keyed(&reader, "date", &value, &value_length) || !copy_value(offer->date, sizeof(offer->date), value, value_length))
        MALFORMED("date");
    for (i = 0U; offer->date[i] != '\0'; i++)
        if (!((offer->date[i] >= '0' && offer->date[i] <= '9') || offer->date[i] == '.' || offer->date[i] == '-'))
            MALFORMED("date");
    if (!keyed_name(&reader, "tag", offer->tag, sizeof(offer->tag))) MALFORMED("tag");
    if (!keyed_name(&reader, "archive", offer->archive, sizeof(offer->archive))) MALFORMED("archive");
    if (strlen(offer->archive) < 5U || strcmp(offer->archive + strlen(offer->archive) - 4U, ".lha") != 0)
        MALFORMED("archive (not .lha)");
    if (!keyed_number(&reader, "archive-size", OC_UPDATE_ARCHIVE_SIZE_MAX, &offer->archive_size) ||
        offer->archive_size == 0UL)
        MALFORMED("archive-size");
    if (!keyed_hex(&reader, "archive-sha256", offer->archive_sha256, 64U)) MALFORMED("archive-sha256");
    if (!keyed_name(&reader, "drawer", offer->drawer, sizeof(offer->drawer))) MALFORMED("drawer");
    if (!keyed_number(&reader, "files", OC_UPDATE_MANIFEST_FILES_MAX, &number) || number == 0UL)
        MALFORMED("files");
    offer->file_count = (unsigned int)number;
    for (i = 0U; i < offer->file_count; i++) {
        if (!file_line(&reader, &offer->files[i])) MALFORMED("file");
        for (j = 0U; j < i; j++)
            if (strcmp(offer->files[j].path, offer->files[i].path) == 0) MALFORMED("file (listed twice)");
    }
    if (!keyed_number(&reader, "notes", OC_UPDATE_NOTES_MAX, &number)) MALFORMED("notes");
    offer->note_count = (unsigned int)number;
    for (i = 0U; i < offer->note_count; i++) {
        if (!next_line(&reader) || reader.line_length < 4U || memcmp(reader.line, "note", 4U) != 0)
            MALFORMED("note");
        if (reader.line_length == 4U) {
            offer->notes[i][0] = '\0';
        } else {
            if (reader.line[4] != ' ' ||
                !copy_value(offer->notes[i], OC_UPDATE_NOTE_MAX, reader.line + 5U, reader.line_length - 5U))
                MALFORMED("note");
        }
    }
    signed_length = reader.offset;
    if (!keyed_hex(&reader, "signature", hex, 128U)) MALFORMED("signature");
    if (reader.offset != length) MALFORMED("end (text after the signature)");
#undef MALFORMED
    /* The key and the channel before the signature: a test manifest never
     * reaches a release build's verification and the other way round. */
    if (!trust->present || trust->channel == NULL)
        return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_NO_KEY,
            "this program has no update key", NULL);
    oc_update_key_id(trust->key, key_id);
    if (strcmp(key_id, offer->key_id) != 0)
        return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_WRONG_KEY,
            "manifest is signed for another key", NULL);
    if (strcmp(trust->channel, offer->channel) != 0)
        return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_WRONG_CHANNEL,
            "manifest is for another channel", NULL);
    for (i = 0U; i < OC_UPDATE_SIGNATURE_BYTES; i++)
        signature[i] = (unsigned char)(hex_value(hex[i * 2U]) * 16 + hex_value(hex[i * 2U + 1U]));
    memcpy(oc_update_signed, OC_UPDATE_SIGN_CONTEXT, sizeof(OC_UPDATE_SIGN_CONTEXT) - 1U);
    memcpy(oc_update_signed + sizeof(OC_UPDATE_SIGN_CONTEXT) - 1U, text, signed_length);
    if (crypto_ed25519_check(signature, trust->key, oc_update_signed,
            sizeof(OC_UPDATE_SIGN_CONTEXT) - 1U + signed_length) != 0)
        return fail(offer, detail, detail_capacity, OC_UPDATE_MANIFEST_BAD_SIGNATURE,
            "manifest signature is not valid", NULL);
    say(detail, detail_capacity, "manifest verified", NULL);
    return OC_UPDATE_MANIFEST_OK;
}
