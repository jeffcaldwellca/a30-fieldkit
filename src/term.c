#include "term.h"
#include "gfx.h"
#include "procs.h"
#include "vtscreen.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

#define SB_MAX 2000
typedef struct { uint32_t ch; uint32_t fg, bg; uint8_t reverse; } sb_cell;

struct term {
    int fd;
    pid_t pid;
    int exited, status;
    int rows, cols;
    vtscreen *vs;
    sb_cell *sb;          /* ring: SB_MAX lines x sb_cols */
    int sb_cols, sb_head, sb_count;
    int scroll;           /* lines scrolled back from the live screen */
    char *outq;           /* input the shell hasn't read yet (pty buffer full) */
    size_t outq_len, outq_cap;
};

static uint32_t to_rgb(VTermScreen *scr, VTermColor col, int is_fg) {
    if (is_fg && VTERM_COLOR_IS_DEFAULT_FG(&col)) return FK_FG;
    if (!is_fg && VTERM_COLOR_IS_DEFAULT_BG(&col)) return FK_BG;
    vterm_screen_convert_color_to_rgb(scr, &col);
    return ((uint32_t)col.rgb.red << 16) | ((uint32_t)col.rgb.green << 8) | col.rgb.blue;
}

static void on_push(void *user, int cols, const VTermScreenCell *cells) {
    term *t = user;
    sb_cell *line = t->sb + (size_t)((t->sb_head + t->sb_count) % SB_MAX) * t->sb_cols;
    if (t->sb_count == SB_MAX) t->sb_head = (t->sb_head + 1) % SB_MAX; else t->sb_count++;
    VTermScreen *scr = vts_screen(t->vs);
    for (int c = 0; c < t->sb_cols; c++) {
        if (c < cols) {
            line[c].ch = cells[c].chars[0] == (uint32_t)-1 ? 0 : cells[c].chars[0];
            line[c].fg = to_rgb(scr, cells[c].fg, 1);
            line[c].bg = to_rgb(scr, cells[c].bg, 0);
            line[c].reverse = cells[c].attrs.reverse;
        } else {
            line[c] = (sb_cell){0, FK_FG, FK_BG, 0};
        }
    }
}

#define OUTQ_MAX (256 * 1024)

/* Writes queued input to the pty without blocking; keeps what doesn't fit. */
static void flush_outq(term *t) {
    size_t off = 0;
    while (off < t->outq_len) {
        ssize_t w = write(t->fd, t->outq + off, t->outq_len - off);
        if (w > 0) { off += (size_t)w; continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno != EAGAIN) off = t->outq_len;   /* pty gone: drop it */
        break;
    }
    memmove(t->outq, t->outq + off, t->outq_len - off);
    t->outq_len -= off;
}

static void on_output(const char *s, size_t len, void *user) {
    term *t = user;
    if (t->fd < 0) return;
    /* Queue instead of spinning when the program isn't reading its input. */
    if (t->outq_len + len > OUTQ_MAX) len = OUTQ_MAX > t->outq_len ? OUTQ_MAX - t->outq_len : 0;
    if (!len) return;
    if (t->outq_len + len > t->outq_cap) {
        size_t cap = (t->outq_len + len) * 2;
        char *q = realloc(t->outq, cap);
        if (!q) return;
        t->outq = q; t->outq_cap = cap;
    }
    memcpy(t->outq + t->outq_len, s, len);
    t->outq_len += len;
    flush_outq(t);
}

term *term_open(const char *shell, int rows, int cols, FILE *transcript, char *const envp_extra[]) {
    term *t = calloc(1, sizeof *t);
    t->rows = rows; t->cols = cols;
    struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
    char **cenv = build_child_env("TERM=xterm-256color", envp_extra);
    if (!cenv) { free(t); return NULL; }
    t->pid = forkpty(&t->fd, NULL, NULL, &ws);
    if (t->pid < 0) { free(cenv); free(t); return NULL; }
    if (t->pid == 0) {
        signal(SIGPIPE, SIG_DFL);   /* the app ignores it; children must not inherit that */
        const char *base = strrchr(shell, '/');
        char *argv[] = {(char *)(base ? base + 1 : shell), NULL};
        execve(shell, argv, cenv);
        _exit(127);
    }
    free(cenv);
    fcntl(t->fd, F_SETFL, fcntl(t->fd, F_GETFL) | O_NONBLOCK);
    fcntl(t->fd, F_SETFD, FD_CLOEXEC);
    t->vs = vts_new(rows, cols, transcript);
    t->sb_cols = 256;
    t->sb = calloc((size_t)SB_MAX * t->sb_cols, sizeof(sb_cell));
    vts_set_pushline_cb(t->vs, on_push, t);
    vterm_output_set_callback(vts_vterm(t->vs), on_output, t);
    return t;
}

