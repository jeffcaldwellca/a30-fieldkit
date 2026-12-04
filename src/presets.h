#ifndef FK_PRESETS_H
#define FK_PRESETS_H
#include <stdio.h>
#include <sys/types.h>

typedef enum { PT_NONE, PT_SUBNET, PT_LIST, PT_SINGLE } preset_target;
typedef struct { char id[32], name[64], desc[160], cmd[4000]; preset_target target; int save_hosts; } preset;

int presets_load(const char *path, preset *out, int max, char *err, size_t n);

typedef struct { const char *target, *subnet, *targets_file, *hosts_out, *iface; } preset_vars;
/* Replaces {target} {subnet} {targets_file} {hosts_out} {iface}, each single-quoted.
 * Unknown placeholders and placeholders whose value is NULL are errors. */
int preset_expand(const char *tmpl, const preset_vars *v, char *out, size_t n);
/* The FK_TARGET/FK_SUBNET/FK_TARGETS_FILE/FK_HOSTS_OUT/FK_IFACE environment for the set
 * values (malloc'd, NULL-terminated, at most max-1 entries). */
int preset_env(const preset_vars *v, char **env, int max);
void preset_env_free(char **env);

typedef struct runner runner;
typedef void (*runner_line_fn)(void *user, const char *line);
/* env: NULL-terminated "K=V" strings added to the command's environment (may be NULL). */
runner *runner_start(const char *cmd, const char *shell, FILE *log, char *const env[]);
int runner_fd(runner *r);
pid_t runner_pgid(runner *r);
/* 1 once the output side has closed (only reaping is left). */
int runner_eof(runner *r);
/* Reads output; strips ANSI escapes and \r overwrites; returns 1 once the command finished. */
int runner_pump(runner *r, runner_line_fn cb, void *user);
void runner_cancel(runner *r);
/* Waits (SIGKILL to the group 1 s after a cancel), writes the footer, frees r, returns exit code. */
int runner_finish(runner *r, double *secs);

int hosts_parse_grepable(const char *text, char ips[][48], int max);
void hosts_state_path(char *out, size_t n, const char *app_dir, const char *cidr);
#endif
