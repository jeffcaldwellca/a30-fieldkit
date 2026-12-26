#include "ui_presets.h"
#include "gfx.h"
#include "qr.h"
#include "scope.h"
#include "sshd.h"
#include "timesrc.h"
#include "transcript.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define OUT_MAX 1500
#define OUT_W 128
#define PICK_MAX 256
enum { SYS_SSH, SYS_SSH_KEEP, SYS_REMOTE, SYS_SCREEN_OFF, SYS_NTP, SYS_SETTIME, SYS_LOGS, SYS_HELP, SYS_COUNT };
#define MAX_PRESETS 64
#define VIEW_MAX_BYTES (4 * 1024 * 1024)

struct ui_presets {
    fk_config *cfg;
    preset *p; int np;
    ui_screen screen;
    int sel, top;
    int screen_off_req;
    netinfo ni; int ni_fixed; long ni_at;
    tor_state tor; int tor_fixed; long tor_at;   /* Tor state, re-read every 2 s */
    /* picker */
    char pick[PICK_MAX][256];
    char pick_val[PICK_MAX][256];
    int npick, pick_sel, pick_top;
    char pick_note[96];
    /* current run */
    int cur;
    char subnet[64], target[256], targets_file[600], targets_desc[300], hosts_out[600];
    char cmd[8192];
    char *env[8];          /* FK_* values for cmd */
    int confirm_scroll;
    runner *r;
    FILE *log;
    char log_path[700];
    int exit_code, cancelled;
    char out[OUT_MAX][OUT_W];
    int out_n, out_head, out_scroll;
    /* message / set time */
    char msg[400]; ui_screen msg_back;
    struct tm tm_edit; int tfield;
    int ntp_reported;
    /* this session */
    char last[MAX_PRESETS][16];
    long run_started;
    int found_count;
    int unseen;            /* finished while the user was elsewhere */
    long last_spin;
    /* log viewer */
    char **vlines; int nvlines, vtop, vleft;
    char vtitle[128];
    /* headless use (fieldkit --run): every output line also goes here */
    runner_line_fn out_fn; void *out_user;
};

static void view_free(ui_presets *u);
static int safe_chars(const char *s, const char *extra);

static long ms_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void refresh_net(ui_presets *u, int force) {
    if (u->ni_fixed) return;
    if (!force && ms_now() - u->ni_at < 5000) return;
    netinfo_read(u->cfg->iface, &u->ni);
    u->ni_at = ms_now();
}

ui_presets *uip_new(fk_config *cfg, preset *p, int n) {
    ui_presets *u = calloc(1, sizeof *u);
    u->cfg = cfg; u->p = p; u->np = n < 0 ? 0 : n;
    u->screen = UI_LIST;
    u->ni_at = -100000;
    u->tor_at = -100000;
    refresh_net(u, 1);
    return u;
}

void uip_cancel_all(ui_presets *u) {
    if (!u->r) return;
    runner_cancel(u->r);
    double secs;
    runner_finish(u->r, &secs);
    u->r = NULL;
    if (u->log) { fclose(u->log); u->log = NULL; }
}

int uip_take_screen_off(ui_presets *u) {
    int r = u->screen_off_req;
    u->screen_off_req = 0;
    return r;
}

void uip_free(ui_presets *u) {
    if (!u) return;
    uip_cancel_all(u);
    preset_env_free(u->env);
    view_free(u);
    free(u);
}

ui_screen uip_screen(ui_presets *u) { return u->screen; }
const char *uip_confirm_command(ui_presets *u) { return u->cmd; }
const char *uip_last_log(ui_presets *u) { return u->log_path; }
const char *uip_message(ui_presets *u) { return u->msg; }
const char *uip_confirm_value(ui_presets *u, const char *name) {
    size_t l = strlen(name);
    for (int i = 0; u->env[i]; i++)
        if (!strncmp(u->env[i], name, l) && u->env[i][l] == '=') return u->env[i] + l + 1;
    return NULL;
}
int uip_pick_count(ui_presets *u) { return u->npick; }
const char *uip_pick_item(ui_presets *u, int i) { return i >= 0 && i < u->npick ? u->pick[i] : NULL; }
int uip_busy(ui_presets *u) { return u->r != NULL; }
const netinfo *uip_netinfo(ui_presets *u) { refresh_net(u, 0); return &u->ni; }
void uip_set_netinfo_for_test(ui_presets *u, const netinfo *ni) { u->ni = *ni; u->ni_fixed = 1; }

void uip_set_tor_state_for_test(ui_presets *u, const tor_state *st) {
    u->tor_fixed = st != NULL;
    if (st) u->tor = *st;
    else u->tor_at = -100000;
}

static const tor_state *tor_now(ui_presets *u) {
    if (!u->tor_fixed && ms_now() - u->tor_at >= 2000) {
        tor_state_read(u->cfg, &u->tor);
        u->tor_at = ms_now();
    }
    return &u->tor;
}

int uip_fds(ui_presets *u, int *fds, int max) {
    /* After EOF a pty master polls as ready forever (Linux): just reap on the tick. */
    if (u->r && !runner_eof(u->r) && max > 0) { fds[0] = runner_fd(u->r); return 1; }
    return 0;
}

static void message(ui_presets *u, ui_screen back, const char *text) {
    snprintf(u->msg, sizeof u->msg, "%s", text);
    u->msg_back = back;
    u->screen = UI_MESSAGE;
}

void uip_show_message(ui_presets *u, const char *text) { message(u, UI_LIST, text); }

static int list_len(ui_presets *u) { return u->np + SYS_COUNT; }

const char *uip_list_label(ui_presets *u, int i) {
    static char label[160];
    if (i < 0 || i >= list_len(u)) return NULL;
    if (i < u->np) return u->p[i].name;
    switch (i - u->np) {
    case SYS_SSH:
        if (!sshd_running()) snprintf(label, sizeof label, "SSH: off (port %d)", u->cfg->ssh_port);
        else snprintf(label, sizeof label, "SSH: on (port %d, %d connected)", u->cfg->ssh_port, sshd_connections_cached());
        break;
    case SYS_SSH_KEEP: snprintf(label, sizeof label, "SSH after exit: %s", u->cfg->ssh_keep_running ? "stays on" : "stops"); break;
    case SYS_REMOTE: {
        const tor_state *st = tor_now(u);
        if (!st->running) snprintf(label, sizeof label, st->wanted ? "Remote (Tor): restarting" : "Remote (Tor): off");
        else if (!st->ready) snprintf(label, sizeof label, "Remote (Tor): connecting %d%%", st->pct);
        else snprintf(label, sizeof label, "Remote (Tor): on");
        break;
    }
    case SYS_SCREEN_OFF: snprintf(label, sizeof label, "Screen off"); break;
    case SYS_NTP: snprintf(label, sizeof label, "Sync clock (NTP)%s", timesrc_ntp_running() ? " - running" : ""); break;
    case SYS_SETTIME: snprintf(label, sizeof label, "Set clock"); break;
    case SYS_LOGS: snprintf(label, sizeof label, "View logs"); break;
    default: snprintf(label, sizeof label, "Help & controls"); break;
    }
    return label;
}

uip_state uip_status(ui_presets *u) {
    if (u->r) return UIP_RUNNING;
    if (!u->unseen) return UIP_IDLE;
    return (u->exit_code == 0 && !u->cancelled) ? UIP_DONE_OK : UIP_DONE_FAIL;
}

void uip_seen(ui_presets *u) { u->unseen = 0; }

const char *uip_last_result(ui_presets *u, int i) {
    return i >= 0 && i < u->np && i < MAX_PRESETS && u->last[i][0] ? u->last[i] : NULL;
}

