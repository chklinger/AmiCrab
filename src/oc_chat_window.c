#include <stddef.h>
#include <string.h>

#include "openclaw/oc_chat_window.h"
#include "openclaw/oc_screen_mode.h"
#include "openclaw/oc_text_ids.h"

int oc_chat_window_layout_for(const oc_chat_window_screen *screen,
    const oc_chat_window_saved *saved, oc_chat_window_layout *layout)
{
    int own;
    own = screen->own_screen != 0;
    layout->width = screen->width > 800L ? 760UL : (unsigned long)(screen->width - 24L);
    layout->height = screen->height > 480L ? 450UL : (unsigned long)(screen->height - 32L);
    /* Keep the established editor height plus one screen-font line. */
    layout->composer_height = 54UL + (screen->font_height != 0U
        ? (unsigned long)screen->font_height : 8UL);
    layout->left = 0L;
    layout->top = 0L;
    /* A remembered box is used only when it still fits the screen. */
    layout->restore = !own && saved->remember && saved->width >= 200UL &&
        saved->height >= 100UL && saved->left >= 0L && saved->top >= 0L &&
        saved->left + (long)saved->width <= screen->width &&
        saved->top + (long)saved->height <= screen->height;
    if (layout->restore) {
        layout->width = saved->width;
        layout->height = saved->height;
        layout->left = saved->left;
        layout->top = saved->top;
    }
    if (own) {
        /* Full screen below the screen's title bar, so its depth gadget
         * stays reachable; the Workbench box (WINDOW=) is left alone. */
        if (!oc_screen_window_box((unsigned long)screen->width,
                (unsigned long)screen->height, (unsigned long)screen->bar_height,
                &layout->left, &layout->top, &layout->width, &layout->height))
            return 0;
    }
    layout->center = !layout->restore && !own;
    layout->transcript_min_width = layout->width > 400UL ? layout->width / 2UL : 200UL;
    layout->transcript_min_height = layout->height > 200UL ? layout->height - 200UL : 120UL;
    return 1;
}

int oc_chat_composer_first_fix(unsigned long first, unsigned long entries,
    unsigned long visible, unsigned long *fixed)
{
    unsigned long last;
    /* The last first line that still fills the view; 0 while all fit. */
    last = entries > visible ? entries - visible : 0UL;
    /* An unsigned first line above last covers both the negative value
     * (a 32-bit ULONG, 0xffffffff) and a view scrolled past the end. */
    if (first <= last) return 0;
    *fixed = (first & 0x80000000UL) != 0UL ? 0UL : last;
    return 1;
}

int oc_chat_composer_shrunk(unsigned long prev_first, unsigned long prev_entries,
    unsigned long first, unsigned long entries)
{
    if ((prev_first & 0x80000000UL) != 0UL || (first & 0x80000000UL) != 0UL) return 0;
    return entries < prev_entries && first < prev_first;
}

void oc_chat_composer_track_reset(oc_chat_composer_track *track)
{
    track->valid = 0;
    track->first = track->entries = 0UL;
    track->base_first = track->base_entries = 0UL;
    track->pending = 0;
}

void oc_chat_composer_track_note(oc_chat_composer_track *track, int has_first,
    unsigned long first, int has_entries, unsigned long entries)
{
    unsigned long next_first;
    unsigned long next_entries;
    if (!has_first && !has_entries) return;
    next_first = has_first ? first : track->first;
    next_entries = has_entries ? entries : track->entries;
    track->valid |= (has_first ? 1 : 0) | (has_entries ? 2 : 0);
    if (track->valid != 3) {
        track->first = track->base_first = next_first;
        track->entries = track->base_entries = next_entries;
        return;
    }
    /* Lines removed while the first line moved down in the same view
     * (texteditor.gadget 47.69, Backspace right after Return, Return at a
     * quick pace: 9 lines from line 4 became 8 lines from line 5): the
     * gadget's numbers no longer follow its edit, so it is realigned as
     * for a shrink. */
    if ((track->first & 0x80000000UL) == 0UL && (next_first & 0x80000000UL) == 0UL &&
            next_entries < track->entries && next_first > track->first) {
        track->pending = 1;
        track->base_first = next_first;
        track->base_entries = next_entries;
    /* The base is the view before the current run of falling values, so
     * a shrink notified in two parts (lines, then first line) is one. */
    } else if (next_first > track->first || next_entries > track->entries) {
        track->base_first = next_first;
        track->base_entries = next_entries;
    } else if (oc_chat_composer_shrunk(track->base_first, track->base_entries,
            next_first, next_entries)) {
        track->pending = 1;
        track->base_first = next_first;
        track->base_entries = next_entries;
    }
    track->first = next_first;
    track->entries = next_entries;
}

int oc_chat_composer_track_take(oc_chat_composer_track *track)
{
    int pending;
    pending = track->pending;
    track->pending = 0;
    return pending;
}

const unsigned int oc_chat_controls[OC_CHAT_CONTROLS] = {
    OC_GID_INPUT, OC_GID_SEND, OC_GID_TREE, OC_GID_VIEW, OC_GID_ADD, OC_GID_REMOVE,
    OC_GID_TITLE, OC_GID_RENAME, OC_GID_ABORT, OC_GID_SHOT, OC_GID_ATTACH_REMOVE, OC_GID_FILE
};

