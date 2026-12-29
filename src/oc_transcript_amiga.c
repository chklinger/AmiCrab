#include <stdlib.h>
#include <string.h>

#include <gadgets/scroller.h>
#include <gadgets/space.h>
#include <graphics/clip.h>
#include <graphics/layers.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <graphics/view.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_prefs_amiga.h"
#include "openclaw/oc_text_ids.h"
#include "openclaw/oc_transcript_amiga.h"
#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_code.h"

/* --- styles and the wrap cache ---------------------------------------------- */

static ULONG role_soft_style(const oc_transcript_amiga *t, unsigned int role)
{
    const oc_transcript_style_spec *style;
    style = role == OC_TL_ROLE_OWN ? &t->appearance.styles[1] : &t->appearance.styles[0];
    return (style->bold ? FSF_BOLD : 0UL) | (style->italic ? FSF_ITALIC : 0UL);
}

static int style_key(const oc_transcript_amiga *t)
{
    return (int)(role_soft_style(t, OC_TL_ROLE_NORMAL) |
        (role_soft_style(t, OC_TL_ROLE_OWN) << 4));
}

static void close_code_font(oc_transcript_amiga *t)
{
    if (t->code_font_opened && t->code_font != NULL) CloseFont(t->code_font);
    t->code_font = NULL;
    t->code_font_opened = 0;
}

/*
 * The fixed-width font of code lines for the text font: the text font
 * itself when it is not proportional (topaz, XEN, a fixed screen font),
 * otherwise the ROM's topaz 8, which graphics.library always has in
 * memory (OpenFont needs no diskfont.library and no DOS). A text font
 * lower than topaz keeps itself, so a code row never outgrows its row.
 */
static void choose_code_font(oc_transcript_amiga *t, struct TextFont *font)
{
    struct TextAttr attr;
    struct TextFont *topaz;
    close_code_font(t);
    t->code_font = font;
    if ((font->tf_Flags & FPF_PROPORTIONAL) == 0U) return;
    attr.ta_Name = (STRPTR)"topaz.font";
    attr.ta_YSize = 8;
    attr.ta_Style = FS_NORMAL;
    attr.ta_Flags = FPF_ROMFONT;
    topaz = OpenFont(&attr);
    if (topaz == NULL) return;
    if (topaz->tf_YSize > font->tf_YSize || (topaz->tf_Flags & FPF_PROPORTIONAL) != 0U) {
        CloseFont(topaz);
        return;
    }
    t->code_font = topaz;
    t->code_font_opened = 1;
}

/*
 * Advances measured by graphics.library under each role's soft style: the
 * width a character adds after a reference glyph is exactly what Text()
 * advances, including algorithmic bold and the font's kerning.
 */
static void measure_font(oc_transcript_amiga *t, struct TextFont *font)
{
    struct RastPort scratch;
    unsigned int role;
    InitRastPort(&scratch);
    SetFont(&scratch, font);
    for (role = 0U; role < OC_TL_ROLES; role++) {
        UBYTE pair[2];
        WORD base;
        unsigned int byte;
        SetSoftStyle(&scratch, role_soft_style(t, role), FSF_BOLD | FSF_ITALIC);
        pair[0] = (UBYTE)'M';
        base = TextLength(&scratch, (CONST_STRPTR)pair, 1UL);
        t->layout.advance[role][0] = 0;
        for (byte = 1U; byte < 256U; byte++) {
            WORD width;
            pair[1] = (UBYTE)byte;
            width = (WORD)(TextLength(&scratch, (CONST_STRPTR)pair, 2UL) - base);
            t->layout.advance[role][byte] = (short)(width > 0 ? width : 0);
        }
    }
    /* Code lines: the code font in plain style; one column of indent. */
    choose_code_font(t, font);
    SetFont(&scratch, t->code_font);
    SetSoftStyle(&scratch, FS_NORMAL, FSF_BOLD | FSF_ITALIC);
    {
        UBYTE pair[2];
        WORD base;
        unsigned int byte;
        pair[0] = (UBYTE)'M';
        base = TextLength(&scratch, (CONST_STRPTR)pair, 1UL);
        t->layout.code_advance[0] = 0;
        for (byte = 1U; byte < 256U; byte++) {
            WORD width;
            pair[1] = (UBYTE)byte;
            width = (WORD)(TextLength(&scratch, (CONST_STRPTR)pair, 2UL) - base);
            t->layout.code_advance[byte] = (short)(width > 0 ? width : 0);
        }
        t->layout.code_indent = (int)base > 4 ? (int)base : 4;
    }
}

/* Visible rows and total lines from the cache, without touching the window. */
static void update_metrics(oc_transcript_amiga *t)
{
    unsigned long top;
    unsigned long total;
    unsigned long visible;
    top = t->top;
    oc_tv_metrics(t->layout.count > t->floor_total ? t->layout.count : t->floor_total,
        t->font != NULL ? (unsigned int)t->font->tf_YSize : 0U,
        (unsigned int)t->height, &top, &total, &visible);
    t->top = top;
    t->total = total;
    t->visible = visible;
}

/*
 * The wrap cache for the current text, font, width and styles. It is
 * rebuilt only when one of those changed; text edits update it through
 * text_changed instead.
 */
static int layout(oc_transcript_amiga *t)
{
    struct TextFont *font;
    UWORD width;
    int key;
    unsigned int role;
    font = t->font;
    width = t->width;
    if (font == NULL || width == 0U) return 0;
    key = style_key(t);
    if (t->layout.valid && font == t->layout_font &&
            width == t->layout_width && key == t->layout_key)
        return 1;
    if (font != t->layout_font || key != t->layout_key)
        measure_font(t, font);
    t->layout.row_height = (unsigned int)font->tf_YSize;
    for (role = 0U; role < OC_TL_ROLES; role++)
        t->layout.limit[role] = oc_tv_wrap_limit((int)width,
            (role_soft_style(t, role) & FSF_ITALIC) != 0UL, (int)font->tf_Baseline);
    t->layout_font = font;
    t->layout_width = width;
    t->layout_key = key;
    t->drawn_valid = 0;
    if (!oc_tl_wrap_all(&t->layout, t->text != NULL ? t->text : "")) {
        if (t->report != NULL) t->report(t->report_user, MSG_NO_MEMORY_DISPLAY);
        return 0;
    }
    return 1;
}

