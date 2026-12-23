#include <stdio.h>
#include <string.h>

#include <graphics/displayinfo.h>
#include <graphics/modeid.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <libraries/asl.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>

#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/clicktab.h>
#include <gadgets/palette.h>
#include <gadgets/integer.h>
#include <gadgets/layout.h>
#include <gadgets/listbrowser.h>
#include <gadgets/string.h>
#include <gadgets/space.h>
#include <images/label.h>
#include <workbench/icon.h>
#include <workbench/workbench.h>
#include <dos/dostags.h>

#include <proto/asl.h>
#include <proto/button.h>
#include <proto/checkbox.h>
#include <proto/clicktab.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/palette.h>
#include <proto/integer.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/space.h>
#include <proto/string.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_prefs_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_text_amiga.h"
#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_version.h"

/* Installed help and notices (PROGDIR: is the program drawer). */
#define PREFS_GUIDE_NAME "AmiCrab.guide"
#define PREFS_CREDITS_PATH "PROGDIR:Credits.txt"
#define PREFS_VIEWER "SYS:Utilities/MultiView"

/* Opened only while the ScreenMode requester is shown. */
struct Library *AslBase = NULL;

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

unsigned int oc_prefs_screen_palette(struct Screen *screen, unsigned long *rgb,
    unsigned int capacity)
{
    unsigned int count;
    unsigned int pen;
    ULONG depth;
    if (screen == NULL || capacity == 0U) return 0U;
    depth = GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
    count = oc_palette_offer_count((unsigned int)depth);
    if (count > capacity) count = capacity;
    for (pen = 0U; pen < count; pen++) {
        ULONG components[3];
        GetRGB32(screen->ViewPort.ColorMap, (ULONG)pen, 1UL, components);
        rgb[pen] = ((components[0] >> 24) << 16) | ((components[1] >> 24) << 8) |
            (components[2] >> 24);
    }
    return count;
}

/* Palette position shown for a stored colour: its nearest screen pen. */
static ULONG palette_index(const oc_prefs_window *prefs, unsigned long rgb)
{
    if (prefs->palette_count == 0U) return 0UL;
    return (ULONG)oc_palette_nearest(prefs->palette_rgb, prefs->palette_count, rgb);
}

static unsigned long palette_value(oc_prefs_window *prefs, unsigned int id,
    unsigned long fallback)
{
    ULONG index;
    index = 0UL;
    if (prefs->palette_count == 0U) return fallback;
    GetAttr(PALETTE_Colour, (Object *)prefs->gadgets[id], &index);
    if (index >= prefs->palette_count) return fallback;
    return prefs->palette_rgb[index];
}

static void append_number(char *output, size_t capacity, unsigned long value)
{
    char digits[12];
    unsigned int used;
    size_t length;
    length = strlen(output);
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    while (used != 0U && length + 1U < capacity) output[length++] = digits[--used];
    output[length] = '\0';
}

static void log_line(oc_prefs_window *prefs, const char *line)
{
    FILE *file;
    if (prefs->log_path[0] == '\0') return;
    if (prefs->log_file == NULL) prefs->log_file = fopen(prefs->log_path, "wb");
    file = (FILE *)prefs->log_file;
    if (file == NULL) return;
    fputs(line, file);
    fputc('\n', file);
    fflush(file);
}

