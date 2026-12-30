#include <stdio.h>
#include <string.h>

#include <graphics/displayinfo.h>
#include <graphics/modeid.h>
#include <intuition/gadgetclass.h>
#include <intuition/imageclass.h>
#include <intuition/intuition.h>
#include <intuition/sghooks.h>
#include <libraries/asl.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>

#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/clicktab.h>
#include <gadgets/palette.h>
#include <gadgets/radiobutton.h>
#include <gadgets/integer.h>
#include <gadgets/layout.h>
#include <gadgets/listbrowser.h>
#include <gadgets/string.h>
#include <gadgets/space.h>
#include <images/label.h>
#include <workbench/icon.h>
#include <workbench/workbench.h>
#include <dos/dostags.h>
#include <exec/memory.h>

#include <proto/asl.h>
#include <proto/button.h>
#include <proto/checkbox.h>
#include <proto/clicktab.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/palette.h>
#include <proto/radiobutton.h>
#include <proto/integer.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/space.h>
#include <proto/string.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_app_options.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_prefs_amiga.h"
#include "openclaw/oc_secret_field.h"
#include "openclaw/oc_shot_cx_amiga.h"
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
    /* Proof log: fopen under the program's file lock like every other
     * open (vbcc's FILE list is shared with the workers; 1.0.20, F-H2). */
    if (prefs->log_file == NULL) {
        oc_chat_amiga_files_obtain();
        prefs->log_file = fopen(prefs->log_path, "wb");
        oc_chat_amiga_files_release();
    }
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
    /* The Terminal page (1.0.20). */
    strncat(line, " termlines=", sizeof(line) - strlen(line) - 1U);
    append_number(line, sizeof(line), (unsigned long)prefs->edited.term_lines);
    strncat(line, " termcolours=", sizeof(line) - strlen(line) - 1U);
    strncat(line, oc_config_term_colour_name(prefs->edited.term_colours),
        sizeof(line) - strlen(line) - 1U);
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

/* The radio buttons of a group as boxes NAME0, NAME1, ...: the group's
 * box in equal rows, one per button (the proofs click each). */
static void write_choice_boxes(FILE *file, oc_prefs_window *prefs, const char *name,
    unsigned int id, unsigned int count)
{
    const struct Gadget *gadget;
    unsigned int i;
    gadget = prefs->gadgets[id];
    if (gadget == NULL || count == 0U) return;
    for (i = 0U; i < count; i++) {
        int top = gadget->TopEdge + (int)((long)gadget->Height * (long)i / (long)count);
        int bottom = gadget->TopEdge + (int)((long)gadget->Height * (long)(i + 1U) / (long)count);
        fprintf(file, "%s%u %d %d %d %d\n", name, i, prefs->window->LeftEdge + gadget->LeftEdge,
            prefs->window->TopEdge + top, gadget->Width, bottom - top);
    }
}

/*
 * Proof hook: the screen boxes an input.device proof clicks (layout children
 * are not on the window's gadget list). Replaced by rename so a reader never
 * sees it half written. The boxes go into temporary here; the caller holds
 * the program's file lock.
 */
static int write_geometry_locked(oc_prefs_window *prefs, const char *temporary)
{
    FILE *file;
    file = fopen(temporary, "wb");
    if (file == NULL) return 0;
    fprintf(file, "window %d %d %d %d page %u\n", prefs->window->LeftEdge,
        prefs->window->TopEdge, prefs->window->Width, prefs->window->Height,
        prefs->shown_page);
    /* Which screen the window is on: the proof compares it with the chat's. */
    fprintf(file, "screen %d %d %d custom %d\n", prefs->window->WScreen->Width,
        prefs->window->WScreen->Height,
        (int)GetBitMapAttr(prefs->window->WScreen->RastPort.BitMap, BMA_DEPTH),
        prefs->window->WScreen == prefs->screen && prefs->custom_screen ? 1 : 0);
    /* #63: the font the window opened in and its measured whole minimum. */
    fprintf(file, "font %s tabs %s need %lu %lu\n",
        prefs->window_fallback_font ? "topaz" : "screen",
        prefs->tab_fallback_font ? "topaz" : "screen",
        prefs->window_need_width, prefs->window_need_height);
    /* 1.0.22 #63: the status row's place and the window's real borders. */
    fprintf(file, "layout %s borders %d %d %d %d\n",
        prefs->hotkey_page != OC_PREFS_PAGE_CHAT ? "short" :
            prefs->compact_status ? "compact" : "normal",
        (int)prefs->window->BorderLeft, (int)prefs->window->BorderTop,
        (int)prefs->window->BorderRight, (int)prefs->window->BorderBottom);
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
    write_gadget_box(file, prefs, "hotkeyon", OC_PREFS_GID_SHOT_HOTKEY_ON);
    write_gadget_box(file, prefs, "hotkeyrect", OC_PREFS_GID_SHOT_HOTKEY);
    write_gadget_box(file, prefs, "hotkeyscreen", OC_PREFS_GID_SHOT_HOTKEY_SCREEN);
    write_gadget_box(file, prefs, "hotkeywindow", OC_PREFS_GID_SHOT_HOTKEY_WINDOW);
    write_gadget_box(file, prefs, "usercolor", OC_PREFS_GID_USER_COLOR);
    write_gadget_box(file, prefs, "usersystem", OC_PREFS_GID_USER_SYSTEM);
    write_gadget_box(file, prefs, "assistantcolor", OC_PREFS_GID_ASSISTANT_COLOR);
    write_gadget_box(file, prefs, "assistantsystem", OC_PREFS_GID_ASSISTANT_SYSTEM);
    write_gadget_box(file, prefs, "termlines", OC_PREFS_GID_TERM_LINES);
    write_gadget_box(file, prefs, "termcolours", OC_PREFS_GID_TERM_COLOURS);
    write_choice_boxes(file, prefs, "termlines", OC_PREFS_GID_TERM_LINES, OC_CONFIG_TERM_LINE_CHOICES);
    write_choice_boxes(file, prefs, "termcolours", OC_PREFS_GID_TERM_COLOURS, OC_CONFIG_TERM_COLOURS);
    write_gadget_box(file, prefs, "save", OC_PREFS_GID_SAVE);
    write_gadget_box(file, prefs, "use", OC_PREFS_GID_USE);
    write_gadget_box(file, prefs, "cancel", OC_PREFS_GID_CANCEL);
    write_gadget_box(file, prefs, "abouticon", OC_PREFS_GID_ABOUT_ICON);
    write_gadget_box(file, prefs, "aboutguide", OC_PREFS_GID_ABOUT_GUIDE);
    write_gadget_box(file, prefs, "aboutcredits", OC_PREFS_GID_ABOUT_CREDITS);
    write_gadget_box(file, prefs, "status", OC_PREFS_GID_STATUS);
    fclose(file);
    return 1;
}

static void write_geometry(oc_prefs_window *prefs)
{
    char geometry[520];
    char temporary[524];
    int written;
    if (prefs->log_path[0] == '\0' || prefs->window == NULL) return;
    copy_text(geometry, sizeof(geometry) - 4U, prefs->log_path);
    strcat(geometry, ".geo");
    copy_text(temporary, sizeof(temporary) - 8U, prefs->log_path);
    strcat(temporary, ".gtmp");
    /* fopen..fclose under the program's file lock like every other open
     * (vbcc's FILE list is shared with the workers; 1.0.20, F-H2). */
    oc_chat_amiga_files_obtain();
    written = write_geometry_locked(prefs, temporary);
    oc_chat_amiga_files_release();
    if (!written) return;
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

static void show_status(oc_prefs_window *prefs);

void oc_prefs_status(oc_prefs_window *prefs, const char *text)
{
    char line[OC_PREFS_STATUS_CAPACITY + 8U];
    if (strcmp(prefs->status[prefs->status_index], text) == 0) return;
    prefs->status_index ^= 1;
    copy_text(prefs->status[prefs->status_index], sizeof(prefs->status[0]), text);
    show_status(prefs);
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

static void exec_state_text(oc_prefs_window *prefs, const char *exec_mode)
{
    copy_text(prefs->exec_text, sizeof(prefs->exec_text), oc_text(exec_mode == NULL
        ? MSG_PREFS_EXEC_NONE
        : (prefs->exec_loaded_trusted ? MSG_PREFS_EXEC_TRUSTED : MSG_PREFS_EXEC_SAFE)));
}

void oc_prefs_set_exec_loaded(oc_prefs_window *prefs, const char *exec_mode)
{
    prefs->exec_known = exec_mode != NULL;
    prefs->exec_loaded_trusted = exec_mode != NULL && strcmp(exec_mode, "TRUSTED") == 0;
    exec_state_text(prefs, exec_mode);
    if (prefs->window != NULL && prefs->gadgets[OC_PREFS_GID_NODE_EXEC_STATE] != NULL)
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_NODE_EXEC_STATE], prefs->window, NULL,
            GA_Text, prefs->exec_text, TAG_END);
}

