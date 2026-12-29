#include <string.h>

#include "openclaw/oc_amiga_path.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_node_invoke.h"

#define OC_NI_JSON_MAX 12288U
/* The Gateway's forwarded system.run params (argv, plan, policy snapshot,
 * context fields) need well over the 48 tokens earlier versions allowed. */
#define OC_NI_TOKEN_CAPACITY 128U
#define OC_NI_JSON_DEPTH 8U

typedef struct oc_ni_command_name {
    const char *name;
    oc_ni_command command;
} oc_ni_command_name;

static const oc_ni_command_name oc_ni_command_names[] = {
    { "device.info", OC_NI_CMD_DEVICE_INFO },
    { "device.status", OC_NI_CMD_DEVICE_STATUS },
    { "fs.listDir", OC_NI_CMD_FS_LIST_DIR },
    { "fs.readFile", OC_NI_CMD_FS_READ_FILE },
    { "fs.writeFile", OC_NI_CMD_FS_WRITE_FILE },
    { "fs.mkdir", OC_NI_CMD_FS_MKDIR },
    { "fs.rename", OC_NI_CMD_FS_RENAME },
    { "fs.delete", OC_NI_CMD_FS_DELETE },
    { "system.which", OC_NI_CMD_SYSTEM_WHICH },
    { "system.run.prepare", OC_NI_CMD_SYSTEM_RUN_PREPARE },
    { "system.run", OC_NI_CMD_SYSTEM_RUN },
    { "screen.snapshot", OC_NI_CMD_SCREEN_SNAPSHOT },
    { "fs.hash", OC_NI_CMD_FS_HASH },
    { "app.update", OC_NI_CMD_APP_UPDATE }
};

static int oc_ni_command_is_mutating(oc_ni_command command)
{
    return command == OC_NI_CMD_FS_WRITE_FILE ||
        command == OC_NI_CMD_FS_MKDIR ||
        command == OC_NI_CMD_FS_RENAME ||
        command == OC_NI_CMD_FS_DELETE ||
        command == OC_NI_CMD_SYSTEM_RUN ||
        command == OC_NI_CMD_APP_UPDATE;
}

static int oc_ni_ascii_equal_nocase(const char *left, const char *right, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        unsigned char a;
        unsigned char b;
        a = (unsigned char)left[i];
        b = (unsigned char)right[i];
        if (a >= (unsigned char)'A' && a <= (unsigned char)'Z') a = (unsigned char)(a + ('a' - 'A'));
        if (b >= (unsigned char)'A' && b <= (unsigned char)'Z') b = (unsigned char)(b + ('a' - 'A'));
        if (a != b) return 0;
    }
    return 1;
}

static int oc_ni_word_is(const char *word, size_t length, const char *expected)
{
    return strlen(expected) == length && oc_ni_ascii_equal_nocase(word, expected, length);
}

/*
 * SAFE mode's ask:off list: commands that only read and return on their own
 * (C-H1). The whole line is checked, not only the program name:
 *   - only the absolute C: programs count; a bare "list" is resolved via the
 *     resident list and the current directory before C:, where fs.writeFile
 *     may create a new file without approval;
 *   - "C:Version" only without arguments (a NAME argument makes Version
 *     OpenLibrary/OpenDevice it, which runs that module's init code);
 *   - "C:List" with any argument except the TO keyword (it writes the listing
 *     to a file) and a lone "?" (ReadArgs then waits for console input);
 *   - no shell composition (; | & > < ` $), no '*' (console name and BCPL
 *     escape inside quotes) and no control characters anywhere.
 * Interactive programs (TextEdit, MultiView, ...) are not on the list: they
 * run synchronously and would block the node until closed on the Amiga.
 * Words are split at blanks, '=' and '"' so a quoted or KEY=value TO is
 * refused as well (fails closed for a quoted literal "TO" argument).
 */
static int oc_ni_safe_program(const char *command_line)
{
    size_t start;
    size_t length;
    size_t i;
    int is_list;
    if (command_line == NULL || command_line[0] == '\0') return 0;
    for (i = 0U; command_line[i] != '\0'; i++) {
        unsigned char c;
        c = (unsigned char)command_line[i];
        if (c == ';' || c == '|' || c == '&' || c == '>' || c == '<' || c == '`' ||
            c == '$' || c == '*' || c == 0x7FU || (c < 0x20U && c != '\t')) return 0;
    }
    length = 0U;
    while (command_line[length] != '\0' && command_line[length] != ' ' && command_line[length] != '\t')
        length++;
    if (oc_ni_word_is(command_line, length, "C:Version")) is_list = 0;
    else if (oc_ni_word_is(command_line, length, "C:List")) is_list = 1;
    else return 0;
    start = length;
    for (;;) {
        while (command_line[start] == ' ' || command_line[start] == '\t' ||
               command_line[start] == '=' || command_line[start] == '"') start++;
        if (command_line[start] == '\0') return 1;
        if (!is_list) return 0;
        length = 0U;
        while (command_line[start + length] != '\0' && command_line[start + length] != ' ' &&
               command_line[start + length] != '\t' && command_line[start + length] != '=' &&
               command_line[start + length] != '"') length++;
        if (oc_ni_word_is(command_line + start, length, "TO") ||
            oc_ni_word_is(command_line + start, length, "?")) return 0;
        start += length;
    }
}

/*
 * Installation state the node itself relies on (C-M6): identity, tokens,
 * credential records, the node prefs (EXEC=TRUSTED) and the update records,
 * with their .tmp/.old/.bak/.new siblings. fs.* refuses a path whose last
 * component starts with one of these names in every trust mode. The check is
 * on the name, not the drawer: the same drawer is reachable as PROGDIR:,
 * through assigns and by volume name, which only the native layer could
 * resolve. Prefix matching also covers FFS's 30-character name truncation
 * (a longer name that ends up as the protected file).
 */
/* Last component of an AmigaDOS path ("" for a volume or drawer form). */
static const char *oc_ni_path_name(const char *path)
{
    const char *name;
    const char *cursor;
    name = path;
    for (cursor = path; *cursor != '\0'; cursor++) {
        if (*cursor == ':' || *cursor == '/') name = cursor + 1;
    }
    return name;
}

static int oc_ni_path_is_install_state(const char *path)
{
    /* Companion.prefs (ENV:/ENVARC:OpenClaw/) holds the chat's Gateway
     * profiles and is the file the settings window trusts on start. */
    static const char *const protected_prefixes[] = {
        "OpenClaw.identity", "OpenClaw.token", "gateway-token",
        "OpenClawChat.credentials", "credentials.occr",
        "OpenClawNode.prefs", "OpenClawUpdate.pending", "AmiCrabUpdate.",
        "Companion.prefs"
    };
    const char *name;
    size_t i;
    size_t name_length;
    if (path == NULL) return 0;
    name = oc_ni_path_name(path);
    name_length = strlen(name);
    for (i = 0U; i < sizeof(protected_prefixes) / sizeof(protected_prefixes[0]); i++) {
        size_t prefix_length;
        prefix_length = strlen(protected_prefixes[i]);
        if (name_length >= prefix_length &&
            oc_ni_ascii_equal_nocase(name, protected_prefixes[i], prefix_length)) return 1;
    }
    return 0;
}

/* FFS truncates a longer name to this many characters. */
#define OC_NI_FFS_NAME_MAX 30U

/*
 * Whether path names a file registered with oc_ni_dispatcher_protect_path:
 *   - the same path (case-insensitive);
 *   - the same file name in any drawer (PROGDIR:, assigns and volume names
 *     reach one file under different spellings), or a sibling "name.*"
 *     (.tmp/.bak/.old, slot suffixes .2.., the .terminal grant). Both names
 *     are compared as FFS stores them (first 30 characters), so a long
 *     name that the file system cuts to the protected file or one of its
 *     siblings is caught too;
 *   - with ancestors set (fs.rename/fs.delete source): a drawer above the
 *     registered path, so it cannot be moved or emptied out of place.
 */
static int oc_ni_path_is_registered(const oc_ni_dispatcher *dispatcher, const char *path, int ancestors)
{
    const char *name;
    size_t stored_length;
    size_t path_length;
    unsigned int i;
    if (path == NULL || path[0] == '\0') return 0;
    name = oc_ni_path_name(path);
    stored_length = strlen(name);
    if (stored_length > OC_NI_FFS_NAME_MAX) stored_length = OC_NI_FFS_NAME_MAX;
    path_length = strlen(path);
    for (i = 0U; i < dispatcher->protected_count; i++) {
        const char *entry;
        const char *entry_name;
        size_t entry_length;
        size_t entry_name_length;
        entry = dispatcher->protected_paths[i];
        entry_length = strlen(entry);
        entry_name = oc_ni_path_name(entry);
        entry_name_length = strlen(entry_name);
        if (entry_length == path_length && oc_ni_ascii_equal_nocase(entry, path, path_length)) return 1;
        if (entry_name_length > OC_NI_FFS_NAME_MAX) entry_name_length = OC_NI_FFS_NAME_MAX;
        if (entry_name_length != 0U && stored_length >= entry_name_length &&
            oc_ni_ascii_equal_nocase(name, entry_name, entry_name_length) &&
            (stored_length == entry_name_length || name[entry_name_length] == '.')) return 1;
        if (ancestors && path_length < entry_length &&
            oc_ni_ascii_equal_nocase(entry, path, path_length) &&
            (path[path_length - 1U] == ':' || entry[path_length] == '/')) return 1;
    }
    return 0;
}

int oc_ni_dispatcher_protect_path(oc_ni_dispatcher *dispatcher, const char *path)
{
    size_t length;
    if (dispatcher == NULL) return 0;
    if (path == NULL || path[0] == '\0') return 1;
    length = strlen(path);
    if (length >= OC_NI_PATH_MAX || oc_ni_path_name(path)[0] == '\0' ||
        dispatcher->protected_count >= OC_NI_PROTECTED_MAX) {
        dispatcher->protect_failed = 1;
        return 0;
    }
    memcpy(dispatcher->protected_paths[dispatcher->protected_count], path, length + 1U);
    dispatcher->protected_count++;
    return 1;
}

void oc_ni_dispatcher_set_trusted_approval(oc_ni_dispatcher *dispatcher,
    oc_ni_trusted_approval_fn approval, void *user)
{
    if (dispatcher == NULL) return;
    dispatcher->trusted_approval = approval;
    dispatcher->trusted_approval_user = approval != NULL ? user : NULL;
}

/*
 * System command and startup locations (#16): what AmigaDOS runs or loads
 * by itself (commands, startup scripts, WBStartup, libraries, handlers,
 * DOSDrivers, expansion drivers, stored preferences, ARexx scripts, and
 * the code-bearing resources programs load on their own: BOOPSI classes
 * and gadgets (SYS:Classes), locale drivers and catalogs (LOCALE:,
 * SYS:Locale), fonts (FONTS:, SYS:Fonts), keymaps (KEYMAPS:), printer
 * drivers (PRINTERS:) and the parked drivers in SYS:Storage that the
 * owner moves back to DEVS:). The assigns count as a whole; on any volume the top-level drawer of the same
 * name counts, since the boot volume's name (SYS:, Workbench:, DH0:) is
 * not known here. Fails closed for a user drawer that happens to be called
 * C or S at the top of a volume.
 */
static int oc_ni_path_is_system_location(const char *path)
{
    static const char *const assigns[] = {
        "C", "S", "L", "LIBS", "DEVS", "ENV", "ENVARC", "REXX",
        "LOCALE", "FONTS", "KEYMAPS", "PRINTERS", "CLASSES", "STORAGE"
    };
    static const char *const drawers[] = {
        "C", "S", "L", "Libs", "Devs", "WBStartup", "Expansion", "Prefs", "Rexxc",
        "Classes", "Locale", "Fonts", "Keymaps", "Storage"
    };
    const char *colon;
    const char *first;
    size_t device_length;
    size_t first_length;
    size_t i;
    if (path == NULL) return 0;
    colon = strchr(path, ':');
    if (colon == NULL) return 0;
    device_length = (size_t)(colon - path);
    for (i = 0U; i < sizeof(assigns) / sizeof(assigns[0]); i++)
        if (oc_ni_word_is(path, device_length, assigns[i])) return 1;
    first = colon + 1;
    first_length = 0U;
    while (first[first_length] != '\0' && first[first_length] != '/') first_length++;
    for (i = 0U; i < sizeof(drawers) / sizeof(drawers[0]); i++)
        if (oc_ni_word_is(first, first_length, drawers[i])) return 1;
    return 0;
}

/* This node's installed programs and scripts (oc_install.c), with their
 * icons: replacing one runs foreign code at the next start. */
static int oc_ni_path_is_install_program(const char *path)
{
    static const char *const programs[] = {
        "AmiCrab", "OpenClawNode", "OpenClawStart", "Start-OpenClawNode",
        "Stop-OpenClawNode", "Uninstall-AmiCrab"
    };
    const char *name;
    size_t name_length;
    size_t i;
    if (path == NULL) return 0;
    name = oc_ni_path_name(path);
    name_length = strlen(name);
    for (i = 0U; i < sizeof(programs) / sizeof(programs[0]); i++) {
        size_t length;
        length = strlen(programs[i]);
        if (name_length >= length && oc_ni_ascii_equal_nocase(name, programs[i], length) &&
            (name[length] == '\0' || oc_ni_word_is(name + length, name_length - length, ".info")))
            return 1;
    }
    return 0;
}

static int oc_ni_path_is_sensitive(const char *path)
{
    return oc_ni_path_is_system_location(path) || oc_ni_path_is_install_program(path);
}

/* Mutations SAFE mode does not take on the caller's word alone. */
static int oc_ni_is_sensitive_mutation(const oc_ni_request *request)
{
    switch (request->command) {
    case OC_NI_CMD_APP_UPDATE:
        return 1;
    case OC_NI_CMD_FS_WRITE_FILE:
    case OC_NI_CMD_FS_MKDIR:
    case OC_NI_CMD_FS_DELETE:
        return oc_ni_path_is_sensitive(request->path);
    case OC_NI_CMD_FS_RENAME:
        return oc_ni_path_is_sensitive(request->path) || oc_ni_path_is_sensitive(request->to_path);
    default:
        return 0;
    }
}

static int oc_ni_command_needs_path(oc_ni_command command)
{
    return command == OC_NI_CMD_FS_LIST_DIR ||
        command == OC_NI_CMD_FS_READ_FILE ||
        command == OC_NI_CMD_FS_WRITE_FILE ||
        command == OC_NI_CMD_FS_MKDIR ||
        command == OC_NI_CMD_FS_RENAME ||
        command == OC_NI_CMD_FS_DELETE ||
        command == OC_NI_CMD_FS_HASH;
}

/* fs.writeFile at an offset > 0 appends to an existing file. */
static int oc_ni_is_append(const oc_ni_request *request)
{
    return request->command == OC_NI_CMD_FS_WRITE_FILE && request->has_offset && request->offset > 0UL;
}

/* The command line system.run executes: the approved plan's text if any. */
static const char *oc_ni_run_command_line(const oc_ni_request *request)
{
    return request->has_plan ? request->approval_plan_command_line : request->command_line;
}

