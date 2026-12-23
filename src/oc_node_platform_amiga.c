#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
/* The vbcc target ships the inline prototypes only. */
#define CLIB_CYBERGRAPHICS_PROTOS_H 1
#include <proto/cybergraphics.h>
#include <exec/memory.h>
#include <utility/tagitem.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_node_platform_amiga.h"
#include "openclaw/oc_png.h"
#include "openclaw/oc_update_amiga.h"
#include "openclaw/oc_version.h"

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;

static int write_text(char *out, size_t cap, size_t *len, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= cap) return ERROR_NO_FREE_STORE;
    memcpy(out, text, length + 1U);
    *len = length;
    return 0;
}

static int amiga_device_info(void *user, char *out, size_t cap, size_t *len)
{
    oc_node_platform_amiga *platform;
    oc_buffer buffer;
    platform = (oc_node_platform_amiga *)user;
    oc_buffer_init(&buffer, out, cap);
    oc_buffer_append_text(&buffer, "{\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"cpu\":\"m68k\","
        "\"version\":\"" OC_APP_VERSION "\",\"execMode\":");
    oc_buffer_append_text(&buffer, platform->trusted ? "\"trusted\"" : "\"safe\"");
    oc_buffer_append_text(&buffer, ",\"installDir\":");
    oc_buffer_append_json_string(&buffer, platform->install_dir);
    oc_buffer_append_char(&buffer, '}');
    if (!oc_buffer_finish(&buffer)) return ERROR_NO_FREE_STORE;
    *len = buffer.length;
    return 0;
}

static int amiga_device_status(void *user, char *out, size_t cap, size_t *len)
{
    (void)user;
    return write_text(out, cap, len, "{\"ready\":true}");
}

static int amiga_list_dir(void *user, const char *path, char *out, size_t cap, size_t *len)
{
    BPTR lock;
    struct FileInfoBlock *fib;
    oc_buffer buffer;
    int first;
    int error;
    (void)user;
    lock = Lock((STRPTR)path, ACCESS_READ);
    if (lock == 0) return (int)IoErr();
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib == NULL) {
        UnLock(lock);
        return ERROR_NO_FREE_STORE;
    }
    if (!Examine(lock, fib) || fib->fib_DirEntryType <= 0) {
        error = (int)IoErr();
        FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
        return error != 0 ? error : ERROR_OBJECT_WRONG_TYPE;
    }
    oc_buffer_init(&buffer, out, cap);
    oc_buffer_append_char(&buffer, '[');
    first = 1;
    while (ExNext(lock, fib)) {
        if (!first) oc_buffer_append_char(&buffer, ',');
        oc_buffer_append_json_string(&buffer, fib->fib_FileName);
        first = 0;
    }
    error = (int)IoErr();
    oc_buffer_append_char(&buffer, ']');
    FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
    if (error != ERROR_NO_MORE_ENTRIES || !oc_buffer_finish(&buffer))
        return error != ERROR_NO_MORE_ENTRIES ? error : ERROR_NO_FREE_STORE;
    *len = buffer.length;
    return 0;
}

static int amiga_read_file(void *user, const char *path, char *out, size_t cap, size_t *len)
{
    BPTR file;
    LONG got;
    (void)user;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return (int)IoErr();
    /* A file larger than the buffer returns its prefix; the core marks the
     * result truncated because it exceeds the output cap. */
    got = Read(file, out, (LONG)(cap - 1U));
    if (got < 0L) {
        int error;
        error = (int)IoErr();
        Close(file);
        return error;
    }
    Close(file);
    out[(size_t)got] = '\0';
    *len = (size_t)got;
    return 0;
}

static int amiga_write_file(void *user, const char *path, const char *data, size_t length, int overwrite)
{
    BPTR existing;
    BPTR file;
    LONG written;
    (void)user;
    existing = Lock((STRPTR)path, ACCESS_READ);
    if (existing != 0) {
        UnLock(existing);
        if (!overwrite) return ERROR_OBJECT_EXISTS;
    }
    file = Open((STRPTR)path, MODE_NEWFILE);
    if (file == 0) return (int)IoErr();
    written = Write(file, (APTR)data, (LONG)length);
    if (written != (LONG)length) {
        int error;
        error = (int)IoErr();
        Close(file);
        return error != 0 ? error : ERROR_DISK_FULL;
    }
    if (!Close(file)) return (int)IoErr();
    return 0;
}