/*
 * prefs->token_text is shared (#35): the edit hook below runs on
 * input.device's task while the user types, everything else here on the
 * window's task. The window's task touches it only between token_lock and
 * token_unlock (Forbid/Permit: input.device cannot run the hook then); the
 * sections only copy bytes and never wait. The hook itself never waits.
 */
static void token_lock(void)
{
    Forbid();
}

static void token_unlock(void)
{
    Permit();
}

/* The token field only ever shows the mask of prefs->token_text (#35). */
static void show_token_mask(oc_prefs_window *prefs)
{
    token_lock();
    oc_secret_field_mask(prefs->token_mask, sizeof(prefs->token_mask), prefs->token_text);
    token_unlock();
    if (prefs->window != NULL && prefs->gadgets[OC_PREFS_GID_CON_TOKEN] != NULL)
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_CON_TOKEN], prefs->window, NULL,
            STRINGA_TextVal, prefs->token_mask, TAG_END);
}

/* The work buffer shows the mask of the (just synced) hidden token. */
static void work_show_mask(oc_prefs_window *prefs, struct SGWork *work, size_t room)
{
    size_t length;
    oc_secret_field_wipe(work->WorkBuffer, room);
    length = strlen(prefs->token_text);
    if (length >= room) length = room - 1U;
    memset(work->WorkBuffer, OC_SECRET_FIELD_MASK, length);
    work->NumChars = (WORD)length;
    if (work->BufferPos < 0 || (size_t)work->BufferPos > length) work->BufferPos = (WORD)length;
}

/*
 * String edit hook of the token field (1.0.20, #35): Intuition's planned
 * result is applied to the hidden token and shown as mask characters, so
 * the token never stands in the gadget, its undo buffer or a clip. An edit
 * that cannot be told apart is refused with a beep (the field stays as it
 * was). Runs on input.device's task with its small stack: no buffers here
 * or in oc_secret_field (it edits in place).
 */
static ULONG token_edit_hook(struct Hook *hook, struct SGWork *work, ULONG *message)
{
    oc_prefs_window *prefs;
    oc_secret_field_op op;
    size_t room;
    int synced;
    if (hook == NULL || work == NULL || message == NULL || *message != SGH_KEY) return 0UL;
    prefs = (oc_prefs_window *)hook->h_Data;
    if (prefs == NULL || work->WorkBuffer == NULL || work->StringInfo == NULL ||
        work->StringInfo->MaxChars <= 0) return 0UL;
    if ((work->Actions & SGA_USE) == 0UL) return ~0UL;
    room = (size_t)work->StringInfo->MaxChars;
    switch (work->EditOp) {
    case EO_INSERTCHAR: op = OC_SECRET_FIELD_INSERT; break;
    case EO_REPLACECHAR: op = OC_SECRET_FIELD_REPLACE; break;
    case EO_DELBACKWARD:
    case EO_DELFORWARD: op = OC_SECRET_FIELD_DELETE; break;
    case EO_NOOP:
    case EO_MOVECURSOR:
    case EO_ENTER: op = OC_SECRET_FIELD_KEEP; break;
    default: op = OC_SECRET_FIELD_OTHER; break;
    }
    /* Text that reached the gadget past this hook is taken over first. The
     * gadget's text before this edit is StringInfo->Buffer: PrevBuffer is
     * Intuition's undo copy (the text when the gadget became active) and
     * stays so for the whole activation, so every second key read as a
     * cleared field and wiped the token (#129). */
    synced = 0;
    if (work->StringInfo->Buffer != NULL)
        synced = oc_secret_field_sync(prefs->token_text, sizeof(prefs->token_text),
            (const char *)work->StringInfo->Buffer);
    if (synced == 2) {
        /* Not to be told apart: the token was wiped, so is the field (and
         * whatever this edit would have put into it). */
        oc_secret_field_wipe(work->WorkBuffer, room);
        work->NumChars = 0;
        work->BufferPos = 0;
        work->Actions |= SGA_BEEP | SGA_REDISPLAY;
        return ~0UL;
    }
    if (work->NumChars < 0 || work->BufferPos < 0 || (size_t)work->NumChars >= room
            || !oc_secret_field_edit(prefs->token_text, sizeof(prefs->token_text),
                (char *)work->WorkBuffer, (size_t)work->NumChars, (size_t)work->BufferPos, op)) {
        if (synced == 1) {
            /* The edit is refused, but the clear text the gadget held is
             * now the token: show its mask instead. */
            work_show_mask(prefs, work, room);
        } else {
            work->Actions &= ~SGA_USE;
            oc_secret_field_wipe(work->WorkBuffer, room);
        }
        work->Actions |= SGA_BEEP;
    }
    work->Actions |= SGA_REDISPLAY;
    return ~0UL;
}

void oc_prefs_put_token(oc_prefs_window *prefs, const char *token)
{
    if (token == NULL) return;
    token_lock();
    copy_text(prefs->token_text, sizeof(prefs->token_text), token);
    token_unlock();
    show_token_mask(prefs);
}

