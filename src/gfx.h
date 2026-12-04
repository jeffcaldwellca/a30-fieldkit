#ifndef FK_GFX_H
#define FK_GFX_H
#include <stddef.h>
#include "fk.h"

fk_canvas *gfx_canvas_new(int w, int h);
void gfx_canvas_free(fk_canvas *c);
void gfx_fill(fk_canvas *c, int x, int y, int w, int h, uint32_t rgb);
void gfx_glyph(fk_canvas *c, int x, int y, uint32_t cp, uint32_t fg, uint32_t bg);
/* Draws UTF-8 text in 8x16 cells; returns the number of columns drawn. */
int gfx_text(fk_canvas *c, int x, int y, const char *utf8, uint32_t fg, uint32_t bg);
/* Expands tabs to 8-column stops (truncating to fit n). */
void expand_tabs(const char *in, char *out, size_t n);
/* Decodes one UTF-8 codepoint, advancing *s. Invalid bytes yield U+FFFD. */
uint32_t utf8_next(const char **s);


/* Copies the canvas into a framebuffer rotated clockwise by `rotation` degrees.
 * src (x,y), W x H: 0 -> (x,y); 90 -> (H-1-y, x); 180 -> (W-1-x, H-1-y); 270 -> (y, W-1-x).
 * bpp is 32 (XRGB8888) or 16 (RGB565). */
void rotate_blit(const fk_canvas *src, uint8_t *dst, int dst_w, int dst_h, int stride, int bpp, int rotation);
#endif
