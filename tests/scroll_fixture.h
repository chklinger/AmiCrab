#ifndef OPENCLAW_TESTS_SCROLL_FIXTURE_H
#define OPENCLAW_TESTS_SCROLL_FIXTURE_H

/*
 * A realistic reply as the 0.9.40 window shows it, step by step (1.0.16):
 * every text the painter takes during one run, with the kind the window
 * passes to oc_tv_follow_text. Shared by tests/test_transcript_view.c and
 * the QA replay tool scroll-replay.c (before/after evidence).
 *
 * Shape of a real OpenClaw run (the worker's turn.response and the app's
 * contents, src/oc_chat_amiga.c, src/openclaw_app.c):
 *   - long real history (wrapped paragraphs, code rows), the user's own
 *     message waiting, then sent;
 *   - progress items (preamble/commentary) streamed into the live text
 *     "Assistent (laufend):", accumulated with blank lines between items;
 *   - tail merges while the run continues (show_tail): the persisted
 *     commentary comes in as history and settles the local entries, so
 *     the live text disappears until the next live draw, which is then a
 *     REPLY for the window again (live_shown was cleared); the worker
 *     starts the live text anew after a tail hand-over;
 *   - a tool phase: another tail merge with the tool's note;
 *   - the final chat event replaces the live text with the final answer
 *     only (the commentary vanishes from it: the text shrinks);
 *   - the run's FINAL: the live text gives way to the local final entry,
 *     shown twice (MORE, then REPLY with the same text);
 *   - the history refresh after the run (REPLY): stored messages replace
 *     the local entries, the own message renders as stored.
 *
 * Geometry like a PAL A2000 at 640x256 with topaz/8: the transcript is
 * about 46 columns wide and 17 rows high beside the sidebar.
 */

#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_transcript_view.h"

#define SF_WIDTH 46U
#define SF_VISIBLE 17UL
#define SF_MAX_STEPS 160U
#define SF_TEXT 65536U

/* What the window does at a step besides taking the text. */
enum { SF_STEP_TEXT = 0, SF_STEP_NEWEST = 1, SF_STEP_DONE = 2, SF_STEP_TICK = 3 };

typedef struct sf_step {
    const char *name;
    int action;
    oc_tv_text kind;
    char *text;
} sf_step;

typedef struct sf_fixture {
    sf_step steps[SF_MAX_STEPS];
    unsigned int count;
    /* The user's question, and where the reply starts: just after it. */
    const char *question;
} sf_fixture;

static void sf_add(sf_fixture *f, const char *name, int action, oc_tv_text kind, const char *text)
{
    sf_step *step;
    if (f->count >= SF_MAX_STEPS) return;
    step = &f->steps[f->count++];
    step->name = name;
    step->action = action;
    step->kind = kind;
    step->text = NULL;
    if (text != NULL) {
        step->text = (char *)malloc(strlen(text) + 1U);
        if (step->text != NULL) strcpy(step->text, text);
    }
}

static void sf_free(sf_fixture *f)
{
    unsigned int i;
    for (i = 0U; i < f->count; i++) free(f->steps[i].text);
    f->count = 0U;
}

/* "<word> <n>" (C89: no snprintf). */
static void sf_number(char *out, unsigned int n)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + n % 10U);
        n /= 10U;
    } while (n != 0U && used < sizeof(digits));
    out += strlen(out);
    while (used > 0U) *out++ = digits[--used];
    *out = '\0';
}

/* A paragraph long enough to wrap over two or three rows. */
static void sf_paragraph(char *out, const char *topic, unsigned int n)
{
    strcat(out, topic);
    strcat(out, " ");
    sf_number(out, n);
    strcat(out, ": Die Ausgabe wird umbrochen, Umlaute \344\366\374 und lange "
        "W\366rter wie Bildschirmzeilenumbruch bleiben lesbar.\n");
}

