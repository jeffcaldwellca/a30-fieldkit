#ifndef FK_CONFIG_H
#define FK_CONFIG_H
#include <stddef.h>
#include "fk.h"

typedef struct { char section[64], key[64], value[4096]; int line; } ini_entry;

/* Parses INI text. Sections may carry a name: "[preset x]" -> section "preset x".
 * Lines starting with '#' or ';' are comments. Caller frees *out. */
int ini_parse(const char *text, ini_entry **out, int *n, char *err, size_t errlen);
int ini_bool(const char *v, int *out);
char *read_file(const char *path, size_t *len);
/* Like read_file, but only for a regular, non-symlink file owned by us or root that
 * nobody else can write (state shared between our own processes). */
char *read_private_file(const char *path);

#define FK_MAX_QUICK 8
typedef struct fk_config {
    char app_dir[512];
    int rotation;
    char iface[32];
    int sessions_log;
    int ssh_port;
    int ssh_keep_running;
    int ssh_stop_after_idle;   /* minutes with nobody connected; 0 = never */
    int screen_off_after;      /* minutes idle before the screen goes dark; 0 = never */
    int tor_start_with_app;    /* [tor] start_with_app: remote access starts with the app */
    char ntp_server[128];
    char shell[256];
    char quick[FK_MAX_QUICK][128];
    int nquick;
    int keycode[FK_BTN_COUNT];
    int grab_input;
    int is_device;
} fk_config;

void config_defaults(fk_config *c, int is_device);
/* Missing file is not an error; unknown keys are ignored. */
int config_load(fk_config *c, const char *path, char *err, size_t errlen);
/* Sets one key in the file at path, leaving every other line (comments included)
 * as it was: replaces "key = ..." in [section], or adds the key at the end of that
 * section, or adds the section at the end. Creates the file if it is missing, and
 * replaces it in one step (temporary file, then rename). */
int config_set_value(const char *path, const char *section, const char *key, const char *value,
                     char *err, size_t errlen);
/* Appends in, single-quoted for sh, to out (which holds *len bytes). -1 if it won't fit. */
int shell_quote_append(char *out, size_t n, size_t *len, const char *in);
/* PATH with the bundled tools first, plus FK_HOME and tool data paths. */
void fk_setup_env(const fk_config *c);
/* Returns the fk_button for a Linux evdev key code, or -1. */
int keymap_button_for_code(const fk_config *c, int code);
#endif
