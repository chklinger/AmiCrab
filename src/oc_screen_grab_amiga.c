#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <graphics/displayinfo.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/view.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
/* The vbcc target ships the inline prototypes only. */
#define CLIB_CYBERGRAPHICS_PROTOS_H 1
#include <proto/cybergraphics.h>

#include "openclaw/oc_png.h"
#include "openclaw/oc_screen_grab_amiga.h"

/*
 * cybergraphics.library values as used by the RTG canvas proven on
 * Picasso96 and CyberGraphX hardware (the vbcc target has the prototypes
 * but no cybergraphx/cybergraphics.h).
 */
#define OC_RECTFMT_RGB 0UL
#define OC_CYBRMATTR_DEPTH 0x80000007UL

/* Rows between two looks at the cancel predicate. */
#define GRAB_CANCEL_ROWS 16UL

/*
 * cybergraphics.library is opened per call and lives in the job (or a
 * local of the call): the inline calls take the base named CyberGfxBase
 * in scope. No global base: a capture on a worker and a preview drawn by
 * the window never share or close one another's (B-W17 #40).
 */

#define GRAB_COLOR_SLOTS 1024U

typedef struct grab_colors {
    ULONG key[GRAB_COLOR_SLOTS];   /* 0 = empty, else 0x01RRGGBB */
    UBYTE index[GRAB_COLOR_SLOTS];
    unsigned char palette[768];
    unsigned int count;
} grab_colors;

/* Everything one capture works with; released in job_release. */
typedef struct grab_job {
    const oc_screen_grab_request *request;
    oc_screen_grab *grab;
    struct Screen *screen;
    int locked;
    /* The screen's RastPort without its layer, and a one-row RastPort for
     * ReadPixelLine8. */
    struct RastPort source;
    struct RastPort temporary;
    struct BitMap *line_bitmap;
    /* What the rows are read from: the screen's bitmap, or the frozen
     * copy of the captured area (then rect starts at 0/0 in it). */
    struct BitMap *frozen;
    struct BitMap *read_bitmap;
    unsigned long read_width;
    oc_png_encoder *encoder;
    grab_colors *colors;
    unsigned char *line;      /* one row as read: pens or RGB */
    unsigned char *pens;      /* one output row of pens */
    unsigned char *packed;    /* one PNG row */
    ULONG *table;             /* GetRGB32 */
    ULONG *source_x;          /* output x -> index into line; NULL: the same */
    ULONG *thumb_x;           /* preview x -> output x */
    unsigned long thumb_next; /* the next preview row to fill */
    oc_shot_rect rect;        /* the part of the screen that is read */
    unsigned long width;      /* output */
    unsigned long height;
    unsigned int depth;
    int rgb_source;
    /* This call's cybergraphics.library, or NULL. */
    struct Library *cgx;
    /* Native HAM screen: 6 or 8 (its depth), else 0. Its pens are read
     * from the row's left edge on into ham_pens and turned into RGB. */
    unsigned int ham;
    unsigned char *ham_pens;
    /* Native Extra Half-Brite screen: pens 32..63 are half-bright. */
    int ehb;
    unsigned char palette[768];
} grab_job;

/* Index of an RGB color; adds it while there is room. -1 when full. */
static int grab_color(grab_colors *colors, ULONG rgb, int add)
{
    ULONG key;
    unsigned int slot;
    key = rgb | 0x01000000UL;
    slot = (unsigned int)((rgb ^ (rgb >> 7) ^ (rgb >> 15)) & (GRAB_COLOR_SLOTS - 1U));
    while (colors->key[slot] != 0UL) {
        if (colors->key[slot] == key) return (int)colors->index[slot];
        slot = (slot + 1U) & (GRAB_COLOR_SLOTS - 1U);
    }
    if (!add || colors->count >= 256U) return -1;
    colors->key[slot] = key;
    colors->index[slot] = (UBYTE)colors->count;
    colors->palette[colors->count * 3U] = (unsigned char)((rgb >> 16) & 255UL);
    colors->palette[colors->count * 3U + 1U] = (unsigned char)((rgb >> 8) & 255UL);
    colors->palette[colors->count * 3U + 2U] = (unsigned char)(rgb & 255UL);
    return (int)colors->count++;
}