/* The stored conversation before the question: long, real-shaped. */
static void sf_history(char *out)
{
    unsigned int i;
    out[0] = '\0';
    strcat(out, "Anfang des Gespr\344chs\n\n");
    for (i = 1U; i <= 24U; i++) {
        strcat(out, "Du:\nFrage ");
        sf_number(out, i);
        strcat(out, "\n\nAssistent:\n");
        sf_paragraph(out, "Antwort", i);
        if (i % 6U == 0U) strcat(out, "\035    code row a\n\035    code row b\n");
        strcat(out, "\n");
    }
}

/* n lines of the second commentary item (the analysis). */
static void sf_analysis(char *out, unsigned int n)
{
    unsigned int i;
    for (i = 1U; i <= n; i++) sf_paragraph(out, "Analyse", i);
}

/* n lines of the final answer. */
static void sf_answer(char *out, unsigned int n)
{
    unsigned int i;
    for (i = 1U; i <= n; i++) {
        sf_paragraph(out, "Ergebnis", i);
        if (i == 5U) strcat(out, "\035    int main(void)\n\035    {\n\035    }\n");
    }
}

#define SF_QUESTION "Bitte pr\374fe das Scrollen beim langen Antworten"
#define SF_PREAMBLE "Ich sehe mir das zuerst an und lese die Dateien."

/*
 * variant 0: a long answer after the commentary and a tool;
 * variant 1: long commentary, then a short final answer: the final
 * replace shrinks the live text, the refresh brings the commentary back;
 * variant 2: as 1 without tail merges during the run (the commentary is
 * only in the live text until the refresh): the final replace shrinks the
 * text below one screen from the reply's start.
 */
