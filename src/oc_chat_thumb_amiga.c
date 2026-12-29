#include <string.h>

#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/view.h>
#include <proto/exec.h>
#include <proto/graphics.h>
/* The vbcc target ships the inline prototypes only. */
#define CLIB_CYBERGRAPHICS_PROTOS_H 1
#include <proto/cybergraphics.h>

#include "openclaw/oc_chat_strip.h"
#include "openclaw/oc_chat_thumb_amiga.h"
#include "openclaw/oc_transcript_figure.h"

/* cybergraphics.library values (as in oc_screen_grab_amiga.c). */
#define THUMB_RECTFMT_RGB 0UL
#define THUMB_CYBRMATTR_DEPTH 0x80000007UL
/* Pens for 12-bit colours, looked up once per copy. */
#define THUMB_COLOR_CACHE 4096U
/* WritePixelLine8 reads its pens in whole groups of 16. */
#define THUMB_PEN_SLACK 16UL

void oc_chat_thumb_amiga_init(oc_chat_thumb_amiga *painter)
{
    memset(painter, 0, sizeof(*painter));
    InitSemaphore(&painter->lock);
}

static void free_copy(oc_chat_thumb_copy *copy)
{
    if (copy->pixels != NULL) FreeVec(copy->pixels);
    memset(copy, 0, sizeof(*copy));
}

static void forget_screen(oc_chat_thumb_amiga *painter)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) free_copy(&painter->copies[i]);
    if (painter->cgx != NULL) CloseLibrary(painter->cgx);
    painter->cgx = NULL;
    painter->deep = 0;
    painter->depth = 0U;
    painter->screen = NULL;
}

/* How the screen is drawn on: true colour or pens of its depth. */
static void adopt_screen(oc_chat_thumb_amiga *painter, struct Screen *screen)
{
    struct Library *CyberGfxBase;
    ULONG depth;
    painter->screen = screen;
    depth = GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
    painter->depth = depth > 8UL ? 8U : (unsigned int)depth;
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40UL);
    if (CyberGfxBase != NULL && IsCyberModeID((ULONG)GetVPModeID(&screen->ViewPort)) &&
        GetCyberMapAttr(screen->RastPort.BitMap, THUMB_CYBRMATTR_DEPTH) > 8UL) {
        painter->cgx = CyberGfxBase;
        painter->deep = 1;
        return;
    }
    if (CyberGfxBase != NULL) CloseLibrary(CyberGfxBase);
}

/* Figure ids in text, at most capacity. */
static unsigned int figures_in(const char *text, unsigned long *ids, unsigned int capacity)
{
    unsigned int count;
    const char *line;
    count = 0U;
    if (text == NULL) return 0U;
    line = text;
    while (*line != '\0' && count < capacity) {
        const char *end;
        unsigned long id;
        end = strchr(line, '\n');
        if (end == NULL) end = line + strlen(line);
        if (*line == OC_FIGURE_BEGIN &&
            oc_figure_parse(line, (size_t)(end - line), &id, NULL, NULL)) {
            unsigned int i;
            for (i = 0U; i < count && ids[i] != id; i++)
                ;
            if (i == count) ids[count++] = id;
        }
        if (*end == '\0') break;
        line = end + 1;
    }
    return count;
}

static int make_pens(oc_chat_thumb_amiga *painter, oc_chat_thumb_copy *copy,
    const unsigned char *rgb, unsigned int width, unsigned int height)
{
    WORD *cache;
    unsigned long count;
    unsigned long i;
    LONG max_pen;
    struct ColorMap *map;
    count = (unsigned long)width * (unsigned long)height;
    copy->bytes = (ULONG)(count + THUMB_PEN_SLACK);
    copy->pixels = (UBYTE *)AllocVec(copy->bytes, MEMF_ANY | MEMF_CLEAR);
    cache = (WORD *)AllocVec(THUMB_COLOR_CACHE * sizeof(WORD), MEMF_ANY);
    if (copy->pixels == NULL || cache == NULL) {
        if (cache != NULL) FreeVec(cache);
        return 0;
    }
    for (i = 0UL; i < THUMB_COLOR_CACHE; i++) cache[i] = -1;
    map = painter->screen->ViewPort.ColorMap;
    /* Only pens the screen's bitmap can show (a ColorMap may hold more). */
    max_pen = (LONG)((1UL << (painter->depth != 0U ? painter->depth : 1U)) - 1UL);
    for (i = 0UL; i < count; i++) {
        const unsigned char *p;
        unsigned int key;
        p = rgb + i * 3UL;
        key = (((unsigned int)p[0] >> 4) << 8) | (((unsigned int)p[1] >> 4) << 4) |
            ((unsigned int)p[2] >> 4);
        if (cache[key] < 0)
            cache[key] = (WORD)FindColor(map, (ULONG)p[0] * 0x01010101UL,
                (ULONG)p[1] * 0x01010101UL, (ULONG)p[2] * 0x01010101UL, max_pen);
        copy->pixels[i] = (UBYTE)cache[key];
    }
    FreeVec(cache);
    return 1;
}

