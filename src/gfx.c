#include "gfx.h"
#include "font.h"
#include <stddef.h>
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

static inline void put_px(uint8_t *dst, int stride, int bpp, int x, int y, uint32_t rgb) {
    if (bpp == 16) {
        uint16_t v = (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
        ((uint16_t *)(dst + (size_t)y * stride))[x] = v;
    } else {
        ((uint32_t *)(dst + (size_t)y * stride))[x] = rgb | 0xFF000000u;
    }
}

void rotate_blit(const fk_canvas *src, uint8_t *dst, int dst_w, int dst_h, int stride, int bpp, int rotation) {
    int W = src->w, H = src->h;
    /* Fast path (the device case): 32 bpp with the destination big enough. The rotation
     * is decided once per frame and each source row is written as a strided column. */
    int fits = (rotation == 90 || rotation == 270) ? (dst_w >= H && dst_h >= W) : (dst_w >= W && dst_h >= H);
    if (bpp == 32 && fits && stride % 4 == 0) {
        int sp = stride / 4;
        uint32_t *d = (uint32_t *)dst;
        for (int y = 0; y < H; y++) {
            const uint32_t *row = src->px + (size_t)y * W;
            uint32_t *o;
            ptrdiff_t step;
            switch (rotation) {
            case 90:  o = d + (H - 1 - y);                       step = sp; break;
            case 180: o = d + (size_t)(H - 1 - y) * sp + (W - 1); step = -1; break;
            case 270: o = d + (size_t)(W - 1) * sp + y;          step = -sp; break;
            default:  o = d + (size_t)y * sp;                    step = 1; break;
            }
            for (int x = 0; x < W; x++, o += step) *o = row[x] | 0xFF000000u;
        }
        return;
    }
    for (int y = 0; y < H; y++) {
        const uint32_t *row = src->px + (size_t)y * W;
        for (int x = 0; x < W; x++) {
            int dx, dy;
            switch (rotation) {
            case 90:  dx = H - 1 - y; dy = x; break;
            case 180: dx = W - 1 - x; dy = H - 1 - y; break;
            case 270: dx = y; dy = W - 1 - x; break;
            default:  dx = x; dy = y; break;
            }
            if (dx < dst_w && dy < dst_h) put_px(dst, stride, bpp, dx, dy, row[x] & 0xFFFFFF);
        }
    }
}

void expand_tabs(const char *in, char *out, size_t n) {
    size_t len = 0;
    int col = 0;
    if (!n) return;
    for (const char *p = in; *p && len + 1 < n; p++) {
        if (*p == '\t') {
            do { out[len++] = ' '; col++; } while (col % 8 && len + 1 < n);
        } else {
            out[len++] = *p;
            if (((unsigned char)*p & 0xC0) != 0x80) col++;
        }
    }
    out[len] = 0;
}
