#include <string.h>

#include "openclaw/oc_install.h"

const char *const oc_install_programs[] = {
    "AmiCrab", "OpenClawNode", "OpenClawStart", NULL
};

const char *const oc_install_data[] = {
    "AmiCrab.info", "README.txt", "AmiCrab.guide", "Credits.txt",
    "LICENSE", "THIRD-PARTY-NOTICES.txt",
    "Help/deutsch/AmiCrab.guide", "Catalogs/deutsch/OpenClaw.catalog", NULL
};

/* Package files of earlier versions that an update in place leaves behind
 * (the help was OpenClaw.guide up to 0.9.22); the installers delete them
 * when they update a drawer, the uninstaller removes them as well. */
const char *const oc_install_retired_data[] = {
    "OpenClaw.guide", "Help/deutsch/OpenClaw.guide", NULL
};

/* Installation state in the drawer: identity, the chat token of up to five
 * Gateway profiles (".2" ... ".5"), the node's prefs and the update record,
 * with the ".tmp" siblings their writers use (review4 #10: SETUP writes
 * OpenClawNode.prefs through its own ".setup.tmp"). #98: also the
 * ".bak" an interrupted prefs edit leaves (OC_UPDATE_BACKUP_SUFFIX) and the
 * online update's own record and result (OC_UPDATE_ONLINE_PENDING_NAME,
 * OC_UPDATE_RESULT_NAME); without them the drawer is never empty. Its
 * randomly named staging drawers are not matched by a pattern here. */
static const char *const install_state[] = {
    "OpenClaw.identity", "OpenClaw.identity.tmp",
    "OpenClaw.token", "OpenClaw.token.2", "OpenClaw.token.3",
    "OpenClaw.token.4", "OpenClaw.token.5", "gateway-token",
    "OpenClawNode.prefs", "OpenClawNode.prefs.tmp", "OpenClawNode.prefs.setup.tmp",
    "OpenClawNode.prefs.bak",
    "OpenClawUpdate.pending", "AmiCrabUpdate.pending", "AmiCrabUpdate.result",
    NULL
};

/* Credential records (oc_credstore): the chat's per profile slot, the
 * node's, each with its ".tmp" write sibling and the ".old" record a
 * re-pair keeps (OC_CREDSTORE_OLD_SUFFIX). */
static const char *const credential_slots[] = {
    "OpenClawChat.credentials", "OpenClawChat.credentials.2", "OpenClawChat.credentials.3",
    "OpenClawChat.credentials.4", "OpenClawChat.credentials.5", "credentials.occr", NULL
};
/* ".adp"/".adt", ".adc"/".act": the adoption of a 1.0.20 record and its
 * confirmation (#117). ".bak" (#98): the older record a replacing write
 * moves aside (OC_CREDSTORE_BACKUP_SUFFIX), left when it was interrupted;
 * it holds the previous pairing's secret. ".terminal": the terminal grant
 * marker beside the record (OC_TERM_GRANT_SUFFIX, no secret). */
static const char *const credential_suffixes[] = { "", ".tmp", ".old", ".bak", ".adp", ".adt",
    ".adc", ".act", ".terminal", NULL };

/* The pending token files (oc_token_store.h): the old names above, their
 * ".bak"/".tmp" (older writers), and the bound stores "<name>.bind" with
 * their own siblings, which hold secrets as well (#4/#5). */
static const char *const token_slots[] = {
    "OpenClaw.token", "OpenClaw.token.2", "OpenClaw.token.3", "OpenClaw.token.4",
    "OpenClaw.token.5", "gateway-token", NULL
};
static const char *const token_suffixes[] = {
    ".bak", ".tmp", ".bind", ".bind.bak", ".bind.tmp", NULL
};

/* Files a remote update leaves next to the package files (<name>.new while
 * uploading, <name>.bak after the swap). */
static const char *const update_leftovers[] = {
    "AmiCrab", "AmiCrab.info", "OpenClawNode", "OpenClawStart", "README.txt",
    "AmiCrab.guide", "Credits.txt", "LICENSE", "THIRD-PARTY-NOTICES.txt",
    "Help/deutsch/AmiCrab.guide", "Catalogs/deutsch/OpenClaw.catalog", "OpenClaw.guide",
    "Help/deutsch/OpenClaw.guide", NULL
};

static const char *const script_names[OC_INSTALL_SCRIPT_COUNT] = {
    "Start-OpenClawNode", "Stop-OpenClawNode", "Uninstall-AmiCrab"
};

typedef struct text_out {
    char *data;
    size_t capacity;
    size_t used;
    int failed;
} text_out;

