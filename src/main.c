#include "backlight.h"
#include "cli.h"
#include "config.h"
#include "gfx.h"
#include "keyboard.h"
#include "logshell.h"
#include "netinfo.h"
#include "platform.h"
#include "presets.h"
#include "sshd.h"
#include "sysinfo.h"
#include "timesrc.h"
#include "tor.h"
#include "ui_presets.h"
#include "term.h"
#include "transcript.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

enum { MODE_TERM, MODE_PRESETS };
#define STATUS_H 16

typedef struct {
    fk_config cfg;
    fk_canvas *c;
    int mode;
    term *t;
    FILE *sess;
    char sess_path[1024];
    long sess_start;
    kb_state kb;
    screen_off so;
    int menu_down; long menu_t;
    int held; fk_button held_btn; long next_repeat;
    int quit;
    char screenshot[512]; long screenshot_at;
    char demo_type[512]; long demo_at;
    char press[256]; long press_at; int press_pos;
    char env_home[600], env_env[600];
    ui_presets *ui;
    preset presets[32];
    netinfo ni; long ni_at;
    uint32_t last_ip;
    int dirty;
    sysinfo si; long si_at;
    long last_second;
    tor_state fake_tor; int fake_tor_on;   /* debug: --fake-tor-ready */
} app;

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void exe_dir(char *out, size_t n) {
    char path[PATH_MAX] = "";
#ifdef __APPLE__
    uint32_t sz = sizeof path;
    if (_NSGetExecutablePath(path, &sz) != 0) path[0] = 0;
#else
    ssize_t l = readlink("/proc/self/exe", path, sizeof path - 1);
    path[l > 0 ? l : 0] = 0;
#endif
    char *slash = strrchr(path, '/');
    if (slash) *slash = 0;
    snprintf(out, n, "%s", path[0] ? path : ".");
}

static const netinfo *net(app *a) {
    if (now_ms() - a->ni_at > 5000 || !a->ni_at) { netinfo_read(a->cfg.iface, &a->ni); a->ni_at = now_ms(); }
    return &a->ni;
}

static void fill_context(app *a, log_context *ctx) {
    log_context_fill(ctx, net(a), a->cfg.iface);
}

/* ---- terminal geometry and lifecycle ---- */

static int term_rows_for(app *a) {
    int h = FK_H - STATUS_H - (a->kb.visible ? kb_height_px() : 0);
    return h / FK_CELL_H;
}

static void open_session_log(app *a) {
    a->sess = NULL;
    if (!a->cfg.sessions_log) return;
    char dir[700];
    snprintf(dir, sizeof dir, "%s/logs/sessions", a->cfg.app_dir);
    if (mkdirs(dir)) return;
    a->sess = log_create(a->sess_path, sizeof a->sess_path, dir, time(NULL), "device");
    if (!a->sess) return;
    log_context ctx;
    fill_context(a, &ctx);
    const char *kv[] = {"session", "device"};
    log_header(a->sess, "session", &ctx, kv, 1);
}

static void start_shell(app *a) {
    open_session_log(a);
    snprintf(a->env_home, sizeof a->env_home, "FK_HOME=%s", a->cfg.app_dir);
    snprintf(a->env_env, sizeof a->env_env, "ENV=%s/etc/profile", a->cfg.app_dir);
    char *env[] = {a->env_home, a->env_env, NULL};
    a->t = term_open(a->cfg.shell, term_rows_for(a), FK_W / FK_CELL_W, a->sess, env);
    a->sess_start = now_ms();
    if (!a->t && a->sess) {      /* couldn't get a pty: close the log properly */
        log_footer(a->sess, "failed to start shell", 0);
        fclose(a->sess);
        a->sess = NULL;
    }
}

static void end_shell(app *a) {
    if (!a->t) return;
    term *t = a->t;
    a->t = NULL;
    int exited = term_pump(t) < 0;
    int code = term_close(t);
    if (a->sess) {
        char status[32];
        if (exited) snprintf(status, sizeof status, "exit %d", code);
        else snprintf(status, sizeof status, "closed");
        log_footer(a->sess, status, (now_ms() - a->sess_start) / 1000.0);
        fclose(a->sess);
        a->sess = NULL;
    }
}

/* ---- drawing ---- */

#define BAR_BG 0x0B0F12

