#include <string.h>

#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <libraries/asl.h>
#include <utility/tagitem.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_chat_thumb_amiga.h"

/* --- dos.library behind oc_chat_file_io --------------------------------- */

static oc_chat_file_result dos_open(void *user, const char *path, void **handle,
    unsigned long *size)
{
    struct FileInfoBlock *fib;
    BPTR lock;
    BPTR file;
    LONG error;
    LONG type;
    LONG bytes;
    (void)user;
    *handle = NULL;
    *size = 0UL;
    lock = Lock((CONST_STRPTR)path, SHARED_LOCK);
    if (lock == 0) {
        error = IoErr();
        return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND ||
                error == ERROR_DEVICE_NOT_MOUNTED || error == ERROR_INVALID_COMPONENT_NAME
            ? OC_CHAT_FILE_NOT_FOUND : OC_CHAT_FILE_UNREADABLE;
    }
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) {
        UnLock(lock);
        return OC_CHAT_FILE_NO_MEMORY;
    }
    if (!Examine(lock, fib)) {
        FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
        return OC_CHAT_FILE_UNREADABLE;
    }
    type = fib->fib_DirEntryType;
    bytes = fib->fib_Size;
    FreeDosObject(DOS_FIB, fib);
    /* Only plain files (and hard links to them): no drawer, volume, soft
     * link or pipe. */
    if (type >= 0L || type == ST_PIPEFILE) {
        UnLock(lock);
        return OC_CHAT_FILE_NOT_REGULAR;
    }
    if (bytes < 0L) {
        UnLock(lock);
        return OC_CHAT_FILE_UNREADABLE;
    }
    /* The lock becomes the file handle; on failure it stays ours. */
    file = OpenFromLock(lock);
    if (file == 0) {
        UnLock(lock);
        return OC_CHAT_FILE_UNREADABLE;
    }
    *handle = (void *)file;
    *size = (unsigned long)bytes;
    return OC_CHAT_FILE_OK;
}

static long dos_read(void *user, void *handle, unsigned char *output, unsigned long length)
{
    LONG got;
    (void)user;
    got = Read((BPTR)handle, (APTR)output, (LONG)length);
    return got < 0L ? -1L : (long)got;
}

static void dos_close(void *user, void *handle)
{
    (void)user;
    if (handle != NULL) Close((BPTR)handle);
}

static unsigned char *dos_allocate(void *user, unsigned long size)
{
    (void)user;
    return (unsigned char *)AllocVec((ULONG)size, MEMF_ANY);
}

static void dos_release(void *user, unsigned char *data, unsigned long size)
{
    (void)user;
    (void)size;
    if (data != NULL) FreeVec(data);
}

void oc_chat_file_amiga_io(oc_chat_file_io *io)
{
    if (io == NULL) return;
    io->user = NULL;
    io->open = dos_open;
    io->read = dos_read;
    io->close = dos_close;
    io->allocate = dos_allocate;
    io->release = dos_release;
}

/* The path of one argument: its drawer's name plus its own name. */
static void arg_path(BPTR lock, const char *name, char *output)
{
    output[0] = '\0';
    if (lock != 0 && NameFromLock(lock, (STRPTR)output, (LONG)OC_CHAT_FILE_PATH_CAPACITY)) {
        if (name == NULL || name[0] == '\0') return;
        if (AddPart((STRPTR)output, (CONST_STRPTR)name, (ULONG)OC_CHAT_FILE_PATH_CAPACITY)) return;
    }
    /* Too long or without a drawer: the name alone, so it is reported. */
    output[0] = '\0';
    if (name != NULL) {
        size_t length;
        length = strlen(name);
        if (length >= OC_CHAT_FILE_PATH_CAPACITY) length = OC_CHAT_FILE_PATH_CAPACITY - 1U;
        memcpy(output, name, length);
        output[length] = '\0';
    }
}

unsigned int oc_chat_file_amiga_drop(const struct AppMessage *message,
    char paths[][OC_CHAT_FILE_PATH_CAPACITY], unsigned int capacity, unsigned int *offered)
{
    unsigned int count;
    LONG i;
    if (offered != NULL) *offered = 0U;
    if (message == NULL || paths == NULL || message->am_Type != AMTYPE_APPWINDOW ||
        message->am_NumArgs <= 0L || message->am_ArgList == NULL)
        return 0U;
    if (offered != NULL) *offered = (unsigned int)message->am_NumArgs;
    count = 0U;
    for (i = 0L; i < message->am_NumArgs && count < capacity; i++) {
        arg_path(message->am_ArgList[i].wa_Lock, (const char *)message->am_ArgList[i].wa_Name,
            paths[count]);
        if (paths[count][0] != '\0') count++;
    }
    return count;
}