/* Grows the PNG buffer by doubling; refuses beyond OC_SCREEN_GRAB_PNG_LIMIT. */
static int grab_sink(void *user, const unsigned char *data, size_t length)
{
    oc_screen_grab *grab;
    grab = (oc_screen_grab *)user;
    if (grab->png_length + length > grab->png_capacity) {
        size_t capacity;
        unsigned char *grown;
        capacity = grab->png_capacity != 0U ? grab->png_capacity : 32768U;
        while (capacity < grab->png_length + length) capacity *= 2U;
        if (capacity > OC_SCREEN_GRAB_PNG_LIMIT) capacity = OC_SCREEN_GRAB_PNG_LIMIT;
        if (capacity < grab->png_length + length) return 0;
        grown = (unsigned char *)AllocVec((ULONG)capacity, MEMF_ANY);
        if (grown == NULL) return 0;
        if (grab->png != NULL) {
            CopyMem(grab->png, grown, (ULONG)grab->png_length);
            FreeVec(grab->png);
        }
        grab->png = grown;
        grab->png_capacity = capacity;
    }
    CopyMem((APTR)data, grab->png + grab->png_length, (ULONG)length);
    grab->png_length += length;
    return 1;
}

static unsigned long grab_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 4320000UL + (unsigned long)stamp.ds_Minute * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

/*
 * Pens from standard planar bitmaps: one table lookup per plane byte gives
 * the plane's bit for 8 pixels, spread over 8 pen bytes (two longs).
 * ReadPixelLine8 costs several milliseconds per row on a 68020. The tables
 * are constant once built; building them twice at the same time writes the
 * same values.
 */
static ULONG grab_spread_high[256];
static ULONG grab_spread_low[256];
static int grab_spread_ready = 0;

static void grab_spread_init(void)
{
    unsigned int value;
    unsigned int k;
    if (grab_spread_ready) return;
    for (value = 0U; value < 256U; value++) {
        ULONG high;
        ULONG low;
        high = 0UL;
        low = 0UL;
        for (k = 0U; k < 4U; k++) {
            if (value & (0x80U >> k)) high |= 1UL << (24U - 8U * k);
            if (value & (0x08U >> k)) low |= 1UL << (24U - 8U * k);
        }
        grab_spread_high[value] = high;
        grab_spread_low[value] = low;
    }
    grab_spread_ready = 1;
}

static void grab_planar_row(const struct BitMap *bitmap, unsigned int depth, unsigned long y,
    unsigned long columns, unsigned char *pens)
{
    unsigned long column;
    unsigned long offset;
    unsigned int plane;
    offset = y * (unsigned long)bitmap->BytesPerRow;
    for (column = 0UL; column < columns; column++) {
        ULONG high;
        ULONG low;
        unsigned char *out;
        high = 0UL;
        low = 0UL;
        for (plane = 0U; plane < depth; plane++) {
            unsigned int value;
            value = ((const UBYTE *)bitmap->Planes[plane])[offset + column];
            high |= grab_spread_high[value] << plane;
            low |= grab_spread_low[value] << plane;
        }
        out = pens + column * 8UL;
        out[0] = (unsigned char)(high >> 24); out[1] = (unsigned char)(high >> 16);
        out[2] = (unsigned char)(high >> 8); out[3] = (unsigned char)high;
        out[4] = (unsigned char)(low >> 24); out[5] = (unsigned char)(low >> 16);
        out[6] = (unsigned char)(low >> 8); out[7] = (unsigned char)low;
    }
}

static unsigned int grab_bit_depth(unsigned long colors)
{
    if (colors <= 2UL) return 1U;
    if (colors <= 4UL) return 2U;
    if (colors <= 16UL) return 4U;
    return 8U;
}

static int job_cancelled(const grab_job *job, unsigned long row)
{
    return job->request->cancelled != NULL && row % GRAB_CANCEL_ROWS == 0UL &&
        job->request->cancelled(job->request->cancel_user);
}

/* The screen row an output row is read from. */
static UWORD job_source_y(const grab_job *job, unsigned long y)
{
    return (UWORD)((unsigned long)job->rect.top + y * job->rect.height / job->height);
}

/* --- preview --------------------------------------------------------------- */