int oc_prefs_take_token(oc_prefs_window *prefs, char *output, size_t capacity)
{
    size_t length;
    int taken;
    token_lock();
    length = strlen(prefs->token_text);
    taken = 0;
    if (length != 0U && length < capacity) {
        memcpy(output, prefs->token_text, length + 1U);
        taken = 1;
    }
    /* Taken, or too long for output: either way it leaves the field. */
    if (length != 0U) oc_secret_field_wipe(prefs->token_text, sizeof(prefs->token_text));
    token_unlock();
    if (length != 0U) show_token_mask(prefs);
    return taken;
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
 *
 * B-W19 (#42): AslRequest does not return until the user answers, so it
 * runs on a DOS process of its own (like the chat's file requester,
 * oc_chat_file_amiga.c): the chat window's task keeps serving the worker,
 * the timers, the terminal and the hotkeys meanwhile. The answer comes back
 * as one message on prefs->mode_port (oc_prefs_handle). While it is open
 * the settings window cannot be closed, used or saved (the requester is on
 * its screen and runs AmiCrab's code), and a quit waits for it.
 */
typedef struct oc_prefs_mode_message {
    struct Message message;
    /* In: where and from which mode. */
    struct Screen *screen;
    char title[96];
    ULONG initial_id;
    ULONG initial_width;
    ULONG initial_height;
    ULONG initial_depth;
    /* Out: OC_PREFS_MODE_* and the chosen mode. */
    int status;
    ULONG display_id;
    ULONG width;
    ULONG height;
    ULONG depth;
} oc_prefs_mode_message;

#define OC_PREFS_MODE_PICKED 1
#define OC_PREFS_MODE_CANCELLED 0
#define OC_PREFS_MODE_FAILED (-1)
#define OC_PREFS_MODE_NO_REQUEST (-2)
#define OC_PREFS_MODE_NO_ASL (-3)

static const char mode_process_name[] = "AmiCrab screen mode requester";

/* On the requester's process; only its own message is touched. */
static void run_mode_requester(oc_prefs_mode_message *message)
{
    /* The process's own base: the window task's AslBase is not shared. */
    struct Library *AslBase;
    struct ScreenModeRequester *request;
    message->status = OC_PREFS_MODE_NO_ASL;
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38UL);
    if (AslBase == NULL) return;
    request = (struct ScreenModeRequester *)AllocAslRequestTags(ASL_ScreenModeRequest,
        /* Keep ASL independent of ReAction's window and its IDCMP port. */
        ASLSM_Screen, (ULONG)message->screen,
        ASLSM_PrivateIDCMP, TRUE,
        ASLSM_TitleText, (ULONG)message->title,
        ASLSM_InitialDisplayID, message->initial_id,
        ASLSM_InitialDisplayWidth, message->initial_width,
        ASLSM_InitialDisplayHeight, message->initial_height,
        ASLSM_InitialDisplayDepth, message->initial_depth,
        ASLSM_DoWidth, TRUE,
        ASLSM_DoHeight, TRUE,
        ASLSM_DoDepth, TRUE,
        ASLSM_MinWidth, OC_SCREEN_MIN_WIDTH,
        ASLSM_MinHeight, OC_SCREEN_MIN_HEIGHT,
        ASLSM_MinDepth, OC_SCREEN_MIN_DEPTH,
        TAG_END);
    if (request == NULL) {
        message->status = OC_PREFS_MODE_NO_REQUEST;
    } else {
        if (AslRequest(request, NULL)) {
            message->status = OC_PREFS_MODE_PICKED;
            message->display_id = request->sm_DisplayID;
            message->width = request->sm_DisplayWidth;
            message->height = request->sm_DisplayHeight;
            message->depth = (ULONG)request->sm_DisplayDepth;
        } else {
            /* Abbrechen (or no memory): this process's IoErr tells. */
            message->status = IoErr() == 0L ? OC_PREFS_MODE_CANCELLED : OC_PREFS_MODE_FAILED;
        }
        FreeAslRequest(request);
    }
    CloseLibrary(AslBase);
}

static void mode_entry(void)
{
    struct Process *self;
    oc_prefs_mode_message *message;
    self = (struct Process *)FindTask(NULL);
    WaitPort(&self->pr_MsgPort);
    message = (oc_prefs_mode_message *)GetMsg(&self->pr_MsgPort);
    if (message == NULL) return;
    run_mode_requester(message);
    /* Forbid holds until Exec removes this task: the window task cannot
     * see the answer (and unload this code) while any of it still runs. */
    Forbid();
    ReplyMsg(&message->message);
}

static void pick_screen_mode(oc_prefs_window *prefs)
{
    struct Library *probe;
    struct Process *process;
    oc_prefs_mode_message *message;
    struct TagItem tags[4];
    if (prefs->window == NULL) return;
    if (prefs->mode_message != NULL) {
        /* Never a second one; the open one belongs to this window. */
        oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_OPEN));
        log_line(prefs, "SCREENMODE_BUSY");
        return;
    }
    probe = OpenLibrary((CONST_STRPTR)"asl.library", 38UL);
    if (probe == NULL) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_NO_ASL));
        log_line(prefs, "SCREENMODE_NOASL");
        return;
    }
    CloseLibrary(probe);
    /* The port lives until oc_prefs_mode_finish (exit), its signal with it. */
    if (prefs->mode_port == NULL) prefs->mode_port = CreateMsgPort();
    message = prefs->mode_port == NULL ? NULL
        : (oc_prefs_mode_message *)AllocVec((ULONG)sizeof(*message), MEMF_PUBLIC | MEMF_CLEAR);
    if (message == NULL) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_MEMORY));
        log_line(prefs, "SCREENMODE_NOREQUEST");
        return;
    }
    message->message.mn_ReplyPort = prefs->mode_port;
    message->message.mn_Length = (UWORD)sizeof(*message);
    /* The settings window cannot close while it is open (oc_prefs_handle),
     * so its screen stays. */
    message->screen = prefs->window->WScreen;
    copy_text(message->title, sizeof(message->title), oc_text(MSG_PREFS_ASL_TITLE));
    if (prefs->edited.screen_mode.set) {
        message->initial_id = (ULONG)prefs->edited.screen_mode.display_id;
        message->initial_width = (ULONG)prefs->edited.screen_mode.width;
        message->initial_height = (ULONG)prefs->edited.screen_mode.height;
        message->initial_depth = (ULONG)prefs->edited.screen_mode.depth;
    } else {
        /* Start from the screen the user is looking at. */
        message->initial_id = GetVPModeID(&prefs->window->WScreen->ViewPort);
        message->initial_width = (ULONG)prefs->window->WScreen->Width;
        message->initial_height = (ULONG)prefs->window->WScreen->Height;
        message->initial_depth = GetBitMapAttr(prefs->window->WScreen->RastPort.BitMap, BMA_DEPTH);
    }
    tags[0].ti_Tag = NP_Entry;
    tags[0].ti_Data = (ULONG)mode_entry;
    tags[1].ti_Tag = NP_StackSize;
    tags[1].ti_Data = 16384UL;
    tags[2].ti_Tag = NP_Name;
    tags[2].ti_Data = (ULONG)mode_process_name;
    tags[3].ti_Tag = TAG_DONE;
    tags[3].ti_Data = 0UL;
    process = CreateNewProc(tags);
    if (process == NULL) {
        FreeVec(message);
        oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_MEMORY));
        log_line(prefs, "SCREENMODE_NOREQUEST");
        return;
    }
    /* The process waits for this message before it does anything. */
    PutMsg(&process->pr_MsgPort, &message->message);
    prefs->mode_message = message;
    log_line(prefs, "SCREENMODE_REQUESTER");
}

/* The requester's answer (its process is gone): into the edited model. */
static void take_screen_mode(oc_prefs_window *prefs)
{
    oc_prefs_mode_message *message;
    oc_screen_mode picked;
    int status;
    char line[96];
    if (prefs->mode_port == NULL || prefs->mode_message == NULL) return;
    message = (oc_prefs_mode_message *)GetMsg(prefs->mode_port);
    if (message == NULL) return;
    status = message->status;
    oc_screen_mode_clear(&picked);
    picked.set = 1;
    picked.display_id = (unsigned long)message->display_id;
    picked.width = (unsigned long)message->width;
    picked.height = (unsigned long)message->height;
    picked.depth = (unsigned int)message->depth;
    FreeVec(message);
    prefs->mode_message = NULL;
    if (status == OC_PREFS_MODE_NO_ASL) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_NO_ASL));
        log_line(prefs, "SCREENMODE_NOASL");
        return;
    }
    if (status == OC_PREFS_MODE_NO_REQUEST) {
        oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_MEMORY));
        log_line(prefs, "SCREENMODE_NOREQUEST");
        log_state(prefs, "screenmode");
        return;
    }
    log_line(prefs, status == OC_PREFS_MODE_PICKED ? "SCREENMODE_RETURN_OK"
        : "SCREENMODE_RETURN_NO");
    if (status == OC_PREFS_MODE_PICKED) {
        if (prefs->window == NULL) {
            /* Only at exit (oc_prefs_mode_finish after a close): no model. */
            log_line(prefs, "SCREENMODE_DROPPED");
        } else if (oc_screen_mode_plausible(&picked)) {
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
        log_line(prefs, status == OC_PREFS_MODE_CANCELLED ? "SCREENMODE_CANCEL"
            : "SCREENMODE_FAILED");
    }
    log_state(prefs, "screenmode");
}

int oc_prefs_mode_open(const oc_prefs_window *prefs)
{
    return prefs->mode_message != NULL;
}

