#include <string.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_text.h"

/* The activity symbol, one byte per row, bit 6 = leftmost pixel. */
static const unsigned char glyph[OC_SIDEBAR_GLYPH_H] = {
    0x7F, /* ####### */
    0x22, /* .#...#. */
    0x1C, /* ..###.. */
    0x08, /* ...#... */
    0x14, /* ..#.#.. */
    0x2A, /* .#.#.#. */
    0x7F  /* ####### */
};

/* #116: the outline without sand (activity without a known run). */
static const unsigned char glyph_unidentified[OC_SIDEBAR_GLYPH_H] = {
    0x7F, /* ####### */
    0x22, /* .#...#. */
    0x14, /* ..#.#.. */
    0x08, /* ...#... */
    0x14, /* ..#.#.. */
    0x22, /* .#...#. */
    0x7F  /* ####### */
};

static void copy_bounded(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

void oc_sidebar_lists_init(oc_sidebar_lists *lists)
{
    oc_session_roster_reset(&lists->active);
    lists->archive = NULL;
    lists->archive_loaded = 0;
    lists->archive_failed = 0;
    lists->stale[OC_SIDEBAR_ACTIVE] = 0;
    lists->stale[OC_SIDEBAR_ARCHIVE] = 0;
}

oc_session_roster *oc_sidebar_roster(oc_sidebar_lists *lists, int view)
{
    return view == OC_SIDEBAR_ARCHIVE ? lists->archive : &lists->active;
}

void oc_sidebar_archive_opened(oc_sidebar_lists *lists, oc_session_roster *storage)
{
    lists->archive = storage;
    oc_session_roster_reset(storage);
    lists->archive_loaded = 0;
    lists->archive_failed = 0;
    lists->stale[OC_SIDEBAR_ARCHIVE] = 1;
}

int oc_sidebar_merge(oc_sidebar_lists *lists, int view, const oc_chat_session_entry *page,
    unsigned int count, const oc_chat_sessions_page *facts, int later)
{
    oc_session_roster *roster;
    roster = oc_sidebar_roster(lists, view);
    if (roster == NULL) return 0;
    oc_session_roster_merge(roster, page, count, facts, later);
    if (!later) lists->stale[view] = 0;
    if (view == OC_SIDEBAR_ARCHIVE) {
        lists->archive_loaded = 1;
        lists->archive_failed = 0;
    }
    return 1;
}

int oc_sidebar_patched(oc_sidebar_lists *lists, const char *key, int archive, int confirmed,
    int reloaded)
{
    int from;
    oc_session_roster *source;
    from = archive ? OC_SIDEBAR_ACTIVE : OC_SIDEBAR_ARCHIVE;
    if (!confirmed) {
        lists->stale[from] = 1;
        return from;
    }
    source = oc_sidebar_roster(lists, from);
    if (source != NULL) (void)oc_session_roster_remove(source, key);
    lists->stale[from == OC_SIDEBAR_ACTIVE ? OC_SIDEBAR_ARCHIVE : OC_SIDEBAR_ACTIVE] = 1;
    if (!reloaded) lists->stale[from] = 1;
    return from;
}

int oc_sidebar_forget(oc_sidebar_lists *lists)
{
    oc_session_roster_reset(&lists->active);
    if (lists->archive == NULL) return 0;
    oc_session_roster_reset(lists->archive);
    lists->archive_loaded = 0;
    lists->archive_failed = 0;
    lists->stale[OC_SIDEBAR_ARCHIVE] = 1;
    return 1;
}

void oc_sidebar_archive_unavailable(oc_sidebar_lists *lists)
{
    lists->archive_loaded = 1;
    lists->archive_failed = 1;
    lists->stale[OC_SIDEBAR_ARCHIVE] = 1;
}

const oc_chat_session_entry *oc_sidebar_find(const oc_session_roster *roster, const char *key)
{
    unsigned int i;
    for (i = 0U; i < roster->count; i++)
        if (oc_session_keys_equal(roster->entries[i].key, key)) return &roster->entries[i];
    return NULL;
}

void oc_sidebar_main_key(const oc_session_roster *roster, char *output, size_t capacity)
{
    unsigned int i;
    for (i = 0U; i < roster->count; i++) {
        if ((roster->entries[i].flags & OC_CHAT_SESSION_MAIN) != 0U ||
                oc_session_key_is_main(roster->entries[i].key)) {
            copy_bounded(output, capacity, roster->entries[i].key);
            return;
        }
    }
    copy_bounded(output, capacity, "main");
}

int oc_sidebar_rename_local(oc_session_roster *roster, const char *key, const char *label)
{
    unsigned int i;
    for (i = 0U; i < roster->count; i++) {
        if (oc_session_keys_equal(roster->entries[i].key, key)) {
            copy_bounded(roster->entries[i].label, sizeof(roster->entries[i].label), label);
            roster->entries[i].flags |= OC_CHAT_SESSION_TITLED;
            return 1;
        }
    }
    return 0;
}

void oc_sidebar_title(const oc_session_roster *roster, const char *key, char *output,
    size_t capacity)
{
    const oc_chat_session_entry *entry;
    oc_session_key_title(key, output, capacity);
    entry = oc_sidebar_find(roster, key);
    if (entry != NULL) oc_session_display_title(entry, output, capacity);
}

void oc_sidebar_modes_init(oc_sidebar_modes *modes)
{
    modes->count = 0U;
}

int oc_sidebar_mode_find(const oc_sidebar_modes *modes, const char *id)
{
    unsigned int i;
    for (i = 0U; i < modes->count; i++) {
        if (strcmp(modes->id[i], id) == 0) return (int)i;
    }
    return -1;
}

void oc_sidebar_mode_remember(oc_sidebar_modes *modes, const char *id, int expanded)
{
    int index;
    index = oc_sidebar_mode_find(modes, id);
    if (index < 0) {
        if (modes->count >= OC_SIDEBAR_MODES) {
            /* Forget the oldest choice. */
            memmove(modes->id[0], modes->id[1], sizeof(modes->id[0]) * (OC_SIDEBAR_MODES - 1U));
            memmove(modes->expanded, modes->expanded + 1, OC_SIDEBAR_MODES - 1U);
            modes->count--;
        }
        index = (int)modes->count++;
        copy_bounded(modes->id[index], sizeof(modes->id[0]), id);
    }
    modes->expanded[index] = (unsigned char)(expanded != 0);
}

const char *oc_sidebar_row_mode_id(const oc_session_tree *tree, const oc_session_roster *roster,
    unsigned int row, char *buffer, size_t capacity)
{
    const oc_session_row *item;
    item = &tree->rows[row];
    if (item->kind == OC_SESSION_ROW_SESSION) return roster->entries[item->entry].key;
    buffer[0] = '\001';
    copy_bounded(buffer + 1, capacity - 1U, item->title);
    return buffer;
}

static void key_hashes(const char *key, oc_sidebar_row_id *id)
{
    unsigned long a;
    unsigned long b;
    a = 2166136261UL;
    b = 5381UL;
    for (; *key != '\0'; key++) {
        a = ((a ^ (unsigned long)(unsigned char)*key) * 16777619UL) & 0xFFFFFFFFUL;
        b = ((b * 33UL) + (unsigned long)(unsigned char)*key) & 0xFFFFFFFFUL;
    }
    id->a = a;
    id->b = b;
}

static int same_id(const oc_sidebar_row_id *x, const oc_sidebar_row_id *y)
{
    return x->a == y->a && x->b == y->b;
}

void oc_sidebar_row_id_of(const oc_session_tree *tree, const oc_session_roster *roster,
    unsigned int row, oc_sidebar_row_id *id)
{
    const oc_session_row *item;
    id->a = 0UL;
    id->b = 0UL;
    item = &tree->rows[row];
    if (item->kind != OC_SESSION_ROW_SESSION || item->entry >= roster->count) return;
    key_hashes(roster->entries[item->entry].key, id);
}

const char *oc_sidebar_row_mode_id_kept(const oc_session_tree *tree,
    const oc_session_roster *roster, unsigned int row, const oc_sidebar_row_id *kept,
    char *buffer, size_t capacity)
{
    const oc_session_row *item;
    oc_sidebar_row_id now;
    unsigned int i;
    item = &tree->rows[row];
    if (item->kind != OC_SESSION_ROW_SESSION)
        return oc_sidebar_row_mode_id(tree, roster, row, buffer, capacity);
    /* Usually still in its place. */
    if (item->entry < roster->count) {
        key_hashes(roster->entries[item->entry].key, &now);
        if (same_id(&now, kept)) return roster->entries[item->entry].key;
    }
    for (i = 0U; i < roster->count; i++) {
        key_hashes(roster->entries[i].key, &now);
        if (same_id(&now, kept)) return roster->entries[i].key;
    }
    return NULL;
}

int oc_sidebar_row_expanded(const oc_sidebar_modes *modes, const oc_session_tree *tree,
    const oc_session_roster *roster, unsigned int row)
{
    const oc_session_row *item;
    char id[OC_CHAT_SESSION_CAPACITY];
    int mode;
    item = &tree->rows[row];
    if (!item->has_children) return 0;
    mode = oc_sidebar_mode_find(modes, oc_sidebar_row_mode_id(tree, roster, row, id, sizeof(id)));
    if (mode >= 0) return modes->expanded[mode] != 0U;
    return item->kind == OC_SESSION_ROW_SECTION || item->contains_current;
}

unsigned int oc_sidebar_row_flags(const oc_session_row *item, int expanded)
{
    unsigned int flags;
    flags = 0U;
    if (item->has_children)
        flags |= OC_SIDEBAR_ROW_HAS_CHILDREN | (expanded ? OC_SIDEBAR_ROW_SHOW_CHILDREN : 0U);
    if (item->kind == OC_SESSION_ROW_SECTION && !item->collapsible) flags |= OC_SIDEBAR_ROW_READ_ONLY;
    return flags;
}

void oc_sidebar_row_text(const oc_session_row *item, char *output, size_t capacity)
{
    if (!oc_utf8_to_amiga(item->title, output, capacity, NULL))
        copy_bounded(output, capacity, "?");
}

unsigned long oc_sidebar_archive_note(int failed, int loaded, const char *query)
{
    if (failed) return MSG_ARCHIVE_UNAVAILABLE;
    if (!loaded) return MSG_LOADING_ARCHIVE;
    if (query[0] != '\0') return MSG_ARCHIVE_NO_MATCH;
    return MSG_ARCHIVE_EMPTY;
}

int oc_sidebar_more_text(const oc_session_roster *roster, char *output, size_t capacity)
{
    if (roster == NULL || !oc_session_roster_can_load_more(roster)) return 0;
    if (roster->total > (unsigned long)roster->count) {
        char shown[12];
        char total[12];
        (void)oc_text_format(output, capacity, MSG_MORE_COUNT,
            oc_text_number(shown, (unsigned long)roster->count),
            oc_text_number(total, roster->total));
    } else {
        copy_bounded(output, capacity, oc_text(MSG_MORE));
    }
    return 1;
}

int oc_sidebar_full_text(const oc_session_roster *roster, char *output, size_t capacity)
{
    char shown[12];
    if (roster == NULL || !oc_session_roster_full(roster)) return 0;
    (void)oc_text_number(shown, (unsigned long)roster->count);
    if (roster->total > (unsigned long)roster->count) {
        char total[12];
        (void)oc_text_format(output, capacity, MSG_TREE_FULL_COUNT, shown,
            oc_text_number(total, roster->total));
    } else {
        (void)oc_text_format(output, capacity, MSG_TREE_FULL, shown, NULL);
    }
    return 1;
}

unsigned int oc_sidebar_row_height(unsigned int window_font, unsigned int screen_font,
    unsigned int draw_info_font, unsigned int seen_font)
{
    unsigned int height;
    height = 8U;
    if (window_font > height) height = window_font;
    if (screen_font > height) height = screen_font;
    if (draw_info_font > height) height = draw_info_font;
    if (seen_font > height) height = seen_font;
    if (height < (unsigned int)OC_SIDEBAR_GLYPH_H) height = (unsigned int)OC_SIDEBAR_GLYPH_H;
    return height;
}

void oc_sidebar_place_row(const oc_sidebar_box *bounds, int running, oc_sidebar_place *place)
{
    int width;
    int height;
    width = bounds->max_x - bounds->min_x + 1;
    height = bounds->max_y - bounds->min_y + 1;
    place->glyph_x = bounds->min_x;
    place->glyph_y = bounds->min_y + (height > OC_SIDEBAR_GLYPH_H
        ? (height - OC_SIDEBAR_GLYPH_H) / 2 : 0);
    place->text_x = bounds->min_x;
    place->text_width = width;
    if (running) {
        place->text_x = bounds->min_x + OC_SIDEBAR_GLYPH_W + OC_SIDEBAR_GLYPH_GAP;
        place->text_width = width - OC_SIDEBAR_GLYPH_W - OC_SIDEBAR_GLYPH_GAP;
        if (place->text_width < 0) place->text_width = 0;
    }
}

int oc_sidebar_text_top(const oc_sidebar_box *bounds, int text_height)
{
    int height;
    height = bounds->max_y - bounds->min_y + 1;
    return bounds->min_y + (height > text_height ? (height - text_height) / 2 : 0);
}

static int glyph_span(const unsigned char *glyph, int row, int *column, int x, int max_x,
    int *from, int *to)
{
    int start;
    if (row < 0 || row >= OC_SIDEBAR_GLYPH_H) return 0;
    while (*column < OC_SIDEBAR_GLYPH_W) {
        if ((glyph[row] & (0x40 >> *column)) == 0) {
            (*column)++;
            continue;
        }
        start = *column;
        while (*column < OC_SIDEBAR_GLYPH_W && (glyph[row] & (0x40 >> *column)) != 0)
            (*column)++;
        if (x + start > max_x) {
            *column = OC_SIDEBAR_GLYPH_W;
            return 0;
        }
        *from = x + start;
        *to = x + *column - 1 > max_x ? max_x : x + *column - 1;
        return 1;
    }
    return 0;
}

int oc_sidebar_glyph_span(int row, int *column, int x, int max_x, int *from, int *to)
{
    return glyph_span(glyph, row, column, x, max_x, from, to);
}

int oc_sidebar_glyph_span_unidentified(int row, int *column, int x, int max_x, int *from,
    int *to)
{
    return glyph_span(glyph_unidentified, row, column, x, max_x, from, to);
}

/* --- Row marks: unread, activity and automatic titles --------------------- */

void oc_sidebar_marks_init(oc_sidebar_marks *marks)
{
    memset(marks, 0, sizeof(*marks));
    oc_chat_unread_init(&marks->unread);
    oc_chat_activity_init(&marks->activity);
    oc_chat_title_init(&marks->titles);
}

void oc_sidebar_marks_reset(oc_sidebar_marks *marks)
{
    oc_chat_unread_reset(&marks->unread);
    oc_chat_activity_reset(&marks->activity);
    oc_chat_title_reset(&marks->titles);
    marks->dirty = 1;
}

void oc_sidebar_marks_open_hidden(oc_sidebar_marks *marks)
{
    marks->open_shown = 0;
}

void oc_sidebar_marks_open_settled(oc_sidebar_marks *marks)
{
    marks->open_shown = 1;
}

int oc_sidebar_marks_reply(oc_sidebar_marks *marks, const char *key, unsigned long seq,
    int tracked, const char *open_key, int live_view)
{
    oc_chat_unread_view view;
    view.open_key = open_key;
    view.open_settled = marks->open_shown;
    view.live_view = live_view;
    return oc_chat_unread_note(&marks->unread, key, seq, tracked, &view);
}

int oc_sidebar_marks_page_shown(oc_sidebar_marks *marks, const char *page_key,
    const char *open_key, unsigned long request_seq)
{
    /* Only the page of the chat the window shows can clear its marker. */
    if (!oc_session_keys_equal(page_key, open_key)) return 0;
    marks->open_shown = 1;
    return oc_chat_unread_shown(&marks->unread, open_key, request_seq);
}

int oc_sidebar_marks_wants_clock(const oc_sidebar_marks *marks)
{
    return oc_chat_activity_count(&marks->activity) != 0U ||
        oc_chat_activity_check_wanted(&marks->activity) ||
        oc_chat_title_count(&marks->titles) != 0U;
}

int oc_sidebar_marks_tick(oc_sidebar_marks *marks, unsigned long now)
{
    if (!oc_chat_activity_tick(&marks->activity, now)) return 0;
    marks->dirty = 1;
    return 1;
}

int oc_sidebar_marks_signal(oc_sidebar_marks *marks, const char *key, const char *run,
    oc_chat_run_signal_kind kind, unsigned long report, unsigned long now)
{
    if (!oc_chat_activity_signal(&marks->activity, key, run, kind, report, now)) return 0;
    marks->dirty = 1;
    return 1;
}

int oc_sidebar_marks_link_lost(oc_sidebar_marks *marks)
{
    if (!oc_chat_activity_link_lost(&marks->activity)) return 0;
    marks->dirty = 1;
    return 1;
}

void oc_sidebar_marks_check_soon(oc_sidebar_marks *marks)
{
    oc_chat_activity_check_soon(&marks->activity);
}

void oc_sidebar_marks_own_end(oc_sidebar_marks *marks, const char *key, const char *run,
    unsigned long report)
{
    oc_chat_activity_own_end(&marks->activity, key, run, report);
}

int oc_sidebar_marks_title_sent(oc_sidebar_marks *marks, const oc_session_roster *roster,
    const char *key, unsigned long now)
{
    return oc_chat_title_sent(&marks->titles, key, oc_sidebar_find(roster, key), now);
}

void oc_sidebar_marks_title_run_end(oc_sidebar_marks *marks, const char *key, unsigned long now)
{
    oc_chat_title_run_end(&marks->titles, key, now);
}

int oc_sidebar_marks_page(oc_sidebar_marks *marks, const oc_chat_session_entry *page,
    unsigned int count, unsigned long stamp, unsigned long now)
{
    /* The merge already shows any new name; a named row ends its watch. */
    (void)oc_chat_title_apply(&marks->titles, NULL, page, count);
    /* A fresh snapshot of these rows: confirmed running ones show the
     * symbol, the others end what was seen before the request. */
    if (!oc_chat_activity_roster(&marks->activity, page, count, stamp, now)) return 0;
    marks->dirty = 1;
    return 1;
}

int oc_sidebar_marks_title_tick(oc_sidebar_marks *marks, unsigned long now)
{
    return oc_chat_title_tick(&marks->titles, now);
}

int oc_sidebar_marks_check(oc_sidebar_marks *marks, unsigned long now, int can_check)
{
    int activity_due;
    int title_due;
    if (!can_check) return 0;
    activity_due = oc_chat_activity_check_due(&marks->activity, now);
    /* Automatic titles use the same quiet read. */
    title_due = oc_chat_title_due(&marks->titles, now);
    if (!activity_due && !title_due) return 0;
    if (activity_due) oc_chat_activity_check_started(&marks->activity, now);
    if (title_due) oc_chat_title_check_started(&marks->titles, now);
    return 1;
}

int oc_sidebar_marks_check_done(oc_sidebar_marks *marks, int ok, oc_session_roster *roster,
    const oc_chat_session_entry *rows, unsigned int count, unsigned long stamp,
    unsigned long now)
{
    if (!ok) {
        /* Unknown: the facts stay until their next evidence, the next
         * check, or the last-resort limit. */
        marks->check_failed++;
        return 0;
    }
    if (oc_chat_activity_roster(&marks->activity, rows, count, stamp, now)) marks->dirty = 1;
    /* Only watched rows that now carry a saved name change, in place. */
    if (!oc_chat_title_apply(&marks->titles, roster, rows, count)) return 0;
    marks->title_updates++;
    return 1;
}

int oc_sidebar_marks_sync_due(oc_sidebar_marks *marks, const oc_chat_outbox *outbox)
{
    unsigned int i;
    int changed;
    changed = 0;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        unsigned long value;
        value = outbox->entries[i].state == OC_CHAT_OUTBOX_WAITING
            ? outbox->entries[i].order + 1UL : 0UL;
        if (value != marks->waiting[i]) {
            marks->waiting[i] = value;
            changed = 1;
        }
    }
    if (!changed && !marks->dirty) return 0;
    marks->dirty = 0;
    return 1;
}

int oc_sidebar_marks_synced(oc_sidebar_marks *marks, unsigned int changed, int redrawn)
{
    if (changed == 0U) return 0;
    if (redrawn) marks->redraws++;
    return 1;
}

int oc_sidebar_marks_running(const oc_sidebar_marks *marks, const oc_chat_outbox *outbox,
    const char *key)
{
    return oc_chat_activity_running(&marks->activity, outbox, key);
}
