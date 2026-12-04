#include "ui_presets.h"
#include "gfx.h"
#include "scope.h"
#include "sshd.h"
#include "timesrc.h"
#include "transcript.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define OUT_MAX 1500
#define OUT_W 128
#define PICK_MAX 256
enum { SYS_SSH, SYS_NTP, SYS_SETTIME, SYS_COUNT };

struct ui_presets {
    fk_config *cfg;
    preset *p; int np;
    ui_screen screen;
    int sel, top;
    netinfo ni; int ni_fixed; long ni_at;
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
};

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

void uip_free(ui_presets *u) {
    if (!u) return;
    uip_cancel_all(u);
    preset_env_free(u->env);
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

int uip_fds(ui_presets *u, int *fds, int max) {
    if (u->r && max > 0) { fds[0] = runner_fd(u->r); return 1; }
    return 0;
}

static void message(ui_presets *u, ui_screen back, const char *text) {
    snprintf(u->msg, sizeof u->msg, "%s", text);
    u->msg_back = back;
    u->screen = UI_MESSAGE;
}

void uip_show_message(ui_presets *u, const char *text) { message(u, UI_LIST, text); }

/* ---- building the command ---- */

/* 1 if the expanded command references this "NAME=value" variable. */
static int env_used(const ui_presets *u, const char *kv) {
    char ref[40];
    snprintf(ref, sizeof ref, "{%.*s}", (int)(strchr(kv, '=') - kv), kv);
    return strstr(u->cmd, ref) != NULL;
}

static void to_confirm(ui_presets *u) {
    preset *p = &u->p[u->cur];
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

static int list_target_files(ui_presets *u, char names[][256], int max) {
    char d[600];
    snprintf(d, sizeof d, "%s/targets", u->cfg->app_dir);
    DIR *dir = opendir(d);
    if (!dir) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) && n < max) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".txt")) continue;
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
    int nf = list_target_files(u, files, 64), skipped = 0;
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
    if (skipped) snprintf(u->pick_note, sizeof u->pick_note, "%d target file(s) skipped: invalid lines", skipped);
    if (!u->npick) {
        message(u, UI_LIST, "No targets yet. Run \"Find hosts on this network\" or add a list in FieldKit/targets/.");
        return;
    }
    u->screen = UI_PICK_TARGET;
}

static void start_pick_list(ui_presets *u) {
    u->npick = 0; u->pick_sel = 0; u->pick_top = 0; u->pick_note[0] = 0;
    static char files[PICK_MAX][256];
    int nf = list_target_files(u, files, PICK_MAX);
    for (int i = 0; i < nf; i++) add_pick(u, files[i], files[i]);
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
}

int uip_tick(ui_presets *u) {
    int before_n = u->out_n, before_screen = u->screen, before_head = u->out_head;
    if (u->r) {
        if (runner_pump(u->r, out_line, u)) {
            double secs;
            u->exit_code = runner_finish(u->r, &secs);
            u->r = NULL;
            fclose(u->log); u->log = NULL;
            if (u->p[u->cur].save_hosts && !u->cancelled && u->exit_code == 0 && u->subnet[0]) save_hosts(u);
            u->screen = UI_DONE;
        }
    }
    int ntp = timesrc_ntp_poll();
    if (ntp >= 0 && !u->ntp_reported) {
        u->ntp_reported = 1;
        if (u->screen == UI_MESSAGE && strstr(u->msg, "Syncing"))
            message(u, UI_LIST, ntp == 0 ? "Clock synced over NTP." : "NTP sync failed. Check Wi-Fi, or use \"Set clock\".");
    }
    return u->out_n != before_n || u->out_head != before_head || (int)u->screen != before_screen;
}

/* ---- buttons ---- */

static int list_len(ui_presets *u) { return u->np + SYS_COUNT; }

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
    } else if (which == SYS_NTP) {
        if (timesrc_kind() == TS_SYSTEM) { message(u, UI_LIST, "The Mac build uses the system clock."); return; }
        if (timesrc_ntp_start(busybox, u->cfg->ntp_server, 15)) { message(u, UI_LIST, "A clock sync is already running."); return; }
        u->ntp_reported = 0;
        message(u, UI_LIST, "Syncing clock over NTP...");
    } else {
        time_t now = time(NULL);
        localtime_r(&now, &u->tm_edit);
        u->tfield = 0;
        u->screen = UI_SET_TIME;
    }
}

