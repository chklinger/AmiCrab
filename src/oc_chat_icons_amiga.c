#include <string.h>

#include <exec/memory.h>
#include <graphics/displayinfo.h>
#include <intuition/screens.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "openclaw/oc_chat_icons_amiga.h"

void oc_chat_icons_amiga_free(oc_chat_icons_amiga *icons)
{
    if (icons == NULL) return;
    if (icons->chip != NULL) FreeMem(icons->chip, icons->chip_bytes);
    memset(icons, 0, sizeof(*icons));
}

/* The size of one pixel of the screen's display mode (0 x 0 when the mode
 * reports none, e.g. an unknown RTG driver). */
static void screen_ticks(struct Screen *screen, unsigned long *tick_x, unsigned long *tick_y)
{
    struct DisplayInfo info;
    ULONG mode;
    *tick_x = 0UL;
    *tick_y = 0UL;
    mode = GetVPModeID(&screen->ViewPort);
    if (mode == (ULONG)INVALID_ID) return;
    if (GetDisplayInfoData(NULL, (UBYTE *)&info, sizeof(info), DTAG_DISP, mode) == 0UL) return;
    if (info.Resolution.x <= 0 || info.Resolution.y <= 0) return;
    *tick_x = (unsigned long)info.Resolution.x;
    *tick_y = (unsigned long)info.Resolution.y;
}

int oc_chat_icons_amiga_make(oc_chat_icons_amiga *icons, struct Screen *screen,
    unsigned int row_height)
{
    struct DrawInfo *draw_info;
    size_t words;
    unsigned int icon;
    unsigned int pressed;
    if (icons == NULL) return 0;
    oc_chat_icons_amiga_free(icons);
    if (screen == NULL) return 0;
    draw_info = GetScreenDrawInfo(screen);
    if (draw_info == NULL) return 0;
    icons->pens[OC_CHAT_ICON_BACKGROUND] = (unsigned long)draw_info->dri_Pens[BACKGROUNDPEN];
    icons->pens[OC_CHAT_ICON_SHADOW] = (unsigned long)draw_info->dri_Pens[SHADOWPEN];
    icons->pens[OC_CHAT_ICON_SHINE] = (unsigned long)draw_info->dri_Pens[SHINEPEN];
    icons->pens[OC_CHAT_ICON_FILL] = (unsigned long)draw_info->dri_Pens[FILLPEN];
    FreeScreenDrawInfo(screen, draw_info);
    icons->depth = oc_chat_icon_depth(icons->pens);
    if (icons->depth == 0U) return 0;
    screen_ticks(screen, &icons->tick_x, &icons->tick_y);
    icons->height = oc_chat_icon_height_for(icons->tick_x, icons->tick_y,
        (unsigned long)screen->Width, (unsigned long)screen->Height, row_height);
    words = oc_chat_icon_words(icons->depth, icons->height);
    icons->chip_bytes = (ULONG)(words * sizeof(UWORD) * OC_CHAT_ICONS * 2U);
    icons->chip = (UWORD *)AllocMem(icons->chip_bytes, MEMF_CHIP | MEMF_CLEAR);
    if (icons->chip == NULL) {
        icons->chip_bytes = 0UL;
        return 0;
    }
    for (icon = 0U; icon < OC_CHAT_ICONS; icon++) {
        for (pressed = 0U; pressed < 2U; pressed++) {
            struct Image *image;
            UWORD *data;
            data = icons->chip + (icon * 2U + pressed) * words;
            if (!oc_chat_icon_planar((oc_chat_icon)icon, (int)pressed, icons->pens, icons->depth,
                    icons->height, (unsigned short *)data, words)) {
                oc_chat_icons_amiga_free(icons);
                return 0;
            }
            image = &icons->images[icon][pressed];
            image->LeftEdge = 0;
            image->TopEdge = 0;
            image->Width = (WORD)OC_CHAT_ICON_WIDTH;
            image->Height = (WORD)icons->height;
            image->Depth = (WORD)icons->depth;
            image->ImageData = data;
            image->PlanePick = (UBYTE)((1U << icons->depth) - 1U);
            image->PlaneOnOff = 0;
            image->NextImage = NULL;
        }
    }
    icons->ready = 1;
    return 1;
}

struct Image *oc_chat_icons_amiga_image(oc_chat_icons_amiga *icons, oc_chat_icon icon,
    int pressed)
{
    if (icons == NULL || !icons->ready || (unsigned int)icon >= OC_CHAT_ICONS) return NULL;
    return &icons->images[icon][pressed ? 1 : 0];
}
