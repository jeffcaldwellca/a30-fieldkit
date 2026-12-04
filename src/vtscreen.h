#ifndef FK_VTSCREEN_H
#define FK_VTSCREEN_H
#include <stdio.h>
#include <vterm.h>

typedef struct vtscreen vtscreen;
typedef void (*vts_pushline_fn)(void *user, int cols, const VTermScreenCell *cells);

vtscreen *vts_new(int rows, int cols, FILE *transcript);
void vts_feed(vtscreen *v, const char *bytes, size_t n);
void vts_resize(vtscreen *v, int rows, int cols);
VTerm *vts_vterm(vtscreen *v);
VTermScreen *vts_screen(vtscreen *v);
void vts_set_pushline_cb(vtscreen *v, vts_pushline_fn fn, void *user);
/* Row text as UTF-8 with trailing spaces trimmed. */
const char *vts_row_text(vtscreen *v, int row, char *buf, size_t n);
int vts_altscreen(vtscreen *v);
int vts_cursor_visible(vtscreen *v);
/* Ends an alternate screen that nothing is using any more (e.g. a stray ESC[?1049h
 * after which the shell is back in the foreground): snapshot it, resume logging. */
void vts_reset_altscreen(vtscreen *v);
/* Writes the current screen to the transcript (trailing blank lines trimmed). */
void vts_finish(vtscreen *v);
void vts_free(vtscreen *v);
/* Converts cells to trimmed UTF-8 text. */
void cells_to_text(int cols, const VTermScreenCell *cells, char *buf, size_t n);
#endif