int uip_view_lines(ui_presets *u) { return u->nvlines; }
const char *uip_view_line(ui_presets *u, int i) { return i >= 0 && i < u->nvlines ? u->vlines[i] : NULL; }
int uip_view_top(ui_presets *u) { return u->vtop; }

static void view_free(ui_presets *u) {
    for (int i = 0; i < u->nvlines; i++) free(u->vlines[i]);
    free(u->vlines);
    u->vlines = NULL; u->nvlines = u->vtop = u->vleft = 0;
}

/* ---- building the command ---- */

/* 1 if the expanded command references this "NAME=value" variable. */
static int env_used(const ui_presets *u, const char *kv) {
    char ref[40];
    snprintf(ref, sizeof ref, "{%.*s}", (int)(strchr(kv, '=') - kv), kv);
    return strstr(u->cmd, ref) != NULL;
}

static void to_confirm(ui_presets *u) {
    preset *p = &u->p[u->cur];
    if (!safe_chars(u->cfg->app_dir, "/") || !safe_chars(u->cfg->iface, NULL)) {
        message(u, UI_LIST, "The app folder path or interface name has characters other than letters, digits, . _ - /, so checks won't run. Rename the folder.");
        return;
    }
    preset_vars v = {0};
    v.iface = u->cfg->iface;
    if (p->target == PT_SUBNET) v.subnet = u->subnet;
    if (p->target == PT_LIST) v.targets_file = u->targets_file;
    if (p->target == PT_SINGLE) v.target = u->target;
    snprintf(u->hosts_out, sizeof u->hosts_out, "%s/state/last-findhosts.gnmap", u->cfg->app_dir);
    v.hosts_out = u->hosts_out;
    preset_env_free(u->env);
    preset_env(&v, u->env, 8);
    if (preset_expand(p->cmd, &v, u->cmd, sizeof u->cmd)) {
        u->cmd[0] = 0;
        message(u, UI_LIST, "This preset's command can't be built: an unknown {placeholder}, one its target type doesn't provide, one inside single quotes, or a result that's too long. Check presets.conf.");
        return;
    }
    u->confirm_scroll = 0;
    u->screen = UI_CONFIRM;
}

static int cmp_str(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

/* Values reach commands through the environment, but a template may still hand
 * them to another shell (sh -c, eval, watch, ssh). Keeping every value to a plain
 * character set means no value can ever be shell syntax or split into words. */
static int safe_chars(const char *s, const char *extra) {
    if (!*s) return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') ||
              *s == '.' || *s == '_' || *s == '-' || (extra && strchr(extra, *s))))
            return 0;
    return 1;
}

static int list_target_files(ui_presets *u, char names[][256], int max, int *skipped) {
    if (skipped) *skipped = 0;
    char d[600];
    snprintf(d, sizeof d, "%s/targets", u->cfg->app_dir);
    DIR *dir = opendir(d);
    if (!dir) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) && n < max) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".txt")) continue;
        if (!safe_chars(e->d_name, NULL) || e->d_name[0] == '-') { if (skipped) (*skipped)++; continue; }
        snprintf(names[n++], 256, "%s", e->d_name);
    }
    closedir(dir);
    qsort(names, n, 256, cmp_str);
    return n;
}

static void add_pick(ui_presets *u, const char *label, const char *value) {
    if (u->npick >= PICK_MAX) return;
    for (int i = 0; i < u->npick; i++) if (!strcmp(u->pick_val[i], value)) return;
    snprintf(u->pick[u->npick], 256, "%s", label);
    snprintf(u->pick_val[u->npick], 256, "%s", value);
    u->npick++;
}

static void start_pick_target(ui_presets *u) {
    u->npick = 0; u->pick_sel = 0; u->pick_top = 0; u->pick_note[0] = 0;
    static char files[64][256];
    int unsafe = 0;
    int nf = list_target_files(u, files, 64, &unsafe), skipped = 0;
    for (int f = 0; f < nf; f++) {
        char path[900];
        snprintf(path, sizeof path, "%s/targets/%s", u->cfg->app_dir, files[f]);
        target_list l;
        if (targets_load(path, &l)) { skipped++; targets_free(&l); continue; }
        for (int i = 0; i < l.n; i++)
            if (l.items[i].kind != TGT_CIDR || l.items[i].prefix == 32) add_pick(u, l.items[i].text, l.items[i].text);
        targets_free(&l);
    }
    refresh_net(u, 1);
    if (u->ni.ip && strcmp(u->ni.gateway, "-") && u->ni.gateway[0]) {
        char label[300];
        snprintf(label, sizeof label, "gateway %s", u->ni.gateway);
        add_pick(u, label, u->ni.gateway);
    }
    char cidr[64], err[160];
    if (!scope_current_subnet(u->ni.ip, u->ni.prefix, cidr, sizeof cidr, err, sizeof err)) {
        char path[700];
        hosts_state_path(path, sizeof path, u->cfg->app_dir, cidr);
        char *text = read_file(path, NULL);
        for (char *line = text ? strtok(text, "\n") : NULL; line; line = strtok(NULL, "\n")) {
            target t;
            if (target_parse(line, &t) == 0 && t.kind == TGT_IP) add_pick(u, line, line);
        }
        free(text);
    }
    if (skipped || unsafe)
        snprintf(u->pick_note, sizeof u->pick_note, "%d target file(s) skipped: invalid lines or name", skipped + unsafe);
    if (!u->npick) {
        message(u, UI_LIST, "No targets yet. Run \"Find hosts on this network\" or add a list in FieldKit/targets/.");
        return;
    }
    u->screen = UI_PICK_TARGET;
}

static void start_pick_list(ui_presets *u) {
    u->npick = 0; u->pick_sel = 0; u->pick_top = 0; u->pick_note[0] = 0;
    static char files[PICK_MAX][256];
    int unsafe = 0;
    int nf = list_target_files(u, files, PICK_MAX, &unsafe);
    for (int i = 0; i < nf; i++) add_pick(u, files[i], files[i]);
    if (unsafe) snprintf(u->pick_note, sizeof u->pick_note, "%d file(s) skipped: names may use only letters, digits, . _ -", unsafe);
    if (!u->npick) { message(u, UI_LIST, "No target lists. Put .txt files (one IP, range or hostname per line) in FieldKit/targets/."); return; }
    u->screen = UI_PICK_LIST;
}

static void choose_preset(ui_presets *u, int i) {
    u->cur = i;
    preset *p = &u->p[i];
    u->target[0] = u->subnet[0] = u->targets_file[0] = u->targets_desc[0] = 0;
    char err[200];
    switch (p->target) {
    case PT_NONE: to_confirm(u); break;
    case PT_SUBNET:
        refresh_net(u, 1);
        if (scope_current_subnet(u->ni.ip, u->ni.prefix, u->subnet, sizeof u->subnet, err, sizeof err)) {
            message(u, UI_LIST, err);
            return;
        }
        snprintf(u->targets_desc, sizeof u->targets_desc, "%s", u->subnet);
        to_confirm(u);
        break;
    case PT_LIST: start_pick_list(u); break;
    case PT_SINGLE: start_pick_target(u); break;
    }
}

static void picked(ui_presets *u) {
    const char *val = u->pick_val[u->pick_sel];
    if (u->screen == UI_PICK_LIST) {
        snprintf(u->targets_file, sizeof u->targets_file, "%s/targets/%s", u->cfg->app_dir, val);
        target_list l;
        if (targets_load(u->targets_file, &l)) {
            message(u, UI_PICK_LIST, l.err);
            targets_free(&l);
            return;
        }
        if (!l.n) { targets_free(&l); message(u, UI_PICK_LIST, "That target list is empty."); return; }
        snprintf(u->targets_desc, sizeof u->targets_desc, "%s (%d entr%s)", val, l.n, l.n == 1 ? "y" : "ies");
        targets_free(&l);
    } else {
        snprintf(u->target, sizeof u->target, "%s", val);
        snprintf(u->targets_desc, sizeof u->targets_desc, "%s", val);
    }
    to_confirm(u);
}