static long ms_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int term_fd(term *t) { return t->fd; }
pid_t term_pid(term *t) { return t->pid; }
int term_rows(term *t) { return t->rows; }

int term_pump(term *t) {
    if (t->exited) return -1;
    if (t->outq_len) flush_outq(t);
    char buf[16384];
    int total = 0;
    long start = ms_now();
    for (;;) {
        /* Bounded so a flood (yes, cat /dev/urandom) can't starve input and drawing. */
        if (total >= 65536 || ms_now() - start >= 20) break;
        ssize_t n = read(t->fd, buf, sizeof buf);
        if (n > 0) { vts_feed(t->vs, buf, (size_t)n); total += (int)n; if (t->scroll) t->scroll = 0; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            /* Alternate screen still on while the shell itself is in the foreground:
             * nothing full-screen is running, so it was a stray sequence. */
            if (vts_altscreen(t->vs) && tcgetpgrp(t->fd) == t->pid) vts_reset_altscreen(t->vs);
            break;
        }
        /* EOF or EIO: nothing holds the pty any more, so the shell is gone or going.
         * Note the exit without reaping; term_close() sweeps the session, then reaps. */
        if (n == 0 || errno == EIO) {
            siginfo_t si;
            memset(&si, 0, sizeof si);
            waitid(P_PID, (id_t)t->pid, &si, WEXITED | WNOWAIT);
            t->exited = 1;
            return -1;
        }
        break;
    }
    return total;
}

static VTermKey vkey(fk_key k) {
    switch (k) {
    case FK_KEY_ENTER: return VTERM_KEY_ENTER;   case FK_KEY_TAB: return VTERM_KEY_TAB;
    case FK_KEY_BACKSPACE: return VTERM_KEY_BACKSPACE; case FK_KEY_ESC: return VTERM_KEY_ESCAPE;
    case FK_KEY_UP: return VTERM_KEY_UP;         case FK_KEY_DOWN: return VTERM_KEY_DOWN;
    case FK_KEY_LEFT: return VTERM_KEY_LEFT;     case FK_KEY_RIGHT: return VTERM_KEY_RIGHT;
    case FK_KEY_HOME: return VTERM_KEY_HOME;     case FK_KEY_END: return VTERM_KEY_END;
    case FK_KEY_PGUP: return VTERM_KEY_PAGEUP;   case FK_KEY_PGDN: return VTERM_KEY_PAGEDOWN;
    case FK_KEY_DEL: return VTERM_KEY_DEL;       case FK_KEY_INS: return VTERM_KEY_INS;
    default:
        if (k >= FK_KEY_F1 && k < FK_KEY_F1 + 10) return VTERM_KEY_FUNCTION(1 + (k - FK_KEY_F1));
        return VTERM_KEY_NONE;
    }
}

void term_send(term *t, const kb_action *a) {
    if (t->exited) return;
    VTerm *vt = vts_vterm(t->vs);
    t->scroll = 0;
    switch (a->kind) {
    case KA_CHAR:
        if (a->ctrl && a->ch < 0x80) {
            char c = (char)(a->ch & 0x1F);
            on_output(&c, 1, t);
        } else {
            vterm_keyboard_unichar(vt, a->ch, VTERM_MOD_NONE);
        }
        break;
    case KA_KEY:
        vterm_keyboard_key(vt, vkey(a->key), VTERM_MOD_NONE);
        break;
    case KA_STRING:
        if (a->str) on_output(a->str, strlen(a->str), t);
        break;
    }
}

void term_resize(term *t, int rows, int cols) {
    if (rows == t->rows && cols == t->cols) return;
    t->rows = rows; t->cols = cols;
    struct winsize ws = {(unsigned short)rows, (unsigned short)cols, 0, 0};
    ioctl(t->fd, TIOCSWINSZ, &ws);
    vts_resize(t->vs, rows, cols);
}

