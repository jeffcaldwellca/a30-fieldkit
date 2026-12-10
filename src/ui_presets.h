#ifndef FK_UI_PRESETS_H
#define FK_UI_PRESETS_H
#include "config.h"
#include "fk.h"
#include "netinfo.h"
#include "presets.h"
#include "gfx.h"
#include "tor.h"

typedef enum { UI_LIST, UI_PICK_LIST, UI_PICK_TARGET, UI_CONFIRM, UI_RUNNING, UI_DONE, UI_SET_TIME, UI_MESSAGE,
               UI_LOGS, UI_LOG_VIEW, UI_HELP, UI_REMOTE } ui_screen;
typedef struct ui_presets ui_presets;

ui_presets *uip_new(fk_config *cfg, preset *p, int n);
void uip_free(ui_presets *u);
int uip_take_screen_off(ui_presets *u);   /* 1 once after the Screen off item is chosen */
void uip_button(ui_presets *u, fk_button b);
/* Advances a running preset / clock sync; returns 1 if the screen needs redrawing. */
int uip_tick(ui_presets *u);
void uip_draw(ui_presets *u, fk_canvas *c, int y0);
ui_screen uip_screen(ui_presets *u);
const char *uip_confirm_command(ui_presets *u);
const char *uip_last_log(ui_presets *u);
/* Value of an FK_* variable for the confirmed command, or NULL. */
const char *uip_confirm_value(ui_presets *u, const char *name);
const char *uip_message(ui_presets *u);
int uip_pick_count(ui_presets *u);
const char *uip_pick_item(ui_presets *u, int i);
int uip_fds(ui_presets *u, int *fds, int max);   /* fds to wait on (running preset) */
int uip_busy(ui_presets *u);                     /* a preset is running */
void uip_cancel_all(ui_presets *u);              /* cancel + finish a running preset (app exit) */
/* Label of list item i (presets, then system items), or NULL past the end. */
const char *uip_list_label(ui_presets *u, int i);
/* "exit 0", "exit 3", "cancelled" for preset i's last run this session, or NULL. */
const char *uip_last_result(ui_presets *u, int i);
/* Log viewer: number of lines, line i (tabs expanded), first visible line. */
int uip_view_lines(ui_presets *u);
const char *uip_view_line(ui_presets *u, int i);
int uip_view_top(ui_presets *u);
typedef enum { UIP_IDLE, UIP_RUNNING, UIP_DONE_OK, UIP_DONE_FAIL } uip_state;
/* For the status bar: a run in progress, or a finished one not yet looked at. */
uip_state uip_status(ui_presets *u);
void uip_seen(ui_presets *u);
void uip_show_message(ui_presets *u, const char *text);
/* Headless use (fieldkit --run): the same steps the buttons take, by value. */
void uip_set_output(ui_presets *u, runner_line_fn fn, void *user);   /* also receives every output line */
void uip_choose(ui_presets *u, int preset);   /* -> UI_PICK_LIST, UI_PICK_TARGET, UI_CONFIRM or UI_MESSAGE */
const char *uip_pick_value(ui_presets *u, int i);
/* On a pick screen: choose the entry with this value (as the A button would); -1 if not offered. */
int uip_pick_by_value(ui_presets *u, const char *value);
void uip_run(ui_presets *u);                  /* on UI_CONFIRM: start the command */
void uip_cancel(ui_presets *u);               /* while running: as B */
int uip_exit_code(ui_presets *u);
int uip_cancelled(ui_presets *u);
const char *uip_targets_desc(ui_presets *u);
/* Saves the last "Find hosts" results for the network we're on now as targets/found-<subnet>.txt
 * (as Y on the results). 0 on success; uip_message() says what happened either way. */
int uip_save_found(ui_presets *u);
void uip_set_netinfo_for_test(ui_presets *u, const netinfo *ni);
const netinfo *uip_netinfo(ui_presets *u);
/* Tests and --fake-tor-ready: use st instead of the real Tor state (NULL: the real one again). */
void uip_set_tor_state_for_test(ui_presets *u, const tor_state *st);
#endif
