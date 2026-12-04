#include "vtscreen.h"
#include <stdlib.h>
#include <string.h>

struct vtscreen {
    VTerm *vt;
    VTermScreen *scr;
    FILE *out;
    int rows, cols;
    int alt;
    int cursor_hidden;
    int quiet;             /* suppress the snapshot write on alt-screen exit */
    char *snap;            /* last text snapshot of the alternate screen */
    size_t snap_cap;
    vts_pushline_fn push_cb;
    void *push_user;
};

static size_t put_utf8(char *b, uint32_t cp) {
    if (cp < 0x80) { b[0] = (char)cp; return 1; }
    if (cp < 0x800) { b[0] = (char)(0xC0 | cp >> 6); b[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        b[0] = (char)(0xE0 | cp >> 12); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    b[0] = (char)(0xF0 | cp >> 18); b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

void cells_to_text(int cols, const VTermScreenCell *cells, char *buf, size_t n) {
    size_t len = 0;
    for (int c = 0; c < cols; c++) {
        const VTermScreenCell *cell = &cells[c];
        if (cell->chars[0] == (uint32_t)-1) continue;     /* right half of a wide char */
        if (cell->chars[0] == 0) {
            if (len + 1 >= n) break;
            buf[len++] = ' ';
            continue;
        }
        for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell->chars[i]; i++) {
            if (len + 5 >= n) goto done;
            len += put_utf8(buf + len, cell->chars[i]);
        }
        c += cell->width > 1 ? cell->width - 1 : 0;
    }
done:
    while (len && buf[len - 1] == ' ') len--;
    buf[len] = 0;
}

static void write_line(vtscreen *v, const char *text) {
    if (v->out) { fputs(text, v->out); fputc('\n', v->out); }
}

static int on_pushline(int cols, const VTermScreenCell *cells, void *user) {
    vtscreen *v = user;
    if (v->out && !v->alt) {
        char buf[2048];
        cells_to_text(cols, cells, buf, sizeof buf);
        write_line(v, buf);
    }
    if (v->push_cb) v->push_cb(v->push_user, cols, cells);
    return 1;
}

const char *vts_row_text(vtscreen *v, int row, char *buf, size_t n) {
    VTermScreenCell cells[512];
    int cols = v->cols > 512 ? 512 : v->cols;
    for (int c = 0; c < cols; c++) {
        if (!vterm_screen_get_cell(v->scr, (VTermPos){row, c}, &cells[c])) memset(&cells[c], 0, sizeof cells[c]);
    }
    cells_to_text(cols, cells, buf, n);
    return buf;
}

/* Screen text with trailing blank lines trimmed. Grows *out as needed. */
static void screen_text(vtscreen *v, char **out, size_t *cap) {
    size_t len = 0, last_nonblank = 0;
    for (int r = 0; r < v->rows; r++) {
        char line[2048];
        vts_row_text(v, r, line, sizeof line);
        size_t l = strlen(line);
        if (len + l + 2 > *cap) {
            size_t ncap = (len + l + 2) * 2;
            char *p = realloc(*out, ncap);
            if (!p) break;
            *out = p; *cap = ncap;
        }
        memcpy(*out + len, line, l);
        len += l;
        (*out)[len++] = '\n';
        if (l) last_nonblank = len;
    }
    if (!*out) { *out = malloc(1); *cap = *out ? 1 : 0; }
    if (*out) (*out)[last_nonblank] = 0;
}

static void write_snapshot(vtscreen *v) {
    if (!v->out || !v->snap) return;
    fputs("[full-screen program \xe2\x80\x94 final screen]\n", v->out);
    fputs(v->snap, v->out);
    fputs("[end full-screen]\n", v->out);
    fflush(v->out);
}

static int on_settermprop(VTermProp prop, VTermValue *val, void *user) {
    vtscreen *v = user;
    if (prop == VTERM_PROP_CURSORVISIBLE) v->cursor_hidden = !val->boolean;
    if (prop == VTERM_PROP_ALTSCREEN) {
        if (val->boolean) {
            v->alt = 1;
            if (v->snap) v->snap[0] = 0;
        } else if (v->alt) {
            v->alt = 0;
            if (!v->quiet) write_snapshot(v);
        }
    }
    return 1;
}

static VTermScreenCallbacks cbs = {
    .sb_pushline = on_pushline,
    .settermprop = on_settermprop,
};

vtscreen *vts_new(int rows, int cols, FILE *transcript) {
    vtscreen *v = calloc(1, sizeof *v);
    v->rows = rows; v->cols = cols; v->out = transcript;
    v->vt = vterm_new(rows, cols);
    vterm_set_utf8(v->vt, 1);
    v->scr = vterm_obtain_screen(v->vt);
    vterm_screen_set_callbacks(v->scr, &cbs, v);
    vterm_screen_enable_altscreen(v->scr, 1);
    vterm_screen_reset(v->scr, 1);
    return v;
}

static void vts_feed_inner(vtscreen *v, const char *b, size_t n);
static const char *alt_exit[] = {"\x1b[?1049l", "\x1b[?1047l", "\x1b[?47l"};

/* Finds the earliest alternate-screen exit sequence in bytes. */
static const char *find_alt_exit(const char *b, size_t n) {
    const char *best = NULL;
    for (size_t i = 0; i < sizeof alt_exit / sizeof *alt_exit; i++) {
        size_t sl = strlen(alt_exit[i]);
        for (size_t p = 0; p + sl <= n; p++)
            if (!memcmp(b + p, alt_exit[i], sl)) { if (!best || b + p < best) best = b + p; break; }
    }
    return best;
}

void vts_feed(vtscreen *v, const char *b, size_t n) {
    vts_feed_inner(v, b, n);
    if (v->out) fflush(v->out);
}

static void vts_feed_inner(vtscreen *v, const char *b, size_t n) {
    while (n) {
        const char *cut = find_alt_exit(b, n);
        size_t part = cut ? (size_t)(cut - b) : n;
        if (part) vterm_input_write(v->vt, b, part);
        if (v->alt) screen_text(v, &v->snap, &v->snap_cap);
        b += part; n -= part;
        if (cut) {
            /* Feed just the exit sequence; on_settermprop writes the snapshot. */
            size_t sl = 0;
            for (size_t i = 0; i < sizeof alt_exit / sizeof *alt_exit; i++)
                if (!strncmp(b, alt_exit[i], strlen(alt_exit[i]))) { sl = strlen(alt_exit[i]); break; }
            vterm_input_write(v->vt, b, sl);
            b += sl; n -= sl;
        }
    }
}

void vts_resize(vtscreen *v, int rows, int cols) {
    v->rows = rows; v->cols = cols;
    vterm_set_size(v->vt, rows, cols);
}

VTerm *vts_vterm(vtscreen *v) { return v->vt; }
VTermScreen *vts_screen(vtscreen *v) { return v->scr; }
int vts_altscreen(vtscreen *v) { return v->alt; }
int vts_cursor_visible(vtscreen *v) { return !v->cursor_hidden; }

void vts_set_pushline_cb(vtscreen *v, vts_pushline_fn fn, void *user) {
    v->push_cb = fn; v->push_user = user;
}

void vts_reset_altscreen(vtscreen *v) {
    if (!v->alt) return;
    screen_text(v, &v->snap, &v->snap_cap);
    vts_feed(v, "\x1b[?1049l", 8);       /* writes the snapshot, resumes line logging */
}

void vts_finish(vtscreen *v) {
    if (!v->out) return;
    int was_alt = v->alt;
    if (was_alt) {
        /* Leave the alternate screen quietly so the primary screen (the commands
         * that led here) can be written first, then the full-screen snapshot. */
        screen_text(v, &v->snap, &v->snap_cap);
        v->quiet = 1;
        vterm_input_write(v->vt, "\x1b[?1049l", 8);
        v->quiet = 0;
    }
    char *text = NULL; size_t cap = 0;
    screen_text(v, &text, &cap);
    fputs(text, v->out);
    if (was_alt) write_snapshot(v);
    fflush(v->out);
    free(text);
}

void vts_free(vtscreen *v) {
    if (!v) return;
    vterm_free(v->vt);
    free(v->snap);
    free(v);
}
