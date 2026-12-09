#include "backlight.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int bl_read(const char *path) {
    char buf[32];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    char *end;
    long v = strtol(buf, &end, 10);
    if (end == buf || v < 0 || v > 255) return -1;
    return (int)v;
}

int bl_write(const char *path, int value) {
    char buf[16];
    int len = snprintf(buf, sizeof buf, "%d\n", value);
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, buf, (size_t)len);
    int rc = (close(fd) == 0 && n == len) ? 0 : -1;
    return rc;
}

int bl_off(const char *path, int *saved) {
    int cur = bl_read(path);
    *saved = cur > 0 ? cur : FK_BL_DEFAULT;
    return bl_write(path, 0);
}

int bl_on(const char *path, int saved) {
    return bl_write(path, saved > 0 ? saved : FK_BL_DEFAULT);
}

int bl_startup_fix(const char *path) {
    if (bl_read(path) != 0) return 0;
    return bl_write(path, FK_BL_DEFAULT) == 0;
}

void so_init(screen_off *s, long now_ms) {
    memset(s, 0, sizeof *s);
    s->last_ms = now_ms;
}

void so_set_off(screen_off *s, int off, long now_ms) {
    s->off = off;
    s->last_ms = now_ms;
}

int so_input(screen_off *s, fk_button btn, int pressed, int lit, long now_ms) {
    if (s->off && lit) s->off = 0;
    if (s->off) {
        if (!pressed) return SO_EAT;
        s->off = 0;
        s->swallow = 1;
        s->swallow_btn = btn;
        s->last_ms = now_ms;
        return SO_WAKE;
    }
    if (s->swallow && !pressed && btn == s->swallow_btn) {
        s->swallow = 0;
        return SO_EAT;
    }
    s->last_ms = now_ms;
    return SO_PASS;
}

int so_idle_due(const screen_off *s, long now_ms, int after_min) {
    return !s->off && after_min > 0 && now_ms - s->last_ms >= (long)after_min * 60000;
}
