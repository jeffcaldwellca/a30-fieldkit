#ifndef FK_TERM_H
#define FK_TERM_H
#include <stdio.h>
#include <sys/types.h>
#include "fk.h"
#include "keyboard.h"

typedef struct term term;

/* Starts `shell` on a new pty. envp_extra is a NULL-terminated list of "K=V" (may be NULL). */
term *term_open(const char *shell, int rows, int cols, FILE *transcript, char *const envp_extra[]);
int term_fd(term *t);
pid_t term_pid(term *t);
/* Reads available output into the screen. Returns -1 once the child has exited. */
int term_pump(term *t);
void term_send(term *t, const kb_action *a);
void term_resize(term *t, int rows, int cols);
void term_scroll(term *t, int dir);   /* -1 back, +1 forward (half a screen) */
void term_render(term *t, fk_canvas *c, int y0, int rows);
/* Hangs up the shell (SIGHUP, then SIGKILL after 500 ms), finishes the transcript, reaps,
 * frees t, and returns the shell's exit code (128+signal if killed). */
int term_close(term *t);
const char *term_screen_row(term *t, int row, char *buf, size_t n);
int term_rows(term *t);
#endif