/* One summary line of the edited model, for the proof checker. */
static void log_state(oc_prefs_window *prefs, const char *reason)
{
    char line[480];
    char mode[OC_SCREEN_MODE_TEXT_CAPACITY];
    const oc_config_profile *active;
    if (prefs->log_path[0] == '\0') return;
    active = &prefs->edited.profiles[prefs->edited.active];
    copy_text(line, sizeof(line), reason);
    strncat(line, " profiles=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), (unsigned long)prefs->edited.profile_count);
    strncat(line, " active=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), (unsigned long)prefs->edited.active + 1UL);
    strncat(line, " host=", sizeof(line) - strlen(line) - 1U);
    strncat(line, active->host, sizeof(line) - strlen(line) - 1U);
    strncat(line, " port=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), (unsigned long)active->port);
    strncat(line, " tls=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), active->tls ? 1UL : 0UL);
    strncat(line, " session=", sizeof(line) - strlen(line) - 1U);
    strncat(line, prefs->edited.session_key, sizeof(line) - strlen(line) - 1U);
    strncat(line, " history=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), (unsigned long)prefs->edited.history_limit);
    strncat(line, " live=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), prefs->edited.live_updates ? 1UL : 0UL);
    strncat(line, " rememberwin=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), prefs->edited.remember_window ? 1UL : 0UL);
    strncat(line, " trusted=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), prefs->exec_trusted ? 1UL : 0UL);
    strncat(line, " screen=", sizeof(line) - strlen(line) - 1U);
    strncat(line, oc_screen_kind_text(prefs->edited.screen_custom),
        sizeof(line) - strlen(line) - 1U);
    if (!oc_screen_mode_format(&prefs->edited.screen_mode, mode, sizeof(mode)))
        copy_text(mode, sizeof(mode), "none");
    strncat(line, " mode=", sizeof(line) - strlen(line) - 1U);
    strncat(line, mode, sizeof(line) - strlen(line) - 1U);
    log_line(prefs, line);
}

static void write_gadget_box(FILE *file, oc_prefs_window *prefs, const char *name,
    unsigned int id)
{
    const struct Gadget *gadget;
    gadget = prefs->gadgets[id];
    if (gadget == NULL) return;
    fprintf(file, "%s %d %d %d %d\n", name,
        prefs->window->LeftEdge + gadget->LeftEdge,
        prefs->window->TopEdge + gadget->TopEdge, gadget->Width, gadget->Height);
}

/*
 * Proof hook: the screen boxes an input.device proof clicks (layout children
 * are not on the window's gadget list). Replaced by rename so a reader never
 * sees it half written.
 */
static void write_geometry(oc_prefs_window *prefs)
{
    FILE *file;
    char geometry[520];
    char temporary[524];
    if (prefs->log_path[0] == '\0' || prefs->window == NULL) return;
    copy_text(geometry, sizeof(geometry) - 4U, prefs->log_path);
    strcat(geometry, ".geo");
    copy_text(temporary, sizeof(temporary) - 8U, prefs->log_path);
    strcat(temporary, ".gtmp");
    file = fopen(temporary, "wb");
    if (file == NULL) return;
    fprintf(file, "window %d %d %d %d page %u\n", prefs->window->LeftEdge,
        prefs->window->TopEdge, prefs->window->Width, prefs->window->Height,
        prefs->shown_page);
    /* Which screen the window is on: the proof compares it with the chat's. */
    fprintf(file, "screen %d %d %d custom %d\n", prefs->window->WScreen->Width,
        prefs->window->WScreen->Height,
        (int)GetBitMapAttr(prefs->window->WScreen->RastPort.BitMap, BMA_DEPTH),
        prefs->window->WScreen == prefs->screen && prefs->custom_screen ? 1 : 0);
    write_gadget_box(file, prefs, "tabs", OC_PREFS_GID_TABS);
    write_gadget_box(file, prefs, "host", OC_PREFS_GID_CON_HOST);
    write_gadget_box(file, prefs, "port", OC_PREFS_GID_CON_PORT);
    write_gadget_box(file, prefs, "tls", OC_PREFS_GID_CON_TLS);
    write_gadget_box(file, prefs, "tlsfingerprint", OC_PREFS_GID_CON_TLS_FINGERPRINT);
    write_gadget_box(file, prefs, "token", OC_PREFS_GID_CON_TOKEN);
    write_gadget_box(file, prefs, "test", OC_PREFS_GID_CON_TEST);
    write_gadget_box(file, prefs, "repair", OC_PREFS_GID_CON_REPAIR);
    write_gadget_box(file, prefs, "gwlist", OC_PREFS_GID_GW_LIST);
    write_gadget_box(file, prefs, "gwname", OC_PREFS_GID_GW_NAME);
    write_gadget_box(file, prefs, "gwhost", OC_PREFS_GID_GW_HOST);
    write_gadget_box(file, prefs, "gwport", OC_PREFS_GID_GW_PORT);
    write_gadget_box(file, prefs, "gwtls", OC_PREFS_GID_GW_TLS);
    write_gadget_box(file, prefs, "gwtlsfingerprint", OC_PREFS_GID_GW_TLS_FINGERPRINT);
    write_gadget_box(file, prefs, "gwadd", OC_PREFS_GID_GW_ADD);
    write_gadget_box(file, prefs, "gwremove", OC_PREFS_GID_GW_REMOVE);
    write_gadget_box(file, prefs, "gwdefault", OC_PREFS_GID_GW_DEFAULT);
    write_gadget_box(file, prefs, "devicename", OC_PREFS_GID_DEVICE_NAME);
    write_gadget_box(file, prefs, "trusted", OC_PREFS_GID_NODE_TRUSTED);
    write_gadget_box(file, prefs, "session", OC_PREFS_GID_CHAT_SESSION);
    write_gadget_box(file, prefs, "history", OC_PREFS_GID_CHAT_HISTORY);
    write_gadget_box(file, prefs, "live", OC_PREFS_GID_CHAT_LIVE);
    write_gadget_box(file, prefs, "rememberwin", OC_PREFS_GID_CHAT_REMEMBER);
    write_gadget_box(file, prefs, "screencustom", OC_PREFS_GID_SCREEN_CUSTOM);
    write_gadget_box(file, prefs, "screenmode", OC_PREFS_GID_SCREEN_MODE);
    write_gadget_box(file, prefs, "usercolor", OC_PREFS_GID_USER_COLOR);
    write_gadget_box(file, prefs, "usersystem", OC_PREFS_GID_USER_SYSTEM);
    write_gadget_box(file, prefs, "assistantcolor", OC_PREFS_GID_ASSISTANT_COLOR);
    write_gadget_box(file, prefs, "assistantsystem", OC_PREFS_GID_ASSISTANT_SYSTEM);
    write_gadget_box(file, prefs, "save", OC_PREFS_GID_SAVE);
    write_gadget_box(file, prefs, "use", OC_PREFS_GID_USE);
    write_gadget_box(file, prefs, "cancel", OC_PREFS_GID_CANCEL);
    write_gadget_box(file, prefs, "abouticon", OC_PREFS_GID_ABOUT_ICON);
    write_gadget_box(file, prefs, "aboutguide", OC_PREFS_GID_ABOUT_GUIDE);
    write_gadget_box(file, prefs, "aboutcredits", OC_PREFS_GID_ABOUT_CREDITS);
    write_gadget_box(file, prefs, "status", OC_PREFS_GID_STATUS);
    fclose(file);
    {
        /* A proof reading the old file holds it open for a few ticks. */
        int attempt;
        for (attempt = 0; attempt < 25; attempt++) {
            (void)DeleteFile((CONST_STRPTR)geometry);
            if (Rename((CONST_STRPTR)temporary, (CONST_STRPTR)geometry)) break;
            Delay(2UL);
        }
    }
}

void oc_prefs_status(oc_prefs_window *prefs, const char *text)
{
    char line[OC_PREFS_STATUS_CAPACITY + 8U];
    if (strcmp(prefs->status[prefs->status_index], text) == 0) return;
    prefs->status_index ^= 1;
    copy_text(prefs->status[prefs->status_index], sizeof(prefs->status[0]), text);
    if (prefs->window != NULL)
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_STATUS], prefs->window, NULL,
            GA_Text, prefs->status[prefs->status_index], TAG_END);
    copy_text(line, sizeof(line), "status ");
    strncat(line, text, sizeof(line) - strlen(line) - 1U);
    log_line(prefs, line);
}

void oc_prefs_set_pair_state(oc_prefs_window *prefs, const char *text)
{
    copy_text(prefs->pair_text, sizeof(prefs->pair_text), text);
    if (prefs->window != NULL)
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_PAIR], prefs->window, NULL,
            GA_Text, prefs->pair_text, TAG_END);
}

/* This clicktab revision frees nodes one by one. */
static void free_tab_nodes(struct List *tabs)
{
    struct Node *node;
    while ((node = RemHead(tabs)) != NULL) FreeClickTabNode(node);
}

int oc_prefs_exec_trusted(const oc_prefs_window *prefs)
{
    return prefs->exec_trusted;
}

int oc_prefs_exec_changed(const oc_prefs_window *prefs)
{
    return prefs->exec_trusted != prefs->exec_loaded_trusted || !prefs->exec_known;
}

int oc_prefs_take_token(oc_prefs_window *prefs, char *output, size_t capacity)
{
    size_t length;
    length = strlen(prefs->token_text);
    if (length == 0U) return 0;
    if (length >= capacity) {
        memset(prefs->token_text, 0, sizeof(prefs->token_text));
        return 0;
    }
    memcpy(output, prefs->token_text, length + 1U);
    memset(prefs->token_text, 0, sizeof(prefs->token_text));
    if (prefs->window != NULL)
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_TOKEN], prefs->window, NULL,
            STRINGA_TextVal, prefs->token_text, TAG_END);
    return 1;
}

/* Row text of a saved gateway; "*" marks the default. */
static void profile_row_text(oc_prefs_window *prefs, unsigned int slot)
{
    char *row;
    const oc_config_profile *profile;
    row = prefs->profile_text[slot];
    profile = &prefs->edited.profiles[slot];
    copy_text(row, sizeof(prefs->profile_text[0]),
        slot == prefs->edited.active ? "* " : "  ");
    strncat(row, profile->name, sizeof(prefs->profile_text[0]) - strlen(row) - 1U);
    strncat(row, profile->tls ? " (wss://" : " (ws://",
        sizeof(prefs->profile_text[0]) - strlen(row) - 1U);
    strncat(row, profile->host[0] != '\0' ? profile->host : "-",
        sizeof(prefs->profile_text[0]) - strlen(row) - 1U);
    strncat(row, ")", sizeof(prefs->profile_text[0]) - strlen(row) - 1U);
}

static void rebuild_profile_list(oc_prefs_window *prefs)
{
    unsigned int slot;
    struct Node *node;
    struct Node *selected;
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_LIST], prefs->window, NULL,
        LISTBROWSER_Labels, ~0UL, TAG_END);
    FreeListBrowserList(&prefs->profile_nodes);
    NewList(&prefs->profile_nodes);
    selected = NULL;
    for (slot = 0U; slot < prefs->edited.profile_count; slot++) {
        profile_row_text(prefs, slot);
        node = AllocListBrowserNode(1UL,
            LBNA_UserData, (ULONG)(slot + 1U),
            LBNA_Column, 0UL,
            LBNCA_Text, (ULONG)prefs->profile_text[slot],
            TAG_DONE);
        if (node == NULL) break;
        AddTail(&prefs->profile_nodes, node);
        if (slot == prefs->selected_profile) selected = node;
    }
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_LIST], prefs->window, NULL,
        LISTBROWSER_Labels, (ULONG)&prefs->profile_nodes,
        LISTBROWSER_SelectedNode, (ULONG)selected,
        TAG_END);
}

/* The mode summary with the installed mode's name, or why it is unusable. */
static void describe_screen_mode(oc_prefs_window *prefs)
{
    struct NameInfo name;
    const char *label;
    label = "";
    if (prefs->edited.screen_mode.set) {
        if (ModeNotAvailable((ULONG)prefs->edited.screen_mode.display_id) != 0UL)
            label = oc_text(MSG_PREFS_NOT_HERE);
        else if (GetDisplayInfoData(NULL, (UBYTE *)&name, (ULONG)sizeof(name), DTAG_NAME,
                (ULONG)prefs->edited.screen_mode.display_id) > 0UL)
            label = (const char *)name.Name;
    }
    oc_screen_mode_describe(&prefs->edited.screen_mode, label, prefs->screen_text,
        sizeof(prefs->screen_text));
}

static void show_screen_mode(oc_prefs_window *prefs)
{
    struct Gadget *gadget;
    describe_screen_mode(prefs);
    gadget = prefs->gadgets[OC_PREFS_GID_SCREEN_INFO];
    if (gadget == NULL || prefs->window == NULL) return;
    SetGadgetAttrs(gadget, prefs->window, NULL, GA_Text, prefs->screen_text, TAG_END);
    if (prefs->shown_page == OC_PREFS_PAGE_CHAT) RefreshGList(gadget, prefs->window, NULL, 1L);
}

/*
 * The native ASL ScreenMode requester on this window's screen: it lists the
 * modes actually installed (chipset and RTG monitor drivers), with width,
 * height and depth. Nothing is assumed about IDs; the monitor settings are
 * never touched. Cancel leaves the model unchanged.
 */
