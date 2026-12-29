#include <string.h>

#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "openclaw/oc_shot_cue_amiga.h"

/* Sprite data: two control words, two words per row, two end words. */
#define CUE_SPRITE_WORDS (2U + 2U * OC_SHOT_CROSS_SIZE + 2U)

void oc_shot_cue_init(oc_shot_cue *cue)
{
    if (cue == NULL) return;
    memset(cue, 0, sizeof(*cue));
}

/* The crosshair as the window's pointer, its centre on the hot spot. */
static void set_pointer(oc_shot_cue *cue)
{
    unsigned int row;
    cue->pointer = (UWORD *)AllocMem((ULONG)(CUE_SPRITE_WORDS * sizeof(UWORD)), MEMF_CHIP | MEMF_CLEAR);
    if (cue->pointer == NULL) return;
    for (row = 0U; row < OC_SHOT_CROSS_SIZE; row++) {
        unsigned int low;
        unsigned int high;
        oc_shot_cross_row(row, &low, &high);
        cue->pointer[2U + 2U * row] = (UWORD)low;
        cue->pointer[3U + 2U * row] = (UWORD)high;
    }
    SetPointer(cue->window, cue->pointer, (LONG)OC_SHOT_CROSS_SIZE, 16L,
        -(LONG)OC_SHOT_CROSS_CENTER, -(LONG)OC_SHOT_CROSS_CENTER);
}

/* Frame, field and text of the hint at cue->box. */
static void draw_hint(struct RastPort *port, const struct DrawInfo *info, const oc_shot_rect *box,
    const char *text, long text_width)
{
    long left;
    long top;
    long right;
    long bottom;
    left = box->left;
    top = box->top;
    right = left + (long)box->width - 1L;
    bottom = top + (long)box->height - 1L;
    SetDrMd(port, JAM1);
    SetAPen(port, (ULONG)info->dri_Pens[SHADOWPEN]);
    RectFill(port, left, top, right, bottom);
    SetAPen(port, (ULONG)info->dri_Pens[SHINEPEN]);
    RectFill(port, left + 2L, top + 2L, right - 2L, bottom - 2L);
    SetAPen(port, (ULONG)info->dri_Pens[FILLPEN]);
    RectFill(port, left + 3L, top + 3L, right - 3L, bottom - 3L);
    SetAPen(port, (ULONG)info->dri_Pens[FILLTEXTPEN]);
    Move(port, left + ((long)box->width - text_width) / 2L,
        top + ((long)box->height - (long)port->TxHeight) / 2L + (long)port->TxBaseline);
    Text(port, (STRPTR)text, (ULONG)strlen(text));
}

/* The hint, drawn only once what it covers is kept for taking it away. */
static void show_hint(oc_shot_cue *cue, struct Screen *screen, const char *text)
{
    struct DrawInfo *info;
    struct RastPort *port;
    struct RastPort keep;
    long text_width;
    info = GetScreenDrawInfo(screen);
    if (info == NULL) return;
    port = cue->window->RPort;
    SetFont(port, info->dri_Font);
    text_width = (long)TextLength(port, (STRPTR)text, (ULONG)strlen(text));
    if (oc_shot_hint_box((unsigned long)screen->Width, (unsigned long)screen->Height,
            (unsigned long)text_width, (unsigned long)port->TxHeight,
            (unsigned long)screen->BarHeight + 1UL, &cue->box)) {
        cue->saved = AllocBitMap((ULONG)cue->box.width, (ULONG)cue->box.height,
            GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH), 0UL, screen->RastPort.BitMap);
        if (cue->saved != NULL) {
            InitRastPort(&keep);
            keep.BitMap = cue->saved;
            ClipBlit(port, cue->box.left, cue->box.top, &keep, 0L, 0L, (LONG)cue->box.width,
                (LONG)cue->box.height, 0xC0UL);
            draw_hint(port, info, &cue->box, text, text_width);
        }
    }
    FreeScreenDrawInfo(screen, info);
}

