#ifndef OPENCLAW_OC_PREFS_AMIGA_H
#define OPENCLAW_OC_PREFS_AMIGA_H

#include <exec/lists.h>
#include <intuition/classusr.h>
#include <intuition/screens.h>
#include <utility/hooks.h>

#include "openclaw/oc_config.h"

/*
 * The native Settings window: a second nonblocking ReAction window in the
 * application's event loop, organized like the macOS Companion settings but
 * only with pages that mean something on the Amiga (Connection, Gateways,
 * Amiga, Chat, Display, About). It edits a copy of the model; the window
 * owner applies and persists it on Use/Save and discards it on Cancel. All
 * gadget text is Amiga charset (locale catalog or built-in English); the
 * model is ASCII. The About page opens the installed guide and credits in
 * MultiView by itself.
 */

#define OC_PREFS_PAGE_CONNECTION 0U
#define OC_PREFS_PAGE_GATEWAYS 1U
#define OC_PREFS_PAGE_NODE 2U
#define OC_PREFS_PAGE_CHAT 3U
#define OC_PREFS_PAGE_APPEARANCE 4U
#define OC_PREFS_PAGE_INFO 5U
#define OC_PREFS_PAGES 6U

#define OC_PREFS_TOKEN_CAPACITY 193U
#define OC_PREFS_STATUS_CAPACITY 160U
/* Screen pens offered by the transcript colour palettes. */
#define OC_PREFS_PALETTE_MAX 16U

typedef enum oc_prefs_action {
    OC_PREFS_ACTION_NONE = 0,
    /* Close gadget or Abbrechen: the edited copy is discarded. */
    OC_PREFS_ACTION_CANCEL = 1,
    /* Validated: apply and write ENV: only. */
    OC_PREFS_ACTION_USE = 2,
    /* Validated: apply and write ENV: and ENVARC:. */
    OC_PREFS_ACTION_SAVE = 3,
    /* Reachability test of the edited active gateway. */
    OC_PREFS_ACTION_TEST = 4,
    /* Confirmed twice: forget the active gateway's pairing. */
    OC_PREFS_ACTION_REPAIR = 5
} oc_prefs_action;

enum {
    OC_PREFS_GID_TABS = 1,
    OC_PREFS_GID_CON_HOST,
    OC_PREFS_GID_CON_PORT,
    OC_PREFS_GID_CON_TLS,
    OC_PREFS_GID_CON_TLS_FINGERPRINT,
    OC_PREFS_GID_CON_TOKEN,
    OC_PREFS_GID_CON_PAIR,
    OC_PREFS_GID_CON_TEST,
    OC_PREFS_GID_CON_REPAIR,
    OC_PREFS_GID_GW_LIST,
    OC_PREFS_GID_GW_NAME,
    OC_PREFS_GID_GW_HOST,
    OC_PREFS_GID_GW_PORT,
    OC_PREFS_GID_GW_TLS,
    OC_PREFS_GID_GW_TLS_FINGERPRINT,
    OC_PREFS_GID_GW_ADD,
    OC_PREFS_GID_GW_REMOVE,
    OC_PREFS_GID_GW_DEFAULT,
    OC_PREFS_GID_NODE_TRUSTED,
    OC_PREFS_GID_CHAT_SESSION,
    OC_PREFS_GID_CHAT_HISTORY,
    OC_PREFS_GID_CHAT_LIVE,
    OC_PREFS_GID_CHAT_REMEMBER,
    OC_PREFS_GID_USER_COLOR,
    OC_PREFS_GID_USER_SYSTEM,
    OC_PREFS_GID_USER_BOLD,
    OC_PREFS_GID_USER_ITALIC,
    OC_PREFS_GID_ASSISTANT_COLOR,
    OC_PREFS_GID_ASSISTANT_SYSTEM,
    OC_PREFS_GID_ASSISTANT_BOLD,
    OC_PREFS_GID_ASSISTANT_ITALIC,
    OC_PREFS_GID_SAVE,
    OC_PREFS_GID_USE,
    OC_PREFS_GID_CANCEL,
    OC_PREFS_GID_STATUS,
    OC_PREFS_GID_DEVICE_NAME,
    /* Chat page: start screen (applies at the next start). */
    OC_PREFS_GID_SCREEN_CUSTOM,
    OC_PREFS_GID_SCREEN_MODE,
    OC_PREFS_GID_SCREEN_INFO,
    OC_PREFS_GID_SCREEN_NOTE,
    /* About page: program icon and the two document actions. */
    OC_PREFS_GID_ABOUT_ICON,
    OC_PREFS_GID_ABOUT_GUIDE,
    OC_PREFS_GID_ABOUT_CREDITS,
    OC_PREFS_GID_LAST
};