static const sysinfo *sys(app *a) {
    if (!a->si_at || now_ms() - a->si_at > 10000) { sysinfo_read(a->cfg.iface, &a->si); a->si_at = now_ms(); }
    return &a->si;
}

/* Draws right-to-left; returns the new right edge. */
static int draw_text_left_of(fk_canvas *c, int right, const char *s, uint32_t fg) {
    int w = (int)strlen(s) * FK_CELL_W;
    gfx_text(c, right - w, 0, s, fg, BAR_BG);
    return right - w;
}

static int draw_battery(fk_canvas *c, int right, const sysinfo *si) {
    if (si->battery < 0) return right;
    char pct[8];
    snprintf(pct, sizeof pct, "%d%%", si->battery);
    uint32_t col = si->charging ? FK_ACCENT : si->battery <= 15 ? FK_ERR : si->battery <= 30 ? FK_WARN : FK_FG;
    right = draw_text_left_of(c, right, pct, col) - 3;
    int x = right - 20, y = 4;
    gfx_fill(c, x, y, 18, 9, col);                 /* outline */
    gfx_fill(c, x + 1, y + 1, 16, 7, BAR_BG);
    gfx_fill(c, x + 18, y + 3, 2, 3, col);         /* nub */
    int fill = si->battery * 14 / 100;
    if (fill < 1 && si->battery > 0) fill = 1;
    gfx_fill(c, x + 2, y + 2, fill, 5, col);
    return x - 6;
}

static int draw_wifi(fk_canvas *c, int right, const sysinfo *si, int connected) {
    if (si->wifi_bars < 0 && !connected) return right;
    int bars = si->wifi_bars < 0 ? (connected ? 4 : 0) : si->wifi_bars;
    int x = right - 15;
    for (int i = 0; i < 4; i++) {
        int h = 3 + i * 3;
        gfx_fill(c, x + i * 4, 14 - h, 3, h, i < bars ? (bars <= 1 ? FK_WARN : FK_FG) : 0x2A333C);
    }
    return x - 6;
}

static void draw_status(app *a) {
    fk_canvas *c = a->c;
    gfx_fill(c, 0, 0, c->w, STATUS_H, BAR_BG);
    int x = 4;
    x += 8 * gfx_text(c, x, 0, " TERMINAL ", a->mode == MODE_TERM ? BAR_BG : FK_DIM,
                      a->mode == MODE_TERM ? FK_ACCENT : BAR_BG);
    x += 8;
    gfx_text(c, x, 0, " PRESETS ", a->mode == MODE_PRESETS ? BAR_BG : FK_DIM,
             a->mode == MODE_PRESETS ? FK_ACCENT : BAR_BG);

    /* right side, drawn right to left: clock, battery, Wi-Fi + IP, LOG, SSH */
    char clock[16];
    time_t t = time(NULL);
    struct tm tm; localtime_r(&t, &tm);
    strftime(clock, sizeof clock, "%H:%M", &tm);
    int unsynced = timesrc_kind() == TS_UNSYNCED;
    if (unsynced) strcat(clock, "!");
    int r = draw_text_left_of(c, c->w - 4, clock, unsynced ? FK_WARN : FK_FG) - 10;
    r = draw_battery(c, r, sys(a));
    const netinfo *ni = net(a);
    char ip[20] = "offline";
    if (ni->ip) snprintf(ip, sizeof ip, "%u.%u.%u.%u", ni->ip >> 24, (ni->ip >> 16) & 255, (ni->ip >> 8) & 255, ni->ip & 255);
    r = draw_text_left_of(c, r, ip, ni->ip ? FK_FG : FK_DIM) - 4;
    r = draw_wifi(c, r, sys(a), ni->ip != 0);
    if (a->cfg.sessions_log) r = draw_text_left_of(c, r, "LOG", FK_DIM) - 8;
    uip_state st = uip_status(a->ui);
    if (st != UIP_IDLE) {
        const char *w = st == UIP_RUNNING ? "RUN" : st == UIP_DONE_OK ? "DONE" : "FAIL";
        uint32_t col = st == UIP_RUNNING ? FK_ACCENT : st == UIP_DONE_OK ? 0x81C784 : FK_WARN;
        r = draw_text_left_of(c, r, w, col) - 8;
    }
    if (sshd_running()) {
        char ssh[24];
        int conns = sshd_connections_cached();
        if (conns) snprintf(ssh, sizeof ssh, "SSH %d (%d)", a->cfg.ssh_port, conns);
        else snprintf(ssh, sizeof ssh, "SSH %d", a->cfg.ssh_port);
        r = draw_text_left_of(c, r, ssh, FK_ACCENT) - 8;
    }
    /* TOR: accent when reachable, dim while connecting or about to be restarted, red if
     * it stopped with a note. */
    const tor_state *ts = a->fake_tor_on ? &a->fake_tor : tor_state_cached(&a->cfg);
    if (ts->running || ts->wanted || ts->note[0])
        draw_text_left_of(c, r, "TOR", ts->ready ? FK_ACCENT : ts->running || ts->wanted ? FK_DIM : FK_ERR);
}

