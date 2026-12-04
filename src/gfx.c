#include "gfx.h"
#include "font.h"
#include <stdlib.h>

fk_canvas *gfx_canvas_new(int w, int h) {
    fk_canvas *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->w = w; c->h = h;
    c->px = calloc((size_t)w * h, sizeof(uint32_t));
    if (!c->px) { free(c); return NULL; }
    return c;
}

void gfx_canvas_free(fk_canvas *c) {
    if (!c) return;
    free(c->px);
    free(c);
}

void gfx_fill(fk_canvas *c, int x, int y, int w, int h, uint32_t rgb) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++) c->px[yy * c->w + xx] = rgb;
}

const uint8_t *font_glyph(uint32_t cp) {
    int lo = 0, hi = font_table_len - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_table[mid].cp == cp) return font_table[mid].rows;
        if (font_table[mid].cp < cp) lo = mid + 1; else hi = mid - 1;
    }
    return cp == '?' ? NULL : font_glyph('?');
}

void gfx_glyph(fk_canvas *c, int x, int y, uint32_t cp, uint32_t fg, uint32_t bg) {
    const uint8_t *g = font_glyph(cp);
    for (int r = 0; r < FK_CELL_H; r++) {
        int yy = y + r;
        if (yy < 0 || yy >= c->h) continue;
        uint8_t bits = g ? g[r] : 0;
        for (int b = 0; b < FK_CELL_W; b++) {
            int xx = x + b;
            if (xx < 0 || xx >= c->w) continue;
            c->px[yy * c->w + xx] = (bits & (0x80 >> b)) ? fg : bg;
        }
    }
}

uint32_t utf8_next(const char **sp) {
    const unsigned char *s = (const unsigned char *)*sp;
    uint32_t cp; int n;
    if (s[0] < 0x80) { cp = s[0]; n = 1; }
    else if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1F; n = 2; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0F; n = 3; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07; n = 4; }
    else { *sp += 1; return 0xFFFD; }
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) { *sp += i; return 0xFFFD; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *sp += n;
    return cp;
}

int gfx_text(fk_canvas *c, int x, int y, const char *s, uint32_t fg, uint32_t bg) {
    int cols = 0;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        gfx_glyph(c, x + cols * FK_CELL_W, y, cp, fg, bg);
        cols++;
    }
    return cols;
}
