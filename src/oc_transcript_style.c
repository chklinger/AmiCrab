#include <string.h>

#include "openclaw/oc_transcript_style.h"
#include "openclaw/oc_transcript_code.h"

/* No caller outside its test (the TextEditor highlighter's legacy); kept
 * on the shared heading list so it cannot drift again. */
unsigned long oc_transcript_line_style(
    const char *line,
    unsigned long previous_role,
    const oc_transcript_style_spec *user_style,
    const oc_transcript_style_spec *assistant_style,
    unsigned long *style_out)
{
    unsigned long role;
    unsigned long style;
    unsigned int speaker;
    const oc_transcript_style_spec *spec;
    role = previous_role == OC_TRANSCRIPT_ROLE_OWN
        ? OC_TRANSCRIPT_ROLE_OWN : OC_TRANSCRIPT_ROLE_NORMAL;
    /* The one list of headings (oc_transcript_speaker, #31). */
    speaker = line != NULL ? oc_transcript_speaker(line, strlen(line)) : OC_SPEAKER_NONE;
    if (speaker == OC_SPEAKER_OWN) role = OC_TRANSCRIPT_ROLE_OWN;
    else if (speaker == OC_SPEAKER_OTHER) role = OC_TRANSCRIPT_ROLE_NORMAL;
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
