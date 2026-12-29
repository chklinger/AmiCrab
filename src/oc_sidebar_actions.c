#include <string.h>

#include "openclaw/oc_charset.h"
#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_sidebar_actions.h"
#include "openclaw/oc_text_ids.h"

oc_sa_gate oc_sa_mutation_gate(int need_identity, int busy, int switch_pending)
{
    if (need_identity) return OC_SA_QUIET;
    if (busy || switch_pending) return OC_SA_WAIT;
    return OC_SA_GO;
}

oc_sa_switch oc_sa_plan_switch(const char *key, const char *open_key, int need_identity, int busy)
{
    if (oc_session_keys_equal(key, open_key)) return OC_SA_SWITCH_SAME;
    if (need_identity) return OC_SA_SWITCH_RESELECT;
    if (busy) return OC_SA_SWITCH_LATER;
    return OC_SA_SWITCH_OPEN;
}

int oc_sa_switch_keeps_notice(const char *key)
{
    return oc_session_key_is_main(key);
}

oc_sa_click_action oc_sa_plan_click(const oc_sa_click *click)
{
    /* Disclosure clicks are read back at the next rebuild. */
    if (click->disclosure || !click->selected) return OC_SA_CLICK_NONE;
    if (click->data == 0UL) return OC_SA_CLICK_NONE;
    if (click->data == OC_SIDEBAR_MORE_ROW) return OC_SA_CLICK_MORE;
    if (!click->row_known) return OC_SA_CLICK_NONE;
    if (click->built_view == OC_SIDEBAR_ARCHIVE) return OC_SA_CLICK_NONE;
    return click->session_row ? OC_SA_CLICK_OPEN : OC_SA_CLICK_RESELECT;
}

int oc_sa_can_load_more(const oc_session_roster *roster, int busy, int need_identity)
{
    return roster != NULL && oc_session_roster_can_load_more(roster) && !busy && !need_identity;
}

unsigned long oc_sa_loading_text(int view)
{
    return view == OC_SIDEBAR_ARCHIVE ? MSG_LOADING_ARCHIVE : MSG_LOADING_SESSIONS;
}

int oc_sa_other_view(int view)
{
    return view == OC_SIDEBAR_ARCHIVE ? OC_SIDEBAR_ACTIVE : OC_SIDEBAR_ARCHIVE;
}

void oc_sa_plan_view(int view, int stale, oc_sa_view_plan *plan)
{
    int archive;
    archive = view == OC_SIDEBAR_ARCHIVE;
    plan->label = archive ? MSG_VIEW_ACTIVE : MSG_VIEW_ARCHIVE;
    plan->load = stale != 0;
    plan->deferred_text = archive ? MSG_ARCHIVE_AFTER_REQUEST : MSG_LIST_AFTER_REQUEST;
    plan->status_text = !stale && archive ? MSG_ARCHIVE_READONLY : 0UL;
    plan->log = archive ? "archive" : "active";
}

oc_sa_remove oc_sa_plan_remove(int view, int built_view, oc_sa_gate gate, int session_row)
{
    if (view != OC_SIDEBAR_ACTIVE || built_view != OC_SIDEBAR_ACTIVE) return OC_SA_REMOVE_NOT_HERE;
    if (gate != OC_SA_GO) return OC_SA_REMOVE_GATE;
    if (!session_row) return OC_SA_REMOVE_NO_CHAT;
    return OC_SA_REMOVE_PREPARE;
}

oc_session_archive_verdict oc_sa_prepare(const oc_session_roster *roster, const char *key,
    int archive, const oc_chat_outbox *outbox, oc_session_archive_target *target)
{
    int pending;
    pending = 0;
    if (archive && outbox != NULL)
        pending = oc_chat_outbox_active(outbox, key, NULL) ||
            oc_chat_outbox_queued(outbox, key) != 0U;
    return oc_session_archive_prepare(roster->entries, roster->count, key, archive, pending,
        target);
}

int oc_sa_same_link(const oc_chat_amiga_config *asked, const oc_chat_amiga_config *now)
{
    return strcmp(asked->host, now->host) == 0 && asked->port == now->port &&
        (asked->secure != 0) == (now->secure != 0) &&
        strcmp(asked->tls_fingerprint, now->tls_fingerprint) == 0 &&
        strcmp(asked->gateway_id, now->gateway_id) == 0 &&
        strcmp(asked->identity_path, now->identity_path) == 0 &&
        strcmp(asked->credential_path, now->credential_path) == 0 &&
        strcmp(asked->token_path, now->token_path) == 0;
}

