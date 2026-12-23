#include <stdio.h>

#include <exec/libraries.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>

#include "openclaw/oc_version.h"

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
    object->do_DefaultTool = "SYS:System/Installer";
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
