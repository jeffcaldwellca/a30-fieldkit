#ifndef FK_KEYBOARD_H
#define FK_KEYBOARD_H
#include <stdint.h>
#include "fk.h"
#include "config.h"

typedef enum {
    FK_KEY_NONE = 0, FK_KEY_ENTER, FK_KEY_TAB, FK_KEY_BACKSPACE, FK_KEY_ESC,
    FK_KEY_UP, FK_KEY_DOWN, FK_KEY_LEFT, FK_KEY_RIGHT,
    FK_KEY_HOME, FK_KEY_END, FK_KEY_PGUP, FK_KEY_PGDN, FK_KEY_DEL, FK_KEY_INS,
    FK_KEY_F1 /* F1..F10 are consecutive */
} fk_key;

typedef enum { KA_CHAR, KA_KEY, KA_STRING } kb_action_kind;
typedef struct { kb_action_kind kind; uint32_t ch; int ctrl; fk_key key; const char *str; } kb_action;
typedef struct { kb_action act[4]; int nact; int toggled; int scroll; } kb_out;

#define KB_LAYERS 3
#define KB_ROWS 5          /* rows 0-3 keys, row 4 quick strings */
typedef struct { int visible; int layer; int row, col; int ctrl; } kb_state;

void kb_init(kb_state *k);
/* MENU is not handled here; the main loop owns it. */
kb_out kb_press(kb_state *k, fk_button b, const fk_config *cfg);
int kb_height_px(void);
void kb_draw(const kb_state *k, fk_canvas *c, const fk_config *cfg);
#endif
