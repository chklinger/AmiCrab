#include <string.h>

#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_text.h"

enum {
    ZONE_PINNED = 0,
    ZONE_CATEGORY = 1,
    ZONE_OTHER = 2,
    ZONE_GROUPS = 3,
    ZONE_CODING = 4
};

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int starts_with(const char *text, const char *prefix)
{
    while (*prefix != '\0') {
        if (lower((unsigned char)*text) != lower((unsigned char)*prefix)) return 0;
        text++;
        prefix++;
    }
    return 1;
}

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    length = strlen(input);
    if (length >= capacity) {
        /* Never leave a partial UTF-8 sequence at the cut. */
        length = capacity - 1U;
        while (length != 0U && ((unsigned char)input[length] & 0xc0U) == 0x80U) length--;
    }
    memcpy(output, input, length);
    output[length] = '\0';
}

static void append_text(char *output, size_t capacity, const char *input)
{
    size_t used;
    used = strlen(output);
    if (used < capacity) copy_text(output + used, capacity - used, input);
}

/* Trimmed bounds; "main" compares as "agent:main:main". */
static const char *normal_key(const char *key, size_t *length)
{
    size_t end;
    while (is_space((unsigned char)*key)) key++;
    end = strlen(key);
    while (end != 0U && is_space((unsigned char)key[end - 1U])) end--;
    if (end == 4U && starts_with(key, "main")) {
        *length = 15U;
        return "agent:main:main";
    }
    *length = end;
    return key;
}

int oc_session_keys_equal(const char *left, const char *right)
{
    size_t left_length;
    size_t right_length;
    size_t i;
    if (left == NULL || right == NULL) return 0;
    left = normal_key(left, &left_length);
    right = normal_key(right, &right_length);
    if (left_length != right_length || left_length == 0U) return 0;
    for (i = 0U; i < left_length; i++) {
        if (lower((unsigned char)left[i]) != lower((unsigned char)right[i])) return 0;
    }
    return 1;
}

/* Start of the colon-separated part `index`, or NULL. */
static const char *key_part(const char *key, unsigned int index)
{
    while (index != 0U) {
        key = strchr(key, ':');
        if (key == NULL) return NULL;
        key++;
        index--;
    }
    return key;
}

static int part_is(const char *part, const char *word)
{
    size_t length;
    length = strlen(word);
    return part != NULL && starts_with(part, word) && (part[length] == ':' || part[length] == '\0');
}

int oc_session_key_is_run(const char *key)
{
    if (key == NULL) return 0;
    while (is_space((unsigned char)*key)) key++;
    if (starts_with(key, "subagent:")) return 1;
    return part_is(key, "agent") && part_is(key_part(key, 2U), "subagent") && key_part(key, 3U) != NULL;
}

static int is_main_key(const char *key)
{
    const char *rest;
    if (oc_session_keys_equal(key, "main")) return 1;
    if (!starts_with(key, "agent:")) return 0;
    rest = key_part(key, 2U);
    /* A non-empty agent id, then exactly "main". */
    return rest != NULL && rest != key + 7 && part_is(rest, "main") && strchr(rest, ':') == NULL;
}

int oc_session_key_is_main(const char *key)
{
    if (key == NULL) return 0;
    while (is_space((unsigned char)*key)) key++;
    return is_main_key(key);
}

static int is_automation_key(const char *key)
{
    const char *cursor;
    if (starts_with(key, "cron:")) return 1;
    for (cursor = key; (cursor = strchr(cursor, ':')) != NULL; cursor++) {
        if (starts_with(cursor, ":cron:")) return 1;
    }
    return 0;
}

static void channel_name(char *output, size_t capacity, const char *part)
{
    size_t length;
    const char *end;
    end = strchr(part, ':');
    length = end != NULL ? (size_t)(end - part) : strlen(part);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, part, length);
    output[length] = '\0';
    if (output[0] >= 'a' && output[0] <= 'z') output[0] = (char)(output[0] - 'a' + 'A');
}

static int is_hex(int c)
{
    return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'f');
}

/* Length of a UUID (8-4-4-4-12 hex) at text, else 0. */
static size_t uuid_length(const char *text)
{
    static const unsigned char groups[] = { 8U, 4U, 4U, 4U, 12U };
    size_t used;
    unsigned int g;
    unsigned int i;
    used = 0U;
    for (g = 0U; g < 5U; g++) {
        if (g != 0U) {
            if (text[used] != '-') return 0U;
            used++;
        }
        for (i = 0U; i < groups[g]; i++, used++) {
            if (!is_hex((unsigned char)text[used])) return 0U;
        }
    }
    return used;
}