/* --- The file requester on its own process ------------------------------ */

typedef struct oc_chat_pick_message {
    struct Message message;
    /* In: where and how. */
    struct Screen *screen;
    LONG left;
    LONG top;
    LONG width;
    LONG height;
    char title[96];
    char positive[32];
    char drawer[OC_CHAT_FILE_PATH_CAPACITY];
    /* Out. */
    oc_chat_pick_answer answer;
} oc_chat_pick_message;

static const char pick_process_name[] = "AmiCrab file requester";

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    length = text != NULL ? strlen(text) : 0U;
    if (length >= capacity) length = capacity - 1U;
    if (length != 0U) memcpy(output, text, length);
    output[length] = '\0';
}

static void run_requester(oc_chat_pick_message *message)
{
    /* The process's own base: the window's AslBase (prefs) is not shared. */
    struct Library *AslBase;
    struct FileRequester *request;
    oc_chat_pick_answer *answer;
    LONG i;
    answer = &message->answer;
    answer->status = -1;
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38UL);
    if (AslBase == NULL) return;
    request = (struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASLFR_Screen, (ULONG)message->screen,
        ASLFR_TitleText, (ULONG)message->title,
        ASLFR_PositiveText, (ULONG)message->positive,
        ASLFR_InitialLeftEdge, (ULONG)message->left,
        ASLFR_InitialTopEdge, (ULONG)message->top,
        ASLFR_InitialWidth, (ULONG)message->width,
        ASLFR_InitialHeight, (ULONG)message->height,
        message->drawer[0] != '\0' ? ASLFR_InitialDrawer : TAG_IGNORE, (ULONG)message->drawer,
        ASLFR_DoMultiSelect, TRUE,
        ASLFR_RejectIcons, TRUE,
        TAG_END);
    if (request == NULL) {
        CloseLibrary(AslBase);
        return;
    }
    answer->status = 0;
    if (AslRequest(request, NULL)) {
        answer->width = (long)request->fr_Width;
        answer->height = (long)request->fr_Height;
        answer->status = 1;
        copy_bounded(message->drawer, sizeof(message->drawer), (const char *)request->fr_Drawer);
        if (request->fr_NumArgs > 0L && request->fr_ArgList != NULL) {
            answer->offered = (unsigned int)request->fr_NumArgs;
            for (i = 0L; i < request->fr_NumArgs && answer->count < OC_CHAT_FILE_BATCH; i++) {
                arg_path(request->fr_ArgList[i].wa_Lock, (const char *)request->fr_ArgList[i].wa_Name,
                    answer->paths[answer->count]);
                if (answer->paths[answer->count][0] != '\0') answer->count++;
            }
        } else if (request->fr_File != NULL && request->fr_File[0] != '\0') {
            /* One name typed or clicked without a multi-selection. */
            char *path;
            answer->offered = 1U;
            path = answer->paths[0];
            copy_bounded(path, OC_CHAT_FILE_PATH_CAPACITY, (const char *)request->fr_Drawer);
            if (!AddPart((STRPTR)path, (CONST_STRPTR)request->fr_File, (ULONG)OC_CHAT_FILE_PATH_CAPACITY))
                copy_bounded(path, OC_CHAT_FILE_PATH_CAPACITY, (const char *)request->fr_File);
            answer->count = 1U;
        }
    } else {
        /* Cancelled: the size the user gave it still counts. */
        answer->width = (long)request->fr_Width;
        answer->height = (long)request->fr_Height;
    }
    FreeAslRequest(request);
    CloseLibrary(AslBase);
}

static void pick_entry(void)
{
    struct Process *self;
    oc_chat_pick_message *message;
    self = (struct Process *)FindTask(NULL);
    WaitPort(&self->pr_MsgPort);
    message = (oc_chat_pick_message *)GetMsg(&self->pr_MsgPort);
    if (message == NULL) return;
    run_requester(message);
    /* Forbid holds until Exec removes this task: the parent cannot see the
     * answer (and unload this code) while any of it still runs. */
    Forbid();
    ReplyMsg(&message->message);
}