/* ---- running ---- */

static void out_line(void *user, const char *line) {
    ui_presets *u = user;
    int idx = (u->out_head + u->out_n) % OUT_MAX;
    if (u->out_n == OUT_MAX) u->out_head = (u->out_head + 1) % OUT_MAX; else u->out_n++;
    expand_tabs(line, u->out[idx], OUT_W);
    if (u->out_fn) u->out_fn(u->out_user, line);
}

static void run(ui_presets *u) {
    preset *p = &u->p[u->cur];
    char dir[600], sdir[600];
    snprintf(dir, sizeof dir, "%s/logs", u->cfg->app_dir);
    snprintf(sdir, sizeof sdir, "%s/state", u->cfg->app_dir);
    mkdirs(sdir);
    if (mkdirs(dir)) { message(u, UI_LIST, "Cannot create the logs folder on the SD card."); return; }
    u->log = log_create(u->log_path, sizeof u->log_path, dir, time(NULL), p->id);
    if (!u->log) { message(u, UI_LIST, "Cannot write the log file on the SD card."); return; }
    log_context ctx;
    refresh_net(u, 1);
    log_context_fill(&ctx, &u->ni, u->cfg->iface);
    const char *kv[2 * 10] = {"preset", p->id, "command", u->cmd, "targets", u->targets_desc[0] ? u->targets_desc : "-"};
    int nkv = 3;
    static char keys[8][24];
    for (int i = 0; u->env[i] && nkv < 10; i++) {
        if (!env_used(u, u->env[i])) continue;
        const char *eq = strchr(u->env[i], '=');
        snprintf(keys[i], sizeof keys[i], "%.*s", (int)(eq - u->env[i]), u->env[i]);
        kv[2 * nkv] = keys[i];
        kv[2 * nkv + 1] = eq + 1;
        nkv++;
    }
    log_header(u->log, "preset", &ctx, kv, nkv);
    u->out_n = u->out_head = u->out_scroll = 0;
    u->cancelled = 0;
    unlink(u->hosts_out);    /* never mistake an earlier run's results for this one's */
    u->r = runner_start(u->cmd, u->cfg->shell, u->log, u->env);
    if (!u->r) { fclose(u->log); u->log = NULL; message(u, UI_LIST, "Could not start the command."); return; }
    u->run_started = ms_now();
    u->found_count = 0;
    u->screen = UI_RUNNING;
}

static void save_hosts(ui_presets *u) {
    char *g = read_file(u->hosts_out, NULL);
    if (!g) return;
    static char ips[1024][48];
    int n = hosts_parse_grepable(g, ips, 1024);
    free(g);
    /* Keep only valid addresses inside the subnet that was scanned. */
    target net;
    if (target_parse(u->subnet, &net)) return;
    uint32_t mask = net.prefix == 0 ? 0 : 0xFFFFFFFFu << (32 - net.prefix);
    char path[700];
    hosts_state_path(path, sizeof path, u->cfg->app_dir, u->subnet);
    FILE *f = fopen(path, "w");
    if (!f) return;
    int kept = 0;
    for (int i = 0; i < n; i++) {
        target t;
        if (target_parse(ips[i], &t) || t.kind != TGT_IP || (t.ip & mask) != (net.ip & mask)) continue;
        fprintf(f, "%s\n", ips[i]);
        kept++;
    }
    fclose(f);
    n = kept;
    char note[96];
    snprintf(note, sizeof note, "%d host%s up - saved for single-target presets", n, n == 1 ? "" : "s");
    out_line(u, note);
    u->found_count = n;
    if (n) out_line(u, u->out_fn ? "Save them as a target list for the port and service scans with: fieldkit --save-found"
                                 : "Press Y to save them as a target list for the port and service scans.");
}

int uip_tick(ui_presets *u) {
    int before_n = u->out_n, before_screen = u->screen, before_head = u->out_head;
    if (u->r) {
        if (runner_pump(u->r, out_line, u)) {
            double secs;
            u->exit_code = runner_finish(u->r, &secs);
            if (u->cur < MAX_PRESETS) {
                if (u->cancelled) snprintf(u->last[u->cur], sizeof u->last[0], "cancelled");
                else snprintf(u->last[u->cur], sizeof u->last[0], "exit %d", u->exit_code);
            }
            u->r = NULL;
            fclose(u->log); u->log = NULL;
            if (u->p[u->cur].save_hosts && !u->cancelled && u->exit_code == 0 && u->subnet[0]) save_hosts(u);
            u->screen = UI_DONE;
            u->unseen = 1;
        }
    }
    int ntp = timesrc_ntp_poll();
    if (ntp >= 0 && !u->ntp_reported) {
        u->ntp_reported = 1;
        if (u->screen == UI_MESSAGE && strstr(u->msg, "Syncing"))
            message(u, UI_LIST, ntp == 0 ? "Clock synced over NTP." : "NTP sync failed. Check Wi-Fi, or use \"Set clock\".");
    }
    int spin = 0;
    if (u->screen == UI_RUNNING && ms_now() / 250 != u->last_spin) { u->last_spin = ms_now() / 250; spin = 1; }
    return spin || u->out_n != before_n || u->out_head != before_head || (int)u->screen != before_screen;
}

/* ---- logs ---- */

static int is_log_name(const char *n) {
    /* YYYYMMDD-HHMMSS-<suffix>.log (+ ssh-commands.log) */
    size_t l = strlen(n);
    if (!strcmp(n, "ssh-commands.log")) return 1;
    if (l < 21 || strcmp(n + l - 4, ".log")) return 0;
    for (int i = 0; i < 15; i++) if (i == 8 ? n[i] != '-' : (n[i] < '0' || n[i] > '9')) return 0;
    return n[15] == '-';
}

static int cmp_desc(const void *a, const void *b) {
    const char *x = strrchr((const char *)a, '/'), *y = strrchr((const char *)b, '/');
    return strcmp(y ? y : (const char *)b, x ? x : (const char *)a);
}

static void start_logs(ui_presets *u) {
    /* Gather every log, sort newest first, then keep PICK_MAX (FAT lists oldest first). */
    int cap = 512, n = 0;
    char (*paths)[256] = malloc((size_t)cap * 256);
    if (!paths) { message(u, UI_LIST, "Not enough memory to list logs."); return; }
    const char *subs[] = {"logs", "logs/sessions"};
    for (int d = 0; d < 2; d++) {
        char dir[700];
        snprintf(dir, sizeof dir, "%s/%s", u->cfg->app_dir, subs[d]);
        DIR *dp = opendir(dir);
        if (!dp) continue;
        struct dirent *e;
        while ((e = readdir(dp))) {
            if (!is_log_name(e->d_name)) continue;
            if (n == cap) {
                char (*more)[256] = realloc(paths, (size_t)cap * 2 * 256);
                if (!more) break;
                paths = more; cap *= 2;
            }
            if (snprintf(paths[n], 256, "%s/%s", dir, e->d_name) < 256) n++;   /* skip truncated */
        }
        closedir(dp);
    }
    qsort(paths, n, 256, cmp_desc);
    if (n > PICK_MAX) n = PICK_MAX;
    u->npick = 0; u->pick_sel = 0; u->pick_top = 0; u->pick_note[0] = 0;
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(paths[i], '/') + 1;
        char label[256];
        if (!strcmp(b, "ssh-commands.log")) snprintf(label, sizeof label, "ssh file transfers (ssh-commands.log)");
        else snprintf(label, sizeof label, "%.4s-%.2s-%.2s %.2s:%.2s:%.2s  %.*s%s", b, b + 4, b + 6, b + 9, b + 11, b + 13,
                      (int)(strlen(b) - 20), b + 16, strstr(paths[i], "/sessions/") ? "  (session)" : "");
        snprintf(u->pick[u->npick], 256, "%s", label);
        snprintf(u->pick_val[u->npick], 256, "%s", paths[i]);
        u->npick++;
    }
    free(paths);
    if (!u->npick) { message(u, UI_LIST, "No logs yet."); return; }
    u->screen = UI_LOGS;
}