/* The macOS sidebar keeps only the last four digits of UUIDs and hex runs of ten or more. */
static void copy_shortened(char *output, size_t capacity, const char *text)
{
    output[0] = '\0';
    while (*text != '\0') {
        size_t run;
        char piece[2];
        run = uuid_length(text);
        if (run == 0U) {
            while (is_hex((unsigned char)text[run])) run++;
            if (run < 10U) run = 0U;
        }
        if (run != 0U) {
            char tail[5];
            memcpy(tail, text + run - 4U, 4U);
            tail[4] = '\0';
            append_text(output, capacity, "...");
            append_text(output, capacity, tail);
            text += run;
            continue;
        }
        piece[0] = *text++;
        piece[1] = '\0';
        append_text(output, capacity, piece);
    }
}

/*
 * A fresh native chat key without a name of its own: "ios-" (macOS/iOS app)
 * or "ios-amiga-" (this client) followed by one opaque id, a UUID or a run
 * of at least ten hex digits. The macOS sidebar shows such a tail as an
 * untitled chat, not as a fragment, until the Gateway's title arrives.
 */
static int is_new_native_tail(const char *tail)
{
    size_t run;
    if (!starts_with(tail, "ios-")) return 0;
    tail += 4;
    if (starts_with(tail, "amiga-")) tail += 6;
    run = uuid_length(tail);
    if (run == 0U)
        while (is_hex((unsigned char)tail[run])) run++;
    return run >= 10U && tail[run] == '\0';
}

void oc_session_key_title(const char *key, char *output, size_t capacity)
{
    char channel[32];
    const char *third;
    const char *route;
    const char *peer;
    if (output == NULL || capacity == 0U) return;
    output[0] = '\0';
    if (key == NULL) return;
    while (is_space((unsigned char)*key)) key++;
    if (is_automation_key(key)) {
        copy_text(output, capacity, OC_SESSION_TREE_PREFIX_AUTOMATION);
        return;
    }
    if (is_main_key(key)) {
        copy_text(output, capacity, oc_text(MSG_TREE_MAIN));
        return;
    }
    third = part_is(key, "agent") ? key_part(key, 2U) : NULL;
    if (third != NULL && key_part(key, 1U) + 1 != third && third[0] != '\0') {
        /* agent:<id>:<channel>[:<account>]:(direct|dm):<peer> */
        route = key_part(third, 1U);
        if (route != NULL && !part_is(route, "direct") && !part_is(route, "dm")) route = key_part(route, 1U);
        if (route != NULL && (part_is(route, "direct") || part_is(route, "dm")) &&
                (peer = key_part(route, 1U)) != NULL && peer[0] != '\0') {
            channel_name(channel, sizeof(channel), third);
            copy_text(output, capacity, channel);
            append_text(output, capacity, " \xc2\xb7 ");
            if (strlen(peer) <= 10U) {
                append_text(output, capacity, peer);
            } else {
                append_text(output, capacity, "...");
                append_text(output, capacity, peer + strlen(peer) - 6U);
            }
            return;
        }
        if (part_is(key_part(third, 1U), "group")) {
            channel_name(channel, sizeof(channel), third);
            copy_text(output, capacity, channel);
            append_text(output, capacity, " Gruppe");
            return;
        }
        if (part_is(third, "dashboard") || is_new_native_tail(third)) {
            copy_text(output, capacity, oc_text(MSG_TREE_NEW));
            return;
        }
        if (part_is(third, "explicit") && key_part(third, 1U) != NULL && key_part(third, 1U)[0] != '\0')
            third = key_part(third, 1U);
        copy_shortened(output, capacity, third);
        return;
    }
    copy_text(output, capacity, key);
}

void oc_session_display_title(
    const oc_chat_session_entry *entry,
    char *output,
    size_t capacity)
{
    const char *name;
    if (output == NULL || capacity == 0U) return;
    output[0] = '\0';
    if (entry == NULL) return;
    if ((entry->flags & OC_CHAT_SESSION_TITLED) == 0U) {
        oc_session_key_title(entry->key, output, capacity);
        return;
    }
    name = entry->label;
    if (!is_automation_key(entry->key)) {
        copy_text(output, capacity, name);
        return;
    }
    /* Automation titles drop a "cron:"/"cron job:" lead and carry the prefix once. */
    if (starts_with(name, "cron job:")) name += 9;
    else if (starts_with(name, "cron:")) name += 5;
    while (is_space((unsigned char)*name)) name++;
    if (name[0] == '\0') name = entry->label;
    if (starts_with(name, OC_SESSION_TREE_PREFIX_AUTOMATION)) {
        copy_text(output, capacity, name);
    } else {
        copy_text(output, capacity, OC_SESSION_TREE_PREFIX_AUTOMATION " ");
        append_text(output, capacity, name);
    }
}

