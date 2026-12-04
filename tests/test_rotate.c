#include "t.h"
#include "../src/gfx.h"
#include "../src/config.h"

static fk_canvas *src3x2(void) {
    fk_canvas *c = gfx_canvas_new(3, 2);
    for (int i = 0; i < 6; i++) c->px[i] = 0x10 + i; /* (x,y) -> 0x10 + y*3 + x */
    return c;
}
static uint32_t at32(const uint8_t *d, int stride, int x, int y) {
    return ((const uint32_t *)(d + y * stride))[x] & 0xFFFFFF;
}

TEST(rotate_270_maps_corners) {
    fk_canvas *c = src3x2();
    uint32_t dst[6] = {0};
    rotate_blit(c, (uint8_t *)dst, 2, 3, 2 * 4, 32, 270);
    T_EQ_INT(at32((uint8_t *)dst, 8, 0, 2), 0x10);  /* src(0,0) */
    T_EQ_INT(at32((uint8_t *)dst, 8, 1, 0), 0x15);  /* src(2,1) */
    gfx_canvas_free(c);
}

TEST(rotate_90_maps_corners) {
    fk_canvas *c = src3x2();
    uint32_t dst[6] = {0};
    rotate_blit(c, (uint8_t *)dst, 2, 3, 8, 32, 90);
    T_EQ_INT(at32((uint8_t *)dst, 8, 1, 0), 0x10);  /* src(0,0) -> (H-1-0, 0) */
    T_EQ_INT(at32((uint8_t *)dst, 8, 0, 2), 0x15);  /* src(2,1) -> (0, 2) */
    gfx_canvas_free(c);
}

TEST(rotate_180) {
    fk_canvas *c = src3x2();
    uint32_t dst[6] = {0};
    rotate_blit(c, (uint8_t *)dst, 3, 2, 12, 32, 180);
    T_EQ_INT(at32((uint8_t *)dst, 12, 2, 1), 0x10);
    T_EQ_INT(at32((uint8_t *)dst, 12, 0, 0), 0x15);
    gfx_canvas_free(c);
}

TEST(rotate_565_packs) {
    fk_canvas *c = gfx_canvas_new(1, 1);
    c->px[0] = 0xFF0000;
    uint16_t d = 0;
    rotate_blit(c, (uint8_t *)&d, 1, 1, 2, 16, 0);
    T_EQ_INT(d, 0xF800);
    gfx_canvas_free(c);
}

TEST(keymap_defaults) {
    fk_config c; config_defaults(&c, 1);
    T_EQ_INT(keymap_button_for_code(&c, 57), FK_BTN_A);
    T_EQ_INT(keymap_button_for_code(&c, 1), FK_BTN_MENU);
    T_EQ_INT(keymap_button_for_code(&c, 999), -1);
}

TEST(keymap_override) {
    fk_config c; config_defaults(&c, 1);
    c.keycode[FK_BTN_A] = 30;
    T_EQ_INT(keymap_button_for_code(&c, 30), FK_BTN_A);
    T_EQ_INT(keymap_button_for_code(&c, 57), -1);
}