static void pick_screen_mode(oc_prefs_window *prefs)
{
    struct ScreenModeRequester *request;
    oc_screen_mode picked;
    BOOL accepted;
    ULONG initial_id;
    ULONG initial_width;
    ULONG initial_height;
    ULONG initial_depth;
    char line[96];
    if (prefs->window == NULL) return;
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38UL);
    if (AslBase == NULL) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_NO_ASL));
        log_line(prefs, "SCREENMODE_NOASL");
        return;
    }
    if (prefs->edited.screen_mode.set) {
        initial_id = (ULONG)prefs->edited.screen_mode.display_id;
        initial_width = (ULONG)prefs->edited.screen_mode.width;
        initial_height = (ULONG)prefs->edited.screen_mode.height;
        initial_depth = (ULONG)prefs->edited.screen_mode.depth;
    } else {
        /* Start from the screen the user is looking at. */
        initial_id = GetVPModeID(&prefs->window->WScreen->ViewPort);
        initial_width = (ULONG)prefs->window->WScreen->Width;
        initial_height = (ULONG)prefs->window->WScreen->Height;
        initial_depth = GetBitMapAttr(prefs->window->WScreen->RastPort.BitMap, BMA_DEPTH);
    }
    request = (struct ScreenModeRequester *)AllocAslRequestTags(ASL_ScreenModeRequest,
        /* Keep ASL independent of ReAction's window and its IDCMP port. */
        ASLSM_Screen, (ULONG)prefs->window->WScreen,
        ASLSM_PrivateIDCMP, TRUE,
        ASLSM_TitleText, (ULONG)oc_text(MSG_PREFS_ASL_TITLE),
        ASLSM_InitialDisplayID, initial_id,
        ASLSM_InitialDisplayWidth, initial_width,
        ASLSM_InitialDisplayHeight, initial_height,
        ASLSM_InitialDisplayDepth, initial_depth,
        ASLSM_DoWidth, TRUE,
        ASLSM_DoHeight, TRUE,
        ASLSM_DoDepth, TRUE,
        ASLSM_MinWidth, OC_SCREEN_MIN_WIDTH,
        ASLSM_MinHeight, OC_SCREEN_MIN_HEIGHT,
        ASLSM_MinDepth, OC_SCREEN_MIN_DEPTH,
        TAG_END);
    if (request == NULL) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_MEMORY));
        log_line(prefs, "SCREENMODE_NOREQUEST");
    } else {
        log_line(prefs, "SCREENMODE_REQUESTER");
        accepted = AslRequest(request, NULL);
        log_line(prefs, accepted ? "SCREENMODE_RETURN_OK" : "SCREENMODE_RETURN_NO");
        if (accepted) {
            oc_screen_mode_clear(&picked);
            picked.set = 1;
            picked.display_id = (unsigned long)request->sm_DisplayID;
            picked.width = (unsigned long)request->sm_DisplayWidth;
            picked.height = (unsigned long)request->sm_DisplayHeight;
            picked.depth = (unsigned int)request->sm_DisplayDepth;
            if (oc_screen_mode_plausible(&picked)) {
                prefs->edited.screen_mode = picked;
                show_screen_mode(prefs);
                oc_prefs_status(prefs, oc_text(MSG_PREFS_MODE_PICKED));
                copy_text(line, sizeof(line), "SCREENMODE_PICK ");
                if (oc_screen_mode_format(&picked, line + strlen(line),
                        sizeof(line) - strlen(line)))
                    log_line(prefs, line);
            } else {
                oc_prefs_status(prefs, oc_text(MSG_PREFS_MODE_TOO_SMALL));
                log_line(prefs, "SCREENMODE_REFUSED");
            }
        } else {
            /* Abbrechen (or no memory): the model stays as it was. */
            log_line(prefs, IoErr() == 0L ? "SCREENMODE_CANCEL" : "SCREENMODE_FAILED");
        }
        FreeAslRequest(request);
    }
    CloseLibrary(AslBase);
    AslBase = NULL;
    log_state(prefs, "screenmode");
}

/*
 * A checkbox inside a ReAction page does not redraw itself on OM_SET, so a
 * changed state stayed invisible until the page was laid out again and the
 * window could show an AmiSSL box as empty while the model said wss://.
 * Only the visible page is redrawn; hidden pages render when shown.
 */
static void set_checkbox(oc_prefs_window *prefs, unsigned int page,
    unsigned int id, int value)
{
    struct Gadget *gadget;
    gadget = (struct Gadget *)prefs->gadgets[id];
    if (gadget == NULL || prefs->window == NULL) return;
    SetGadgetAttrs(gadget, prefs->window, NULL,
        GA_Selected, (ULONG)(value != 0), TAG_END);
    if (page == prefs->shown_page) RefreshGList(gadget, prefs->window, NULL, 1L);
}

/* Model to gadgets of one page (stable buffers, then gadget attributes). */
static void refresh_page(oc_prefs_window *prefs, unsigned int page)
{
    if (page == OC_PREFS_PAGE_CONNECTION) {
        const oc_config_profile *active;
        active = &prefs->edited.profiles[prefs->edited.active];
        copy_text(prefs->host_text, sizeof(prefs->host_text), active->host);
        copy_text(prefs->tls_fingerprint_text, sizeof(prefs->tls_fingerprint_text),
            active->tls_fingerprint);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_HOST], prefs->window, NULL,
            STRINGA_TextVal, prefs->host_text, TAG_END);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_PORT], prefs->window, NULL,
            INTEGER_Number, active->port, TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_CON_TLS, active->tls);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_TLS_FINGERPRINT], prefs->window, NULL,
            STRINGA_TextVal, prefs->tls_fingerprint_text, TAG_END);
    } else if (page == OC_PREFS_PAGE_GATEWAYS) {
        const oc_config_profile *profile;
        if (prefs->selected_profile >= prefs->edited.profile_count)
            prefs->selected_profile = 0U;
        profile = &prefs->edited.profiles[prefs->selected_profile];
        copy_text(prefs->name_text, sizeof(prefs->name_text), profile->name);
        copy_text(prefs->gw_host_text, sizeof(prefs->gw_host_text), profile->host);
        copy_text(prefs->gw_tls_fingerprint_text,
            sizeof(prefs->gw_tls_fingerprint_text), profile->tls_fingerprint);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_NAME], prefs->window, NULL,
            STRINGA_TextVal, prefs->name_text, TAG_END);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_HOST], prefs->window, NULL,
            STRINGA_TextVal, prefs->gw_host_text, TAG_END);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_PORT], prefs->window, NULL,
            INTEGER_Number, profile->port, TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_GW_TLS, profile->tls);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_TLS_FINGERPRINT], prefs->window, NULL,
            STRINGA_TextVal, prefs->gw_tls_fingerprint_text, TAG_END);
        rebuild_profile_list(prefs);
    } else if (page == OC_PREFS_PAGE_NODE) {
        copy_text(prefs->device_name_text, sizeof(prefs->device_name_text),
            prefs->edited.device_name);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_DEVICE_NAME], prefs->window, NULL,
            STRINGA_TextVal, prefs->device_name_text, TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_NODE_TRUSTED, prefs->exec_trusted);
    } else if (page == OC_PREFS_PAGE_CHAT) {
        copy_text(prefs->session_text, sizeof(prefs->session_text),
            prefs->edited.session_key);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_SESSION], prefs->window, NULL,
            STRINGA_TextVal, prefs->session_text, TAG_END);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_HISTORY], prefs->window, NULL,
            INTEGER_Number, prefs->edited.history_limit, TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_CHAT_LIVE, prefs->edited.live_updates);
        set_checkbox(prefs, page, OC_PREFS_GID_CHAT_REMEMBER, prefs->edited.remember_window);
        set_checkbox(prefs, page, OC_PREFS_GID_SCREEN_CUSTOM, prefs->edited.screen_custom);
        show_screen_mode(prefs);
    } else if (page == OC_PREFS_PAGE_APPEARANCE) {
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_USER_COLOR], prefs->window, NULL,
            PALETTE_Colour, palette_index(prefs, prefs->edited.user_rgb), TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_USER_SYSTEM, prefs->edited.user_system_color);
        set_checkbox(prefs, page, OC_PREFS_GID_USER_BOLD, prefs->edited.user_bold);
        set_checkbox(prefs, page, OC_PREFS_GID_USER_ITALIC, prefs->edited.user_italic);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_ASSISTANT_COLOR], prefs->window, NULL,
            PALETTE_Colour, palette_index(prefs, prefs->edited.assistant_rgb), TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_ASSISTANT_SYSTEM, prefs->edited.assistant_system_color);
        set_checkbox(prefs, page, OC_PREFS_GID_ASSISTANT_BOLD, prefs->edited.assistant_bold);
        set_checkbox(prefs, page, OC_PREFS_GID_ASSISTANT_ITALIC, prefs->edited.assistant_italic);
    }
}

static const char *string_value(oc_prefs_window *prefs, unsigned int id)
{
    ULONG value;
    value = 0UL;
    GetAttr(STRINGA_TextVal, (Object *)prefs->gadgets[id], &value);
    return value != 0UL ? (const char *)value : "";
}