static void put(text_out *out, const char *text)
{
    size_t length;
    if (out->failed) return;
    length = strlen(text);
    if (out->used + length >= out->capacity) {
        out->failed = 1;
        return;
    }
    memcpy(out->data + out->used, text, length);
    out->used += length;
    out->data[out->used] = '\0';
}

/* A quoted path in the drawer: "<drawer>/<name><suffix>". */
static void put_path(text_out *out, const char *drawer, const char *name, const char *suffix)
{
    char path[OC_INSTALL_DRAWER_MAX + 64U];
    if (!oc_install_join(path, sizeof(path), drawer, name)) {
        out->failed = 1;
        return;
    }
    put(out, "\"");
    put(out, path);
    if (suffix != NULL) put(out, suffix);
    put(out, "\"");
}

static void put_delete(text_out *out, const char *drawer, const char *name, const char *suffix)
{
    put(out, "Delete >NIL: ");
    put_path(out, drawer, name, suffix);
    put(out, " FORCE QUIET\n");
}

int oc_install_drawer_ok(const char *drawer)
{
    size_t length;
    size_t i;
    const char *colon;
    if (drawer == NULL) return 0;
    length = strlen(drawer);
    if (length < 2U || length > OC_INSTALL_DRAWER_MAX) return 0;
    colon = strchr(drawer, ':');
    /* "Volume:" with a non-empty volume name, nothing relative. */
    if (colon == NULL || colon == drawer || strchr(colon + 1, ':') != NULL) return 0;
    if (drawer[length - 1U] == '/' || drawer[length - 1U] == ' ') return 0;
    if (colon[1] == '/') return 0;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)drawer[i];
        if (c < 0x20U || c == 0x7fU || (c >= 0x80U && c < 0xa0U)) return 0;
        /* 1.0.20 (C-M4): Delete and the other commands of the generated
         * scripts read their arguments as AmigaDOS patterns, and Execute
         * expands $variables and `commands`: the same characters
         * oc_update_drawer_valid refuses, plus "$". */
        if (strchr("#?*()|~[]%\"'`$", (int)c) != NULL) return 0;
        /* No empty path parts ("a//b" means the parent on AmigaOS). */
        if (c == '/' && i + 1U < length && drawer[i + 1U] == '/') return 0;
    }
    return 1;
}

int oc_install_drawer_is_root(const char *drawer)
{
    size_t length;
    if (drawer == NULL) return 0;
    length = strlen(drawer);
    return length != 0U && drawer[length - 1U] == ':';
}

int oc_install_drawer_icon_path(char *out, size_t capacity, const char *drawer)
{
    size_t length;
    if (out == NULL || capacity == 0U) return 0;
    out[0] = '\0';
    if (!oc_install_drawer_ok(drawer) || oc_install_drawer_is_root(drawer)) return 0;
    length = strlen(drawer);
    if (length + 5U >= capacity) return 0;
    memcpy(out, drawer, length);
    memcpy(out + length, ".info", 6U);
    return 1;
}

const char *oc_install_script_name(oc_install_script script)
{
    if ((unsigned int)script >= (unsigned int)OC_INSTALL_SCRIPT_COUNT) return NULL;
    return script_names[script];
}

int oc_install_join(char *out, size_t capacity, const char *drawer, const char *name)
{
    size_t drawer_length;
    size_t name_length;
    int separator;
    if (out == NULL || capacity == 0U || drawer == NULL || name == NULL || drawer[0] == '\0')
        return 0;
    drawer_length = strlen(drawer);
    name_length = strlen(name);
    separator = drawer[drawer_length - 1U] != ':' && drawer[drawer_length - 1U] != '/';
    if (drawer_length + (separator ? 1U : 0U) + name_length >= capacity) return 0;
    memcpy(out, drawer, drawer_length);
    if (separator) out[drawer_length++] = '/';
    memcpy(out + drawer_length, name, name_length + 1U);
    return 1;
}

static void header(text_out *out, const char *version, const char *what, const char *drawer)
{
    put(out, "; AmiCrab ");
    put(out, version);
    put(out, " ");
    put(out, what);
    put(out, "\n; Generated by the installer (OpenClawStart SETUP) for the drawer\n; ");
    put(out, drawer);
    put(out, "\n; Install the package again into the same drawer to renew it.\n");
}