void oc_chat_window_controls(const oc_chat_controls_input *input,
    int disabled[OC_CHAT_CONTROLS])
{
    int locked;
    locked = input->busy || input->need_identity;
    /* Keep the composer editable while a reply is in flight.
     * Without an identity nothing can authenticate yet. */
    disabled[0] = input->need_identity != 0;
    /* Senden only queues (0.9.3): it stays available while replies are
     * pending, and so does the chat tree (a switch during a running
     * command follows right after it). */
    disabled[1] = input->need_identity || input->check_restored_chat;
    disabled[2] = input->need_identity != 0;
    /* The archive view is read-only: + and - act on the active roster.
     * Switching views never waits for the worker. */
    disabled[3] = input->need_identity != 0;
    disabled[4] = locked || input->archive_view;
    disabled[5] = locked || input->archive_view;
    disabled[6] = locked;
    disabled[7] = locked;
    /* Abbrechen: the running command, the open chat's own message, or a
     * screenshot under way. */
    disabled[8] = !input->busy && !input->own_message_active && !input->shot_active;
    /* Screenshot: like the composer it needs an identity; only one capture
     * runs at a time. It never waits for the worker: the picture joins the
     * draft, Senden sends it. */
    disabled[9] = input->need_identity || input->shot_active;
    /* Remove: only while there is a picture to remove. */
    disabled[10] = !input->draft_picture;
    /* File...: like Screenshot, it needs an identity and never waits for
     * the worker. It stays usable with four attachments (the press is
     * answered by the limit text) and while the requester is open: there
     * is never a second one, the press shows the open one (0.9.36). */
    disabled[11] = input->need_identity != 0;
}

/* --- Window input ------------------------------------------------------- */

/* IECODE_UP_PREFIX of devices/inputevent.h. */
#define CHAT_INPUT_UP_PREFIX 0x80U

int oc_chat_input_over_tree(const oc_chat_input_state *state, int x, int y)
{
    const oc_chat_input_box *tree;
    tree = &state->tree;
    return tree->present && !state->need_identity &&
        x >= tree->left && y >= tree->top &&
        x < tree->left + tree->width && y < tree->top + tree->height;
}

int oc_chat_input_scroll_key(unsigned int code)
{
    unsigned int key;
    key = code & ~CHAT_INPUT_UP_PREFIX;
    return (key >= 0x7AU && key <= 0x7DU) || (key >= 0x4CU && key <= 0x4FU) ||
        key == 0x48U || key == 0x49U;
}

void oc_chat_input_plan_message(const oc_chat_input_event *event, const oc_chat_input_state *state,
    oc_chat_input_plan *plan)
{
    int trapped;
    memset(plan, 0, sizeof(*plan));
    trapped = state->rmb_trapped;
    /* WFLG_RMBTRAP only while the pointer is over the tree: there the
     * right button opens the row's context menu, elsewhere the menu bar. */
    if ((event->kind == OC_CHAT_INPUT_MOUSEMOVE || event->kind == OC_CHAT_INPUT_MOUSEBUTTONS) &&
            state->window_open) {
        int inside;
        inside = oc_chat_input_over_tree(state, event->x, event->y);
        if (inside != trapped) {
            plan->trap = inside ? OC_CHAT_INPUT_TRAP_SET : OC_CHAT_INPUT_TRAP_CLEAR;
            trapped = inside;
        }
    }
    /* Right button over the tree: the context menu opens once
     * RA_HandleInput is done, at this exact position. */
    if (event->kind == OC_CHAT_INPUT_MOUSEBUTTONS && event->menu_down && state->window_open &&
            trapped) {
        plan->context = 1;
        return;
    }
    /* Marking text in the transcript (dragging past its edges scrolls). */
    plan->transcript = state->window_open;
    /* LAYOUT_DeferLayout keeps rendering out of input.device; the window
     * services both deferred notifications. */
    if (event->kind == OC_CHAT_INPUT_UPDATE && state->window_open) {
        if (event->refresh_request) plan->update = OC_CHAT_INPUT_UPDATE_REFRESH;
        else if (event->layout_request) plan->update = OC_CHAT_INPUT_UPDATE_LAYOUT;
        else plan->update = OC_CHAT_INPUT_UPDATE_OTHER;
        return;
    }
    if (event->kind == OC_CHAT_INPUT_RAWKEY && oc_chat_input_scroll_key(event->code))
        plan->scroll_key = 1;
    if (!state->entropy_open) return;
    if (event->kind == OC_CHAT_INPUT_RAWKEY) plan->entropy = OC_CHAT_INPUT_ENTROPY_KEY;
    else if (event->kind == OC_CHAT_INPUT_MOUSEMOVE) plan->entropy = OC_CHAT_INPUT_ENTROPY_MOVE;
}

oc_chat_copy_source oc_chat_copy_from(int window_open, int transcript_marked, int composer_marked)
{
    if (!window_open) return OC_CHAT_COPY_NONE;
    if (transcript_marked) return OC_CHAT_COPY_TRANSCRIPT;
    return composer_marked ? OC_CHAT_COPY_COMPOSER : OC_CHAT_COPY_NOTHING;
}

unsigned long oc_chat_copy_text(oc_chat_copy_source source, int ok)
{
    switch (source) {
    case OC_CHAT_COPY_TRANSCRIPT:
    case OC_CHAT_COPY_COMPOSER:
        return ok ? MSG_COPIED : MSG_COPY_FAILED;
    case OC_CHAT_COPY_NOTHING:
        return MSG_NOTHING_SELECTED;
    case OC_CHAT_COPY_NONE:
        break;
    }
    return 0UL;
}

oc_chat_paste oc_chat_paste_plan(int window_open, int need_identity)
{
    if (!window_open) return OC_CHAT_PASTE_NONE;
    return need_identity ? OC_CHAT_PASTE_LATER : OC_CHAT_PASTE_NOW;
}

unsigned long oc_chat_paste_text(int ok)
{
    return ok ? MSG_PASTED : MSG_PASTE_FAILED;
}
