#include "openclaw/oc_term_pens.h"

static const unsigned long ansi_rgb[16] = {
    0x000000UL, 0xCD0000UL, 0x00CD00UL, 0xCDCD00UL, 0x0000EEUL, 0xCD00CDUL, 0x00CDCDUL, 0xE5E5E5UL,
    0x7F7F7FUL, 0xFF0000UL, 0x00FF00UL, 0xFFFF00UL, 0x5C5CFFUL, 0xFF00FFUL, 0x00FFFFUL, 0xFFFFFFUL
};

/* sRGB component 0..255 to linear light 0..65535. */
static const unsigned short linear[256] = {
    0U, 20U, 40U, 60U, 80U, 99U, 119U, 139U, 159U, 179U,
    199U, 219U, 241U, 264U, 288U, 313U, 340U, 367U, 396U, 427U,
    458U, 491U, 526U, 562U, 599U, 637U, 677U, 718U, 761U, 805U,
    851U, 898U, 947U, 997U, 1048U, 1101U, 1156U, 1212U, 1270U, 1330U,
    1391U, 1453U, 1517U, 1583U, 1651U, 1720U, 1790U, 1863U, 1937U, 2013U,
    2090U, 2170U, 2250U, 2333U, 2418U, 2504U, 2592U, 2681U, 2773U, 2866U,
    2961U, 3058U, 3157U, 3258U, 3360U, 3464U, 3570U, 3678U, 3788U, 3900U,
    4014U, 4129U, 4247U, 4366U, 4488U, 4611U, 4736U, 4864U, 4993U, 5124U,
    5257U, 5392U, 5530U, 5669U, 5810U, 5953U, 6099U, 6246U, 6395U, 6547U,
    6700U, 6856U, 7014U, 7174U, 7335U, 7500U, 7666U, 7834U, 8004U, 8177U,
    8352U, 8528U, 8708U, 8889U, 9072U, 9258U, 9445U, 9635U, 9828U, 10022U,
    10219U, 10417U, 10619U, 10822U, 11028U, 11235U, 11446U, 11658U, 11873U, 12090U,
    12309U, 12530U, 12754U, 12980U, 13209U, 13440U, 13673U, 13909U, 14146U, 14387U,
    14629U, 14874U, 15122U, 15371U, 15623U, 15878U, 16135U, 16394U, 16656U, 16920U,
    17187U, 17456U, 17727U, 18001U, 18277U, 18556U, 18837U, 19121U, 19407U, 19696U,
    19987U, 20281U, 20577U, 20876U, 21177U, 21481U, 21787U, 22096U, 22407U, 22721U,
    23038U, 23357U, 23678U, 24002U, 24329U, 24658U, 24990U, 25325U, 25662U, 26001U,
    26344U, 26688U, 27036U, 27386U, 27739U, 28094U, 28452U, 28813U, 29176U, 29542U,
    29911U, 30282U, 30656U, 31033U, 31412U, 31794U, 32179U, 32567U, 32957U, 33350U,
    33745U, 34143U, 34544U, 34948U, 35355U, 35764U, 36176U, 36591U, 37008U, 37429U,
    37852U, 38278U, 38706U, 39138U, 39572U, 40009U, 40449U, 40891U, 41337U, 41785U,
    42236U, 42690U, 43147U, 43606U, 44069U, 44534U, 45002U, 45473U, 45947U, 46423U,
    46903U, 47385U, 47871U, 48359U, 48850U, 49344U, 49841U, 50341U, 50844U, 51349U,
    51858U, 52369U, 52884U, 53401U, 53921U, 54445U, 54971U, 55500U, 56032U, 56567U,
    57105U, 57646U, 58190U, 58737U, 59287U, 59840U, 60396U, 60955U, 61517U, 62082U,
    62650U, 63221U, 63795U, 64372U, 64952U, 65535U
};

/* The colour index of a default (16 = text, 17 = background). */
#define DEFAULT_TEXT 16U
#define DEFAULT_BACK 17U

unsigned int oc_term_pens_luminance(unsigned long rgb)
{
    unsigned long r = linear[(rgb >> 16) & 0xFFUL];
    unsigned long g = linear[(rgb >> 8) & 0xFFUL];
    unsigned long b = linear[rgb & 0xFFUL];
    return (unsigned int)((r * 2126UL + g * 7152UL + b * 722UL + 5000UL) / 10000UL);
}

/* (L1 + 0.05) / (L2 + 0.05) >= tenths / 10, with L in 0..65535. */
static int lum_readable(unsigned int la, unsigned int lb, unsigned int tenths)
{
    unsigned long hi = la > lb ? la : lb;
    unsigned long lo = la > lb ? lb : la;
    return (hi + 3277UL) * 10UL >= (unsigned long)tenths * (lo + 3277UL);
}