/* old_text is about to be replaced by new_text: rewrap only the tail. */
static void text_changed(oc_transcript_amiga *t, const char *old_text, const char *new_text,
    const oc_tv_change *change)
{
    unsigned long first;
    if (!t->layout.valid) return;
    if (!oc_tl_update_at(&t->layout, old_text, change->old_length, new_text,
            change->new_length, change->prefix, &first)) {
        t->drawn_valid = 0;
        return;
    }
    if (first != OC_TL_NONE && first < t->dirty_from) t->dirty_from = first;
}

/* --- pens -------------------------------------------------------------------- */

/*
 * A stored colour is drawn with the nearest of the pens the colour chooser
 * offers. The pen is shared through ObtainBestPen so nobody changes it
 * while the transcript uses it; -1 when no pen had to be obtained.
 */
static LONG obtain_palette_pen(struct Screen *screen, unsigned long rgb, ULONG *pen)
{
    unsigned long palette[OC_PREFS_PALETTE_MAX];
    unsigned int count;
    unsigned int index;
    unsigned long chosen;
    LONG obtained;
    struct TagItem tags[2];
    count = oc_prefs_screen_palette(screen, palette, OC_PREFS_PALETTE_MAX);
    if (count == 0U) return -1L;
    index = oc_palette_nearest(palette, count, rgb);
    chosen = palette[index];
    *pen = (ULONG)index;
    tags[0].ti_Tag = OBP_Precision;
    tags[0].ti_Data = (ULONG)PRECISION_EXACT;
    tags[1].ti_Tag = TAG_END;
    tags[1].ti_Data = 0UL;
    obtained = ObtainBestPenA(screen->ViewPort.ColorMap,
        ((chosen >> 16) & 0xFFUL) * 0x01010101UL,
        ((chosen >> 8) & 0xFFUL) * 0x01010101UL,
        (chosen & 0xFFUL) * 0x01010101UL, tags);
    if (obtained >= 0L) *pen = (ULONG)obtained;
    return obtained;
}

static void release_pens(oc_transcript_amiga *t)
{
    if (t->pen_screen != NULL) {
        if (t->obtained_user >= 0L)
            ReleasePen(t->pen_screen->ViewPort.ColorMap, (ULONG)t->obtained_user);
        if (t->obtained_assistant >= 0L)
            ReleasePen(t->pen_screen->ViewPort.ColorMap, (ULONG)t->obtained_assistant);
    }
    t->obtained_user = -1L;
    t->obtained_assistant = -1L;
    t->pen_screen = NULL;
    t->drawn_valid = 0;
}

static void obtain_pens(oc_transcript_amiga *t)
{
    struct DrawInfo *draw_info;
    struct Screen *screen;
    screen = t->screen;
    if (t->pen_screen != NULL || screen == NULL) return;
    t->pen_text = 1UL;
    t->pen_background = 0UL;
    t->pen_code_bar = 1UL;
    t->pen_shine = 2UL;
    t->pen_shadow = 1UL;
    draw_info = GetScreenDrawInfo(screen);
    if (draw_info != NULL) {
        t->pen_text = draw_info->dri_Pens[TEXTPEN];
        t->pen_shine = draw_info->dri_Pens[SHINEPEN];
        t->pen_shadow = draw_info->dri_Pens[SHADOWPEN];
        t->pen_background = draw_info->dri_Pens[BACKGROUNDPEN];
        t->pen_code_bar = draw_info->dri_Pens[FILLPEN];
        if (t->pen_code_bar == t->pen_background)
            t->pen_code_bar = draw_info->dri_Pens[SHADOWPEN];
        FreeScreenDrawInfo(screen, draw_info);
    }
    t->pen_user = t->pen_text;
    t->pen_assistant = t->pen_text;
    if (!t->appearance.user_system_color)
        t->obtained_user = obtain_palette_pen(screen, t->appearance.user_rgb, &t->pen_user);
    if (!t->appearance.assistant_system_color)
        t->obtained_assistant = obtain_palette_pen(screen, t->appearance.assistant_rgb,
            &t->pen_assistant);
    t->pen_screen = screen;
}

/* --- painting ----------------------------------------------------------------- */

typedef struct rastport_state {
    struct TextFont *font;
    ULONG foreground;
    ULONG background;
    ULONG mode;
} rastport_state;

static void begin_paint(oc_transcript_amiga *t, struct RastPort *rp, rastport_state *saved)
{
    saved->font = rp->Font;
    saved->foreground = GetAPen(rp);
    saved->background = GetBPen(rp);
    saved->mode = GetDrMd(rp);
    if (rp->Font != t->font) SetFont(rp, t->font);
}

static void end_paint(struct RastPort *rp, const rastport_state *saved)
{
    SetSoftStyle(rp, FS_NORMAL, FSF_BOLD | FSF_ITALIC);
    SetABPenDrMd(rp, saved->foreground, saved->background, saved->mode);
    if (saved->font != NULL && rp->Font != saved->font) SetFont(rp, saved->font);
}

static void invert_span(oc_transcript_amiga *t, struct RastPort *rp, ULONG row, int x0, int x1)
{
    WORD top;
    WORD height;
    if (x1 > (int)t->area.Width) x1 = (int)t->area.Width;
    if (x1 <= x0) return;
    height = (WORD)t->font->tf_YSize;
    top = t->area.Top + (WORD)row * height;
    SetDrMd(rp, COMPLEMENT);
    RectFill(rp, t->area.Left + (WORD)x0, top,
        t->area.Left + (WORD)x1 - 1, top + height - 1);
}

