#include <string.h>

#include "openclaw/oc_roster_fill.h"

#define STORE_HEADER "AmiCrabRoster 1"

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static int valid_pages(unsigned long pages)
{
    return pages >= 1UL && pages <= (unsigned long)OC_ROSTER_FILL_MAX_PAGES;
}

/* A Gateway id as stored: printable, no blanks, fits. */
static int valid_gateway(const char *gateway, size_t length)
{
    size_t i;
    if (gateway == NULL || length == 0U || length >= OC_ROSTER_FILL_GATEWAY_CAPACITY) return 0;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)gateway[i];
        if (c <= 0x20U || c == 0x7FU) return 0;
    }
    return 1;
}

static int find_gateway(const oc_roster_fill_store *store, const char *gateway)
{
    unsigned int i;
    for (i = 0U; i < store->count; i++)
        if (strcmp(store->gateway[i], gateway) == 0) return (int)i;
    return -1;
}

void oc_roster_fill_store_init(oc_roster_fill_store *store)
{
    if (store == NULL) return;
    memset(store, 0, sizeof(*store));
}

/* One "<pages> <gateway>" line, appended when new and room is left. */
static void parse_line(oc_roster_fill_store *store, const char *line, size_t length)
{
    size_t i;
    unsigned long pages;
    size_t start;
    size_t end;
    char gateway[OC_ROSTER_FILL_GATEWAY_CAPACITY];
    i = 0U;
    while (i < length && is_blank(line[i])) i++;
    pages = 0UL;
    start = i;
    while (i < length && line[i] >= '0' && line[i] <= '9' && i - start < 3U) {
        pages = pages * 10UL + (unsigned long)(line[i] - '0');
        i++;
    }
    if (i == start || i >= length || !is_blank(line[i]) || !valid_pages(pages)) return;
    while (i < length && is_blank(line[i])) i++;
    start = i;
    end = length;
    while (end > start && is_blank(line[end - 1U])) end--;
    if (!valid_gateway(line + start, end - start)) return;
    memcpy(gateway, line + start, end - start);
    gateway[end - start] = '\0';
    if (find_gateway(store, gateway) >= 0 || store->count >= OC_ROSTER_FILL_GATEWAYS) return;
    store->pages[store->count] = (unsigned char)pages;
    memcpy(store->gateway[store->count], gateway, end - start + 1U);
    store->count++;
}

unsigned int oc_roster_fill_store_parse(oc_roster_fill_store *store, const char *text,
    size_t length)
{
    size_t pos;
    int header;
    oc_roster_fill_store_init(store);
    if (store == NULL || text == NULL) return 0U;
    pos = 0U;
    header = 0;
    while (pos < length) {
        size_t end;
        end = pos;
        while (end < length && text[end] != '\n' && text[end] != '\0') end++;
        if (!header) {
            size_t n;
            n = end - pos;
            while (n > 0U && is_blank(text[pos + n - 1U])) n--;
            /* Another format (a later version): keep nothing of it. */
            if (n != sizeof(STORE_HEADER) - 1U || memcmp(text + pos, STORE_HEADER, n) != 0) {
                oc_roster_fill_store_init(store);
                return 0U;
            }
            header = 1;
        } else {
            parse_line(store, text + pos, end - pos);
        }
        if (end < length && text[end] == '\0') break;
        pos = end + 1U;
    }
    return store->count;
}

size_t oc_roster_fill_store_format(const oc_roster_fill_store *store, char *output,
    size_t capacity)
{
    size_t used;
    unsigned int i;
    if (store == NULL || output == NULL || capacity == 0U) return 0U;
    used = sizeof(STORE_HEADER);
    if (used + 1U > capacity) return 0U;
    memcpy(output, STORE_HEADER "\n", used);
    for (i = 0U; i < store->count; i++) {
        size_t length;
        length = strlen(store->gateway[i]);
        if (used + 2U + length + 1U + 1U > capacity) return 0U;
        output[used++] = (char)('0' + store->pages[i]);
        output[used++] = ' ';
        memcpy(output + used, store->gateway[i], length);
        used += length;
        output[used++] = '\n';
    }
    output[used] = '\0';
    return used;
}

unsigned int oc_roster_fill_store_get(const oc_roster_fill_store *store, const char *gateway)
{
    int i;
    if (store == NULL || gateway == NULL) return 1U;
    i = find_gateway(store, gateway);
    return i < 0 ? 1U : (unsigned int)store->pages[i];
}