static int make_copy(oc_chat_thumb_amiga *painter, oc_chat_thumb_copy *copy,
    const oc_chat_thumb *thumb)
{
    memset(copy, 0, sizeof(*copy));
    if (painter->deep) {
        copy->bytes = (ULONG)((unsigned long)thumb->width * thumb->height * 3UL);
        copy->pixels = (UBYTE *)AllocVec(copy->bytes, MEMF_ANY);
        if (copy->pixels == NULL) return 0;
        CopyMem((APTR)thumb->rgb, (APTR)copy->pixels, copy->bytes);
    } else if (!make_pens(painter, copy, thumb->rgb, thumb->width, thumb->height)) {
        free_copy(copy);
        return 0;
    }
    copy->id = thumb->id;
    copy->width = thumb->width;
    copy->height = thumb->height;
    return 1;
}

void oc_chat_thumb_amiga_prepare(oc_chat_thumb_amiga *painter, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const char *text)
{
    unsigned long ids[OC_CHAT_THUMBS_CAPACITY];
    unsigned int count;
    unsigned int i;
    unsigned int j;
    ObtainSemaphore(&painter->lock);
    if (screen != painter->screen) {
        forget_screen(painter);
        if (screen != NULL) adopt_screen(painter, screen);
    }
    count = screen != NULL ? figures_in(text, ids, OC_CHAT_THUMBS_CAPACITY) : 0U;
    /* Copies of figures no longer shown (or of other chats) go first. */
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        oc_chat_thumb_copy *copy;
        copy = &painter->copies[i];
        if (copy->pixels == NULL) continue;
        for (j = 0U; j < count && ids[j] != copy->id; j++)
            ;
        if (j == count || oc_chat_thumbs_find(thumbs, copy->id, session_key) == NULL)
            free_copy(copy);
    }
    for (j = 0U; j < count; j++) {
        const oc_chat_thumb *thumb;
        oc_chat_thumb_copy *slot;
        thumb = oc_chat_thumbs_find(thumbs, ids[j], session_key);
        if (thumb == NULL || thumb->rgb == NULL) continue;
        slot = NULL;
        for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
            if (painter->copies[i].pixels != NULL && painter->copies[i].id == ids[j]) break;
            if (slot == NULL && painter->copies[i].pixels == NULL) slot = &painter->copies[i];
        }
        if (i < OC_CHAT_THUMBS_CAPACITY || slot == NULL) continue;
        (void)make_copy(painter, slot, thumb);
    }
    ReleaseSemaphore(&painter->lock);
}

/* A copy of thumb scaled to width x height (the strip's previews). */
static int make_scaled(oc_chat_thumb_amiga *painter, oc_chat_thumb_copy *copy,
    const oc_chat_thumb *thumb, unsigned int width, unsigned int height)
{
    UBYTE *rgb;
    ULONG bytes;
    memset(copy, 0, sizeof(*copy));
    if (width == 0U || height == 0U || width > OC_CHAT_THUMB_WIDTH_MAX ||
        height > OC_CHAT_THUMB_HEIGHT_MAX)
        return 0;
    bytes = (ULONG)((unsigned long)width * height * 3UL);
    rgb = (UBYTE *)AllocVec(bytes, MEMF_ANY);
    if (rgb == NULL) return 0;
    if (!oc_chat_strip_scale(thumb->rgb, thumb->width, thumb->height, rgb, width, height)) {
        FreeVec(rgb);
        return 0;
    }
    if (painter->deep) {
        /* True colour draws the scaled RGB itself. */
        copy->pixels = rgb;
        copy->bytes = bytes;
    } else {
        int made;
        made = make_pens(painter, copy, rgb, width, height);
        FreeVec(rgb);
        if (!made) {
            free_copy(copy);
            return 0;
        }
    }
    copy->id = thumb->id;
    copy->width = width;
    copy->height = height;
    return 1;
}