/* Remembers the width a figure's picture was drawn with (for the proof). */
static void note_figure_width(oc_transcript_amiga *t, unsigned long id, unsigned int width)
{
    unsigned int i;
    for (i = 0U; i < OC_TRANSCRIPT_FIGURE_WIDTHS; i++)
        if (t->figure_ids[i] == id) {
            t->figure_widths[i] = (UWORD)width;
            return;
        }
    i = t->figure_next++ % OC_TRANSCRIPT_FIGURE_WIDTHS;
    t->figure_ids[i] = id;
    t->figure_widths[i] = (UWORD)width;
}

/*
 * One row of a figure's picture: the picture's slice first, then the
 * background right of and below it, so nothing flashes blank. Without a
 * picture the row is background.
 */
static void paint_figure_row(oc_transcript_amiga *t, struct RastPort *rp, ULONG visual,
    WORD top, WORD height)
{
    const struct IBox *area;
    unsigned long id;
    unsigned int picture_height;
    unsigned int row;
    unsigned int drawn;
    unsigned int lines;
    unsigned int src_y;
    WORD right;
    area = &t->area;
    right = area->Left + area->Width - 1;
    drawn = 0U;
    lines = 0U;
    if (t->figure != NULL &&
        oc_tl_figure_row(&t->layout, t->text, visual, &id, &picture_height, &row)) {
        src_y = row * (unsigned int)height;
        if (src_y < picture_height) {
            lines = picture_height - src_y;
            if (lines > (unsigned int)height) lines = (unsigned int)height;
            if (t->figure(t->figure_user, rp, id, (long)area->Left, (long)top, src_y, lines,
                    (unsigned int)area->Width, &drawn))
                note_figure_width(t, id, drawn);
            else
                drawn = 0U;
        }
    }
    SetAPen(rp, t->pen_background);
    SetDrMd(rp, JAM1);
    if (drawn == 0U) {
        RectFill(rp, area->Left, top, right, top + height - 1);
        return;
    }
    if ((int)drawn < (int)area->Width)
        RectFill(rp, area->Left + (WORD)drawn, top, right, top + height - 1);
    if (lines < (unsigned int)height)
        RectFill(rp, area->Left, top + (WORD)lines, area->Left + (WORD)drawn - 1,
            top + height - 1);
}

/*
 * One row of a code line: its indent with the bar, the background right
 * of the text and above and below the code font's cell, then the text in
 * the code font with JAM2. The code font sits on the text font's baseline
 * where its cell fits the row.
 */
static void paint_code_row(oc_transcript_amiga *t, struct RastPort *rp, ULONG visual,
    const oc_tl_line *line, WORD top, WORD height)
{
    struct TextFont *code;
    WORD left;
    WORD right;
    WORD bottom;
    WORD indent;
    WORD base;
    WORD cell_top;
    WORD cell_bottom;
    int width;
    code = t->code_font != NULL ? t->code_font : t->font;
    left = t->area.Left;
    right = t->area.Left + t->area.Width - 1;
    bottom = top + height - 1;
    indent = (WORD)t->layout.code_indent;
    if (indent > t->area.Width) indent = t->area.Width;
    width = oc_tl_line_width(&t->layout, t->text, visual);
    if (width > (int)t->area.Width) width = (int)t->area.Width;
    SetDrMd(rp, JAM1);
    SetAPen(rp, t->pen_background);
    if (indent > 0) RectFill(rp, left, top, left + indent - 1, bottom);
    if (indent >= 4) {
        SetAPen(rp, t->pen_code_bar);
        RectFill(rp, left + 1, top, left + 2, bottom);
        SetAPen(rp, t->pen_background);
    }
    if (width < (int)t->area.Width) RectFill(rp, left + (WORD)width, top, right, bottom);
    base = top + (WORD)t->font->tf_Baseline;
    if (base - (WORD)code->tf_Baseline < top) base = top + (WORD)code->tf_Baseline;
    if (base - (WORD)code->tf_Baseline + (WORD)code->tf_YSize - 1 > bottom)
        base = bottom - (WORD)code->tf_YSize + 1 + (WORD)code->tf_Baseline;
    cell_top = base - (WORD)code->tf_Baseline;
    cell_bottom = cell_top + (WORD)code->tf_YSize - 1;
    if (cell_top < top) cell_top = top;
    if (cell_bottom > bottom) cell_bottom = bottom;
    if (width > (int)indent) {
        if (cell_top > top)
            RectFill(rp, left + indent, top, left + (WORD)width - 1, cell_top - 1);
        if (cell_bottom < bottom)
            RectFill(rp, left + indent, cell_bottom + 1, left + (WORD)width - 1, bottom);
    }
    if (line->length != 0U) {
        SetFont(rp, code);
        SetSoftStyle(rp, FS_NORMAL, FSF_BOLD | FSF_ITALIC);
        SetABPenDrMd(rp, line->role == OC_TL_ROLE_OWN
            ? t->pen_user : t->pen_assistant, t->pen_background, JAM2);
        Move(rp, left + indent, base);
        Text(rp, (CONST_STRPTR)(t->text + line->start), (ULONG)line->length);
        SetFont(rp, t->font);
    }
}

/*
 * One screen row: the background right of the text first, then the text
 * with JAM2 so its own cell background replaces the old pixels in one
 * operation; nothing flashes blank before the new text appears.
 */