#define VIEW_MAX_LINES 100000

/* Loads at most the last VIEW_MAX_BYTES of the file (only those bytes are read) and
 * the last VIEW_MAX_LINES lines, each stored at its real length. */
static void open_log(ui_presets *u, const char *path) {
    view_free(u);
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    /* Regular files only, opened without blocking (a FIFO named like a log would hang). */
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        if (fd >= 0) close(fd);
        message(u, UI_LOGS, "Can't read that log.");
        return;
    }
    off_t size = st.st_size;
    off_t from = size > VIEW_MAX_BYTES ? size - VIEW_MAX_BYTES : 0;
    size_t len = (size_t)(size - from);
    char *text = malloc(len + 1);
    if (!text || lseek(fd, from, SEEK_SET) < 0) { free(text); close(fd); message(u, UI_LOGS, "Not enough memory to open that log."); return; }
    size_t got = 0;
    while (got < len) {
        ssize_t r = read(fd, text + got, len - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    len = got;
    text[len] = 0;
    char *start = text;
    if (from > 0) { char *nl = strchr(start, '\n'); start = nl ? nl + 1 : start; }   /* partial first line */
    int total = 0;
    for (char *p = start; *p; p++) if (*p == '\n') total++;
    if (len && text[len - 1] != '\n') total++;
    int skip = total > VIEW_MAX_LINES ? total - VIEW_MAX_LINES : 0;
    int cap = total - skip > 0 ? total - skip : 1;
    u->vlines = malloc(sizeof *u->vlines * (size_t)cap);
    if (!u->vlines) { free(text); message(u, UI_LOGS, "Not enough memory to open that log."); return; }
    int idx = 0;
    for (char *p = start; p && *p && u->nvlines < cap; idx++) {
        char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        if (idx >= skip) {
            char raw[1024], line[1200];
            if (l >= sizeof raw) l = sizeof raw - 1;
            memcpy(raw, p, l); raw[l] = 0;
            for (char *q = raw; *q; q++) if ((unsigned char)*q < 0x20 && *q != '\t') *q = ' ';
            expand_tabs(raw, line, sizeof line);
            char *dup = strdup(line);
            if (!dup) break;
            u->vlines[u->nvlines++] = dup;
        }
        p = nl ? nl + 1 : NULL;
    }
    free(text);
    const char *b = strrchr(path, '/');
    snprintf(u->vtitle, sizeof u->vtitle, "%s%s", b ? b + 1 : path, (from > 0 || skip) ? " (end of log)" : "");
    u->screen = UI_LOG_VIEW;
}

static int save_found_list(ui_presets *u) {
    char src[700], dst[800], name[96];
    hosts_state_path(src, sizeof src, u->cfg->app_dir, u->subnet);
    char *ips = read_file(src, NULL);
    if (!ips || !*ips) { free(ips); message(u, UI_DONE, "No hosts to save."); return -1; }
    int count = 0;
    for (const char *q = ips; *q; q++) if (*q == '\n') count++;
    snprintf(name, sizeof name, "found-%s.txt", u->subnet);
    for (char *q = name; *q; q++) if (*q == '/') *q = '_';
    char tdir[700];
    snprintf(tdir, sizeof tdir, "%s/targets", u->cfg->app_dir);
    mkdirs(tdir);
    /* Never overwrite: the user may have edited an earlier list. */
    char stem[96];
    snprintf(stem, sizeof stem, "%.*s", (int)(strlen(name) - 4), name);     /* found-<subnet> */
    FILE *f = NULL;
    for (int i = 1; i < 100 && !f; i++) {
        if (i == 1) snprintf(name, sizeof name, "%s.txt", stem);
        else snprintf(name, sizeof name, "%s-%d.txt", stem, i);
        snprintf(dst, sizeof dst, "%s/%s", tdir, name);
        int fd = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd >= 0) f = fdopen(fd, "w");
        else if (errno != EEXIST) break;
    }
    if (!f) { free(ips); message(u, UI_DONE, "Couldn't write the target list."); return -1; }
    fprintf(f, "# Hosts found by \"Find hosts\" on %s. Edit freely.\n%s", u->subnet, ips);
    fclose(f);
    free(ips);
    char m[300];
    snprintf(m, sizeof m, "Saved %d host%s to targets/%s. Pick it in \"Common open ports\" or \"Service versions\".",
             count, count == 1 ? "" : "s", name);
    message(u, UI_LIST, m);
    return 0;
}

/* X on a results screen. A subnet check only re-runs on the same network: after a
 * Wi-Fi change the old range may belong to someone else. */
static void rerun(ui_presets *u) {
    if (u->p[u->cur].target == PT_SUBNET) {
        char now[64] = "", err[200];
        refresh_net(u, 1);
        if (scope_current_subnet(u->ni.ip, u->ni.prefix, now, sizeof now, err, sizeof err) || strcmp(now, u->subnet)) {
            char m[300];
            snprintf(m, sizeof m, "The network changed since this ran (was %s, now %s). Choose the check again from the list.",
                     u->subnet, now[0] ? now : "not connected");
            message(u, UI_LIST, m);
            return;
        }
    }
    run(u);
}

/* ---- headless use (fieldkit --run) ---- */

void uip_set_output(ui_presets *u, runner_line_fn fn, void *user) { u->out_fn = fn; u->out_user = user; }
void uip_choose(ui_presets *u, int i) { if (i >= 0 && i < u->np) choose_preset(u, i); }
const char *uip_pick_value(ui_presets *u, int i) { return i >= 0 && i < u->npick ? u->pick_val[i] : NULL; }

int uip_pick_by_value(ui_presets *u, const char *value) {
    if (u->screen != UI_PICK_LIST && u->screen != UI_PICK_TARGET) return -1;
    for (int i = 0; i < u->npick; i++)
        if (!strcmp(u->pick_val[i], value)) { u->pick_sel = i; picked(u); return 0; }
    return -1;
}

void uip_run(ui_presets *u) { if (u->screen == UI_CONFIRM) run(u); }
void uip_cancel(ui_presets *u) { if (u->r && u->screen == UI_RUNNING) { u->cancelled = 1; runner_cancel(u->r); } }
int uip_exit_code(ui_presets *u) { return u->exit_code; }
int uip_cancelled(ui_presets *u) { return u->cancelled; }
const char *uip_targets_desc(ui_presets *u) { return u->targets_desc; }

int uip_save_found(ui_presets *u) {
    char err[200];
    refresh_net(u, 1);
    if (scope_current_subnet(u->ni.ip, u->ni.prefix, u->subnet, sizeof u->subnet, err, sizeof err)) {
        u->subnet[0] = 0;
        message(u, UI_LIST, err);
        return -1;
    }
    return save_found_list(u);
}

/* ---- buttons ---- */