static unsigned long integer_value(oc_prefs_window *prefs, unsigned int id)
{
    ULONG value;
    value = 0UL;
    GetAttr(INTEGER_Number, (Object *)prefs->gadgets[id], &value);
    return (unsigned long)value;
}

static int checkbox_value(oc_prefs_window *prefs, unsigned int id)
{
    ULONG value;
    value = 0UL;
    GetAttr(GA_Selected, (Object *)prefs->gadgets[id], &value);
    return value != 0UL;
}

/* Gadgets of one page into the edited model (unvalidated). */
static void harvest_page(oc_prefs_window *prefs, unsigned int page)
{
    if (page == OC_PREFS_PAGE_CONNECTION) {
        oc_config_profile *active;
        active = &prefs->edited.profiles[prefs->edited.active];
        copy_text(active->host, sizeof(active->host),
            string_value(prefs, OC_PREFS_GID_CON_HOST));
        active->port = (unsigned int)integer_value(prefs, OC_PREFS_GID_CON_PORT);
        active->tls = checkbox_value(prefs, OC_PREFS_GID_CON_TLS);
        copy_text(active->tls_fingerprint, sizeof(active->tls_fingerprint),
            string_value(prefs, OC_PREFS_GID_CON_TLS_FINGERPRINT));
        copy_text(prefs->token_text, sizeof(prefs->token_text),
            string_value(prefs, OC_PREFS_GID_CON_TOKEN));
    } else if (page == OC_PREFS_PAGE_GATEWAYS) {
        oc_config_profile *profile;
        if (prefs->selected_profile >= prefs->edited.profile_count)
            prefs->selected_profile = 0U;
        profile = &prefs->edited.profiles[prefs->selected_profile];
        copy_text(profile->name, sizeof(profile->name),
            string_value(prefs, OC_PREFS_GID_GW_NAME));
        copy_text(profile->host, sizeof(profile->host),
            string_value(prefs, OC_PREFS_GID_GW_HOST));
        profile->port = (unsigned int)integer_value(prefs, OC_PREFS_GID_GW_PORT);
        profile->tls = checkbox_value(prefs, OC_PREFS_GID_GW_TLS);
        copy_text(profile->tls_fingerprint, sizeof(profile->tls_fingerprint),
            string_value(prefs, OC_PREFS_GID_GW_TLS_FINGERPRINT));
    } else if (page == OC_PREFS_PAGE_NODE) {
        copy_text(prefs->edited.device_name, sizeof(prefs->edited.device_name),
            string_value(prefs, OC_PREFS_GID_DEVICE_NAME));
        prefs->exec_trusted = checkbox_value(prefs, OC_PREFS_GID_NODE_TRUSTED);
    } else if (page == OC_PREFS_PAGE_CHAT) {
        copy_text(prefs->edited.session_key, sizeof(prefs->edited.session_key),
            string_value(prefs, OC_PREFS_GID_CHAT_SESSION));
        prefs->edited.history_limit =
            (unsigned int)integer_value(prefs, OC_PREFS_GID_CHAT_HISTORY);
        prefs->edited.live_updates = checkbox_value(prefs, OC_PREFS_GID_CHAT_LIVE);
        prefs->edited.remember_window =
            checkbox_value(prefs, OC_PREFS_GID_CHAT_REMEMBER);
        prefs->edited.screen_custom =
            checkbox_value(prefs, OC_PREFS_GID_SCREEN_CUSTOM);
    } else if (page == OC_PREFS_PAGE_APPEARANCE) {
        prefs->edited.user_rgb = palette_value(prefs, OC_PREFS_GID_USER_COLOR,
            prefs->edited.user_rgb);
        prefs->edited.user_system_color = checkbox_value(prefs, OC_PREFS_GID_USER_SYSTEM);
        prefs->edited.user_bold = checkbox_value(prefs, OC_PREFS_GID_USER_BOLD);
        prefs->edited.user_italic = checkbox_value(prefs, OC_PREFS_GID_USER_ITALIC);
        prefs->edited.assistant_rgb = palette_value(prefs, OC_PREFS_GID_ASSISTANT_COLOR,
            prefs->edited.assistant_rgb);
        prefs->edited.assistant_system_color = checkbox_value(prefs, OC_PREFS_GID_ASSISTANT_SYSTEM);
        prefs->edited.assistant_bold = checkbox_value(prefs, OC_PREFS_GID_ASSISTANT_BOLD);
        prefs->edited.assistant_italic = checkbox_value(prefs, OC_PREFS_GID_ASSISTANT_ITALIC);
    }
}

/*
 * The About page's icon: the installed program icon (PROGDIR:OpenClaw.info,
 * the approved claw monitor), drawn by the space gadget's render hook. With
 * icon.library 44+ (OS 3.5 and newer) it is laid out for the screen and
 * drawn in full colour; older systems draw the classic planar image. No
 * icon, no picture: the text stands alone.
 */
static ULONG about_icon_render(struct Hook *hook, Object *object, struct gpRender *message)
{
    oc_prefs_window *prefs;
    struct DiskObject *icon;
    struct IBox *box;
    struct RastPort *rp;
    LONG x;
    LONG y;
    (void)message;
    prefs = (oc_prefs_window *)hook->h_Data;
    icon = prefs != NULL ? (struct DiskObject *)prefs->about_icon : NULL;
    rp = message != NULL ? message->gpr_RPort : NULL;
    box = NULL;
    if (icon == NULL || rp == NULL) return 0UL;
    GetAttr(SPACE_AreaBox, object, (ULONG *)&box);
    if (box == NULL) return 0UL;
    x = (LONG)box->Left + ((LONG)box->Width - (LONG)prefs->about_icon_width) / 2L;
    y = (LONG)box->Top + ((LONG)box->Height - (LONG)prefs->about_icon_height) / 2L;
    if (x < (LONG)box->Left) x = box->Left;
    if (y < (LONG)box->Top) y = box->Top;
    if (prefs->about_icon_v44)
        DrawIconState(rp, icon, NULL, x, y, IDS_NORMAL,
            ICONDRAWA_Frameless, TRUE,
            ICONDRAWA_EraseBackground, FALSE,
            TAG_DONE);
    else if (icon->do_Gadget.GadgetRender != NULL)
        DrawImage(rp, (struct Image *)icon->do_Gadget.GadgetRender, x, y);
    return 0UL;
}

static void about_release(oc_prefs_window *prefs)
{
    if (prefs->about_icon != NULL) FreeDiskObject((struct DiskObject *)prefs->about_icon);
    prefs->about_icon = NULL;
    if (prefs->draw_info != NULL && prefs->screen != NULL)
        FreeScreenDrawInfo(prefs->screen, prefs->draw_info);
    prefs->draw_info = NULL;
}