static void start_script(text_out *out, const char *drawer, const char *version)
{
    header(out, version, "background node launcher", drawer);
    put(out,
        "; Roadshow and the physical NIC's SANA-II driver must already be online.\n"
        "; OpenClawStart creates the node as its own process with CreateNewProc():\n"
        "; NIL: streams, no console, no Shell window, its own stack and directory\n"
        "; locks. This Shell returns at once and can be closed; the node keeps\n"
        "; running until Stop-OpenClawNode. Status lines go to T:OpenClawNode.log.\n");
    put(out,
        "; Gateway address, port and TLS come from OpenClawNode.prefs, written by the\n"
        "; chat's Project/Settings > Connection (\"-\" names no host here). Without\n"
        "; them the node logs a hint and ends at once.\n"
        "; Autostart: add this line to S:User-Startup:\n"
        ";   Execute ");
    put_path(out, drawer, "Start-OpenClawNode", NULL);
    put(out, "\n");
    put_path(out, drawer, "OpenClawStart", NULL);
    put(out, " START ");
    put_path(out, drawer, "OpenClawNode", NULL);
    put(out, " - 18789 ");
    put_path(out, drawer, "OpenClaw.identity", NULL);
    put(out, " ");
    put_path(out, drawer, "credentials.occr", NULL);
    put(out, " local-gateway ");
    put_path(out, drawer, "gateway-token", NULL);
    put(out, "\n");
}

static void stop_script(text_out *out, const char *drawer, const char *version)
{
    header(out, version, "background node stop", drawer);
    put(out, "; Sends CTRL-C to the \"OpenClaw Node\" process and waits for an orderly exit.\n");
    put_path(out, drawer, "OpenClawStart", NULL);
    put(out, " STOP\n");
}

static void uninstall_script(text_out *out, const char *drawer, const char *version)
{
    unsigned int i;
    header(out, version, "uninstaller", drawer);
    put(out,
        "; Stops the background node, then deletes the files AmiCrab installed or\n"
        "; created in this drawer - programs, help, licenses, catalog, identity,\n"
        "; credentials, node prefs and update leftovers - and the drawer when it is\n"
        "; then empty.\n"
        "; Nothing outside the drawer is changed: ENVARC:OpenClaw/Companion.prefs\n"
        "; and autostart lines in S:User-Startup stay as they are.\n"
        "FailAt 21\n"
        "If EXISTS ");
    put_path(out, drawer, "OpenClawStart", NULL);
    put(out, "\n  ");
    put_path(out, drawer, "OpenClawStart", NULL);
    put(out, " STOP\nEndIf\n");
    for (i = 0U; oc_install_programs[i] != NULL; i++)
        put_delete(out, drawer, oc_install_programs[i], NULL);
    for (i = 0U; oc_install_data[i] != NULL; i++)
        put_delete(out, drawer, oc_install_data[i], NULL);
    for (i = 0U; oc_install_retired_data[i] != NULL; i++)
        put_delete(out, drawer, oc_install_retired_data[i], NULL);
    put_delete(out, drawer, script_names[OC_INSTALL_SCRIPT_START_NODE], NULL);
    put_delete(out, drawer, script_names[OC_INSTALL_SCRIPT_STOP_NODE], NULL);
    for (i = 0U; install_state[i] != NULL; i++)
        put_delete(out, drawer, install_state[i], NULL);
    for (i = 0U; token_slots[i] != NULL; i++) {
        unsigned int j;
        for (j = 0U; token_suffixes[j] != NULL; j++)
            put_delete(out, drawer, token_slots[i], token_suffixes[j]);
    }
    for (i = 0U; credential_slots[i] != NULL; i++) {
        unsigned int j;
        for (j = 0U; credential_suffixes[j] != NULL; j++)
            put_delete(out, drawer, credential_slots[i], credential_suffixes[j]);
    }
    for (i = 0U; update_leftovers[i] != NULL; i++) {
        put_delete(out, drawer, update_leftovers[i], ".new");
        put_delete(out, drawer, update_leftovers[i], ".bak");
    }
    put(out,
        "; locale.library keeps a closed catalog cached together with the drawer it\n"
        "; came from; flushing unused resources releases it. Quit AmiCrab first.\n"
        "Avail FLUSH >NIL:\n");
    /* Help and catalog drawers only when they are empty now. */
    put(out, "Delete >NIL: ");
    put_path(out, drawer, "Help/deutsch", NULL);
    put(out, " QUIET\nDelete >NIL: ");
    put_path(out, drawer, "Help", NULL);
    put(out, " QUIET\nDelete >NIL: ");
    put_path(out, drawer, "Catalogs/deutsch", NULL);
    put(out, " QUIET\nDelete >NIL: ");
    put_path(out, drawer, "Catalogs", NULL);
    put(out, " QUIET\n");
    /* Execute keeps this script open while it runs, so it can delete neither
     * itself nor its drawer: a separate process does that once it ended. */
    put(out,
        "; Execute keeps this script open until it ends: a separate process\n"
        "; deletes it, and the drawer with its icon when that is empty, two seconds\n; later.\n"
        "Echo >" OC_INSTALL_FINISH_SCRIPT " \"FailAt 21\"\n"
        "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"Wait 2\"\n"
        "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"Delete >NIL: *\"");
    {
        char path[OC_INSTALL_DRAWER_MAX + 64U];
        if (!oc_install_join(path, sizeof(path), drawer, script_names[OC_INSTALL_SCRIPT_UNINSTALL])) {
            out->failed = 1;
            return;
        }
        put(out, path);
    }
    put(out, "*\" FORCE QUIET\"\n");
    if (!oc_install_drawer_is_root(drawer)) {
        char icon[OC_INSTALL_DRAWER_MAX + 8U];
        put(out, "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"Delete >NIL: *\"");
        put(out, drawer);
        put(out, "*\" QUIET\"\n");
        /* 0.9.25: the drawer icon goes only with the drawer itself; a drawer
         * that keeps the user's files keeps its icon, whoever made it. */
        if (!oc_install_drawer_icon_path(icon, sizeof(icon), drawer)) {
            out->failed = 1;
            return;
        }
        put(out, "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"If NOT EXISTS *\"");
        put(out, drawer);
        put(out, "*\"\"\n");
        put(out, "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"  Delete >NIL: *\"");
        put(out, icon);
        put(out, "*\" FORCE QUIET\"\n");
        put(out, "Echo >>" OC_INSTALL_FINISH_SCRIPT " \"EndIf\"\n");
    }
    put(out, "Run >NIL: Execute " OC_INSTALL_FINISH_SCRIPT "\n");
    put(out, "Echo \"AmiCrab was removed from ");
    put(out, drawer);
    put(out, oc_install_drawer_is_root(drawer) ? ".\"\n"
        : ". The drawer itself is deleted when nothing else is left in it.\"\n");
}

