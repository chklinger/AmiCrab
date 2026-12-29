#include <string.h>

#include "openclaw/oc_chat_icons.h"

/* '.' background, '#' shadow (black), 'o' shine (white), '+' fill (blue).
 * Drawn for pixels twice as tall as wide (1.0.16: 30 x 12). */
static const char *const icon_art[OC_CHAT_ICONS][OC_CHAT_ICON_HEIGHT] = {
    { /* Camera: viewfinder, shutter button, body, round lens with a glint,
       * the flash window at the right. */
        "...........########...........",
        "..####....#oooooooo#..........",
        "##############################",
        "#ooooooo############ooooooooo#",
        "#o.....##++++++++++##.......+#",
        "#o....##++oo++++++++##......+#",
        "#o....##+oo+++++++++##..oo..+#",
        "#o....##++++++++++++##......+#",
        "#o.....##++++++++++##.......+#",
        "#o......############........+#",
        "#++++++++++++++++++++++++++++#",
        "##############################"
    },
    { /* Two overlapping pages with lines of text, the front one with a
       * folded corner. */
        "#############.................",
        "#ooooooooooo#.................",
        "#o+++++++++o#.................",
        "#ooooooooooo##########........",
        "#o+++++++++o#oooooooo##.......",
        "#ooooooooooo#o++++++o#o#......",
        "#o+++++++++o#oooooooo#####....",
        "#ooooooooooo#o++++++++++o#....",
        "#############oooooooooooo#....",
        "............#o++++++++++o#....",
        "............#oooooooooooo#....",
        "............##############...."
    },
    { /* Trash can: handle, lid, ribbed can narrowing to its foot. */
        "...........########...........",
        "...........#......#...........",
        "..##########################..",
        ".#oooooooooooooooooooooooooo#.",
        "..##########################..",
        "...#o++o++o++o++o++o++o++o#...",
        "...#o++o++o++o++o++o++o++o#...",
        "....#++o++o++o++o++o++o++#....",
        "....#++o++o++o++o++o++o++#....",
        ".....#+o++o++o++o++o++o+#.....",
        ".....#+o++o++o++o++o++o+#.....",
        "......##################......"
    },
    { /* Terminal (1.0.17): a monitor whose blue screen shows the
       * shell prompt > and the cursor, on its foot. */
        "...########################...",
        "..#oooooooooooooooooooooooo#..",
        "..#o####################+o+#..",
        "..#o#++++++++++++++++++#+o+#..",
        "..#o#+oo+++++++++++++++#+o+#..",
        "..#o#+++oo+++++++++++++#+o+#..",
        "..#o#+oo+++oooo++++++++#+o+#..",
        "..#o#++++++++++++++++++#+o+#..",
        "..#o####################+o+#..",
        "..#++++++++++++++++++++++++#..",
        "...########################...",
        "........##############........"
    }
};

unsigned int oc_chat_icon_colour(oc_chat_icon icon, int pressed, unsigned int x, unsigned int y)
{
    unsigned int colour;
    char c;
    if ((unsigned int)icon >= OC_CHAT_ICONS || x >= OC_CHAT_ICON_WIDTH || y >= OC_CHAT_ICON_HEIGHT)
        c = '.';
    else
        c = icon_art[icon][y][x];
    switch (c) {
    case '#': colour = OC_CHAT_ICON_SHADOW; break;
    case 'o': colour = OC_CHAT_ICON_SHINE; break;
    case '+': colour = OC_CHAT_ICON_FILL; break;
    default: colour = OC_CHAT_ICON_BACKGROUND; break;
    }
    /* The complement: 0 <-> 3, 1 <-> 2. */
    return pressed ? (OC_CHAT_ICON_COLOURS - 1U) - colour : colour;
}

unsigned int oc_chat_icon_height_for(unsigned long tick_x, unsigned long tick_y,
    unsigned long screen_width, unsigned long screen_height, unsigned int row_height)
{
    unsigned long wanted;
    unsigned int room;
    if (tick_x == 0UL || tick_y == 0UL) {
        /* No resolution known: 640 x 256 or 640 x 200 has tall pixels,
         * 800 x 600 or 640 x 480 square ones. */
        if (screen_width != 0UL && screen_height != 0UL && screen_width >= screen_height * 2UL) {
            tick_x = 1UL;
            tick_y = 2UL;
        } else {
            tick_x = 1UL;
            tick_y = 1UL;
        }
    }
    /* The art's rows are meant for tick_y = 2 * tick_x. Rounded; pixels
     * far wider than tall (tick_x huge) are capped below. */
    if (tick_x > 0xFFFFUL) tick_x = 0xFFFFUL;
    wanted = ((unsigned long)OC_CHAT_ICON_HEIGHT * 2UL * tick_x + tick_y / 2UL) / tick_y;
    if (wanted > OC_CHAT_ICON_MAX_HEIGHT) wanted = OC_CHAT_ICON_MAX_HEIGHT;
    if (wanted < OC_CHAT_ICON_HEIGHT) wanted = OC_CHAT_ICON_HEIGHT;
    /* Taller than the art only as far as the row has room: the icons must
     * not make the attachment row (and so the window's layout) taller. */
    room = row_height > OC_CHAT_ICON_FRAME_ROWS ? row_height - OC_CHAT_ICON_FRAME_ROWS : 0U;
    if (wanted > (unsigned long)room) wanted = room;
    if (wanted < OC_CHAT_ICON_HEIGHT) wanted = OC_CHAT_ICON_HEIGHT;
    return (unsigned int)wanted;
}

