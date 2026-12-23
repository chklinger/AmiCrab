#ifndef OPENCLAW_OC_NODE_PLATFORM_AMIGA_H
#define OPENCLAW_OC_NODE_PLATFORM_AMIGA_H

#include "openclaw/oc_node_invoke.h"

/* Native screens up to this size are captured 1:1 by default; larger ones
 * are scaled down proportionally. maxWidth/maxHeight lower the limit. */
#define OC_SNAPSHOT_DEFAULT_MAX_WIDTH 1280UL
#define OC_SNAPSHOT_DEFAULT_MAX_HEIGHT 1024UL
/* PNG bytes; the base64 frame stays far below the Gateway's 25 MiB limit. */
#define OC_SNAPSHOT_PNG_LIMIT (2UL * 1024UL * 1024UL)

typedef struct oc_node_platform_amiga {
    oc_ni_platform callbacks;
    /* Absolute install drawer (app.update target); empty = no updates. */
    char install_dir[256];
    /* Reported in device.info; the policy itself lives in the dispatcher. */
    int trusted;
    unsigned long run_counter;
    unsigned long snapshot_counter;
    /* Diagnostics: 1 reads native screens through ReadPixelLine8 too. */
    int snapshot_use_readpixel;
} oc_node_platform_amiga;

/* One captured screen, PNG encoded. */
typedef struct oc_node_snapshot {
    unsigned char *png;        /* AllocVec'd; oc_node_snapshot_free */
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
} oc_node_snapshot;

void oc_node_platform_amiga_init(oc_node_platform_amiga *platform);

/*
 * Captures the default public screen. Returns 0 or an AmigaDOS error code
 * (103 no memory, 205 no screen, 121 library missing). Planar/AGA and RTG
 * screens up to 8 bits are read as pens with their 24-bit palette; deeper
 * RTG screens are read as RGB through cybergraphics.library and written as
 * a palette image when they use at most 256 colors, else as RGB.
 */
int oc_node_platform_amiga_snapshot(
    oc_node_platform_amiga *platform,
    unsigned long max_width,
    unsigned long max_height,
    oc_node_snapshot *snapshot);

void oc_node_snapshot_free(oc_node_snapshot *snapshot);

#endif