size_t oc_install_script_text(oc_install_script script, const char *drawer,
    const char *version, char *out, size_t capacity)
{
    text_out text;
    if (out == NULL || capacity == 0U) return 0U;
    out[0] = '\0';
    if (!oc_install_drawer_ok(drawer) || version == NULL || version[0] == '\0' ||
        strchr(version, '\n') != NULL)
        return 0U;
    text.data = out;
    text.capacity = capacity;
    text.used = 0U;
    text.failed = 0;
    switch (script) {
    case OC_INSTALL_SCRIPT_START_NODE: start_script(&text, drawer, version); break;
    case OC_INSTALL_SCRIPT_STOP_NODE: stop_script(&text, drawer, version); break;
    case OC_INSTALL_SCRIPT_UNINSTALL: uninstall_script(&text, drawer, version); break;
    default: return 0U;
    }
    if (text.failed) {
        out[0] = '\0';
        return 0U;
    }
    return text.used;
}

static int exec_line(const char *line, size_t length)
{
    static const char key[] = "EXEC=";
    size_t i;
    if (length < 5U) return 0;
    for (i = 0U; i < 5U; i++) {
        char c;
        c = line[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != key[i]) return 0;
    }
    return 1;
}

size_t oc_install_set_exec(const char *in, size_t in_length, int trusted,
    char *out, size_t capacity)
{
    const char *value;
    size_t used;
    size_t start;
    int replaced;
    value = trusted ? "EXEC=TRUSTED" : "EXEC=SAFE";
    if (out == NULL || capacity == 0U || (in == NULL && in_length != 0U)) return 0U;
    used = 0U;
    replaced = 0;
    for (start = 0U; start < in_length; ) {
        size_t end;
        size_t body;
        for (end = start; end < in_length && in[end] != '\n'; end++) {}
        body = end;
        if (body > start && in[body - 1U] == '\r') body--;
        if (end < in_length) end++;
        if (exec_line(in + start, body - start)) {
            if (!replaced) {
                size_t length;
                length = strlen(value);
                if (used + length + (end - body) >= capacity) return 0U;
                memcpy(out + used, value, length);
                used += length;
                /* Keep this line's own ending ("\n", "\r\n" or none). */
                memcpy(out + used, in + body, end - body);
                used += end - body;
                replaced = 1;
            }
        } else {
            if (used + (end - start) >= capacity) return 0U;
            memcpy(out + used, in + start, end - start);
            used += end - start;
        }
        start = end;
    }
    if (!replaced) {
        size_t length;
        length = strlen(value);
        if (used != 0U && out[used - 1U] != '\n') {
            if (used + 1U >= capacity) return 0U;
            out[used++] = '\n';
        }
        if (used + length + 1U >= capacity) return 0U;
        memcpy(out + used, value, length);
        used += length;
        out[used++] = '\n';
    }
    out[used] = '\0';
    return used;
}
