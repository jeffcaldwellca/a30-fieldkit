/* Device backend: Linux framebuffer + evdev buttons. */
#include "platform.h"
#include "gfx.h"
#include "backlight.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUTS 12
static int fb_fd = -1;
static uint8_t *fb_mem;
static size_t fb_len;
static struct fb_var_screeninfo vinfo;
static struct fb_fix_screeninfo finfo;
static int in_fds[MAX_INPUTS], n_in, grabbed_fd = -1;
static const fk_config *cfg_ref;
static int bl_saved = FK_BL_DEFAULT;
static int bl_dark;

static int open_fb(void) {
    fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fb_fd < 0) return -1;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) || ioctl(fb_fd, FBIOGET_FSCREENINFO, &finfo)) return -1;
    fb_len = finfo.smem_len;
    fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    return fb_mem == MAP_FAILED ? -1 : 0;
}

/* 1 if the device can report this key code (EV_KEY capability bits). */
static int has_key(int fd, int code) {
    unsigned long bits[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))];
    memset(bits, 0, sizeof bits);
    if (code < 0 || code > KEY_MAX || ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) < 0) return 0;
    return (bits[code / (8 * sizeof(long))] >> (code % (8 * sizeof(long)))) & 1;
}

static void open_inputs(int grab) {
    n_in = 0;
    for (int i = 0; i < 16 && n_in < MAX_INPUTS; i++) {
        char path[32];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        in_fds[n_in++] = fd;
        /* Grab the device that has the A30's buttons (event3 on stock spruceOS, but
         * found by capability so a different numbering still works). */
        if (grab && grabbed_fd < 0 && cfg_ref && has_key(fd, cfg_ref->keycode[FK_BTN_A]) &&
            has_key(fd, cfg_ref->keycode[FK_BTN_START]) && ioctl(fd, EVIOCGRAB, 1) == 0)
            grabbed_fd = fd;
    }
}

int plat_init(const fk_config *cfg) {
    cfg_ref = cfg;
    if (open_fb()) { perror("fieldkit: /dev/fb0"); return -1; }
    open_inputs(cfg->grab_input);
    bl_startup_fix(FK_LCDBL_PATH);   /* a killed run may have left it dark */
    return 0;
}

int plat_poll(fk_input *out, int max, int timeout_ms, const int *fds, int nfds) {
    struct pollfd p[MAX_INPUTS + 16];
    int np = 0;
    for (int i = 0; i < n_in; i++) p[np++] = (struct pollfd){in_fds[i], POLLIN, 0};
    for (int i = 0; i < nfds && np < MAX_INPUTS + 16; i++) p[np++] = (struct pollfd){fds[i], POLLIN, 0};
    if (poll(p, np, timeout_ms) <= 0) return 0;
    int n = 0;
    for (int i = 0; i < n_in && n < max; i++) {
        if (!(p[i].revents & POLLIN)) continue;
        struct input_event ev;
        while (n < max && read(in_fds[i], &ev, sizeof ev) == (ssize_t)sizeof ev) {
            if (ev.type != EV_KEY || ev.value == 2) continue;
            int b = keymap_button_for_code(cfg_ref, ev.code);
            if (b < 0) continue;
            out[n].kind = FK_IN_BUTTON; out[n].btn = b; out[n].pressed = ev.value == 1;
            n++;
        }
    }
    return n;
}

void plat_present(const fk_canvas *c) {
    if (!fb_mem) return;
    uint8_t *page = fb_mem + (size_t)vinfo.yoffset * finfo.line_length;
    rotate_blit(c, page, vinfo.xres, vinfo.yres, finfo.line_length, vinfo.bits_per_pixel, cfg_ref->rotation);
    ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
}

int plat_backlight(int on) {
    if (on) {
        /* Only write if it is really dark: someone else may have turned it on and set a level. */
        if (bl_dark && bl_read(FK_LCDBL_PATH) == 0) bl_on(FK_LCDBL_PATH, bl_saved);
        bl_dark = 0;
        return 0;
    }
    /* Trust the file, not our flag: it may have been overridden or an earlier write may have failed.
     * Keep the saved level if it is already 0 and we darkened it. */
    int cur = bl_read(FK_LCDBL_PATH);
    if (cur == 0 && bl_dark) return 0;
    if (bl_off(FK_LCDBL_PATH, &bl_saved)) return -1;
    bl_dark = 1;
    return 0;
}