/* Texts, pens and icon of the About page, before the window is built. */
static void about_prepare(oc_prefs_window *prefs, struct Screen *screen)
{
    struct DiskObject *icon;
    char line[160];
    prefs->about_icon_hook.h_Entry = (HOOKFUNC)HookEntry;
    prefs->about_icon_hook.h_SubEntry = (HOOKFUNC)about_icon_render;
    prefs->about_icon_hook.h_Data = prefs;
    prefs->draw_info = GetScreenDrawInfo(screen);
    prefs->about_title_pen = 1L;
    prefs->about_text_pen = 1L;
    if (prefs->draw_info != NULL) {
        prefs->about_title_pen = (LONG)prefs->draw_info->dri_Pens[HIGHLIGHTTEXTPEN];
        prefs->about_text_pen = (LONG)prefs->draw_info->dri_Pens[TEXTPEN];
    }
    icon = NULL;
    prefs->about_icon_v44 = IconBase != NULL && IconBase->lib_Version >= 44U;
    /* The program's own tool icon, AmiCrab.info. */
    if (prefs->about_icon_v44) {
        icon = GetIconTags((STRPTR)OC_APP_ICON,
            ICONGETA_Screen, (ULONG)screen,
            ICONGETA_FailIfUnavailable, TRUE,
            TAG_DONE);
    } else {
        icon = GetDiskObject((STRPTR)OC_APP_ICON);
    }
    prefs->about_icon = icon;
    prefs->about_icon_width = 0;
    prefs->about_icon_height = 0;
    if (icon != NULL) {
        struct Rectangle rect;
        prefs->about_icon_width = icon->do_Gadget.Width;
        prefs->about_icon_height = icon->do_Gadget.Height;
        if (prefs->about_icon_v44 && prefs->draw_info != NULL &&
            GetIconRectangle(&screen->RastPort, icon, NULL, &rect,
                ICONDRAWA_Frameless, TRUE, TAG_DONE)) {
            prefs->about_icon_width = (WORD)(rect.MaxX - rect.MinX + 1);
            prefs->about_icon_height = (WORD)(rect.MaxY - rect.MinY + 1);
        }
    }
    copy_text(prefs->about_text[0], sizeof(prefs->about_text[0]), OC_APP_NAME "\n");
    (void)oc_text_format(prefs->about_text[1], sizeof(prefs->about_text[1]), MSG_ABOUT_VERSION,
        OC_APP_VERSION, OC_APP_DATE);
    strncat(prefs->about_text[1], "\n", sizeof(prefs->about_text[1]) - strlen(prefs->about_text[1]) - 1U);
    copy_text(prefs->about_text[2], sizeof(prefs->about_text[2]), oc_text(MSG_ABOUT_TAGLINE));
    strncat(prefs->about_text[2], "\n\n", sizeof(prefs->about_text[2]) - strlen(prefs->about_text[2]) - 1U);
    (void)oc_text_format(line, sizeof(line), MSG_ABOUT_AUTHOR, "Christian Klinger", NULL);
    copy_text(prefs->about_text[3], sizeof(prefs->about_text[3]), line);
    strncat(prefs->about_text[3], "\n", sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
    strncat(prefs->about_text[3], oc_text(MSG_ABOUT_INDEPENDENT),
        sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
    strncat(prefs->about_text[3], "\n", sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
    strncat(prefs->about_text[3], oc_text(MSG_ABOUT_NOT_OFFICIAL),
        sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
    strncat(prefs->about_text[3], "\n", sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
    strncat(prefs->about_text[3], oc_text(MSG_ABOUT_LICENSE),
        sizeof(prefs->about_text[3]) - strlen(prefs->about_text[3]) - 1U);
}

static int file_present(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) return 0;
    UnLock(lock);
    return 1;
}

/*
 * The guide in the catalog's language when it is installed
 * (PROGDIR:Help/<language>/AmiCrab.guide), else the English one.
 */
static void guide_path(char *output, size_t capacity)
{
    const char *language;
    language = oc_text_amiga_language();
    if (language != NULL && strlen(language) < 40U) {
        copy_text(output, capacity, "PROGDIR:Help/");
        strncat(output, language, capacity - strlen(output) - 1U);
        strncat(output, "/" PREFS_GUIDE_NAME, capacity - strlen(output) - 1U);
        if (file_present(output)) return;
    }
    copy_text(output, capacity, "PROGDIR:" PREFS_GUIDE_NAME);
}

/*
 * Shows path in MultiView without waiting for it: the full path (PROGDIR:
 * means nothing to another process), NIL: in and out, asynchronous.
 */
static void open_document(oc_prefs_window *prefs, const char *path, const char *what)
{
    char full[256];
    char command[320];
    char text[OC_PREFS_STATUS_CAPACITY];
    BPTR lock;
    BPTR input;
    BPTR output;
    LONG started;
    const char *name;
    name = strchr(path, ':') != NULL ? strchr(path, ':') + 1 : path;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) {
        oc_prefs_status(prefs, oc_text_format(text, sizeof(text), MSG_ABOUT_MISSING, name, NULL));
        log_line(prefs, "ABOUT_MISSING");
        return;
    }
    full[0] = '\0';
    if (!NameFromLock(lock, (STRPTR)full, (LONG)sizeof(full))) full[0] = '\0';
    UnLock(lock);
    if (full[0] == '\0' || !file_present(PREFS_VIEWER)) {
        oc_prefs_status(prefs, oc_text(MSG_ABOUT_NO_VIEWER));
        log_line(prefs, "ABOUT_NO_VIEWER");
        return;
    }
    copy_text(command, sizeof(command), PREFS_VIEWER " \"");
    strncat(command, full, sizeof(command) - strlen(command) - 2U);
    strcat(command, "\"");
    input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    output = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    started = -1L;
    if (input != (BPTR)0 && output != (BPTR)0)
        started = SystemTags((CONST_STRPTR)command,
            SYS_Input, (ULONG)input,
            SYS_Output, (ULONG)output,
            SYS_Asynch, TRUE,
            NP_StackSize, 16384UL,
            TAG_DONE);
    if (started == -1L) {
        /* Not started: the streams are still ours. */
        if (input != (BPTR)0) Close(input);
        if (output != (BPTR)0) Close(output);
        oc_prefs_status(prefs, oc_text(MSG_ABOUT_NO_VIEWER));
        log_line(prefs, "ABOUT_NO_VIEWER");
        return;
    }
    oc_prefs_status(prefs, oc_text_format(text, sizeof(text), MSG_ABOUT_OPENED, name, NULL));
    copy_text(text, sizeof(text), what);
    strncat(text, full, sizeof(text) - strlen(text) - 1U);
    log_line(prefs, text);
}

static Object *create_prefs_window(oc_prefs_window *prefs, struct Screen *screen,
    unsigned int start_page)
{
    return WindowObject,
        /* The chat's own screen is private: it is no public screen. */
        prefs->custom_screen ? WA_CustomScreen : WA_PubScreen, screen,
        WA_Title, oc_text(MSG_PREFS_TITLE),
        WA_ScreenTitle, oc_text(MSG_SCREEN_TITLE),
        WA_Activate, TRUE,
        WA_DepthGadget, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_ParentGroup, VGroupObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, FALSE,
            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_TABS] = ClickTabObject,
                GA_ID, OC_PREFS_GID_TABS,
                GA_RelVerify, TRUE,
                CLICKTAB_Labels, &prefs->tabs,
                CLICKTAB_Current, start_page,
                CLICKTAB_PageGroup, PageObject,
                    PAGE_Current, start_page,
                    /* Verbindung: the active gateway. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_HOST] = StringObject,
                            GA_ID, OC_PREFS_GID_CON_HOST,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->host_text,
                            STRINGA_MaxChars, OC_CONFIG_HOST_MAX,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_ADDRESS), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_PORT] = IntegerObject,
                            GA_ID, OC_PREFS_GID_CON_PORT,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            INTEGER_Number, 18789,
                            INTEGER_Minimum, 1,
                            INTEGER_Maximum, 65535,
                        IntegerEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_PORT), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_TLS] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_CON_TLS,
                            GA_Selected, (ULONG)(prefs->edited.profiles[prefs->edited.active].tls != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_TLS),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_TLS_FINGERPRINT] = StringObject,
                            GA_ID, OC_PREFS_GID_CON_TLS_FINGERPRINT,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->tls_fingerprint_text,
                            STRINGA_MaxChars, OC_TLS_FINGERPRINT_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_FINGERPRINT), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_TOKEN] = StringObject,
                            GA_ID, OC_PREFS_GID_CON_TOKEN,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->token_text,
                            STRINGA_MaxChars, OC_PREFS_TOKEN_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_TOKEN), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_PAIR] = ButtonObject,
                            GA_ID, OC_PREFS_GID_CON_PAIR,
                            GA_ReadOnly, TRUE,
                            GA_Text, prefs->pair_text,
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_TEST] = ButtonObject,
                                GA_ID, OC_PREFS_GID_CON_TEST,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_TEST),
                            ButtonEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CON_REPAIR] = ButtonObject,
                                GA_ID, OC_PREFS_GID_CON_REPAIR,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_REPAIR),
                            ButtonEnd,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                    /* Gateways: the saved profiles. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_LIST] = ListBrowserObject,
                            GA_ID, OC_PREFS_GID_GW_LIST,
                            GA_RelVerify, TRUE,
                            LISTBROWSER_ShowSelected, TRUE,
                            LISTBROWSER_Labels, &prefs->profile_nodes,
                        ListBrowserEnd,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_NAME] = StringObject,
                            GA_ID, OC_PREFS_GID_GW_NAME,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->name_text,
                            STRINGA_MaxChars, OC_CONFIG_NAME_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_NAME), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_HOST] = StringObject,
                            GA_ID, OC_PREFS_GID_GW_HOST,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->gw_host_text,
                            STRINGA_MaxChars, OC_CONFIG_HOST_MAX,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_ADDRESS), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_PORT] = IntegerObject,
                            GA_ID, OC_PREFS_GID_GW_PORT,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            INTEGER_Number, 18789,
                            INTEGER_Minimum, 1,
                            INTEGER_Maximum, 65535,
                        IntegerEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_PORT), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_TLS] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_GW_TLS,
                            GA_Selected, (ULONG)(prefs->edited.profiles[prefs->selected_profile].tls != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_TLS),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_TLS_FINGERPRINT] = StringObject,
                            GA_ID, OC_PREFS_GID_GW_TLS_FINGERPRINT,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->gw_tls_fingerprint_text,
                            STRINGA_MaxChars, OC_TLS_FINGERPRINT_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_FINGERPRINT), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_ADD] = ButtonObject,
                                GA_ID, OC_PREFS_GID_GW_ADD,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_GW_NEW),
                            ButtonEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_REMOVE] = ButtonObject,
                                GA_ID, OC_PREFS_GID_GW_REMOVE,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_GW_REMOVE),
                            ButtonEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_GW_DEFAULT] = ButtonObject,
                                GA_ID, OC_PREFS_GID_GW_DEFAULT,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_GW_DEFAULT),
                            ButtonEnd,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                    /* Dieser Amiga: its shared name and the background node. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_DEVICE_NAME] = StringObject,
                            GA_ID, OC_PREFS_GID_DEVICE_NAME,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->device_name_text,
                            STRINGA_MaxChars, OC_DEVICE_NAME_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_DEVICE_NAME), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_DEVICE_HINT),
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_NODE_TRUSTED] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_NODE_TRUSTED,
                            GA_Selected, (ULONG)(prefs->exec_trusted != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_TRUSTED),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, prefs->exec_text,
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_NODE_RESTART),
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_NODE_LOG),
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                    /* Chat. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CHAT_SESSION] = StringObject,
                            GA_ID, OC_PREFS_GID_CHAT_SESSION,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            STRINGA_TextVal, prefs->session_text,
                            STRINGA_MaxChars, OC_CONFIG_SESSION_CAPACITY - 1U,
                        StringEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_SESSION), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CHAT_HISTORY] = IntegerObject,
                            GA_ID, OC_PREFS_GID_CHAT_HISTORY,
                            GA_RelVerify, TRUE,
                            GA_TabCycle, TRUE,
                            INTEGER_Number, 200,
                            INTEGER_Minimum, 0,
                            INTEGER_Maximum, 200,
                        IntegerEnd,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_HISTORY), LabelEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CHAT_LIVE] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_CHAT_LIVE,
                            GA_Selected, (ULONG)(prefs->edited.live_updates != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_LIVE),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CHAT_REMEMBER] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_CHAT_REMEMBER,
                            GA_Selected, (ULONG)(prefs->edited.remember_window != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_REMEMBER),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SCREEN_CUSTOM] = CheckBoxObject,
                            GA_ID, OC_PREFS_GID_SCREEN_CUSTOM,
                            GA_Selected, (ULONG)(prefs->edited.screen_custom != 0),
                            GA_RelVerify, TRUE,
                            GA_Text, oc_text(MSG_PREFS_OWN_SCREEN),
                        CheckBoxEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SCREEN_INFO] = ButtonObject,
                                GA_ID, OC_PREFS_GID_SCREEN_INFO,
                                GA_ReadOnly, TRUE,
                                GA_Text, prefs->screen_text,
                            ButtonEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SCREEN_MODE] = ButtonObject,
                                GA_ID, OC_PREFS_GID_SCREEN_MODE,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_PREFS_MODE_BUTTON),
                            ButtonEnd,
                            CHILD_WeightedWidth, 0,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_PREFS_SCREEN_MODE), LabelEnd,
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SCREEN_NOTE] = ButtonObject,
                            GA_ID, OC_PREFS_GID_SCREEN_NOTE,
                            GA_ReadOnly, TRUE,
                            GA_Text, prefs->screen_note,
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                    /* Darstellung: role colors and text attributes. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USER_COLOR] = PaletteObject,
                                GA_ID, OC_PREFS_GID_USER_COLOR,
                                GA_RelVerify, TRUE,
                                PALETTE_NumColours, prefs->palette_count,
                                PALETTE_Colour, palette_index(prefs, prefs->edited.user_rgb),
                            PaletteEnd,
                            CHILD_MinWidth, (WORD)(prefs->palette_count * 12U),
                            CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_SPEAKER_USER), LabelEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USER_SYSTEM] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_USER_SYSTEM,
                                GA_Selected, (ULONG)(prefs->edited.user_system_color != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.user_system_color,
                                GA_Text, oc_text(MSG_PREFS_SYSTEM_COLOR),
                            CheckBoxEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USER_BOLD] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_USER_BOLD,
                                GA_Selected, (ULONG)(prefs->edited.user_bold != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.user_bold,
                                GA_Text, oc_text(MSG_PREFS_BOLD),
                            CheckBoxEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USER_ITALIC] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_USER_ITALIC,
                                GA_Selected, (ULONG)(prefs->edited.user_italic != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.user_italic,
                                GA_Text, oc_text(MSG_PREFS_ITALIC),
                            CheckBoxEnd,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ASSISTANT_COLOR] = PaletteObject,
                                GA_ID, OC_PREFS_GID_ASSISTANT_COLOR,
                                GA_RelVerify, TRUE,
                                PALETTE_NumColours, prefs->palette_count,
                                PALETTE_Colour, palette_index(prefs, prefs->edited.assistant_rgb),
                            PaletteEnd,
                            CHILD_MinWidth, (WORD)(prefs->palette_count * 12U),
                            CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_SPEAKER_ASSISTANT), LabelEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ASSISTANT_SYSTEM] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_ASSISTANT_SYSTEM,
                                GA_Selected, (ULONG)(prefs->edited.assistant_system_color != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.assistant_system_color,
                                GA_Text, oc_text(MSG_PREFS_SYSTEM_COLOR),
                            CheckBoxEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ASSISTANT_BOLD] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_ASSISTANT_BOLD,
                                GA_Selected, (ULONG)(prefs->edited.assistant_bold != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.assistant_bold,
                                GA_Text, oc_text(MSG_PREFS_BOLD),
                            CheckBoxEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ASSISTANT_ITALIC] = CheckBoxObject,
                                GA_ID, OC_PREFS_GID_ASSISTANT_ITALIC,
                                GA_Selected, (ULONG)(prefs->edited.assistant_italic != 0),
                                GA_RelVerify, TRUE,
                                GA_Selected, prefs->edited.assistant_italic,
                                GA_Text, oc_text(MSG_PREFS_ITALIC),
                            CheckBoxEnd,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_PALETTE_HINT),
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                    /* About: the program icon beside plain formatted text (no
                     * buttons pretending to be text), then the two actions. */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, VGroupObject,
                            LAYOUT_BevelStyle, BVS_GROUP,
                            LAYOUT_SpaceOuter, TRUE,
                            LAYOUT_AddChild, HGroupObject,
                                LAYOUT_SpaceInner, TRUE,
                                LAYOUT_VertAlignment, LALIGN_TOP,
                                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ABOUT_ICON] = SpaceObject,
                                    GA_ID, OC_PREFS_GID_ABOUT_ICON,
                                    GA_ReadOnly, TRUE,
                                    SPACE_MinWidth, prefs->about_icon_width + 8,
                                    SPACE_MinHeight, prefs->about_icon_height + 8,
                                    SPACE_RenderHook, &prefs->about_icon_hook,
                                SpaceEnd,
                                CHILD_WeightedWidth, 0,
                                CHILD_WeightedHeight, 0,
                                LAYOUT_AddImage, LabelObject,
                                    LABEL_DrawInfo, prefs->draw_info,
                                    LABEL_VerticalSpacing, 2,
                                    IA_FGPen, prefs->about_title_pen,
                                    LABEL_SoftStyle, FSF_BOLD,
                                    LABEL_Text, prefs->about_text[0],
                                    IA_FGPen, prefs->about_text_pen,
                                    LABEL_SoftStyle, FS_NORMAL,
                                    LABEL_Text, prefs->about_text[1],
                                    LABEL_SoftStyle, FSF_ITALIC,
                                    LABEL_Text, prefs->about_text[2],
                                    LABEL_SoftStyle, FS_NORMAL,
                                    LABEL_Text, prefs->about_text[3],
                                LabelEnd,
                                CHILD_WeightedHeight, 0,
                            EndGroup,
                            CHILD_WeightedHeight, 0,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_EvenSize, TRUE,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ABOUT_GUIDE] = ButtonObject,
                                GA_ID, OC_PREFS_GID_ABOUT_GUIDE,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_ABOUT_GUIDE),
                            ButtonEnd,
                            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_ABOUT_CREDITS] = ButtonObject,
                                GA_ID, OC_PREFS_GID_ABOUT_CREDITS,
                                GA_RelVerify, TRUE,
                                GA_Text, oc_text(MSG_ABOUT_CREDITS),
                            ButtonEnd,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                    EndGroup,
                PageEnd,
            ClickTabEnd,
            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_STATUS] = ButtonObject,
                GA_ID, OC_PREFS_GID_STATUS,
                GA_ReadOnly, TRUE,
                GA_Text, prefs->status[0],
            ButtonEnd,
            CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, HGroupObject,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SAVE] = ButtonObject,
                    GA_ID, OC_PREFS_GID_SAVE,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_SAVE),
                ButtonEnd,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USE] = ButtonObject,
                    GA_ID, OC_PREFS_GID_USE,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_USE),
                ButtonEnd,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CANCEL] = ButtonObject,
                    GA_ID, OC_PREFS_GID_CANCEL,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_CANCEL),
                ButtonEnd,
            EndGroup,
            CHILD_WeightedHeight, 0,
        EndGroup,
    EndWindow;
}