static void system_item(ui_presets *u, int which) {
    char err[200] = "", busybox[600];
    snprintf(busybox, sizeof busybox, "%s/bin/busybox", u->cfg->app_dir);
    if (which == SYS_SSH) {
        if (sshd_running()) { sshd_stop(); message(u, UI_LIST, "SSH stopped."); return; }
        if (sshd_start(u->cfg, err, sizeof err)) { message(u, UI_LIST, err); return; }
        char m[200], ip[20] = "<device ip>";
        refresh_net(u, 1);
        if (u->ni.ip) ip_str(u->ni.ip, ip, sizeof ip);
        snprintf(m, sizeof m, "SSH running. Connect with: ssh -p %d root@%s", u->cfg->ssh_port, ip);
        message(u, UI_LIST, m);
    } else if (which == SYS_SSH_KEEP) {
        /* Applies now (main checks it on exit) and is saved for next time. */
        u->cfg->ssh_keep_running = !u->cfg->ssh_keep_running;
        char path[700], m[400];
        snprintf(path, sizeof path, "%s/fieldkit.conf", u->cfg->app_dir);
        if (config_set_value(path, "ssh", "keep_running", u->cfg->ssh_keep_running ? "yes" : "no", err, sizeof err)) {
            snprintf(m, sizeof m, "Changed until you leave Field Kit, but not saved to fieldkit.conf. %s", err);
            message(u, UI_LIST, m);
        }
    } else if (which == SYS_REMOTE) {
        if (!tor_now(u)->running) {
            if (remote_start(u->cfg, err, sizeof err)) { message(u, UI_LIST, err); return; }
            u->tor_at = -100000;   /* show the new state now, not in 2 s */
        }
        u->screen = UI_REMOTE;
    } else if (which == SYS_SCREEN_OFF) {
        u->screen_off_req = 1;
    } else if (which == SYS_NTP) {
        if (timesrc_kind() == TS_SYSTEM) { message(u, UI_LIST, "The desktop build uses the system clock."); return; }
        if (timesrc_ntp_start(busybox, u->cfg->ntp_server, 15)) { message(u, UI_LIST, "A clock sync is already running."); return; }
        u->ntp_reported = 0;
        message(u, UI_LIST, "Syncing clock over NTP...");
    } else if (which == SYS_SETTIME) {
        time_t now = time(NULL);
        localtime_r(&now, &u->tm_edit);
        u->tfield = 0;
        u->screen = UI_SET_TIME;
    } else if (which == SYS_LOGS) {
        start_logs(u);
    } else {
        u->screen = UI_HELP;
    }
}

static void move(int *sel, int *top, int n, int d, int visible) {
    if (n <= 0) return;
    *sel = (*sel + d + n) % n;
    if (*sel < *top) *top = *sel;
    if (*sel >= *top + visible) *top = *sel - visible + 1;
}

#define LIST_VISIBLE 18
#define LIST_ROWS 14   /* main list: rows that fit above the description with two headers */
#define CMD_LINES 12   /* command lines shown on the confirm screen */
#define OUT_VISIBLE 24

static void set_time_button(ui_presets *u, fk_button b) {
    int *f[] = {&u->tm_edit.tm_year, &u->tm_edit.tm_mon, &u->tm_edit.tm_mday, &u->tm_edit.tm_hour, &u->tm_edit.tm_min};
    int lo[] = {120, 0, 1, 0, 0}, hi[] = {199, 11, 31, 23, 59};
    if (b == FK_BTN_LEFT) u->tfield = (u->tfield + 4) % 5;
    else if (b == FK_BTN_RIGHT) u->tfield = (u->tfield + 1) % 5;
    else if (b == FK_BTN_UP || b == FK_BTN_DOWN) {
        int *v = f[u->tfield];
        *v += b == FK_BTN_UP ? 1 : -1;
        if (*v > hi[u->tfield]) *v = lo[u->tfield];
        if (*v < lo[u->tfield]) *v = hi[u->tfield];
    } else if (b == FK_BTN_B) u->screen = UI_LIST;
    else if (b == FK_BTN_A) {
        char busybox[600];
        snprintf(busybox, sizeof busybox, "%s/bin/busybox", u->cfg->app_dir);
        u->tm_edit.tm_sec = 0;
        if (timesrc_set_manual(&u->tm_edit, busybox)) message(u, UI_LIST, "Could not set the clock.");
        else message(u, UI_LIST, "Clock set. Logs will record the time source as \"manual\".");
    }
}

void uip_button(ui_presets *u, fk_button b) {
    switch (u->screen) {
    case UI_LIST:
        if (b == FK_BTN_UP) move(&u->sel, &u->top, list_len(u), -1, LIST_ROWS);
        else if (b == FK_BTN_DOWN) move(&u->sel, &u->top, list_len(u), 1, LIST_ROWS);
        else if (b == FK_BTN_A || b == FK_BTN_START) {
            if (u->sel < u->np) choose_preset(u, u->sel); else system_item(u, u->sel - u->np);
        }
        break;
    case UI_PICK_LIST:
    case UI_PICK_TARGET:
        if (b == FK_BTN_UP) move(&u->pick_sel, &u->pick_top, u->npick, -1, LIST_VISIBLE);
        else if (b == FK_BTN_DOWN) move(&u->pick_sel, &u->pick_top, u->npick, 1, LIST_VISIBLE);
        else if (b == FK_BTN_A || b == FK_BTN_START) picked(u);
        else if (b == FK_BTN_B) u->screen = UI_LIST;
        break;
    case UI_CONFIRM:
        if (b == FK_BTN_A || b == FK_BTN_START) run(u);
        else if (b == FK_BTN_B) u->screen = UI_LIST;
        else if (b == FK_BTN_DOWN || b == FK_BTN_R1) u->confirm_scroll += b == FK_BTN_R1 ? CMD_LINES : 1;
        else if (b == FK_BTN_UP || b == FK_BTN_L1) u->confirm_scroll -= b == FK_BTN_L1 ? CMD_LINES : 1;
        if (u->confirm_scroll < 0) u->confirm_scroll = 0;
        break;
    case UI_RUNNING:
    case UI_DONE: {
        int maxs = u->out_n > OUT_VISIBLE ? u->out_n - OUT_VISIBLE : 0;
        if (b == FK_BTN_B && u->screen == UI_RUNNING) { u->cancelled = 1; runner_cancel(u->r); }
        else if ((b == FK_BTN_B || b == FK_BTN_A) && u->screen == UI_DONE) u->screen = UI_LIST;
        else if (b == FK_BTN_Y && u->screen == UI_DONE && u->found_count > 0) { (void)save_found_list(u); break; }
        else if (b == FK_BTN_X && u->screen == UI_DONE && u->cmd[0]) { rerun(u); break; }
        else if (b == FK_BTN_UP) u->out_scroll++;
        else if (b == FK_BTN_DOWN) u->out_scroll--;
        else if (b == FK_BTN_L1) u->out_scroll += OUT_VISIBLE;
        else if (b == FK_BTN_R1) u->out_scroll -= OUT_VISIBLE;
        if (u->out_scroll > maxs) u->out_scroll = maxs;
        if (u->out_scroll < 0) u->out_scroll = 0;
        break;
    }
    case UI_SET_TIME: set_time_button(u, b); break;
    case UI_LOGS:
        if (b == FK_BTN_UP) move(&u->pick_sel, &u->pick_top, u->npick, -1, LIST_VISIBLE);
        else if (b == FK_BTN_DOWN) move(&u->pick_sel, &u->pick_top, u->npick, 1, LIST_VISIBLE);
        else if (b == FK_BTN_A || b == FK_BTN_START) open_log(u, u->pick_val[u->pick_sel]);
        else if (b == FK_BTN_B) u->screen = UI_LIST;
        break;
    case UI_LOG_VIEW: {
        int page = OUT_VISIBLE, maxtop = u->nvlines > page ? u->nvlines - page : 0;
        if (b == FK_BTN_DOWN) u->vtop++;
        else if (b == FK_BTN_UP) u->vtop--;
        else if (b == FK_BTN_R1) u->vtop += page;
        else if (b == FK_BTN_L1) u->vtop -= page;
        else if (b == FK_BTN_R2) u->vtop = maxtop;
        else if (b == FK_BTN_L2) u->vtop = 0;
        else if (b == FK_BTN_RIGHT) u->vleft += 40;
        else if (b == FK_BTN_LEFT) u->vleft = u->vleft >= 40 ? u->vleft - 40 : 0;
        else if (b == FK_BTN_B) { view_free(u); u->screen = UI_LOGS; break; }
        if (u->vtop > maxtop) u->vtop = maxtop;
        if (u->vtop < 0) u->vtop = 0;
        break;
    }
    case UI_HELP:
        if (b == FK_BTN_A || b == FK_BTN_B || b == FK_BTN_START) u->screen = UI_LIST;
        break;
    case UI_REMOTE:
        if (b == FK_BTN_B) u->screen = UI_LIST;
        else if (b == FK_BTN_X) {
            remote_stop();
            u->tor_at = -100000;
            message(u, UI_LIST, "Remote access stopped.");
        }
        break;
    case UI_MESSAGE:
        if (b == FK_BTN_A || b == FK_BTN_B || b == FK_BTN_START) u->screen = u->msg_back;
        break;
    }
}

