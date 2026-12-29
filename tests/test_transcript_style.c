#include <stdio.h>

#include "openclaw/oc_transcript_style.h"

static int failures;

static void expect(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    unsigned long role;
    unsigned long style;
    oc_transcript_style_spec user_style;
    oc_transcript_style_spec assistant_style;
    user_style.color_index = 1;
    user_style.bold = 0;
    user_style.italic = 1;
    assistant_style.color_index = 0;
    assistant_style.bold = 0;
    assistant_style.italic = 0;
    role = oc_transcript_line_style("OpenClaw", OC_TRANSCRIPT_ROLE_NORMAL,
        &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_NORMAL && style == 0UL,
        "preamble is normal");
    role = oc_transcript_line_style("You:", role, &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN &&
        style == (OC_TRANSCRIPT_STYLE_ITALIC | OC_TRANSCRIPT_STYLE_SETCOLOR |
            OC_TRANSCRIPT_STYLE_COLOR_1), "own label uses italic green");
    role = oc_transcript_line_style("Hallo", OC_TRANSCRIPT_ROLE_OWN,
        &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN &&
        style == (OC_TRANSCRIPT_STYLE_ITALIC | OC_TRANSCRIPT_STYLE_SETCOLOR |
            OC_TRANSCRIPT_STYLE_COLOR_1), "own body is italic green");
    role = oc_transcript_line_style("", OC_TRANSCRIPT_ROLE_OWN,
        &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN &&
        style == (OC_TRANSCRIPT_STYLE_ITALIC | OC_TRANSCRIPT_STYLE_SETCOLOR |
            OC_TRANSCRIPT_STYLE_COLOR_1),
        "blank own line carries formatting state");
    user_style.color_index = 0;
    role = oc_transcript_line_style("zweiter Absatz", OC_TRANSCRIPT_ROLE_OWN,
        &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN && style == OC_TRANSCRIPT_STYLE_ITALIC,
        "color failure falls back to italic");
    role = oc_transcript_line_style("Assistant:", OC_TRANSCRIPT_ROLE_OWN,
        &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_NORMAL && style == 0UL,
        "assistant label resets to system presentation");
    role = oc_transcript_line_style("Antwort", role, &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_NORMAL && style == 0UL,
        "assistant body stays normal");
    role = oc_transcript_line_style("You:", OC_TRANSCRIPT_ROLE_NORMAL,
        &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN &&
        style == OC_TRANSCRIPT_STYLE_ITALIC,
        "own label uses configured attributes only");
    user_style.bold = 1;
    user_style.italic = 0;
    user_style.color_index = 2;
    role = oc_transcript_line_style("You:", OC_TRANSCRIPT_ROLE_NORMAL,
        &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN &&
        style == (OC_TRANSCRIPT_STYLE_BOLD | OC_TRANSCRIPT_STYLE_SETCOLOR | 0x0200UL),
        "own label can be bold green without italic");
    assistant_style.color_index = 2;
    assistant_style.bold = 1;
    role = oc_transcript_line_style("OpenClaw:", OC_TRANSCRIPT_ROLE_OWN,
        &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_NORMAL &&
        style == (OC_TRANSCRIPT_STYLE_BOLD | OC_TRANSCRIPT_STYLE_SETCOLOR | 0x0200UL),
        "assistant style is configurable");
    /* #31: waiting and held own messages are own, after an answer too. */
    role = oc_transcript_line_style("You (waiting):", OC_TRANSCRIPT_ROLE_NORMAL,
        &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN, "waiting own label is own");
    role = oc_transcript_line_style("You (not sent, on hold):", OC_TRANSCRIPT_ROLE_NORMAL,
        &user_style, &assistant_style, &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN, "held own label is own");
    role = oc_transcript_line_style("Assistant (live):", role, &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_NORMAL, "live label is normal");
    role = oc_transcript_line_style(NULL, OC_TRANSCRIPT_ROLE_OWN, &user_style, &assistant_style,
        &style);
    expect(role == OC_TRANSCRIPT_ROLE_OWN && style == 0UL, "no line keeps the role");
    if (failures != 0) return 1;
    puts("transcript style tests OK");
    return 0;
}
