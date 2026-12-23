#include <stdio.h>

#include <exec/libraries.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>

#include "openclaw/oc_version.h"

#define INSTALLER_DEFAULT_TOOL "Installer"

struct Library *IconBase = NULL;

int main(int argc, char **argv)
{
    struct DiskObject *object;
    STRPTR saved_default_tool;
    STRPTR *saved_tooltypes;
    LONG saved_stack;
    UBYTE saved_type;
    STRPTR tooltypes[] = {
        "APPNAME=" OC_APP_NAME " " OC_APP_VERSION,
        "MINUSER=NOVICE",
        "DEFUSER=AVERAGE",
        "SCRIPT=Install",
        "LOG=FALSE",
        NULL
    };
    int ok;

    if (argc != 2) {
        printf("usage: MakeInstallerIcon DESTINATION_WITHOUT_INFO\n");
        return 10;
    }
    IconBase = OpenLibrary("icon.library", 39UL);
    if (IconBase == NULL) return 20;
    object = GetDefDiskObject(WBPROJECT);
    if (object == NULL) {
        CloseLibrary(IconBase);
        return 20;
    }
    saved_default_tool = object->do_DefaultTool;
    saved_tooltypes = object->do_ToolTypes;
    saved_stack = object->do_StackSize;
    saved_type = object->do_Type;
    object->do_Type = WBPROJECT;
    /* 0.9.25: no fixed place. AmigaOS 3.2 installs Installer as
     * SYS:System/Installer, earlier releases and many updated systems keep
     * it as C:Installer; Workbench finds the bare name through its command
     * path (C: and SYS:System both are in the standard Startup-Sequence). */
    object->do_DefaultTool = INSTALLER_DEFAULT_TOOL;
    object->do_ToolTypes = tooltypes;
    object->do_StackSize = 32768L;
    ok = PutDiskObject(argv[1], object);
    object->do_DefaultTool = saved_default_tool;
    object->do_ToolTypes = saved_tooltypes;
    object->do_StackSize = saved_stack;
    object->do_Type = saved_type;
    FreeDiskObject(object);
    CloseLibrary(IconBase);
    return ok ? 0 : 20;
}