static int find_key(const oc_chat_session_entry *entries, unsigned int count, const char *key)
{
    unsigned int i;
    if (key[0] == '\0') return -1;
    for (i = 0U; i < count; i++) {
        if (oc_session_keys_equal(entries[i].key, key)) return (int)i;
    }
    return -1;
}

/* The listed parent, or -1 when none. */
static int resolve_parent(const oc_chat_session_entry *entries, unsigned int count, unsigned int index)
{
    int found;
    found = find_key(entries, count, entries[index].parent);
    return found < 0 || (unsigned int)found == index ? -1 : found;
}

static int contains_text(const char *text, const char *query)
{
    size_t length;
    length = strlen(query);
    if (length == 0U) return 1;
    for (; *text != '\0'; text++) {
        size_t i;
        for (i = 0U; i < length && text[i] != '\0' &&
                lower((unsigned char)text[i]) == lower((unsigned char)query[i]); i++) {
        }
        if (i == length) return 1;
    }
    return 0;
}

static int compare_text(const char *left, const char *right)
{
    while (*left != '\0' && lower((unsigned char)*left) == lower((unsigned char)*right)) {
        left++;
        right++;
    }
    return lower((unsigned char)*left) - lower((unsigned char)*right);
}

static oc_session_row *add_row(oc_session_tree *tree)
{
    oc_session_row *row;
    if (tree->row_count >= OC_SESSION_TREE_MAX_ROWS) return NULL;
    row = &tree->rows[tree->row_count++];
    memset(row, 0, sizeof(*row));
    return row;
}

static void add_section(oc_session_tree *tree, const char *title, int collapsible)
{
    oc_session_row *row;
    row = add_row(tree);
    if (row == NULL) return;
    row->kind = OC_SESSION_ROW_SECTION;
    row->generation = 1U;
    /* Only emitted when its section has rows. */
    row->has_children = 1;
    row->collapsible = collapsible;
    copy_text(row->title, sizeof(row->title), title);
}

static int is_root(const oc_session_tree *tree, unsigned int index)
{
    return !tree->hidden[index] && tree->parent[index] < 0;
}

/* Depth-first, children in roster order. */
static void add_subtree(
    oc_session_tree *tree,
    const oc_chat_session_entry *entries,
    unsigned int count,
    unsigned int root,
    unsigned int generation,
    int current)
{
    unsigned int depth;
    depth = 0U;
    tree->stack[depth] = root;
    tree->stack_generation[depth] = generation;
    depth++;
    while (depth != 0U) {
        oc_session_row *row;
        unsigned int node;
        unsigned int node_generation;
        unsigned int child;
        depth--;
        node = tree->stack[depth];
        node_generation = tree->stack_generation[depth];
        row = add_row(tree);
        if (row == NULL) return;
        row->kind = OC_SESSION_ROW_SESSION;
        row->entry = node;
        row->generation = node_generation;
        row->is_current = (int)node == current;
        row->contains_current = tree->ancestor[node];
        if (row->is_current) tree->current_row = (int)(tree->row_count - 1U);
        oc_session_display_title(&entries[node], row->title, sizeof(row->title));
        /* Push in reverse so the first child is emitted first. */
        for (child = count; child > 0U; child--) {
            if (tree->hidden[child - 1U] || tree->parent[child - 1U] != (int)node) continue;
            row->has_children = 1;
            row->collapsible = 1;
            if (depth < OC_SESSION_TREE_MAX_SESSIONS) {
                tree->stack[depth] = child - 1U;
                tree->stack_generation[depth] = node_generation + 1U;
                depth++;
            }
        }
    }
}