static void paint_row(oc_transcript_amiga *t, struct RastPort *rp, ULONG row)
{
    const struct IBox *area;
    const oc_tl_line *line;
    WORD height;
    WORD top;
    WORD left;
    WORD right;
    ULONG visual;
    int width;
    int x0;
    int x1;
    area = &t->area;
    height = (WORD)t->font->tf_YSize;
    top = area->Top + (WORD)row * height;
    left = area->Left;
    right = area->Left + area->Width - 1;
    if (top + height - 1 > area->Top + area->Height - 1) return;
    visual = t->top + row;
    if (t->text == NULL || visual >= t->layout.count) {
        SetAPen(rp, t->pen_background);
        SetDrMd(rp, JAM1);
        RectFill(rp, left, top, right, top + height - 1);
        return;
    }
    line = &t->layout.lines[visual];
    if (line->figure != 0U) {
        paint_figure_row(t, rp, visual, top, height);
        return;
    }
    if (line->code) {
        paint_code_row(t, rp, visual, line, top, height);
        if (oc_tl_span(&t->layout, t->text, visual, t->selection.start,
                t->selection.end, &x0, &x1))
            invert_span(t, rp, row, x0, x1);
        return;
    }
    width = oc_tl_line_width(&t->layout, t->text, visual);
    if (width < (int)area->Width) {
        SetAPen(rp, t->pen_background);
        SetDrMd(rp, JAM1);
        RectFill(rp, left + (WORD)width, top, right, top + height - 1);
    }
    if (line->length != 0U) {
        SetABPenDrMd(rp, line->role == OC_TL_ROLE_OWN
            ? t->pen_user : t->pen_assistant, t->pen_background, JAM2);
        SetSoftStyle(rp, role_soft_style(t, line->role), FSF_BOLD | FSF_ITALIC);
        Move(rp, left, top + (WORD)t->font->tf_Baseline);
        Text(rp, (CONST_STRPTR)(t->text + line->start), (ULONG)line->length);
    }
    if (oc_tl_span(&t->layout, t->text, visual, t->selection.start,
            t->selection.end, &x0, &x1))
        invert_span(t, rp, row, x0, x1);
}

static void paint_rows(oc_transcript_amiga *t, struct RastPort *rp, ULONG from, ULONG to)
{
    ULONG row;
    if (to > t->visible) to = t->visible;
    for (row = from; row < to; row++) paint_row(t, rp, row);
}

/* Every row and the partial strip below the last one. */
static void paint_all(oc_transcript_amiga *t, struct RastPort *rp)
{
    WORD bottom;
    WORD below;
    paint_rows(t, rp, 0UL, t->visible);
    bottom = t->area.Top + t->area.Height - 1;
    below = t->area.Top + (WORD)(t->visible * (ULONG)t->font->tf_YSize);
    if (below <= bottom) {
        SetAPen(rp, t->pen_background);
        SetDrMd(rp, JAM1);
        RectFill(rp, t->area.Left, below, t->area.Left + t->area.Width - 1, bottom);
    }
}

/*
 * The down arrow's box: a square of the row's height (at least 7 pixels,
 * one more across), one pixel inside the right edge of the last full row.
 * 0 when the area is too small for it.
 */
static int arrow_place(const oc_transcript_amiga *t, struct IBox *box)
{
    WORD height;
    WORD size;
    if (t->font == NULL || !t->area_valid || t->visible == 0UL) return 0;
    height = (WORD)t->font->tf_YSize;
    size = height > 13 ? 13 : height;
    if (size < 7 || t->area.Width < size + 4) return 0;
    if ((LONG)t->visible * (LONG)height > (LONG)t->area.Height) return 0;
    box->Width = size + 1;
    box->Height = size;
    box->Left = t->area.Left + t->area.Width - box->Width - 1;
    box->Top = t->area.Top + (WORD)(t->visible - 1UL) * height + (height - size);
    return 1;
}

/*
 * A raised button with a down arrow (stem and head) in the text pen, like
 * the arrows of the system's own scrollers. Opaque, so it can be drawn
 * again over itself or a marking.
 */
static void draw_arrow(oc_transcript_amiga *t, struct RastPort *rp)
{
    struct IBox box;
    WORD right;
    WORD bottom;
    WORD middle;
    WORD head;
    WORD stem_top;
    WORD row;
    if (!arrow_place(t, &box)) {
        t->arrow_drawn = 0;
        return;
    }
    right = box.Left + box.Width - 1;
    bottom = box.Top + box.Height - 1;
    SetDrMd(rp, JAM1);
    SetAPen(rp, t->pen_background);
    RectFill(rp, box.Left, box.Top, right, bottom);
    SetAPen(rp, t->pen_shine);
    Move(rp, box.Left, bottom);
    Draw(rp, box.Left, box.Top);
    Draw(rp, right, box.Top);
    SetAPen(rp, t->pen_shadow);
    Move(rp, right, box.Top + 1);
    Draw(rp, right, bottom);
    Draw(rp, box.Left + 1, bottom);
    /* Inside the bevel: the head's widest row is the box's width less 5. */
    middle = box.Left + box.Width / 2;
    head = (WORD)((box.Width - 5) / 2);
    if (head < 2) head = 2;
    stem_top = box.Top + 2;
    SetAPen(rp, t->pen_text);
    /* The head ends two rows above the bottom edge. */
    for (row = 0; row <= head; row++) {
        WORD y;
        y = bottom - 2 - row;
        if (y < stem_top) break;
        Move(rp, middle - (head - row), y);
        Draw(rp, middle + (head - row), y);
    }
    if (bottom - 2 - head - 1 >= stem_top) {
        RectFill(rp, middle - (box.Width >= 11 ? 1 : 0), stem_top,
            middle, bottom - 2 - head - 1);
    }
    t->arrow_box = box;
    t->arrow_drawn = 1;
}

/* After a paint: the arrow on top, or nothing. */
static void finish_arrow(oc_transcript_amiga *t, struct RastPort *rp)
{
    if (t->arrow_wanted) draw_arrow(t, rp);
    else t->arrow_drawn = 0;
}

static void painted(oc_transcript_amiga *t)
{
    t->drawn_top = t->top;
    t->drawn_valid = 1;
    t->dirty_from = OC_TL_NONE;
}

/*
 * Brings the window up to date with the least drawing (oc_tv_plan): a
 * changed view is moved with ScrollRaster and only the uncovered rows are
 * drawn; changed text redraws only from its first changed visual line. A
 * full repaint remains the fallback (first paint, layer damage, a jump).
 */
