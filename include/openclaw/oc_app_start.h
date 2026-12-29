#ifndef OPENCLAW_OC_APP_START_H
#define OPENCLAW_OC_APP_START_H

#include <stddef.h>

/*
 * Platform-free decisions of the chat window's start, event loop and exit
 * (src/openclaw_app.c). Nothing here touches the system: the window passes
 * in what it knows and carries out the result, so the rules are unit
 * tested on the host (tests/test_app_start.c).
 */

/* What the window does once it is open. */
typedef enum oc_app_start_action {
    /* Nothing yet: the identity is still being created. */
    OC_APP_START_WAIT = 0,
    /* First start without a Gateway address: explain and lead to the
     * Verbindung (connection) settings page; no connection attempt. */
    OC_APP_START_NO_GATEWAY = 1,
    /* NEWTHREAD argument: create an independent root chat. */
    OC_APP_START_NEW_THREAD = 2,
    /* MESSAGE= argument: put it into the composer and send it. */
    OC_APP_START_AUTO_MESSAGE = 3,
    /* Roster plus the current conversation (OC_CHAT_AMIGA_JOB_NAVIGATE). */
    OC_APP_START_NAVIGATE = 4,
    /* Roster only (OC_CHAT_AMIGA_JOB_SESSIONS): HISTORY=0 and no restored
     * chat to check. */
    OC_APP_START_SESSIONS = 5
} oc_app_start_action;

typedef struct oc_app_start_input {
    int gateway_missing;
    int need_identity;
    int auto_new_thread;
    int has_auto_message;
    int check_restored_chat;
    /* An AUTOPREFS[=page] argument already opened the settings. */
    int auto_prefs;
    /* Configured messages per history page; 0 means "skip on start". */
    unsigned int history_limit;
    /* The window's default page size, used whenever history_limit is 0. */
    unsigned int default_history;
} oc_app_start_input;

typedef struct oc_app_start_plan {
    oc_app_start_action action;
    /* History page size for every job of this run (never 0). */
    unsigned int history_limit;
    /* OC_APP_START_NO_GATEWAY only. */
    int show_no_gateway_status;
    int open_connection_prefs;
} oc_app_start_plan;

void oc_app_start_decide(const oc_app_start_input *input, oc_app_start_plan *plan);

/* The Project and Edit menus (app_menu in openclaw_app.c). */
typedef enum oc_app_menu_action {
    OC_APP_MENU_NONE = 0,
    OC_APP_MENU_SETTINGS = 1,
    OC_APP_MENU_ABOUT = 2,
    OC_APP_MENU_QUIT = 3,
    OC_APP_MENU_COPY = 4,
    OC_APP_MENU_PASTE = 5,
    /* Project > Screenshot options (0.9.37). */
    OC_APP_MENU_SHOT_OPTIONS = 6,
    /* Project > Check for updates, Update options (0.9.38). */
    OC_APP_MENU_UPDATE_CHECK = 7,
    OC_APP_MENU_UPDATE_OPTIONS = 8,
    /* Project > Gateway terminal ... (1.0.17). */
    OC_APP_MENU_TERMINAL = 9,
    /* Edit > Unsent message to input (#122): what Abbrechen did up to
     * 1.0.23 for a held message. */
    OC_APP_MENU_UNSENT_TO_INPUT = 10
} oc_app_menu_action;

/* menu/item are MENUNUM()/ITEMNUM() of one selection. */
oc_app_menu_action oc_app_menu_pick(unsigned int menu, unsigned int item);

/* Start screen choice: a SCREEN= argument (1 = Workbench, 2 = own screen)
 * overrides Companion.prefs; 0 means no argument. */
int oc_app_want_own_screen(int screen_override, int settings_screen_custom);

typedef struct oc_app_window_box {
    long left;
    long top;
    unsigned long width;
    unsigned long height;
} oc_app_window_box;

/* Whether the exit stores the window box: only when remembering is on, a
 * window is open on the Workbench (never the own screen's full-screen
 * window), a settings file exists, and the box changed. */
int oc_app_window_box_save(int remember_window, int window_open, int own_screen,
    int settings_found, const oc_app_window_box *saved, const oc_app_window_box *current);

/* Appends suffix to the NUL-terminated path in a buffer of capacity bytes,
 * truncating the suffix to what fits. */
void oc_app_path_append(char *path, size_t capacity, const char *suffix);

#endif
