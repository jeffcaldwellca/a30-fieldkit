#ifndef FK_FK_H
#define FK_FK_H
#include <stdint.h>

#define FK_VERSION "0.1.0"
#define FK_W 640
#define FK_H 480
#define FK_CELL_W 8
#define FK_CELL_H 16

#define FK_BG     0x101418u
#define FK_FG     0xD0D0D0u
#define FK_ACCENT 0x4FC3F7u
#define FK_WARN   0xFFB74Du
#define FK_ERR    0xEF5350u
#define FK_DIM    0x6B7785u

typedef struct { int w, h; uint32_t *px; } fk_canvas;

typedef enum {
    FK_BTN_UP, FK_BTN_DOWN, FK_BTN_LEFT, FK_BTN_RIGHT,
    FK_BTN_A, FK_BTN_B, FK_BTN_X, FK_BTN_Y,
    FK_BTN_L1, FK_BTN_L2, FK_BTN_R1, FK_BTN_R2,
    FK_BTN_START, FK_BTN_SELECT, FK_BTN_MENU,
    FK_BTN_COUNT
} fk_button;
#endif