/* Chunked upload: append at `offset`, which must be the current size. */
static int amiga_append_file(void *user, const char *path, const char *data, size_t length,
    unsigned long offset, unsigned long *new_size)
{
    BPTR file;
    LONG end;
    LONG written;
    int error;
    (void)user;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return (int)IoErr();
    if (Seek(file, 0L, OFFSET_END) < 0L || (end = Seek(file, 0L, OFFSET_CURRENT)) < 0L) {
        error = (int)IoErr();
        Close(file);
        return error != 0 ? error : ERROR_SEEK_ERROR;
    }
    if ((unsigned long)end != offset) {
        Close(file);
        return ERROR_SEEK_ERROR;
    }
    written = Write(file, (APTR)data, (LONG)length);
    error = written == (LONG)length ? 0 : (int)IoErr();
    if (!Close(file) && error == 0) error = (int)IoErr();
    if (error == 0 && written != (LONG)length) error = ERROR_DISK_FULL;
    if (error != 0) return error;
    *new_size = offset + (unsigned long)length;
    return 0;
}

static int amiga_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    (void)user;
    return oc_update_amiga_hash(path, hex, size);
}

static int amiga_app_update(void *user, const oc_update_manifest *manifest, char *detail, size_t cap,
    int *error_code)
{
    oc_node_platform_amiga *platform;
    oc_update_ops ops;
    platform = (oc_node_platform_amiga *)user;
    oc_update_amiga_ops(&ops);
    return (int)oc_update_apply(&ops, platform->install_dir, manifest, detail, cap, error_code);
}

static int amiga_mkdir(void *user, const char *path)
{
    BPTR lock;
    (void)user;
    lock = CreateDir((STRPTR)path);
    if (lock == 0) return (int)IoErr();
    UnLock(lock);
    return 0;
}

static int amiga_rename(void *user, const char *from_path, const char *to_path)
{
    (void)user;
    return Rename((STRPTR)from_path, (STRPTR)to_path) ? 0 : (int)IoErr();
}

static int amiga_delete(void *user, const char *path)
{
    (void)user;
    return DeleteFile((STRPTR)path) ? 0 : (int)IoErr();
}

static int amiga_which(void *user, const char *name, char *out, size_t cap, size_t *len)
{
    char candidate[OC_NI_PATH_MAX];
    BPTR lock;
    size_t name_length;
    (void)user;
    name_length = strlen(name);
    if (name_length + 3U >= sizeof(candidate)) return ERROR_LINE_TOO_LONG;
    strcpy(candidate, "C:");
    strcat(candidate, name);
    lock = Lock((STRPTR)candidate, ACCESS_READ);
    if (lock == 0) return (int)IoErr();
    UnLock(lock);
    return write_text(out, cap, len, candidate);
}

/*
 * Runs one command line through the user shell with NIL: input and output
 * captured in a T: file. The handles are opened here (SYS_InName and
 * SYS_OutName exist only from dos.library V47) and closed after the
 * synchronous run; the shell does not close caller-owned streams.
 */