void oc_chat_thumb_amiga_prepare_scaled(oc_chat_thumb_amiga *painter, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const unsigned long *ids,
    const unsigned int *widths, const unsigned int *heights, unsigned int count)
{
    unsigned int i;
    unsigned int j;
    ObtainSemaphore(&painter->lock);
    if (screen != painter->screen) {
        forget_screen(painter);
        if (screen != NULL) adopt_screen(painter, screen);
    }
    if (screen == NULL || ids == NULL || widths == NULL || heights == NULL) count = 0U;
    if (count > OC_CHAT_THUMBS_CAPACITY) count = OC_CHAT_THUMBS_CAPACITY;
    /* Copies of pictures no longer shown, or at another size, go first. */
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
        oc_chat_thumb_copy *copy;
        copy = &painter->copies[i];
        if (copy->pixels == NULL) continue;
        for (j = 0U; j < count && ids[j] != copy->id; j++)
            ;
        if (j == count || copy->width != widths[j] || copy->height != heights[j] ||
            oc_chat_thumbs_find(thumbs, copy->id, session_key) == NULL)
            free_copy(copy);
    }
    for (j = 0U; j < count; j++) {
        const oc_chat_thumb *thumb;
        oc_chat_thumb_copy *slot;
        thumb = oc_chat_thumbs_find(thumbs, ids[j], session_key);
        if (thumb == NULL || thumb->rgb == NULL) continue;
        slot = NULL;
        for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++) {
            if (painter->copies[i].pixels != NULL && painter->copies[i].id == ids[j]) break;
            if (slot == NULL && painter->copies[i].pixels == NULL) slot = &painter->copies[i];
        }
        if (i < OC_CHAT_THUMBS_CAPACITY || slot == NULL) continue;
        (void)make_scaled(painter, slot, thumb, widths[j], heights[j]);
    }
    ReleaseSemaphore(&painter->lock);
}

void oc_chat_thumb_amiga_release(oc_chat_thumb_amiga *painter)
{
    ObtainSemaphore(&painter->lock);
    forget_screen(painter);
    ReleaseSemaphore(&painter->lock);
}

static oc_chat_thumb_copy *find_copy(oc_chat_thumb_amiga *painter, unsigned long id)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_THUMBS_CAPACITY; i++)
        if (painter->copies[i].pixels != NULL && painter->copies[i].id == id)
            return &painter->copies[i];
    return NULL;
}

static int draw_pens(struct RastPort *rp, const oc_chat_thumb_copy *copy, long left, long top,
    unsigned int src_y, unsigned int lines, unsigned int width)
{
    struct RastPort temporary;
    struct BitMap *line_bitmap;
    unsigned int y;
    line_bitmap = AllocBitMap((ULONG)((width + 15U) & ~15U), 1UL,
        GetBitMapAttr(rp->BitMap, BMA_DEPTH), BMF_CLEAR, NULL);
    if (line_bitmap == NULL) return 0;
    temporary = *rp;
    temporary.Layer = NULL;
    temporary.BitMap = line_bitmap;
    for (y = 0U; y < lines; y++)
        (void)WritePixelLine8(rp, (UWORD)left, (UWORD)(top + (long)y), (UWORD)width,
            copy->pixels + (unsigned long)(src_y + y) * copy->width, &temporary);
    WaitBlit();
    FreeBitMap(line_bitmap);
    return 1;
}

int oc_chat_thumb_amiga_draw(oc_chat_thumb_amiga *painter, struct RastPort *rp,
    unsigned long id, long left, long top, unsigned int src_y, unsigned int lines,
    unsigned int max_width, unsigned int *width)
{
    oc_chat_thumb_copy *copy;
    unsigned int across;
    unsigned int rows;
    int drawn;
    *width = 0U;
    if (rp == NULL || left < 0L || top < 0L || lines == 0U || max_width == 0U) return 0;
    if (!AttemptSemaphoreShared(&painter->lock)) return 0;
    drawn = 0;
    copy = find_copy(painter, id);
    if (copy != NULL && src_y < copy->height) {
        across = copy->width < max_width ? copy->width : max_width;
        rows = copy->height - src_y < lines ? copy->height - src_y : lines;
        if (painter->deep && painter->cgx != NULL) {
            struct Library *CyberGfxBase;
            CyberGfxBase = painter->cgx;
            (void)WritePixelArray((APTR)copy->pixels, 0, (UWORD)src_y, (UWORD)(copy->width * 3U),
                rp, (UWORD)left, (UWORD)top, (UWORD)across, (UWORD)rows, THUMB_RECTFMT_RGB);
            drawn = 1;
        } else if (!painter->deep) {
            drawn = draw_pens(rp, copy, left, top, src_y, rows, across);
        }
        if (drawn) {
            *width = across;
            painter->rows_drawn += rows;
        }
    }
    if (!drawn) painter->rows_missing++;
    ReleaseSemaphore(&painter->lock);
    return drawn;
}