/* The preview is a courtesy: without memory the capture goes on without. */
static void thumb_begin(grab_job *job)
{
    oc_screen_grab *grab;
    unsigned long x;
    grab = job->grab;
    if (!job->request->want_thumb) return;
    oc_shot_fit(job->width, job->height, OC_SCREEN_GRAB_THUMB_WIDTH, OC_SCREEN_GRAB_THUMB_HEIGHT,
        &grab->thumb_width, &grab->thumb_height);
    grab->thumb = (unsigned char *)AllocVec((ULONG)(grab->thumb_width * grab->thumb_height * 3UL),
        MEMF_ANY | MEMF_CLEAR);
    job->thumb_x = (ULONG *)AllocVec((ULONG)(grab->thumb_width * sizeof(ULONG)), MEMF_ANY);
    if (grab->thumb == NULL || job->thumb_x == NULL) {
        if (grab->thumb != NULL) FreeVec(grab->thumb);
        grab->thumb = NULL;
        return;
    }
    for (x = 0UL; x < grab->thumb_width; x++)
        job->thumb_x[x] = (ULONG)(x * job->width / grab->thumb_width);
}

/* 1 while output row y is the row the next preview row is taken from. */
static int thumb_wants(const grab_job *job, unsigned long y)
{
    const oc_screen_grab *grab;
    grab = job->grab;
    return grab->thumb != NULL && job->thumb_next < grab->thumb_height &&
        job->thumb_next * job->height / grab->thumb_height == y;
}

/* Output row y as pens (row) with their palette. */
static void thumb_row_pens(grab_job *job, unsigned long y, const unsigned char *row,
    const unsigned char *palette)
{
    oc_screen_grab *grab;
    grab = job->grab;
    while (thumb_wants(job, y)) {
        unsigned char *out;
        unsigned long x;
        out = grab->thumb + job->thumb_next * grab->thumb_width * 3UL;
        for (x = 0UL; x < grab->thumb_width; x++) {
            const unsigned char *color;
            color = palette + (unsigned long)row[job->thumb_x[x]] * 3UL;
            out[x * 3UL] = color[0];
            out[x * 3UL + 1UL] = color[1];
            out[x * 3UL + 2UL] = color[2];
        }
        job->thumb_next++;
    }
}

/* Output row y from the RGB row as read (job->line). */
static void thumb_row_rgb(grab_job *job, unsigned long y)
{
    oc_screen_grab *grab;
    grab = job->grab;
    while (thumb_wants(job, y)) {
        unsigned char *out;
        unsigned long x;
        out = grab->thumb + job->thumb_next * grab->thumb_width * 3UL;
        for (x = 0UL; x < grab->thumb_width; x++) {
            const unsigned char *p;
            unsigned long at;
            at = job->thumb_x[x];
            p = job->line + (job->source_x != NULL ? job->source_x[at] : at) * 3UL;
            out[x * 3UL] = p[0];
            out[x * 3UL + 1UL] = p[1];
            out[x * 3UL + 2UL] = p[2];
        }
        job->thumb_next++;
    }
}

/* --- one capture ----------------------------------------------------------- */

static void job_freeze(grab_job *job);

/*
 * HAM and EHB on native screens, from the display database (an RTG mode
 * ID's bits mean nothing here). Pens of other screens are palette indices.
 */
static void job_native_mode(grab_job *job)
{
    struct DisplayInfo info;
    ULONG mode;
    mode = (ULONG)GetVPModeID(&job->screen->ViewPort);
    if (mode == INVALID_ID) return;
    memset(&info, 0, sizeof(info));
    if (GetDisplayInfoData(NULL, (UBYTE *)&info, (ULONG)sizeof(info), DTAG_DISP, mode) == 0UL)
        return;
    if ((info.PropertyFlags & DIPF_IS_HAM) != 0UL && (job->depth == 6U || job->depth == 8U))
        job->ham = job->depth;
    else if ((info.PropertyFlags & DIPF_IS_EXTRAHALFBRITE) != 0UL && job->depth == 6U)
        job->ehb = 1;
}