static const unsigned long tab_titles[OC_PREFS_PAGES] = {
    MSG_TAB_CONNECTION, MSG_TAB_GATEWAYS, MSG_TAB_AMIGA, MSG_TAB_CHAT, MSG_TAB_DISPLAY,
    MSG_TAB_ABOUT
};

int oc_prefs_open(
    oc_prefs_window *prefs,
    struct Screen *screen,
    int custom_screen,
    const char *screen_note,
    const oc_app_config *current,
    const char *exec_mode,
    const char *pair_state,
    unsigned int start_page,
    const char *log_path)
{
    unsigned int i;
    void *kept_log;
    char kept_path[sizeof(prefs->log_path)];
    if (!ClickTabBase || !CheckBoxBase || !PaletteBase || !IntegerBase || !ButtonBase ||
        !StringBase || !LayoutBase || !ListBrowserBase || !LabelBase ||
        !WindowBase) return 0;
    if (prefs->window != NULL) {
        /* Already open: bring it to the front. */
        WindowToFront(prefs->window);
        ActivateWindow(prefs->window);
        return 1;
    }
    kept_log = prefs->log_file;
    copy_text(kept_path, sizeof(kept_path), prefs->log_path);
    memset(prefs, 0, sizeof(*prefs));
    prefs->log_file = kept_log;
    copy_text(prefs->log_path, sizeof(prefs->log_path),
        log_path != NULL ? log_path : kept_path);
    NewList(&prefs->tabs);
    NewList(&prefs->profile_nodes);
    prefs->edited = *current;
    prefs->screen = screen;
    prefs->custom_screen = custom_screen != 0;
    copy_text(prefs->screen_note, sizeof(prefs->screen_note),
        screen_note != NULL && screen_note[0] != '\0' ? screen_note
            : oc_text(MSG_PREFS_SCREEN_NEXT_CHAT));
    describe_screen_mode(prefs);
    prefs->palette_count = oc_prefs_screen_palette(screen, prefs->palette_rgb,
        OC_PREFS_PALETTE_MAX);
    prefs->selected_profile = prefs->edited.active;
    prefs->exec_known = exec_mode != NULL;
    prefs->exec_loaded_trusted = exec_mode != NULL && strcmp(exec_mode, "TRUSTED") == 0;
    prefs->exec_trusted = prefs->exec_loaded_trusted;
    if (start_page >= OC_PREFS_PAGES) start_page = 0U;
    prefs->shown_page = start_page;
    copy_text(prefs->pair_text, sizeof(prefs->pair_text),
        pair_state != NULL ? pair_state : oc_text(MSG_PAIR_UNKNOWN));
    copy_text(prefs->status[0], sizeof(prefs->status[0]),
        prefs->exec_known ? oc_text(MSG_READY) : oc_text(MSG_PREFS_NODE_PREFS_MISSING));
    copy_text(prefs->exec_text, sizeof(prefs->exec_text), oc_text(exec_mode == NULL
        ? MSG_PREFS_EXEC_NONE
        : (prefs->exec_loaded_trusted ? MSG_PREFS_EXEC_TRUSTED : MSG_PREFS_EXEC_SAFE)));
    about_prepare(prefs, screen);
    /* Stable gadget storage before the window exists. */
    copy_text(prefs->host_text, sizeof(prefs->host_text),
        prefs->edited.profiles[prefs->edited.active].host);
    copy_text(prefs->tls_fingerprint_text, sizeof(prefs->tls_fingerprint_text),
        prefs->edited.profiles[prefs->edited.active].tls_fingerprint);
    copy_text(prefs->name_text, sizeof(prefs->name_text),
        prefs->edited.profiles[prefs->selected_profile].name);
    copy_text(prefs->gw_host_text, sizeof(prefs->gw_host_text),
        prefs->edited.profiles[prefs->selected_profile].host);
    copy_text(prefs->gw_tls_fingerprint_text,
        sizeof(prefs->gw_tls_fingerprint_text),
        prefs->edited.profiles[prefs->selected_profile].tls_fingerprint);
    copy_text(prefs->session_text, sizeof(prefs->session_text),
        prefs->edited.session_key);
    copy_text(prefs->device_name_text, sizeof(prefs->device_name_text),
        prefs->edited.device_name);
    for (i = 0U; i < OC_PREFS_PAGES; i++) {
        struct Node *node;
        node = AllocClickTabNode(
            TNA_Text, (ULONG)oc_text(tab_titles[i]),
            TNA_Number, (ULONG)i,
            TAG_DONE);
        if (node == NULL) {
            free_tab_nodes(&prefs->tabs);
            return 0;
        }
        AddTail(&prefs->tabs, node);
    }
    /* Profile rows exist before the window, like the main session tree. */
    for (i = 0U; i < prefs->edited.profile_count; i++) {
        struct Node *node;
        profile_row_text(prefs, i);
        node = AllocListBrowserNode(1UL,
            LBNA_UserData, (ULONG)(i + 1U),
            LBNA_Column, 0UL,
            LBNCA_Text, (ULONG)prefs->profile_text[i],
            TAG_DONE);
        if (node == NULL) {
            free_tab_nodes(&prefs->tabs);
            FreeListBrowserList(&prefs->profile_nodes);
            NewList(&prefs->tabs);
            NewList(&prefs->profile_nodes);
            return 0;
        }
        AddTail(&prefs->profile_nodes, node);
    }
    prefs->window_object = create_prefs_window(prefs, screen, start_page);
    if (prefs->window_object == NULL ||
        (prefs->window = (struct Window *)RA_OpenWindow(prefs->window_object)) == NULL) {
        if (prefs->window_object != NULL) DisposeObject(prefs->window_object);
        prefs->window_object = NULL;
        about_release(prefs);
        free_tab_nodes(&prefs->tabs);
        FreeListBrowserList(&prefs->profile_nodes);
        NewList(&prefs->tabs);
        NewList(&prefs->profile_nodes);
        return 0;
    }
    refresh_page(prefs, start_page);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_LIVE], prefs->window, NULL,
        GA_Selected, prefs->edited.live_updates, TAG_END);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_REMEMBER], prefs->window, NULL,
        GA_Selected, prefs->edited.remember_window, TAG_END);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_SCREEN_CUSTOM], prefs->window, NULL,
        GA_Selected, prefs->edited.screen_custom, TAG_END);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_NODE_TRUSTED], prefs->window, NULL,
        GA_Selected, prefs->exec_trusted, TAG_END);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_SESSION], prefs->window, NULL,
        STRINGA_TextVal, prefs->session_text, TAG_END);
    SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CHAT_HISTORY], prefs->window, NULL,
        INTEGER_Number, prefs->edited.history_limit, TAG_END);
    log_line(prefs, "PREFS_OPEN");
    /* Proof log: the About page's picture is the program's own icon. */
    log_line(prefs, prefs->about_icon != NULL ? "about_icon " OC_APP_ICON " loaded" : "about_icon none");
    log_state(prefs, "open");
    write_geometry(prefs);
    return 1;
}

