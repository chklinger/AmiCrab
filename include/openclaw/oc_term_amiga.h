#ifndef OPENCLAW_OC_TERM_AMIGA_H
#define OPENCLAW_OC_TERM_AMIGA_H

#include <exec/types.h>
#include <intuition/screens.h>

#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_entropy_amiga.h"

/*
 * The Gateway terminal windows of the chat program (1.0.17).
 *
 * One click on the terminal icon of the chat window (or Project ->
 * Gateway terminal ...) opens a separate, resizable Intuition window on
 * the chat's screen with an interactive shell on the Gateway host: the
 * Gateway's own terminal.open PTY, never the Amiga's shell and never a
 * node's system.run. Up to OC_TERM_SLOTS windows run side by side, each
 * with its own session.
 *
 * Connection. The terminal uses the chat's Gateway profile, device
 * identity and stored device token; nothing is entered and nothing is
 * configured. It runs on a WebSocket of its own in a worker process of
 * its own (the chat's connection keeps operator.read and operator.write
 * only). Terminal methods need operator.admin: the first time, the
 * terminal connection files the Gateway's normal live scope upgrade of a
 * paired device (device.scopes.requestUpgrade) and the window shows the
 * approval command for the Gateway owner. Once approved
 * (device.scopes.waitUpgrade), the Gateway's new device token is stored
 * in place of the old one (oc_credstore_rotate) and marked as approved
 * (oc_term_grant.h); later terminal windows connect with operator.admin
 * directly. A rejection, an expired request and every refusal of the
 * Gateway (terminal switched off, local terminals disabled, sandboxed
 * agent, too many sessions) are shown in the window in plain words.
 *
 * Window. Fixed-width text in the system default font when it is
 * monospaced, otherwise topaz/8; VT100/xterm control functions
 * (oc_term_screen.h) with colours on the screen's pens (oc_term_pens.h);
 * scrollback with a scroller in the right border, the mouse wheel and
 * Shift+Up/Down; selection with the mouse, Copy and Paste through the
 * Amiga clipboard (menu Terminal); keyboard as oc_term_keys.h. A resize
 * goes to the PTY as terminal.resize. Closing the window closes its
 * session (terminal.close); the shell's exit or a lost connection leaves
 * the window open with a note until it is closed. Input is sent once and
 * never again after a lost connection; output is read only as fast as
 * the windows take it (bounded rings, the worker stops reading meanwhile).
 *
 * Settings (1.0.19, 1.0.20). The scrollback (256, 1000, 5000 or 10000
 * lines; default 1000) and the colours (Workbench, light or dark
 * background) a new window starts with are the defaults of the Terminal
 * page of the program's Settings window (TERMLINES=, TERMCOLOURS=; Save,
 * Use and Cancel as every page). A window takes them when it opens and
 * keeps them: later changes of the defaults reach only windows opened
 * after them. The Settings menu of a window changes that window only and
 * never the defaults or a file; Restore defaults gives it the defaults as
 * they are now. Each window's scrollback takes memory only as lines
 * arrive, from a pool of its own, and never below a reserve of free
 * memory (it then reuses its oldest lines).
 */

typedef struct oc_term_amiga oc_term_amiga;

typedef enum oc_term_open_result {
    OC_TERM_OPEN_OK = 0,
    OC_TERM_OPEN_ALL_IN_USE = 1,
    OC_TERM_OPEN_NO_MEMORY = 2,
    OC_TERM_OPEN_NO_WINDOW = 3,
    /* The chat's session key names an agent the Gateway would not take
     * as it is: no window, nothing sent (1.0.18). */
    OC_TERM_OPEN_NO_AGENT = 4,
    /* Terminal windows or their connection still belong to another
     * Gateway (a profile switch since they opened): no window (#6). */
    OC_TERM_OPEN_OTHER_GATEWAY = 5
} oc_term_open_result;

/* entropy (may be NULL) feeds the worker's randomness and takes the
 * terminal windows' key presses; log_path ("" = none) is TERMLOG=. */
oc_term_amiga *oc_term_amiga_new(oc_entropy_amiga *entropy, const char *log_path);

/* Opens one more window on screen for the chat's connection config. Its
 * terminal belongs to the agent of config->session_key ("agent:<id>:...",
 * oc_term_agent_of_session) for the whole life of the window; a key
 * without an agent leaves the owner to the Gateway (1.0.18). */
oc_term_open_result oc_term_amiga_open(oc_term_amiga *term, struct Screen *screen,
    const oc_chat_amiga_config *config);

/* The defaults (lines: a oc_config_term_lines_choice, colours:
 * oc_term_scheme; anything else: 1000 lines, Workbench) of the windows
 * opened from now on, and of Restore defaults. Open windows keep their
 * own settings (1.0.20). */
void oc_term_amiga_set_defaults(oc_term_amiga *term, unsigned int lines, unsigned int colours);
ULONG oc_term_amiga_sigmask(const oc_term_amiga *term);
void oc_term_amiga_handle(oc_term_amiga *term, ULONG signals);

/* Open windows. */
unsigned int oc_term_amiga_windows(const oc_term_amiga *term);

/* Closes every window (their sessions too) and stops the worker, normally
 * within a few seconds. A worker that does not end keeps AmiCrab waiting
 * (its storage must stay, B-W1): every five seconds the cancel signal goes
 * out again and `overdue` (may be NULL) is called with the rounds waited,
 * so the caller can show why AmiCrab has not quit yet. The callback must
 * not block: no file, no file lock (the worker may hold one). How long it
 * waited is logged once the worker has ended. NULL term is fine. */
typedef void (*oc_term_amiga_overdue_fn)(void *user, unsigned long rounds);
void oc_term_amiga_free(oc_term_amiga *term, oc_term_amiga_overdue_fn overdue, void *overdue_user);

#endif