int oc_term_pens_readable(unsigned long a, unsigned long b, unsigned int tenths)
{
    return lum_readable(oc_term_pens_luminance(a), oc_term_pens_luminance(b), tenths);
}

/* Contrast as a comparable number: (hi + 0.05) / (lo + 0.05) * 1024. */
static unsigned long lum_contrast(unsigned int la, unsigned int lb)
{
    unsigned long hi = la > lb ? la : lb;
    unsigned long lo = la > lb ? lb : la;
    return ((hi + 3277UL) * 1024UL) / (lo + 3277UL);
}

static unsigned long distance(unsigned long a, unsigned long b)
{
    long dr = (long)((a >> 16) & 0xFFUL) - (long)((b >> 16) & 0xFFUL);
    long dg = (long)((a >> 8) & 0xFFUL) - (long)((b >> 8) & 0xFFUL);
    long db = (long)(a & 0xFFUL) - (long)(b & 0xFFUL);
    return (unsigned long)(dr * dr * 3L + dg * dg * 4L + db * db * 2L);
}

static unsigned long mix(unsigned long rgb, unsigned int step, int lighter)
{
    unsigned long out = 0UL;
    unsigned int shift;
    for (shift = 0U; shift <= 16U; shift += 8U) {
        unsigned long c = (rgb >> shift) & 0xFFUL;
        c = lighter ? c + ((255UL - c) * step) / 16UL : (c * (16UL - step)) / 16UL;
        out |= c << shift;
    }
    return out;
}

unsigned long oc_term_pens_readable_rgb(unsigned long rgb, unsigned long back, unsigned int tenths)
{
    unsigned int lb;
    unsigned int step;
    int lighter;
    rgb &= 0xFFFFFFUL;
    back &= 0xFFFFFFUL;
    if (oc_term_pens_readable(rgb, back, tenths)) return rgb;
    lb = oc_term_pens_luminance(back);
    /* Away from the background, on the side the colour is already on,
     * when white or black there can be read at all. */
    lighter = oc_term_pens_luminance(rgb) >= lb;
    if (lighter && !lum_readable(65535U, lb, tenths)) lighter = 0;
    else if (!lighter && !lum_readable(0U, lb, tenths)) lighter = 1;
    for (step = 1U; step < 16U; step++) {
        unsigned long c = mix(rgb, step, lighter);
        if (oc_term_pens_readable(c, back, tenths)) return c;
    }
    return lighter ? 0xFFFFFFUL : 0x000000UL;
}

int oc_term_pens_scheme_rgb(oc_term_scheme scheme, unsigned long *text, unsigned long *back)
{
    if (text == NULL || back == NULL) return 0;
    if (scheme == OC_TERM_SCHEME_LIGHT) {
        *text = 0x000000UL;
        *back = 0xFFFFFFUL;
        return 1;
    }
    if (scheme == OC_TERM_SCHEME_DARK) {
        *text = 0xE0E0E0UL;
        *back = 0x000000UL;
        return 1;
    }
    return 0;
}

void oc_term_pens_scheme_entries(const unsigned long *rgb, unsigned int count, oc_term_scheme scheme,
    unsigned int screen_text, unsigned int screen_back, unsigned int *text, unsigned int *back)
{
    unsigned int i;
    unsigned int b;
    unsigned int t;
    unsigned long want;
    unsigned long best;
    unsigned long most;
    if (text == NULL || back == NULL) return;
    *text = screen_text;
    *back = screen_back;
    if (rgb == NULL || count < 2U || scheme == OC_TERM_SCHEME_WORKBENCH) return;
    b = 0U;
    for (i = 1U; i < count; i++) {
        unsigned int li = oc_term_pens_luminance(rgb[i]);
        unsigned int lbest = oc_term_pens_luminance(rgb[b]);
        if (scheme == OC_TERM_SCHEME_LIGHT ? li > lbest : li < lbest) b = i;
    }
    /* The text: nearest to the scheme's text colour among the entries that
     * read well, else the one of most contrast. */
    want = scheme == OC_TERM_SCHEME_LIGHT ? 0x000000UL : 0xE0E0E0UL;
    t = b;
    best = 0xFFFFFFFFUL;
    for (i = 0U; i < count; i++) {
        unsigned long d = distance(want, rgb[i]);
        if (i != b && d < best && oc_term_pens_readable(rgb[i], rgb[b], OC_TERM_TEXT_CONTRAST_TENTHS)) {
            best = d;
            t = i;
        }
    }
    if (t == b) {
        most = 0UL;
        for (i = 0U; i < count; i++) {
            unsigned long c = lum_contrast(oc_term_pens_luminance(rgb[i]), oc_term_pens_luminance(rgb[b]));
            if (i != b && c > most) {
                most = c;
                t = i;
            }
        }
    }
    if (t == b) return;
    *text = t;
    *back = b;
}

