#include "t.h"
#include "../src/gfx.h"
#include "../src/qr.h"

TEST(qr_onion_address_size) {
    const char *addr = "http://abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx.onion";
    char a[63];
    snprintf(a, sizeof a, "%s", addr + 7);
    T_EQ_INT(strlen(a), 62);
    fk_canvas *c = gfx_canvas_new(320, 320);
    int n = qr_draw(c, 10, 20, 300, a);
    T_ASSERT(n > 0);
    T_EQ_INT(n % (33 + 8), 0);
    int scale = n / (33 + 8);
    T_ASSERT(n <= 300);
    T_EQ_INT(c->px[20 * 320 + 10], 0xFFFFFF);
    T_EQ_INT(c->px[(20 + 4 * scale) * 320 + 10 + 4 * scale], 0x000000);
    gfx_canvas_free(c);
}

TEST(qr_too_small_refuses) {
    fk_canvas *c = gfx_canvas_new(100, 100);
    T_EQ_INT(qr_draw(c, 0, 0, 30, "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwxyz.onion"), -1);
    gfx_canvas_free(c);
}
