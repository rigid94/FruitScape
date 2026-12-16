// draw.c - see draw.h.
#include "draw.h"
#include "font.h"
#include <string.h>

int cv_w(const fs_canvas *c) { return c->rot ? FS_H : FS_W; }
int cv_h(const fs_canvas *c) { return c->rot ? FS_W : FS_H; }

// Sideways: the 640 x 384 picture is turned a quarter clockwise onto the upright screen
static inline uint8_t *at(const fs_canvas *c, int x, int y) {
    if (x < 0 || y < 0 || x >= cv_w(c) || y >= cv_h(c))
        return 0;
    int px = c->rot ? FS_W - 1 - y : x, py = c->rot ? x : y;
    return c->px + ((size_t)py * FS_W + (size_t)px) * 4;
}
static inline void blend(uint8_t *p, uint32_t rgb, int a) {
    int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    p[0] = (uint8_t)(p[0] + (r - p[0]) * a / 255);
    p[1] = (uint8_t)(p[1] + (g - p[1]) * a / 255);
    p[2] = (uint8_t)(p[2] + (b - p[2]) * a / 255);
}

void cv_fill(const fs_canvas *c, int x, int y, int w, int h, uint32_t rgb, int alpha) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            uint8_t *p = at(c, i, j);
            if (p)
                blend(p, rgb, alpha);
        }
}

static const fs_font *font_of(int big) { return big ? &FS_FONT_BIG : &FS_FONT_SMALL; }
int cv_text_h(int big) { return font_of(big)->height; }
// The glyph for the character at *s (anything but printable ASCII shows as "?"); moves *s past it
static int glyph(const char **s) {
    unsigned char ch = (unsigned char)**s;
    (*s)++;
    if (ch >= 0x80) {
        while (((unsigned char)**s & 0xc0) == 0x80)
            (*s)++;
        return '?' - 32;
    }
    return ch < 32 || ch > 126 ? '?' - 32 : ch - 32;
}
static int text_w_n(const char *s, const char *end, int big) {
    const fs_font *f = font_of(big);
    int w = 0;
    while (*s && s < end)
        w += f->width[glyph(&s)];
    return w;
}
int cv_text_w(const char *s, int big) { return text_w_n(s, s + strlen(s), big); }

static int text_n(const fs_canvas *c, int x, int y, const char *s, const char *end, int big, uint32_t rgb) {
    const fs_font *f = font_of(big);
    while (*s && s < end) {
        int g = glyph(&s), w = f->width[g];
        const uint8_t *cover = f->cover + f->at[g];
        for (int j = 0; j < f->height; j++)
            for (int i = 0; i < w; i++) {
                int a = cover[j * w + i];
                uint8_t *p = a ? at(c, x + i, y + j) : 0;
                if (p)
                    blend(p, rgb, a);
            }
        x += w;
    }
    return x;
}
int cv_text(const fs_canvas *c, int x, int y, const char *s, int big, uint32_t rgb) { return text_n(c, x, y, s, s + strlen(s), big, rgb); }

int cv_wrap(const fs_canvas *c, int x, int y, int w, const char *s, int big, uint32_t rgb, int center) {
    int line_h = cv_text_h(big) + (big ? 4 : 3);
    while (*s) {
        const char *end = s, *fit = s;
        // the longest run of words that fits
        for (;;) {
            while (*end && *end != ' ' && *end != '\n')
                end++;
            if (text_w_n(s, end, big) > w && fit > s)
                break;
            fit = end;
            if (*end != ' ')
                break;
            end++;
        }
        const char *stop = fit;
        while (stop > s && stop[-1] == ' ')
            stop--;
        text_n(c, center ? x + (w - text_w_n(s, stop, big)) / 2 : x, y, s, stop, big, rgb);
        y += line_h;
        s = fit;
        while (*s == ' ')
            s++;
        if (*s == '\n')
            s++;
    }
    return y;
}

static const char *const arrow[] = {"X           ", "XX          ", "X.X         ", "X..X        ", "X...X       ", "X....X      ",
                                    "X.....X     ", "X......X    ", "X.......X   ", "X........X  ", "X.........X ", "X......XXXXX",
                                    "X...X..X    ", "X..X X..X   ", "X.X  X..X   ", "XX    X..X  ", "X     X..X  ", "       XX   "};
void cv_pointer(const fs_canvas *c, int x, int y) {
    for (int r = 0; r < (int)(sizeof arrow / sizeof *arrow); r++)
        for (int k = 0; arrow[r][k]; k++) {
            uint8_t *p = arrow[r][k] == ' ' ? 0 : at(c, x + k, y + r);
            if (p)
                p[0] = p[1] = p[2] = arrow[r][k] == 'X' ? 0 : 255;
        }
}
