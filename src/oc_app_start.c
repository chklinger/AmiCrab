#include "openclaw/oc_app_start.h"

#include <string.h>

void oc_app_start_decide(const oc_app_start_input *input, oc_app_start_plan *plan)
{
    plan->history_limit = input->history_limit != 0U ? input->history_limit
        : input->default_history;
    plan->show_no_gateway_status = 0;
    plan->open_connection_prefs = 0;
    if (input->gateway_missing) {
        plan->action = OC_APP_START_NO_GATEWAY;
        plan->show_no_gateway_status = !input->need_identity;
        plan->open_connection_prefs = !input->auto_prefs;
    } else if (input->auto_new_thread && !input->need_identity) {
        plan->action = OC_APP_START_NEW_THREAD;
    } else if (input->has_auto_message) {
        plan->action = OC_APP_START_AUTO_MESSAGE;
    } else if (!input->need_identity) {
        plan->action = (input->history_limit != 0U || input->check_restored_chat)
            ? OC_APP_START_NAVIGATE : OC_APP_START_SESSIONS;
    } else {
        plan->action = OC_APP_START_WAIT;
    }
}

oc_app_menu_action oc_app_menu_pick(unsigned int menu, unsigned int item)
{
    if (menu == 0U) {
        if (item == 0U) return OC_APP_MENU_SETTINGS;
        if (item == 1U) return OC_APP_MENU_SHOT_OPTIONS;
        /* 1.0.17: the Gateway terminal after the Screenshot options. */
        if (item == 2U) return OC_APP_MENU_TERMINAL;
        /* 0.9.38: the two update items before About; Quit stays last. */
        if (item == 3U) return OC_APP_MENU_UPDATE_CHECK;
        if (item == 4U) return OC_APP_MENU_UPDATE_OPTIONS;
        if (item == 5U) return OC_APP_MENU_ABOUT;
        if (item == 7U) return OC_APP_MENU_QUIT;
    } else if (menu == 1U) {
        if (item == 0U) return OC_APP_MENU_COPY;
        if (item == 1U) return OC_APP_MENU_PASTE;
        /* #122: after Paste. */
        if (item == 2U) return OC_APP_MENU_UNSENT_TO_INPUT;
    }
    return OC_APP_MENU_NONE;
}

int oc_app_want_own_screen(int screen_override, int settings_screen_custom)
{
    if (screen_override != 0) return screen_override == 2;
    return settings_screen_custom != 0;
}

int oc_app_window_box_save(int remember_window, int window_open, int own_screen,
    int settings_found, const oc_app_window_box *saved, const oc_app_window_box *current)
{
    if (!remember_window || !window_open || own_screen || !settings_found) return 0;
    return current->left != saved->left || current->top != saved->top ||
        current->width != saved->width || current->height != saved->height;
}

void oc_app_path_append(char *path, size_t capacity, const char *suffix)
{
    size_t length;
    if (capacity == 0U) return;
    length = strlen(path);
    if (length + 1U >= capacity) return;
    strncat(path, suffix, capacity - length - 1U);
}