/* ---- drawing ---- */

#define BG FK_BG
/* Word-wraps s at cols; draws lines [skip, skip+max_lines) and returns the total line count. */
static int wrap_text_skip(fk_canvas *c, int x, int y, int cols, const char *s, uint32_t fg, int max_lines, int skip) {
    int lines = 0;
    size_t len = strlen(s), pos = 0;
    while (pos < len) {
        size_t take = len - pos > (size_t)cols ? (size_t)cols : len - pos;
        if (pos + take < len) {
            size_t sp = take;
            while (sp > 0 && s[pos + sp] != ' ') sp--;
            if (sp > (size_t)cols / 2) take = sp;
        }
        if (lines >= skip && lines < skip + max_lines) {
            char buf[256];
            snprintf(buf, sizeof buf, "%.*s", (int)take, s + pos);
            gfx_text(c, x, y + (lines - skip) * FK_CELL_H, buf, fg, BG);
        }
        pos += take;
        while (pos < len && s[pos] == ' ') pos++;
        lines++;
    }
    return lines;
}

static int wrap_text(fk_canvas *c, int x, int y, int cols, const char *s, uint32_t fg, int max_lines) {
    int total = wrap_text_skip(c, x, y, cols, s, fg, max_lines, 0);
    return total < max_lines ? total : max_lines;
}

static void draw_net_line(ui_presets *u, fk_canvas *c, int y) {
    char cidr[48], line[200];
    netinfo_cidr_str(&u->ni, cidr, sizeof cidr);
    if (u->ni.ip) snprintf(line, sizeof line, "%s %s  gw %s  ssid %s", u->ni.iface, cidr, u->ni.gateway, u->ni.ssid);
    else snprintf(line, sizeof line, "%s: not connected", u->ni.iface);
    gfx_text(c, 8, y, line, FK_DIM, BG);
}

static void hint(fk_canvas *c, const char *s) {
    gfx_fill(c, 0, c->h - FK_CELL_H - 4, c->w, FK_CELL_H + 4, 0x0B0F12);
    gfx_text(c, 8, c->h - FK_CELL_H - 2, s, FK_DIM, 0x0B0F12);
}

static const char *target_tag(preset_target t) {
    switch (t) {
    case PT_SUBNET: return "subnet";
    case PT_LIST: return "list";
    case PT_SINGLE: return "1 host";
    default: return "";
    }
}

static void section(fk_canvas *c, int y, const char *title) {
    gfx_text(c, 8, y, title, FK_DIM, BG);
    int x = 8 + ((int)strlen(title) + 1) * FK_CELL_W;
    gfx_fill(c, x, y + 8, c->w - x - 8, 1, 0x2A333C);
}

static void draw_list(ui_presets *u, fk_canvas *c, int y0) {
    draw_net_line(u, c, y0 + 4);
    int y = y0 + 24, n = list_len(u);
    for (int i = u->top; i < n && i < u->top + LIST_ROWS; i++) {
        if (i == u->top || i == u->np) {
            if (i < u->np) section(c, y, "CHECKS");
            else section(c, y, "SYSTEM");
            y += FK_CELL_H + 2;
        }
        int sel = i == u->sel;
        uint32_t bg = sel ? FK_ACCENT : BG, fg = sel ? 0x0B0F12 : FK_FG;
        gfx_fill(c, 4, y, c->w - 8, FK_CELL_H + 4, bg);
        gfx_text(c, 12, y + 2, uip_list_label(u, i), fg, bg);
        if (i < u->np) {
            /* right side: last result this session, then the target type */
            int rx = c->w - 12;
            const char *tag = target_tag(u->p[i].target);
            if (*tag) {
                rx -= (int)strlen(tag) * FK_CELL_W;
                gfx_text(c, rx, y + 2, tag, sel ? 0x0B0F12 : FK_DIM, bg);
                rx -= FK_CELL_W * 2;
            }
            const char *last = uip_last_result(u, i);
            if (last) {
                int ok = !strcmp(last, "exit 0");
                char badge[24];
                snprintf(badge, sizeof badge, "%s %s", ok ? "\xe2\x9c\x93" : "!", ok ? "ok" : last);
                int bw = 0;
                for (const char *q = badge; *q;) { utf8_next(&q); bw++; }
                rx -= bw * FK_CELL_W;
                gfx_text(c, rx, y + 2, badge, sel ? 0x0B0F12 : (ok ? 0x81C784 : FK_WARN), bg);
            }
        }
        y += FK_CELL_H + 6;
    }
    int dy = c->h - 3 * FK_CELL_H - 10;
    gfx_fill(c, 8, dy - 6, c->w - 16, 1, 0x2A333C);
    if (u->sel < u->np && u->p[u->sel].desc[0])
        wrap_text(c, 8, dy, 78, u->p[u->sel].desc, FK_FG, 2);
    else if (u->sel >= u->np) {
        static const char *sys_desc[SYS_COUNT] = {
            "Key-only SSH on the device. Put your public key in FieldKit/ssh/authorized_keys.",
            NULL,   /* SYS_SSH_KEEP: built below */
            "Reach SSH from anywhere through Tor, no account needed. Relays can see this network's public IP (single-onion mode, for less lag).",
            "Turns the screen off. Field Kit, SSH and anything running keep going. Any button turns it back on.",
            "Set the clock from the network so log times are trustworthy.",
            "Set the clock by hand when there's no internet.",
            "Read preset logs and shell transcripts on the device.",
            "Buttons for each mode and where things are saved."};
        char keep[200];
        const char *d = sys_desc[u->sel - u->np];
        if (u->sel - u->np == SYS_SSH_KEEP) {
            int m = u->cfg->ssh_stop_after_idle;
            char off[80];
            if (m > 0) snprintf(off, sizeof off, "Either way it turns off after %d min with nobody connected.", m);
            else snprintf(off, sizeof off, "It never turns itself off (stop_after_idle = 0).");
            snprintf(keep, sizeof keep, "Whether SSH keeps running after you leave Field Kit, e.g. to play a game. %s", off);
            d = keep;
        }
        wrap_text(c, 8, dy, 78, d, FK_DIM, 2);
    }
    char tl[120], h[200];
    timesrc_label(tl, sizeof tl);
    snprintf(h, sizeof h, "A select   Menu terminal   clock: %s", tl);
    hint(c, h);
}

