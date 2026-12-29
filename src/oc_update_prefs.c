#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_update_prefs.h"

void oc_update_prefs_defaults(oc_update_prefs *prefs)
{
    if (prefs == NULL) return;
    memset(prefs, 0, sizeof(*prefs));
    prefs->schedule = OC_UPDATE_SCHEDULE_DAILY;
    prefs->source = OC_UPDATE_SOURCE_GITHUB;
}

static const char *const schedule_names[4] = { "OFF", "STARTUP", "DAILY", "WEEKLY" };
static const char *const source_names[3] = { "GITHUB", "HTTP", "DRAWER" };

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int same_nocase(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (lower((unsigned char)*a) != lower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

const char *oc_update_schedule_name(oc_update_schedule schedule)
{
    return (unsigned int)schedule < 4U ? schedule_names[schedule] : "DAILY";
}

const char *oc_update_source_name(oc_update_source_kind source)
{
    return (unsigned int)source < 3U ? source_names[source] : "GITHUB";
}

int oc_update_schedule_parse(const char *text, oc_update_schedule *schedule)
{
    unsigned int i;
    for (i = 0U; i < 4U; i++)
        if (same_nocase(text, schedule_names[i])) {
            *schedule = (oc_update_schedule)i;
            return 1;
        }
    return 0;
}

int oc_update_source_parse(const char *text, oc_update_source_kind *source)
{
    unsigned int i;
    for (i = 0U; i < 3U; i++)
        if (same_nocase(text, source_names[i])) {
            *source = (oc_update_source_kind)i;
            return 1;
        }
    return 0;
}

/* Printable ASCII without blanks at either end; the URL and drawer rules
 * themselves are checked where they are used (oc_update_net). */
static int plain_value(const char *value)
{
    size_t i;
    size_t n;
    n = strlen(value);
    for (i = 0U; i < n; i++)
        if ((unsigned char)value[i] < 0x20U || (unsigned char)value[i] > 0x7eU) return 0;
    return 1;
}

static void set_text(char *out, size_t capacity, const char *value)
{
    if (strlen(value) >= capacity || !plain_value(value)) return;
    strcpy(out, value);
}

static int parse_day(const char *value, unsigned long *day)
{
    unsigned long n;
    size_t i;
    if (value[0] == '\0' || strlen(value) > 7U) return 0;
    n = 0UL;
    for (i = 0U; value[i] != '\0'; i++) {
        if (value[i] < '0' || value[i] > '9') return 0;
        n = n * 10UL + (unsigned long)(value[i] - '0');
    }
    *day = n;
    return 1;
}

void oc_update_prefs_parse(const char *text, size_t length, oc_update_prefs *prefs)
{
    size_t offset;
    oc_update_prefs_defaults(prefs);
    if (text == NULL) return;
    offset = 0U;
    while (offset < length) {
        char line[OC_UPDATE_URL_MAX + 16U];
        size_t start;
        size_t n;
        char *eq;
        start = offset;
        while (offset < length && text[offset] != '\n') offset++;
        n = offset - start;
        if (offset < length) offset++;
        if (n > 0U && text[start + n - 1U] == '\r') n--;
        if (n == 0U || n >= sizeof(line)) continue;
        memcpy(line, text + start, n);
        line[n] = '\0';
        if (line[0] == ';' || line[0] == '#') continue;
        eq = strchr(line, '=');
        if (eq == NULL) continue;
        *eq = '\0';
        eq++;
        if (strcmp(line, "CHECK") == 0) {
            (void)oc_update_schedule_parse(eq, &prefs->schedule);
        } else if (strcmp(line, "SOURCE") == 0) {
            (void)oc_update_source_parse(eq, &prefs->source);
        } else if (strcmp(line, "URL") == 0) {
            set_text(prefs->url, sizeof(prefs->url), eq);
        } else if (strcmp(line, "DRAWER") == 0) {
            set_text(prefs->drawer, sizeof(prefs->drawer), eq);
        } else if (strcmp(line, "LHA") == 0) {
            set_text(prefs->lha, sizeof(prefs->lha), eq);
        } else if (strcmp(line, "IGNORE") == 0) {
            prefs->ignore_set = eq[0] != '\0' && oc_update_version_parse_full(eq, &prefs->ignore);
            if (!prefs->ignore_set) memset(&prefs->ignore, 0, sizeof(prefs->ignore));
        } else if (strcmp(line, "LAST") == 0) {
            prefs->last_set = parse_day(eq, &prefs->last_day);
            if (!prefs->last_set) prefs->last_day = 0UL;
        }
    }
}

int oc_update_prefs_write(const oc_update_prefs *prefs, char *out, size_t capacity)
{
    oc_buffer buffer;
    char version[OC_UPDATE_VERSION_TEXT + 8U];
    if (prefs == NULL || out == NULL || capacity == 0U) return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, "; AmiCrab online update\nFORMAT=1\nCHECK=");
    oc_buffer_append_text(&buffer, oc_update_schedule_name(prefs->schedule));
    oc_buffer_append_text(&buffer, "\nSOURCE=");
    oc_buffer_append_text(&buffer, oc_update_source_name(prefs->source));
    oc_buffer_append_text(&buffer, "\nURL=");
    oc_buffer_append_text(&buffer, prefs->url);
    oc_buffer_append_text(&buffer, "\nDRAWER=");
    oc_buffer_append_text(&buffer, prefs->drawer);
    oc_buffer_append_text(&buffer, "\nLHA=");
    oc_buffer_append_text(&buffer, prefs->lha);
    oc_buffer_append_text(&buffer, "\nIGNORE=");
    if (prefs->ignore_set && oc_update_version_format(&prefs->ignore, 1, version, sizeof(version)))
        oc_buffer_append_text(&buffer, version);
    oc_buffer_append_text(&buffer, "\nLAST=");
    if (prefs->last_set) oc_buffer_append_ulong(&buffer, prefs->last_day);
    oc_buffer_append_char(&buffer, '\n');
    return oc_buffer_finish(&buffer);
}

int oc_update_check_due(const oc_update_prefs *prefs, unsigned long today)
{
    unsigned long need;
    if (prefs == NULL) return 0;
    switch (prefs->schedule) {
    case OC_UPDATE_SCHEDULE_OFF: return 0;
    case OC_UPDATE_SCHEDULE_STARTUP: return 1;
    case OC_UPDATE_SCHEDULE_WEEKLY: need = 7UL; break;
    default: need = 1UL; break;
    }
    if (!prefs->last_set || today < prefs->last_day) return 1;
    return today - prefs->last_day >= need;
}

oc_update_verdict oc_update_judge(const oc_update_version *running, const oc_update_version *offered,
    const oc_update_prefs *prefs, int manual)
{
    if (running == NULL || offered == NULL) return OC_UPDATE_VERDICT_CURRENT;
    if (oc_update_version_compare(offered, running) <= 0) return OC_UPDATE_VERDICT_CURRENT;
    if (!manual && prefs != NULL && prefs->ignore_set &&
        oc_update_version_compare(offered, &prefs->ignore) <= 0)
        return OC_UPDATE_VERDICT_IGNORED;
    return OC_UPDATE_VERDICT_OFFER;
}