void term_scroll(term *t, int dir) {
    t->scroll -= dir * (t->rows / 2);
    if (t->scroll < 0) t->scroll = 0;
    if (t->scroll > t->sb_count) t->scroll = t->sb_count;
}

static void draw_cell(fk_canvas *c, int x, int y, uint32_t ch, uint32_t fg, uint32_t bg, int rev) {
    if (rev) { uint32_t tmp = fg; fg = bg; bg = tmp; }
    gfx_glyph(c, x, y, ch ? ch : ' ', fg, bg);
}

void term_render(term *t, fk_canvas *c, int y0, int rows) {
    VTermScreen *scr = vts_screen(t->vs);
    if (rows > t->rows) rows = t->rows;
    for (int r = 0; r < rows; r++) {
        int y = y0 + r * FK_CELL_H;
        int src = r - t->scroll;   /* <0 means a scrollback line */
        if (src < 0) {
            int idx = t->sb_count + src;
            if (idx < 0) { gfx_fill(c, 0, y, c->w, FK_CELL_H, FK_BG); continue; }
            sb_cell *line = t->sb + (size_t)((t->sb_head + idx) % SB_MAX) * t->sb_cols;
            for (int col = 0; col < t->cols && col < t->sb_cols; col++)
                draw_cell(c, col * FK_CELL_W, y, line[col].ch, line[col].fg, line[col].bg, line[col].reverse);
            continue;
        }
        for (int col = 0; col < t->cols; col++) {
            VTermScreenCell cell;
            if (!vterm_screen_get_cell(scr, (VTermPos){src, col}, &cell)) continue;
            uint32_t ch = cell.chars[0] == (uint32_t)-1 ? 0 : cell.chars[0];
            draw_cell(c, col * FK_CELL_W, y, ch, to_rgb(scr, cell.fg, 1), to_rgb(scr, cell.bg, 0), cell.attrs.reverse);
        }
    }
    if (t->scroll == 0 && vts_cursor_visible(t->vs) && !t->exited) {
        VTermPos pos;
        vterm_state_get_cursorpos(vterm_obtain_state(vts_vterm(t->vs)), &pos);
        if (pos.row < rows) {
            VTermScreenCell cell;
            uint32_t ch = ' ';
            if (vterm_screen_get_cell(scr, pos, &cell) && cell.chars[0] && cell.chars[0] != (uint32_t)-1) ch = cell.chars[0];
            gfx_glyph(c, pos.col * FK_CELL_W, y0 + pos.row * FK_CELL_H, ch, FK_BG, FK_ACCENT);
        }
    }
    if (t->scroll) {
        char msg[40];
        snprintf(msg, sizeof msg, " scrollback -%d ", t->scroll);
        gfx_text(c, c->w - (int)strlen(msg) * FK_CELL_W, y0, msg, FK_BG, FK_WARN);
    }
}

const char *term_screen_row(term *t, int row, char *buf, size_t n) {
    return vts_row_text(t->vs, row, buf, n);
}


int term_close(term *t) {
    if (!t) return -1;
    if (!t->exited) {
        term_pump(t);
    }
    if (!t->exited) {
        close(t->fd);   /* hangs up the pty: SIGHUP to the foreground job */
        t->fd = -1;
        /* The shell leads its own session; background jobs sit in other process
         * groups of that session, so signal the whole session. */
        kill_session(t->pid, SIGHUP);
        kill(t->pid, SIGHUP);
        long end = ms_now() + 500;
        while (ms_now() < end && !child_exited(t->pid)) usleep(10000);
    } else if (t->fd >= 0) {
        close(t->fd);
        t->fd = -1;
    }
    /* Sweep what's left (jobs that ignore SIGHUP, or a shell that ignored it). The
     * leader hasn't been reaped, so its pid and session id can't have been reused. */
    if (!child_exited(t->pid)) usleep(100000);
    kill_session(t->pid, SIGKILL);
    kill(t->pid, SIGKILL);
    waitpid(t->pid, &t->status, 0);
    vts_finish(t->vs);
    vts_free(t->vs);
    free(t->outq);
    int code = WIFEXITED(t->status) ? WEXITSTATUS(t->status) : 128 + WTERMSIG(t->status);
    free(t->sb);
    free(t);
    return code;
}