static void present(oc_transcript_amiga *t)
{
    struct RastPort *rp;
    rastport_state saved;
    oc_tv_paint_plan plan;
    WORD height;
    if (t->window == NULL) return;
    if (!t->area_valid || t->font == NULL || !layout(t)) {
        t->drawn_valid = 0;
        RefreshGList(t->gadget, t->window, NULL, 1L);
        return;
    }
    update_metrics(t);
    obtain_pens(t);
    rp = t->window->RPort;
    height = (WORD)t->font->tf_YSize;
    begin_paint(t, rp, &saved);
    oc_tv_plan(t->drawn_valid, t->drawn_top, t->top, t->visible, t->dirty_from, &plan);
    if (plan.full) {
        paint_all(t, rp);
    } else {
        int full;
        int had_arrow;
        full = 0;
        had_arrow = t->arrow_drawn;
        if (plan.scroll != 0L) {
            SetBPen(rp, t->pen_background);
            SetDrMd(rp, JAM2);
            ScrollRaster(rp, 0, (WORD)plan.scroll * height,
                t->area.Left, t->area.Top,
                t->area.Left + t->area.Width - 1,
                t->area.Top + (WORD)t->visible * height - 1);
            if (rp->Layer != NULL && (rp->Layer->Flags & LAYERREFRESH) != 0U)
                full = 1;
            else if (plan.head_rows != 0UL)
                paint_rows(t, rp, 0UL, plan.head_rows);
        }
        if (full) {
            paint_all(t, rp);
        } else {
            paint_rows(t, rp, plan.from, t->visible);
            /* The arrow's pixels moved up with the text: repaint the row
             * they went to. Its own row, when not repainted, keeps it (it
             * is drawn over again) unless it is no longer wanted. */
            if (had_arrow) {
                long ghost;
                ghost = (long)t->visible - 1L - plan.scroll;
                if (plan.scroll > 0L && ghost >= 0L && (ULONG)ghost < plan.from)
                    paint_row(t, rp, (ULONG)ghost);
                if (!t->arrow_wanted && plan.scroll == 0L && plan.from > t->visible - 1UL)
                    paint_row(t, rp, t->visible - 1UL);
            }
        }
    }
    finish_arrow(t, rp);
    end_paint(rp, &saved);
    painted(t);
    t->paints++;
}

static ULONG render_hook(struct Hook *hook, APTR object, struct gpRender *message)
{
    oc_transcript_amiga *t;
    struct IBox *area;
    struct RastPort *rp;
    rastport_state saved;
    if (hook == NULL || object == NULL || message == NULL || message->gpr_RPort == NULL)
        return 0UL;
    t = (oc_transcript_amiga *)hook->h_Data;
    area = NULL;
    GetAttr(SPACE_AreaBox, (Object *)object, (ULONG *)&area);
    rp = message->gpr_RPort;
    if (t == NULL || area == NULL || area->Width <= 0 || area->Height <= 0 || rp->Font == NULL)
        return 0UL;
    if (t->owner != NULL && FindTask(NULL) != t->owner) {
        /* Another task (review A-36): the text, the wrap cache (which may
         * reallocate), the pens and the C heap belong to the window's task,
         * which may be replacing the text right now. Nothing of them is
         * touched: the box is cleared with the pen last obtained and the
         * window task repaints it on its next wakeup. */
        ULONG pen;
        ULONG mode;
        pen = GetAPen(rp);
        mode = GetDrMd(rp);
        SetAPen(rp, t->pen_screen != NULL ? t->pen_background : 0UL);
        SetDrMd(rp, JAM1);
        RectFill(rp, area->Left, area->Top, area->Left + area->Width - 1,
            area->Top + area->Height - 1);
        SetAPen(rp, pen);
        SetDrMd(rp, mode);
        t->deferred = 1;
        if (t->wake_signal != 0UL) Signal(t->owner, t->wake_signal);
        return 0UL;
    }
    /* Mouse hit testing must use the exact box and font used for painting.
     * The window RastPort font and the nested layout gadget's coordinates
     * are not guaranteed to match these on a real public screen. */
    t->font = rp->Font;
    t->area = *area;
    t->area_valid = 1;
    t->width = (UWORD)area->Width;
    t->height = (UWORD)area->Height;
    obtain_pens(t);
    begin_paint(t, rp, &saved);
    if (!layout(t)) {
        SetAPen(rp, t->pen_background);
        SetDrMd(rp, JAM1);
        RectFill(rp, area->Left, area->Top, area->Left + area->Width - 1,
            area->Top + area->Height - 1);
        end_paint(rp, &saved);
        t->drawn_valid = 0;
        return 0UL;
    }
    update_metrics(t);
    paint_all(t, rp);
    finish_arrow(t, rp);
    end_paint(rp, &saved);
    painted(t);
    t->paints++;
    return 0UL;
}

/* --- selection ---------------------------------------------------------------- */

/* Toggle only the marked pixels. A full custom-canvas repaint on every
 * mouse move is visibly unusable on a 68020/AGA machine. */
static void invert_range(oc_transcript_amiga *t, size_t start, size_t end)
{
    struct RastPort *rp;
    ULONG row;
    ULONG mode;
    if (start >= end || t->window == NULL || t->window->RPort == NULL ||
            t->font == NULL || !t->area_valid || !t->layout.valid || t->text == NULL)
        return;
    rp = t->window->RPort;
    mode = GetDrMd(rp);
    for (row = 0UL; row < t->visible; row++) {
        int x0;
        int x1;
        if (oc_tl_span(&t->layout, t->text, t->top + row, start, end, &x0, &x1))
            invert_span(t, rp, row, x0, x1);
    }
    SetDrMd(rp, mode);
}

static void set_selection(oc_transcript_amiga *t, size_t start, size_t end)
{
    size_t old_start;
    size_t old_end;
    if (!oc_tv_select(&t->selection, start, end, &old_start, &old_end)) return;
    /* The screen must show the cached view before pixels are toggled. */
    if (!t->drawn_valid || t->drawn_top != t->top || t->dirty_from != OC_TL_NONE) {
        t->drawn_valid = 0;
        present(t);
        return;
    }
    /* Inversion is its own inverse. Shared pixels are toggled twice and
     * therefore stay selected while only the changed ends are repainted. */
    invert_range(t, old_start, old_end);
    invert_range(t, t->selection.start, t->selection.end);
    if (t->arrow_drawn && t->window != NULL && t->window->RPort != NULL) {
        rastport_state saved;
        begin_paint(t, t->window->RPort, &saved);
        draw_arrow(t, t->window->RPort);
        end_paint(t->window->RPort, &saved);
    }
}