oc_result oc_session_tree_build(
    oc_session_tree *tree,
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *current_key,
    const char *query)
{
    unsigned int i;
    unsigned int zone;
    int current;
    int main_row;
    int searching;
    int zone_used[ZONE_CODING + 1];
    if (tree == NULL || (entries == NULL && count != 0U)) return OC_INVALID_ARGUMENT;
    if (current_key == NULL) current_key = "";
    if (query == NULL) query = "";
    while (is_space((unsigned char)*query)) query++;
    searching = query[0] != '\0';
    if (count > OC_SESSION_TREE_MAX_SESSIONS) count = OC_SESSION_TREE_MAX_SESSIONS;
    tree->row_count = 0U;
    tree->current_row = -1;
    current = -1;
    main_row = -1;
    for (i = 0U; i < count; i++) {
        if (current < 0 && oc_session_keys_equal(entries[i].key, current_key)) current = (int)i;
        if (main_row < 0 && is_main_key(entries[i].key)) main_row = (int)i;
    }

    for (i = 0U; i < count; i++) {
        const oc_chat_session_entry *entry;
        entry = &entries[i];
        tree->ancestor[i] = 0U;
        /* The Mac Sessions window shows active automation and agent-run rows.
         * Preserve that content; hierarchy only changes its presentation. */
        tree->hidden[i] = 0U;
        tree->parent[i] = -1;
        if (tree->hidden[i]) continue;
        if (searching) {
            char title[OC_SESSION_TREE_TITLE_CAPACITY];
            oc_session_display_title(entry, title, sizeof(title));
            tree->hidden[i] = (unsigned char)(!contains_text(title, query) && !contains_text(entry->key, query));
            continue;
        }
        if ((entry->flags & OC_CHAT_SESSION_PINNED) != 0U || entry->category[0] != '\0') continue;
        if ((entry->flags & (OC_CHAT_SESSION_OPERATOR | OC_CHAT_SESSION_SPAWNED)) == OC_CHAT_SESSION_OPERATOR &&
            is_main_key(entry->parent)) continue;
        tree->parent[i] = resolve_parent(entries, count, i);
        /* A spawned conversation without its listed parent is not a root. */
        if (tree->parent[i] < 0 && (entry->flags & OC_CHAT_SESSION_SPAWNED) != 0U && (int)i != current)
            tree->hidden[i] = 1U;
    }

    if (!searching) {
        /* Break each malformed cycle at its earliest row. */
        for (i = 0U; i < count; i++) {
            unsigned int steps;
            int cursor;
            cursor = tree->parent[i];
            for (steps = 0U; cursor >= 0 && cursor != (int)i && steps < count; steps++)
                cursor = tree->parent[cursor];
            if (cursor == (int)i) {
                int earliest;
                earliest = (int)i;
                for (cursor = tree->parent[i]; cursor != (int)i; cursor = tree->parent[cursor]) {
                    if (cursor < earliest) earliest = cursor;
                }
                tree->parent[earliest] = -1;
            }
        }
        /* Rows below a hidden row are hidden with it. */
        for (i = 0U; i < count; i++) {
            int cursor;
            for (cursor = tree->parent[i]; cursor >= 0 && !tree->hidden[i]; cursor = tree->parent[cursor]) {
                if (tree->hidden[cursor]) tree->hidden[i] = 1U;
            }
        }
        if (current >= 0 && !tree->hidden[current]) {
            int cursor;
            for (cursor = tree->parent[current]; cursor >= 0; cursor = tree->parent[cursor])
                tree->ancestor[cursor] = 1U;
        }
    }
    if (current >= 0 && tree->hidden[current]) current = -1;

    /* Navigation invariant: Home is always the first visible
     * row, independently of pin/category/activity order from the Gateway. */
    if (main_row >= 0 && !tree->hidden[main_row])
        add_subtree(tree, entries, count, (unsigned int)main_row, 1U, current);
    if (searching) {
        for (i = 0U; i < count; i++) {
            if (!tree->hidden[i] && (int)i != main_row)
                add_subtree(tree, entries, count, i, 1U, current);
        }
        return OC_OK;
    }

    for (zone = 0U; zone <= ZONE_CODING; zone++) zone_used[zone] = 0;
    for (i = 0U; i < count; i++) {
        const oc_chat_session_entry *entry;
        if (!is_root(tree, i) || (int)i == main_row) continue;
        entry = &entries[i];
        if ((entry->flags & OC_CHAT_SESSION_PINNED) != 0U) zone = ZONE_PINNED;
        else if (entry->category[0] != '\0') zone = ZONE_CATEGORY;
        else if ((entry->flags & OC_CHAT_SESSION_GROUP_KIND) != 0U) zone = ZONE_GROUPS;
        else if ((entry->flags & OC_CHAT_SESSION_CODING) != 0U ||
                 starts_with(entry->key, "acp:") ||
                 (part_is(entry->key, "agent") && key_part(entry->key, 2U) != NULL &&
                  starts_with(key_part(entry->key, 2U), "acp:")))
            zone = ZONE_CODING;
        else zone = ZONE_OTHER;
        tree->zone[i] = (unsigned char)zone;
        zone_used[zone] = 1;
    }
    if (zone_used[ZONE_PINNED]) {
        add_section(tree, oc_text(MSG_TREE_PINNED), 0);
        for (i = 0U; i < count; i++) {
            if ((int)i != main_row && is_root(tree, i) && tree->zone[i] == ZONE_PINNED)
                add_subtree(tree, entries, count, i, 2U, current);
        }
    }
    if (zone_used[ZONE_CATEGORY]) {
        const char *previous;
        previous = NULL;
        /* Each distinct category in name order; first spelling wins. */
        for (;;) {
            const char *next;
            next = NULL;
            for (i = 0U; i < count; i++) {
                const char *name;
                if ((int)i == main_row || !is_root(tree, i) || tree->zone[i] != ZONE_CATEGORY) continue;
                name = entries[i].category;
                if (previous != NULL && compare_text(name, previous) <= 0) continue;
                if (next == NULL || compare_text(name, next) < 0) next = name;
            }
            if (next == NULL) break;
            add_section(tree, next, 1);
            for (i = 0U; i < count; i++) {
                if ((int)i != main_row && is_root(tree, i) && tree->zone[i] == ZONE_CATEGORY &&
                    compare_text(entries[i].category, next) == 0)
                    add_subtree(tree, entries, count, i, 2U, current);
            }
            previous = next;
        }
    }
    for (zone = ZONE_OTHER; zone <= ZONE_CODING; zone++) {
        if (!zone_used[zone]) continue;
        add_section(tree, oc_text(zone == ZONE_OTHER ? MSG_TREE_OTHER
            : zone == ZONE_GROUPS ? MSG_TREE_GROUPS : MSG_TREE_CODING), 0);
        for (i = 0U; i < count; i++) {
            if ((int)i != main_row && is_root(tree, i) && tree->zone[i] == zone)
                add_subtree(tree, entries, count, i, 2U, current);
        }
    }
    return OC_OK;
}