void oc_shot_cue_show(oc_shot_cue *cue, struct Window *window, struct Screen *screen,
    const char *text)
{
    if (cue == NULL || window == NULL || screen == NULL || cue->window != NULL) return;
    oc_shot_cue_init(cue);
    cue->window = window;
    set_pointer(cue);
    if (text != NULL && text[0] != '\0') show_hint(cue, screen, text);
}

void oc_shot_cue_hide_hint(oc_shot_cue *cue)
{
    if (cue == NULL || cue->saved == NULL) return;
    BltBitMapRastPort(cue->saved, 0L, 0L, cue->window->RPort, cue->box.left, cue->box.top,
        (LONG)cue->box.width, (LONG)cue->box.height, 0xC0UL);
    WaitBlit();
    FreeBitMap(cue->saved);
    cue->saved = NULL;
}

void oc_shot_cue_remove(oc_shot_cue *cue)
{
    if (cue == NULL || cue->window == NULL) return;
    oc_shot_cue_hide_hint(cue);
    if (cue->pointer != NULL) ClearPointer(cue->window);
    cue->window = NULL;
}

void oc_shot_cue_free(oc_shot_cue *cue)
{
    if (cue == NULL || cue->window != NULL) return;
    if (cue->pointer != NULL) FreeMem(cue->pointer, (ULONG)(CUE_SPRITE_WORDS * sizeof(UWORD)));
    cue->pointer = NULL;
}

/* --- The notice ----------------------------------------------------------- */

int oc_shot_notice_open(oc_shot_notice *notice, struct Screen *screen, int custom,
    const char *text)
{
    struct DrawInfo *info;
    struct RastPort measure;
    long text_width;
    if (notice == NULL || screen == NULL || text == NULL || notice->window != NULL) return 0;
    info = GetScreenDrawInfo(screen);
    if (info == NULL) return 0;
    InitRastPort(&measure);
    SetFont(&measure, info->dri_Font);
    text_width = (long)TextLength(&measure, (STRPTR)text, (ULONG)strlen(text));
    if (oc_shot_hint_box((unsigned long)screen->Width, (unsigned long)screen->Height,
            (unsigned long)text_width, (unsigned long)measure.TxHeight,
            (unsigned long)screen->BarHeight + 1UL, &notice->box)) {
        notice->window = OpenWindowTags(NULL,
            custom ? WA_CustomScreen : WA_PubScreen, (ULONG)screen,
            WA_Left, (ULONG)notice->box.left,
            WA_Top, (ULONG)notice->box.top,
            WA_Width, (ULONG)notice->box.width,
            WA_Height, (ULONG)notice->box.height,
            WA_Borderless, TRUE,
            /* The program in front keeps the input. */
            WA_Activate, FALSE,
            WA_SmartRefresh, TRUE,
            WA_NoCareRefresh, TRUE,
            TAG_END);
    }
    FreeScreenDrawInfo(screen, info);
    oc_shot_notice_text(notice, text);
    return notice->window != NULL;
}

void oc_shot_notice_text(oc_shot_notice *notice, const char *text)
{
    struct DrawInfo *info;
    struct RastPort *port;
    oc_shot_rect inside;
    if (notice == NULL || notice->window == NULL || text == NULL) return;
    /* The window keeps its screen open. */
    info = GetScreenDrawInfo(notice->window->WScreen);
    if (info == NULL) return;
    port = notice->window->RPort;
    inside.left = 0L;
    inside.top = 0L;
    inside.width = notice->box.width;
    inside.height = notice->box.height;
    SetFont(port, info->dri_Font);
    draw_hint(port, info, &inside, text, (long)TextLength(port, (STRPTR)text, (ULONG)strlen(text)));
    FreeScreenDrawInfo(notice->window->WScreen, info);
}

void oc_shot_notice_close(oc_shot_notice *notice)
{
    if (notice == NULL || notice->window == NULL) return;
    CloseWindow(notice->window);
    notice->window = NULL;
}