static void draw_term_mode(app *a) {
    fk_canvas *c = a->c;
    int rows = term_rows_for(a);
    gfx_fill(c, 0, STATUS_H, c->w, c->h - STATUS_H, FK_BG);
    if (a->t) {
        term_render(a->t, c, STATUS_H, rows);
    } else {
        gfx_text(c, 16, STATUS_H + 32, "Shell exited.", FK_WARN, FK_BG);
        gfx_text(c, 16, STATUS_H + 56, "Press A or Start for a new shell.", FK_FG, FK_BG);
    }
    if (a->kb.visible) kb_draw(&a->kb, c, &a->cfg);
}

static void draw_presets_mode(app *a) {
    uip_draw(a->ui, a->c, STATUS_H);
    if (uip_screen(a->ui) != UI_RUNNING) uip_seen(a->ui);   /* the result is on screen now */
}

static void render(app *a) {
    if (a->mode == MODE_TERM) draw_term_mode(a); else draw_presets_mode(a);
    draw_status(a);
    plat_present(a->c);
}

static int write_bmp(const fk_canvas *c, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int row = c->w * 3, pad = (4 - row % 4) % 4, size = (row + pad) * c->h;
    unsigned char h[54] = {'B', 'M'};
    int fs = 54 + size;
    memcpy(h + 2, &fs, 4); h[10] = 54; h[14] = 40;
    memcpy(h + 18, &c->w, 4); memcpy(h + 22, &c->h, 4);
    h[26] = 1; h[28] = 24; memcpy(h + 34, &size, 4);
    fwrite(h, 1, 54, f);
    for (int y = c->h - 1; y >= 0; y--) {
        for (int x = 0; x < c->w; x++) {
            uint32_t p = c->px[y * c->w + x];
            unsigned char px[3] = {p & 0xFF, (p >> 8) & 0xFF, (p >> 16) & 0xFF};
            fwrite(px, 1, 3, f);
        }
        static const unsigned char z[3] = {0};
        fwrite(z, 1, pad, f);
    }
    return fclose(f);
}

/* ---- input ---- */

static int repeats(fk_button b) {
    return b == FK_BTN_UP || b == FK_BTN_DOWN || b == FK_BTN_LEFT || b == FK_BTN_RIGHT || b == FK_BTN_B;
}

static void term_button(app *a, fk_button b) {
    if (!a->t) {
        if (b == FK_BTN_A || b == FK_BTN_START) start_shell(a);
        return;
    }
    kb_out o = kb_press(&a->kb, b, &a->cfg);
    for (int i = 0; i < o.nact; i++) term_send(a->t, &o.act[i]);
    if (o.scroll) term_scroll(a->t, o.scroll);
    if (o.toggled) term_resize(a->t, term_rows_for(a), FK_W / FK_CELL_W);
}

static void handle_button(app *a, fk_button b) {
    if (a->mode == MODE_TERM) term_button(a, b);
    else uip_button(a->ui, b);
}

static void handle_input(app *a, const fk_input *in) {
    long now = now_ms();
    if (in->kind == FK_IN_QUIT) { a->quit = 1; return; }
    if (in->kind == FK_IN_TEXT) {
        if (a->mode == MODE_TERM && a->t) {
            kb_action act = {KA_STRING, 0, 0, FK_KEY_NONE, in->text};
            term_send(a->t, &act);
        }
        return;
    }
    int r = so_input(&a->so, in->btn, in->pressed, plat_backlight_lit(), now);
    if (r == SO_WAKE) { plat_backlight(1); a->held = 0; a->menu_down = 0; a->dirty = 1; return; }
    if (r == SO_EAT) return;
    if (in->btn == FK_BTN_MENU) {
        if (in->pressed) { a->menu_down = 1; a->menu_t = now; }
        else if (a->menu_down) {
            a->menu_down = 0;
            if (now - a->menu_t < 600) a->mode = a->mode == MODE_TERM ? MODE_PRESETS : MODE_TERM;
        }
        return;
    }
    if (!in->pressed) {
        if (a->held && a->held_btn == in->btn) a->held = 0;
        return;
    }
    if (repeats(in->btn)) { a->held = 1; a->held_btn = in->btn; a->next_repeat = now + 400; }
    handle_button(a, in->btn);
}