static int oc_ni_command_needs_approval(const oc_ni_dispatcher *dispatcher, const oc_ni_request *request)
{
    /* TRUSTED: the owner accepted every command and mutation; prepare
     * reported ask:off, so the Gateway forwards no approval fields. */
    if (dispatcher->trust == OC_NI_TRUST_TRUSTED) return 0;
    /* What system.run.prepare reported as ask:off reaches the node without
     * approval fields: the Gateway forwards approved/approvalDecision only
     * for a real exec approval record. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN)
        return !oc_ni_safe_program(oc_ni_run_command_line(request));
    if (request->command == OC_NI_CMD_FS_DELETE) return 1;
    if (request->command == OC_NI_CMD_FS_RENAME) return 1;
    if (request->command == OC_NI_CMD_APP_UPDATE) return 1;
    if (request->command == OC_NI_CMD_FS_WRITE_FILE && (request->overwrite || oc_ni_is_append(request)))
        return 1;
    return 0;
}

/* approval, approved and approvalDecision may all be present (C-W5): a
 * deny in any of them wins regardless of field order, approval needs at
 * least one approving field and none denying. */
static void oc_ni_merge_approval(oc_ni_request *request, oc_ni_approval decision)
{
    if (request->approval == OC_NI_APPROVAL_DENIED) return;
    request->approval = decision;
}

static int oc_ni_is_null(const char *json, const oc_json_token *token)
{
    return token->type == OC_JSON_PRIMITIVE && oc_json_token_equals(json, token, "null");
}

/* Longest decoded key compared; longer keys compare on this prefix. */
#define OC_NI_KEY_MAX 40U

static int oc_ni_identifier_char(unsigned char c)
{
    return (c >= (unsigned char)'a' && c <= (unsigned char)'z') ||
        (c >= (unsigned char)'A' && c <= (unsigned char)'Z') ||
        (c >= (unsigned char)'0' && c <= (unsigned char)'9') ||
        c == (unsigned char)'_' || c == (unsigned char)'.' || c == (unsigned char)'-';
}

/*
 * Key integrity of one object (#17): oc_json_object_get takes the first of
 * duplicate keys and never matches an escaped key, while other readers
 * (JavaScript's JSON.parse among them) keep the last duplicate and decode
 * escapes. Either way the node could act on another request than the one
 * the Gateway judged, e.g. {"approved":true,"approved":false} or
 * {"approved":true,"appro<backslash-u-0076>ed":false}. Refused: a key that
 * occurs twice (compared decoded, so an escaped spelling is the same key; prefixes of
 * long keys fail closed), and an escaped key that decodes to identifier
 * characters only (JSON.stringify never escapes those, so no honest sender
 * produces one). Keys with real control characters or quotes stay legal.
 */
/* Index of the token after tokens[index] and everything nested in it. */
static unsigned int oc_ni_after(const oc_json_token *tokens, unsigned int token_count, unsigned int index)
{
    unsigned int i;
    i = index + 1U;
    while (i < token_count && tokens[i].start < tokens[index].end) i++;
    return i;
}

/* Decoded key of the member at key_index; 0 when it cannot be read. */
static int oc_ni_member_key(const char *json, const oc_json_token *tokens, unsigned int key_index,
    char key[OC_NI_KEY_MAX], int *truncated)
{
    return oc_json_copy_string_prefix(json, &tokens[key_index], key, OC_NI_KEY_MAX, truncated) == OC_JSON_OK;
}

static int oc_ni_object_keys_ok(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index)
{
    unsigned int i;
    if (object_index >= token_count || tokens[object_index].type != OC_JSON_OBJECT) return 0;
    i = object_index + 1U;
    while (i < token_count && tokens[i].start < tokens[object_index].end) {
        char key[OC_NI_KEY_MAX];
        int truncated;
        int k;
        unsigned int j;
        if (tokens[i].parent != (int)object_index || tokens[i].type != OC_JSON_STRING ||
            i + 1U >= token_count || tokens[i + 1U].parent != (int)object_index) return 0;
        if (!oc_ni_member_key(json, tokens, i, key, &truncated)) return 0;
        for (k = tokens[i].start; k < tokens[i].end; k++) {
            if (json[k] == '\\') {
                size_t n;
                int plain;
                plain = !truncated && key[0] != '\0';
                for (n = 0U; plain && key[n] != '\0'; n++)
                    if (!oc_ni_identifier_char((unsigned char)key[n])) plain = 0;
                if (plain) return 0;
                break;
            }
        }
        j = oc_ni_after(tokens, token_count, i + 1U);
        while (j < token_count && tokens[j].start < tokens[object_index].end) {
            char other[OC_NI_KEY_MAX];
            int other_truncated;
            if (tokens[j].parent != (int)object_index || tokens[j].type != OC_JSON_STRING ||
                j + 1U >= token_count) return 0;
            if (!oc_ni_member_key(json, tokens, j, other, &other_truncated)) return 0;
            if (truncated == other_truncated && strcmp(key, other) == 0) return 0;
            j = oc_ni_after(tokens, token_count, j + 1U);
        }
        i = oc_ni_after(tokens, token_count, i + 1U);
    }
    return 1;
}

static oc_ni_result oc_ni_copy_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    char *out,
    size_t out_capacity,
    int *found)
{
    unsigned int value;
    oc_json_result rc;
    *found = 0;
    rc = oc_json_object_get(json, tokens, token_count, object_index, key, &value);
    if (rc == OC_JSON_NOT_FOUND) return OC_NI_OK;
    if (rc != OC_JSON_OK) return OC_NI_PARSE_ERROR;
    /* The Gateway sends e.g. "approvalDecision":null; null means absent. */
    if (oc_ni_is_null(json, &tokens[value])) return OC_NI_OK;
    rc = oc_json_copy_string(json, &tokens[value], out, out_capacity);
    if (rc == OC_JSON_BUFFER_TOO_SMALL) return OC_NI_PARAMS_TOO_LARGE;
    /* Also \u0000: refused, never silently shortened (C-W3). */
    if (rc != OC_JSON_OK) return OC_NI_WRONG_TYPE;
    *found = 1;
    return OC_NI_OK;
}

static oc_ni_result oc_ni_bin_copy_result(oc_json_result rc)
{
    if (rc == OC_JSON_OK) return OC_NI_OK;
    /* \u0000 is refused like any other unusable value (C-W3). */
    return rc == OC_JSON_BUFFER_TOO_SMALL ? OC_NI_PARAMS_TOO_LARGE : OC_NI_WRONG_TYPE;
}

static oc_ni_result oc_ni_copy_ulong_field(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    unsigned long *out)
{
    unsigned int value;
    oc_json_result rc;
    rc = oc_json_object_get(json, tokens, token_count, object_index, key, &value);
    if (rc == OC_JSON_NOT_FOUND) return OC_NI_OK;
    if (rc != OC_JSON_OK) return OC_NI_PARSE_ERROR;
    if (oc_ni_is_null(json, &tokens[value])) return OC_NI_OK;
    if (oc_json_get_ulong(json, &tokens[value], out) != OC_JSON_OK) return OC_NI_WRONG_TYPE;
    return OC_NI_OK;
}

/* app.update params: {"version","files":[{"name","sha256","size"}],"restart","confirmSeconds"} */
static oc_ni_result oc_ni_parse_manifest(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int params,
    oc_update_manifest *manifest)
{
    unsigned int files;
    unsigned int child;
    unsigned int value;
    int found;
    oc_ni_result rc;
    manifest->restart = 1;
    manifest->confirm_seconds = 120UL;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "version",
        manifest->version, sizeof(manifest->version), &found);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "restart", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) manifest->restart = 1;
        else if (oc_json_token_equals(json, &tokens[value], "false")) manifest->restart = 0;
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "confirmSeconds", &manifest->confirm_seconds);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "files", &files) != OC_JSON_OK)
        return OC_NI_OK;
    if (tokens[files].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
    for (child = files + 1U; child < token_count && tokens[child].start < tokens[files].end; child++) {
        oc_update_file *file;
        if (tokens[child].parent != (int)files) continue;
        if (tokens[child].type != OC_JSON_OBJECT) return OC_NI_WRONG_TYPE;
        if (!oc_ni_object_keys_ok(json, tokens, token_count, child)) return OC_NI_PARSE_ERROR;
        if (manifest->count >= OC_UPDATE_FILES_MAX) return OC_NI_PARAMS_TOO_LARGE;
        file = &manifest->files[manifest->count];
        rc = oc_ni_copy_field(json, tokens, token_count, child, "name", file->name, sizeof(file->name), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found) return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_field(json, tokens, token_count, child, "sha256", file->sha256, sizeof(file->sha256), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found) return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_ulong_field(json, tokens, token_count, child, "size", &file->size);
        if (rc != OC_NI_OK) return rc;
        manifest->count++;
    }
    return OC_NI_OK;
}

oc_ni_result oc_ni_parse_request(const char *json, size_t length, oc_ni_request *request)
{
    oc_json_token tokens[OC_NI_TOKEN_CAPACITY];
    oc_json_token param_tokens[OC_NI_TOKEN_CAPACITY];
    unsigned int token_count;
    unsigned int param_count;
    unsigned int value;
    unsigned int envelope;
    unsigned int params;
    char type_buffer[32];
    char command_buffer[32];
    char approval_buffer[16];
    char encoding_buffer[16];
    int found;
    oc_ni_result rc;
    size_t i;
    if (json == NULL || request == NULL) return OC_NI_INVALID_ARGUMENT;
    /* No early size limit: the envelope is parsed so that oversized params
     * are answered (PARAMS_TOO_LARGE) rather than silently dropped. */
    memset(request, 0, sizeof(*request));
    if (oc_json_parse(json, length, tokens, OC_NI_TOKEN_CAPACITY, OC_NI_JSON_DEPTH, &token_count) != OC_JSON_OK)
        return OC_NI_PARSE_ERROR;
    if (token_count == 0U || tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    /* Frame and payload first: their ids are what an answer is sent to. */
    if (!oc_ni_object_keys_ok(json, tokens, token_count, 0U)) return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "type", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "event") != 0) return OC_NI_WRONG_TYPE;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "event", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "node.invoke.request") != 0) return OC_NI_WRONG_TYPE;
    if (oc_json_object_get(json, tokens, token_count, 0U, "payload", &envelope) != OC_JSON_OK ||
        tokens[envelope].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    if (!oc_ni_object_keys_ok(json, tokens, token_count, envelope)) return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "id", request->id, sizeof(request->id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || request->id[0] == '\0') return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "nodeId", request->node_id, sizeof(request->node_id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || request->node_id[0] == '\0') return OC_NI_PARSE_ERROR;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "command", command_buffer, sizeof(command_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) return OC_NI_PARSE_ERROR;
    for (i = 0U; i < sizeof(oc_ni_command_names) / sizeof(oc_ni_command_names[0]); i++) {
        if (strcmp(command_buffer, oc_ni_command_names[i].name) == 0) {
            request->command = oc_ni_command_names[i].command;
            break;
        }
    }
    if (request->command == OC_NI_CMD_NONE) return OC_NI_UNSUPPORTED_COMMAND;

    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "idempotencyKey",
        request->idempotency_key, sizeof(request->idempotency_key), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, envelope, "timeoutMs", &request->timeout_ms);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "paramsJSON",
        request->params_json, sizeof(request->params_json), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) return OC_NI_OK;
    if (oc_json_parse(request->params_json, strlen(request->params_json), param_tokens, OC_NI_TOKEN_CAPACITY,
            OC_NI_JSON_DEPTH, &param_count) != OC_JSON_OK || param_count == 0U ||
        param_tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    /* Answered with the ids read above: approval fields live in here. */
    if (!oc_ni_object_keys_ok(request->params_json, param_tokens, param_count, 0U)) return OC_NI_PARSE_ERROR;
    json = request->params_json;
    tokens[0] = param_tokens[0];
    memcpy(tokens, param_tokens, sizeof(param_tokens));
    token_count = param_count;
    params = 0U;

    rc = oc_ni_copy_field(json, tokens, token_count, params, "path", request->path, sizeof(request->path), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "toPath", request->to_path, sizeof(request->to_path), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "data", request->data, sizeof(request->data), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        request->data_present = 1;
        request->data_length = strlen(request->data);
    }
    if (!found) {
        size_t decoded_length;
        rc = oc_ni_copy_field(json, tokens, token_count, params, "dataBase64",
            request->data, sizeof(request->data), &found);
        if (rc != OC_NI_OK) return rc;
        if (found) {
            if (oc_base64_decode(request->data, strlen(request->data),
                    (unsigned char *)request->data, sizeof(request->data),
                    &decoded_length) != OC_BASE64_OK) return OC_NI_WRONG_TYPE;
            request->data_present = 1;
            request->binary_data = 1;
            request->data_length = decoded_length;
        }
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "encoding",
        encoding_buffer, sizeof(encoding_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(encoding_buffer, "base64") == 0) request->read_base64 = 1;
        else if (strcmp(encoding_buffer, "utf8") != 0 && strcmp(encoding_buffer, "text") != 0)
            return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "rawCommand",
        request->command_line, sizeof(request->command_line), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "commandLine",
            request->command_line, sizeof(request->command_line), &found);
        if (rc != OC_NI_OK) return rc;
    }
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "name",
            request->command_line, sizeof(request->command_line), &found);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "cwd",
        request->cwd, sizeof(request->cwd), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "agentId",
        request->agent_id, sizeof(request->agent_id), &found);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_field(json, tokens, token_count, params, "sessionKey",
        request->session_key, sizeof(request->session_key), &found);
    if (rc != OC_NI_OK) return rc;
    if (oc_json_object_get(json, tokens, token_count, params, "command", &value) == OC_JSON_OK) {
        size_t span;
        unsigned int child;
        if (tokens[value].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
        span = (size_t)(tokens[value].end - tokens[value].start);
        if (span == 0U || span >= sizeof(request->command_argv_json)) return OC_NI_PARAMS_TOO_LARGE;
        for (child = value + 1U; child < token_count &&
                tokens[child].start < tokens[value].end; child++) {
            if (tokens[child].parent == (int)value && tokens[child].type != OC_JSON_STRING)
                return OC_NI_WRONG_TYPE;
        }
        memcpy(request->command_argv_json, json + tokens[value].start, span);
        request->command_argv_json[span] = '\0';
    }
    if (oc_json_object_get(json, tokens, token_count, params, "bins", &value) == OC_JSON_OK) {
        unsigned int child;
        if (tokens[value].type != OC_JSON_ARRAY) return OC_NI_WRONG_TYPE;
        for (child = value + 1U; child < token_count && tokens[child].start < tokens[value].end; child++) {
            if (tokens[child].parent == (int)value) {
                if (request->bin_count >= OC_NI_WHICH_MAX) return OC_NI_PARAMS_TOO_LARGE;
                if (tokens[child].type != OC_JSON_STRING) return OC_NI_WRONG_TYPE;
                rc = oc_ni_bin_copy_result(oc_json_copy_string(json, &tokens[child],
                    request->bins[request->bin_count], OC_NI_BIN_MAX));
                if (rc != OC_NI_OK) return rc;
                request->bin_count++;
            }
        }
    }
    if (oc_json_object_get(json, tokens, token_count, params, "systemRunPlan", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (tokens[value].type != OC_JSON_OBJECT) return OC_NI_WRONG_TYPE;
        if (!oc_ni_object_keys_ok(json, tokens, token_count, value)) return OC_NI_PARSE_ERROR;
        rc = oc_ni_copy_field(json, tokens, token_count, value, "commandText",
            request->approval_plan_command_line, sizeof(request->approval_plan_command_line), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found || request->approval_plan_command_line[0] == '\0') return OC_NI_MISSING_PARAM;
        rc = oc_ni_copy_field(json, tokens, token_count, value, "commandPreview",
            request->approval_plan_preview, sizeof(request->approval_plan_preview), &found);
        if (rc != OC_NI_OK) return rc;
        /* The directory the approval showed (#51); null: none. */
        rc = oc_ni_copy_field(json, tokens, token_count, value, "cwd",
            request->plan_cwd, sizeof(request->plan_cwd), &found);
        if (rc != OC_NI_OK) return rc;
        request->has_plan = 1;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "approvalSource",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        /* Set by the Gateway only after it consumed a matching approval record. */
        if (strcmp(approval_buffer, "auto-review") == 0 || strcmp(approval_buffer, "ask-fallback") == 0)
            request->gateway_authorized = 1;
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "idempotencyKey",
        request->idempotency_key, sizeof(request->idempotency_key), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) {
        rc = oc_ni_copy_field(json, tokens, token_count, params, "runId",
            request->idempotency_key, sizeof(request->idempotency_key), &found);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "prepareToken",
        request->prepare_token, sizeof(request->prepare_token), &found);
    if (rc != OC_NI_OK) return rc;

    rc = oc_ni_copy_field(json, tokens, token_count, params, "approval",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(approval_buffer, "approved") == 0) oc_ni_merge_approval(request, OC_NI_APPROVAL_APPROVED);
        else if (strcmp(approval_buffer, "denied") == 0) oc_ni_merge_approval(request, OC_NI_APPROVAL_DENIED);
        else return OC_NI_WRONG_TYPE;
    }

    if (oc_json_object_get(json, tokens, token_count, params, "approved", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) oc_ni_merge_approval(request, OC_NI_APPROVAL_APPROVED);
        else if (oc_json_token_equals(json, &tokens[value], "false")) oc_ni_merge_approval(request, OC_NI_APPROVAL_DENIED);
        else return OC_NI_WRONG_TYPE;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, params, "approvalDecision",
        approval_buffer, sizeof(approval_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (found) {
        if (strcmp(approval_buffer, "allow") == 0 || strcmp(approval_buffer, "allow-once") == 0 ||
            strcmp(approval_buffer, "allow-always") == 0) oc_ni_merge_approval(request, OC_NI_APPROVAL_APPROVED);
        else if (strcmp(approval_buffer, "deny") == 0) oc_ni_merge_approval(request, OC_NI_APPROVAL_DENIED);
        else return OC_NI_WRONG_TYPE;
    }

    if (oc_json_object_get(json, tokens, token_count, params, "overwrite", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_token_equals(json, &tokens[value], "true")) request->overwrite = 1;
        else if (oc_json_token_equals(json, &tokens[value], "false")) request->overwrite = 0;
        else return OC_NI_WRONG_TYPE;
    }
    if (oc_json_object_get(json, tokens, token_count, params, "offset", &value) == OC_JSON_OK &&
        !oc_ni_is_null(json, &tokens[value])) {
        if (oc_json_get_ulong(json, &tokens[value], &request->offset) != OC_JSON_OK) return OC_NI_WRONG_TYPE;
        request->has_offset = 1;
    }
    if (request->command == OC_NI_CMD_APP_UPDATE) {
        rc = oc_ni_parse_manifest(json, tokens, token_count, params, &request->update);
        if (rc != OC_NI_OK) return rc;
    }
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxOutputBytes", &request->max_output_bytes);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxWidth", &request->max_width);
    if (rc != OC_NI_OK) return rc;
    rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "maxHeight", &request->max_height);
    if (rc != OC_NI_OK) return rc;
    if (request->timeout_ms == 0UL) {
        unsigned long ticks;
        ticks = 0UL;
        rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "timeoutTicks", &ticks);
        if (rc != OC_NI_OK) return rc;
        /* Legacy 1/50 s ticks; saturate instead of wrapping. */
        request->timeout_ms = ticks > (unsigned long)-1 / OC_NI_MS_PER_TICK ?
            (unsigned long)-1 : ticks * OC_NI_MS_PER_TICK;
    }
    /* system.run's own command limit (exec timeout); the envelope's is the
     * Gateway's wait for the answer. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN) {
        rc = oc_ni_copy_ulong_field(json, tokens, token_count, params, "timeoutMs", &request->run_timeout_ms);
        if (rc != OC_NI_OK) return rc;
    }
    return OC_NI_OK;
}

oc_ni_result oc_ni_parse_cancel(const char *json, size_t length, char *id, size_t id_capacity)
{
    oc_json_token tokens[OC_NI_TOKEN_CAPACITY];
    unsigned int token_count;
    unsigned int payload;
    char type_buffer[32];
    int found;
    oc_ni_result rc;
    if (json == NULL || id == NULL || id_capacity == 0U) return OC_NI_INVALID_ARGUMENT;
    if (length > OC_NI_JSON_MAX) return OC_NI_PARAMS_TOO_LARGE;
    if (oc_json_parse(json, length, tokens, OC_NI_TOKEN_CAPACITY, OC_NI_JSON_DEPTH, &token_count) != OC_JSON_OK)
        return OC_NI_PARSE_ERROR;
    if (token_count == 0U || tokens[0].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    if (!oc_ni_object_keys_ok(json, tokens, token_count, 0U)) return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "type", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "event") != 0) return OC_NI_WRONG_TYPE;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "event", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "node.invoke.cancel") != 0) return OC_NI_WRONG_TYPE;
    if (oc_json_object_get(json, tokens, token_count, 0U, "payload", &payload) != OC_JSON_OK ||
        tokens[payload].type != OC_JSON_OBJECT) return OC_NI_PARSE_ERROR;
    /* A repeated invokeId must not cancel another invocation than meant. */
    if (!oc_ni_object_keys_ok(json, tokens, token_count, payload)) return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, payload, "invokeId", id, id_capacity, &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || id[0] == '\0') return OC_NI_PARSE_ERROR;
    return OC_NI_OK;
}

