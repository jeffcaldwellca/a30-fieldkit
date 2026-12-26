#ifndef FK_BACKLIGHT_H
#define FK_BACKLIGHT_H
#include "fk.h"

#define FK_LCDBL_PATH "/sys/devices/virtual/disp/disp/attr/lcdbl"
#define FK_BL_DEFAULT 255

/* 0..255, or -1 if the file can't be read. */
int bl_read(const char *path);
int bl_write(const char *path, int value);
/* Remembers the current level in *saved (FK_BL_DEFAULT if it is 0 or unreadable), then writes 0. */
int bl_off(const char *path, int *saved);
int bl_on(const char *path, int saved);
/* A previous run may have died with the screen off: writes FK_BL_DEFAULT if it reads 0.
 * Returns 1 if it did. */
int bl_startup_fix(const char *path);

enum { SO_PASS, SO_WAKE, SO_EAT };

typedef struct {
    int off;               /* we turned the screen off */
    int swallow;           /* the press that woke us is still held */
    fk_button swallow_btn;
    long last_ms;          /* last input handled normally */
} screen_off;

void so_init(screen_off *s, long now_ms);
void so_set_off(screen_off *s, int off, long now_ms);
/* SO_PASS: handle normally. SO_WAKE: turn the screen on and consume. SO_EAT: consume.
 * lit is the real backlight state; if it is on while we think it is off, we were overridden. */
int so_input(screen_off *s, fk_button btn, int pressed, int lit, long now_ms);
int so_idle_due(const screen_off *s, long now_ms, int after_min);
#endif
