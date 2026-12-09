/* macOS development backend: SDL2 window, Mac keys mapped to A30 buttons. */
#include <stdio.h>
#include "platform.h"
#include <SDL.h>
#include <poll.h>
#include <string.h>

static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static int passthrough;
static int dark;

int plat_init(const fk_config *cfg) {
    (void)cfg;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) goto fail;
    win = SDL_CreateWindow("Field Kit", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           FK_W * 2, FK_H * 2, SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) goto fail;
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    /* No GPU (CI, VMs, the dummy video driver): the software renderer is plenty. */
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) goto fail;
    SDL_RenderSetLogicalSize(ren, FK_W, FK_H);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, FK_W, FK_H);
    if (!tex) goto fail;
    SDL_StopTextInput();
    return 0;
fail:
    fprintf(stderr, "fieldkit: SDL: %s\n", SDL_GetError());
    return -1;
}

static int map_button_mode(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: return FK_BTN_UP;       case SDLK_DOWN: return FK_BTN_DOWN;
    case SDLK_LEFT: return FK_BTN_LEFT;   case SDLK_RIGHT: return FK_BTN_RIGHT;
    case SDLK_x: return FK_BTN_A;         case SDLK_z: return FK_BTN_B;
    case SDLK_s: return FK_BTN_X;         case SDLK_a: return FK_BTN_Y;
    case SDLK_q: return FK_BTN_L1;        case SDLK_w: return FK_BTN_R1;
    case SDLK_1: return FK_BTN_L2;        case SDLK_2: return FK_BTN_R2;
    case SDLK_RETURN: return FK_BTN_START; case SDLK_RSHIFT: return FK_BTN_SELECT;
    case SDLK_ESCAPE: return FK_BTN_MENU;
    default: return -1;
    }
}

/* In passthrough, only non-text keys map to buttons. */
static int map_passthrough(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: return FK_BTN_UP;       case SDLK_DOWN: return FK_BTN_DOWN;
    case SDLK_LEFT: return FK_BTN_LEFT;   case SDLK_RIGHT: return FK_BTN_RIGHT;
    case SDLK_RETURN: return FK_BTN_START; case SDLK_BACKSPACE: return FK_BTN_B;
    case SDLK_TAB: return FK_BTN_Y;       case SDLK_ESCAPE: return FK_BTN_MENU;
    default: return -1;
    }
}

static int translate(const SDL_Event *e, fk_input *in) {
    memset(in, 0, sizeof *in);
    if (e->type == SDL_QUIT) { in->kind = FK_IN_QUIT; return 1; }
    if (e->type == SDL_TEXTINPUT && passthrough) {
        in->kind = FK_IN_TEXT;
        snprintf(in->text, sizeof in->text, "%s", e->text.text);
        return 1;
    }
    if (e->type != SDL_KEYDOWN && e->type != SDL_KEYUP) return 0;
    SDL_Keycode k = e->key.keysym.sym;
    int down = e->type == SDL_KEYDOWN;
    if (k == SDLK_F1) {
        if (down && !e->key.repeat) {
            passthrough = !passthrough;
            if (passthrough) SDL_StartTextInput(); else SDL_StopTextInput();
            SDL_SetWindowTitle(win, passthrough ? "Field Kit (typing: F1 for buttons)" : "Field Kit (buttons: F1 to type)");
        }
        return 0;
    }
    if (e->key.repeat) return 0; /* the app does its own key repeat */
    if (passthrough && down && (e->key.keysym.mod & KMOD_CTRL) && k >= SDLK_a && k <= SDLK_z) {
        in->kind = FK_IN_TEXT;
        in->text[0] = (char)((k - SDLK_a) + 1);
        return 1;
    }
    int b = passthrough ? map_passthrough(k) : map_button_mode(k);
    if (b < 0) return 0;
    in->kind = FK_IN_BUTTON; in->btn = b; in->pressed = down;
    return 1;
}

int plat_poll(fk_input *out, int max, int timeout_ms, const int *fds, int nfds) {
    int n = 0, waited = 0;
    for (;;) {
        SDL_Event e;
        while (n < max && SDL_PollEvent(&e)) n += translate(&e, &out[n]);
        if (n) return n;
        struct pollfd p[16];
        int np = nfds > 16 ? 16 : nfds;
        for (int i = 0; i < np; i++) { p[i].fd = fds[i]; p[i].events = POLLIN; p[i].revents = 0; }
        int slice = timeout_ms - waited < 8 ? timeout_ms - waited : 8;
        if (slice < 0) slice = 0;
        int r = poll(p, np, slice);
        if (r > 0) return 0;
        waited += slice;
        if (waited >= timeout_ms) return 0;
    }
}

void plat_present(const fk_canvas *c) {
    void *pixels; int pitch;
    if (SDL_LockTexture(tex, NULL, &pixels, &pitch) == 0) {
        for (int y = 0; y < c->h; y++) memcpy((char *)pixels + y * pitch, c->px + y * c->w, c->w * 4);
        SDL_UnlockTexture(tex);
    }
    SDL_RenderClear(ren);
    if (!dark) SDL_RenderCopy(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}

int plat_backlight(int on) {
    dark = !on;
    if (ren) { SDL_RenderClear(ren); if (!dark && tex) SDL_RenderCopy(ren, tex, NULL, NULL); SDL_RenderPresent(ren); }
    return 0;
}

int plat_backlight_lit(void) { return !dark; }

void plat_shutdown(void) {
    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
}

int plat_probe(const fk_config *cfg) {
    (void)cfg;
    fprintf(stderr, "probe runs on the device only\n");
    return 1;
}