void oc_ni_dispatcher_init(oc_ni_dispatcher *dispatcher, const oc_ni_platform *platform)
{
    if (dispatcher == NULL) return;
    memset(dispatcher, 0, sizeof(*dispatcher));
    dispatcher->platform = platform;
    dispatcher->next_wire_request_id = 1UL;
}

void oc_ni_dispatcher_set_now(oc_ni_dispatcher *dispatcher, unsigned long now)
{
    if (dispatcher == NULL) return;
    dispatcher->now = now;
}

void oc_ni_dispatcher_set_trust(oc_ni_dispatcher *dispatcher, oc_ni_trust trust)
{
    if (dispatcher == NULL) return;
    dispatcher->trust = trust == OC_NI_TRUST_TRUSTED ? OC_NI_TRUST_TRUSTED : OC_NI_TRUST_SAFE;
}

int oc_ni_take_audit(oc_ni_dispatcher *dispatcher, char *out, size_t capacity)
{
    if (dispatcher == NULL || out == NULL || capacity == 0U || !dispatcher->audit_pending) return 0;
    strncpy(out, dispatcher->audit, capacity - 1U);
    out[capacity - 1U] = '\0';
    dispatcher->audit_pending = 0;
    dispatcher->audit[0] = '\0';
    return 1;
}

static oc_ni_invocation *oc_ni_find_active(oc_ni_dispatcher *dispatcher, const char *id)
{
    unsigned int i;
    for (i = 0U; i < OC_NI_SLOTS; i++) {
        oc_ni_invocation *slot;
        slot = &dispatcher->slots[i];
        if (slot->in_use && strcmp(slot->id, id) == 0) return slot;
    }
    return NULL;
}

/* Wrap-safe (#47): only the time since oc_ni_begin counts. The clock is
 * 32-bit milliseconds (oc_ni_clock) on every host, so the difference is
 * taken modulo 2^32 also where unsigned long is wider. */
static int oc_ni_expired(const oc_ni_dispatcher *dispatcher, const oc_ni_invocation *slot)
{
    return slot->has_deadline &&
        ((dispatcher->now - slot->started) & 0xFFFFFFFFUL) > slot->timeout_ms;
}

/* Records why a request was refused before it got a slot. */
static oc_ni_result oc_ni_reject(
    oc_ni_dispatcher *dispatcher,
    oc_ni_result reason,
    const char *what,
    const char *value)
{
    oc_buffer detail;
    oc_buffer_init(&detail, dispatcher->detail, sizeof(dispatcher->detail));
    oc_buffer_append_text(&detail, reason == OC_NI_MISSING_PARAM ? "missing parameter " : "rejected ");
    oc_buffer_append_text(&detail, what);
    if (value != NULL) {
        oc_buffer_append_text(&detail, " '");
        oc_buffer_append_text(&detail, value);
        oc_buffer_append_text(&detail, "' (absolute AmigaDOS path required, no / or . parts)");
    }
    if (!oc_buffer_finish(&detail)) dispatcher->detail[0] = '\0';
    return reason;
}

oc_ni_result oc_ni_begin(oc_ni_dispatcher *dispatcher, const oc_ni_request *request)
{
    oc_ni_invocation *slot;
    oc_ni_invocation *existing;
    unsigned int i;
    if (dispatcher == NULL || request == NULL) return OC_NI_INVALID_ARGUMENT;
    if (request->id[0] == '\0' || request->node_id[0] == '\0' ||
        request->command == OC_NI_CMD_NONE) return OC_NI_INVALID_ARGUMENT;
    dispatcher->detail[0] = '\0';

    if (oc_ni_command_needs_path(request->command)) {
        if (request->path[0] == '\0') return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "path", NULL);
        if (oc_amiga_path_validate(request->path) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "path", request->path);
    }
    if (request->command == OC_NI_CMD_FS_RENAME) {
        if (request->to_path[0] == '\0') return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "toPath", NULL);
        if (oc_amiga_path_validate(request->to_path) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "toPath", request->to_path);
    }
    if ((request->command == OC_NI_CMD_FS_WRITE_FILE || request->command == OC_NI_CMD_FS_MKDIR ||
         request->command == OC_NI_CMD_FS_RENAME || request->command == OC_NI_CMD_FS_DELETE) &&
        oc_amiga_path_is_volume_root(request->path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "path (a volume root cannot be changed)", NULL);
    if (request->command == OC_NI_CMD_FS_RENAME && oc_amiga_path_is_volume_root(request->to_path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "toPath (a volume root cannot be changed)", NULL);
    if (oc_ni_command_needs_path(request->command) && oc_ni_path_is_install_state(request->path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED,
            "path (AmiCrab installation state is not accessible via fs.*)", NULL);
    if (request->command == OC_NI_CMD_FS_RENAME && oc_ni_path_is_install_state(request->to_path))
        return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED,
            "toPath (AmiCrab installation state is not accessible via fs.*)", NULL);
    if (oc_ni_command_needs_path(request->command)) {
        int ancestors;
        ancestors = request->command == OC_NI_CMD_FS_RENAME || request->command == OC_NI_CMD_FS_DELETE;
        /* The owner's custom state files could not all be registered. */
        if (dispatcher->protect_failed)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED,
                "path (fs.* is closed: the installation state could not be protected)", NULL);
        if (oc_ni_path_is_registered(dispatcher, request->path, ancestors))
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED,
                "path (AmiCrab installation state is not accessible via fs.*)", NULL);
        if (request->command == OC_NI_CMD_FS_RENAME && oc_ni_path_is_registered(dispatcher, request->to_path, 0))
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED,
                "toPath (AmiCrab installation state is not accessible via fs.*)", NULL);
    }
    if (request->command == OC_NI_CMD_FS_WRITE_FILE && !request->data_present)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "data or dataBase64", NULL);
    if (request->command == OC_NI_CMD_APP_UPDATE && request->update.count == 0U)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "files", NULL);
    if (request->command == OC_NI_CMD_SYSTEM_WHICH && request->bin_count == 0U)
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "bins", NULL);
    if ((request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE ||
         request->command == OC_NI_CMD_SYSTEM_RUN) && request->command_argv_json[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "command", NULL);
    if ((request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE ||
         (request->command == OC_NI_CMD_SYSTEM_RUN && !request->has_plan)) &&
        request->command_line[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "rawCommand", NULL);
    /* The native layer runs exactly one script line (C-H2): a line break
     * would start a second command the approval did not show, a directive
     * or continuation would change how the line runs. Same rule as the
     * native layer's own check; prepare refuses what run would refuse. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE && !oc_ni_run_line_ok(request->command_line))
        return oc_ni_reject(dispatcher, OC_NI_WRONG_TYPE,
            "command line (one shell line: no control characters, no leading '.', no trailing '+')", NULL);
    if (request->command == OC_NI_CMD_SYSTEM_RUN) {
        if (!oc_ni_run_line_ok(oc_ni_run_command_line(request)))
            return oc_ni_reject(dispatcher, OC_NI_WRONG_TYPE,
                "command line (one shell line: no control characters, no leading '.', no trailing '+')", NULL);
    }
    /* A cwd the run would be refused for is refused by prepare too (#51). */
    if (request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE || request->command == OC_NI_CMD_SYSTEM_RUN) {
        if (request->cwd[0] != '\0' && oc_amiga_path_validate(request->cwd) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "cwd", request->cwd);
        if (request->plan_cwd[0] != '\0' && oc_amiga_path_validate(request->plan_cwd) != OC_AMIGA_PATH_OK)
            return oc_ni_reject(dispatcher, OC_NI_PATH_REJECTED, "systemRunPlan.cwd", request->plan_cwd);
    }
    /* With a cwd: the program must not depend on it, and the platform
     * must be able to enter it - both before any approval (#51). */
    if ((request->command == OC_NI_CMD_SYSTEM_RUN_PREPARE && request->cwd[0] != '\0') ||
        (request->command == OC_NI_CMD_SYSTEM_RUN && oc_ni_run_cwd(request) != NULL)) {
        const char *line;
        line = request->command == OC_NI_CMD_SYSTEM_RUN ? oc_ni_run_command_line(request) : request->command_line;
        if (!oc_ni_run_line_cwd_ok(line))
            return oc_ni_reject(dispatcher, OC_NI_WRONG_TYPE,
                "command with a cwd (the program must be an absolute path such as C:List; a bare "
                "name is looked up in the cwd first; no ` or |)", NULL);
        if (dispatcher->platform == NULL || dispatcher->platform->system_run_bounded == NULL)
            return oc_ni_reject(dispatcher, OC_NI_UNSUPPORTED_COMMAND,
                "cwd (this platform cannot run a command in another directory)", NULL);
    }
    if (request->command == OC_NI_CMD_SYSTEM_RUN) {
        /* Too short for a run and its answer: refused before admission,
         * so nothing starts and no approval is asked for (M1). */
        if (oc_ni_run_timeout_ms(request) == 0UL)
            return oc_ni_reject(dispatcher, OC_NI_WRONG_TYPE,
                "timeoutMs (the Gateway's wait is too short for a bounded system.run and its answer)", NULL);
    }
    if (oc_ni_command_is_mutating(request->command) && request->idempotency_key[0] == '\0')
        return oc_ni_reject(dispatcher, OC_NI_MISSING_PARAM, "idempotencyKey", NULL);

    existing = oc_ni_find_active(dispatcher, request->id);
    if (existing != NULL && !existing->result_emitted) return OC_NI_DUPLICATE_ID;

    /* An id that was answered before takes over its own retired slot
     * (#54): never two slots with one id, where the lookup would find the
     * old one, never answer and leave the new one occupied for good. */
    slot = existing;
    for (i = 0U; slot == NULL && i < OC_NI_SLOTS; i++) {
        if (!dispatcher->slots[i].in_use) slot = &dispatcher->slots[i];
    }
    if (slot == NULL) {
        /* Reuse a retired slot; keep running invocations intact. */
        for (i = 0U; i < OC_NI_SLOTS; i++) {
            if (dispatcher->slots[i].result_emitted) { slot = &dispatcher->slots[i]; break; }
        }
    }
    if (slot == NULL) return OC_NI_BUSY;
    memset(slot, 0, sizeof(*slot));
    slot->in_use = 1;
    strcpy(slot->id, request->id);
    strcpy(slot->node_id, request->node_id);
    slot->command = request->command;
    if (request->timeout_ms > 0UL) {
        slot->has_deadline = 1;
        slot->started = dispatcher->now;
        slot->timeout_ms = request->timeout_ms;
    }
    return OC_NI_OK;
}

unsigned long oc_ni_run_timeout_ms(const oc_ni_request *request)
{
    unsigned long limit;
    if (request == NULL) return OC_NI_RUN_TIMEOUT_DEFAULT_MS;
    limit = request->run_timeout_ms;
    if (limit == 0UL) limit = OC_NI_RUN_TIMEOUT_DEFAULT_MS;
    if (limit < OC_NI_RUN_TIMEOUT_MIN_MS) limit = OC_NI_RUN_TIMEOUT_MIN_MS;
    if (limit > OC_NI_RUN_TIMEOUT_MAX_MS) limit = OC_NI_RUN_TIMEOUT_MAX_MS;
    /* The Gateway stops waiting at the envelope's timeoutMs: break, grace,
     * cleanup and the answer must fit before it (M1). */
    if (request->timeout_ms != 0UL) {
        unsigned long room;
        if (request->timeout_ms < OC_NI_RUN_REPLY_MARGIN_MS + OC_NI_RUN_TIMEOUT_MIN_MS) return 0UL;
        room = request->timeout_ms - OC_NI_RUN_REPLY_MARGIN_MS;
        if (limit > room) limit = room;
    }
    return limit;
}

const char *oc_ni_run_cwd(const oc_ni_request *request)
{
    if (request == NULL) return NULL;
    if (request->cwd[0] != '\0') return request->cwd;
    if (request->has_plan && request->plan_cwd[0] != '\0') return request->plan_cwd;
    return NULL;
}

size_t oc_ni_run_script(char *out, size_t capacity, const char *command_line, const char *rc_path)
{
    oc_buffer buffer;
    if (out == NULL || capacity == 0U) return 0U;
    out[0] = '\0';
    if (!oc_ni_run_line_ok(command_line) || !oc_ni_run_line_ok(rc_path)) return 0U;
    oc_buffer_init(&buffer, out, capacity);
    /* Only the oc_ni_run_script_helper commands, which the native layer
     * checks are resident before it runs this in a cwd (#51). */
    oc_buffer_append_text(&buffer, oc_ni_run_script_helper(0U));
    oc_buffer_append_text(&buffer, " 2147483647\n");
    oc_buffer_append_text(&buffer, oc_ni_run_script_helper(1U));
    oc_buffer_append_char(&buffer, ' ');
    oc_buffer_append_ulong(&buffer, OC_NI_RUN_STACK_BYTES);
    oc_buffer_append_char(&buffer, '\n');
    oc_buffer_append_text(&buffer, command_line);
    oc_buffer_append_char(&buffer, '\n');
    oc_buffer_append_text(&buffer, oc_ni_run_script_helper(2U));
    oc_buffer_append_text(&buffer, " >");
    oc_buffer_append_text(&buffer, rc_path);
    oc_buffer_append_text(&buffer, " $RC\n");
    if (!oc_buffer_finish(&buffer)) {
        out[0] = '\0';
        return 0U;
    }
    return buffer.length;
}

const char *oc_ni_run_script_helper(unsigned int index)
{
    static const char *const helpers[] = { "FailAt", "Stack", "Echo" };
    return index < sizeof(helpers) / sizeof(helpers[0]) ? helpers[index] : NULL;
}

int oc_ni_run_line_cwd_ok(const char *line)
{
    size_t i;
    size_t start;
    size_t end;
    if (line == NULL) return 0;
    for (i = 0U; line[i] != '\0'; i++)
        if (line[i] == '`' || line[i] == '|') return 0;
    i = 0U;
    while (line[i] == ' ' || line[i] == '\t') i++;
    if (line[i] == '"') {
        /* Quoted program name; '*' escapes the next character. */
        start = ++i;
        while (line[i] != '\0' && line[i] != '"') {
            if (line[i] == '*') {
                if (line[i + 1U] == '\0') return 0;
                i++;
            }
            i++;
        }
        if (line[i] != '"') return 0;
        end = i;
    } else {
        start = i;
        while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t') {
            if (line[i] == '"') return 0;
            i++;
        }
        end = i;
    }
    /* A device, volume or assign name before the ':'; a leading ':' is
     * the current directory's volume and so depends on the cwd. */
    for (i = start; i < end; i++) {
        if (line[i] == ':') return i > start;
        if (line[i] == '/') return 0;
    }
    return 0;
}