void oc_prefs_mode_finish(oc_prefs_window *prefs)
{
    /* The requester's code is ours: never unload it under a running one. */
    while (prefs->mode_message != NULL) {
        WaitPort(prefs->mode_port);
        take_screen_mode(prefs);
    }
    if (prefs->mode_port != NULL) DeleteMsgPort(prefs->mode_port);
    prefs->mode_port = NULL;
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

/* The same for a radio button group's selected button (1.0.20). */
static void set_radio(oc_prefs_window *prefs, unsigned int page, unsigned int id, unsigned int value)
{
    struct Gadget *gadget;
    gadget = (struct Gadget *)prefs->gadgets[id];
    if (gadget == NULL || prefs->window == NULL) return;
    SetGadgetAttrs(gadget, prefs->window, NULL, RADIOBUTTON_Selected, (ULONG)value, TAG_END);
    if (page == prefs->shown_page) RefreshGList(gadget, prefs->window, NULL, 1L);
}

/* The radio button of the scrollback default (1000 for any other count). */
static unsigned int term_lines_button(unsigned int lines)
{
    int index;
    index = oc_config_term_lines_index(lines);
    if (index < 0) index = oc_config_term_lines_index(OC_CONFIG_TERM_LINES_DEFAULT);
    return (unsigned int)index;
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
    }
    /* #124: wherever the hotkeys are (oc_prefs_window.hotkey_page). */
    if (page == prefs->hotkey_page) {
        copy_text(prefs->hotkey_text, sizeof(prefs->hotkey_text), prefs->edited.shot.hotkey);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_SHOT_HOTKEY], prefs->window, NULL,
            STRINGA_TextVal, prefs->hotkey_text, TAG_END);
        copy_text(prefs->hotkey_screen_text, sizeof(prefs->hotkey_screen_text),
            prefs->edited.shot.hotkey_screen);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_SHOT_HOTKEY_SCREEN], prefs->window, NULL,
            STRINGA_TextVal, prefs->hotkey_screen_text, TAG_END);
        copy_text(prefs->hotkey_window_text, sizeof(prefs->hotkey_window_text),
            prefs->edited.shot.hotkey_window);
        SetGadgetAttrs(prefs->gadgets[OC_PREFS_GID_SHOT_HOTKEY_WINDOW], prefs->window, NULL,
            STRINGA_TextVal, prefs->hotkey_window_text, TAG_END);
        set_checkbox(prefs, page, OC_PREFS_GID_SHOT_HOTKEY_ON,
            prefs->edited.shot.hotkey_enabled);
    }
    if (page == OC_PREFS_PAGE_APPEARANCE) {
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
    } else if (page == OC_PREFS_PAGE_TERMINAL) {
        set_radio(prefs, page, OC_PREFS_GID_TERM_LINES, term_lines_button(prefs->edited.term_lines));
        set_radio(prefs, page, OC_PREFS_GID_TERM_COLOURS,
            prefs->edited.term_colours < OC_CONFIG_TERM_COLOURS ? prefs->edited.term_colours : 0U);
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

/* A hotkey field as typed, without leading/trailing blanks ("" off). */
static void copy_hotkey(char *output, size_t capacity, const char *text)
{
    size_t start;
    size_t end;
    if (text == NULL) text = "";
    start = 0U;
    while (text[start] == ' ') start++;
    end = strlen(text);
    while (end > start && text[end - 1U] == ' ') end--;
    if (end - start >= capacity) end = start + capacity - 1U;
    memcpy(output, text + start, end - start);
    output[end - start] = '\0';
}

/* Every given key is one, and no two are the same (status and proof log
 * say which); 1 when the hotkeys may be used as they are. */
static int hotkeys_valid(oc_prefs_window *prefs)
{
    static const unsigned long labels[OC_SHOT_MODES] = {
        MSG_SHOT_HOTKEY_SCREEN, MSG_SHOT_HOTKEY_WINDOW, MSG_SHOT_HOTKEY_RECT
    };
    unsigned int i;
    unsigned int j;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        oc_shot_mode mode;
        const char *key;
        mode = oc_shot_hotkey_order[i];
        key = oc_shot_options_hotkey(&prefs->edited.shot, mode);
        if (key[0] == '\0') continue;
        if (oc_shot_cx_hotkey_valid(key) == 0) {
            char text[OC_PREFS_STATUS_CAPACITY];
            (void)oc_text_format(text, sizeof(text), MSG_SHOT_HOTKEY_INVALID_KEY,
                oc_text(labels[mode]), NULL);
            oc_prefs_status(prefs, text);
            log_line(prefs, "PREFS_INVALID hotkey");
            return 0;
        }
        for (j = 0U; j < i; j++) {
            const char *before;
            before = oc_shot_options_hotkey(&prefs->edited.shot, oc_shot_hotkey_order[j]);
            if (before[0] != '\0' && oc_shot_cx_hotkey_same(before, key)) {
                oc_prefs_status(prefs, oc_text(MSG_SHOT_HOTKEY_SAME));
                log_line(prefs, "PREFS_INVALID hotkey same");
                return 0;
            }
        }
    }
    return 1;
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
        /* The edit hook keeps token_text; the gadget only holds its mask.
         * Clear text in the gadget is taken over when it can be told apart
         * (else the token is wiped), wiped from the gadget's buffer and
         * masked again. */
        {
            char *shown;
            int synced;
            shown = (char *)string_value(prefs, OC_PREFS_GID_CON_TOKEN);
            token_lock();
            synced = oc_secret_field_sync(prefs->token_text, sizeof(prefs->token_text), shown);
            if (synced != 0 && shown[0] != '\0') oc_secret_field_wipe(shown, strlen(shown));
            token_unlock();
            if (synced != 0) show_token_mask(prefs);
        }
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
    }
    if (page == prefs->hotkey_page) {
        prefs->edited.shot.hotkey_enabled =
            checkbox_value(prefs, OC_PREFS_GID_SHOT_HOTKEY_ON);
        copy_hotkey(prefs->edited.shot.hotkey, sizeof(prefs->edited.shot.hotkey),
            string_value(prefs, OC_PREFS_GID_SHOT_HOTKEY));
        copy_hotkey(prefs->edited.shot.hotkey_screen, sizeof(prefs->edited.shot.hotkey_screen),
            string_value(prefs, OC_PREFS_GID_SHOT_HOTKEY_SCREEN));
        copy_hotkey(prefs->edited.shot.hotkey_window, sizeof(prefs->edited.shot.hotkey_window),
            string_value(prefs, OC_PREFS_GID_SHOT_HOTKEY_WINDOW));
    }
    if (page == OC_PREFS_PAGE_APPEARANCE) {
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
    } else if (page == OC_PREFS_PAGE_TERMINAL) {
        ULONG value;
        value = (ULONG)term_lines_button(prefs->edited.term_lines);
        GetAttr(RADIOBUTTON_Selected, (Object *)prefs->gadgets[OC_PREFS_GID_TERM_LINES], &value);
        if (value < OC_CONFIG_TERM_LINE_CHOICES)
            prefs->edited.term_lines = oc_config_term_lines_choice((unsigned int)value);
        value = (ULONG)prefs->edited.term_colours;
        GetAttr(RADIOBUTTON_Selected, (Object *)prefs->gadgets[OC_PREFS_GID_TERM_COLOURS], &value);
        if (value < OC_CONFIG_TERM_COLOURS) prefs->edited.term_colours = (unsigned int)value;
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

static const unsigned long tab_titles[OC_PREFS_PAGES] = {
    MSG_TAB_CONNECTION, MSG_TAB_GATEWAYS, MSG_TAB_AMIGA, MSG_TAB_CHAT, MSG_TAB_DISPLAY,
    MSG_TAB_TERMINAL, MSG_TAB_ABOUT
};

/* The tab titles' fallback font (#63): topaz 8 is in ROM, always there. */
static struct TextAttr tab_fallback_font = {
    (STRPTR)"topaz.font", 8, FS_NORMAL, FPF_ROMFONT
};

/*
 * The current status into its gadget. In the compact row (#63) the gadget
 * is narrower than the status texts can be, so the text is cut at the last
 * character that fits (in the window's topaz 8, a frame's room kept); the
 * log keeps the whole text. Elsewhere it is shown as it is.
 */
#define STATUS_FRAME_ROOM 12L
static void show_status(oc_prefs_window *prefs)
{
    struct Gadget *gadget;
    char *text;
    gadget = prefs->gadgets[OC_PREFS_GID_STATUS];
    if (prefs->window == NULL || gadget == NULL) return;
    text = prefs->status[prefs->status_index];
    if (prefs->compact_status) {
        struct TextFont *font;
        struct TextExtent extent;
        struct RastPort rp;
        ULONG fits;
        LONG room;
        size_t length;
        room = (LONG)gadget->Width - STATUS_FRAME_ROOM;
        length = strlen(text);
        font = OpenFont(&tab_fallback_font);
        if (font != NULL && length > 0U) {
            InitRastPort(&rp);
            SetFont(&rp, font);
            fits = room > 0L ? TextFit(&rp, (STRPTR)text, (UWORD)length, &extent, NULL, 1L,
                (UWORD)room, (UWORD)32767) : 0UL;
            if ((size_t)fits < length) text[fits] = '\0';
        }
        if (font != NULL) CloseFont(font);
    }
    SetGadgetAttrs(gadget, prefs->window, NULL, GA_Text, (ULONG)text, TAG_END);
}

/*
 * Proof line (#63) once the window is open: its real borders and whether
 * the lowest gadget row (Save/Use/Cancel, status) ends above the bottom
 * border: "PREFS_FIT <bottom> <inner bottom> <over> <border bottom>".
 */
static void log_fit(oc_prefs_window *prefs)
{
    static const unsigned int lowest[] = {
        OC_PREFS_GID_SAVE, OC_PREFS_GID_USE, OC_PREFS_GID_CANCEL, OC_PREFS_GID_STATUS
    };
    char line[80];
    long bottom;
    long inner;
    unsigned int i;
    bottom = 0L;
    for (i = 0U; i < sizeof(lowest) / sizeof(lowest[0]); i++) {
        const struct Gadget *gadget = prefs->gadgets[lowest[i]];
        if (gadget != NULL && (long)gadget->TopEdge + (long)gadget->Height > bottom)
            bottom = (long)gadget->TopEdge + (long)gadget->Height;
    }
    inner = (long)prefs->window->Height - (long)prefs->window->BorderBottom;
    copy_text(line, sizeof(line), "PREFS_FIT ");
    append_number(line, sizeof(line), (unsigned long)bottom);
    strcat(line, " ");
    append_number(line, sizeof(line), (unsigned long)(inner > 0L ? inner : 0L));
    strcat(line, " ");
    append_number(line, sizeof(line), (unsigned long)(bottom > inner ? bottom - inner : 0L));
    strcat(line, " ");
    append_number(line, sizeof(line), (unsigned long)prefs->window->BorderBottom);
    log_line(prefs, line);
}

static void tab_title_widths(struct RastPort *rp, unsigned long *widths)
{
    unsigned int i;
    for (i = 0U; i < OC_PREFS_PAGES; i++) {
        const char *title = oc_text(tab_titles[i]);
        widths[i] = (unsigned long)TextLength(rp, (STRPTR)title, (UWORD)strlen(title));
    }
}

/*
 * Width the tab row needs in the screen font: every title plus the tab's
 * frame and spacing (about 20 pixels measured), and the row's ends.
 * 1.0.20's seventh tab did not fit a PAL window otherwise. A screen font
 * too wide for all seven tabs on the screen gives the titles topaz 8
 * (#63, oc_screen_tab_row), instead of losing the last ones. With the
 * whole window in topaz 8 (whole) the row is measured in topaz.
 */
static void tab_row_prepare(oc_prefs_window *prefs, struct Screen *screen, int whole)
{
    unsigned long screen_widths[OC_PREFS_PAGES];
    unsigned long fallback_widths[OC_PREFS_PAGES];
    unsigned long min_width;
    unsigned long room;
    struct TextFont *font;
    struct RastPort rp;
    int fallback;
    tab_title_widths(&screen->RastPort, screen_widths);
    fallback = 0;
    font = OpenFont(&tab_fallback_font);
    if (font != NULL) {
        InitRastPort(&rp);
        SetFont(&rp, font);
        tab_title_widths(&rp, fallback_widths);
        CloseFont(font);
        fallback = 1;
    }
    min_width = 0UL;
    room = screen->Width > 0 ? (unsigned long)screen->Width : 0UL;
    if (whole && fallback) {
        (void)oc_screen_tab_row(fallback_widths, NULL, OC_PREFS_PAGES, room, &min_width);
        prefs->tab_fallback_font = 1;
    } else {
        prefs->tab_fallback_font = oc_screen_tab_row(screen_widths,
            fallback ? fallback_widths : NULL, OC_PREFS_PAGES, room, &min_width);
    }
    prefs->tab_min_width = (WORD)(min_width > 0x7fffUL ? 0x7fffUL : min_width);
    /* For the font proofs: the row took the fallback font. */
    if (prefs->tab_fallback_font) log_line(prefs, "PREFS_TABS_TOPAZ");
}

/*
 * The window borders around the layout (#63): the title bar in the screen
 * font, the side borders and the sizing gadget, which goes into the bottom
 * border (WA_SizeBBottom; AmigaOS 3.2 measured 10 lines there, while
 * WBorBottom says 2 and the right border stays WBorRight wide).
 */
static void window_borders(struct Screen *screen, unsigned long *width, unsigned long *height)
{
    struct DrawInfo *info;
    Object *size;
    ULONG size_height;
    unsigned long bottom;
    size_height = 0UL;
    info = GetScreenDrawInfo(screen);
    if (info != NULL) {
        size = NewObject(NULL, (STRPTR)"sysiclass",
            SYSIA_DrawInfo, (ULONG)info,
            SYSIA_Which, SIZEIMAGE,
            SYSIA_Size, (screen->Flags & SCREENHIRES) != 0U ? SYSISIZE_MEDRES : SYSISIZE_LOWRES,
            TAG_END);
        if (size != NULL) {
            GetAttr(IA_Height, size, &size_height);
            DisposeObject(size);
        }
        FreeScreenDrawInfo(screen, info);
    }
    bottom = (unsigned long)(screen->WBorBottom > 0 ? screen->WBorBottom : 0);
    if (size_height > bottom) bottom = size_height;
    *width = (unsigned long)(screen->WBorLeft > 0 ? screen->WBorLeft : 0) +
        (unsigned long)(screen->WBorRight > 0 ? screen->WBorRight : 0);
    *height = (unsigned long)(screen->WBorTop > 0 ? screen->WBorTop : 0) +
        (unsigned long)(screen->Font != NULL ? screen->Font->ta_YSize : 8U) + 1UL + bottom;
}

/* The window object's whole minimum size in font (#63); 0 when unknown. */
static int window_need(oc_prefs_window *prefs, struct Screen *screen,
    const struct TextAttr *attr, unsigned long *width, unsigned long *height)
{
    struct LayoutLimits limits;
    struct TextFont *font;
    unsigned long border_width;
    unsigned long border_height;
    *width = 0UL;
    *height = 0UL;
    if (prefs->root_layout == NULL || attr == NULL) return 0;
    font = OpenFont((struct TextAttr *)attr);
    if (font == NULL) return 0;
    memset(&limits, 0, sizeof(limits));
    LayoutLimits((struct Gadget *)prefs->root_layout, &limits, font, screen);
    CloseFont(font);
    if (limits.MinWidth == 0U || limits.MinHeight == 0U) return 0;
    window_borders(screen, &border_width, &border_height);
    *width = (unsigned long)limits.MinWidth + border_width;
    *height = (unsigned long)limits.MinHeight + border_height;
    return 1;
}

static void log_font(oc_prefs_window *prefs, const char *what, unsigned long width,
    unsigned long height)
{
    /* "PREFS_FONT_SCREEN <width> <height>" (with borders). */
    char line[64];
    copy_text(line, sizeof(line) - 24U, what);
    strcat(line, " ");
    append_number(line, sizeof(line), width);
    strcat(line, " ");
    append_number(line, sizeof(line), height);
    log_line(prefs, line);
}

static Object *create_prefs_window(oc_prefs_window *prefs, struct Screen *screen,
    unsigned int start_page);

/*
 * #63: a wider or taller screen font can make the whole window (not only
 * its tab row) larger than a PAL 640 x 256 screen. Measured in both
 * directions with the screen font; when it does not fit, the same layout
 * is built in topaz 8 (in ROM, always there) and kept only when it fits
 * better (oc_screen_prefs_font). Nothing else of the layout changes.
 * Returns the window object to open (NULL: none could be built).
 */
/* The layout variant (OC_SCREEN_PREFS_*) the next create_prefs_window builds. */
static void layout_variant(oc_prefs_window *prefs, struct Screen *screen, unsigned int variant)
{
    prefs->window_fallback_font = variant != OC_SCREEN_PREFS_SCREEN;
    prefs->compact_status = oc_screen_prefs_status_beside(variant);
    prefs->hotkey_page = oc_screen_prefs_hotkeys_apart(variant)
        ? OC_PREFS_PAGE_APPEARANCE : OC_PREFS_PAGE_CHAT;
    tab_row_prepare(prefs, screen, prefs->window_fallback_font);
}

/*
 * 1.0.22 #63: with a tall screen font even the topaz 8 window can pass a
 * PAL screen, its title bar staying in the screen font (Times 18: 7 lines
 * too many, Save/Use/Cancel half in the bottom border). The last resort,
 * OC_SCREEN_PREFS_COMPACT, saves the status row. Each variant is built and
 * measured in turn until one fits (oc_screen_prefs_layout); when none
 * does, the least overflowing one is built again and opened.
 */
static Object *choose_window_font(oc_prefs_window *prefs, struct Screen *screen,
    unsigned int start_page)
{
    static const char *const names[OC_SCREEN_PREFS_LAYOUTS] = {
        "PREFS_FONT_SCREEN", "PREFS_FONT_TOPAZ", "PREFS_FONT_COMPACT", "PREFS_FONT_SHORT"
    };
    unsigned long widths[OC_SCREEN_PREFS_LAYOUTS];
    unsigned long heights[OC_SCREEN_PREFS_LAYOUTS];
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned int variant;
    unsigned int best;
    Object *object;
    screen_width = screen->Width > 0 ? (unsigned long)screen->Width : 0UL;
    screen_height = screen->Height > 0 ? (unsigned long)screen->Height : 0UL;
    memset(widths, 0, sizeof(widths));
    memset(heights, 0, sizeof(heights));
    layout_variant(prefs, screen, OC_SCREEN_PREFS_SCREEN);
    object = create_prefs_window(prefs, screen, start_page);
    if (object == NULL || screen->Font == NULL ||
        !window_need(prefs, screen, screen->Font, &widths[0], &heights[0]))
        return object;
    for (variant = OC_SCREEN_PREFS_SCREEN;; ) {
        if (variant != OC_SCREEN_PREFS_SCREEN && object != NULL)
            (void)window_need(prefs, screen, &tab_fallback_font, &widths[variant], &heights[variant]);
        log_font(prefs, names[variant], widths[variant], heights[variant]);
        if (object != NULL && (widths[variant] != 0UL || heights[variant] != 0UL) &&
            widths[variant] <= screen_width && heights[variant] <= screen_height) {
            prefs->window_need_width = widths[variant];
            prefs->window_need_height = heights[variant];
            return object;
        }
        /* Built again: the gadget pointers then are the new ones. */
        if (object != NULL) DisposeObject(object);
        object = NULL;
        if (++variant >= OC_SCREEN_PREFS_LAYOUTS) break;
        layout_variant(prefs, screen, variant);
        object = create_prefs_window(prefs, screen, start_page);
    }
    /* Nothing fits: the least overflowing one. */
    best = oc_screen_prefs_layout(screen_width, screen_height, widths, heights,
        OC_SCREEN_PREFS_LAYOUTS);
    if (best == OC_SCREEN_PREFS_SCREEN) log_line(prefs, "PREFS_FONT_SCREEN_KEPT");
    log_font(prefs, "PREFS_LAYOUT_OVER", (unsigned long)best, heights[best]);
    layout_variant(prefs, screen, best);
    prefs->window_need_width = widths[best];
    prefs->window_need_height = heights[best];
    object = create_prefs_window(prefs, screen, start_page);
    if (object == NULL && best != OC_SCREEN_PREFS_SCREEN) {
        /* The smaller variant could not be built again: the screen font. */
        layout_variant(prefs, screen, OC_SCREEN_PREFS_SCREEN);
        prefs->window_need_width = widths[0];
        prefs->window_need_height = heights[0];
        object = create_prefs_window(prefs, screen, start_page);
    }
    return object;
}

/*
 * #124: the five screenshot hotkey rows (switch, rectangle, screen and
 * window key, hint) and the labels of the three keys (hk_label[0] and [4]
 * stay NULL), with the same attributes they had inline on the Chat page.
 * 0 (nothing left over) when one could not be made.
 */
static int make_hotkey_rows(oc_prefs_window *prefs, Object **hk, Object **hk_label)
{
    static const unsigned long key_ids[3] = {
        OC_PREFS_GID_SHOT_HOTKEY, OC_PREFS_GID_SHOT_HOTKEY_SCREEN, OC_PREFS_GID_SHOT_HOTKEY_WINDOW
    };
    static const unsigned long key_labels[3] = {
        MSG_SHOT_HOTKEY_RECT, MSG_SHOT_HOTKEY_SCREEN, MSG_SHOT_HOTKEY_WINDOW
    };
    char *key_texts[3];
    unsigned int i;
    key_texts[0] = prefs->hotkey_text;
    key_texts[1] = prefs->hotkey_screen_text;
    key_texts[2] = prefs->hotkey_window_text;
    for (i = 0U; i < OC_PREFS_HOTKEY_ROWS; i++) {
        hk[i] = NULL;
        hk_label[i] = NULL;
    }
    hk[0] = CheckBoxObject,
        GA_ID, OC_PREFS_GID_SHOT_HOTKEY_ON,
        GA_Selected, (ULONG)(prefs->edited.shot.hotkey_enabled != 0),
        GA_RelVerify, TRUE,
        GA_Text, oc_text(MSG_SHOT_HOTKEY_ENABLE),
    CheckBoxEnd;
    prefs->gadgets[OC_PREFS_GID_SHOT_HOTKEY_ON] = (struct Gadget *)hk[0];
    for (i = 0U; i < 3U; i++) {
        hk[i + 1U] = StringObject,
            GA_ID, key_ids[i],
            GA_RelVerify, TRUE,
            GA_TabCycle, TRUE,
            STRINGA_TextVal, key_texts[i],
            STRINGA_MaxChars, OC_SHOT_HOTKEY_CAPACITY - 1U,
        StringEnd;
        prefs->gadgets[key_ids[i]] = (struct Gadget *)hk[i + 1U];
        hk_label[i + 1U] = LabelObject, LABEL_Text, oc_text(key_labels[i]), LabelEnd;
    }
    hk[4] = ButtonObject,
        GA_ReadOnly, TRUE,
        GA_Text, oc_text(MSG_SHOT_HOTKEY_EMPTY_HINT),
    ButtonEnd;
    for (i = 0U; i < OC_PREFS_HOTKEY_ROWS; i++) {
        if (hk[i] == NULL || (i >= 1U && i <= 3U && hk_label[i] == NULL)) break;
    }
    if (i == OC_PREFS_HOTKEY_ROWS) return 1;
    for (i = 0U; i < OC_PREFS_HOTKEY_ROWS; i++) {
        if (hk[i] != NULL) DisposeObject(hk[i]);
        if (hk_label[i] != NULL) DisposeObject(hk_label[i]);
        hk[i] = NULL;
        hk_label[i] = NULL;
    }
    prefs->gadgets[OC_PREFS_GID_SHOT_HOTKEY_ON] = NULL;
    for (i = 0U; i < 3U; i++) prefs->gadgets[key_ids[i]] = NULL;
    return 0;
}

static Object *create_prefs_window(oc_prefs_window *prefs, struct Screen *screen,
    unsigned int start_page)
{
    Object *status;
    ULONG own_row;
    ULONG button_row;
    /* #124: the screenshot hotkey rows, built here so that they can go to
     * the Chat page (as always) or, in the short variant, to the
     * Appearance page; each tag pair below names its page. */
    Object *hk[OC_PREFS_HOTKEY_ROWS];
    Object *hk_label[OC_PREFS_HOTKEY_ROWS];
    ULONG chat_add;
    ULONG chat_weight;
    ULONG chat_label;
    ULONG look_add;
    ULONG look_weight;
    ULONG look_label;
    int on_chat;
    /* #63: one status gadget, in its own row or (compact) beside the
     * buttons; there it starts empty so its text cannot widen the row,
     * and gets the text cut to its width once the window is open. */
    status = ButtonObject,
        GA_ID, OC_PREFS_GID_STATUS,
        GA_ReadOnly, TRUE,
        GA_Text, prefs->compact_status ? (STRPTR)"" : (STRPTR)prefs->status[prefs->status_index],
    ButtonEnd;
    prefs->gadgets[OC_PREFS_GID_STATUS] = (struct Gadget *)status;
    if (status == NULL) return NULL;
    if (!make_hotkey_rows(prefs, hk, hk_label)) {
        DisposeObject(status);
        prefs->gadgets[OC_PREFS_GID_STATUS] = NULL;
        return NULL;
    }
    on_chat = prefs->hotkey_page == OC_PREFS_PAGE_CHAT;
    chat_add = on_chat ? LAYOUT_AddChild : TAG_IGNORE;
    chat_weight = on_chat ? CHILD_WeightedHeight : TAG_IGNORE;
    chat_label = on_chat ? CHILD_Label : TAG_IGNORE;
    look_add = on_chat ? TAG_IGNORE : LAYOUT_AddChild;
    look_weight = on_chat ? TAG_IGNORE : CHILD_WeightedHeight;
    look_label = on_chat ? TAG_IGNORE : CHILD_Label;
    own_row = prefs->compact_status ? TAG_IGNORE : LAYOUT_AddChild;
    button_row = prefs->compact_status ? LAYOUT_AddChild : TAG_IGNORE;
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
        /* #63: where window_borders counts it (as 3.2 places it anyway). */
        WA_SizeBBottom, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        /* #63: the whole window in topaz 8 when the screen font is too big. */
        prefs->window_fallback_font ? WINDOW_TextAttr : TAG_IGNORE, (ULONG)&tab_fallback_font,
        WINDOW_ParentGroup, prefs->root_layout = VGroupObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, FALSE,
            LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_TABS] = ClickTabObject,
                GA_ID, OC_PREFS_GID_TABS,
                GA_RelVerify, TRUE,
                CLICKTAB_Labels, &prefs->tabs,
                prefs->tab_fallback_font ? GA_TextAttr : TAG_IGNORE,
                    (ULONG)&tab_fallback_font,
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
                            STRINGA_TextVal, prefs->token_mask,
                            STRINGA_MaxChars, OC_PREFS_TOKEN_CAPACITY - 1U,
                            STRINGA_EditHook, &prefs->token_hook,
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
                        LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_NODE_EXEC_STATE] = ButtonObject,
                            GA_ID, OC_PREFS_GID_NODE_EXEC_STATE,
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
                    /* Chat. The tallest page: with it the window is 254 of
                     * PAL's 256 lines (1.0.20 German locale proof, #63).
                     * No further row fits here; a new setting goes to
                     * another page or replaces a row. On NTSC 640 x 200
                     * (#124) its hotkey rows go to Appearance; that page
                     * then has room for no further row either. */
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
                        /* The global screenshot hotkeys (Commodities
                         * input descriptions, checked on Use/Save): one
                         * switch for all, one key per mode (0.9.37); an
                         * empty key is off. Built in make_hotkey_rows;
                         * here unless the short variant (#124). */
                        chat_add, (ULONG)hk[0],
                        chat_weight, 0,
                        chat_add, (ULONG)hk[1],
                        chat_weight, 0,
                        chat_label, (ULONG)hk_label[1],
                        chat_add, (ULONG)hk[2],
                        chat_weight, 0,
                        chat_label, (ULONG)hk_label[2],
                        chat_add, (ULONG)hk[3],
                        chat_weight, 0,
                        chat_label, (ULONG)hk_label[3],
                        chat_add, (ULONG)hk[4],
                        chat_weight, 0,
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
                        /* #124 short variant: the screenshot hotkeys. */
                        look_add, (ULONG)hk[0],
                        look_weight, 0,
                        look_add, (ULONG)hk[1],
                        look_weight, 0,
                        look_label, (ULONG)hk_label[1],
                        look_add, (ULONG)hk[2],
                        look_weight, 0,
                        look_label, (ULONG)hk_label[2],
                        look_add, (ULONG)hk[3],
                        look_weight, 0,
                        look_label, (ULONG)hk_label[3],
                        look_add, (ULONG)hk[4],
                        look_weight, 0,
                    EndGroup,
                    /* Terminal (1.0.20): the defaults of new terminal
                     * windows; open ones keep their own (their Settings
                     * menu, Restore defaults). */
                    PAGE_Add, VGroupObject,
                        LAYOUT_SpaceOuter, TRUE,
                        LAYOUT_AddChild, HGroupObject,
                            LAYOUT_SpaceInner, TRUE,
                            LAYOUT_AddChild, VGroupObject,
                                LAYOUT_BevelStyle, BVS_GROUP,
                                LAYOUT_SpaceOuter, TRUE,
                                LAYOUT_Label, oc_text(MSG_TERM_MENU_LINES),
                                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_TERM_LINES] = RadioButtonObject,
                                    GA_ID, OC_PREFS_GID_TERM_LINES,
                                    GA_RelVerify, TRUE,
                                    RADIOBUTTON_Labels, &prefs->term_line_nodes,
                                    RADIOBUTTON_Selected, (ULONG)term_lines_button(prefs->edited.term_lines),
                                RadioButtonEnd,
                                CHILD_WeightedHeight, 0,
                            EndGroup,
                            LAYOUT_AddChild, VGroupObject,
                                LAYOUT_BevelStyle, BVS_GROUP,
                                LAYOUT_SpaceOuter, TRUE,
                                LAYOUT_Label, oc_text(MSG_TERM_MENU_COLOURS),
                                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_TERM_COLOURS] = RadioButtonObject,
                                    GA_ID, OC_PREFS_GID_TERM_COLOURS,
                                    GA_RelVerify, TRUE,
                                    RADIOBUTTON_Labels, &prefs->term_colour_nodes,
                                    RADIOBUTTON_Selected, (ULONG)(prefs->edited.term_colours <
                                        OC_CONFIG_TERM_COLOURS ? prefs->edited.term_colours : 0U),
                                RadioButtonEnd,
                                CHILD_WeightedHeight, 0,
                            EndGroup,
                        EndGroup,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_TERM_NEW),
                        ButtonEnd,
                        CHILD_WeightedHeight, 0,
                        LAYOUT_AddChild, ButtonObject,
                            GA_ReadOnly, TRUE,
                            GA_Text, oc_text(MSG_PREFS_TERM_OPEN),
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
            /* clicktab.gadget leaves out tabs that do not fit; its own
             * minimum does not cover the whole row, so ask for it. */
            CHILD_MinWidth, prefs->tab_min_width,
            own_row, (ULONG)status,
            prefs->compact_status ? TAG_IGNORE : CHILD_WeightedHeight, 0,
            LAYOUT_AddChild, HGroupObject,
                button_row, (ULONG)status,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_SAVE] = ButtonObject,
                    GA_ID, OC_PREFS_GID_SAVE,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_SAVE),
                ButtonEnd,
                prefs->compact_status ? CHILD_WeightedWidth : TAG_IGNORE, 0,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_USE] = ButtonObject,
                    GA_ID, OC_PREFS_GID_USE,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_USE),
                ButtonEnd,
                prefs->compact_status ? CHILD_WeightedWidth : TAG_IGNORE, 0,
                LAYOUT_AddChild, prefs->gadgets[OC_PREFS_GID_CANCEL] = ButtonObject,
                    GA_ID, OC_PREFS_GID_CANCEL,
                    GA_RelVerify, TRUE,
                    GA_Text, oc_text(MSG_PREFS_CANCEL),
                ButtonEnd,
                prefs->compact_status ? CHILD_WeightedWidth : TAG_IGNORE, 0,
            EndGroup,
            CHILD_WeightedHeight, 0,
        EndGroup,
    EndWindow;
}