void oc_prefs_close(oc_prefs_window *prefs)
{
    if (prefs->window_object == NULL) return;
    /* Detach the real label lists before freeing their nodes. */
    if (prefs->window != NULL) {
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_GW_LIST], prefs->window, NULL,
            LISTBROWSER_Labels, ~0UL, TAG_END);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_TABS], prefs->window, NULL,
            CLICKTAB_Labels, ~0UL, TAG_END);
    }
    RA_CloseWindow(prefs->window_object);
    prefs->window = NULL;
    DisposeObject(prefs->window_object);
    prefs->window_object = NULL;
    about_release(prefs);
    free_tab_nodes(&prefs->tabs);
    FreeListBrowserList(&prefs->profile_nodes);
    NewList(&prefs->tabs);
    NewList(&prefs->profile_nodes);
    memset(prefs->token_text, 0, sizeof(prefs->token_text));
    /* The log stays open across reopen cycles; every line is flushed. */
    log_line(prefs, "PREFS_CLOSED");
}

unsigned long oc_prefs_sigmask(oc_prefs_window *prefs)
{
    ULONG mask;
    if (prefs->window_object == NULL) return 0UL;
    mask = 0UL;
    GetAttr(WINDOW_SigMask, prefs->window_object, &mask);
    return (unsigned long)mask;
}