static void move(int *sel, int *top, int n, int d, int visible) {
    if (n <= 0) return;
    *sel = (*sel + d + n) % n;
    if (*sel < *top) *top = *sel;
    if (*sel >= *top + visible) *top = *sel - visible + 1;
}

#define LIST_VISIBLE 18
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
        if (b == FK_BTN_UP) move(&u->sel, &u->top, list_len(u), -1, LIST_VISIBLE);
        else if (b == FK_BTN_DOWN) move(&u->sel, &u->top, list_len(u), 1, LIST_VISIBLE);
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
        else if (b == FK_BTN_UP) u->out_scroll++;
        else if (b == FK_BTN_DOWN) u->out_scroll--;
        else if (b == FK_BTN_L1) u->out_scroll += OUT_VISIBLE;
        else if (b == FK_BTN_R1) u->out_scroll -= OUT_VISIBLE;
        if (u->out_scroll > maxs) u->out_scroll = maxs;
        if (u->out_scroll < 0) u->out_scroll = 0;
        break;
    }
    case UI_SET_TIME: set_time_button(u, b); break;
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

static void draw_list(ui_presets *u, fk_canvas *c, int y0) {
    draw_net_line(u, c, y0 + 4);
    int y = y0 + 28, n = list_len(u);
    for (int i = u->top; i < n && i < u->top + LIST_VISIBLE; i++) {
        char label[160];
        if (i < u->np) snprintf(label, sizeof label, "%s", u->p[i].name);
        else if (i - u->np == SYS_SSH)
            snprintf(label, sizeof label, "SSH: %s (port %d)", sshd_running() ? "on" : "off", u->cfg->ssh_port);
        else if (i - u->np == SYS_NTP) snprintf(label, sizeof label, "Sync clock (NTP)%s", timesrc_ntp_running() ? " - running" : "");
        else snprintf(label, sizeof label, "Set clock");
        int sel = i == u->sel;
        uint32_t bg = sel ? FK_ACCENT : BG, fg = sel ? 0x0B0F12 : (i < u->np ? FK_FG : FK_DIM);
        gfx_fill(c, 4, y, c->w - 8, FK_CELL_H + 4, bg);
        gfx_text(c, 12, y + 2, label, fg, bg);
        if (i == u->np - 1 && i + 1 < u->top + LIST_VISIBLE) { y += 6; gfx_fill(c, 12, y + FK_CELL_H + 4, c->w - 24, 1, 0x2A333C); }
        y += FK_CELL_H + 6;
    }
    if (u->sel < u->np && u->p[u->sel].desc[0])
        wrap_text(c, 8, c->h - 3 * FK_CELL_H - 6, 78, u->p[u->sel].desc, FK_FG, 2);
    char tl[120];
    timesrc_label(tl, sizeof tl);
    char h[200];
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
    if (u->screen == UI_RUNNING) snprintf(title, sizeof title, "%s - running...", p->name);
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
    else {
        char h[300];
        const char *base = strrchr(u->log_path, '/');
        snprintf(h, sizeof h, "A/B back   log: %s", base ? base + 1 : u->log_path);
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

void uip_draw(ui_presets *u, fk_canvas *c, int y0) {
    gfx_fill(c, 0, y0, c->w, c->h - y0, BG);
    refresh_net(u, 0);
    switch (u->screen) {
    case UI_LIST: draw_list(u, c, y0); break;
    case UI_PICK_LIST: case UI_PICK_TARGET: draw_pick(u, c, y0); break;
    case UI_CONFIRM: draw_confirm(u, c, y0); break;
    case UI_RUNNING: case UI_DONE: draw_output(u, c, y0); break;
    case UI_SET_TIME: draw_set_time(u, c, y0); break;
    case UI_MESSAGE:
        wrap_text(c, 24, y0 + 60, 72, u->msg, FK_FG, 10);
        hint(c, "A/B ok");
        break;
    }
}