/* This radiobutton revision frees nodes one by one too. */
static void free_radio_nodes(struct List *list)
{
    struct Node *node;
    while ((node = RemHead(list)) != NULL) FreeRadioButtonNode(node);
    NewList(list);
}

/* The Terminal page's buttons: "256 lines" .. "10000 lines", then the
 * three colour schemes (the terminal menu's texts). */
static int make_term_nodes(oc_prefs_window *prefs)
{
    static const unsigned long colour_texts[OC_CONFIG_TERM_COLOURS] = {
        MSG_TERM_MENU_WORKBENCH, MSG_TERM_MENU_LIGHT, MSG_TERM_MENU_DARK
    };
    struct Node *node;
    unsigned int i;
    char number[12];
    for (i = 0U; i < OC_CONFIG_TERM_LINE_CHOICES; i++) {
        oc_text_format(prefs->term_line_text[i], sizeof(prefs->term_line_text[i]), MSG_TERM_MENU_LINES_N,
            oc_text_number(number, oc_config_term_lines_choice(i)), NULL);
        node = AllocRadioButtonNode(0UL, RBNA_Labels, (ULONG)prefs->term_line_text[i], TAG_DONE);
        if (node == NULL) return 0;
        AddTail(&prefs->term_line_nodes, node);
    }
    for (i = 0U; i < OC_CONFIG_TERM_COLOURS; i++) {
        node = AllocRadioButtonNode(0UL, RBNA_Labels, (ULONG)oc_text(colour_texts[i]), TAG_DONE);
        if (node == NULL) return 0;
        AddTail(&prefs->term_colour_nodes, node);
    }
    return 1;
}