void oc_ni_clock_init(oc_ni_clock *clock, unsigned long start_ms)
{
    if (clock == NULL) return;
    memset(clock, 0, sizeof(*clock));
    clock->ms = start_ms;
}

/* The clock's value: whole ms plus the part of a second still pending. */
static unsigned long oc_ni_clock_value(const oc_ni_clock *clock)
{
    if (!clock->eclock_valid || clock->frequency == 0UL) return clock->ms;
    return clock->ms + clock->pending * 1000UL / clock->frequency;
}

/* Folds the pending fraction into ms before a new base is taken. */
static void oc_ni_clock_settle(oc_ni_clock *clock)
{
    clock->ms = oc_ni_clock_value(clock);
    clock->pending = 0UL;
    clock->eclock_valid = 0;
}

unsigned long oc_ni_clock_eclock(oc_ni_clock *clock, unsigned long hi, unsigned long lo,
    unsigned long frequency)
{
    unsigned long delta_hi;
    unsigned long delta_lo;
    unsigned long quotient;
    unsigned long remainder;
    int byte;
    if (clock == NULL) return 0UL;
    hi &= 0xFFFFFFFFUL;
    lo &= 0xFFFFFFFFUL;
    clock->coarse_valid = 0;
    if (frequency == 0UL || frequency > OC_NI_CLOCK_MAX_FREQUENCY) {
        oc_ni_clock_settle(clock);
        return clock->ms;
    }
    if (!clock->eclock_valid || frequency != clock->frequency ||
        hi < clock->eclock_hi || (hi == clock->eclock_hi && lo < clock->eclock_lo)) {
        /* New base: first reading, another E-clock, or one that went back. */
        oc_ni_clock_settle(clock);
        clock->eclock_valid = 1;
        clock->eclock_hi = hi;
        clock->eclock_lo = lo;
        clock->frequency = frequency;
        return clock->ms;
    }
    /* 64-bit difference in two 32-bit words. */
    delta_lo = (lo - clock->eclock_lo) & 0xFFFFFFFFUL;
    delta_hi = (hi - clock->eclock_hi - (lo < clock->eclock_lo ? 1UL : 0UL)) & 0xFFFFFFFFUL;
    clock->eclock_hi = hi;
    clock->eclock_lo = lo;
    /* Long division by the frequency, a byte at a time: the remainder
     * stays below 2^22, shifted by 8 below 2^30 - no 64-bit type needed.
     * Whole seconds beyond 32 bits only drop multiples of 2^32 ms. */
    quotient = 0UL;
    remainder = 0UL;
    for (byte = 7; byte >= 0; byte--) {
        unsigned long part;
        part = byte >= 4 ? (delta_hi >> ((byte - 4) * 8)) & 0xFFUL : (delta_lo >> (byte * 8)) & 0xFFUL;
        remainder = (remainder << 8) | part;
        quotient = ((quotient << 8) | (remainder / frequency)) & 0xFFFFFFFFUL;
        remainder %= frequency;
    }
    clock->ms = (clock->ms + quotient * 1000UL) & 0xFFFFFFFFUL;
    clock->pending += remainder;
    if (clock->pending >= frequency) {
        clock->pending -= frequency;
        clock->ms = (clock->ms + 1000UL) & 0xFFFFFFFFUL;
    }
    return oc_ni_clock_value(clock) & 0xFFFFFFFFUL;
}

unsigned long oc_ni_clock_coarse(oc_ni_clock *clock, unsigned long coarse_ms)
{
    unsigned long step;
    if (clock == NULL) return 0UL;
    coarse_ms &= 0xFFFFFFFFUL;
    if (clock->eclock_valid) oc_ni_clock_settle(clock);
    if (clock->coarse_valid) {
        step = (coarse_ms - clock->coarse) & 0xFFFFFFFFUL;
        /* More than half the range: the time of day went back. */
        if (step <= 0x7FFFFFFFUL) clock->ms = (clock->ms + step) & 0xFFFFFFFFUL;
    }
    clock->coarse_valid = 1;
    clock->coarse = coarse_ms;
    return clock->ms;
}

int oc_ni_run_line_ok(const char *line)
{
    size_t i;
    size_t last;
    int blank;
    if (line == NULL) return 0;
    blank = 1;
    last = 0U;
    for (i = 0U; line[i] != '\0'; i++) {
        unsigned char c;
        c = (unsigned char)line[i];
        if ((c < 0x20U && c != '\t') || c == 0x7FU || (c >= 0x80U && c <= 0x9FU)) return 0;
        if (c != ' ' && c != '\t') {
            /* A directive only counts at the start of the line. */
            if (blank && c == '.') return 0;
            blank = 0;
            last = i;
        }
    }
    if (blank) return 0;
    return line[last] != '+';
}

void oc_ni_run_watch_start(oc_ni_run_watch *watch, unsigned long timeout_ms, unsigned long now_ms)
{
    if (watch == NULL) return;
    memset(watch, 0, sizeof(*watch));
    watch->timeout_ms = timeout_ms;
    watch->started_ms = now_ms;
}

oc_ni_run_step oc_ni_run_watch_poll(oc_ni_run_watch *watch, unsigned long now_ms,
    int rc_ready, int alive, int released, int cancel)
{
    if (watch == NULL || watch->finished) return OC_NI_RUN_STEP_DONE;
    if (alive) watch->seen_alive = 1;
    /* Evidence of an end: the record, a child seen and now gone, or (for
     * a child never seen) its output released after the start window.
     * Not finding a never seen child proves nothing (H1). */
    if (rc_ready || (!alive && watch->seen_alive)) {
        watch->finished = 1;
        return OC_NI_RUN_STEP_DONE;
    }
    if (!alive && released && now_ms - watch->started_ms >= OC_NI_RUN_START_WINDOW_MS) {
        watch->finished = 1;
        watch->unseen_ended = 1;
        return OC_NI_RUN_STEP_DONE;
    }
    if (watch->broken) {
        /* Unsigned differences stay right across a clock wrap. */
        if (now_ms - watch->break_ms >= OC_NI_RUN_BREAK_GRACE_MS) {
            watch->finished = 1;
            return OC_NI_RUN_STEP_ABANDON;
        }
        return OC_NI_RUN_STEP_WAIT;
    }
    if (cancel) watch->cancelled = 1;
    else if (now_ms - watch->started_ms >= watch->timeout_ms) watch->timed_out = 1;
    else return OC_NI_RUN_STEP_WAIT;
    watch->broken = 1;
    watch->break_ms = now_ms;
    return OC_NI_RUN_STEP_BREAK;
}

oc_ni_run_output oc_ni_run_output_from_lock(int locked, long io_error)
{
    if (locked) return OC_NI_RUN_OUTPUT_RELEASED;
    if (io_error == OC_NI_DOS_OBJECT_IN_USE) return OC_NI_RUN_OUTPUT_HELD;
    return OC_NI_RUN_OUTPUT_UNKNOWN;
}

oc_ni_run_name_state oc_ni_run_name_from_lock(int locked, long io_error)
{
    if (locked || io_error == OC_NI_DOS_OBJECT_IN_USE) return OC_NI_RUN_NAME_TAKEN;
    if (io_error == OC_NI_DOS_OBJECT_NOT_FOUND) return OC_NI_RUN_NAME_FREE;
    return OC_NI_RUN_NAME_ERROR;
}

void oc_ni_run_observe(oc_ni_run_evidence *evidence, const oc_ni_run_probe *probe)
{
    int candidate;
    oc_ni_run_output output;
    /* The candidate is taken first: an output still held afterwards shows
     * that the handle was the run's own when the candidate was taken. */
    candidate = probe->snapshot(probe->user);
    output = probe->output(probe->user);
    evidence->released = output == OC_NI_RUN_OUTPUT_RELEASED;
    evidence->alive = 0;
    if (!candidate) return;
    if (output == OC_NI_RUN_OUTPUT_HELD) {
        if (!evidence->seen) {
            probe->adopt(probe->user);
            evidence->seen = 1;
        }
        evidence->alive = 1;
    } else if (output == OC_NI_RUN_OUTPUT_UNKNOWN && evidence->seen) {
        /* No evidence either way: keep waiting for the adopted child. */
        evidence->alive = 1;
    }
    /* RELEASED: the handle may already belong to someone else. */
}

int oc_ni_run_send_break(oc_ni_run_evidence *evidence, const oc_ni_run_probe *probe)
{
    if (!probe->snapshot(probe->user)) return 0;
    if (probe->output(probe->user) != OC_NI_RUN_OUTPUT_HELD) return 0;
    if (!evidence->seen) {
        probe->adopt(probe->user);
        evidence->seen = 1;
    }
    if (!probe->signal(probe->user)) return 0;
    evidence->signals++;
    return 1;
}

int oc_ni_run_end_confirmed(const oc_ni_run_probe *probe)
{
    /* Both states are final for the child: gone stays gone, closed stays
     * closed; a later stale match only delays the confirmation. */
    if (probe->snapshot(probe->user)) return 0;
    return probe->output(probe->user) == OC_NI_RUN_OUTPUT_RELEASED;
}

unsigned long oc_ni_run_cleanup_wait_ms(unsigned long elapsed_ms)
{
    unsigned long left;
    if (elapsed_ms >= OC_NI_RUN_CLEANUP_MS) return 0UL;
    left = OC_NI_RUN_CLEANUP_MS - elapsed_ms;
    return left < OC_NI_RUN_CLEANUP_STEP_MS ? left : OC_NI_RUN_CLEANUP_STEP_MS;
}

void oc_ni_run_supervise(const oc_ni_run_probe *probe, unsigned long timeout_ms,
    oc_ni_run_outcome *outcome, oc_ni_run_supervision *result)
{
    oc_ni_run_watch watch;
    oc_ni_run_evidence evidence;
    oc_ni_run_step step;
    int rc_seen;
    memset(outcome, 0, sizeof(*outcome));
    memset(result, 0, sizeof(*result));
    memset(&evidence, 0, sizeof(evidence));
    rc_seen = 0;
    oc_ni_run_watch_start(&watch, timeout_ms, probe->now_ms(probe->user));
    for (;;) {
        int cancel;
        int rc_ready;
        cancel = probe->wait(probe->user, OC_NI_RUN_POLL_MS);
        rc_ready = probe->read_rc(probe->user, &outcome->has_exit_code, &outcome->exit_code);
        if (rc_ready) rc_seen = 1;
        oc_ni_run_observe(&evidence, probe);
        step = oc_ni_run_watch_poll(&watch, probe->now_ms(probe->user), rc_ready, evidence.alive,
            evidence.released, cancel);
        if (step == OC_NI_RUN_STEP_BREAK) (void)oc_ni_run_send_break(&evidence, probe);
        else if (step == OC_NI_RUN_STEP_DONE || step == OC_NI_RUN_STEP_ABANDON) break;
    }
    outcome->timed_out = watch.timed_out;
    outcome->cancelled = watch.cancelled;
    /* A broken run's record, if any, belongs to the break, not a result. */
    if (watch.broken) {
        outcome->has_exit_code = 0;
        outcome->exit_code = 0L;
    }
    result->broken = watch.broken;
    result->seen = evidence.seen || rc_seen;
    /* Evidence of the end (H1): seen or recorded, gone, output released.
     * Bounded by OC_NI_RUN_CLEANUP_MS plus one last check (L1). */
    if (step == OC_NI_RUN_STEP_DONE && result->seen) {
        unsigned long start;
        start = probe->now_ms(probe->user);
        for (;;) {
            unsigned long wait_ms;
            if (oc_ni_run_end_confirmed(probe)) {
                result->confirmed = 1;
                break;
            }
            wait_ms = oc_ni_run_cleanup_wait_ms(probe->now_ms(probe->user) - start);
            if (wait_ms == 0UL) break;
            (void)probe->wait(probe->user, wait_ms);
        }
    }
    result->signals = evidence.signals;
    if (!result->confirmed) {
        /* Abandoned or unconfirmed: no exit code, no success (M3). */
        outcome->abandoned = 1;
        outcome->has_exit_code = 0;
        outcome->exit_code = 0L;
        return;
    }
    /* Seen and gone before the record was read: it is written before the
     * shell ends, so look once more (not after a break). */
    if (!watch.broken && !rc_seen)
        (void)probe->read_rc(probe->user, &outcome->has_exit_code, &outcome->exit_code);
}