static void select_word(oc_transcript_amiga *t, size_t offset)
{
    size_t start;
    size_t end;
    if (t->text == NULL) return;
    if (oc_tv_word_at(t->text, strlen(t->text), offset, &start, &end))
        set_selection(t, start, end);
}

/*
 * A press, drag or release over the transcript, in coordinates relative to
 * its painted area. Dragging past its top or bottom scrolls one line per
 * event so long passages can be marked.
 */
static size_t track_mouse(oc_transcript_amiga *t, int mouse_x, int mouse_y, int pressed,
    int *flags)
{
    unsigned long top;
    unsigned long visual;
    size_t offset;
    size_t start;
    size_t end;
    if (t->window == NULL || t->window->RPort == NULL || t->font == NULL ||
            t->text == NULL || !layout(t))
        return 0U;
    top = t->top;
    if (oc_tv_drag(t->selection.selecting, &mouse_x, mouse_y, (unsigned int)t->height,
            (unsigned int)t->font->tf_YSize, &top, t->total, t->visible, &visual)) {
        t->top = top;
        *flags |= OC_TRANSCRIPT_SCROLLED;
        t->synced = 0;
        /* Move the pixels first; the old marking moves with them. */
        present(t);
    }
    offset = oc_tl_offset_at(&t->layout, t->text, visual, mouse_x);
    if (oc_tv_select_track(&t->selection, offset, pressed, &start, &end))
        set_selection(t, start, end);
    return offset;
}

/* --- interface ---------------------------------------------------------------- */

void oc_transcript_amiga_init(oc_transcript_amiga *transcript,
    oc_transcript_report_fn report, void *user)
{
    oc_tl_init(&transcript->layout);
    transcript->layout_key = -1;
    transcript->floor_total = 0UL;
    transcript->dirty_from = OC_TL_NONE;
    transcript->obtained_user = -1L;
    transcript->obtained_assistant = -1L;
    transcript->report = report;
    transcript->report_user = user;
    transcript->render_hook.h_Entry = (HOOKFUNC)HookEntry;
    transcript->render_hook.h_SubEntry = (HOOKFUNC)render_hook;
    transcript->render_hook.h_Data = transcript;
    transcript->owner = FindTask(NULL);
}

void oc_transcript_amiga_set_figures(oc_transcript_amiga *transcript,
    oc_transcript_figure_fn figure, void *user)
{
    transcript->figure = figure;
    transcript->figure_user = user;
    transcript->drawn_valid = 0;
}

unsigned int oc_transcript_amiga_code_rows(const oc_transcript_amiga *transcript,
    oc_transcript_code_seen *seen, unsigned int capacity, struct TextFont **font)
{
    const oc_transcript_amiga *t;
    unsigned int count;
    ULONG row;
    WORD height;
    t = transcript;
    count = 0U;
    if (font != NULL) *font = t->code_font;
    if (!t->area_valid || t->font == NULL || !t->layout.valid || t->text == NULL) return 0U;
    height = (WORD)t->font->tf_YSize;
    for (row = 0UL; row < t->visible && count < capacity; row++) {
        const oc_tl_line *line;
        ULONG visual;
        visual = t->top + row;
        if (visual >= t->layout.count) break;
        line = &t->layout.lines[visual];
        if (!line->code) continue;
        seen[count].box.Left = (WORD)(t->area.Left + t->layout.code_indent);
        seen[count].box.Top = (WORD)(t->area.Top + (WORD)row * height);
        seen[count].box.Width = (WORD)(oc_tl_line_width(&t->layout, t->text, visual) -
            t->layout.code_indent);
        seen[count].box.Height = height;
        seen[count].start = line->start;
        seen[count].length = line->length;
        count++;
    }
    return count;
}

unsigned int oc_transcript_amiga_figures(const oc_transcript_amiga *transcript,
    oc_transcript_figure_seen *seen, unsigned int capacity)
{
    const oc_transcript_amiga *t;
    unsigned int count;
    ULONG row;
    WORD height;
    t = transcript;
    count = 0U;
    if (!t->area_valid || t->font == NULL || !t->layout.valid || t->text == NULL) return 0U;
    height = (WORD)t->font->tf_YSize;
    for (row = 0UL; row < t->visible && count < capacity; row++) {
        unsigned long id;
        unsigned int picture_height;
        unsigned int index;
        unsigned int i;
        ULONG visual;
        visual = t->top + row;
        if (!oc_tl_figure_row(&t->layout, t->text, visual, &id, &picture_height, &index))
            continue;
        /* The next row of the figure already counted. */
        if (count != 0U && seen[count - 1U].id == id && index != 0U) {
            seen[count - 1U].rows_visible++;
            continue;
        }
        seen[count].id = id;
        seen[count].box.Left = t->area.Left;
        seen[count].box.Top = (WORD)(t->area.Top + ((WORD)row - (WORD)index) * height);
        seen[count].box.Width = 0;
        for (i = 0U; i < OC_TRANSCRIPT_FIGURE_WIDTHS; i++)
            if (t->figure_ids[i] == id) seen[count].box.Width = (WORD)t->figure_widths[i];
        seen[count].box.Height = (WORD)picture_height;
        seen[count].rows = oc_figure_rows(picture_height, (unsigned int)height);
        seen[count].rows_visible = 1U;
        count++;
    }
    return count;
}

/* The pending marker of visual line `line` (seq and picture index), 0
 * when it has none. */
static unsigned long pending_at(const oc_transcript_amiga *t, unsigned long line,
    unsigned int *index)
{
    size_t start;
    size_t end;
    unsigned long seq;
    *index = 0U;
    if (line >= t->layout.count) return 0UL;
    start = (size_t)t->layout.lines[line].start;
    while (start > 0U && t->text[start - 1U] != '\n') start--;
    if (t->text[start] != OC_FIGURE_BEGIN) return 0UL;
    end = start;
    while (t->text[end] != '\0' && t->text[end] != '\n') end++;
    return oc_figure_parse_pending_at(t->text + start, end - start, &seq, index, NULL) ? seq : 0UL;
}