/* Device: sync the clock at startup and whenever Wi-Fi (re)connects, until synced. */
static void auto_ntp(app *a) {
    uint32_t ip = net(a)->ip;
    if (a->cfg.is_device && ip && !a->last_ip && timesrc_kind() == TS_UNSYNCED && !timesrc_ntp_running()) {
        char busybox[600];
        snprintf(busybox, sizeof busybox, "%s/bin/busybox", a->cfg.app_dir);
        timesrc_ntp_start(busybox, a->cfg.ntp_server, 15);
    }
    a->last_ip = ip;
}

/* Debug: --press "down,down,a" injects one button every 300 ms. */
static void debug_press(app *a) {
    static const char *names[FK_BTN_COUNT] = {"up", "down", "left", "right", "a", "b", "x", "y",
                                              "l1", "l2", "r1", "r2", "start", "select", "menu"};
    char tok[16];
    int n = 0;
    while (a->press[a->press_pos] && a->press[a->press_pos] != ',' && n < 15) tok[n++] = a->press[a->press_pos++];
    tok[n] = 0;
    if (a->press[a->press_pos] == ',') a->press_pos++;
    for (int b = 0; b < FK_BTN_COUNT; b++)
        if (!strcmp(tok, names[b])) {
            if (b == FK_BTN_MENU) a->mode = a->mode == MODE_TERM ? MODE_PRESETS : MODE_TERM;
            else handle_button(a, (fk_button)b);
        }
    a->press_at = a->press[a->press_pos] ? now_ms() + 300 : 0;
}

/* ---- main ---- */

static volatile sig_atomic_t g_quit;
static void on_quit_signal(int s) { (void)s; g_quit = 1; }

/* SIGTERM/SIGINT/SIGHUP (kill over SSH, shutdown) take the normal exit path, so
 * logs get their footers and child processes are stopped. No SA_RESTART: poll wakes. */
static void install_quit_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_quit_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}

/* ---- shell commands that can cut their own SSH session ---- */

typedef int (*detached_fn)(fk_config *cfg, char *err, size_t n);

static int do_ssh_stop(fk_config *cfg, char *err, size_t n) { (void)cfg; (void)err; (void)n; sshd_stop(); return 0; }
static int do_tor_stop(fk_config *cfg, char *err, size_t n) { (void)cfg; (void)err; (void)n; remote_stop(); return 0; }
static int do_tor_start(fk_config *cfg, char *err, size_t n) { return remote_start(cfg, err, n); }

/* Stopping Tor or SSH can drop the SSH session running this very command, and the
 * log-shell then hangs up and kills the command's process group: the stop would end
 * halfway. So fn runs in a child in its own session that ignores SIGHUP and SIGPIPE and
 * doesn't touch the session's stdio. It reports "<rc> <err>\n" through a pipe, which the
 * parent waits for, so the command is still synchronous when the session survives.
 * Then the child finishes a clock sync that remote_start began (in the command's
 * process group it would be killed as soon as the command returned). Returns fn's
 * result with err set, or -1 if the child couldn't run or report. */