oc_ni_result oc_ni_cancel(oc_ni_dispatcher *dispatcher, const char *id)
{
    oc_ni_invocation *slot;
    if (dispatcher == NULL || id == NULL || id[0] == '\0') return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    slot->cancelled = 1;
    return OC_NI_OK;
}

oc_ni_result oc_ni_emit_progress(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    unsigned int stage,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_buffer buffer;
    char chunk[32];
    oc_buffer chunk_buffer;
    if (dispatcher == NULL || id == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    slot->progress_sequence++;
    oc_buffer_init(&chunk_buffer, chunk, sizeof(chunk));
    oc_buffer_append_text(&chunk_buffer, "stage ");
    oc_buffer_append_ulong(&chunk_buffer, (unsigned long)stage);
    if (!oc_buffer_finish(&chunk_buffer)) return OC_NI_BUFFER_TOO_SMALL;
    oc_buffer_init(&buffer, out, out_capacity);
    oc_buffer_append_text(&buffer, "{\"type\":\"req\",\"id\":\"amiga-");
    oc_buffer_append_ulong(&buffer, dispatcher->next_wire_request_id++);
    oc_buffer_append_text(&buffer, "\",\"method\":\"node.invoke.progress\",\"params\":{\"invokeId\":");
    oc_buffer_append_json_string(&buffer, slot->id);
    oc_buffer_append_text(&buffer, ",\"nodeId\":");
    oc_buffer_append_json_string(&buffer, slot->node_id);
    oc_buffer_append_text(&buffer, ",\"seq\":");
    oc_buffer_append_ulong(&buffer, slot->progress_sequence);
    oc_buffer_append_text(&buffer, ",\"chunk\":");
    oc_buffer_append_json_string(&buffer, chunk);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) {
        slot->progress_sequence--;
        return OC_NI_BUFFER_TOO_SMALL;
    }
    *out_length = buffer.length;
    return OC_NI_OK;
}

/* Opening of every node.invoke.result request frame, up to the payload. */
static void oc_ni_begin_result(
    oc_ni_dispatcher *dispatcher,
    oc_buffer *buffer,
    const char *id,
    const char *node_id,
    int ok)
{
    oc_buffer_append_text(buffer, "{\"type\":\"req\",\"id\":\"amiga-");
    oc_buffer_append_ulong(buffer, dispatcher->next_wire_request_id++);
    oc_buffer_append_text(buffer, "\",\"method\":\"node.invoke.result\",\"params\":{\"id\":");
    oc_buffer_append_json_string(buffer, id);
    oc_buffer_append_text(buffer, ",\"nodeId\":");
    oc_buffer_append_json_string(buffer, node_id);
    oc_buffer_append_text(buffer, ok ? ",\"ok\":true" : ",\"ok\":false");
}

/* {"type":"req",...,"params":{"id","nodeId","ok":false,"error":{code,message}}} */
static int oc_ni_write_error_frame(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *node_id,
    const char *wire_code,
    const char *message,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, id, node_id, 0);
    oc_buffer_append_text(&buffer, ",\"error\":{\"code\":");
    oc_buffer_append_json_string(&buffer, wire_code);
    oc_buffer_append_text(&buffer, ",\"message\":");
    oc_buffer_append_json_string(&buffer, message[0] != '\0' ? message : wire_code);
    /* error, params, frame */
    oc_buffer_append_text(&buffer, "}}}");
    if (!oc_buffer_finish(&buffer)) {
        /* A long detail must not cost the answer: retry with the code only. */
        if (message[0] == '\0') return 0;
        return oc_ni_write_error_frame(dispatcher, id, node_id, wire_code, "",
            out, out_capacity, out_length);
    }
    *out_length = buffer.length;
    return 1;
}

static int oc_ni_write_error_result(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const char *wire_code,
    const char *message,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    if (!oc_ni_write_error_frame(dispatcher, slot->id, slot->node_id, wire_code, message,
            out, out_capacity, out_length)) return 0;
    slot->result_emitted = 1;
    return 1;
}

static const char *oc_ni_command_label(oc_ni_command command)
{
    size_t i;
    for (i = 0U; i < sizeof(oc_ni_command_names) / sizeof(oc_ni_command_names[0]); i++)
        if (oc_ni_command_names[i].command == command) return oc_ni_command_names[i].name;
    return "unknown";
}

/*
 * "system.run [TRUSTED] list RAM: -> exit 0", "fs.rename [SAFE] RAM:a ->
 * RAM:b: approval-required". Only commands that change something or run a
 * program are audited.
 */
static void oc_ni_audit(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    const char *outcome,
    int has_number,
    long number)
{
    oc_buffer buffer;
    if (!oc_ni_command_is_mutating(request->command)) return;
    oc_buffer_init(&buffer, dispatcher->audit, sizeof(dispatcher->audit));
    oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
    oc_buffer_append_text(&buffer, dispatcher->trust == OC_NI_TRUST_TRUSTED ? " [TRUSTED] " : " [SAFE] ");
    if (request->command == OC_NI_CMD_SYSTEM_RUN) {
        oc_buffer_append_text(&buffer, oc_ni_run_command_line(request));
    } else if (request->command == OC_NI_CMD_APP_UPDATE) {
        oc_buffer_append_text(&buffer, request->update.version);
        oc_buffer_append_text(&buffer, " (");
        oc_buffer_append_ulong(&buffer, (unsigned long)request->update.count);
        oc_buffer_append_text(&buffer, " files)");
    } else {
        oc_buffer_append_text(&buffer, request->path);
        if (request->to_path[0] != '\0') {
            oc_buffer_append_text(&buffer, " -> ");
            oc_buffer_append_text(&buffer, request->to_path);
        }
        if (request->command == OC_NI_CMD_FS_WRITE_FILE) {
            oc_buffer_append_text(&buffer, " +");
            oc_buffer_append_ulong(&buffer, (unsigned long)request->data_length);
            if (request->has_offset) {
                oc_buffer_append_text(&buffer, " @");
                oc_buffer_append_ulong(&buffer, request->offset);
            }
            if (request->overwrite) oc_buffer_append_text(&buffer, " overwrite");
        }
    }
    oc_buffer_append_text(&buffer, ": ");
    oc_buffer_append_text(&buffer, outcome);
    if (has_number) {
        oc_buffer_append_char(&buffer, ' ');
        if (number < 0L) {
            oc_buffer_append_char(&buffer, '-');
            oc_buffer_append_ulong(&buffer, (unsigned long)(-number));
        } else oc_buffer_append_ulong(&buffer, (unsigned long)number);
    }
    if (!oc_buffer_finish(&buffer)) dispatcher->audit[sizeof(dispatcher->audit) - 1U] = '\0';
    dispatcher->audit_pending = 1;
}

/*
 * Wire code for an AmigaDOS error (dos/dos.h ERROR_*): 205 object not found,
 * 218 device not mounted, 225 not a DOS disk -> NOT_FOUND; 203 object exists
 * -> ALREADY_EXISTS; 214/222/223/224 protected -> PERMISSION_DENIED; 202
 * object in use, 216 directory not empty, 219 seek error (an append whose
 * offset is not the file size) -> FAILED_PRECONDITION; 210/212
 * invalid name / wrong type -> INVALID_REQUEST; anything else UNAVAILABLE.
 */
static const char *oc_ni_platform_wire_code(int code)
{
    switch (code) {
    case 205: case 218: case 225: return "NOT_FOUND";
    case 203: return "ALREADY_EXISTS";
    case 214: case 222: case 223: case 224: return "PERMISSION_DENIED";
    case 202: case 216: case 219: return "FAILED_PRECONDITION";
    case 210: case 212: return "INVALID_REQUEST";
    default: return "UNAVAILABLE";
    }
}

/* "fs.delete RAM:x: IoErr 205: object not found" */
static int oc_ni_write_platform_error(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    int code,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    char text[96];
    char message[OC_NI_PATH_MAX * 2U + 160U];
    oc_buffer buffer;
    const oc_ni_platform *platform;
    platform = dispatcher->platform;
    text[0] = '\0';
    if (platform != NULL && platform->describe_error != NULL)
        platform->describe_error(platform->user, code, text, sizeof(text));
    text[sizeof(text) - 1U] = '\0';
    oc_buffer_init(&buffer, message, sizeof(message));
    oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
    if (request->path[0] != '\0') {
        oc_buffer_append_char(&buffer, ' ');
        oc_buffer_append_text(&buffer, request->path);
    }
    if (request->to_path[0] != '\0') {
        oc_buffer_append_text(&buffer, " -> ");
        oc_buffer_append_text(&buffer, request->to_path);
    }
    oc_buffer_append_text(&buffer, ": IoErr ");
    oc_buffer_append_ulong(&buffer, (unsigned long)(code < 0 ? -code : code));
    if (text[0] != '\0') {
        oc_buffer_append_text(&buffer, ": ");
        oc_buffer_append_text(&buffer, text);
    }
    if (!oc_buffer_finish(&buffer)) message[0] = '\0';
    return oc_ni_write_error_result(dispatcher, slot, oc_ni_platform_wire_code(code), message,
        out, out_capacity, out_length);
}

/* How a successful payload reaches payloadJSON. The kind is fixed per
 * command, never guessed from the first byte of what a platform wrote. */
#define OC_NI_PAYLOAD_TEXT 0  /* text: {"value":"...","truncated":...}, cut to fit */
#define OC_NI_PAYLOAD_JSON 1  /* structured JSON built whole: sent as is or not at all */
#define OC_NI_PAYLOAD_NAMES 2 /* JSON array of names: cut only between entries */

/* Text callbacks get OC_NI_SCRATCH_MAX - 1 bytes and keep one for the NUL,
 * so text a platform had to stop is always longer than any output cap:
 * the core cut (at a character boundary) is the one that counts, and a
 * character a platform split at its own limit is never sent. */
typedef char oc_ni_platform_cut_beyond_cap[(OC_NI_OUTPUT_MAX + 2U < OC_NI_SCRATCH_MAX) ? 1 : -1];

/*
 * Where text cut at `cut` (< length) must end so it does not split a UTF-8
 * sequence: before the lead byte of a sequence that runs past the cut.
 * Bytes that are not well-formed UTF-8 stay as they are, NUL included;
 * binary (base64) reads never come here.
 */
static size_t oc_ni_utf8_cut(const char *text, size_t length, size_t cut)
{
    size_t lead;
    size_t need;
    unsigned char c;
    if (cut == 0U || cut >= length) return cut;
    lead = cut;
    while (lead > 0U && cut - lead < 3U && ((unsigned char)text[lead] & 0xc0U) == 0x80U) lead--;
    if (lead == cut) return cut;
    c = (unsigned char)text[lead];
    if (c >= 0xf8U) need = 0U;
    else if (c >= 0xf0U) need = 4U;
    else if (c >= 0xe0U) need = 3U;
    else if (c >= 0xc0U) need = 2U;
    else need = 0U;
    return need != 0U && lead + need > cut ? lead : cut;
}

/* One byte exactly as oc_buffer_append_json_string writes it. */
static size_t oc_ni_escape_byte(unsigned char c, char escaped[6])
{
    static const char hex[] = "0123456789abcdef";
    if (c == '"' || c == '\\') {
        escaped[0] = '\\';
        escaped[1] = (char)c;
        return 2U;
    }
    if (c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') {
        escaped[0] = '\\';
        escaped[1] = c == '\b' ? 'b' : c == '\f' ? 'f' : c == '\n' ? 'n' : c == '\r' ? 'r' : 't';
        return 2U;
    }
    if (c < 0x20U) {
        escaped[0] = '\\';
        escaped[1] = 'u';
        escaped[2] = '0';
        escaped[3] = '0';
        escaped[4] = hex[(c >> 4) & 0x0fU];
        escaped[5] = hex[c & 0x0fU];
        return 6U;
    }
    escaped[0] = (char)c;
    return 1U;
}

/* Bytes `length` bytes of text take once escaped into a JSON string. */
static size_t oc_ni_json_cost(const char *text, size_t length)
{
    char escaped[6];
    size_t cost;
    size_t i;
    cost = 0U;
    for (i = 0U; i < length; i++) cost += oc_ni_escape_byte((unsigned char)text[i], escaped);
    return cost;
}

/*
 * Appends `length` bytes of text (NUL bytes included, as \u0000) as a JSON
 * string, as far as the payload buffer (`inner_room` bytes) and the frame
 * the payload is escaped into once more (`outer_room` bytes) allow. Never
 * splits an escape or a UTF-8 sequence; sets *cut when text was left out
 * (C-W3, C-W4).
 */
static int oc_ni_append_bounded_string(oc_buffer *payload, const char *text, size_t length,
    size_t inner_room, size_t outer_room, int *cut)
{
    size_t inner;
    size_t outer;
    size_t i;
    /* The quotes: "" here, \"\" in the frame. */
    inner = 2U;
    outer = 4U;
    if (inner > inner_room || outer > outer_room) return 0;
    oc_buffer_append_char(payload, '"');
    i = 0U;
    while (i < length) {
        char escaped[4U * 6U];
        size_t unit;
        size_t unit_inner;
        size_t unit_outer;
        size_t k;
        unit = 1U;
        if ((unsigned char)text[i] >= 0xc0U)
            while (unit < 4U && i + unit < length && ((unsigned char)text[i + unit] & 0xc0U) == 0x80U) unit++;
        unit_inner = 0U;
        for (k = 0U; k < unit; k++)
            unit_inner += oc_ni_escape_byte((unsigned char)text[i + k], escaped + unit_inner);
        unit_outer = oc_ni_json_cost(escaped, unit_inner);
        if (inner + unit_inner > inner_room || outer + unit_outer > outer_room) {
            *cut = 1;
            break;
        }
        for (k = 0U; k < unit_inner; k++) oc_buffer_append_char(payload, escaped[k]);
        inner += unit_inner;
        outer += unit_outer;
        i += unit;
    }
    oc_buffer_append_char(payload, '"');
    return !payload->failed;
}

/* End (after the closing quote) of the JSON string starting at text[pos];
 * 0 if there is none or it is not a well-formed JSON string. */
static size_t oc_ni_string_end(const char *text, size_t length, size_t pos)
{
    if (pos >= length || text[pos] != '"') return 0U;
    pos++;
    while (pos < length && text[pos] != '"') {
        if ((unsigned char)text[pos] < 0x20U) return 0U;
        if (text[pos] == '\\') {
            size_t k;
            if (pos + 1U >= length) return 0U;
            if (text[pos + 1U] == 'u') {
                if (pos + 6U > length) return 0U;
                for (k = 2U; k < 6U; k++) {
                    char h;
                    h = text[pos + k];
                    if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F')))
                        return 0U;
                }
                pos += 6U;
                continue;
            }
            if (strchr("\"\\/bfnrt", text[pos + 1U]) == NULL || text[pos + 1U] == '\0') return 0U;
            pos += 2U;
            continue;
        }
        pos++;
    }
    return pos < length ? pos + 1U : 0U;
}

/* A platform's name list as fs_list_dir promises it: exactly `length`
 * bytes of '[' string (',' string)* ']', nothing before or after. */
