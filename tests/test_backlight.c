#include "t.h"
#include "../src/backlight.h"
#include <stdlib.h>
#include <unistd.h>

static void tmpfile_with(char *p, const char *text) {
    strcpy(p, "/tmp/fk_bl_XXXXXX");
    int fd = mkstemp(p);
    if (text) { if (write(fd, text, strlen(text)) < 0) {} }
    close(fd);
}

TEST(bl_off_on_round_trip) {
    char p[64]; tmpfile_with(p, "180\n");
    int saved = 0;
    T_EQ_INT(bl_off(p, &saved), 0);
    T_EQ_INT(saved, 180);
    T_EQ_INT(bl_read(p), 0);
    T_EQ_INT(bl_on(p, saved), 0);
    T_EQ_INT(bl_read(p), 180);
    unlink(p);
}

TEST(bl_off_saves_default_when_zero_or_missing) {
    char p[64]; tmpfile_with(p, "0");
    int saved = 0;
    T_EQ_INT(bl_off(p, &saved), 0);
    T_EQ_INT(saved, 255);
    unlink(p);
    saved = 0;
    T_EQ_INT(bl_off(p, &saved), -1);
    T_EQ_INT(saved, 255);
}

TEST(bl_startup_restores_dark_screen) {
    char p[64]; tmpfile_with(p, "0");
    T_EQ_INT(bl_startup_fix(p), 1);
    T_EQ_INT(bl_read(p), 255);
    unlink(p);
    tmpfile_with(p, "120");
    T_EQ_INT(bl_startup_fix(p), 0);
    T_EQ_INT(bl_read(p), 120);
    unlink(p);
}

TEST(so_wake_swallows_hold_and_release) {
    screen_off s; so_init(&s, 0); so_set_off(&s, 1, 0);
    T_EQ_INT(so_input(&s, FK_BTN_DOWN, 1, 0, 10), SO_WAKE);
    T_EQ_INT(so_input(&s, FK_BTN_DOWN, 0, 1, 20), SO_EAT);
    T_EQ_INT(so_input(&s, FK_BTN_DOWN, 1, 1, 30), SO_PASS);
}

TEST(so_wake_on_menu_does_not_exit) {
    screen_off s; so_init(&s, 0); so_set_off(&s, 1, 0);
    T_EQ_INT(so_input(&s, FK_BTN_MENU, 1, 0, 10), SO_WAKE);
    T_EQ_INT(so_input(&s, FK_BTN_MENU, 0, 1, 20), SO_EAT);
}

TEST(so_lit_out_of_band_passes) {
    screen_off s; so_init(&s, 0); so_set_off(&s, 1, 0);
    T_EQ_INT(so_input(&s, FK_BTN_A, 1, 1, 10), SO_PASS);
    T_EQ_INT(s.off, 0);
}

TEST(so_idle_due_timing) {
    screen_off s; so_init(&s, 0);
    T_EQ_INT(so_idle_due(&s, 119999, 2), 0);
    T_EQ_INT(so_idle_due(&s, 120000, 2), 1);
    T_EQ_INT(so_idle_due(&s, 120000, 0), 0);
    T_EQ_INT(so_input(&s, FK_BTN_A, 1, 1, 100000), SO_PASS);
    T_EQ_INT(so_idle_due(&s, 120000, 2), 0);
    T_EQ_INT(so_idle_due(&s, 220000, 2), 1);
}