unsigned int oc_transcript_amiga_pending(const oc_transcript_amiga *transcript,
    unsigned long margin, unsigned long *seqs, unsigned int *indexes, unsigned int capacity)
{
    const oc_transcript_amiga *t;
    unsigned long first;
    unsigned long last;
    unsigned long distance;
    unsigned int count;
    t = transcript;
    count = 0U;
    if (!t->area_valid || !t->layout.valid || t->text == NULL || capacity == 0U) return 0U;
    first = t->top;
    last = t->top + t->visible;
    /* In view first, then outward line by line. */
    for (distance = 0UL; distance <= margin + t->visible && count < capacity; distance++) {
        unsigned long candidates[2];
        unsigned int k;
        unsigned int n;
        n = 0U;
        if (distance < t->visible) {
            candidates[n++] = first + distance;
        } else {
            unsigned long out;
            out = distance - t->visible + 1UL;
            if (out > margin) break;
            candidates[n++] = last + out - 1UL;
            if (first >= out) candidates[n++] = first - out;
        }
        for (k = 0U; k < n && count < capacity; k++) {
            unsigned long seq;
            unsigned int index;
            unsigned int i;
            seq = pending_at(t, candidates[k], &index);
            if (seq == 0UL) continue;
            for (i = 0U; i < count && !(seqs[i] == seq && (indexes == NULL || indexes[i] == index));
                 i++)
                ;
            if (i < count) continue;
            if (indexes != NULL) indexes[count] = index;
            seqs[count++] = seq;
        }
    }
    return count;
}

void oc_transcript_amiga_set_appearance(oc_transcript_amiga *transcript,
    const oc_transcript_appearance *appearance)
{
    transcript->appearance = *appearance;
    release_pens(transcript);
}

void oc_transcript_amiga_set_screen(oc_transcript_amiga *transcript, struct Screen *screen)
{
    transcript->screen = screen;
}

void oc_transcript_amiga_set_gadgets(oc_transcript_amiga *transcript,
    struct Gadget *gadget, struct Gadget *scroller)
{
    transcript->gadget = gadget;
    transcript->scroller = scroller;
}

void oc_transcript_amiga_set_window(oc_transcript_amiga *transcript, struct Window *window)
{
    /* Always called by the window's task. The wake bit goes first so the
     * hook never signals a port that is about to close. */
    transcript->wake_signal = 0UL;
    transcript->window = window;
    if (window != NULL) {
        transcript->owner = FindTask(NULL);
        if (window->UserPort != NULL)
            transcript->wake_signal = 1UL << window->UserPort->mp_SigBit;
    }
}

void oc_transcript_amiga_invalidate(oc_transcript_amiga *transcript)
{
    transcript->area_valid = 0;
    transcript->drawn_valid = 0;
    transcript->arrow_drawn = 0;
}

void oc_transcript_amiga_unsync(oc_transcript_amiga *transcript)
{
    transcript->synced = 0;
}

void oc_transcript_amiga_detach(oc_transcript_amiga *transcript)
{
    release_pens(transcript);
    close_code_font(transcript);
    /* Anything the render hook cached belongs to the failed screen. */
    transcript->font = NULL;
    transcript->layout_font = NULL;
    transcript->area_valid = 0;
    transcript->drawn_valid = 0;
    transcript->arrow_drawn = 0;
}

void oc_transcript_amiga_dispose(oc_transcript_amiga *transcript)
{
    release_pens(transcript);
    close_code_font(transcript);
    free(transcript->text);
    transcript->text = NULL;
    oc_tl_free(&transcript->layout);
}

struct Hook *oc_transcript_amiga_hook(oc_transcript_amiga *transcript)
{
    return &transcript->render_hook;
}

void oc_transcript_amiga_set_text(oc_transcript_amiga *transcript, char *contents)
{
    oc_tv_change change;
    oc_tv_change_of(&change, transcript->text, contents);
    oc_transcript_amiga_set_text_with(transcript, contents, &change);
}

void oc_transcript_amiga_set_text_with(oc_transcript_amiga *transcript, char *contents,
    const oc_tv_change *change)
{
    /* Marked rows before the changed text must be repainted too. */
    if (!oc_tv_selection_keep_with(&transcript->selection, change))
        transcript->drawn_valid = 0;
    text_changed(transcript, transcript->text, contents, change);
    free(transcript->text);
    transcript->text = contents;
}

const char *oc_transcript_amiga_text(const oc_transcript_amiga *transcript)
{
    return transcript->text;
}

void oc_transcript_amiga_measure(oc_transcript_amiga *transcript)
{
    if (transcript->font == NULL || transcript->width == 0U || !layout(transcript))
        return;
    update_metrics(transcript);
}

void oc_transcript_amiga_view(const oc_transcript_amiga *transcript,
    ULONG *first, ULONG *total, ULONG *visible)
{
    *first = transcript->top;
    *total = transcript->total;
    *visible = transcript->visible;
    if (*total == 0UL) *total = 1UL;
    if (*visible == 0UL) *visible = 1UL;
}

int oc_transcript_amiga_scroll_to(oc_transcript_amiga *transcript, ULONG first, ULONG *set)
{
    ULONG last_top;
    if (transcript->window == NULL) return 0;
    last_top = oc_tv_last_top(transcript->total, transcript->visible);
    if (first > last_top) first = last_top;
    transcript->top = first;
    *set = first;
    present(transcript);
    oc_transcript_amiga_sync_scroller(transcript);
    return 1;
}

void oc_transcript_amiga_set_floor(oc_transcript_amiga *transcript, ULONG lines)
{
    transcript->floor_total = lines;
    update_metrics(transcript);
}

void oc_transcript_amiga_refresh(oc_transcript_amiga *transcript)
{
    present(transcript);
}

int oc_transcript_amiga_take_deferred(oc_transcript_amiga *transcript)
{
    if (!transcript->deferred) return 0;
    transcript->deferred = 0;
    transcript->drawn_valid = 0;
    transcript->arrow_drawn = 0;
    return 1;
}