/* Validated USE/SAVE/TEST leave the model in prefs->edited. */
static oc_prefs_action commit(oc_prefs_window *prefs, oc_prefs_action action)
{
    char error[OC_CONFIG_ERROR_CAPACITY];
    harvest_page(prefs, prefs->shown_page);
    if (action == OC_PREFS_ACTION_TEST) {
        const oc_config_profile *active;
        unsigned char fingerprint[OC_TLS_SHA256_BYTES];
        active = &prefs->edited.profiles[prefs->edited.active];
        if (!oc_config_valid_host(active->host) ||
            !oc_config_valid_port((unsigned long)active->port) ||
            (active->tls && !oc_tls_fingerprint_parse(active->tls_fingerprint,
                fingerprint))) {
            oc_prefs_status(prefs,
                active->tls ? oc_text(MSG_PREFS_TEST_INVALID_TLS)
                    : oc_text(MSG_PREFS_TEST_INVALID));
            log_line(prefs, "PREFS_INVALID test");
            return OC_PREFS_ACTION_NONE;
        }
        log_state(prefs, "test");
        return OC_PREFS_ACTION_TEST;
    }
    /* An own screen needs a mode the user picked (never a compiled-in one). */
    if (prefs->edited.screen_custom && !prefs->edited.screen_mode.set) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_SCREEN_PICK_FIRST));
        log_line(prefs, "PREFS_INVALID screen");
        log_state(prefs, "invalid");
        return OC_PREFS_ACTION_NONE;
    }
    if (oc_config_validate(&prefs->edited, error, sizeof(error)) != OC_CONFIG_OK) {
        char text[OC_PREFS_STATUS_CAPACITY];
        (void)oc_text_format(text, sizeof(text), MSG_PREFS_INVALID, error, NULL);
        oc_prefs_status(prefs, text);
        log_line(prefs, "PREFS_INVALID");
        log_state(prefs, "invalid");
        return OC_PREFS_ACTION_NONE;
    }
    log_state(prefs, action == OC_PREFS_ACTION_SAVE ? "save" : "use");
    return action;
}

oc_prefs_action oc_prefs_handle(oc_prefs_window *prefs)
{
    ULONG result;
    UWORD code;
    oc_prefs_action action;
    if (prefs->window_object == NULL) return OC_PREFS_ACTION_NONE;
    action = OC_PREFS_ACTION_NONE;
    while ((result = RA_HandleInput(prefs->window_object, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            if (action == OC_PREFS_ACTION_NONE) action = OC_PREFS_ACTION_CANCEL;
            break;
        case WMHI_NEWSIZE:
            write_geometry(prefs);
            break;
        case WMHI_GADGETUP:
            switch (result & WMHI_GADGETMASK) {
            case OC_PREFS_GID_TABS: {
                ULONG current;
                current = 0UL;
                harvest_page(prefs, prefs->shown_page);
                GetAttr(CLICKTAB_Current,
                    (Object *)prefs->gadgets[OC_PREFS_GID_TABS], &current);
                if (current < OC_PREFS_PAGES && current != prefs->shown_page) {
                    prefs->shown_page = (unsigned int)current;
                    refresh_page(prefs, prefs->shown_page);
                    write_geometry(prefs);
                }
                break;
            }
            case OC_PREFS_GID_GW_LIST: {
                ULONG ordinal;
                harvest_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                ordinal = ~0UL;
                GetAttr(LISTBROWSER_Selected,
                    (Object *)prefs->gadgets[OC_PREFS_GID_GW_LIST], &ordinal);
                if (ordinal < (ULONG)prefs->edited.profile_count &&
                        ordinal != (ULONG)prefs->selected_profile) {
                    prefs->selected_profile = (unsigned int)ordinal;
                    refresh_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                } else {
                    rebuild_profile_list(prefs);
                }
                break;
            }
            case OC_PREFS_GID_GW_ADD: {
                int slot;
                harvest_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                slot = oc_config_add_profile(&prefs->edited);
                if (slot < 0) {
                    oc_prefs_status(prefs, oc_text(MSG_PREFS_GW_MAX));
                } else {
                    prefs->selected_profile = (unsigned int)slot;
                    refresh_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                    oc_prefs_status(prefs, oc_text(MSG_PREFS_GW_ADDED));
                }
                break;
            }
            case OC_PREFS_GID_GW_REMOVE:
                harvest_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                if (!oc_config_remove_profile(&prefs->edited, prefs->selected_profile)) {
                    oc_prefs_status(prefs, oc_text(MSG_PREFS_GW_LAST));
                } else {
                    if (prefs->selected_profile >= prefs->edited.profile_count)
                        prefs->selected_profile = prefs->edited.profile_count - 1U;
                    refresh_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                    oc_prefs_status(prefs, oc_text(MSG_PREFS_GW_REMOVED));
                }
                break;
            case OC_PREFS_GID_GW_DEFAULT:
                harvest_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                prefs->edited.active = prefs->selected_profile;
                refresh_page(prefs, OC_PREFS_PAGE_GATEWAYS);
                oc_prefs_status(prefs, oc_text(MSG_PREFS_GW_DEFAULT_SET));
                break;
            case OC_PREFS_GID_CON_TEST:
                if (action == OC_PREFS_ACTION_NONE)
                    action = commit(prefs, OC_PREFS_ACTION_TEST);
                break;
            case OC_PREFS_GID_CON_REPAIR:
                if (!prefs->repair_armed) {
                    prefs->repair_armed = 1;
                    oc_prefs_status(prefs,
                        oc_text(MSG_PREFS_REPAIR_CONFIRM));
                } else {
                    prefs->repair_armed = 0;
                    if (action == OC_PREFS_ACTION_NONE) {
                        harvest_page(prefs, prefs->shown_page);
                        action = OC_PREFS_ACTION_REPAIR;
                        log_line(prefs, "PREFS_REPAIR");
                    }
                }
                break;
            case OC_PREFS_GID_USER_COLOR:
            case OC_PREFS_GID_ASSISTANT_COLOR: {
                unsigned int color_id;
                unsigned int system_id;
                color_id = (unsigned int)(result & WMHI_GADGETMASK);
                system_id = color_id == OC_PREFS_GID_USER_COLOR
                    ? OC_PREFS_GID_USER_SYSTEM : OC_PREFS_GID_ASSISTANT_SYSTEM;
                /* A palette pen was picked: it replaces the system colour. */
                SetGadgetAttrs(prefs->gadgets[system_id], prefs->window, NULL,
                    GA_Selected, FALSE, TAG_END);
                harvest_page(prefs, OC_PREFS_PAGE_APPEARANCE);
                oc_prefs_status(prefs, oc_text(MSG_PREFS_COLOR_PICKED));
                break;
            }
            case OC_PREFS_GID_SCREEN_MODE:
                harvest_page(prefs, OC_PREFS_PAGE_CHAT);
                pick_screen_mode(prefs);
                break;
            case OC_PREFS_GID_SCREEN_CUSTOM:
                harvest_page(prefs, OC_PREFS_PAGE_CHAT);
                oc_prefs_status(prefs, prefs->edited.screen_custom &&
                        !prefs->edited.screen_mode.set
                    ? oc_text(MSG_PREFS_PICK_MODE)
                    : oc_text(MSG_PREFS_SCREEN_NEXT));
                log_state(prefs, "screenkind");
                break;
            case OC_PREFS_GID_USE:
                if (action == OC_PREFS_ACTION_NONE)
                    action = commit(prefs, OC_PREFS_ACTION_USE);
                break;
            case OC_PREFS_GID_SAVE:
                if (action == OC_PREFS_ACTION_NONE)
                    action = commit(prefs, OC_PREFS_ACTION_SAVE);
                break;
            case OC_PREFS_GID_CANCEL:
                if (action == OC_PREFS_ACTION_NONE) action = OC_PREFS_ACTION_CANCEL;
                break;
            case OC_PREFS_GID_ABOUT_GUIDE: {
                char path[160];
                guide_path(path, sizeof(path));
                open_document(prefs, path, "ABOUT_GUIDE ");
                break;
            }
            case OC_PREFS_GID_ABOUT_CREDITS:
                open_document(prefs, PREFS_CREDITS_PATH, "ABOUT_CREDITS ");
                break;
            default:
                break;
            }
            break;
        default:
            break;
        }
    }
    if (action == OC_PREFS_ACTION_CANCEL) log_line(prefs, "PREFS_CANCEL");
    /* An ordinary Workbench window: it never pulls itself to the front, so
     * the chat, Shells and other windows can be raised over it. */
    return action;
}