/*
 * What oc_prefs_open made before a window exists, given back when it
 * fails: the About page's icon and DrawInfo (about_prepare), the tab,
 * radio and profile nodes (B-W18 #41). oc_prefs_close does nothing
 * without a window object, and the next open clears the structure.
 */
static void open_unwind(oc_prefs_window *prefs)
{
    about_release(prefs);
    free_tab_nodes(&prefs->tabs);
    free_radio_nodes(&prefs->term_line_nodes);
    free_radio_nodes(&prefs->term_colour_nodes);
    FreeListBrowserList(&prefs->profile_nodes);
    NewList(&prefs->tabs);
    NewList(&prefs->profile_nodes);
}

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
    struct MsgPort *kept_mode_port;
    struct oc_prefs_mode_message *kept_mode_message;
    char kept_path[sizeof(prefs->log_path)];
    if (!ClickTabBase || !CheckBoxBase || !PaletteBase || !IntegerBase || !ButtonBase ||
        !StringBase || !LayoutBase || !ListBrowserBase || !LabelBase ||
        !RadioButtonBase || !WindowBase) return 0;
    if (prefs->window != NULL) {
        /* Already open: bring it to the front. */
        WindowToFront(prefs->window);
        ActivateWindow(prefs->window);
        return 1;
    }
    kept_log = prefs->log_file;
    kept_mode_port = prefs->mode_port;
    kept_mode_message = prefs->mode_message;
    copy_text(kept_path, sizeof(kept_path), prefs->log_path);
    memset(prefs, 0, sizeof(*prefs));
    prefs->log_file = kept_log;
    /* The ScreenMode requester's port (and an answer still due) outlive a
     * close (B-W19 #42; the window cannot close while one is open). */
    prefs->mode_port = kept_mode_port;
    prefs->mode_message = kept_mode_message;
    copy_text(prefs->log_path, sizeof(prefs->log_path),
        log_path != NULL ? log_path : kept_path);
    NewList(&prefs->tabs);
    NewList(&prefs->profile_nodes);
    NewList(&prefs->term_line_nodes);
    NewList(&prefs->term_colour_nodes);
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
    prefs->hotkey_page = OC_PREFS_PAGE_CHAT;
    copy_text(prefs->pair_text, sizeof(prefs->pair_text),
        pair_state != NULL ? pair_state : oc_text(MSG_PAIR_UNKNOWN));
    copy_text(prefs->status[0], sizeof(prefs->status[0]),
        prefs->exec_known ? oc_text(MSG_READY) : oc_text(MSG_PREFS_NODE_PREFS_MISSING));
    exec_state_text(prefs, exec_mode);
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
    copy_text(prefs->hotkey_text, sizeof(prefs->hotkey_text), prefs->edited.shot.hotkey);
    copy_text(prefs->hotkey_screen_text, sizeof(prefs->hotkey_screen_text),
        prefs->edited.shot.hotkey_screen);
    copy_text(prefs->hotkey_window_text, sizeof(prefs->hotkey_window_text),
        prefs->edited.shot.hotkey_window);
    copy_text(prefs->device_name_text, sizeof(prefs->device_name_text),
        prefs->edited.device_name);
    for (i = 0U; i < OC_PREFS_PAGES; i++) {
        struct Node *node;
        node = AllocClickTabNode(
            TNA_Text, (ULONG)oc_text(tab_titles[i]),
            TNA_Number, (ULONG)i,
            TAG_DONE);
        if (node == NULL) {
            open_unwind(prefs);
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
            open_unwind(prefs);
            return 0;
        }
        AddTail(&prefs->profile_nodes, node);
    }
    if (!make_term_nodes(prefs)) {
        open_unwind(prefs);
        return 0;
    }
    tab_row_prepare(prefs, screen, 0);
    prefs->token_hook.h_Entry = (HOOKFUNC)HookEntry;
    prefs->token_hook.h_SubEntry = (HOOKFUNC)token_edit_hook;
    prefs->token_hook.h_Data = prefs;
    oc_secret_field_mask(prefs->token_mask, sizeof(prefs->token_mask), prefs->token_text);
    prefs->window_object = choose_window_font(prefs, screen, start_page);
    if (prefs->window_object == NULL ||
        (prefs->window = (struct Window *)RA_OpenWindow(prefs->window_object)) == NULL) {
        if (prefs->window_object != NULL) DisposeObject(prefs->window_object);
        prefs->window_object = NULL;
        open_unwind(prefs);
        return 0;
    }
    refresh_page(prefs, start_page);
    if (prefs->compact_status) {
        log_line(prefs, "PREFS_STATUS_BESIDE_BUTTONS");
        show_status(prefs);
    }
    log_fit(prefs);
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