void oc_transcript_amiga_sync_scroller(oc_transcript_amiga *transcript)
{
    ULONG first;
    ULONG total;
    ULONG visible;
    if (transcript->window == NULL) return;
    oc_transcript_amiga_view(transcript, &first, &total, &visible);
    /* The view is checked on every tick; only a change redraws the knob. */
    if (transcript->synced && first == transcript->synced_top &&
            total == transcript->synced_total && visible == transcript->synced_visible)
        return;
    transcript->synced = 1;
    transcript->synced_top = first;
    transcript->synced_total = total;
    transcript->synced_visible = visible;
    SetGadgetAttrs(transcript->scroller, transcript->window, NULL,
        SCROLLER_Top, first,
        SCROLLER_Total, total,
        SCROLLER_Visible, visible,
        TAG_END);
}

void oc_transcript_amiga_scroller_moved(oc_transcript_amiga *transcript)
{
    ULONG top;
    if (transcript->window != NULL) {
        top = 0UL;
        GetAttr(SCROLLER_Top, (Object *)transcript->scroller, &top);
        transcript->top = top;
        present(transcript);
    }
    /* The knob moved by itself; resynchronize it. */
    transcript->synced = 0;
}

int oc_transcript_amiga_input(oc_transcript_amiga *transcript,
    const struct IntuiMessage *message)
{
    oc_transcript_amiga *t;
    int flags;
    t = transcript;
    flags = 0;
    if (message->Class == IDCMP_MOUSEBUTTONS && t->window != NULL && t->area_valid) {
        int mouse_x;
        int mouse_y;
        mouse_x = (int)message->MouseX - (int)t->area.Left;
        mouse_y = (int)message->MouseY - (int)t->area.Top;
        if (message->Code == SELECTDOWN && t->arrow_drawn &&
                (int)message->MouseX >= (int)t->arrow_box.Left &&
                (int)message->MouseX < (int)t->arrow_box.Left + (int)t->arrow_box.Width &&
                (int)message->MouseY >= (int)t->arrow_box.Top &&
                (int)message->MouseY < (int)t->arrow_box.Top + (int)t->arrow_box.Height) {
            /* The arrow is a button, not text to mark. */
            t->selection.selecting = 0;
            t->last_click_valid = 0;
            return OC_TRANSCRIPT_ARROW;
        }
        if (message->Code == SELECTDOWN && mouse_x >= 0 && mouse_y >= 0 &&
                mouse_x < (int)t->area.Width && mouse_y < (int)t->area.Height) {
            size_t offset;
            int double_click;
            t->selection.selecting = 0;
            offset = track_mouse(t, mouse_x, mouse_y, 1, &flags);
            double_click = t->last_click_valid &&
                oc_tv_click_near((int)t->last_click_x, (int)t->last_click_y, mouse_x, mouse_y) &&
                DoubleClick(t->last_click_seconds, t->last_click_micros,
                    message->Seconds, message->Micros);
            if (double_click) {
                select_word(t, offset);
                t->selection.selecting = 0;
                t->last_click_valid = 0;
            } else {
                t->last_click_seconds = message->Seconds;
                t->last_click_micros = message->Micros;
                t->last_click_x = (WORD)mouse_x;
                t->last_click_y = (WORD)mouse_y;
                t->last_click_valid = 1;
            }
        } else if (message->Code == SELECTUP && t->selection.selecting) {
            (void)track_mouse(t, mouse_x, mouse_y, 0, &flags);
            if (t->selection.start < t->selection.end)
                t->last_click_valid = 0;
        }
    }
    if (message->Class == IDCMP_MOUSEMOVE && t->selection.selecting && t->area_valid) {
        (void)track_mouse(t, (int)message->MouseX - (int)t->area.Left,
            (int)message->MouseY - (int)t->area.Top, 1, &flags);
    }
    return flags;
}

void oc_transcript_amiga_set_arrow(oc_transcript_amiga *transcript, int wanted)
{
    oc_transcript_amiga *t;
    struct RastPort *rp;
    rastport_state saved;
    t = transcript;
    wanted = wanted != 0;
    if (t->arrow_wanted == wanted) return;
    t->arrow_wanted = wanted;
    /* Drawn at once only over an up-to-date view; else the next paint. */
    if (t->window == NULL || t->window->RPort == NULL || t->font == NULL ||
            !t->area_valid || !t->drawn_valid || t->drawn_top != t->top ||
            t->dirty_from != OC_TL_NONE || !t->layout.valid)
        return;
    rp = t->window->RPort;
    obtain_pens(t);
    begin_paint(t, rp, &saved);
    if (wanted) {
        draw_arrow(t, rp);
    } else if (t->arrow_drawn) {
        paint_row(t, rp, t->visible - 1UL);
        t->arrow_drawn = 0;
    }
    end_paint(rp, &saved);
}

int oc_transcript_amiga_arrow_box(const oc_transcript_amiga *transcript, struct IBox *box)
{
    if (!transcript->arrow_drawn) return 0;
    *box = transcript->arrow_box;
    return 1;
}

const oc_transcript_layout *oc_transcript_amiga_layout(const oc_transcript_amiga *transcript)
{
    return &transcript->layout;
}

int oc_transcript_amiga_marked(const oc_transcript_amiga *transcript,
    const char **text, size_t *length)
{
    size_t start;
    if (!oc_tv_marked(&transcript->selection, transcript->text, &start, length))
        return 0;
    *text = transcript->text + start;
    return 1;
}

int oc_transcript_amiga_box(const oc_transcript_amiga *transcript, struct IBox *box,
    unsigned int *font_height)
{
    if (!transcript->area_valid) return 0;
    *box = transcript->area;
    *font_height = transcript->font != NULL ? (unsigned int)transcript->font->tf_YSize : 0U;
    return 1;
}

unsigned long oc_transcript_amiga_paints(const oc_transcript_amiga *transcript)
{
    return transcript->paints;
}

unsigned long oc_transcript_amiga_lines(const oc_transcript_amiga *transcript)
{
    return transcript->layout.count;
}