typedef struct oc_prefs_window {
    Object *window_object;
    struct Window *window;
    struct Gadget *gadgets[OC_PREFS_GID_LAST];
    struct List tabs;
    struct List profile_nodes;
    /* The copy being edited; valid after USE/SAVE actions. */
    oc_app_config edited;
    /* Stable gadget storage (amigaos-reaction-gui step 3). */
    char host_text[OC_CONFIG_HOST_CAPACITY];
    char tls_fingerprint_text[OC_TLS_FINGERPRINT_CAPACITY];
    char name_text[OC_CONFIG_NAME_CAPACITY];
    char gw_host_text[OC_CONFIG_HOST_CAPACITY];
    char gw_tls_fingerprint_text[OC_TLS_FINGERPRINT_CAPACITY];
    char session_text[OC_CONFIG_SESSION_CAPACITY];
    char device_name_text[OC_DEVICE_NAME_CAPACITY];
    char token_text[OC_PREFS_TOKEN_CAPACITY];
    /* Row titles the listbrowser nodes point into. */
    char profile_text[OC_CONFIG_PROFILES_MAX][OC_CONFIG_NAME_CAPACITY + 32U];
    char pair_text[80];
    /* About page: title, version, tagline, author/licence lines. */
    char about_text[4][256];
    /* Amiga page: what OpenClawNode.prefs says about EXEC=. */
    char exec_text[96];
    void *about_icon;
    struct Hook about_icon_hook;
    struct DrawInfo *draw_info;
    long about_title_pen;
    long about_text_pen;
    short about_icon_width;
    short about_icon_height;
    int about_icon_v44;
    char status[2][OC_PREFS_STATUS_CAPACITY];
    int status_index;
    /* TRUSTED checkbox: loaded state and whether a prefs file existed. */
    int exec_trusted;
    int exec_known;
    int exec_loaded_trusted;
    unsigned int shown_page;
    unsigned int selected_profile;
    /* First Neu-koppeln click arms; the second within this window confirms. */
    int repair_armed;
    /* The screen the window opened on (Workbench or the chat's own) and
     * whether it is the private one (WA_CustomScreen, not WA_PubScreen). */
    struct Screen *screen;
    int custom_screen;
    /* Stable GA_Text of the mode summary and the start-screen note. */
    char screen_text[96];
    char screen_note[OC_SCREEN_MESSAGE_CAPACITY];
    /* The offered screen pens and their colours when the window opened. */
    unsigned long palette_rgb[OC_PREFS_PALETTE_MAX];
    unsigned int palette_count;
    /* Proof hook: state lines and a .geo geometry file beside it. */
    char log_path[512];
    void *log_file;
} oc_prefs_window;

/*
 * Opens the window on screen with a copy of current. custom_screen is 1
 * when screen is the chat's own private screen (the window, menus and the
 * ASL ScreenMode requester then stay on it). screen_note, when not empty,
 * says why the last start fell back to the Workbench. exec_mode is "SAFE",
 * "TRUSTED", or NULL (no OpenClawNode.prefs found); pair_state is a short
 * native-charset pairing summary. Returns 1 on success.
 */
int oc_prefs_open(
    oc_prefs_window *prefs,
    struct Screen *screen,
    int custom_screen,
    const char *screen_note,
    const oc_app_config *current,
    const char *exec_mode,
    const char *pair_state,
    unsigned int start_page,
    const char *log_path);

/* Safe when never opened; the window can be opened again afterwards. */
void oc_prefs_close(oc_prefs_window *prefs);

unsigned long oc_prefs_sigmask(oc_prefs_window *prefs);

/*
 * Drains the window's input. USE/SAVE are returned only after the edited
 * copy validated; invalid input stays in the window with a status text.
 */
oc_prefs_action oc_prefs_handle(oc_prefs_window *prefs);

void oc_prefs_status(oc_prefs_window *prefs, const char *text);
void oc_prefs_set_pair_state(oc_prefs_window *prefs, const char *text);

/* TRUSTED checkbox state and whether it differs from the loaded value. */
int oc_prefs_exec_trusted(const oc_prefs_window *prefs);
int oc_prefs_exec_changed(const oc_prefs_window *prefs);

/*
 * The screen pens the colour palettes offer (2^depth, at most
 * OC_PREFS_PALETTE_MAX) as 0xRRGGBB; returns their count. The transcript
 * draws a stored colour with the nearest of exactly these pens.
 */
unsigned int oc_prefs_screen_palette(struct Screen *screen, unsigned long *rgb,
    unsigned int capacity);

/* Copies and clears a typed bootstrap token; 1 when one was entered. */
int oc_prefs_take_token(oc_prefs_window *prefs, char *output, size_t capacity);

#endif