static int amiga_run(void *user, const char *command_line, char *out, size_t cap, size_t *len, long *exit_code)
{
    oc_node_platform_amiga *platform;
    char path[64];
    BPTR input;
    BPTR output;
    BPTR readback;
    LONG result;
    LONG got;
    int error;
    struct TagItem tags[4];
    oc_buffer path_buffer;
    platform = (oc_node_platform_amiga *)user;
    platform->run_counter++;
    oc_buffer_init(&path_buffer, path, sizeof(path));
    oc_buffer_append_text(&path_buffer, "T:OpenClaw-Run-");
    oc_buffer_append_ulong(&path_buffer, platform->run_counter);
    oc_buffer_append_text(&path_buffer, ".out");
    if (!oc_buffer_finish(&path_buffer)) return ERROR_LINE_TOO_LONG;
    input = Open((STRPTR)"NIL:", MODE_OLDFILE);
    if (input == 0) return (int)IoErr();
    output = Open((STRPTR)path, MODE_NEWFILE);
    if (output == 0) {
        error = (int)IoErr();
        Close(input);
        return error;
    }
    tags[0].ti_Tag = SYS_Input;
    tags[0].ti_Data = (ULONG)input;
    tags[1].ti_Tag = SYS_Output;
    tags[1].ti_Data = (ULONG)output;
    tags[2].ti_Tag = SYS_Asynch;
    tags[2].ti_Data = FALSE;
    tags[3].ti_Tag = TAG_DONE;
    tags[3].ti_Data = 0UL;
    result = SystemTagList((STRPTR)command_line, tags);
    error = result == -1L ? (int)IoErr() : 0;
    Close(output);
    Close(input);
    if (result == -1L) {
        (void)DeleteFile((STRPTR)path);
        return error != 0 ? error : ERROR_OBJECT_NOT_FOUND;
    }
    readback = Open((STRPTR)path, MODE_OLDFILE);
    if (readback == 0) return (int)IoErr();
    got = Read(readback, out, (LONG)(cap - 1U));
    error = got < 0L ? (int)IoErr() : 0;
    Close(readback);
    (void)DeleteFile((STRPTR)path);
    if (got < 0L) return error;
    out[(size_t)got] = '\0';
    *len = (size_t)got;
    *exit_code = (long)result;
    return 0;
}

/* AmigaDOS Fault() text for an IoErr code, e.g. "object not found". */
static void amiga_describe_error(void *user, int code, char *out, size_t cap)
{
    (void)user;
    out[0] = '\0';
    if (cap < 2U) return;
    if (!Fault((LONG)code, NULL, (STRPTR)out, (LONG)cap)) out[0] = '\0';
    out[cap - 1U] = '\0';
}

void oc_node_platform_amiga_init(oc_node_platform_amiga *platform)
{
    if (platform == NULL) return;
    memset(platform, 0, sizeof(*platform));
    platform->callbacks.user = platform;
    platform->callbacks.device_info = amiga_device_info;
    platform->callbacks.device_status = amiga_device_status;
    platform->callbacks.fs_list_dir = amiga_list_dir;
    platform->callbacks.fs_read_file = amiga_read_file;
    platform->callbacks.fs_write_file = amiga_write_file;
    platform->callbacks.fs_mkdir = amiga_mkdir;
    platform->callbacks.fs_rename = amiga_rename;
    platform->callbacks.fs_delete = amiga_delete;
    platform->callbacks.system_which = amiga_which;
    platform->callbacks.system_run = amiga_run;
    /* screen.snapshot is served by oc_node_platform_amiga_snapshot, which
     * can produce more than the dispatcher's fixed output buffer. */
    platform->callbacks.screen_snapshot = NULL;
    platform->callbacks.describe_error = amiga_describe_error;
    platform->callbacks.fs_append_file = amiga_append_file;
    platform->callbacks.fs_hash = amiga_hash;
    platform->callbacks.app_update = amiga_app_update;
}

/* ------------------------------------------------------------ snapshot */

/*
 * cybergraphics.library values as used by the RTG canvas proven on
 * Picasso96 and CyberGraphX hardware (the vbcc target has the prototypes
 * but no cybergraphx/cybergraphics.h).
 */
#define OC_RECTFMT_RGB 0UL
#define OC_CYBRMATTR_DEPTH 0x80000007UL

struct Library *CyberGfxBase = NULL;

#define OC_SNAPSHOT_COLOR_SLOTS 1024U

typedef struct oc_snapshot_colors {
    ULONG key[OC_SNAPSHOT_COLOR_SLOTS];   /* 0 = empty, else 0x01RRGGBB */
    UBYTE index[OC_SNAPSHOT_COLOR_SLOTS];
    unsigned char palette[768];
    unsigned int count;
    int overflow;
} oc_snapshot_colors;