/* Re-pair's two clicks (#45): 1 when this click confirms an armed one. */
static int repair_click(oc_prefs_window *prefs)
{
    oc_app_repair_confirm confirm;
    ULONG seconds;
    ULONG micros;
    int confirmed;
    seconds = 0UL;
    micros = 0UL;
    CurrentTime(&seconds, &micros);
    confirm.armed = prefs->repair_armed;
    confirm.since = prefs->repair_since;
    confirmed = oc_app_repair_click(&confirm, (unsigned long)seconds);
    prefs->repair_armed = confirm.armed;
    prefs->repair_since = confirm.since;
    return confirmed;
}

void oc_prefs_repair_disarm(oc_prefs_window *prefs)
{
    prefs->repair_armed = 0;
    prefs->repair_since = 0UL;
}

void oc_prefs_close(oc_prefs_window *prefs)
{
    oc_prefs_repair_disarm(prefs);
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
    free_radio_nodes(&prefs->term_line_nodes);
    free_radio_nodes(&prefs->term_colour_nodes);
    FreeListBrowserList(&prefs->profile_nodes);
    NewList(&prefs->tabs);
    NewList(&prefs->profile_nodes);
    /* The window and its hook are gone: nothing shares the token now. */
    oc_secret_field_wipe(prefs->token_text, sizeof(prefs->token_text));
    oc_secret_field_wipe(prefs->token_mask, sizeof(prefs->token_mask));
    /* The log stays open across reopen cycles; every line is flushed. */
    log_line(prefs, "PREFS_CLOSED");
}

