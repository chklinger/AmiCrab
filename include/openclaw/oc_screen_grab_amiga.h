#ifndef OPENCLAW_OC_SCREEN_GRAB_AMIGA_H
#define OPENCLAW_OC_SCREEN_GRAB_AMIGA_H

#include <stddef.h>

#include <graphics/rastport.h>
#include <intuition/screens.h>

#include "openclaw/oc_shot.h"

/*
 * Reads a screen, or a rectangle of it, into a PNG in memory. Shared by
 * the node's screen.snapshot and AmiCrab's screenshots (0.9.27; the code
 * was oc_node_platform_amiga's up to 0.9.26).
 *
 * Planar/AGA and RTG screens up to 8 bits are read as pens with their
 * 24-bit palette; deeper RTG screens are read as RGB through
 * cybergraphics.library and written as a palette image when they use at
 * most 256 colors, else as RGB. Rows go straight into the streaming
 * encoder (oc_png), so the raw picture is never held: besides the PNG the
 * capture needs the encoder state (about 205 KiB), one screen row and, when
 * asked, the preview. The screen is read while it is displayed, row by
 * row; nothing is frozen.
 *
 * Native HAM6/HAM8 screens are read as their displayed RGB (each row from
 * its left edge on), Extra Half-Brite screens as pens with the halved
 * upper 32 colours (B-W17 #40).
 *
 * The program's IntuitionBase and GfxBase must be open. cybergraphics.library
 * is opened by each call for its own duration and never shared through a
 * global (a capture on a worker and a preview drawn by the window may
 * overlap); it may be missing.
 */

/* Screens up to this size are captured 1:1 by default; larger ones are
 * scaled down proportionally. max_width/max_height lower the limit. */
#define OC_SCREEN_GRAB_MAX_WIDTH 1280UL
#define OC_SCREEN_GRAB_MAX_HEIGHT 1024UL
/* PNG bytes; the base64 frame stays far below the Gateway's limits. */
#define OC_SCREEN_GRAB_PNG_LIMIT (2UL * 1024UL * 1024UL)
/* The preview: at most this size, three bytes per pixel (57600 bytes). */
#define OC_SCREEN_GRAB_THUMB_WIDTH 160UL
#define OC_SCREEN_GRAB_THUMB_HEIGHT 120UL
/* The largest frozen copy (request.freeze). */
#define OC_SCREEN_GRAB_FREEZE_MAX (8UL * 1024UL * 1024UL)

/* 1 to stop the capture; polled every few rows. */
typedef int (*oc_screen_grab_cancel)(void *user);

typedef struct oc_screen_grab_request {
    /* A screen the caller owns and keeps open (not locked here), or NULL:
     * then the public screen `name` is locked (NULL or "": the default). */
    struct Screen *screen;
    const char *name;
    /* A rectangle of the screen instead of all of it; it is clipped to the
     * screen, and one entirely outside fails (ERROR_OBJECT_NOT_FOUND). */
    int has_rect;
    oc_shot_rect rect;
    /* 0: OC_SCREEN_GRAB_MAX_WIDTH/HEIGHT; larger values are bounded by them. */
    unsigned long max_width;
    unsigned long max_height;
    /* Also keep a small RGB copy for a preview. */
    int want_thumb;
    /* Diagnostics: 1 reads native screens through ReadPixelLine8 too. */
    int use_readpixel;
    oc_screen_grab_cancel cancelled;
    void *cancel_user;
    /*
     * Freeze: copy what is captured into an off-screen bitmap of the
     * screen's format with one blit before anything is encoded, and read
     * from the copy. The picture then shows one moment, and from the call
     * of `frozen` on the screen may change (a notice may be shown) without
     * reaching the picture. The copy costs the captured area once more
     * (at most OC_SCREEN_GRAB_FREEZE_MAX bytes, else and without memory
     * the screen is read while displayed, as without freeze, and `frozen`
     * is not called).
     */
    int freeze;
    void (*frozen)(void *user);
    void *frozen_user;
    /* The largest copy in bytes (0: OC_SCREEN_GRAB_FREEZE_MAX). */
    unsigned long freeze_limit;
    /* Called instead of `frozen` (same user) when freeze was asked for and
     * the screen is read while displayed after all, before the first row
     * is read: the last moment to take things off the screen. */
    void (*live)(void *user);
} oc_screen_grab_request;

/* One captured picture, PNG encoded. */
typedef struct oc_screen_grab {
    unsigned char *png;        /* AllocVec'd; oc_screen_grab_free */
    size_t png_length;
    size_t png_capacity;
    unsigned long width;       /* image */
    unsigned long height;
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned int screen_depth;
    unsigned int bit_depth;    /* PNG bits per sample */
    unsigned int color_type;   /* 3 palette, 2 RGB */
    int rtg;                   /* read through cybergraphics.library */
    int planar_direct;         /* bitplanes converted directly */
    unsigned long colors;      /* palette entries used */
    unsigned long ticks;       /* capture + encode time, 1/50 s */
    unsigned long encoder_bytes;
    unsigned long repeated_rows;
    int frozen;                /* read from a frozen copy (request.freeze) */
    /* The preview (want_thumb): thumb_width x thumb_height RGB triples,
     * AllocVec'd; NULL when not asked for or when memory was short (the
     * capture itself does not fail for it). */
    unsigned char *thumb;
    unsigned long thumb_width;
    unsigned long thumb_height;
} oc_screen_grab;

/*
 * Returns 0 or an AmigaDOS error code: ERROR_NO_FREE_STORE (103, also a
 * PNG above OC_SCREEN_GRAB_PNG_LIMIT), ERROR_OBJECT_NOT_FOUND (205, no such
 * screen or nothing of the rectangle on it), ERROR_OBJECT_WRONG_TYPE (212,
 * a screen that cannot be read), ERROR_BREAK (304, cancelled). On failure
 * nothing is left allocated.
 */
int oc_screen_grab_amiga(const oc_screen_grab_request *request, oc_screen_grab *grab);

/* Frees the PNG and the preview; the fields stay readable. */
void oc_screen_grab_free(oc_screen_grab *grab);
/* Gives the PNG to the caller (FreeVec), who owns it from then on. */
unsigned char *oc_screen_grab_take_png(oc_screen_grab *grab, size_t *length);

/*
 * Draws width x height RGB triples at left/top of a RastPort on `screen`:
 * true colors through cybergraphics.library on a deep RTG screen, else
 * each pixel in the closest pen the screen's palette already has (no pen
 * is allocated or changed). 0 when it could not be drawn (no memory).
 */
int oc_screen_grab_draw_rgb(struct RastPort *port, struct Screen *screen,
    long left, long top, unsigned long width, unsigned long height,
    const unsigned char *rgb);

#endif