oc_sa_confirmed oc_sa_confirm_archive(int same_link, oc_sa_gate gate,
    const oc_session_roster *roster, const oc_chat_outbox *outbox,
    const oc_session_archive_target *asked, oc_session_archive_target *fresh,
    oc_session_archive_verdict *verdict)
{
    oc_session_archive_verdict now;
    memset(fresh, 0, sizeof(*fresh));
    *verdict = OC_SESSION_ARCHIVE_OK;
    /* Another server or pairing: nothing from this roster is trusted. */
    if (!same_link) return OC_SA_CONFIRMED_CHANGED;
    if (gate != OC_SA_GO) return OC_SA_CONFIRMED_GATE;
    now = oc_sa_prepare(roster, asked->key, 1, outbox, fresh);
    *verdict = now;
    if (now != OC_SESSION_ARCHIVE_OK) return OC_SA_CONFIRMED_REFUSED;
    if (strcmp(fresh->session_id, asked->session_id) != 0 ||
            strcmp(fresh->lifecycle, asked->lifecycle) != 0) {
        memset(fresh, 0, sizeof(*fresh));
        return OC_SA_CONFIRMED_CHANGED;
    }
    return OC_SA_CONFIRMED_GO;
}

int oc_sa_asked_changed(const oc_session_archive_target *asked,
    const oc_chat_session_entry *rows, unsigned int count)
{
    unsigned int i;
    if (asked == NULL || rows == NULL || asked->key[0] == '\0') return 0;
    for (i = 0U; i < count; i++) {
        if (!oc_session_keys_equal(rows[i].key, asked->key)) continue;
        return strcmp(rows[i].session_id, asked->session_id) != 0 ||
            strcmp(rows[i].lifecycle, asked->lifecycle) != 0;
    }
    return 0;
}

int oc_sa_confirm_answer(long result)
{
    if (result == -2L) return -1;
    return result == 1L ? 1 : 0;
}

void oc_sa_patch_texts_of(int archive, oc_sa_patch_texts *texts)
{
    texts->started = archive ? MSG_ARCHIVING : MSG_RESTORING;
    texts->start_failed = archive ? MSG_ARCHIVE_START_FAILED : MSG_RESTORE_START_FAILED;
    texts->log = archive ? "ARCHIVE" : "RESTORE";
    texts->refused_log = archive ? "ARCHIVE_REFUSED" : "RESTORE_REFUSED";
    texts->declined_log = "ARCHIVE_DECLINED";
}

void oc_sa_plan_patch_result(int archive, oc_worker_outcome outcome, int reloaded,
    int target_open, int from_view, int shown_view, oc_sa_patch_result *result)
{
    memset(result, 0, sizeof(*result));
    if (outcome == OC_WORKER_OUTCOME_COMPLETED) {
        /* The open chat is archived: open the main chat afterwards. */
        result->open_main = archive && target_open;
        result->status = reloaded ? OC_SA_RESULT_TEXT : OC_SA_RESULT_LIST_MISSING;
        result->status_text = archive ? MSG_CHAT_ARCHIVED : MSG_CHAT_RESTORED;
        result->log = archive ? "ARCHIVED" : "RESTORED";
        return;
    }
    result->reload_view = from_view == shown_view;
    if (outcome == OC_WORKER_OUTCOME_CANCELLED) {
        result->status = OC_SA_RESULT_TEXT;
        result->status_text = archive ? MSG_ARCHIVE_CANCELLED_OPEN : MSG_RESTORE_CANCELLED_OPEN;
        result->log = "PATCH_CANCELLED";
    } else {
        result->status = OC_SA_RESULT_ERROR;
        result->status_text = archive ? MSG_ARCHIVE_FAILED : MSG_RESTORE_FAILED;
        result->log = "PATCH_FAILED";
    }
}

const char *oc_sa_create_log(const char *parent)
{
    return parent != NULL && parent[0] != '\0' ? parent : "(root)";
}

unsigned long oc_sa_context_entry(int view)
{
    return view == OC_SIDEBAR_ARCHIVE ? MSG_POPUP_RESTORE : MSG_POPUP_NEW_CHILD;
}

oc_sa_context_action oc_sa_context_choice(int view, int choice)
{
    if (choice != 0) return OC_SA_CONTEXT_CANCEL;
    return view == OC_SIDEBAR_ARCHIVE ? OC_SA_CONTEXT_RESTORE : OC_SA_CONTEXT_NEW_CHILD;
}

