#include <string.h>

#include <graphics/displayinfo.h>
#include <graphics/gfxbase.h>
#include <graphics/modeid.h>
#include <intuition/intuition.h>

#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "openclaw/oc_chat_screen_amiga.h"
#include "openclaw/oc_text.h"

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

void oc_chat_screen_amiga_init(oc_chat_screen_amiga *display)
{
    memset(display, 0, sizeof(*display));
    copy_text(display->title, sizeof(display->title), oc_text(MSG_SCREEN_TITLE));
}

/* What graphics.library reports for the installed mode. */
static void mode_caps(const oc_screen_mode *mode, oc_screen_caps *caps)
{
    DisplayInfoHandle handle;
    struct DimensionInfo dims;
    memset(caps, 0, sizeof(*caps));
    if (!oc_screen_mode_plausible(mode)) return;
    handle = FindDisplayInfo((ULONG)mode->display_id);
    caps->available = handle != NULL && ModeNotAvailable((ULONG)mode->display_id) == 0UL;
    if (caps->available && GetDisplayInfoData(handle, (UBYTE *)&dims,
            (ULONG)sizeof(dims), DTAG_DIMS, (ULONG)INVALID_ID) > 0UL) {
        caps->min_width = (unsigned long)dims.MinRasterWidth;
        caps->min_height = (unsigned long)dims.MinRasterHeight;
        caps->max_width = (unsigned long)dims.MaxRasterWidth;
        caps->max_height = (unsigned long)dims.MaxRasterHeight;
        caps->max_depth = (unsigned int)dims.MaxDepth;
    }
}

/*
 * LikeWorkbench inherits the user's font, pens and palette; SharePens
 * leaves the other pens free for the transcript and LED colours, which
 * are obtained (and released before CloseScreen) like on the Workbench.
 */
oc_screen_result oc_chat_screen_amiga_open_own(oc_chat_screen_amiga *display,
    const oc_screen_mode *mode, oc_app_proof_amiga *proof, long *open_error)
{
    oc_screen_caps caps;
    oc_screen_result result;
    ULONG error;
    char mode_text[OC_SCREEN_MODE_TEXT_CAPACITY];
    FILE *log;
    *open_error = 0L;
    if (!oc_screen_mode_format(mode, mode_text, sizeof(mode_text)))
        copy_text(mode_text, sizeof(mode_text), "none");
    if ((log = oc_app_proof_amiga_screen_file(proof)) != NULL) {
        oc_app_proof_screen_plan(log, mode_text);
        fclose(log);
    }
    mode_caps(mode, &caps);
    result = oc_screen_mode_check(mode, &caps);
    if (result != OC_SCREEN_OK) return result;
    error = 0UL;
    display->own = OpenScreenTags(NULL,
        SA_LikeWorkbench, TRUE,
        SA_DisplayID, (ULONG)mode->display_id,
        SA_Width, (ULONG)mode->width,
        SA_Height, (ULONG)mode->height,
        SA_Depth, (ULONG)mode->depth,
        SA_Type, CUSTOMSCREEN,
        SA_Title, (ULONG)oc_text(MSG_SCREEN_TITLE),
        SA_ShowTitle, TRUE,
        SA_SharePens, TRUE,
        SA_Interleaved, TRUE,
        SA_AutoScroll, TRUE,
        SA_ErrorCode, (ULONG)&error,
        TAG_END);
    if (display->own == NULL) {
        *open_error = (long)error;
        return OC_SCREEN_OPEN_FAILED;
    }
    display->screen = display->own;
    if ((log = oc_app_proof_amiga_screen_file(proof)) != NULL) {
        oc_app_proof_screen_open(log, (unsigned long)display->own->Width,
            (unsigned long)display->own->Height,
            (unsigned long)GetBitMapAttr(display->own->RastPort.BitMap, BMA_DEPTH),
            (unsigned long)GetVPModeID(&display->own->ViewPort));
        fclose(log);
    }
    return OC_SCREEN_OK;
}

/* CloseScreen fails while a window is still open on it; every one of ours
 * is gone by now, so a short retry only covers a closing requester. */
static void close_own(oc_chat_screen_amiga *display, oc_app_proof_amiga *proof)
{
    int attempt;
    if (display->own == NULL) return;
    for (attempt = 0; attempt < 50; attempt++) {
        if (CloseScreen(display->own)) {
            display->own = NULL;
            oc_app_proof_amiga_screen_line(proof, "SCREEN_CLOSED");
            return;
        }
        Delay(10UL);
    }
    /* Leaving it open is the only safe choice; nothing of ours uses it. */
    oc_app_proof_amiga_screen_line(proof, "SCREEN_CLOSE_FAILED");
    display->own = NULL;
}

void oc_chat_screen_amiga_drop_own(oc_chat_screen_amiga *display, oc_app_proof_amiga *proof)
{
    display->screen = NULL;
    close_own(display, proof);
}

void oc_chat_screen_amiga_fallback(oc_chat_screen_amiga *display, oc_screen_result result,
    long open_error, oc_app_proof_amiga *proof)
{
    FILE *log;
    oc_screen_fallback_text(result, open_error, display->note, sizeof(display->note));
    copy_text(display->title, sizeof(display->title), display->note);
    if ((log = oc_app_proof_amiga_screen_file(proof)) != NULL) {
        oc_app_proof_screen_fallback(log, (int)result, open_error);
        fclose(log);
    }
}

int oc_chat_screen_amiga_lock_workbench(oc_chat_screen_amiga *display)
{
    display->screen = LockPubScreen(NULL);
    if (display->screen == NULL) return 0;
    display->locked = 1;
    return 1;
}

void oc_chat_screen_amiga_unlock_workbench(oc_chat_screen_amiga *display)
{
    if (!display->locked) return;
    UnlockPubScreen(NULL, display->screen);
    display->screen = NULL;
    display->locked = 0;
}

void oc_chat_screen_amiga_release(oc_chat_screen_amiga *display, oc_app_proof_amiga *proof)
{
    if (display->own != NULL) {
        display->screen = NULL;
        close_own(display, proof);
    } else {
        oc_chat_screen_amiga_unlock_workbench(display);
    }
}