oc_result oc_session_tree_build_flat(
    oc_session_tree *tree,
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *query)
{
    unsigned int i;
    if (tree == NULL || (entries == NULL && count != 0U)) return OC_INVALID_ARGUMENT;
    if (query == NULL) query = "";
    while (is_space((unsigned char)*query)) query++;
    if (count > OC_SESSION_TREE_MAX_SESSIONS) count = OC_SESSION_TREE_MAX_SESSIONS;
    tree->row_count = 0U;
    tree->current_row = -1;
    for (i = 0U; i < count; i++) {
        oc_session_row *row;
        char title[OC_SESSION_TREE_TITLE_CAPACITY];
        oc_session_display_title(&entries[i], title, sizeof(title));
        if (query[0] != '\0' && !contains_text(title, query) &&
            !contains_text(entries[i].key, query)) continue;
        row = add_row(tree);
        if (row == NULL) break;
        row->kind = OC_SESSION_ROW_SESSION;
        row->entry = i;
        row->generation = 1U;
        copy_text(row->title, sizeof(row->title), title);
    }
    return OC_OK;
}

static int roster_has_key(const oc_chat_session_entry *rows, unsigned int count, const char *key)
{
    unsigned int i;
    for (i = 0U; i < count; i++)
        if (oc_session_keys_equal(rows[i].key, key)) return 1;
    return 0;
}

void oc_session_roster_reset(oc_session_roster *roster)
{
    if (roster == NULL) return;
    roster->count = 0U;
    roster->extra = 0U;
    roster->more = 0;
    roster->next = 0UL;
    roster->total = 0UL;
    roster->dropped = 0;
}

int oc_session_roster_can_load_more(const oc_session_roster *roster)
{
    return roster != NULL && roster->more && roster->count < OC_SESSION_TREE_MAX_SESSIONS;
}

int oc_session_roster_full(const oc_session_roster *roster)
{
    return roster != NULL && roster->count >= OC_SESSION_TREE_MAX_SESSIONS &&
        (roster->more || roster->dropped);
}