oc_sa_rename oc_sa_rename_label(const char *native, char *label, size_t capacity)
{
    char text[256];
    size_t start;
    size_t length;
    if (native == NULL) native = "";
    length = strlen(native);
    if (length >= sizeof(text)) length = sizeof(text) - 1U;
    memcpy(text, native, length);
    text[length] = '\0';
    start = 0U;
    while (text[start] == ' ' || text[start] == '\t') start++;
    length = strlen(text + start);
    while (length != 0U && (text[start + length - 1U] == ' ' ||
            text[start + length - 1U] == '\t'))
        length--;
    memmove(text, text + start, length);
    text[length] = '\0';
    if (text[0] == '\0') return OC_SA_RENAME_EMPTY;
    if (!oc_amiga_to_utf8(text, label, capacity, NULL)) return OC_SA_RENAME_TOO_LONG;
    return OC_SA_RENAME_OK;
}

unsigned long oc_sa_rename_text(oc_sa_rename result)
{
    if (result == OC_SA_RENAME_EMPTY) return MSG_TITLE_EMPTY;
    if (result == OC_SA_RENAME_TOO_LONG) return MSG_TITLE_TOO_LONG;
    return 0UL;
}

void oc_sa_search_text(const char *native, char *query, size_t query_capacity, char *copy,
    size_t copy_capacity)
{
    size_t length;
    if (copy_capacity != 0U) copy[0] = '\0';
    if (native == NULL || !oc_amiga_to_utf8(native, query, query_capacity, NULL)) {
        if (query_capacity != 0U) query[0] = '\0';
        return;
    }
    if (copy_capacity == 0U) return;
    length = strlen(native);
    if (length >= copy_capacity) length = copy_capacity - 1U;
    memcpy(copy, native, length);
    copy[length] = '\0';
}

/* --- The window's navigation state ---------------------------------------- */

static void nav_copy(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U || output == input) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memmove(output, input, length);
    output[length] = '\0';
}

static int nav_index(int view)
{
    return view == OC_SIDEBAR_ARCHIVE ? OC_SIDEBAR_ARCHIVE : OC_SIDEBAR_ACTIVE;
}

void oc_sa_nav_init(oc_sa_nav *nav)
{
    memset(nav, 0, sizeof(*nav));
    nav->view = OC_SIDEBAR_ACTIVE;
    nav->list_view = OC_SIDEBAR_ACTIVE;
}

const char *oc_sa_nav_query(const oc_sa_nav *nav, int view)
{
    return nav->query[nav_index(view)];
}

const char *oc_sa_nav_search_field(const oc_sa_nav *nav, int view)
{
    return nav->search_native[nav_index(view)];
}

void oc_sa_nav_search(oc_sa_nav *nav, const char *native)
{
    int index;
    index = nav_index(nav->view);
    oc_sa_search_text(native, nav->query[index], sizeof(nav->query[0]),
        nav->search_native[index], sizeof(nav->search_native[0]));
}

void oc_sa_nav_show(oc_sa_nav *nav, int view, int stale, oc_sa_view_plan *plan)
{
    oc_sa_plan_view(view, stale, plan);
    nav->view = view;
}

oc_sa_switch oc_sa_nav_switch(oc_sa_nav *nav, const char *key, const char *open_key,
    int need_identity, int busy)
{
    oc_sa_switch decision;
    decision = oc_sa_plan_switch(key, open_key, need_identity, busy);
    switch (decision) {
    case OC_SA_SWITCH_SAME:
    case OC_SA_SWITCH_OPEN:
        nav->pending_switch[0] = '\0';
        break;
    case OC_SA_SWITCH_LATER:
        nav_copy(nav->pending_switch, sizeof(nav->pending_switch), key);
        break;
    case OC_SA_SWITCH_RESELECT:
        break;
    }
    return decision;
}

int oc_sa_nav_switch_pending(const oc_sa_nav *nav)
{
    return nav->pending_switch[0] != '\0';
}

int oc_sa_nav_take_switch(oc_sa_nav *nav, char *key, size_t capacity)
{
    if (nav->pending_switch[0] == '\0') return 0;
    nav_copy(key, capacity, nav->pending_switch);
    nav->pending_switch[0] = '\0';
    return 1;
}

void oc_sa_nav_open_main_later(oc_sa_nav *nav, const oc_session_roster *roster)
{
    oc_sidebar_main_key(roster, nav->pending_switch, sizeof(nav->pending_switch));
}

oc_sa_gate oc_sa_nav_gate(const oc_sa_nav *nav, int need_identity, int busy)
{
    return oc_sa_mutation_gate(need_identity, busy, oc_sa_nav_switch_pending(nav));
}