/* The screen, what of it is read, and the output size. */
static int job_open_screen(grab_job *job)
{
    const oc_screen_grab_request *request;
    oc_screen_grab *grab;
    struct Screen *screen;
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned long max_width;
    unsigned long max_height;
    struct Library *CyberGfxBase;
    CyberGfxBase = job->cgx;
    request = job->request;
    grab = job->grab;
    screen = request->screen;
    if (screen == NULL) {
        screen = LockPubScreen((request->name != NULL && request->name[0] != '\0') ?
            (STRPTR)request->name : NULL);
        if (screen == NULL) return ERROR_OBJECT_NOT_FOUND;
        job->locked = 1;
    }
    job->screen = screen;
    screen_width = (unsigned long)screen->Width;
    screen_height = (unsigned long)screen->Height;
    job->depth = (unsigned int)GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
    if (CyberGfxBase != NULL && IsCyberModeID((ULONG)GetVPModeID(&screen->ViewPort))) {
        ULONG cyber_depth;
        grab->rtg = 1;
        cyber_depth = GetCyberMapAttr(screen->RastPort.BitMap, OC_CYBRMATTR_DEPTH);
        if (cyber_depth > 8UL) {
            job->depth = (unsigned int)cyber_depth;
            job->rgb_source = 1;
        }
    }
    if (screen_width == 0UL || screen_height == 0UL || job->depth == 0U ||
        (!job->rgb_source && job->depth > 8U))
        return ERROR_OBJECT_WRONG_TYPE;
    if (!grab->rtg) job_native_mode(job);
    grab->screen_width = screen_width;
    grab->screen_height = screen_height;
    grab->screen_depth = job->depth;
    job->rect.left = 0L;
    job->rect.top = 0L;
    job->rect.width = screen_width;
    job->rect.height = screen_height;
    if (request->has_rect) {
        job->rect = request->rect;
        if (!oc_shot_rect_clip(&job->rect, screen_width, screen_height))
            return ERROR_OBJECT_NOT_FOUND;
    }
    max_width = request->max_width;
    max_height = request->max_height;
    if (max_width == 0UL || max_width > OC_SCREEN_GRAB_MAX_WIDTH) max_width = OC_SCREEN_GRAB_MAX_WIDTH;
    if (max_height == 0UL || max_height > OC_SCREEN_GRAB_MAX_HEIGHT) max_height = OC_SCREEN_GRAB_MAX_HEIGHT;
    oc_shot_fit(job->rect.width, job->rect.height, max_width, max_height, &job->width, &job->height);
    grab->width = job->width;
    grab->height = job->height;
    /* The screen's RastPort is read through a private copy without layer. */
    job->source = screen->RastPort;
    job->source.Layer = NULL;
    job->read_bitmap = screen->RastPort.BitMap;
    job->read_width = screen_width;
    job_freeze(job);
    return 0;
}

/* The captured area as it is now, in one blit; 0 when it cannot be copied. */
static int job_freeze_copy(grab_job *job)
{
    struct BitMap *screen_bitmap;
    unsigned long depth;
    unsigned long limit;
    unsigned long copy_left;
    unsigned long copy_width;
    screen_bitmap = job->screen->RastPort.BitMap;
    depth = job->rgb_source ? (unsigned long)job->depth : GetBitMapAttr(screen_bitmap, BMA_DEPTH);
    limit = job->request->freeze_limit != 0UL ? job->request->freeze_limit : OC_SCREEN_GRAB_FREEZE_MAX;
    /* A HAM pixel depends on all left of it in its row: the copy then
     * starts at the screen's left edge and the rectangle keeps its left. */
    copy_left = job->ham ? 0UL : (unsigned long)job->rect.left;
    copy_width = job->ham ? (unsigned long)job->rect.left + job->rect.width : job->rect.width;
    if (copy_width > 8192UL || job->rect.height > 8192UL ||
        copy_width * job->rect.height > limit / ((depth + 7UL) / 8UL))
        return 0;
    job->frozen = AllocBitMap((ULONG)copy_width, (ULONG)job->rect.height,
        GetBitMapAttr(screen_bitmap, BMA_DEPTH), 0UL, screen_bitmap);
    if (job->frozen == NULL) return 0;
    (void)BltBitMap(screen_bitmap, (WORD)copy_left, (WORD)job->rect.top, job->frozen, 0, 0,
        (WORD)copy_width, (WORD)job->rect.height, 0xC0UL, 0xFFUL, NULL);
    WaitBlit();
    InitRastPort(&job->source);
    job->source.BitMap = job->frozen;
    job->read_bitmap = job->frozen;
    job->read_width = copy_width;
    job->rect.left = (long)((unsigned long)job->rect.left - copy_left);
    job->rect.top = 0L;
    job->grab->frozen = 1;
    return 1;
}

/* request.freeze: read from a copy when there can be one; the caller is
 * told which it is before the first row is read. */
static void job_freeze(grab_job *job)
{
    const oc_screen_grab_request *request;
    request = job->request;
    if (!request->freeze) return;
    if (job_freeze_copy(job)) {
        if (request->frozen != NULL) request->frozen(request->frozen_user);
    } else if (request->live != NULL) {
        request->live(request->frozen_user);
    }
}

/*
 * The buffers every capture needs. first_column: where the wanted part
 * starts inside a row as it is read (the rectangle's left edge when whole
 * rows are read, else 0).
 */