int oc_session_roster_remove(oc_session_roster *roster, const char *key)
{
    unsigned int i;
    if (roster == NULL || key == NULL) return 0;
    for (i = 0U; i < roster->count; i++) {
        if (oc_session_keys_equal(roster->entries[i].key, key)) break;
    }
    if (i == roster->count) return 0;
    if (i + 1U < roster->count)
        memmove(&roster->entries[i], &roster->entries[i + 1U],
            (size_t)(roster->count - i - 1U) * sizeof(roster->entries[0]));
    roster->count--;
    if (i < roster->extra) roster->extra--;
    if (roster->next != 0UL) roster->next--;
    if (roster->total != 0UL) roster->total--;
    return 1;
}

void oc_session_roster_merge(
    oc_session_roster *roster,
    const oc_chat_session_entry *page,
    unsigned int count,
    const oc_chat_sessions_page *facts,
    int later_page)
{
    unsigned int i;
    unsigned int kept;
    unsigned int extra_start;
    unsigned int extra_count;
    unsigned int dropped;
    if (roster == NULL || (page == NULL && count != 0U)) return;
    if (count > OC_SESSION_TREE_MAX_SESSIONS) count = OC_SESSION_TREE_MAX_SESSIONS;
    if (later_page) {
        for (i = 0U; i < count && roster->count < OC_SESSION_TREE_MAX_SESSIONS; i++) {
            if (roster_has_key(roster->entries, roster->count, page[i].key)) continue;
            roster->entries[roster->count++] = page[i];
        }
        if (facts != NULL) {
            roster->more = facts->has_more;
            roster->next = facts->next_offset;
            if (facts->total != 0UL) roster->total = facts->total;
        }
        if (i < count) {
            /* #123: the list filled up within this page; its remaining
             * rows are still on the Gateway and are read again from there
             * once room exists. */
            unsigned long rest;
            rest = (unsigned long)(count - i);
            roster->dropped = 1;
            roster->more = 1;
            if (facts != NULL && facts->has_more && roster->next > rest) roster->next -= rest;
            else if (facts != NULL && !facts->has_more && facts->total > rest)
                roster->next = facts->total - rest;
        }
        return;
    }
    /* Once later pages were loaded, every earlier row not in the new first
     * page stays behind it: a session that moved from the first page to
     * offset 64 would otherwise vanish, as the next "Weitere laden" page
     * starts further on. Without later pages the first page replaces all. */
    extra_start = roster->extra < roster->count ? 0U : roster->count;
    extra_count = roster->count - extra_start;
    if (extra_count != 0U && extra_start != 0U)
        memmove(&roster->entries[0], &roster->entries[extra_start],
            (size_t)extra_count * sizeof(roster->entries[0]));
    /* Kept rows the new first page lists again are its rows now; drop
     * them before anything is cut, so only rows that really do not fit go. */
    kept = 0U;
    for (i = 0U; i < extra_count; i++) {
        if (roster_has_key(page, count, roster->entries[i].key)) continue;
        if (kept != i) roster->entries[kept] = roster->entries[i];
        kept++;
    }
    extra_count = kept;
    dropped = 0U;
    if (extra_count + count > OC_SESSION_TREE_MAX_SESSIONS) {
        /* #123: the oldest kept rows no longer fit. */
        dropped = extra_count + count - OC_SESSION_TREE_MAX_SESSIONS;
        extra_count = OC_SESSION_TREE_MAX_SESSIONS - count;
    }
    if (extra_count != 0U)
        memmove(&roster->entries[count], &roster->entries[0],
            (size_t)extra_count * sizeof(roster->entries[0]));
    if (count != 0U) memcpy(&roster->entries[0], page, (size_t)count * sizeof(page[0]));
    kept = count + extra_count;
    roster->count = kept;
    roster->extra = count;
    if (facts != NULL) {
        /* Without later rows the first page's window is the whole state;
         * with them, "Weitere laden" continues after the last later page. */
        if (kept == count) {
            roster->more = facts->has_more;
            roster->next = facts->next_offset;
        }
        if (facts->total != 0UL) roster->total = facts->total;
    }
    if (dropped != 0U) {
        /* Rows were cut at the end: they exist on the Gateway, so the list
         * is not complete. A later page restarts before them (duplicates
         * are skipped) once room exists again (e.g. after an archive). */
        roster->dropped = 1;
        roster->more = 1;
        if (roster->next > (unsigned long)dropped) roster->next -= (unsigned long)dropped;
        else roster->next = 0UL;
        if (roster->next < (unsigned long)count) roster->next = (unsigned long)count;
    }
}