int plat_backlight_lit(void) { return bl_read(FK_LCDBL_PATH) != 0; }

void plat_shutdown(void) {
    plat_backlight(1);
    if (grabbed_fd >= 0) ioctl(grabbed_fd, EVIOCGRAB, 0);
    for (int i = 0; i < n_in; i++) close(in_fds[i]);
    n_in = 0;
    if (fb_mem && fb_mem != MAP_FAILED) {
        memset(fb_mem + (size_t)vinfo.yoffset * finfo.line_length, 0, (size_t)vinfo.yres * finfo.line_length);
        munmap(fb_mem, fb_len);
    }
    if (fb_fd >= 0) close(fb_fd);
}

static void outf(FILE *log, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void outf(FILE *log, const char *fmt, ...) {
    va_list a;
    va_start(a, fmt); vprintf(fmt, a); va_end(a);
    if (log) { va_start(a, fmt); vfprintf(log, fmt, a); va_end(a); fflush(log); }
}

int plat_probe(const fk_config *cfg) {
    char path[600];
    snprintf(path, sizeof path, "%s/probe.log", cfg->app_dir);
    FILE *log = fopen(path, "w");
    cfg_ref = cfg;
    if (open_fb()) { outf(log, "fb0: cannot open (%s)\n", strerror(errno)); }
    else outf(log, "fb0: xres=%u yres=%u xres_virtual=%u yres_virtual=%u bpp=%u line_length=%u yoffset=%u\n",
              vinfo.xres, vinfo.yres, vinfo.xres_virtual, vinfo.yres_virtual, vinfo.bits_per_pixel,
              finfo.line_length, vinfo.yoffset);
    outf(log, "configured rotation: %d\n", cfg->rotation);
    open_inputs(0);
    for (int i = 0; i < 10; i++) {
        char dev[32], name[128] = "?";
        snprintf(dev, sizeof dev, "/dev/input/event%d", i);
        int fd = open(dev, O_RDONLY);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name), name);
        close(fd);
        outf(log, "input: %s \"%s\"\n", dev, name);
    }
    if (fb_mem) {
        fk_canvas *c = gfx_canvas_new(FK_W, FK_H);
        gfx_fill(c, 0, 0, FK_W, FK_H, FK_BG);
        for (int r = 0; r < 120; r++) gfx_fill(c, FK_W / 2 - r / 2, 40 + r, r, 1, FK_ACCENT); /* up arrow */
        gfx_fill(c, FK_W / 2 - 20, 160, 40, 120, FK_ACCENT);
        gfx_text(c, FK_W / 2 - 12, 300, "TOP", FK_FG, FK_BG);
        char msg[80];
        snprintf(msg, sizeof msg, "rotation %d - arrow should point up", cfg->rotation);
        gfx_text(c, 20, 340, msg, FK_FG, FK_BG);
        gfx_text(c, 20, 370, "Press every button. Logging for 20 s.", FK_WARN, FK_BG);
        plat_present(c);
        gfx_canvas_free(c);
    }
    time_t end = time(NULL) + 20;
    while (time(NULL) < end) {
        struct pollfd p[MAX_INPUTS];
        for (int i = 0; i < n_in; i++) p[i] = (struct pollfd){in_fds[i], POLLIN, 0};
        if (poll(p, n_in, 250) <= 0) continue;
        for (int i = 0; i < n_in; i++) {
            struct input_event ev;
            while (read(in_fds[i], &ev, sizeof ev) == (ssize_t)sizeof ev)
                if (ev.type == EV_KEY)
                    outf(log, "key: fd%d code=%d value=%d button=%d\n", i, ev.code, ev.value,
                         keymap_button_for_code(cfg, ev.code));
        }
    }
    outf(log, "probe done\n");
    if (log) fclose(log);
    plat_shutdown();
    return 0;
}