/* Index of an RGB color; adds it while there is room. -1 when full. */
static int snapshot_color(oc_snapshot_colors *colors, ULONG rgb, int add)
{
    ULONG key;
    unsigned int slot;
    key = rgb | 0x01000000UL;
    slot = (unsigned int)((rgb ^ (rgb >> 7) ^ (rgb >> 15)) & (OC_SNAPSHOT_COLOR_SLOTS - 1U));
    while (colors->key[slot] != 0UL) {
        if (colors->key[slot] == key) return (int)colors->index[slot];
        slot = (slot + 1U) & (OC_SNAPSHOT_COLOR_SLOTS - 1U);
    }
    if (!add || colors->count >= 256U) return -1;
    colors->key[slot] = key;
    colors->index[slot] = (UBYTE)colors->count;
    colors->palette[colors->count * 3U] = (unsigned char)((rgb >> 16) & 255UL);
    colors->palette[colors->count * 3U + 1U] = (unsigned char)((rgb >> 8) & 255UL);
    colors->palette[colors->count * 3U + 2U] = (unsigned char)(rgb & 255UL);
    return (int)colors->count++;
}

/* Grows the PNG buffer by doubling; refuses beyond OC_SNAPSHOT_PNG_LIMIT. */
static int snapshot_sink(void *user, const unsigned char *data, size_t length)
{
    oc_node_snapshot *snapshot;
    snapshot = (oc_node_snapshot *)user;
    if (snapshot->png_length + length > snapshot->png_capacity) {
        size_t capacity;
        unsigned char *grown;
        capacity = snapshot->png_capacity != 0U ? snapshot->png_capacity : 32768U;
        while (capacity < snapshot->png_length + length) capacity *= 2U;
        if (capacity > OC_SNAPSHOT_PNG_LIMIT) capacity = OC_SNAPSHOT_PNG_LIMIT;
        if (capacity < snapshot->png_length + length) return 0;
        grown = (unsigned char *)AllocVec((ULONG)capacity, MEMF_ANY);
        if (grown == NULL) return 0;
        if (snapshot->png != NULL) {
            CopyMem(snapshot->png, grown, (ULONG)snapshot->png_length);
            FreeVec(snapshot->png);
        }
        snapshot->png = grown;
        snapshot->png_capacity = capacity;
    }
    CopyMem((APTR)data, snapshot->png + snapshot->png_length, (ULONG)length);
    snapshot->png_length += length;
    return 1;
}

static unsigned long snapshot_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 4320000UL + (unsigned long)stamp.ds_Minute * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

/*
 * Pens from standard planar bitmaps: one table lookup per plane byte gives
 * the plane's bit for 8 pixels, spread over 8 pen bytes (two longs).
 * ReadPixelLine8 costs several milliseconds per row on a 68020.
 */
static ULONG snapshot_spread_high[256];
static ULONG snapshot_spread_low[256];
static int snapshot_spread_ready = 0;

static void snapshot_spread_init(void)
{
    unsigned int value;
    unsigned int k;
    if (snapshot_spread_ready) return;
    for (value = 0U; value < 256U; value++) {
        ULONG high;
        ULONG low;
        high = 0UL;
        low = 0UL;
        for (k = 0U; k < 4U; k++) {
            if (value & (0x80U >> k)) high |= 1UL << (24U - 8U * k);
            if (value & (0x08U >> k)) low |= 1UL << (24U - 8U * k);
        }
        snapshot_spread_high[value] = high;
        snapshot_spread_low[value] = low;
    }
    snapshot_spread_ready = 1;
}

static void snapshot_planar_row(const struct BitMap *bitmap, unsigned int depth, unsigned long y,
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
            high |= snapshot_spread_high[value] << plane;
            low |= snapshot_spread_low[value] << plane;
        }
        out = pens + column * 8UL;
        out[0] = (unsigned char)(high >> 24); out[1] = (unsigned char)(high >> 16);
        out[2] = (unsigned char)(high >> 8); out[3] = (unsigned char)high;
        out[4] = (unsigned char)(low >> 24); out[5] = (unsigned char)(low >> 16);
        out[6] = (unsigned char)(low >> 8); out[7] = (unsigned char)low;
    }
}

static unsigned int snapshot_bit_depth(unsigned long colors)
{
    if (colors <= 2UL) return 1U;
    if (colors <= 4UL) return 2U;
    if (colors <= 16UL) return 4U;
    return 8U;
}

