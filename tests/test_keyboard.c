#include "t.h"
#include "../src/keyboard.h"

static fk_config cfg;
static kb_state k;
static void setup(void) { config_defaults(&cfg, 1); kb_init(&k); k.visible = 1; }
static kb_out press(fk_button b) { return kb_press(&k, b, &cfg); }

TEST(kb_types_letter) {
    setup();
    press(FK_BTN_DOWN);                 /* row 1 col 0 = 'q' */
    kb_out o = press(FK_BTN_A);
    T_EQ_INT(o.nact, 1);
    T_EQ_INT(o.act[0].kind, KA_CHAR);
    T_EQ_INT(o.act[0].ch, 'q');
    T_EQ_INT(o.act[0].ctrl, 0);
}

TEST(kb_ctrl_c) {
    setup();
    press(FK_BTN_L2);                   /* arm ctrl */
    press(FK_BTN_DOWN); press(FK_BTN_DOWN); press(FK_BTN_DOWN); /* row 3: z x c */
    press(FK_BTN_RIGHT); press(FK_BTN_RIGHT);
    kb_out o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].ch, 'c');
    T_EQ_INT(o.act[0].ctrl, 1);
    o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].ctrl, 0);
}

TEST(kb_layer_cycle) {
    setup();
    press(FK_BTN_R1); T_EQ_INT(k.layer, 1);
    press(FK_BTN_R1); T_EQ_INT(k.layer, 2);
    press(FK_BTN_R1); T_EQ_INT(k.layer, 0);
    press(FK_BTN_L1); T_EQ_INT(k.layer, 2);
}

TEST(kb_upper_layer_types_upper) {
    setup();
    press(FK_BTN_R1); press(FK_BTN_DOWN);
    kb_out o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].ch, 'Q');
}

TEST(kb_wrap_and_clamp) {
    setup();
    press(FK_BTN_LEFT);
    T_EQ_INT(k.col, 11);
    press(FK_BTN_DOWN); press(FK_BTN_DOWN); press(FK_BTN_DOWN);
    T_EQ_INT(k.row, 3);
    T_EQ_INT(k.col, 10);
    press(FK_BTN_UP); press(FK_BTN_UP); press(FK_BTN_UP); press(FK_BTN_UP);
    T_EQ_INT(k.row, 4);                 /* wraps from row 0 to the quick row */
}

TEST(kb_quick_row) {
    setup();
    press(FK_BTN_UP);                   /* row 0 -> row 4 */
    kb_out o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].kind, KA_STRING);
    T_EQ_STR(o.act[0].str, "ls -la");
}

TEST(kb_special_layer_keys) {
    setup();
    press(FK_BTN_L1);                   /* special layer */
    kb_out o = press(FK_BTN_A);         /* Esc */
    T_EQ_INT(o.act[0].kind, KA_KEY);
    T_EQ_INT(o.act[0].key, FK_KEY_ESC);
    press(FK_BTN_DOWN);                 /* ^C row */
    o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].ch, 'c');
    T_EQ_INT(o.act[0].ctrl, 1);
}

TEST(kb_buttons_when_visible) {
    setup();
    T_EQ_INT(press(FK_BTN_B).act[0].key, FK_KEY_BACKSPACE);
    T_EQ_INT(press(FK_BTN_X).act[0].ch, ' ');
    T_EQ_INT(press(FK_BTN_Y).act[0].key, FK_KEY_TAB);
    T_EQ_INT(press(FK_BTN_START).act[0].key, FK_KEY_ENTER);
    T_EQ_INT(press(FK_BTN_R2).act[0].key, FK_KEY_ESC);
}

TEST(kb_hidden_arrows) {
    setup(); k.visible = 0;
    kb_out o = press(FK_BTN_UP);
    T_EQ_INT(o.act[0].kind, KA_KEY);
    T_EQ_INT(o.act[0].key, FK_KEY_UP);
    T_EQ_INT(press(FK_BTN_A).nact, 0);
    o = press(FK_BTN_L2);
    T_EQ_INT(o.act[0].ch, 'c');
    T_EQ_INT(o.act[0].ctrl, 1);
}

TEST(kb_hidden_scroll) {
    setup(); k.visible = 0;
    kb_out o = press(FK_BTN_L1);
    T_EQ_INT(o.scroll, -1);
    T_EQ_INT(o.nact, 0);
    T_EQ_INT(press(FK_BTN_R1).scroll, 1);
}

TEST(kb_select_toggles) {
    setup();
    kb_out o = press(FK_BTN_SELECT);
    T_EQ_INT(o.toggled, 1);
    T_EQ_INT(k.visible, 0);
    press(FK_BTN_SELECT);
    T_EQ_INT(k.visible, 1);
}

TEST(kb_height) { T_EQ_INT(kb_height_px(), 114); }

TEST(kb_capital_letter_is_one_shot) {
    setup();
    press(FK_BTN_R1);                  /* ABC */
    press(FK_BTN_DOWN);                /* Q */
    T_EQ_INT(press(FK_BTN_A).act[0].ch, 'Q');
    T_EQ_INT(k.layer, 0);              /* back to abc after one capital */
    press(FK_BTN_R1);
    press(FK_BTN_UP);                  /* row 0: ! @ # ... */
    T_EQ_INT(press(FK_BTN_A).act[0].ch, '!');
    T_EQ_INT(k.layer, 1);              /* symbols keep the layer */
}

TEST(kb_ctrl_on_abc_still_one_shot) {
    setup();
    press(FK_BTN_R1);                  /* ABC */
    press(FK_BTN_L2);                  /* ctrl */
    press(FK_BTN_DOWN);                /* Q */
    kb_out o = press(FK_BTN_A);
    T_EQ_INT(o.act[0].ch, 'q');
    T_EQ_INT(o.act[0].ctrl, 1);
    T_EQ_INT(k.layer, 0);
}