unsigned long oc_prefs_sigmask(oc_prefs_window *prefs)
{
    ULONG mask;
    mask = 0UL;
    /* The ScreenMode requester's answer (B-W19 #42). */
    if (prefs->mode_port != NULL && prefs->mode_message != NULL)
        mask |= 1UL << prefs->mode_port->mp_SigBit;
    if (prefs->window_object != NULL) {
        ULONG window_mask;
        window_mask = 0UL;
        GetAttr(WINDOW_SigMask, prefs->window_object, &window_mask);
        mask |= window_mask;
    }
    return (unsigned long)mask;
}

/* While the ScreenMode requester is open the window stays (B-W19 #42):
 * 1 (with the status text) when that refuses action. */
static int mode_blocks(oc_prefs_window *prefs)
{
    if (prefs->mode_message == NULL) return 0;
    oc_prefs_status(prefs, oc_text(MSG_PREFS_ASL_OPEN));
    log_line(prefs, "SCREENMODE_BUSY");
    return 1;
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
    /* Hotkeys that are switched on must each name a key (asked of
     * commodities.library; without the library the start reports it),
     * and no two the same key (0.9.37). An empty key is off. */
    if (prefs->edited.shot.hotkey_enabled && !hotkeys_valid(prefs)) {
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
    /* First the ScreenMode requester's answer: a Use clicked right after
     * it then carries the chosen mode. */
    take_screen_mode(prefs);
    if (prefs->window_object == NULL) return OC_PREFS_ACTION_NONE;
    action = OC_PREFS_ACTION_NONE;
    while ((result = RA_HandleInput(prefs->window_object, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            oc_prefs_repair_disarm(prefs);
            if (mode_blocks(prefs)) break;
            if (action == OC_PREFS_ACTION_NONE) action = OC_PREFS_ACTION_CANCEL;
            break;
        case WMHI_NEWSIZE:
            write_geometry(prefs);
            break;
        case WMHI_MENUPICK:
            /* A menu choice in between disarms Re-pair as well (#45). */
            oc_prefs_repair_disarm(prefs);
            break;
        case WMHI_GADGETUP:
            /* Anything else done in between disarms Re-pair (#45). */
            if ((result & WMHI_GADGETMASK) != OC_PREFS_GID_CON_REPAIR) oc_prefs_repair_disarm(prefs);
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
                if (!repair_click(prefs)) {
                    oc_prefs_status(prefs,
                        oc_text(MSG_PREFS_REPAIR_CONFIRM));
                } else {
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
            case OC_PREFS_GID_TERM_LINES:
            case OC_PREFS_GID_TERM_COLOURS:
                /* New terminal windows only: Use or Save adopts it. */
                harvest_page(prefs, OC_PREFS_PAGE_TERMINAL);
                log_state(prefs, "terminal");
                break;
            case OC_PREFS_GID_USE:
                if (mode_blocks(prefs)) break;
                if (action == OC_PREFS_ACTION_NONE)
                    action = commit(prefs, OC_PREFS_ACTION_USE);
                break;
            case OC_PREFS_GID_SAVE:
                if (mode_blocks(prefs)) break;
                if (action == OC_PREFS_ACTION_NONE)
                    action = commit(prefs, OC_PREFS_ACTION_SAVE);
                break;
            case OC_PREFS_GID_CANCEL:
                if (mode_blocks(prefs)) break;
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