void oc_node_snapshot_free(oc_node_snapshot *snapshot)
{
    if (snapshot == NULL) return;
    if (snapshot->png != NULL) FreeVec(snapshot->png);
    snapshot->png = NULL;
    snapshot->png_length = 0U;
    snapshot->png_capacity = 0U;
}

/* Output size: native when it fits the limits, else proportionally smaller. */
static void snapshot_size(unsigned long screen_width, unsigned long screen_height,
    unsigned long max_width, unsigned long max_height, unsigned long *width, unsigned long *height)
{
    if (max_width == 0UL || max_width > OC_SNAPSHOT_DEFAULT_MAX_WIDTH) max_width = OC_SNAPSHOT_DEFAULT_MAX_WIDTH;
    if (max_height == 0UL || max_height > OC_SNAPSHOT_DEFAULT_MAX_HEIGHT) max_height = OC_SNAPSHOT_DEFAULT_MAX_HEIGHT;
    *width = screen_width;
    *height = screen_height;
    if (*width > max_width) {
        *height = *height * max_width / *width;
        *width = max_width;
    }
    if (*height > max_height) {
        *width = *width * max_height / *height;
        *height = max_height;
    }
    if (*width == 0UL) *width = 1UL;
    if (*height == 0UL) *height = 1UL;
}