static int job_allocate(grab_job *job, unsigned long first_column)
{
    unsigned long screen_width;
    unsigned long x;
    /* A row as it is read: of the screen, or of the frozen copy. */
    screen_width = job->read_width;
    job->encoder = (oc_png_encoder *)AllocVec(sizeof(oc_png_encoder), MEMF_ANY);
    /* Cleared: a row the reader leaves short never shows older memory. */
    job->line = (unsigned char *)AllocVec((ULONG)(((screen_width + 15UL) & ~15UL) * 3UL),
        MEMF_ANY | MEMF_CLEAR);
    job->pens = (unsigned char *)AllocVec((ULONG)(job->width * 3UL), MEMF_ANY);
    job->packed = (unsigned char *)AllocVec((ULONG)(job->width * 3UL + 8UL), MEMF_ANY);
    if (job->encoder == NULL || job->line == NULL || job->pens == NULL || job->packed == NULL)
        return ERROR_NO_FREE_STORE;
    if (job->width != job->rect.width || first_column != 0UL) {
        job->source_x = (ULONG *)AllocVec((ULONG)(job->width * sizeof(ULONG)), MEMF_ANY);
        if (job->source_x == NULL) return ERROR_NO_FREE_STORE;
        /* Divisions once per column, not per pixel. */
        for (x = 0UL; x < job->width; x++)
            job->source_x[x] = (ULONG)(first_column + x * job->rect.width / job->width);
    }
    thumb_begin(job);
    return 0;
}

/* Pens straight from standard bitplanes, else through ReadPixelLine8. */
static void job_pen_mode(grab_job *job)
{
    oc_screen_grab *grab;
    grab = job->grab;
    grab->planar_direct = !grab->rtg && !job->request->use_readpixel &&
        (GetBitMapAttr(job->read_bitmap, BMA_FLAGS) & BMF_STANDARD) != 0UL &&
        (unsigned long)job->read_bitmap->BytesPerRow * 8UL >= job->read_width;
}

