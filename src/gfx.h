#ifndef FK_GFX_H
#define FK_GFX_H
#include "fk.h"

fk_canvas *gfx_canvas_new(int w, int h);
void gfx_canvas_free(fk_canvas *c);
void gfx_fill(fk_canvas *c, int x, int y, int w, int h, uint32_t rgb);
void gfx_glyph(fk_canvas *c, int x, int y, uint32_t cp, uint32_t fg, uint32_t bg);
/* Draws UTF-8 text in 8x16 cells; returns the number of columns drawn. */
int gfx_text(fk_canvas *c, int x, int y, const char *utf8, uint32_t fg, uint32_t bg);
/* Decodes one UTF-8 codepoint, advancing *s. Invalid bytes yield U+FFFD. */
uint32_t utf8_next(const char **s);
#endif