int oc_sa_nav_begin_more(oc_sa_nav *nav, const oc_session_roster *roster, int busy,
    int need_identity)
{
    if (!oc_sa_can_load_more(roster, busy, need_identity)) return 0;
    nav->sessions_more = 1;
    nav->sessions_more_offset = roster->next;
    nav->list_view = nav->view;
    return 1;
}

int oc_sa_nav_begin_view_load(oc_sa_nav *nav, int busy, int need_identity)
{
    if (busy || need_identity) {
        nav->want_view_load = 1;
        return 0;
    }
    nav->want_view_load = 0;
    nav->sessions_more = 0;
    nav->list_view = nav->view;
    return 1;
}

int oc_sa_nav_view_load_wanted(const oc_sa_nav *nav)
{
    return nav->want_view_load;
}

void oc_sa_nav_job(oc_sa_nav *nav, int sessions_job, unsigned long *offset, int *archived)
{
    /* Only the "Weitere laden" row asks for a later page; every other
     * roster refresh is the first page. */
    if (!sessions_job) nav->sessions_more = 0;
    *offset = nav->sessions_more ? nav->sessions_more_offset : 0UL;
    /* Only a SESSIONS job asks for the archived list; every other list
     * (navigate, create, rename, after archive) is chosen by the worker. */
    *archived = sessions_job && nav->list_view == OC_SIDEBAR_ARCHIVE;
}

void oc_sa_nav_more_done(oc_sa_nav *nav)
{
    nav->sessions_more = 0;
}

int oc_sa_nav_loading_more(const oc_sa_nav *nav)
{
    return nav->sessions_more;
}

void oc_sa_nav_page_merged(oc_sa_nav *nav, int list_view, unsigned int *auto_more,
    int can_load_more)
{
    if (list_view != OC_SIDEBAR_ACTIVE || auto_more == NULL) return;
    if (*auto_more != 0U && can_load_more) {
        (*auto_more)--;
        nav->want_more = 1;
    }
}

void oc_sa_nav_want_more(oc_sa_nav *nav, int wanted)
{
    nav->want_more = wanted != 0;
}

int oc_sa_nav_take_more(oc_sa_nav *nav)
{
    if (!nav->want_more || nav->view != OC_SIDEBAR_ACTIVE) return 0;
    nav->want_more = 0;
    return 1;
}

void oc_sa_nav_lists_forgotten(oc_sa_nav *nav, int archive_dropped)
{
    if (archive_dropped && nav->view == OC_SIDEBAR_ARCHIVE) nav->want_view_load = 1;
}

void oc_sa_nav_patch_begin(oc_sa_nav *nav, const oc_session_archive_target *target)
{
    nav->archive_target = *target;
}

const oc_session_archive_target *oc_sa_nav_patch_target(const oc_sa_nav *nav)
{
    return &nav->archive_target;
}

void oc_sa_nav_patch_done(oc_sa_nav *nav, oc_sidebar_lists *lists, oc_worker_outcome outcome,
    int reloaded, const char *open_key, oc_sa_patch_result *result)
{
    const oc_session_archive_target *target;
    int from;
    target = &nav->archive_target;
    /* Only a confirmed patch leaves its list; the other list gained the
     * chat, and a list that could not be read again is reloaded later. */
    from = oc_sidebar_patched(lists, target->key, target->archive,
        outcome == OC_WORKER_OUTCOME_COMPLETED, reloaded);
    oc_sa_plan_patch_result(target->archive, outcome, reloaded != 0,
        oc_session_keys_equal(target->key, open_key), from, nav->view, result);
    if (result->open_main) oc_sa_nav_open_main_later(nav, &lists->active);
    if (result->reload_view) nav->want_view_load = 1;
}

int oc_sa_nav_archive_changed(oc_sa_nav *nav, oc_sidebar_lists *lists)
{
    lists->stale[OC_SIDEBAR_ACTIVE] = 1;
    if (nav->view != OC_SIDEBAR_ACTIVE) return 0;
    nav->want_view_load = 1;
    return 1;
}

void oc_sa_nav_trap(oc_sa_nav *nav, int trapped)
{
    nav->rmb_trapped = trapped != 0;
}

void oc_sa_nav_context_press(oc_sa_nav *nav, int x, int y)
{
    nav->context_pending = 1;
    nav->context_x = x;
    nav->context_y = y;
}

int oc_sa_nav_take_context(oc_sa_nav *nav, int *x, int *y)
{
    if (!nav->context_pending) return 0;
    nav->context_pending = 0;
    *x = nav->context_x;
    *y = nav->context_y;
    return 1;
}

void oc_sa_nav_window_reopened(oc_sa_nav *nav)
{
    nav->rmb_trapped = 0;
    nav->context_pending = 0;
}
