#include <string.h>

#include <exec/memory.h>
#include <exec/tasks.h>
#include <utility/tagitem.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_launch_amiga.h"

static int task_exists(const char *name)
{
    int found;
    Forbid();
    found = FindTask((CONST_STRPTR)name) != NULL;
    Permit();
    return found;
}

int oc_launch_is_running(const char *process_name)
{
    if (process_name == NULL || process_name[0] == '\0') return 0;
    return task_exists(process_name);
}

static int valid_arguments(const char *arguments)
{
    size_t i;
    for (i = 0U; arguments[i] != '\0'; i++) {
        if (arguments[i] == '\n' || arguments[i] == '\r') return 0;
    }
    return i < OC_LAUNCH_ARGUMENTS_MAX;
}

oc_launch_result oc_launch_detached(const oc_launch_spec *spec)
{
    return oc_launch_detached_child(spec, NULL);
}

oc_launch_result oc_launch_detached_child(const oc_launch_spec *spec, oc_launch_child *out)
{
    struct TagItem tags[19];
    char arguments[OC_LAUNCH_ARGUMENTS_MAX + 2U];
    BPTR seglist;
    BPTR program_lock;
    BPTR current_dir;
    BPTR home_dir;
    BPTR input;
    BPTR output;
    struct Process *child;
    size_t length;
    if (out != NULL) {
        out->process = NULL;
        out->seglist = 0UL;
    }
    if (spec == NULL || spec->program == NULL || spec->program[0] == '\0' ||
        spec->process_name == NULL || spec->process_name[0] == '\0' ||
        spec->arguments == NULL || !valid_arguments(spec->arguments))
        return OC_LAUNCH_INVALID_ARGUMENT;
    /* Accepted edge: two launchers racing between this check and
     * CreateNewProc could both start; STOP then ends them one by one. */
    if (task_exists(spec->process_name)) return OC_LAUNCH_ALREADY_RUNNING;

    program_lock = Lock((CONST_STRPTR)spec->program, SHARED_LOCK);
    if (program_lock == (BPTR)0) return OC_LAUNCH_PROGRAM_NOT_FOUND;
    current_dir = ParentDir(program_lock);
    home_dir = current_dir != (BPTR)0 ? DupLock(current_dir) : (BPTR)0;
    UnLock(program_lock);
    seglist = LoadSeg((CONST_STRPTR)spec->program);
    input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    output = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    if (seglist == (BPTR)0 || current_dir == (BPTR)0 || home_dir == (BPTR)0 ||
        input == (BPTR)0 || output == (BPTR)0) {
        if (seglist != (BPTR)0) UnLoadSeg(seglist);
        if (current_dir != (BPTR)0) UnLock(current_dir);
        if (home_dir != (BPTR)0) UnLock(home_dir);
        if (input != (BPTR)0) Close(input);
        if (output != (BPTR)0) Close(output);
        return seglist == (BPTR)0 ? OC_LAUNCH_PROGRAM_NOT_FOUND : OC_LAUNCH_NO_RESOURCES;
    }

    /* C startup and ReadArgs expect the line to end with a newline. DOS copies
     * the arguments into the child, so stack storage is sufficient. */
    length = strlen(spec->arguments);
    memcpy(arguments, spec->arguments, length);
    arguments[length] = '\n';
    arguments[length + 1U] = '\0';

    tags[0].ti_Tag = NP_Seglist;       tags[0].ti_Data = (ULONG)seglist;
    tags[1].ti_Tag = NP_FreeSeglist;   tags[1].ti_Data = (ULONG)TRUE;
    tags[2].ti_Tag = NP_Input;         tags[2].ti_Data = (ULONG)input;
    tags[3].ti_Tag = NP_Output;        tags[3].ti_Data = (ULONG)output;
    tags[4].ti_Tag = NP_CloseInput;    tags[4].ti_Data = (ULONG)TRUE;
    tags[5].ti_Tag = NP_CloseOutput;   tags[5].ti_Data = (ULONG)TRUE;
    tags[6].ti_Tag = NP_CurrentDir;    tags[6].ti_Data = (ULONG)current_dir;
    tags[7].ti_Tag = NP_HomeDir;       tags[7].ti_Data = (ULONG)home_dir;
    tags[8].ti_Tag = NP_StackSize;
    tags[8].ti_Data = spec->stack_size != 0UL ? spec->stack_size : OC_LAUNCH_DEFAULT_STACK;
    tags[9].ti_Tag = NP_Name;          tags[9].ti_Data = (ULONG)spec->process_name;
    tags[10].ti_Tag = NP_Priority;     tags[10].ti_Data = 0UL;
    /* No "*"/CONSOLE: and no requester window: nothing refers to the Shell. */
    tags[11].ti_Tag = NP_ConsoleTask;  tags[11].ti_Data = 0UL;
    /* -1 suppresses DOS requesters, so an unattended node fails fast on a
     * missing volume instead of waiting for someone to answer a requester. */
    tags[12].ti_Tag = NP_WindowPtr;    tags[12].ti_Data = (ULONG)-1L;
    tags[13].ti_Tag = NP_CopyVars;     tags[13].ti_Data = (ULONG)FALSE;
    /* Without a CLI structure C startup code waits for a Workbench message. */
    tags[14].ti_Tag = NP_Cli;          tags[14].ti_Data = (ULONG)TRUE;
    tags[15].ti_Tag = NP_CommandName;  tags[15].ti_Data = (ULONG)FilePart((CONST_STRPTR)spec->program);
    tags[16].ti_Tag = NP_Arguments;    tags[16].ti_Data = (ULONG)arguments;
    tags[17].ti_Tag = TAG_DONE;        tags[17].ti_Data = 0UL;
    child = CreateNewProc(tags);
    if (child == NULL) {
        UnLoadSeg(seglist);
        UnLock(current_dir);
        UnLock(home_dir);
        Close(input);
        Close(output);
        return OC_LAUNCH_SPAWN_FAILED;
    }
    if (out != NULL) {
        out->process = (void *)child;
        out->seglist = (unsigned long)seglist;
    }
    return OC_LAUNCH_OK;
}

oc_launch_result oc_launch_stop(const char *process_name, unsigned long timeout_ticks)
{
    struct Task *task;
    unsigned long waited;
    if (process_name == NULL || process_name[0] == '\0') return OC_LAUNCH_INVALID_ARGUMENT;
    /* Under Forbid the task cannot exit between FindTask and Signal. */
    Forbid();
    task = FindTask((CONST_STRPTR)process_name);
    if (task != NULL) Signal(task, SIGBREAKF_CTRL_C);
    Permit();
    if (task == NULL) return OC_LAUNCH_NOT_RUNNING;
    for (waited = 0UL; waited < timeout_ticks; waited += 10UL) {
        Delay(10UL);
        if (!task_exists(process_name)) return OC_LAUNCH_OK;
    }
    return task_exists(process_name) ? OC_LAUNCH_TIMEOUT : OC_LAUNCH_OK;
}