static int run_detached(detached_fn fn, fk_config *cfg, char *err, size_t n) {
    int pfd[2];
    if (pipe(pfd)) { snprintf(err, n, "Cannot make a pipe (%s)", strerror(errno)); return -1; }
    fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
    fflush(NULL);
    pid_t c = fork();
    if (c < 0) {
        close(pfd[0]); close(pfd[1]);
        snprintf(err, n, "Cannot fork (%s)", strerror(errno));
        return -1;
    }
    if (c == 0) {
        close(pfd[0]);
        setsid();
        signal(SIGHUP, SIG_IGN);
        signal(SIGPIPE, SIG_IGN);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        char e[256] = "", msg[300];
        int rc = fn(cfg, e, sizeof e);
        for (char *q = e; *q; q++) if (*q == '\n') *q = ' ';
        int len = snprintf(msg, sizeof msg, "%d %s\n", rc, e);
        if (write(pfd[1], msg, (size_t)len) != len) { /* the parent is gone: nobody to tell */ }
        close(pfd[1]);
        while (timesrc_ntp_running()) { timesrc_ntp_poll(); usleep(100000); }   /* saves the time source */
        _exit(0);
    }
    close(pfd[1]);
    /* Read up to the newline, not EOF: the clock-sync helper holds a copy of the pipe. */
    char buf[300];
    size_t got = 0;
    while (got < sizeof buf - 1 && !memchr(buf, '\n', got)) {
        ssize_t r = read(pfd[0], buf + got, sizeof buf - 1 - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(pfd[0]);
    waitpid(c, NULL, WNOHANG);   /* still syncing the clock: init reaps it later */
    buf[got] = 0;
    char *nl = strchr(buf, '\n'), *sp = strchr(buf, ' ');
    if (!nl || !sp || sp > nl) { snprintf(err, n, "The command stopped before it finished"); return -1; }
    *nl = 0;
    snprintf(err, n, "%s", sp + 1);
    return atoi(buf);
}

static void usage(FILE *f) {
    fprintf(f, "usage: fieldkit [--app-dir DIR]              the app (screen and buttons)\n"
               "       fieldkit --list                        the presets\n"
               "       fieldkit --run ID [--target VALUE] [--yes]\n"
               "                                              run a preset; asks first unless --yes\n"
               "       fieldkit --save-found                  last Find hosts results -> targets/found-<subnet>.txt\n"
               "       fieldkit --status                      SSH and remote access: on or off, who is connected\n"
               "       fieldkit --ssh-start | --ssh-stop\n"
               "       fieldkit --tor-start | --tor-stop      remote access over Tor (--status shows the address)\n"
               "       fieldkit --probe | --version | --help\n"
               "       debug: [--screenshot FILE.bmp --after MS] [--type TEXT] [--presets] [--press a,b,...]\n"
               "              [--fake-tor-ready ONION]\n");
}

int main(int argc, char **argv) {
    static app A;
    app *a = &A;
    /* The device build is the framebuffer backend on Linux; the SDL build
     * (FK_DESKTOP, macOS or Linux) is the desktop one. */
    int is_device =
#if defined(__linux__) && !defined(FK_DESKTOP)
        1;
#else
        0;
#endif
    /* Predictable permissions for logs, state and dropbear's pid file whatever
     * umask the launcher left (a 0666 pid file would be rejected as untrusted). */
    umask(022);
    config_defaults(&a->cfg, is_device);
    exe_dir(a->cfg.app_dir, sizeof a->cfg.app_dir);
    int probe = 0, logshell = 0, ssh_cmd = 0, after = 1500, list = 0, status = 0, save_found = 0, watch = 0, yes = 0;
    int tor_cmd = 0;
    const char *run_id = NULL, *run_target = NULL, *fake_onion = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--app-dir") && i + 1 < argc) snprintf(a->cfg.app_dir, sizeof a->cfg.app_dir, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--probe")) probe = 1;
        else if (!strcmp(argv[i], "--log-shell")) logshell = 1;
        else if (!strcmp(argv[i], "--ssh-start")) ssh_cmd = 1;
        else if (!strcmp(argv[i], "--ssh-stop")) ssh_cmd = 2;
        else if (!strcmp(argv[i], "--ssh-watch")) watch = 1;
        else if (!strcmp(argv[i], "--tor-start")) tor_cmd = 1;
        else if (!strcmp(argv[i], "--tor-stop")) tor_cmd = 2;
        else if (!strcmp(argv[i], "--list")) list = 1;
        else if (!strcmp(argv[i], "--run") && i + 1 < argc) run_id = argv[++i];
        else if (!strcmp(argv[i], "--target") && i + 1 < argc) run_target = argv[++i];
        else if (!strcmp(argv[i], "--yes")) yes = 1;
        else if (!strcmp(argv[i], "--save-found")) save_found = 1;
        else if (!strcmp(argv[i], "--status")) status = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--version")) { printf("fieldkit %s\n", FK_VERSION); return 0; }
        else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) snprintf(a->screenshot, sizeof a->screenshot, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--after") && i + 1 < argc) after = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--type") && i + 1 < argc) snprintf(a->demo_type, sizeof a->demo_type, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--press") && i + 1 < argc) snprintf(a->press, sizeof a->press, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--presets")) a->mode = MODE_PRESETS;
        else if (!strcmp(argv[i], "--fake-tor-ready") && i + 1 < argc) fake_onion = argv[++i];
        else { usage(stderr); return 2; }
    }
    char path[700], err[256] = "";
    snprintf(path, sizeof path, "%s/fieldkit.conf", a->cfg.app_dir);
    if (config_load(&a->cfg, path, err, sizeof err)) fprintf(stderr, "fieldkit: %s (using defaults)\n", err);
    if (probe) return plat_probe(&a->cfg);
    if (logshell) { fk_setup_env(&a->cfg); return logshell_main(&a->cfg); }
    if ((run_target || yes) && !run_id) { fprintf(stderr, "fieldkit: --target and --yes go with --run ID\n"); return 2; }
    if (watch) return sshd_watch_main(&a->cfg);
    if (list) return cli_list(&a->cfg);
    if (status) {
        timesrc_init(a->cfg.is_device);
        if (a->cfg.is_device) timesrc_load_shared();   /* for the clock hint */
        return cli_status(&a->cfg);
    }
    if (run_id || save_found) {
        fk_setup_env(&a->cfg);
        return run_id ? cli_run(&a->cfg, run_id, run_target, yes) : cli_save_found(&a->cfg);
    }
    if (ssh_cmd == 2) {
        if (run_detached(do_ssh_stop, &a->cfg, err, sizeof err)) { fprintf(stderr, "fieldkit: %s\n", err); return 1; }
        printf("SSH stopped.\n");
        return 0;
    }
    if (ssh_cmd == 1) {
        fk_setup_env(&a->cfg);
        if (sshd_start(&a->cfg, err, sizeof err)) { fprintf(stderr, "fieldkit: %s\n", err); return 1; }
        printf("SSH running on port %d\n", a->cfg.ssh_port);
        return 0;
    }
    if (tor_cmd == 2) {
        if (run_detached(do_tor_stop, &a->cfg, err, sizeof err)) { fprintf(stderr, "fieldkit: %s\n", err); return 1; }
        printf("Remote access stopped.\n");
        return 0;
    }
    if (tor_cmd == 1) {
        fk_setup_env(&a->cfg);
        timesrc_init(a->cfg.is_device);
        if (a->cfg.is_device) timesrc_load_shared();   /* remote_start syncs the clock if it isn't */
        if (run_detached(do_tor_start, &a->cfg, err, sizeof err)) { fprintf(stderr, "fieldkit: %s\n", err); return 1; }
        printf("Remote access starting. fieldkit --status shows the address when ready.\n");
        return 0;
    }
    if (fake_onion) {
        memset(&a->fake_tor, 0, sizeof a->fake_tor);
        if (tor_onion_valid(fake_onion, a->fake_tor.onion, sizeof a->fake_tor.onion)) {
            fprintf(stderr, "fieldkit: --fake-tor-ready needs a valid .onion address\n");
            return 2;
        }
        a->fake_tor.running = a->fake_tor.ready = 1;
        a->fake_tor.pct = 100;
        snprintf(a->fake_tor.step, sizeof a->fake_tor.step, "Done");
        a->fake_tor_on = 1;
    }

    signal(SIGPIPE, SIG_IGN);
    install_quit_handlers();
    if (plat_init(&a->cfg)) return 1;
    so_init(&a->so, now_ms());
    a->c = gfx_canvas_new(FK_W, FK_H);
    kb_init(&a->kb);
    fk_setup_env(&a->cfg);
    timesrc_init(a->cfg.is_device);
    if (a->cfg.is_device) timesrc_load_shared();   /* synced earlier this boot */
    snprintf(path, sizeof path, "%s/presets.conf", a->cfg.app_dir);
    int np = presets_load(path, a->presets, 32, err, sizeof err);
    a->ui = uip_new(&a->cfg, a->presets, np);
    if (np < 0) {
        char m[400];
        snprintf(m, sizeof m, "presets.conf: %s", err);
        uip_show_message(a->ui, m);
    }
    if (a->fake_tor_on) uip_set_tor_state_for_test(a->ui, &a->fake_tor);
    start_shell(a);
    /* [tor] start_with_app: problems show on the connect screen and status bar, not as a dialog. */
    if (a->cfg.is_device && a->cfg.tor_start_with_app && !tor_running() && remote_start(&a->cfg, err, sizeof err))
        tor_set_note(err);
    long start = now_ms();
    if (a->screenshot[0]) a->screenshot_at = start + after;
    if (a->demo_type[0]) a->demo_at = start + 400;
    if (a->press[0]) a->press_at = start + 400;

    while (!a->quit && !g_quit) {
        long now = now_ms();
        if (a->menu_down && now - a->menu_t >= 800) break;   /* hold Menu: exit */
        if (a->held && now >= a->next_repeat) { handle_button(a, a->held_btn); a->next_repeat = now + 80; a->dirty = 1; }
        if (a->demo_at && now >= a->demo_at && a->t) {
            kb_action act = {KA_STRING, 0, 0, FK_KEY_NONE, a->demo_type};
            term_send(a->t, &act);
            a->demo_at = 0;
        }
        if (a->press_at && now >= a->press_at) { debug_press(a); a->dirty = 1; }
        auto_ntp(a);
        if (a->t) {
            int got = term_pump(a->t);
            if (got < 0) { end_shell(a); a->dirty = 1; }
            else if (got > 0) a->dirty = 1;
        }
        if (uip_tick(a->ui)) a->dirty = 1;
        long sec = now / 1000;
        if (sec != a->last_second) {   /* clock, timers */
            a->last_second = sec;
            a->dirty = 1;
            /* Something else lit the screen while we had it off (spruceOS after a
             * power-button sleep): it's on, so count idle time from now. */
            if (a->so.off && plat_backlight_lit()) { plat_backlight(1); so_set_off(&a->so, 0, now); }
        }
        if (uip_take_screen_off(a->ui) || so_idle_due(&a->so, now, a->cfg.screen_off_after)) {
            if (plat_backlight(0) == 0) {   /* only believe it is off if it really went dark */
                so_set_off(&a->so, 1, now);
                a->held = 0;
            } else a->so.last_ms = now;      /* failed: try again after another idle period */
        }
        if (a->so.off) a->dirty = 0;   /* nothing to draw while dark (still draw for a screenshot) */
        if (a->dirty || a->screenshot_at) { render(a); a->dirty = 0; }
        if (a->screenshot_at && now >= a->screenshot_at) {
            if (a->so.off) gfx_fill(a->c, 0, 0, a->c->w, a->c->h, 0x000000);   /* the BMP shows what the screen shows */
            write_bmp(a->c, a->screenshot);
            break;
        }
        int fds[4], nfds = 0;
        if (a->t) fds[nfds++] = term_fd(a->t);
        nfds += uip_fds(a->ui, fds + nfds, 4 - nfds);
        /* Idle: sleep until the next second (clock); input and output wake us early. */
        int timeout = (int)(1000 - now % 1000);
        if (uip_busy(a->ui) && timeout > 50) timeout = 50;
        long timers[] = {a->demo_at, a->press_at, a->screenshot_at};   /* wake for our own timers */
        for (int i = 0; i < 3; i++)
            if (timers[i] && timers[i] - now < timeout) timeout = timers[i] - now < 0 ? 0 : (int)(timers[i] - now);
        if (a->held) { long d = a->next_repeat - now; timeout = d < 0 ? 0 : (d < timeout ? (int)d : timeout); }
        if (a->menu_down) timeout = 20;
        if (!a->so.off && a->cfg.screen_off_after > 0) {
            long d = a->so.last_ms + a->cfg.screen_off_after * 60000L - now;
            if (d < 0) d = 0;
            if (d < timeout) timeout = (int)d;
        }
        fk_input in[16];
        int n = plat_poll(in, 16, timeout, fds, nfds);
        for (int i = 0; i < n; i++) handle_input(a, &in[i]);
        if (n) a->dirty = 1;
    }
    /* Light the screen first: if the slow shutdown below is cut short (SIGKILL),
     * spruceOS must not be left dark. */
    plat_backlight(1);
    end_shell(a);
    uip_free(a->ui);
    if (!a->cfg.ssh_keep_running) sshd_stop();
    gfx_canvas_free(a->c);
    plat_shutdown();
    return 0;
}