static int oc_ni_name_list_valid(const char *names, size_t length)
{
    size_t pos;
    if (length < 2U || strlen(names) != length || names[0] != '[' || names[length - 1U] != ']') return 0;
    pos = 1U;
    if (names[pos] == ']') return pos + 1U == length;
    for (;;) {
        pos = oc_ni_string_end(names, length, pos);
        if (pos == 0U || pos >= length) return 0;
        if (names[pos] == ']') return pos + 1U == length;
        if (names[pos] != ',') return 0;
        pos++;
    }
}

/* device.info / device.status: a JSON object the platform built whole. */
static int oc_ni_object_valid(const char *json, size_t length)
{
    return length >= 2U && strlen(json) == length && json[0] == '{' && json[length - 1U] == '}';
}

/*
 * A name list that is complete and fits goes out as the plain array. A
 * longer one, or one the platform already had to stop, ends after the last
 * whole entry that fits `raw_cap` (maxOutputBytes) and the frame:
 * {"entries":[...],"truncated":true} (C-M2). Never cut inside a name.
 * `names` was checked by oc_ni_name_list_valid, so 0 here means it does
 * not fit ("result too large"); a malformed list is refused before.
 */
static int oc_ni_append_name_list(oc_buffer *payload, const char *names, int truncated,
    size_t raw_cap, size_t outer_room)
{
    static const char head[] = "{\"entries\":[";
    static const char tail[] = "],\"truncated\":true}";
    size_t length;
    size_t pos;
    size_t kept;
    size_t inner;
    size_t outer;
    size_t inner_room;
    length = strlen(names);
    inner_room = payload->capacity - 1U - payload->length;
    if (!truncated && length <= raw_cap && length <= inner_room &&
        oc_ni_json_cost(names, length) <= outer_room && length >= 2U &&
        names[0] == '[' && names[length - 1U] == ']') {
        oc_buffer_append_text(payload, names);
        return !payload->failed;
    }
    if (length < 2U || names[0] != '[') return 0;
    inner = (sizeof(head) - 1U) + (sizeof(tail) - 1U);
    outer = oc_ni_json_cost(head, sizeof(head) - 1U) + oc_ni_json_cost(tail, sizeof(tail) - 1U);
    if (inner > inner_room || outer > outer_room) return 0;
    kept = 1U;
    pos = 1U;
    while (pos < length && names[pos] != ']') {
        size_t start;
        size_t end;
        size_t piece_outer;
        start = pos;
        if (pos > 1U) {
            if (names[pos] != ',') return 0;
            pos++;
        }
        end = oc_ni_string_end(names, length, pos);
        if (end == 0U) return 0;
        piece_outer = oc_ni_json_cost(names + start, end - start);
        /* The array as maxOutputBytes counts it: '[' entries ']'. */
        if (end + 1U > raw_cap || inner + (end - start) > inner_room || outer + piece_outer > outer_room)
            break;
        inner += end - start;
        outer += piece_outer;
        kept = end;
        pos = end;
    }
    oc_buffer_append_text(payload, "{\"entries\":");
    for (pos = 0U; pos < kept; pos++) oc_buffer_append_char(payload, names[pos]);
    oc_buffer_append_text(payload, tail);
    return !payload->failed;
}

static int oc_ni_write_ok_result(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const char *payload,
    size_t payload_length,
    int kind,
    int truncated,
    const oc_ni_run_outcome *run,
    int replay,
    size_t raw_cap,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_buffer buffer;
    char payload_json[OC_BASE64_ENCODED_LENGTH(OC_NI_OUTPUT_MAX) + 256U];
    char suffix[320];
    oc_buffer payload_buffer;
    oc_buffer suffix_buffer;
    size_t outer_room;
    size_t head;
    /* The frame head first: what is left of out bounds the payload once
     * it is escaped into it (C-W4). */
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, slot->id, slot->node_id, 1);
    oc_buffer_append_text(&buffer, ",\"payloadJSON\":");
    if (buffer.failed) return 0;
    head = buffer.length;
    /* Then "<payload>" and "}}" and the terminating NUL. */
    if (out_capacity < head + 5U) return 0;
    outer_room = out_capacity - head - 5U;
    oc_buffer_init(&payload_buffer, payload_json, sizeof(payload_json));
    if (run != NULL || kind == OC_NI_PAYLOAD_TEXT) {
        int cut;
        int pass;
        size_t prefix_outer;
        size_t inner_room;
        if (run != NULL) {
            int known;
            /* An unconfirmed end has no trustworthy exit code (M3). */
            known = run->has_exit_code && !run->abandoned;
            oc_buffer_append_text(&payload_buffer, "{\"exitCode\":");
            if (!known) {
                oc_buffer_append_text(&payload_buffer, "null");
            } else if (run->exit_code < 0L) {
                oc_buffer_append_char(&payload_buffer, '-');
                oc_buffer_append_ulong(&payload_buffer, 0UL - (unsigned long)run->exit_code);
            } else oc_buffer_append_ulong(&payload_buffer, (unsigned long)run->exit_code);
            oc_buffer_append_text(&payload_buffer, ",\"timedOut\":");
            oc_buffer_append_text(&payload_buffer, run->timed_out ? "true" : "false");
            oc_buffer_append_text(&payload_buffer, ",\"success\":");
            oc_buffer_append_text(&payload_buffer,
                known && run->exit_code == 0L && !run->timed_out && !run->cancelled ?
                "true" : "false");
            oc_buffer_append_text(&payload_buffer, ",\"stdout\":");
        } else oc_buffer_append_text(&payload_buffer, "{\"value\":");
        if (payload_buffer.failed) return 0;
        prefix_outer = oc_ni_json_cost(payload_json, payload_buffer.length);
        cut = 0;
        /* Pass 0 measures the tail as "false" (the longer word); pass 1
         * writes it with the final truncated flag. */
        for (pass = 0; pass < 2; pass++) {
            oc_buffer_init(&suffix_buffer, suffix, sizeof(suffix));
            if (run != NULL) oc_buffer_append_text(&suffix_buffer, ",\"stderr\":\"\"");
            oc_buffer_append_text(&suffix_buffer, ",\"truncated\":");
            oc_buffer_append_text(&suffix_buffer, pass == 1 && (truncated || cut) ? "true" : "false");
            if (run != NULL && run->abandoned)
                oc_buffer_append_text(&suffix_buffer, run->timed_out ?
                    ",\"error\":\"timed out; the command ignored the break and may still be running\"" :
                    ",\"error\":\"the command's end could not be confirmed; it may still be running\"");
            else if (run != NULL && replay)
                /* Same fields as the original answer; its output is not kept (#55). */
                oc_buffer_append_text(&suffix_buffer,
                    ",\"error\":\"idempotent-replay: the command already ran; its output is not kept; not run again\"");
            oc_buffer_append_char(&suffix_buffer, '}');
            if (!oc_buffer_finish(&suffix_buffer)) return 0;
            if (pass == 1) break;
            if (payload_buffer.length + suffix_buffer.length + 1U > payload_buffer.capacity ||
                prefix_outer + oc_ni_json_cost(suffix, suffix_buffer.length) > outer_room) return 0;
            inner_room = payload_buffer.capacity - 1U - payload_buffer.length - suffix_buffer.length;
            if (!oc_ni_append_bounded_string(&payload_buffer, payload, payload_length, inner_room,
                    outer_room - prefix_outer - oc_ni_json_cost(suffix, suffix_buffer.length), &cut))
                return 0;
        }
        oc_buffer_append_text(&payload_buffer, suffix);
    } else if (kind == OC_NI_PAYLOAD_NAMES) {
        if (!oc_ni_append_name_list(&payload_buffer, payload, truncated, raw_cap, outer_room)) return 0;
    } else {
        /* Built whole by the node: cutting it would leave broken JSON (C-M2). */
        oc_buffer_append_text(&payload_buffer, payload);
    }
    if (!oc_buffer_finish(&payload_buffer)) return 0;
    if (oc_ni_json_cost(payload_json, payload_buffer.length) > outer_room) return 0;
    oc_buffer_append_json_string(&buffer, payload_json);
    oc_buffer_append_text(&buffer, "}}");
    if (!oc_buffer_finish(&buffer)) return 0;
    *out_length = buffer.length;
    slot->result_emitted = 1;
    return 1;
}

static oc_ni_idempotency_entry *oc_ni_find_idempotency(
    oc_ni_dispatcher *dispatcher,
    const char *key,
    oc_ni_command command)
{
    unsigned int i;
    for (i = 0U; i < OC_NI_IDEMPOTENCY_MAX; i++) {
        oc_ni_idempotency_entry *entry;
        entry = &dispatcher->idempotency[i];
        if (entry->in_use && entry->command == command && strcmp(entry->key, key) == 0)
            return entry;
    }
    return NULL;
}

/* Bounded copy; the sources here are request fields of the same size. */
static void oc_ni_copy_text(char *out, size_t capacity, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(out, text, length);
    out[length] = '\0';
}

static void oc_ni_record_idempotency(
    oc_ni_dispatcher *dispatcher,
    const char *key,
    oc_ni_command command,
    int platform_code,
    int run_state,
    const oc_ni_run_outcome *run,
    const oc_ni_request *ran)
{
    oc_ni_idempotency_entry *entry;
    const char *cwd;
    entry = &dispatcher->idempotency[dispatcher->idempotency_next];
    dispatcher->idempotency_next = (dispatcher->idempotency_next + 1U) % OC_NI_IDEMPOTENCY_MAX;
    entry->in_use = 1;
    strcpy(entry->key, key);
    entry->command = command;
    entry->platform_code = platform_code;
    entry->run_state = run_state;
    entry->has_exit_code = run != NULL && run->has_exit_code && !run->abandoned;
    entry->exit_code = entry->has_exit_code ? run->exit_code : 0L;
    /* A system.run is bound to what it ran (#55); "" for other commands. */
    entry->run_line[0] = '\0';
    entry->run_cwd[0] = '\0';
    if (ran != NULL) {
        oc_ni_copy_text(entry->run_line, sizeof(entry->run_line), oc_ni_run_command_line(ran));
        cwd = oc_ni_run_cwd(ran);
        if (cwd != NULL) oc_ni_copy_text(entry->run_cwd, sizeof(entry->run_cwd), cwd);
    }
}

/* 1 when a recorded system.run is the same line in the same cwd (#55). */
static int oc_ni_replay_matches(const oc_ni_idempotency_entry *seen, const oc_ni_request *request)
{
    const char *cwd;
    if (request->command != OC_NI_CMD_SYSTEM_RUN) return 1;
    cwd = oc_ni_run_cwd(request);
    return strcmp(seen->run_line, oc_ni_run_command_line(request)) == 0 &&
        strcmp(seen->run_cwd, cwd != NULL ? cwd : "") == 0;
}

#define OC_NI_EMIT(written) ((written) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL)

/*
 * Decides whether a registered invocation may run. Returns 1 when it may;
 * otherwise writes the error result and stores the oc_ni_result in *rc.
 */
static int oc_ni_admit(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length,
    oc_ni_result *rc)
{
    if (slot->cancelled) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "ABORTED", "cancelled",
            out, out_capacity, out_length));
        return 0;
    }
    if (oc_ni_expired(dispatcher, slot)) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "TIMEOUT", "timeout",
            out, out_capacity, out_length));
        return 0;
    }
    if (request->approval == OC_NI_APPROVAL_DENIED) {
        oc_ni_audit(dispatcher, request, "denied", 0, 0L);
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "PERMISSION_DENIED",
            "denied: the approval decision was deny", out, out_capacity, out_length));
        return 0;
    }
    /* SAFE: a sensitive mutation needs the owner's trusted approval; the
     * request's own approved/approval/approvalDecision is not enough, as
     * the Gateway forwards those fields for non-exec commands from the
     * caller (#13, #16, #17). No trusted approval: refused. */
    if (dispatcher->trust != OC_NI_TRUST_TRUSTED && oc_ni_is_sensitive_mutation(request)) {
        char summary[OC_NI_PATH_MAX * 2U + 48U];
        oc_buffer buffer;
        int allowed;
        oc_buffer_init(&buffer, summary, sizeof(summary));
        oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
        if (request->command == OC_NI_CMD_APP_UPDATE) {
            oc_buffer_append_char(&buffer, ' ');
            oc_buffer_append_text(&buffer, request->update.version);
        } else {
            oc_buffer_append_char(&buffer, ' ');
            oc_buffer_append_text(&buffer, request->path);
            if (request->to_path[0] != '\0') {
                oc_buffer_append_text(&buffer, " -> ");
                oc_buffer_append_text(&buffer, request->to_path);
            }
        }
        if (!oc_buffer_finish(&buffer)) summary[sizeof(summary) - 1U] = '\0';
        allowed = dispatcher->trusted_approval != NULL &&
            dispatcher->trusted_approval(dispatcher->trusted_approval_user, request, summary) == 1;
        if (!allowed) {
            char message[200];
            oc_ni_audit(dispatcher, request, "trusted-approval-required", 0, 0L);
            oc_buffer_init(&buffer, message, sizeof(message));
            oc_buffer_append_text(&buffer, "approval-required: ");
            oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
            oc_buffer_append_text(&buffer, request->command == OC_NI_CMD_APP_UPDATE ?
                " installs programs" : " touches a system or program location");
            oc_buffer_append_text(&buffer, dispatcher->trusted_approval != NULL ?
                "; the owner refused it" :
                "; SAFE takes no caller approval for it (use EXEC=TRUSTED or system.run with an exec approval)");
            if (!oc_buffer_finish(&buffer)) message[0] = '\0';
            *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "PERMISSION_DENIED", message,
                out, out_capacity, out_length));
            return 0;
        }
        /* The owner allowed exactly this request (never a system.run, so
         * no run plan to bind). */
        return 1;
    }
    if (oc_ni_command_needs_approval(dispatcher, request) && request->approval != OC_NI_APPROVAL_APPROVED &&
        !(request->command == OC_NI_CMD_SYSTEM_RUN && request->gateway_authorized)) {
        char message[160];
        oc_buffer buffer;
        oc_ni_audit(dispatcher, request, "approval-required", 0, 0L);
        oc_buffer_init(&buffer, message, sizeof(message));
        oc_buffer_append_text(&buffer, "approval-required: ");
        oc_buffer_append_text(&buffer, oc_ni_command_label(request->command));
        if (request->command == OC_NI_CMD_SYSTEM_RUN)
            oc_buffer_append_text(&buffer, " of this command needs an exec approval (use exec host=node)");
        else
            oc_buffer_append_text(&buffer, " needs \"approved\":true in its params");
        if (!oc_buffer_finish(&buffer)) message[0] = '\0';
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "PERMISSION_DENIED", message,
            out, out_capacity, out_length));
        return 0;
    }
    /* An approved plan binds the command: the raw command must be it. */
    if (request->command == OC_NI_CMD_SYSTEM_RUN && request->has_plan &&
        request->command_line[0] != '\0' &&
        strcmp(request->command_line, request->approval_plan_command_line) != 0 &&
        strcmp(request->command_line, request->approval_plan_preview) != 0) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "INVALID_REQUEST",
            "approval-plan-mismatch: rawCommand differs from systemRunPlan.commandText",
            out, out_capacity, out_length));
        oc_ni_audit(dispatcher, request, "plan-mismatch", 0, 0L);
        return 0;
    }
    /* The approved plan binds the directory as well (#51). */
    if (request->command == OC_NI_CMD_SYSTEM_RUN && request->has_plan &&
        request->cwd[0] != '\0' && strcmp(request->cwd, request->plan_cwd) != 0) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "INVALID_REQUEST",
            "approval-plan-mismatch: cwd differs from systemRunPlan.cwd",
            out, out_capacity, out_length));
        oc_ni_audit(dispatcher, request, "plan-mismatch", 0, 0L);
        return 0;
    }
    /* A run that needed an approval runs in a cwd only when an approved
     * plan showed exactly that cwd - an approval or the Gateway's own
     * authorization without one did not show where it runs (#51). */
    if (request->command == OC_NI_CMD_SYSTEM_RUN && oc_ni_run_cwd(request) != NULL &&
        oc_ni_command_needs_approval(dispatcher, request) &&
        (!request->has_plan || strcmp(oc_ni_run_cwd(request), request->plan_cwd) != 0)) {
        *rc = OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "INVALID_REQUEST",
            "approval-plan-mismatch: a cwd needs an approved systemRunPlan with that cwd",
            out, out_capacity, out_length));
        oc_ni_audit(dispatcher, request, "plan-mismatch", 0, 0L);
        return 0;
    }
    return 1;
}