/* The pen reader's buffers and the screen's palette (count pens). */
static int job_pen_source(grab_job *job, unsigned long count)
{
    struct Screen *screen;
    unsigned long pen;
    screen = job->screen;
    job->table = (ULONG *)AllocVec(256UL * 3UL * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
    job->line_bitmap = AllocBitMap((ULONG)((job->read_width + 15UL) & ~15UL), 1UL,
        (ULONG)job->depth, BMF_CLEAR, NULL);
    if (job->table == NULL || job->line_bitmap == NULL) return ERROR_NO_FREE_STORE;
    GetRGB32(screen->ViewPort.ColorMap, 0UL,
        (ULONG)(screen->ViewPort.ColorMap->Count < count ? screen->ViewPort.ColorMap->Count : count),
        job->table);
    for (pen = 0UL; pen < count; pen++) {
        job->palette[pen * 3UL] = (unsigned char)(job->table[pen * 3UL] >> 24);
        job->palette[pen * 3UL + 1UL] = (unsigned char)(job->table[pen * 3UL + 1UL] >> 24);
        job->palette[pen * 3UL + 2UL] = (unsigned char)(job->table[pen * 3UL + 2UL] >> 24);
    }
    /* The hardware halves pens 0..31 for 32..63; the ColorMap has no such
     * entries (they would read as black). */
    if (job->ehb) oc_shot_ehb_palette(job->palette);
    job->temporary = job->source;
    job->temporary.BitMap = job->line_bitmap;
    if (job->grab->planar_direct) grab_spread_init();
    return 0;
}

/* Screens of up to 8 bits: pens with the screen's palette. */
static int job_encode_pens(grab_job *job)
{
    oc_screen_grab *grab;
    unsigned long count;
    unsigned long y;
    unsigned long x;
    int error;
    grab = job->grab;
    count = 1UL << job->depth;
    job_pen_mode(job);
    /* Bitplanes are converted a whole row at a time; ReadPixelLine8 reads
     * just the wanted part. */
    error = job_allocate(job, grab->planar_direct ? (unsigned long)job->rect.left : 0UL);
    if (error != 0) return error;
    error = job_pen_source(job, count);
    if (error != 0) return error;
    grab->color_type = 3U;
    grab->bit_depth = grab_bit_depth(count);
    grab->colors = count;
    if (oc_png_begin(job->encoder, job->width, job->height, grab->bit_depth, 3U, job->palette,
            (unsigned int)count, grab_sink, grab) != OC_PNG_OK)
        return ERROR_NO_FREE_STORE;
    for (y = 0UL; y < job->height; y++) {
        const unsigned char *row;
        if (job_cancelled(job, y)) return ERROR_BREAK;
        if (grab->planar_direct)
            grab_planar_row(job->read_bitmap, job->depth, (unsigned long)job_source_y(job, y),
                (job->read_width + 7UL) / 8UL, job->line);
        else if (!oc_shot_read_complete((long)ReadPixelLine8(&job->source, (UWORD)job->rect.left,
                     job_source_y(job, y), (ULONG)job->rect.width, job->line, &job->temporary),
                     job->rect.width))
            return ERROR_OBJECT_WRONG_TYPE;
        row = job->line;
        if (job->source_x != NULL) {
            for (x = 0UL; x < job->width; x++) job->pens[x] = job->line[job->source_x[x]];
            row = job->pens;
        }
        thumb_row_pens(job, y, row, job->palette);
        oc_png_pack_row(row, job->width, grab->bit_depth, job->packed);
        if (oc_png_row(job->encoder, job->packed) != OC_PNG_OK) return ERROR_NO_FREE_STORE;
    }
    return 0;
}

/*
 * One RGB row into job->line: of a deep RTG screen the wanted part; of a
 * HAM screen the row from its left edge to the wanted part's right edge
 * (job_allocate's first_column is then the rectangle's left). 0 when the
 * row could not be read whole: nothing of it may be encoded.
 */
static int job_read_rgb(grab_job *job, unsigned long y)
{
    struct Library *CyberGfxBase;
    if (job->ham) {
        unsigned long columns;
        columns = (unsigned long)job->rect.left + job->rect.width;
        if (job->grab->planar_direct)
            grab_planar_row(job->read_bitmap, job->depth, (unsigned long)job_source_y(job, y),
                (columns + 7UL) / 8UL, job->ham_pens);
        else if (!oc_shot_read_complete((long)ReadPixelLine8(&job->source, 0, job_source_y(job, y),
                     (ULONG)columns, job->ham_pens, &job->temporary), columns))
            return 0;
        return oc_shot_ham_row(job->ham_pens, columns, job->ham, job->palette, job->line);
    }
    /*
     * cybergraphics' result is not relied on (no autodoc for its count
     * under every RTG system is at hand, and a wrong count would refuse
     * every deep capture): the row is cleared first, so a short read
     * leaves black, never the previous row or older memory.
     */
    memset(job->line, 0, (size_t)(job->rect.width * 3UL));
    CyberGfxBase = job->cgx;
    (void)ReadPixelArray(job->line, 0, 0, (UWORD)(job->rect.width * 3UL), &job->source,
        (UWORD)job->rect.left, job_source_y(job, y), (UWORD)job->rect.width, 1, OC_RECTFMT_RGB);
    return 1;
}

static ULONG job_rgb_at(const grab_job *job, unsigned long x, const unsigned char **pixel)
{
    const unsigned char *p;
    p = job->line + (job->source_x != NULL ? job->source_x[x] : x) * 3UL;
    *pixel = p;
    return ((ULONG)p[0] << 16) | ((ULONG)p[1] << 8) | (ULONG)p[2];
}

/* Deep RTG and native HAM screens: RGB, as a palette picture when 256
 * colors suffice. */
static int job_encode_rgb(grab_job *job)
{
    oc_screen_grab *grab;
    const unsigned char *p;
    unsigned long y;
    unsigned long x;
    int palette_mode;
    int error;
    grab = job->grab;
    if (job->ham) {
        job_pen_mode(job);
        error = job_allocate(job, (unsigned long)job->rect.left);
        if (error != 0) return error;
        /* HAM6 has 16 base colours, HAM8 64. */
        error = job_pen_source(job, job->ham == 6U ? 16UL : 64UL);
        if (error != 0) return error;
        /* Whole bytes of 8 pens, ReadPixelLine8's 16-pixel multiple. */
        job->ham_pens = (unsigned char *)AllocVec((ULONG)((job->read_width + 15UL) & ~15UL),
            MEMF_ANY | MEMF_CLEAR);
        if (job->ham_pens == NULL) return ERROR_NO_FREE_STORE;
    } else {
        error = job_allocate(job, 0UL);
        if (error != 0) return error;
    }
    job->colors = (grab_colors *)AllocVec(sizeof(grab_colors), MEMF_ANY | MEMF_CLEAR);
    if (job->colors == NULL) return ERROR_NO_FREE_STORE;
    /* Pass 1: a desktop rarely has more than 256 colors; a palette PNG
     * is a third of the data to compress on a 68030. */
    palette_mode = 1;
    for (y = 0UL; y < job->height && palette_mode; y++) {
        if (job_cancelled(job, y)) return ERROR_BREAK;
        if (!job_read_rgb(job, y)) return ERROR_OBJECT_WRONG_TYPE;
        for (x = 0UL; x < job->width; x++) {
            if (grab_color(job->colors, job_rgb_at(job, x, &p), 1) < 0) {
                palette_mode = 0;
                break;
            }
        }
    }
    grab->color_type = palette_mode ? 3U : 2U;
    grab->bit_depth = palette_mode ? grab_bit_depth(job->colors->count) : 8U;
    grab->colors = palette_mode ? job->colors->count : 0UL;
    if (oc_png_begin(job->encoder, job->width, job->height, grab->bit_depth, grab->color_type,
            job->colors->palette, palette_mode ? job->colors->count : 0U, grab_sink, grab) != OC_PNG_OK)
        return ERROR_NO_FREE_STORE;
    for (y = 0UL; y < job->height; y++) {
        if (job_cancelled(job, y)) return ERROR_BREAK;
        if (!job_read_rgb(job, y)) return ERROR_OBJECT_WRONG_TYPE;
        thumb_row_rgb(job, y);
        for (x = 0UL; x < job->width; x++) {
            ULONG rgb;
            rgb = job_rgb_at(job, x, &p);
            if (palette_mode) {
                int index;
                /* A color drawn between both passes maps to pen 0. */
                index = grab_color(job->colors, rgb, 0);
                job->pens[x] = (unsigned char)(index < 0 ? 0 : index);
            } else {
                job->packed[x * 3UL] = p[0];
                job->packed[x * 3UL + 1UL] = p[1];
                job->packed[x * 3UL + 2UL] = p[2];
            }
        }
        if (palette_mode) oc_png_pack_row(job->pens, job->width, grab->bit_depth, job->packed);
        if (oc_png_row(job->encoder, job->packed) != OC_PNG_OK) return ERROR_NO_FREE_STORE;
    }
    return 0;
}

static void job_release(grab_job *job)
{
    if (job->locked) UnlockPubScreen(NULL, job->screen);
    if (job->line_bitmap != NULL) {
        WaitBlit();
        FreeBitMap(job->line_bitmap);
    }
    if (job->frozen != NULL) {
        WaitBlit();
        FreeBitMap(job->frozen);
    }
    if (job->table != NULL) FreeVec(job->table);
    if (job->thumb_x != NULL) FreeVec(job->thumb_x);
    if (job->source_x != NULL) FreeVec(job->source_x);
    if (job->colors != NULL) FreeVec(job->colors);
    if (job->ham_pens != NULL) FreeVec(job->ham_pens);
    if (job->packed != NULL) FreeVec(job->packed);
    if (job->pens != NULL) FreeVec(job->pens);
    if (job->line != NULL) FreeVec(job->line);
    if (job->encoder != NULL) FreeVec(job->encoder);
}

void oc_screen_grab_free(oc_screen_grab *grab)
{
    if (grab == NULL) return;
    if (grab->png != NULL) FreeVec(grab->png);
    if (grab->thumb != NULL) FreeVec(grab->thumb);
    grab->png = NULL;
    grab->png_length = 0U;
    grab->png_capacity = 0U;
    grab->thumb = NULL;
}

unsigned char *oc_screen_grab_take_png(oc_screen_grab *grab, size_t *length)
{
    unsigned char *png;
    if (grab == NULL) return NULL;
    png = grab->png;
    if (length != NULL) *length = grab->png_length;
    grab->png = NULL;
    grab->png_length = 0U;
    grab->png_capacity = 0U;
    return png;
}

int oc_screen_grab_amiga(const oc_screen_grab_request *request, oc_screen_grab *grab)
{
    grab_job *job;
    unsigned long start;
    int error;
    if (request == NULL || grab == NULL) return ERROR_REQUIRED_ARG_MISSING;
    memset(grab, 0, sizeof(*grab));
    if (IntuitionBase == NULL || GfxBase == NULL) return ERROR_INVALID_RESIDENT_LIBRARY;
    start = grab_ticks();
    job = (grab_job *)AllocVec(sizeof(*job), MEMF_ANY | MEMF_CLEAR);
    if (job == NULL) return ERROR_NO_FREE_STORE;
    job->request = request;
    job->grab = grab;
    job->cgx = OpenLibrary((STRPTR)"cybergraphics.library", 40UL);
    error = job_open_screen(job);
    if (error == 0) error = job->rgb_source || job->ham ? job_encode_rgb(job) : job_encode_pens(job);
    if (error == 0) {
        if (oc_png_end(job->encoder) != OC_PNG_OK) error = ERROR_NO_FREE_STORE;
        else {
            grab->encoder_bytes = job->encoder->raw_bytes;
            grab->repeated_rows = job->encoder->repeated_rows;
        }
    }
    job_release(job);
    if (job->cgx != NULL) CloseLibrary(job->cgx);
    FreeVec(job);
    if (error != 0) oc_screen_grab_free(grab);
    grab->ticks = grab_ticks() - start;
    return error;
}

/* --- drawing a preview ----------------------------------------------------- */

/* Pens for 12-bit colors (4 bits per channel), found once per drawing. */
#define DRAW_CACHE_ENTRIES 4096U

static int draw_rgb_pens(struct RastPort *port, struct Screen *screen, long left, long top,
    unsigned long width, unsigned long height, const unsigned char *rgb)
{
    struct RastPort temporary;
    struct BitMap *line_bitmap;
    WORD *cache;
    UBYTE *pens;
    unsigned long x;
    unsigned long y;
    unsigned int i;
    int ok;
    ok = 0;
    cache = (WORD *)AllocVec(DRAW_CACHE_ENTRIES * sizeof(WORD), MEMF_ANY);
    pens = (UBYTE *)AllocVec((ULONG)((width + 15UL) & ~15UL), MEMF_ANY);
    line_bitmap = AllocBitMap((ULONG)((width + 15UL) & ~15UL), 1UL,
        GetBitMapAttr(port->BitMap, BMA_DEPTH), BMF_CLEAR, NULL);
    if (cache != NULL && pens != NULL && line_bitmap != NULL) {
        for (i = 0U; i < DRAW_CACHE_ENTRIES; i++) cache[i] = -1;
        temporary = *port;
        temporary.Layer = NULL;
        temporary.BitMap = line_bitmap;
        for (y = 0UL; y < height; y++) {
            const unsigned char *row;
            row = rgb + y * width * 3UL;
            for (x = 0UL; x < width; x++) {
                const unsigned char *p;
                unsigned int key;
                p = row + x * 3UL;
                key = (((unsigned int)p[0] >> 4) << 8) | (((unsigned int)p[1] >> 4) << 4) |
                    ((unsigned int)p[2] >> 4);
                if (cache[key] < 0)
                    cache[key] = (WORD)FindColor(screen->ViewPort.ColorMap,
                        (ULONG)p[0] * 0x01010101UL, (ULONG)p[1] * 0x01010101UL,
                        (ULONG)p[2] * 0x01010101UL, -1L);
                pens[x] = (UBYTE)cache[key];
            }
            (void)WritePixelLine8(port, (UWORD)left, (UWORD)(top + (long)y), (UWORD)width, pens,
                &temporary);
        }
        ok = 1;
    }
    if (line_bitmap != NULL) {
        WaitBlit();
        FreeBitMap(line_bitmap);
    }
    if (pens != NULL) FreeVec(pens);
    if (cache != NULL) FreeVec(cache);
    return ok;
}

int oc_screen_grab_draw_rgb(struct RastPort *port, struct Screen *screen,
    long left, long top, unsigned long width, unsigned long height,
    const unsigned char *rgb)
{
    struct Library *CyberGfxBase;
    int ok;
    if (port == NULL || screen == NULL || rgb == NULL || width == 0UL || height == 0UL ||
        left < 0L || top < 0L || GfxBase == NULL)
        return 0;
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40UL);
    if (CyberGfxBase != NULL && IsCyberModeID((ULONG)GetVPModeID(&screen->ViewPort)) &&
        GetCyberMapAttr(screen->RastPort.BitMap, OC_CYBRMATTR_DEPTH) > 8UL) {
        (void)WritePixelArray((APTR)rgb, 0, 0, (UWORD)(width * 3UL), port, (UWORD)left, (UWORD)top,
            (UWORD)width, (UWORD)height, OC_RECTFMT_RGB);
        ok = 1;
    } else {
        ok = draw_rgb_pens(port, screen, left, top, width, height, rgb);
    }
    if (CyberGfxBase != NULL) CloseLibrary(CyberGfxBase);
    return ok;
}
