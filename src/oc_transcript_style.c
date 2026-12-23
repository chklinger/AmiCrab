#include <string.h>

#include "openclaw/oc_transcript_style.h"
#include "openclaw/oc_text.h"

/* line is exactly label followed by ':' (labels come from the catalog). */
static int line_is(const char *line, const char *label)
{
    size_t size;
    if (line == NULL || label == NULL) return 0;
    size = strlen(label);
    return size != 0U && strncmp(line, label, size) == 0 && line[size] == ':' &&
        line[size + 1U] == '\0';
}

unsigned long oc_transcript_line_style(
    const char *line,
    unsigned long previous_role,
    const oc_transcript_style_spec *user_style,
    const oc_transcript_style_spec *assistant_style,
    unsigned long *style_out)
{
    unsigned long role;
    unsigned long style;
    int own_label;
    const oc_transcript_style_spec *spec;
    role = previous_role == OC_TRANSCRIPT_ROLE_OWN
        ? OC_TRANSCRIPT_ROLE_OWN : OC_TRANSCRIPT_ROLE_NORMAL;
    own_label = line_is(line, oc_text(MSG_SPEAKER_USER));
    if (own_label) role = OC_TRANSCRIPT_ROLE_OWN;
    else if (line_is(line, oc_text(MSG_SPEAKER_ASSISTANT)) ||
            line_is(line, oc_text(MSG_SPEAKER_ASSISTANT_LIVE)) || line_is(line, "OpenClaw"))
        role = OC_TRANSCRIPT_ROLE_NORMAL;
    style = 0UL;
    spec = role == OC_TRANSCRIPT_ROLE_OWN ? user_style : assistant_style;
    if (line != NULL && spec != NULL) {
        if (spec->bold) style |= OC_TRANSCRIPT_STYLE_BOLD;
        if (spec->italic) style |= OC_TRANSCRIPT_STYLE_ITALIC;
        if (spec->color_index > 0 && spec->color_index <= 255)
            style |= OC_TRANSCRIPT_STYLE_SETCOLOR |
                ((unsigned long)spec->color_index << 8);
    }
    if (style_out != NULL) *style_out = style;
    return role;
}
