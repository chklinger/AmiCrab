#ifndef OPENCLAW_OC_TRANSCRIPT_STYLE_H
#define OPENCLAW_OC_TRANSCRIPT_STYLE_H

/* Values intentionally match texteditor.gadget's TBSTYLE_* definitions. */
#define OC_TRANSCRIPT_STYLE_BOLD 0x0002UL
#define OC_TRANSCRIPT_STYLE_ITALIC 0x0004UL
#define OC_TRANSCRIPT_STYLE_SETCOLOR 0x0008UL
#define OC_TRANSCRIPT_STYLE_COLOR_1 0x0100UL

/* Hook results must stay nonzero: zero tells texteditor.gadget the hook
 * failed and suppresses the affected block. */
#define OC_TRANSCRIPT_ROLE_NORMAL 1UL
#define OC_TRANSCRIPT_ROLE_OWN 2UL

typedef struct oc_transcript_style_spec {
    int color_index;
    int bold;
    int italic;
} oc_transcript_style_spec;

/*
 * Classifies one plain transcript line for the OS 3.2 TextEditor
 * HighlighterHook. The return value is the state passed to the following
 * line; style_out is zero for assistant/system text. No text bytes change.
 */
unsigned long oc_transcript_line_style(
    const char *line,
    unsigned long previous_role,
    const oc_transcript_style_spec *user_style,
    const oc_transcript_style_spec *assistant_style,
    unsigned long *style_out);

#endif