unsigned int oc_chat_icon_art_row(unsigned int y, unsigned int height)
{
    unsigned int row;
    if (height < OC_CHAT_ICON_HEIGHT) height = OC_CHAT_ICON_HEIGHT;
    row = (unsigned int)(((unsigned long)y * OC_CHAT_ICON_HEIGHT) / height);
    return row < OC_CHAT_ICON_HEIGHT ? row : OC_CHAT_ICON_HEIGHT - 1U;
}

unsigned int oc_chat_icon_depth(const unsigned long pens[OC_CHAT_ICON_COLOURS])
{
    unsigned long highest;
    unsigned int depth;
    unsigned int i;
    if (pens == NULL) return 0U;
    highest = 0UL;
    for (i = 0U; i < OC_CHAT_ICON_COLOURS; i++) {
        if (pens[i] > 255UL) return 0U;
        if (pens[i] > highest) highest = pens[i];
    }
    depth = 1U;
    while (depth < OC_CHAT_ICON_MAX_DEPTH && (highest >> depth) != 0UL) depth++;
    return depth;
}

size_t oc_chat_icon_words(unsigned int depth, unsigned int height)
{
    return (size_t)depth * height * OC_CHAT_ICON_ROW_WORDS;
}

int oc_chat_icon_planar(oc_chat_icon icon, int pressed,
    const unsigned long pens[OC_CHAT_ICON_COLOURS], unsigned int depth, unsigned int height,
    unsigned short *words, size_t capacity)
{
    unsigned int x;
    unsigned int y;
    size_t plane_words;
    if ((unsigned int)icon >= OC_CHAT_ICONS || pens == NULL || words == NULL || depth == 0U ||
        depth > OC_CHAT_ICON_MAX_DEPTH || height < OC_CHAT_ICON_HEIGHT ||
        height > OC_CHAT_ICON_MAX_HEIGHT || capacity < oc_chat_icon_words(depth, height) ||
        oc_chat_icon_depth(pens) == 0U || oc_chat_icon_depth(pens) > depth)
        return 0;
    memset(words, 0, oc_chat_icon_words(depth, height) * sizeof(words[0]));
    plane_words = (size_t)height * OC_CHAT_ICON_ROW_WORDS;
    for (y = 0U; y < height; y++) {
        unsigned int row;
        row = oc_chat_icon_art_row(y, height);
        for (x = 0U; x < OC_CHAT_ICON_WIDTH; x++) {
            unsigned long pen;
            unsigned int plane;
            size_t at;
            unsigned short bit;
            pen = pens[oc_chat_icon_colour(icon, pressed, x, row)];
            at = (size_t)y * OC_CHAT_ICON_ROW_WORDS + x / 16U;
            bit = (unsigned short)(0x8000U >> (x % 16U));
            for (plane = 0U; plane < depth; plane++)
                if ((pen >> plane) & 1UL) words[plane * plane_words + at] |= bit;
        }
    }
    return 1;
}

unsigned long oc_chat_icon_planar_pen(const unsigned short *words, unsigned int depth,
    unsigned int height, unsigned int x, unsigned int y)
{
    unsigned long pen;
    unsigned int plane;
    size_t plane_words;
    size_t at;
    unsigned short bit;
    if (words == NULL || x >= OC_CHAT_ICON_WIDTH || y >= height) return 0UL;
    plane_words = (size_t)height * OC_CHAT_ICON_ROW_WORDS;
    at = (size_t)y * OC_CHAT_ICON_ROW_WORDS + x / 16U;
    bit = (unsigned short)(0x8000U >> (x % 16U));
    pen = 0UL;
    for (plane = 0U; plane < depth; plane++)
        if ((words[plane * plane_words + at] & bit) != 0U) pen |= 1UL << plane;
    return pen;
}

void oc_chat_icon_label_key(const char *label, char key[2])
{
    const char *mark;
    key[0] = '\0';
    key[1] = '\0';
    if (label == NULL) return;
    mark = strchr(label, '_');
    if (mark == NULL || mark[1] == '\0' || mark[1] == ' ') return;
    key[0] = mark[1];
    if (key[0] >= 'A' && key[0] <= 'Z') key[0] = (char)(key[0] - 'A' + 'a');
}