int oc_chat_pick_amiga_init(oc_chat_pick_amiga *pick)
{
    if (pick == NULL) return 0;
    memset(pick, 0, sizeof(*pick));
    pick->port = CreateMsgPort();
    return pick->port != NULL;
}

unsigned long oc_chat_pick_amiga_sigmask(const oc_chat_pick_amiga *pick)
{
    return pick != NULL && pick->port != NULL ? 1UL << pick->port->mp_SigBit : 0UL;
}

int oc_chat_pick_amiga_is_open(const oc_chat_pick_amiga *pick)
{
    return pick != NULL && pick->status == OC_CHAT_PICK_OPEN;
}

int oc_chat_pick_amiga_open(oc_chat_pick_amiga *pick, struct Screen *screen,
    const oc_chat_file_req_box *box, const char *title, const char *positive)
{
    oc_chat_pick_message *message;
    struct Process *process;
    struct TagItem tags[4];
    if (pick == NULL || pick->port == NULL || screen == NULL || box == NULL ||
        pick->status != OC_CHAT_PICK_IDLE)
        return 0;
    message = (oc_chat_pick_message *)AllocVec((ULONG)sizeof(*message), MEMF_PUBLIC | MEMF_CLEAR);
    if (message == NULL) return 0;
    message->message.mn_ReplyPort = pick->port;
    message->message.mn_Length = (UWORD)sizeof(*message);
    message->screen = screen;
    message->left = (LONG)(box->left > 0L ? box->left : 0L);
    message->top = (LONG)(box->top > 0L ? box->top : 0L);
    message->width = (LONG)(box->width > 0L ? box->width : OC_CHAT_FILE_REQ_MIN_WIDTH);
    message->height = (LONG)(box->height > 0L ? box->height : OC_CHAT_FILE_REQ_MIN_HEIGHT);
    copy_bounded(message->title, sizeof(message->title), title);
    copy_bounded(message->positive, sizeof(message->positive), positive);
    copy_bounded(message->drawer, sizeof(message->drawer), pick->drawer);
    tags[0].ti_Tag = NP_Entry;
    tags[0].ti_Data = (ULONG)pick_entry;
    tags[1].ti_Tag = NP_StackSize;
    tags[1].ti_Data = 16384UL;
    tags[2].ti_Tag = NP_Name;
    tags[2].ti_Data = (ULONG)pick_process_name;
    tags[3].ti_Tag = TAG_DONE;
    tags[3].ti_Data = 0UL;
    process = CreateNewProc(tags);
    if (process == NULL) {
        FreeVec(message);
        return 0;
    }
    /* The process waits for this message before it does anything. */
    PutMsg(&process->pr_MsgPort, &message->message);
    pick->message = message;
    pick->status = OC_CHAT_PICK_OPEN;
    pick->opened++;
    return 1;
}

int oc_chat_pick_amiga_take(oc_chat_pick_amiga *pick, oc_chat_pick_answer *answer)
{
    oc_chat_pick_message *message;
    if (pick == NULL || pick->port == NULL || pick->status != OC_CHAT_PICK_OPEN) return 0;
    message = (oc_chat_pick_message *)GetMsg(pick->port);
    if (message == NULL) return 0;
    if (answer != NULL) memcpy(answer, &message->answer, sizeof(*answer));
    /* The next requester opens where this one was left. */
    if (message->answer.status == 1)
        copy_bounded(pick->drawer, sizeof(pick->drawer), message->drawer);
    /* And with the size it was left at, chosen or cancelled. */
    if (message->answer.status >= 0 && message->answer.width > 0L && message->answer.height > 0L) {
        pick->width = message->answer.width;
        pick->height = message->answer.height;
    }
    memset(&message->answer, 0, sizeof(message->answer));
    FreeVec(message);
    pick->message = NULL;
    pick->status = OC_CHAT_PICK_IDLE;
    pick->answered++;
    return 1;
}

void oc_chat_pick_amiga_close(oc_chat_pick_amiga *pick)
{
    if (pick == NULL) return;
    /* The requester's code is ours: never unload it under a running one. */
    while (pick->status == OC_CHAT_PICK_OPEN) {
        WaitPort(pick->port);
        (void)oc_chat_pick_amiga_take(pick, NULL);
    }
    if (pick->port != NULL) DeleteMsgPort(pick->port);
    pick->port = NULL;
}
