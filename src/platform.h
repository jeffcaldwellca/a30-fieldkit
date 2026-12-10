#ifndef FK_PLATFORM_H
#define FK_PLATFORM_H
#include "fk.h"
#include "config.h"

typedef enum { FK_IN_BUTTON, FK_IN_TEXT, FK_IN_QUIT } fk_in_kind;
typedef struct { fk_in_kind kind; fk_button btn; int pressed; char text[8]; } fk_input;

int plat_init(const fk_config *cfg);
/* Waits up to timeout_ms for input or for any of extra_fds to become readable.
 * Returns the number of inputs written to out (0 on timeout or fd readiness). */
int plat_poll(fk_input *out, int max, int timeout_ms, const int *extra_fds, int nfds);
void plat_present(const fk_canvas *c);
void plat_shutdown(void);
/* Backlight: 0 turns the screen off, 1 restores it. */
int plat_backlight(int on);   /* 0 on success, -1 if the screen could not be turned off */
int plat_backlight_lit(void);   /* 1 if lit */
/* Device probe: prints framebuffer + input info, shows a test card, logs key events. */
int plat_probe(const fk_config *cfg);
#endif