int oc_roster_fill_store_put(oc_roster_fill_store *store, const char *gateway,
    unsigned int pages)
{
    int found;
    unsigned int last;
    if (store == NULL || gateway == NULL || !valid_pages((unsigned long)pages) ||
        !valid_gateway(gateway, strlen(gateway)))
        return 0;
    found = find_gateway(store, gateway);
    if (found >= 0) last = (unsigned int)found;
    else last = store->count < OC_ROSTER_FILL_GATEWAYS ? store->count++ : OC_ROSTER_FILL_GATEWAYS - 1U;
    /* Move the others down one place; the oldest leaves when full. */
    while (last > 0U) {
        store->pages[last] = store->pages[last - 1U];
        memcpy(store->gateway[last], store->gateway[last - 1U], OC_ROSTER_FILL_GATEWAY_CAPACITY);
        last--;
    }
    store->pages[0] = (unsigned char)pages;
    strcpy(store->gateway[0], gateway);
    return 1;
}

/* --- Fill ----------------------------------------------------------------- */

static unsigned int clamp_pages(unsigned int pages)
{
    if (pages < 1U) return 1U;
    if (pages > OC_ROSTER_FILL_MAX_PAGES) return OC_ROSTER_FILL_MAX_PAGES;
    return pages;
}

void oc_roster_fill_reset(oc_roster_fill *fill, const char *gateway, unsigned int remembered)
{
    size_t length;
    if (fill == NULL) return;
    memset(fill, 0, sizeof(*fill));
    if (gateway == NULL) gateway = "";
    length = strlen(gateway);
    if (length >= sizeof(fill->gateway)) length = 0U;
    memcpy(fill->gateway, gateway, length);
    fill->gateway[length] = '\0';
    fill->remembered = clamp_pages(remembered);
    fill->needed = fill->remembered;
    fill->armed = 1;
}

unsigned int oc_roster_fill_roots(const oc_session_roster *roster)
{
    unsigned int i;
    unsigned int roots;
    if (roster == NULL) return 0U;
    roots = 0U;
    for (i = 0U; i < roster->count; i++) {
        const oc_chat_session_entry *entry;
        entry = &roster->entries[i];
        if (entry->parent[0] == '\0' && !oc_session_key_is_run(entry->key)) roots++;
    }
    return roots;
}

static void need(oc_roster_fill *fill, unsigned int pages)
{
    pages = clamp_pages(pages);
    if (pages <= fill->needed) return;
    fill->needed = pages;
    fill->dirty = 1;
}

int oc_roster_fill_page(oc_roster_fill *fill, const oc_session_roster *roster, int later_page)
{
    unsigned int target;
    if (fill == NULL || roster == NULL) return 0;
    if (later_page) {
        if (fill->loaded < OC_ROSTER_FILL_MAX_PAGES) fill->loaded++;
        if (!fill->auto_pending) need(fill, fill->loaded);
        fill->auto_pending = 0;
    } else if (roster->count == roster->extra || fill->loaded == 0U) {
        /* No later rows were kept: the list is one page again. */
        fill->loaded = 1U;
    }
    if (!fill->armed) return 0;
    if (!oc_session_roster_can_load_more(roster)) {
        fill->armed = 0;
        return 0;
    }
    target = fill->remembered;
    if (oc_roster_fill_roots(roster) < OC_ROSTER_FILL_MIN_ROOTS &&
        target < OC_ROSTER_FILL_ROOT_PAGES)
        target = OC_ROSTER_FILL_ROOT_PAGES;
    if (fill->loaded >= target) {
        fill->armed = 0;
        return 0;
    }
    return 1;
}

void oc_roster_fill_posted(oc_roster_fill *fill, int automatic)
{
    if (fill == NULL) return;
    fill->auto_pending = automatic != 0;
}

void oc_roster_fill_failed(oc_roster_fill *fill)
{
    if (fill == NULL) return;
    fill->armed = 0;
    fill->auto_pending = 0;
}

void oc_roster_fill_opened(oc_roster_fill *fill, const oc_session_roster *roster,
    const char *key)
{
    unsigned int i;
    if (fill == NULL || roster == NULL || key == NULL) return;
    for (i = 0U; i < roster->count; i++) {
        if (oc_session_keys_equal(roster->entries[i].key, key)) {
            need(fill, i / OC_ROSTER_FILL_PAGE + 1U);
            return;
        }
    }
}

int oc_roster_fill_take_save(oc_roster_fill *fill, const char **gateway, unsigned int *pages)
{
    if (fill == NULL || !fill->dirty || fill->gateway[0] == '\0') return 0;
    fill->dirty = 0;
    fill->remembered = fill->needed;
    if (gateway != NULL) *gateway = fill->gateway;
    if (pages != NULL) *pages = fill->needed;
    return 1;
}