static void draw_pick(ui_presets *u, fk_canvas *c, int y0) {
    gfx_text(c, 8, y0 + 4, u->screen == UI_PICK_LIST ? "Choose a target list:" : "Choose a target:", FK_ACCENT, BG);
    if (u->pick_note[0]) gfx_text(c, 8, y0 + 22, u->pick_note, FK_WARN, BG);
    int y = y0 + 44;
    for (int i = u->pick_top; i < u->npick && i < u->pick_top + LIST_VISIBLE; i++) {
        int sel = i == u->pick_sel;
        uint32_t bg = sel ? FK_ACCENT : BG;
        gfx_fill(c, 4, y, c->w - 8, FK_CELL_H + 4, bg);
        gfx_text(c, 12, y + 2, u->pick[i], sel ? 0x0B0F12 : FK_FG, bg);
        y += FK_CELL_H + 6;
    }
    hint(c, "A choose   B back");
}

static void draw_confirm(ui_presets *u, fk_canvas *c, int y0) {
    preset *p = &u->p[u->cur];
    int y = y0 + 6;
    gfx_text(c, 8, y, p->name, FK_ACCENT, BG); y += 28;
    /* The whole command, always: scroll with Up/Down (L1/R1 page) if it's long. */
    int total = wrap_text_skip(c, 24, -1000, 74, u->cmd, FK_FG, 0, 0);
    if (u->confirm_scroll > total - CMD_LINES) u->confirm_scroll = total > CMD_LINES ? total - CMD_LINES : 0;
    if (total > CMD_LINES) {
        char h[80];
        snprintf(h, sizeof h, "Command (lines %d-%d of %d, Up/Down to scroll):", u->confirm_scroll + 1,
                 u->confirm_scroll + CMD_LINES, total);
        gfx_text(c, 8, y, h, FK_WARN, BG);
    } else {
        gfx_text(c, 8, y, "Command:", FK_DIM, BG);
    }
    y += FK_CELL_H + 2;
    int shown = wrap_text_skip(c, 24, y, 74, u->cmd, FK_FG, CMD_LINES, u->confirm_scroll);
    y += (shown < CMD_LINES ? shown : CMD_LINES) * FK_CELL_H + 10;
    if (u->targets_desc[0]) {
        gfx_text(c, 8, y, "Targets:", FK_DIM, BG); y += FK_CELL_H + 2;
        y += wrap_text(c, 24, y, 74, u->targets_desc, FK_FG, 3) * FK_CELL_H + 10;
    }
    /* The values behind "${FK_...}" in the command, exactly as the command gets them. */
    int shown_vals = 0;
    for (int i = 0; u->env[i] && y < c->h - 5 * FK_CELL_H; i++) {
        if (!env_used(u, u->env[i])) continue;
        if (!shown_vals++) { gfx_text(c, 8, y, "Values:", FK_DIM, BG); y += FK_CELL_H + 2; }
        y += wrap_text(c, 24, y, 74, u->env[i], FK_FG, 2) * FK_CELL_H;
    }
    if (shown_vals) y += 10;
    gfx_text(c, 8, y, "Network:", FK_DIM, BG); y += FK_CELL_H + 2;
    draw_net_line(u, c, y); y += FK_CELL_H + 14;
    if (timesrc_kind() == TS_UNSYNCED) { gfx_text(c, 8, y, "Clock not synced: log times may be wrong.", FK_WARN, BG); y += 24; }
    hint(c, "A run   B cancel");
}

static void draw_output(ui_presets *u, fk_canvas *c, int y0) {
    preset *p = &u->p[u->cur];
    char title[200];
    if (u->screen == UI_RUNNING) {
        static const char spin[] = "|/-\\";
        long el = (ms_now() - u->run_started) / 1000;
        snprintf(title, sizeof title, "%s  %c running %ld:%02ld", p->name, spin[(ms_now() / 250) % 4], el / 60, el % 60);
    }
    else if (u->cancelled) snprintf(title, sizeof title, "%s - cancelled", p->name);
    else snprintf(title, sizeof title, "%s - exit %d", p->name, u->exit_code);
    gfx_text(c, 8, y0 + 4, title, u->screen == UI_RUNNING ? FK_ACCENT : (u->exit_code || u->cancelled ? FK_WARN : FK_ACCENT), BG);
    int first = u->out_n - OUT_VISIBLE - u->out_scroll;
    if (first < 0) first = 0;
    int y = y0 + 26;
    for (int i = first; i < u->out_n && i < first + OUT_VISIBLE; i++) {
        char line[81];
        snprintf(line, sizeof line, "%.80s", u->out[(u->out_head + i) % OUT_MAX]);
        gfx_text(c, 0, y, line, FK_FG, BG);
        y += FK_CELL_H;
    }
    if (u->screen == UI_RUNNING) hint(c, "B cancel   Up/Down/L1/R1 scroll");
    else if (u->found_count > 0) hint(c, "Y save hosts as target list   X run again   A/B back");
    else {
        char h[300];
        const char *base = strrchr(u->log_path, '/');
        snprintf(h, sizeof h, "X run again   A/B back   log: %s", base ? base + 1 : u->log_path);
        hint(c, h);
    }
}

static void draw_set_time(ui_presets *u, fk_canvas *c, int y0) {
    gfx_text(c, 8, y0 + 6, "Set clock", FK_ACCENT, BG);
    char f[5][8];
    snprintf(f[0], 8, "%04d", u->tm_edit.tm_year + 1900);
    snprintf(f[1], 8, "%02d", u->tm_edit.tm_mon + 1);
    snprintf(f[2], 8, "%02d", u->tm_edit.tm_mday);
    snprintf(f[3], 8, "%02d", u->tm_edit.tm_hour);
    snprintf(f[4], 8, "%02d", u->tm_edit.tm_min);
    const char *sep[5] = {"-", "-", "  ", ":", ""};
    int x = 40, y = y0 + 60;
    for (int i = 0; i < 5; i++) {
        int sel = i == u->tfield;
        x += 8 * gfx_text(c, x, y, f[i], sel ? 0x0B0F12 : FK_FG, sel ? FK_ACCENT : BG);
        x += 8 * gfx_text(c, x, y, sep[i], FK_FG, BG);
    }
    gfx_text(c, 40, y + 40, "Local time. Up/Down change, Left/Right move.", FK_DIM, BG);
    hint(c, "A set   B back");
}

static void draw_log_view(ui_presets *u, fk_canvas *c, int y0) {
    char t[200];
    snprintf(t, sizeof t, "%s  (%d-%d of %d)", u->vtitle, u->nvlines ? u->vtop + 1 : 0,
             u->vtop + OUT_VISIBLE < u->nvlines ? u->vtop + OUT_VISIBLE : u->nvlines, u->nvlines);
    gfx_text(c, 8, y0 + 4, t, FK_ACCENT, BG);
    int y = y0 + 26;
    for (int i = u->vtop; i < u->nvlines && i < u->vtop + OUT_VISIBLE; i++) {
        const char *l = u->vlines[i];
        size_t len = strlen(l);
        char line[81];
        snprintf(line, sizeof line, "%.80s", (size_t)u->vleft < len ? l + u->vleft : "");
        uint32_t fg = l[0] == '#' || !strncmp(l, "---", 3) ? FK_ACCENT : FK_FG;
        gfx_text(c, 0, y, line, fg, BG);
        y += FK_CELL_H;
    }
    hint(c, "Up/Down line  L1/R1 page  L2/R2 top/end  Left/Right pan  B back");
}

