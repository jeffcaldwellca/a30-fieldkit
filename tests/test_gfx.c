#include "t.h"
#include "../src/gfx.h"
#include "../src/font.h"

TEST(font_has_ascii) {
    T_ASSERT(font_glyph('A') != NULL);
    T_ASSERT(memcmp(font_glyph('A'), font_glyph('?'), 16) != 0);
    T_ASSERT(font_glyph(0x1F600) == font_glyph('?'));
}

TEST(glyph_draws_fg_and_bg) {
    fk_canvas *c = gfx_canvas_new(8, 16);
    gfx_glyph(c, 0, 0, '|', 0xFFFFFF, 0x000000);
    int fg = 0, bg = 0, other = 0;
    for (int i = 0; i < 8 * 16; i++) {
        if (c->px[i] == 0xFFFFFF) fg++; else if (c->px[i] == 0) bg++; else other++;
    }
    gfx_canvas_free(c);
    T_ASSERT(fg > 0);
    T_ASSERT(bg > 0);
    T_EQ_INT(other, 0);
}

TEST(text_counts_columns) {
    fk_canvas *c = gfx_canvas_new(64, 16);
    T_EQ_INT(gfx_text(c, 0, 0, "h\xc3\xa9llo", 1, 0), 5);
    gfx_canvas_free(c);
}

TEST(fill_clips) {
    fk_canvas *c = gfx_canvas_new(10, 10);
    gfx_fill(c, -5, -5, 100, 100, 1);
    int ones = 0;
    for (int i = 0; i < 100; i++) ones += c->px[i] == 1;
    gfx_canvas_free(c);
    T_EQ_INT(ones, 100);
}

TEST(expand_tabs_to_8) {
    char out[64];
    expand_tabs("Server:\t\t1.2.3.4", out, sizeof out);
    T_EQ_STR(out, "Server:         1.2.3.4");
    expand_tabs("\tx", out, sizeof out);
    T_EQ_STR(out, "        x");
    expand_tabs("abcdefgh\tz", out, 12);
    T_EQ_STR(out, "abcdefgh   ");
}