static void sf_build(sf_fixture *f, int variant)
{
    static char history[SF_TEXT];
    static char text[SF_TEXT];
    static char live[SF_TEXT];
    static char stored[SF_TEXT];
    unsigned int n;
    unsigned int answer;
    memset(f, 0, sizeof(*f));
    answer = variant != 0 ? 2U : 30U;
    f->question = SF_QUESTION;
    sf_history(history);
    /* The chat opens at its newest line; the user's own message waits. */
    sf_add(f, "open", SF_STEP_NEWEST, OC_TV_TEXT_ANCHOR, history);
    strcpy(text, history);
    strcat(text, "Du (wartet):\n" SF_QUESTION "\n\n");
    sf_add(f, "own-waiting", SF_STEP_NEWEST, OC_TV_TEXT_ANCHOR, text);
    strcpy(text, history);
    strcat(text, "Du:\n" SF_QUESTION "\n\n");
    sf_add(f, "own", SF_STEP_TEXT, OC_TV_TEXT_ANCHOR, text);
    sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    /* The first progress item streams in. */
    strcpy(live, "Ich sehe");
    strcpy(text, history);
    strcat(text, "Du:\n" SF_QUESTION "\n\nAssistent (laufend):\n");
    strcat(text, live);
    strcat(text, "\n");
    sf_add(f, "live-first", SF_STEP_TEXT, OC_TV_TEXT_REPLY, text);
    strcpy(text, history);
    strcat(text, "Du:\n" SF_QUESTION "\n\nAssistent (laufend):\n" SF_PREAMBLE "\n");
    sf_add(f, "live-preamble", SF_STEP_TEXT, OC_TV_TEXT_MORE, text);
    sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    /* The commentary is persisted: a tail merge (the live text was shown,
     * so MORE) settles the local entries; no live text until the next
     * draw. */
    strcpy(stored, history);
    if (variant == 2) {
        /* No tail merges: the commentary lives in the live text only. */
        strcat(stored, "Du:\n" SF_QUESTION "\n\n");
    } else {
        strcat(stored, "Du:\n" SF_QUESTION "\n\nAssistent:\n" SF_PREAMBLE "\n\n");
        sf_add(f, "tail-commentary", SF_STEP_TEXT, OC_TV_TEXT_MORE, stored);
    }
    /* The next item: the live text is the whole run so far again. The
     * window saw no live text before it: REPLY. */
    for (n = 1U; n <= 26U; n++) {
        /* After a tail hand-over the worker starts the live text anew
         * (oc_chat_amiga.c: turn->response cleared); without one it holds
         * every item of the run. */
        strcpy(live, variant == 2 ? SF_PREAMBLE "\n\n" : "");
        sf_analysis(live, n);
        strcpy(text, stored);
        strcat(text, "Assistent (laufend):\n");
        strcat(text, live);
        sf_add(f, n == 1U ? "live-after-tail" : "live-analysis", SF_STEP_TEXT,
            n == 1U && variant != 2 ? OC_TV_TEXT_REPLY : OC_TV_TEXT_MORE, text);
        if (n % 5U == 0U) sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    }
    /* A tool runs: the analysis and the tool's note are persisted. */
    if (variant != 2) {
        strcat(stored, "Assistent:\n");
        sf_analysis(stored, 26U);
        strcat(stored, "\nWerkzeug (exec):\nmake test: alle Pr\374fungen bestanden\n\n");
        sf_add(f, "tail-tool", SF_STEP_TEXT, OC_TV_TEXT_MORE, stored);
        sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    }
    /* The answer streams; the live text again holds every item. */
    for (n = 1U; n <= answer; n++) {
        strcpy(live, "");
        if (variant == 2) {
            strcpy(live, SF_PREAMBLE "\n\n");
            sf_analysis(live, 26U);
            strcat(live, "\n");
        }
        sf_answer(live, n);
        strcpy(text, stored);
        strcat(text, "Assistent (laufend):\n");
        strcat(text, live);
        sf_add(f, n == 1U ? "live-answer-first" : "live-answer", SF_STEP_TEXT,
            n == 1U && variant != 2 ? OC_TV_TEXT_REPLY : OC_TV_TEXT_MORE, text);
        if (n % 7U == 0U) sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    }
    /* The final chat event: the live text is the final answer only. */
    strcpy(live, "");
    sf_answer(live, answer);
    strcpy(text, stored);
    strcat(text, "Assistent (laufend):\n");
    strcat(text, live);
    sf_add(f, "live-final-replace", SF_STEP_TEXT, OC_TV_TEXT_MORE, text);
    /* The run's FINAL: the local final entry (MORE), shown again. */
    strcpy(text, stored);
    strcat(text, "Assistent:\n");
    strcat(text, live);
    strcat(text, "\n");
    sf_add(f, "final-entry", SF_STEP_TEXT, OC_TV_TEXT_MORE, text);
    sf_add(f, "final-show", SF_STEP_TEXT, OC_TV_TEXT_REPLY, text);
    sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    /* The history refresh after the run: stored messages only. */
    strcpy(text, history);
    strcat(text, "Du:\n" SF_QUESTION "\n\nAssistent:\n" SF_PREAMBLE "\n\nAssistent:\n");
    sf_analysis(text, 26U);
    strcat(text, "\nWerkzeug (exec):\nmake test: alle Pr\374fungen bestanden\n\nAssistent:\n");
    sf_answer(text, answer);
    strcat(text, "\n");
    sf_add(f, "refresh", SF_STEP_TEXT, OC_TV_TEXT_REPLY, text);
    sf_add(f, "done", SF_STEP_DONE, OC_TV_TEXT_ANCHOR, NULL);
    sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
    /* A polling page that changed nothing, and a later session refresh
     * (reconnect) with the same stored text. */
    sf_add(f, "poll-same", SF_STEP_TEXT, OC_TV_TEXT_ANCHOR, text);
    sf_add(f, "session-refresh", SF_STEP_TEXT, OC_TV_TEXT_REPLY, text);
    sf_add(f, "tick", SF_STEP_TICK, OC_TV_TEXT_ANCHOR, NULL);
}

/* The byte where the reply starts in text: after the own message. */
static size_t sf_reply_start(const sf_fixture *f, const char *text)
{
    const char *at;
    at = strstr(text, f->question);
    if (at == NULL) return 0U;
    at = strstr(at, "\n\n");
    if (at == NULL) return 0U;
    return (size_t)(at - text) + 2U;
}

#endif