static void draw_help(ui_presets *u, fk_canvas *c, int y0) {
    char ssh_line[96];
    snprintf(ssh_line, sizeof ssh_line, "  ssh/authorized_keys  your public key for SSH (port %d)", u->cfg->ssh_port);
    const char *lines[] = {
        "TERMINAL (keyboard shown)",
        "  D-pad move   A type   B backspace   X space   Y tab   Start enter",
        "  L1/R1 layer (abc / ABC / keys)   L2 ctrl next key   R2 esc",
        "  Select hide keyboard   bottom row: quick commands",
        "TERMINAL (keyboard hidden)",
        "  D-pad arrows   L1/R1 scroll back/forward   L2 Ctrl-C",
        "PRESETS",
        "  Up/Down choose   A select   B back",
        "  Results: X run again   Y save found hosts as a target list",
        "  Remote (Tor)  address, QR code and ssh line to reach SSH from anywhere",
        "EVERYWHERE",
        "  Menu switch Terminal/Presets   hold Menu exit",
        "  Screen off (Presets)  any button wakes it; that press does nothing else",
        "TERMINAL COMMANDS",
        "  alpine  Alpine Linux with apk",
        "  python3 git nano tcpdump socat nmap curl tmux rsync ssh   (--help on each)",
        "  fieldkit --list / --run ID / --status   presets and SSH from a shell",
        "FILES (App/FieldKit/)",
        "  targets/*.txt  one IP, range or hostname per line",
        "  logs/  preset logs    logs/sessions/  shell transcripts",
        ssh_line,
        "  fieldkit.conf  settings    presets.conf  checks",
    };
    int y = y0 + 6;
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        gfx_text(c, 8, y, lines[i], lines[i][0] == ' ' ? FK_FG : FK_ACCENT, BG);
        y += FK_CELL_H + (lines[i][0] == ' ' ? 2 : 4);
    }
    hint(c, "A/B back");
}

#define QR_MAX 240

static void draw_remote(ui_presets *u, fk_canvas *c, int y0) {
    const tor_state *st = tor_now(u);
    char line[400];
    int y = y0 + 6;
    gfx_text(c, 8, y, "Remote access over Tor", FK_ACCENT, BG);
    y += 28;
    if (st->ready) {
        /* Left: address and port. Right half: QR code of the address. */
        int qy = y0 + 30, side = qr_draw(c, c->w / 2 + (c->w / 2 - QR_MAX) / 2, qy, QR_MAX, st->onion);
        gfx_text(c, 8, y, "Address:", FK_DIM, BG); y += FK_CELL_H + 4;
        snprintf(line, sizeof line, "%.28s", st->onion);
        gfx_text(c, 16, y, line, FK_FG, BG); y += FK_CELL_H + 2;
        gfx_text(c, 16, y, strlen(st->onion) > 28 ? st->onion + 28 : "", FK_FG, BG); y += FK_CELL_H + 14;
        snprintf(line, sizeof line, "Port %d", u->cfg->ssh_port);
        gfx_text(c, 8, y, line, FK_FG, BG); y += FK_CELL_H + 14;
        if (side > 0 && qy + side > y) y = qy + side;
        y += 12;
        gfx_text(c, 8, y, "Connect with:", FK_DIM, BG); y += FK_CELL_H + 2;
        snprintf(line, sizeof line, "ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %%h %%p' -p %d root@%s",
                 u->cfg->ssh_port, st->onion);
        y += wrap_text(c, 16, y, 76, line, FK_FG, 3) * FK_CELL_H + 8;
        gfx_text(c, 8, y, "Saved ssh config: see docs/REMOTE.md", FK_DIM, BG); y += FK_CELL_H + 6;
    } else if (st->running) {
        /* Never "failed" while tor runs: it keeps trying and may still connect. */
        snprintf(line, sizeof line, "Connecting to Tor: %d%% - %s", st->pct, st->step[0] ? st->step : "Starting");
        y += wrap_text(c, 8, y, 78, line, FK_FG, 2) * FK_CELL_H + 8;
        if (st->pct >= 100) {
            gfx_text(c, 8, y, "Waiting for Tor to write the onion address.", FK_DIM, BG);
        } else if (st->elapsed_s >= 180) {
            snprintf(line, sizeof line, "Still trying after %ld min: Tor may be blocked on this network", st->elapsed_s / 60);
            gfx_text(c, 8, y, line, FK_WARN, BG);
        } else {
            snprintf(line, sizeof line, "Elapsed: %ld:%02ld", st->elapsed_s / 60, st->elapsed_s % 60);
            gfx_text(c, 8, y, line, FK_DIM, BG);
        }
        y += FK_CELL_H + 14;
    } else {
        gfx_text(c, 8, y, st->wanted ? "Restarting: Tor stopped. Field Kit retries once a minute."
                                     : "Remote access is off.", FK_FG, BG);
        y += FK_CELL_H + 14;
    }
    /* The cost of single-onion mode, stated where the address is shown. */
    gfx_text(c, 8, y, "Single-onion: relays can see this network's public IP.", FK_DIM, BG);
    y += FK_CELL_H + 10;
    if (!st->ready && (st->clock_skew || timesrc_kind() == TS_UNSYNCED)) {
        y += wrap_text(c, 8, y, 78, "Clock not set: Tor needs the right time. Use Set clock or Sync clock first",
                       FK_WARN, 2) * FK_CELL_H + 6;
    }
    if (!u->ni.ip) { gfx_text(c, 8, y, "No network", FK_WARN, BG); y += FK_CELL_H + 6; }
    if (st->note[0]) wrap_text(c, 8, y, 78, st->note, FK_WARN, 3);
    hint(c, "X stop remote access   B back");
}

void uip_draw(ui_presets *u, fk_canvas *c, int y0) {
    gfx_fill(c, 0, y0, c->w, c->h - y0, BG);
    refresh_net(u, 0);
    switch (u->screen) {
    case UI_LIST: draw_list(u, c, y0); break;
    case UI_PICK_LIST: case UI_PICK_TARGET: draw_pick(u, c, y0); break;
    case UI_CONFIRM: draw_confirm(u, c, y0); break;
    case UI_RUNNING: case UI_DONE: draw_output(u, c, y0); break;
    case UI_SET_TIME: draw_set_time(u, c, y0); break;
    case UI_MESSAGE: {
        int lines = wrap_text_skip(c, 0, -1000, 66, u->msg, FK_FG, 0, 0);
        if (lines > 12) lines = 12;
        int bh = lines * FK_CELL_H + 32, by = y0 + (c->h - y0 - bh) / 2 - 20;
        gfx_fill(c, 40, by, c->w - 80, bh, 0x2A333C);
        gfx_fill(c, 42, by + 2, c->w - 84, bh - 4, 0x161C22);
        gfx_fill(c, 42, by + 2, 4, bh - 4, FK_ACCENT);
        wrap_text(c, 60, by + 16, 66, u->msg, FK_FG, 12);
        hint(c, "A/B ok");
        break;
    }
    case UI_LOGS:
        draw_pick(u, c, y0);
        gfx_fill(c, 0, y0, c->w, 20, BG);
        gfx_text(c, 8, y0 + 4, "Logs (newest first):", FK_ACCENT, BG);
        hint(c, "A open   B back");
        break;
    case UI_LOG_VIEW: draw_log_view(u, c, y0); break;
    case UI_HELP: draw_help(u, c, y0); break;
    case UI_REMOTE: draw_remote(u, c, y0); break;
    }
}