int oc_node_platform_amiga_snapshot(
    oc_node_platform_amiga *platform,
    unsigned long max_width,
    unsigned long max_height,
    oc_node_snapshot *snapshot)
{
    struct Screen *screen;
    struct RastPort source;
    struct RastPort temporary;
    struct BitMap *line_bitmap;
    oc_png_encoder *encoder;
    oc_snapshot_colors *colors;
    unsigned char *line;      /* one full screen row: pens or RGB */
    unsigned char *pens;      /* one output row of pens */
    unsigned char *packed;    /* one PNG row */
    ULONG *table;
    ULONG *source_x;          /* output x -> screen x when scaling */
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned long width;
    unsigned long height;
    unsigned long x;
    unsigned long y;
    unsigned long start;
    unsigned int depth;
    int rgb_source;
    int error;
    struct IntuitionBase *caller_intuition;
    struct GfxBase *caller_graphics;
    struct Library *caller_cyber;
    if (platform == NULL || snapshot == NULL) return ERROR_REQUIRED_ARG_MISSING;
    memset(snapshot, 0, sizeof(*snapshot));
    /* A caller may hold the same globals open; they are restored below. */
    caller_intuition = IntuitionBase;
    caller_graphics = GfxBase;
    caller_cyber = CyberGfxBase;
    start = snapshot_ticks();
    error = 0;
    screen = NULL;
    line_bitmap = NULL;
    encoder = NULL;
    colors = NULL;
    line = NULL;
    pens = NULL;
    packed = NULL;
    table = NULL;
    source_x = NULL;
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39UL);
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39UL);
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40UL);
    if (IntuitionBase == NULL || GfxBase == NULL) {
        error = ERROR_INVALID_RESIDENT_LIBRARY;
        goto done;
    }
    screen = LockPubScreen(NULL);
    if (screen == NULL) {
        error = ERROR_OBJECT_NOT_FOUND;
        goto done;
    }
    screen_width = (unsigned long)screen->Width;
    screen_height = (unsigned long)screen->Height;
    depth = (unsigned int)GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
    rgb_source = 0;
    if (CyberGfxBase != NULL && IsCyberModeID((ULONG)GetVPModeID(&screen->ViewPort))) {
        ULONG cyber_depth;
        snapshot->rtg = 1;
        cyber_depth = GetCyberMapAttr(screen->RastPort.BitMap, OC_CYBRMATTR_DEPTH);
        if (cyber_depth > 8UL) {
            depth = (unsigned int)cyber_depth;
            rgb_source = 1;
        }
    }
    if (screen_width == 0UL || screen_height == 0UL || depth == 0U || (!rgb_source && depth > 8U)) {
        error = ERROR_OBJECT_WRONG_TYPE;
        goto done;
    }
    snapshot->screen_width = screen_width;
    snapshot->screen_height = screen_height;
    snapshot->screen_depth = depth;
    snapshot_size(screen_width, screen_height, max_width, max_height, &width, &height);
    snapshot->width = width;
    snapshot->height = height;

    /* The screen's RastPort is read through a private copy without layer. */
    source = screen->RastPort;
    source.Layer = NULL;
    encoder = (oc_png_encoder *)AllocVec(sizeof(oc_png_encoder), MEMF_ANY);
    line = (unsigned char *)AllocVec((ULONG)(((screen_width + 15UL) & ~15UL) * 3UL), MEMF_ANY);
    pens = (unsigned char *)AllocVec((ULONG)(width * 3UL), MEMF_ANY);
    packed = (unsigned char *)AllocVec((ULONG)(width * 3UL + 8UL), MEMF_ANY);
    if (width != screen_width) source_x = (ULONG *)AllocVec((ULONG)(width * sizeof(ULONG)), MEMF_ANY);
    if (encoder == NULL || line == NULL || pens == NULL || packed == NULL ||
        (width != screen_width && source_x == NULL)) {
        error = ERROR_NO_FREE_STORE;
        goto done;
    }
    /* Divisions once per column, not per pixel. */
    if (source_x != NULL)
        for (x = 0UL; x < width; x++) source_x[x] = (ULONG)(x * screen_width / width);
    if (!rgb_source) {
        unsigned long count;
        unsigned long pen;
        unsigned char palette[768];
        count = 1UL << depth;
        table = (ULONG *)AllocVec(256UL * 3UL * sizeof(ULONG), MEMF_ANY | MEMF_CLEAR);
        line_bitmap = AllocBitMap((ULONG)((screen_width + 15UL) & ~15UL), 1UL, (ULONG)depth, BMF_CLEAR, NULL);
        if (table == NULL || line_bitmap == NULL) {
            error = ERROR_NO_FREE_STORE;
            goto done;
        }
        GetRGB32(screen->ViewPort.ColorMap, 0UL,
            (ULONG)(screen->ViewPort.ColorMap->Count < count ? screen->ViewPort.ColorMap->Count : count), table);
        for (pen = 0UL; pen < count; pen++) {
            palette[pen * 3UL] = (unsigned char)(table[pen * 3UL] >> 24);
            palette[pen * 3UL + 1UL] = (unsigned char)(table[pen * 3UL + 1UL] >> 24);
            palette[pen * 3UL + 2UL] = (unsigned char)(table[pen * 3UL + 2UL] >> 24);
        }
        temporary = source;
        temporary.BitMap = line_bitmap;
        snapshot->planar_direct = !snapshot->rtg && !platform->snapshot_use_readpixel &&
            (GetBitMapAttr(screen->RastPort.BitMap, BMA_FLAGS) & BMF_STANDARD) != 0UL &&
            (unsigned long)screen->RastPort.BitMap->BytesPerRow * 8UL >= screen_width;
        if (snapshot->planar_direct) snapshot_spread_init();
        snapshot->color_type = 3U;
        snapshot->bit_depth = snapshot_bit_depth(count);
        snapshot->colors = count;
        if (oc_png_begin(encoder, width, height, snapshot->bit_depth, 3U, palette, (unsigned int)count,
                snapshot_sink, snapshot) != OC_PNG_OK) {
            error = ERROR_NO_FREE_STORE;
            goto done;
        }
        for (y = 0UL; y < height; y++) {
            if (snapshot->planar_direct)
                snapshot_planar_row(screen->RastPort.BitMap, depth, y * screen_height / height,
                    (screen_width + 7UL) / 8UL, line);
            else
                (void)ReadPixelLine8(&source, 0, (UWORD)(y * screen_height / height), (ULONG)screen_width,
                    line, &temporary);
            if (source_x != NULL) {
                for (x = 0UL; x < width; x++) pens[x] = line[source_x[x]];
                oc_png_pack_row(pens, width, snapshot->bit_depth, packed);
            } else oc_png_pack_row(line, width, snapshot->bit_depth, packed);
            if (oc_png_row(encoder, packed) != OC_PNG_OK) {
                error = ERROR_NO_FREE_STORE;
                goto done;
            }
        }
    } else {
        int palette_mode;
        colors = (oc_snapshot_colors *)AllocVec(sizeof(oc_snapshot_colors), MEMF_ANY | MEMF_CLEAR);
        if (colors == NULL) {
            error = ERROR_NO_FREE_STORE;
            goto done;
        }
        /* Pass 1: a desktop rarely has more than 256 colors; a palette PNG
         * is a third of the data to compress on a 68030. */
        palette_mode = 1;
        for (y = 0UL; y < height && palette_mode; y++) {
            (void)ReadPixelArray(line, 0, 0, (UWORD)(screen_width * 3UL), &source, 0,
                (UWORD)(y * screen_height / height), (UWORD)screen_width, 1, OC_RECTFMT_RGB);
            for (x = 0UL; x < width; x++) {
                const unsigned char *p;
                p = line + (source_x != NULL ? source_x[x] : x) * 3UL;
                if (snapshot_color(colors, ((ULONG)p[0] << 16) | ((ULONG)p[1] << 8) | p[2], 1) < 0) {
                    palette_mode = 0;
                    break;
                }
            }
        }
        snapshot->color_type = palette_mode ? 3U : 2U;
        snapshot->bit_depth = palette_mode ? snapshot_bit_depth(colors->count) : 8U;
        snapshot->colors = palette_mode ? colors->count : 0UL;
        if (oc_png_begin(encoder, width, height, snapshot->bit_depth, snapshot->color_type,
                colors->palette, palette_mode ? colors->count : 0U, snapshot_sink, snapshot) != OC_PNG_OK) {
            error = ERROR_NO_FREE_STORE;
            goto done;
        }
        for (y = 0UL; y < height; y++) {
            (void)ReadPixelArray(line, 0, 0, (UWORD)(screen_width * 3UL), &source, 0,
                (UWORD)(y * screen_height / height), (UWORD)screen_width, 1, OC_RECTFMT_RGB);
            for (x = 0UL; x < width; x++) {
                const unsigned char *p;
                p = line + (source_x != NULL ? source_x[x] : x) * 3UL;
                if (palette_mode) {
                    int index;
                    /* A color drawn between both passes maps to pen 0. */
                    index = snapshot_color(colors, ((ULONG)p[0] << 16) | ((ULONG)p[1] << 8) | p[2], 0);
                    pens[x] = (unsigned char)(index < 0 ? 0 : index);
                } else {
                    packed[x * 3UL] = p[0];
                    packed[x * 3UL + 1UL] = p[1];
                    packed[x * 3UL + 2UL] = p[2];
                }
            }
            if (palette_mode) oc_png_pack_row(pens, width, snapshot->bit_depth, packed);
            if (oc_png_row(encoder, packed) != OC_PNG_OK) {
                error = ERROR_NO_FREE_STORE;
                goto done;
            }
        }
    }
    if (oc_png_end(encoder) != OC_PNG_OK) error = ERROR_NO_FREE_STORE;
    else {
        snapshot->encoder_bytes = encoder->raw_bytes;
        snapshot->repeated_rows = encoder->repeated_rows;
    }

done:
    if (screen != NULL) UnlockPubScreen(NULL, screen);
    if (line_bitmap != NULL) {
        WaitBlit();
        FreeBitMap(line_bitmap);
    }
    if (table != NULL) FreeVec(table);
    if (source_x != NULL) FreeVec(source_x);
    if (colors != NULL) FreeVec(colors);
    if (packed != NULL) FreeVec(packed);
    if (pens != NULL) FreeVec(pens);
    if (line != NULL) FreeVec(line);
    if (encoder != NULL) FreeVec(encoder);
    if (CyberGfxBase != NULL) CloseLibrary(CyberGfxBase);
    if (GfxBase != NULL) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase != NULL) CloseLibrary((struct Library *)IntuitionBase);
    CyberGfxBase = caller_cyber;
    GfxBase = caller_graphics;
    IntuitionBase = caller_intuition;
    if (error != 0) oc_node_snapshot_free(snapshot);
    else platform->snapshot_counter++;
    snapshot->ticks = snapshot_ticks() - start;
    return error;
}