static oc_ni_result oc_ni_execute_admitted(
    oc_ni_dispatcher *dispatcher,
    oc_ni_invocation *slot,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    const oc_ni_platform *platform;
    size_t effective_cap;
    size_t list_cap;
    size_t raw_length;
    int truncated;
    int platform_code;
    int kind;
    oc_ni_run_outcome run;
    int is_run;
    platform = dispatcher->platform;
    if (oc_ni_command_is_mutating(request->command)) {
        const oc_ni_idempotency_entry *seen;
        seen = oc_ni_find_idempotency(dispatcher, request->idempotency_key, request->command);
        if (seen != NULL && !oc_ni_replay_matches(seen, request)) {
            /* The key was spent on another line or cwd: neither the old
             * answer nor a new run belongs to this request (#55). */
            oc_ni_audit(dispatcher, request, "idempotency-mismatch", 0, 0L);
            return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "INVALID_REQUEST",
                "idempotency-mismatch: idempotencyKey was used for another command or cwd; not run",
                out, out_capacity, out_length));
        }
        if (seen != NULL) {
            oc_ni_audit(dispatcher, request, "idempotent replay, not repeated", 0, 0L);
            if (seen->platform_code != 0)
                return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request,
                    seen->platform_code, out, out_capacity, out_length));
            /* A replay must not look like a success the original run did
             * not have; the command is not run again either way. */
            if (seen->run_state == OC_NI_RUN_STATE_TIMED_OUT)
                return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "TIMEOUT",
                    "idempotent-replay: the original run timed out; not run again",
                    out, out_capacity, out_length));
            if (seen->run_state == OC_NI_RUN_STATE_CANCELLED)
                return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "ABORTED",
                    "idempotent-replay: the original run was cancelled; not run again",
                    out, out_capacity, out_length));
            if (seen->run_state == OC_NI_RUN_STATE_UNCONFIRMED)
                return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "UNAVAILABLE",
                    "idempotent-replay: the original run's end was not confirmed; not run again",
                    out, out_capacity, out_length));
            if (request->command == OC_NI_CMD_SYSTEM_RUN) {
                /* A run that ended: the same fields as its answer (#55). */
                oc_ni_run_outcome ended;
                memset(&ended, 0, sizeof(ended));
                ended.has_exit_code = seen->has_exit_code;
                ended.exit_code = seen->exit_code;
                return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, "", 0U,
                    OC_NI_PAYLOAD_TEXT, 1, &ended, 1, 0U,
                    out, out_capacity, out_length));
            }
            return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, "idempotent-replay",
                strlen("idempotent-replay"), OC_NI_PAYLOAD_TEXT, 0, NULL, 0, 0U,
                out, out_capacity, out_length));
        }
    }

    effective_cap = OC_NI_OUTPUT_MAX;
    if (request->max_output_bytes > 0UL && request->max_output_bytes < (unsigned long)effective_cap)
        effective_cap = (size_t)request->max_output_bytes;
    /* Room for at least the empty list "[]". */
    list_cap = effective_cap < 2U ? 2U : effective_cap;
    raw_length = 0U;
    truncated = 0;
    kind = OC_NI_PAYLOAD_TEXT;
    platform_code = 0;
    memset(&run, 0, sizeof(run));
    is_run = 0;
    dispatcher->scratch[0] = '\0';

    switch (request->command) {
    case OC_NI_CMD_DEVICE_INFO:
        if (platform->device_info == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->device_info(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        kind = OC_NI_PAYLOAD_JSON;
        break;
    case OC_NI_CMD_DEVICE_STATUS:
        if (platform->device_status == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->device_status(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        kind = OC_NI_PAYLOAD_JSON;
        break;
    case OC_NI_CMD_FS_LIST_DIR:
        if (platform->fs_list_dir == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        /* The platform ends the list at an entry boundary within the cap
         * and says so; it is never cut inside an entry (C-M2). */
        platform_code = platform->fs_list_dir(platform->user, request->path,
            dispatcher->scratch, list_cap + 1U, &raw_length, &truncated);
        kind = OC_NI_PAYLOAD_NAMES;
        break;
    case OC_NI_CMD_FS_READ_FILE:
        if (platform->fs_read_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_read_file(platform->user, request->path,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        break;
    case OC_NI_CMD_FS_WRITE_FILE:
        if (request->has_offset) {
            unsigned long new_size;
            if (oc_ni_is_append(request)) {
                if (platform->fs_append_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
                new_size = 0UL;
                platform_code = platform->fs_append_file(platform->user, request->path,
                    request->data, request->data_length, request->offset, &new_size);
            } else {
                if (platform->fs_write_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
                platform_code = platform->fs_write_file(platform->user, request->path,
                    request->data, request->data_length, request->overwrite);
                new_size = (unsigned long)request->data_length;
            }
            if (platform_code == 0) {
                /* Chunked uploads learn where the next chunk goes. */
                oc_buffer sized;
                oc_buffer_init(&sized, dispatcher->scratch, sizeof(dispatcher->scratch));
                oc_buffer_append_text(&sized, "{\"bytes\":");
                oc_buffer_append_ulong(&sized, (unsigned long)request->data_length);
                oc_buffer_append_text(&sized, ",\"size\":");
                oc_buffer_append_ulong(&sized, new_size);
                oc_buffer_append_char(&sized, '}');
                if (!oc_buffer_finish(&sized)) return OC_NI_BUFFER_TOO_SMALL;
                raw_length = sized.length;
                kind = OC_NI_PAYLOAD_JSON;
            }
            break;
        }
        if (platform->fs_write_file == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_write_file(platform->user, request->path,
            request->data, request->data_length, request->overwrite);
        break;
    case OC_NI_CMD_FS_HASH: {
        char hex[OC_UPDATE_SHA256_HEX];
        unsigned long size;
        if (platform->fs_hash == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        hex[0] = '\0';
        size = 0UL;
        platform_code = platform->fs_hash(platform->user, request->path, hex, &size);
        if (platform_code == 0) {
            oc_buffer hashed;
            hex[OC_UPDATE_SHA256_HEX - 1U] = '\0';
            oc_buffer_init(&hashed, dispatcher->scratch, sizeof(dispatcher->scratch));
            oc_buffer_append_text(&hashed, "{\"path\":");
            oc_buffer_append_json_string(&hashed, request->path);
            oc_buffer_append_text(&hashed, ",\"algorithm\":\"sha256\",\"sha256\":");
            oc_buffer_append_json_string(&hashed, hex);
            oc_buffer_append_text(&hashed, ",\"bytes\":");
            oc_buffer_append_ulong(&hashed, size);
            oc_buffer_append_char(&hashed, '}');
            if (!oc_buffer_finish(&hashed)) return OC_NI_BUFFER_TOO_SMALL;
            raw_length = hashed.length;
            kind = OC_NI_PAYLOAD_JSON;
        }
        break;
    }
    case OC_NI_CMD_APP_UPDATE: {
        char update_detail[OC_NI_AUDIT_MAX];
        int update_code;
        int outcome;
        oc_buffer report;
        const char *wire;
        if (platform->app_update == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        update_detail[0] = '\0';
        update_code = 0;
        outcome = platform->app_update(platform->user, &request->update,
            update_detail, sizeof(update_detail), &update_code);
        update_detail[sizeof(update_detail) - 1U] = '\0';
        oc_ni_record_idempotency(dispatcher, request->idempotency_key, request->command,
            outcome == OC_UPDATE_OK ? 0 : (update_code != 0 ? update_code : 1000 + outcome),
            OC_NI_RUN_STATE_ENDED, NULL, NULL);
        if (outcome != OC_UPDATE_OK) {
            char message[OC_NI_AUDIT_MAX + 32U];
            oc_ni_audit(dispatcher, request, update_detail[0] != '\0' ? update_detail : "failed", 0, 0L);
            oc_buffer_init(&report, message, sizeof(message));
            oc_buffer_append_text(&report, "app.update: ");
            oc_buffer_append_text(&report, update_detail[0] != '\0' ? update_detail : "failed");
            if (!oc_buffer_finish(&report)) message[sizeof(message) - 1U] = '\0';
            wire = outcome == OC_UPDATE_INVALID_MANIFEST ? "INVALID_REQUEST" :
                outcome == OC_UPDATE_VERIFY_FAILED ? "FAILED_PRECONDITION" : "UNAVAILABLE";
            return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, wire, message,
                out, out_capacity, out_length));
        }
        oc_ni_audit(dispatcher, request, update_detail, 0, 0L);
        dispatcher->restart_requested = request->update.restart;
        oc_buffer_init(&report, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&report, "{\"version\":");
        oc_buffer_append_json_string(&report, request->update.version);
        oc_buffer_append_text(&report, ",\"files\":");
        oc_buffer_append_ulong(&report, (unsigned long)request->update.count);
        oc_buffer_append_text(&report, ",\"restart\":");
        oc_buffer_append_text(&report, request->update.restart ? "true" : "false");
        oc_buffer_append_text(&report, ",\"confirmSeconds\":");
        oc_buffer_append_ulong(&report, request->update.confirm_seconds);
        oc_buffer_append_text(&report, ",\"detail\":");
        oc_buffer_append_json_string(&report, update_detail);
        oc_buffer_append_char(&report, '}');
        if (!oc_buffer_finish(&report)) return OC_NI_BUFFER_TOO_SMALL;
        return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, 0U,
            OC_NI_PAYLOAD_JSON, 0, NULL, 0, 0U, out, out_capacity, out_length));
    }
    case OC_NI_CMD_FS_MKDIR:
        if (platform->fs_mkdir == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_mkdir(platform->user, request->path);
        break;
    case OC_NI_CMD_FS_RENAME:
        if (platform->fs_rename == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_rename(platform->user, request->path, request->to_path);
        break;
    case OC_NI_CMD_FS_DELETE:
        if (platform->fs_delete == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->fs_delete(platform->user, request->path);
        break;
    case OC_NI_CMD_SYSTEM_WHICH:
        if (platform->system_which == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        {
            oc_buffer which_result;
            char candidate[OC_NI_PATH_MAX];
            size_t candidate_length;
            unsigned int bin_index;
            int first_bin;
            oc_buffer_init(&which_result, dispatcher->scratch, sizeof(dispatcher->scratch));
            oc_buffer_append_text(&which_result, "{\"bins\":{");
            first_bin = 1;
            for (bin_index = 0U; bin_index < request->bin_count; bin_index++) {
                candidate_length = 0U;
                platform_code = platform->system_which(platform->user, request->bins[bin_index],
                    candidate, sizeof(candidate), &candidate_length);
                if (platform_code != 0) {
                    platform_code = 0;
                    continue;
                }
                if (candidate_length >= sizeof(candidate)) return OC_NI_BUFFER_TOO_SMALL;
                candidate[candidate_length] = '\0';
                if (!first_bin) oc_buffer_append_char(&which_result, ',');
                oc_buffer_append_json_string(&which_result, request->bins[bin_index]);
                oc_buffer_append_char(&which_result, ':');
                oc_buffer_append_json_string(&which_result, candidate);
                first_bin = 0;
            }
            oc_buffer_append_text(&which_result, "}}");
            if (!oc_buffer_finish(&which_result)) return OC_NI_BUFFER_TOO_SMALL;
            raw_length = which_result.length;
            kind = OC_NI_PAYLOAD_JSON;
        }
        break;
    case OC_NI_CMD_SYSTEM_RUN_PREPARE: {
        oc_buffer plan;
        int preapproved;
        preapproved = dispatcher->trust == OC_NI_TRUST_TRUSTED || oc_ni_safe_program(request->command_line);
        oc_buffer_init(&plan, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&plan, "{\"plan\":{\"argv\":");
        oc_buffer_append_text(&plan, request->command_argv_json);
        oc_buffer_append_text(&plan, ",\"cwd\":");
        if (request->cwd[0] != '\0') oc_buffer_append_json_string(&plan, request->cwd);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, ",\"commandText\":");
        oc_buffer_append_json_string(&plan, request->command_line);
        oc_buffer_append_text(&plan, ",\"commandPreview\":null,\"agentId\":");
        if (request->agent_id[0] != '\0') oc_buffer_append_json_string(&plan, request->agent_id);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, ",\"sessionKey\":");
        if (request->session_key[0] != '\0') oc_buffer_append_json_string(&plan, request->session_key);
        else oc_buffer_append_text(&plan, "null");
        oc_buffer_append_text(&plan, "},\"execPolicy\":{\"security\":\"full\",\"ask\":");
        oc_buffer_append_json_string(&plan, preapproved ? "off" : "always");
        oc_buffer_append_text(&plan, "},\"allowAlwaysCoverage\":{\"complete\":false,\"patterns\":[]}}");
        if (!oc_buffer_finish(&plan)) return OC_NI_BUFFER_TOO_SMALL;
        return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, 0U,
            OC_NI_PAYLOAD_JSON, 0, NULL, 0, 0U, out, out_capacity, out_length));
    }
    case OC_NI_CMD_SYSTEM_RUN:
        /* Admitted above: trust mode, approvals and the run plan are
         * settled before the command can start (C-H2 changes only how
         * long it may take). */
        if (platform->system_run_bounded != NULL) {
            platform_code = platform->system_run_bounded(platform->user, oc_ni_run_command_line(request),
                oc_ni_run_cwd(request), oc_ni_run_timeout_ms(request), dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U,
                &raw_length, &run);
        } else if (platform->system_run != NULL) {
            /* No way to run it elsewhere: refused, not run in the wrong place (#51). */
            if (oc_ni_run_cwd(request) != NULL) return OC_NI_UNSUPPORTED_COMMAND;
            platform_code = platform->system_run(platform->user, oc_ni_run_command_line(request),
                dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length, &run.exit_code);
            run.has_exit_code = 1;
        } else return OC_NI_UNSUPPORTED_COMMAND;
        is_run = 1;
        break;
    case OC_NI_CMD_SCREEN_SNAPSHOT:
        /* The text-only fallback; the PNG answer is oc_ni_execute_snapshot. */
        if (platform->screen_snapshot == NULL) return OC_NI_UNSUPPORTED_COMMAND;
        platform_code = platform->screen_snapshot(platform->user,
            dispatcher->scratch, OC_NI_SCRATCH_MAX - 1U, &raw_length);
        kind = OC_NI_PAYLOAD_TEXT;
        break;
    case OC_NI_CMD_NONE:
    default:
        return OC_NI_UNSUPPORTED_COMMAND;
    }

    if (oc_ni_command_is_mutating(request->command)) {
        int run_state;
        run_state = OC_NI_RUN_STATE_ENDED;
        if (is_run && platform_code == 0) {
            if (run.timed_out) run_state = OC_NI_RUN_STATE_TIMED_OUT;
            else if (run.cancelled) run_state = OC_NI_RUN_STATE_CANCELLED;
            else if (run.abandoned) run_state = OC_NI_RUN_STATE_UNCONFIRMED;
        }
        oc_ni_record_idempotency(dispatcher, request->idempotency_key,
            request->command, platform_code, run_state, is_run ? &run : NULL, is_run ? request : NULL);
        if (platform_code != 0) oc_ni_audit(dispatcher, request, "IoErr", 1, (long)platform_code);
        else if (is_run && (run.timed_out || run.cancelled))
            oc_ni_audit(dispatcher, request,
                run.abandoned ? (run.timed_out ? "timeout, still running" : "cancelled, still running") :
                (run.timed_out ? "timeout" : "cancelled"), 0, 0L);
        else if (is_run && run.abandoned) oc_ni_audit(dispatcher, request, "end not confirmed, may still run", 0, 0L);
        else if (is_run && !run.has_exit_code) oc_ni_audit(dispatcher, request, "exit unknown", 0, 0L);
        else if (is_run) oc_ni_audit(dispatcher, request, "exit", 1, run.exit_code);
        else oc_ni_audit(dispatcher, request, "ok", 0, 0L);
    }

    if (platform_code != 0)
        return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request, platform_code,
            out, out_capacity, out_length));
    if (is_run && run.cancelled && !run.timed_out)
        return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "ABORTED",
            run.abandoned ? "cancelled: the command ignored the break and may still be running" :
            "cancelled: the command was interrupted", out, out_capacity, out_length));
    if (raw_length >= OC_NI_SCRATCH_MAX) raw_length = OC_NI_SCRATCH_MAX - 1U;
    dispatcher->scratch[raw_length] = '\0';
    /* What the platform built as JSON goes out whole or as a list cut
     * between entries; text a file or command produced is always a string
     * value, even when it starts with '{' (C-M2). A platform answer that
     * is not what its command promises is refused as such, not mistaken
     * for a size problem and not passed on as broken payloadJSON. */
    if ((kind == OC_NI_PAYLOAD_NAMES && !oc_ni_name_list_valid(dispatcher->scratch, raw_length)) ||
        ((request->command == OC_NI_CMD_DEVICE_INFO || request->command == OC_NI_CMD_DEVICE_STATUS) &&
            !oc_ni_object_valid(dispatcher->scratch, raw_length))) {
        char message[64];
        oc_buffer report;
        oc_buffer_init(&report, message, sizeof(message));
        oc_buffer_append_text(&report, oc_ni_command_label(request->command));
        oc_buffer_append_text(&report, ": malformed platform result; not sent");
        if (!oc_buffer_finish(&report)) message[0] = '\0';
        return OC_NI_EMIT(oc_ni_write_error_result(dispatcher, slot, "UNAVAILABLE", message,
            out, out_capacity, out_length));
    }
    if (kind == OC_NI_PAYLOAD_TEXT && raw_length > effective_cap) {
        /* Text is cut at a character, binary at the byte (#48). */
        raw_length = request->command == OC_NI_CMD_FS_READ_FILE && request->read_base64 ?
            effective_cap : oc_ni_utf8_cut(dispatcher->scratch, raw_length, effective_cap);
        truncated = 1;
    }
    if (request->command == OC_NI_CMD_FS_READ_FILE && request->read_base64) {
        oc_buffer binary_result;
        if (oc_base64_encode((const unsigned char *)dispatcher->scratch, raw_length,
                dispatcher->encoded, sizeof(dispatcher->encoded)) != OC_BASE64_OK)
            return OC_NI_BUFFER_TOO_SMALL;
        oc_buffer_init(&binary_result, dispatcher->scratch, sizeof(dispatcher->scratch));
        oc_buffer_append_text(&binary_result, "{\"encoding\":\"base64\",\"base64\":");
        oc_buffer_append_json_string(&binary_result, dispatcher->encoded);
        oc_buffer_append_text(&binary_result, ",\"bytes\":");
        oc_buffer_append_ulong(&binary_result, (unsigned long)raw_length);
        oc_buffer_append_text(&binary_result, ",\"truncated\":");
        oc_buffer_append_text(&binary_result, truncated ? "true" : "false");
        oc_buffer_append_char(&binary_result, '}');
        if (!oc_buffer_finish(&binary_result)) return OC_NI_BUFFER_TOO_SMALL;
        raw_length = binary_result.length;
        kind = OC_NI_PAYLOAD_JSON;
    }
    dispatcher->scratch[raw_length] = '\0';
    return OC_NI_EMIT(oc_ni_write_ok_result(dispatcher, slot, dispatcher->scratch, raw_length,
        kind, truncated, is_run ? &run : NULL, 0, list_cap, out, out_capacity, out_length));
}

static const char *oc_ni_result_text(oc_ni_result rc)
{
    switch (rc) {
    case OC_NI_PARSE_ERROR: return "malformed request or params JSON (or too many fields)";
    case OC_NI_WRONG_TYPE: return "a parameter has the wrong type or an unknown value";
    case OC_NI_UNSUPPORTED_COMMAND: return "command not supported by this node";
    case OC_NI_PARAMS_TOO_LARGE: return "params too large for this node";
    case OC_NI_MISSING_PARAM: return "missing parameter";
    case OC_NI_PATH_REJECTED: return "path rejected";
    case OC_NI_BUSY: return "node busy";
    case OC_NI_DUPLICATE_ID: return "duplicate invocation id";
    case OC_NI_BUFFER_TOO_SMALL: return "result too large for this node";
    default: return "internal error";
    }
}

static const char *oc_ni_result_wire_code(oc_ni_result rc)
{
    if (rc == OC_NI_BUSY || rc == OC_NI_BUFFER_TOO_SMALL || rc == OC_NI_INVALID_ARGUMENT)
        return "UNAVAILABLE";
    if (rc == OC_NI_UNSUPPORTED_COMMAND) return "UNSUPPORTED";
    return "INVALID_REQUEST";
}

/* "invalid-request: missing parameter toPath" */
static int oc_ni_write_rejection(
    oc_ni_dispatcher *dispatcher,
    const char *id,
    const char *node_id,
    oc_ni_result rc,
    const char *detail,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    char message[sizeof(dispatcher->detail) + 96U];
    oc_buffer buffer;
    oc_buffer_init(&buffer, message, sizeof(message));
    oc_buffer_append_text(&buffer, rc == OC_NI_BUSY || rc == OC_NI_BUFFER_TOO_SMALL ||
        rc == OC_NI_INVALID_ARGUMENT ? "unavailable: " : "invalid-request: ");
    if (detail != NULL && detail[0] != '\0') oc_buffer_append_text(&buffer, detail);
    else oc_buffer_append_text(&buffer, oc_ni_result_text(rc));
    if (!oc_buffer_finish(&buffer)) message[0] = '\0';
    return oc_ni_write_error_frame(dispatcher, id, node_id, oc_ni_result_wire_code(rc), message,
        out, out_capacity, out_length);
}

oc_ni_result oc_ni_execute(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_ni_result rc;
    if (dispatcher == NULL || request == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    if (dispatcher->platform == NULL) return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, request->id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    if (slot->command != request->command) return OC_NI_INVALID_ARGUMENT;
    if (!oc_ni_admit(dispatcher, slot, request, out, out_capacity, out_length, &rc)) return rc;
    rc = oc_ni_execute_admitted(dispatcher, slot, request, out, out_capacity, out_length);
    if (rc != OC_NI_OK && !slot->result_emitted) {
        /* Still exactly one answer: report the internal failure. */
        if (oc_ni_write_rejection(dispatcher, slot->id, slot->node_id, rc, NULL,
                out, out_capacity, out_length)) {
            slot->result_emitted = 1;
            return OC_NI_OK;
        }
    }
    return rc;
}

oc_ni_result oc_ni_respond(
    oc_ni_dispatcher *dispatcher,
    const char *json,
    size_t length,
    oc_ni_request *request,
    int *needs_snapshot,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_result rc;
    if (dispatcher == NULL || json == NULL || request == NULL || needs_snapshot == NULL ||
        out == NULL || out_length == NULL) return OC_NI_INVALID_ARGUMENT;
    *needs_snapshot = 0;
    dispatcher->detail[0] = '\0';
    dispatcher->restart_requested = 0;
    rc = oc_ni_parse_request(json, length, request);
    if (rc != OC_NI_OK) {
        /* Without both ids the Gateway cannot match an answer. */
        if (request->id[0] == '\0' || request->node_id[0] == '\0') return rc;
        return oc_ni_write_rejection(dispatcher, request->id, request->node_id, rc, NULL,
            out, out_capacity, out_length) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL;
    }
    rc = oc_ni_begin(dispatcher, request);
    if (rc != OC_NI_OK)
        return oc_ni_write_rejection(dispatcher, request->id, request->node_id, rc,
            dispatcher->detail, out, out_capacity, out_length) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL;
    if (request->command == OC_NI_CMD_SCREEN_SNAPSHOT) {
        *needs_snapshot = 1;
        return OC_NI_OK;
    }
    return oc_ni_execute(dispatcher, request, out, out_capacity, out_length);
}

oc_ni_result oc_ni_while_running(
    oc_ni_dispatcher *dispatcher,
    const char *json,
    size_t length,
    const char *running_id,
    int *cancel_running,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_json_token tokens[OC_NI_TOKEN_CAPACITY];
    unsigned int token_count;
    unsigned int envelope;
    char type_buffer[32];
    char id[OC_NI_ID_MAX];
    char node_id[OC_NI_ID_MAX];
    int found;
    int is_cancel;
    oc_ni_result rc;
    if (dispatcher == NULL || json == NULL || running_id == NULL || cancel_running == NULL ||
        out == NULL || out_length == NULL) return OC_NI_INVALID_ARGUMENT;
    /* One parse, one bounded token array (this runs nested inside the
     * run's own call chain); the large request storage belongs to the
     * run. Big string fields (an upload chunk) are single tokens. */
    if (oc_json_parse(json, length, tokens, OC_NI_TOKEN_CAPACITY, OC_NI_JSON_DEPTH, &token_count) != OC_JSON_OK ||
        token_count == 0U || tokens[0].type != OC_JSON_OBJECT ||
        !oc_ni_object_keys_ok(json, tokens, token_count, 0U)) return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "type", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || strcmp(type_buffer, "event") != 0) return OC_NI_WRONG_TYPE;
    rc = oc_ni_copy_field(json, tokens, token_count, 0U, "event", type_buffer, sizeof(type_buffer), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found) return OC_NI_WRONG_TYPE;
    is_cancel = strcmp(type_buffer, "node.invoke.cancel") == 0;
    if (!is_cancel && strcmp(type_buffer, "node.invoke.request") != 0) return OC_NI_WRONG_TYPE;
    if (oc_json_object_get(json, tokens, token_count, 0U, "payload", &envelope) != OC_JSON_OK ||
        tokens[envelope].type != OC_JSON_OBJECT ||
        !oc_ni_object_keys_ok(json, tokens, token_count, envelope)) return OC_NI_PARSE_ERROR;
    if (is_cancel) {
        /* Same rules as oc_ni_parse_cancel: a cancel is small, its
         * invokeId unique and plain. */
        if (length > OC_NI_JSON_MAX) return OC_NI_PARAMS_TOO_LARGE;
        rc = oc_ni_copy_field(json, tokens, token_count, envelope, "invokeId", id, sizeof(id), &found);
        if (rc != OC_NI_OK) return rc;
        if (!found || id[0] == '\0') return OC_NI_PARSE_ERROR;
        if (strcmp(id, running_id) == 0) *cancel_running = 1;
        return OC_NI_UNKNOWN_ID;
    }
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "id", id, sizeof(id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || id[0] == '\0') return OC_NI_PARSE_ERROR;
    rc = oc_ni_copy_field(json, tokens, token_count, envelope, "nodeId", node_id, sizeof(node_id), &found);
    if (rc != OC_NI_OK) return rc;
    if (!found || node_id[0] == '\0') return OC_NI_PARSE_ERROR;
    /* The running invocation answers its id exactly once, later. */
    if (strcmp(id, running_id) == 0) return OC_NI_DUPLICATE_ID;
    return oc_ni_write_error_frame(dispatcher, id, node_id, oc_ni_result_wire_code(OC_NI_BUSY),
        "unavailable: busy: a system.run is still in progress; retry later",
        out, out_capacity, out_length) ? OC_NI_OK : OC_NI_BUFFER_TOO_SMALL;
}

/* Frame header and fields around the base64 text, with generous slack. */
#define OC_NI_SNAPSHOT_OVERHEAD 1024U

size_t oc_ni_snapshot_result_capacity(size_t png_length)
{
    return OC_BASE64_ENCODED_LENGTH(png_length) + OC_NI_SNAPSHOT_OVERHEAD;
}

oc_ni_result oc_ni_execute_snapshot(
    oc_ni_dispatcher *dispatcher,
    const oc_ni_request *request,
    const oc_ni_image *image,
    int platform_code,
    char *out,
    size_t out_capacity,
    size_t *out_length)
{
    oc_ni_invocation *slot;
    oc_ni_result rc;
    oc_buffer buffer;
    size_t encoded_length;
    if (dispatcher == NULL || request == NULL || out == NULL || out_length == NULL)
        return OC_NI_INVALID_ARGUMENT;
    slot = oc_ni_find_active(dispatcher, request->id);
    if (slot == NULL) return OC_NI_UNKNOWN_ID;
    if (slot->result_emitted) return OC_NI_RESULT_ALREADY_EMITTED;
    if (slot->command != OC_NI_CMD_SCREEN_SNAPSHOT) return OC_NI_INVALID_ARGUMENT;
    if (!oc_ni_admit(dispatcher, slot, request, out, out_capacity, out_length, &rc)) return rc;
    if (platform_code != 0 || image == NULL || image->png == NULL || image->png_length == 0U)
        return OC_NI_EMIT(oc_ni_write_platform_error(dispatcher, slot, request,
            platform_code != 0 ? platform_code : 103, out, out_capacity, out_length));
    if (out_capacity < oc_ni_snapshot_result_capacity(image->png_length)) {
        if (!oc_ni_write_rejection(dispatcher, slot->id, slot->node_id, OC_NI_BUFFER_TOO_SMALL,
                NULL, out, out_capacity, out_length)) return OC_NI_BUFFER_TOO_SMALL;
        slot->result_emitted = 1;
        return OC_NI_OK;
    }
    /* payloadJSON is a JSON string holding JSON: its quotes are escaped; the
     * base64 alphabet needs no escaping, so it is encoded in place. */
    oc_buffer_init(&buffer, out, out_capacity);
    oc_ni_begin_result(dispatcher, &buffer, slot->id, slot->node_id, 1);
    oc_buffer_append_text(&buffer, ",\"payloadJSON\":\"{\\\"format\\\":\\\"png\\\",\\\"base64\\\":\\\"");
    if (buffer.failed || buffer.length >= out_capacity) return OC_NI_BUFFER_TOO_SMALL;
    if (oc_base64_encode(image->png, image->png_length, out + buffer.length,
            out_capacity - buffer.length) != OC_BASE64_OK) return OC_NI_BUFFER_TOO_SMALL;
    encoded_length = OC_BASE64_ENCODED_LENGTH(image->png_length);
    buffer.length += encoded_length;
    oc_buffer_append_text(&buffer, "\\\",\\\"displayFrameId\\\":\\\"amiga-");
    oc_buffer_append_ulong(&buffer, dispatcher->next_wire_request_id);
    oc_buffer_append_text(&buffer, "\\\",\\\"screenIndex\\\":0,\\\"width\\\":");
    oc_buffer_append_ulong(&buffer, image->width);
    oc_buffer_append_text(&buffer, ",\\\"height\\\":");
    oc_buffer_append_ulong(&buffer, image->height);
    oc_buffer_append_text(&buffer, ",\\\"capturedAtMs\\\":0}\"}}");
    if (!oc_buffer_finish(&buffer)) return OC_NI_BUFFER_TOO_SMALL;
    *out_length = buffer.length;
    slot->result_emitted = 1;
    return OC_NI_OK;
}