unsigned long oc_term_pens_ansi_rgb(unsigned int colour)
{
    return colour < 16U ? ansi_rgb[colour] : 0UL;
}

static unsigned int nearest(const oc_term_pens *pens, unsigned long rgb, unsigned int fallback)
{
    unsigned long best = 0xFFFFFFFFUL;
    unsigned int chosen = fallback;
    unsigned int j;
    for (j = 0U; j < pens->count; j++) {
        unsigned long d = distance(rgb, pens->rgb[j]);
        if (d < best) {
            best = d;
            chosen = j;
        }
    }
    return chosen;
}

int oc_term_pens_init(oc_term_pens *pens, const unsigned long *rgb, unsigned int count,
    unsigned int text, unsigned int back, const int *ansi_fg, const int *ansi_bg)
{
    unsigned int i;
    unsigned int f;
    unsigned int b;
    if (pens == NULL || rgb == NULL || count == 0U || count > OC_TERM_PENS_MAX || text >= count ||
        back >= count)
        return 0;
    pens->count = count;
    for (i = 0U; i < count; i++) {
        pens->rgb[i] = rgb[i] & 0xFFFFFFUL;
        pens->lum[i] = (unsigned short)oc_term_pens_luminance(pens->rgb[i]);
    }
    pens->text = (unsigned char)text;
    pens->back = (unsigned char)back;
    for (i = 0U; i < 16U; i++) {
        if (ansi_fg != NULL && ansi_fg[i] >= 0 && (unsigned int)ansi_fg[i] < count)
            pens->ansi[i] = (unsigned char)ansi_fg[i];
        else
            pens->ansi[i] = (unsigned char)nearest(pens, ansi_rgb[i], text);
        if (ansi_bg != NULL && ansi_bg[i] >= 0 && (unsigned int)ansi_bg[i] < count)
            pens->ansi_bg[i] = (unsigned char)ansi_bg[i];
        else
            pens->ansi_bg[i] = (unsigned char)nearest(pens, ansi_rgb[i], back);
    }
    /* The readable text entry of every pair. */
    for (b = 0U; b < count; b++) {
        unsigned int most_entry = b == text ? back : text;
        unsigned long most = 0UL;
        for (i = 0U; i < count; i++) {
            unsigned long c = lum_contrast(pens->lum[i], pens->lum[b]);
            if (c > most) {
                most = c;
                most_entry = i;
            }
        }
        for (f = 0U; f < count; f++) {
            unsigned long best = 0xFFFFFFFFUL;
            unsigned int chosen = most_entry;
            if ((f == text && b == back) || (f == back && b == text) ||
                (f != b && lum_readable(pens->lum[f], pens->lum[b], OC_TERM_CONTRAST_TENTHS))) {
                pens->fix[f][b] = (unsigned char)f;
                continue;
            }
            for (i = 0U; i < count; i++) {
                unsigned long d;
                if (i == b || !lum_readable(pens->lum[i], pens->lum[b], OC_TERM_CONTRAST_TENTHS)) continue;
                d = distance(pens->rgb[f], pens->rgb[i]);
                if (d < best) {
                    best = d;
                    chosen = i;
                }
            }
            pens->fix[f][b] = (unsigned char)chosen;
        }
    }
    return 1;
}

void oc_term_pens_cell(const oc_term_pens *pens, const oc_term_cell *cell, int inverted,
    unsigned int *fg, unsigned int *bg)
{
    unsigned int fc;
    unsigned int bc;
    unsigned int f;
    unsigned int b;
    int swap;
    if (pens == NULL || cell == NULL || fg == NULL || bg == NULL) return;
    fc = cell->fg < 16U ? cell->fg : DEFAULT_TEXT;
    if (fc < 8U && (cell->attr & OC_TERM_ATTR_BOLD)) fc += 8U;
    bc = cell->bg < 16U ? cell->bg : DEFAULT_BACK;
    swap = (cell->attr & OC_TERM_ATTR_REVERSE) != 0;
    if (inverted) swap = !swap;
    if (swap) {
        unsigned int keep = fc;
        fc = bc;
        bc = keep;
    }
    /* On a colour background of its own a colour is taken as it is (the
     * text pens are made for the scheme's background); the contrast rule
     * below decides. */
    if (fc < 16U) f = bc < 16U ? pens->ansi_bg[fc] : pens->ansi[fc];
    else f = fc == DEFAULT_TEXT ? pens->text : pens->back;
    b = bc < 16U ? pens->ansi_bg[bc] : bc == DEFAULT_TEXT ? pens->text : pens->back;
    if (cell->attr & OC_TERM_ATTR_CONCEAL) f = b;
    else f = pens->fix[f][b];
    *fg = f;
    *bg = b;
}
