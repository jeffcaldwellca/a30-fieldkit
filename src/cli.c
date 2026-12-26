#include "cli.h"
#include "netinfo.h"
#include "presets.h"
#include "scope.h"
#include "sshd.h"
#include "timesrc.h"
#include "tor.h"
#include "ui_presets.h"
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MAX_P 32
static preset P[MAX_P];

/* Writes s without anything a terminal would act on. Output from scanned hosts
 * (banners, HTTP headers) reaches the SSH client's terminal through here. The
 * runner already drops ESC sequences and C0 controls; this also drops DEL and C1
 * controls (U+0080-U+009F: some terminals treat U+009B as ESC [), keeps tabs and
 * valid UTF-8, and turns stray bytes into '?'. */
static void put_safe(FILE *f, const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned char c = *p;
        if (c < 0x80) {
            if ((c >= 0x20 && c != 0x7F) || c == '\t') fputc(c, f);
            p++;
            continue;
        }
        int len = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        int ok = len > 0;
        for (int i = 1; ok && i < len; i++) ok = (p[i] & 0xC0) == 0x80;
        if (!ok) { fputc('?', f); p++; continue; }
        if (!(c == 0xC2 && p[1] <= 0x9F)) fwrite(p, 1, (size_t)len, f);   /* C1 */
        p += len;
    }
}

static int load(const fk_config *cfg) {
    char path[700], err[256];
    snprintf(path, sizeof path, "%s/presets.conf", cfg->app_dir);
    int np = presets_load(path, P, MAX_P, err, sizeof err);
    if (np < 0) fprintf(stderr, "fieldkit: presets.conf: %s\n", err);
    return np;
}

static const char *target_kind(preset_target t) {
    switch (t) {
    case PT_SUBNET: return "this network";
    case PT_LIST: return "target list";
    case PT_SINGLE: return "one target";
    default: return "-";
    }
}

static void print_list(FILE *f, int np) {
    fprintf(f, "%-14s %-13s %s\n", "ID", "TARGET", "NAME");
    for (int i = 0; i < np; i++) fprintf(f, "%-14s %-13s %s\n", P[i].id, target_kind(P[i].target), P[i].name);
}

int cli_list(const fk_config *cfg) {
    int np = load(cfg);
    if (np < 0) return 1;
    print_list(stdout, np);
    printf("\nRun one with: fieldkit --run ID [--target VALUE]\n");
    return 0;
}

static void print_choices(ui_presets *u) {
    for (int i = 0; i < uip_pick_count(u); i++) {
        const char *v = uip_pick_value(u, i), *l = uip_pick_item(u, i);
        fputs("  ", stderr);
        put_safe(stderr, v);
        if (strcmp(v, l)) { fputs("  (", stderr); put_safe(stderr, l); fputc(')', stderr); }
        fputc('\n', stderr);
    }
}

static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

static void print_line(void *user, const char *line) {
    (void)user;
    put_safe(stdout, line);
    fputc('\n', stdout);
    fflush(stdout);
}

static void err_msg(const char *m) {
    fputs("fieldkit: ", stderr);
    put_safe(stderr, m);
    fputc('\n', stderr);
}

/* Takes the preset from "chosen" to finished; returns the exit code. */
static int drive(ui_presets *u, const preset *p, const char *target, int yes) {
    ui_screen s = uip_screen(u);
    if (s == UI_MESSAGE) { err_msg(uip_message(u)); return 1; }
    if (s == UI_PICK_LIST || s == UI_PICK_TARGET) {
        const char *what = s == UI_PICK_LIST ? "target list" : "target";
        if (!target || !*target) {
            fprintf(stderr, "%s needs a %s. Choose one with --target:\n", p->name, what);
            print_choices(u);
            return 2;
        }
        int bad = uip_pick_by_value(u, target);
        if (bad && s == UI_PICK_LIST) {   /* "lab" for lab.txt */
            char t[300];
            snprintf(t, sizeof t, "%s.txt", target);
            bad = uip_pick_by_value(u, t);
        }
        if (bad) {
            fputs("fieldkit: \"", stderr);
            put_safe(stderr, target);
            fprintf(stderr, "\" isn't a %s %s can use. The choices are:\n", what, p->name);
            print_choices(u);
            return 2;
        }
        if (uip_screen(u) == UI_MESSAGE) { err_msg(uip_message(u)); return 1; }
    } else if (target) {
        fprintf(stderr, "fieldkit: %s takes no --target%s.\n", p->name,
                p->target == PT_SUBNET ? " (it scans the network you're connected to)" : "");
        return 2;
    }

    const char *cmd = uip_confirm_command(u);
    printf("%s\n  command: %s\n", p->name, cmd);
    if (uip_targets_desc(u)[0]) { printf("  targets: "); put_safe(stdout, uip_targets_desc(u)); putchar('\n'); }
    static const char *vars[] = {"FK_TARGET", "FK_SUBNET", "FK_TARGETS_FILE", "FK_HOSTS_OUT", "FK_IFACE"};
    for (size_t i = 0; i < sizeof vars / sizeof *vars; i++) {
        char ref[40];
        snprintf(ref, sizeof ref, "{%s}", vars[i]);
        const char *v = uip_confirm_value(u, vars[i]);
        if (v && strstr(cmd, ref)) { printf("  %s=", vars[i]); put_safe(stdout, v); putchar('\n'); }
    }
    if (timesrc_kind() == TS_UNSYNCED) printf("  note: the clock was never synced, so log times may be wrong\n");
    if (!yes) {
        if (!isatty(0)) {
            fprintf(stderr, "fieldkit: not asking without a terminal; add --yes to run it.\n");
            return 2;
        }
        printf("Run it? [y/N] ");
        fflush(stdout);
        char ans[16];
        if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { printf("Not run.\n"); return 1; }
    }

    /* Ctrl-C, a dropped SSH connection or kill: cancel the check, so the log gets its footer. */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    uip_run(u);
    if (uip_screen(u) == UI_MESSAGE) { err_msg(uip_message(u)); return 1; }
    while (uip_screen(u) == UI_RUNNING) {
        if (g_stop) { g_stop = 0; uip_cancel(u); }
        int fd;
        if (uip_fds(u, &fd, 1)) {
            struct pollfd pf = {fd, POLLIN, 0};
            poll(&pf, 1, 200);
        } else {
            usleep(20000);
        }
        uip_tick(u);
    }
    int cancelled = uip_cancelled(u), code = uip_exit_code(u);
    if (cancelled) printf("--- cancelled. Log: %s\n", uip_last_log(u));
    else printf("--- exit %d. Log: %s\n", code, uip_last_log(u));
    return cancelled ? 130 : code;
}

static void init_clock(const fk_config *cfg) {
    timesrc_init(cfg->is_device);
    if (cfg->is_device) timesrc_load_shared();   /* the app's NTP or manual sync */
}

int cli_run(fk_config *cfg, const char *id, const char *target, int yes) {
    int np = load(cfg);
    if (np < 0) return 1;
    int idx = -1;
    for (int i = 0; i < np; i++) if (!strcmp(P[i].id, id)) idx = i;
    if (idx < 0) {
        fprintf(stderr, "fieldkit: no preset \"%s\". These are in presets.conf:\n", id);
        print_list(stderr, np);
        return 2;
    }
    init_clock(cfg);
    ui_presets *u = uip_new(cfg, P, np);
    uip_set_output(u, print_line, NULL);
    uip_choose(u, idx);
    int rc = drive(u, &P[idx], target, yes);
    uip_free(u);
    return rc;
}

int cli_save_found(fk_config *cfg) {
    int np = load(cfg);
    ui_presets *u = uip_new(cfg, P, np < 0 ? 0 : np);
    int rc = uip_save_found(u);
    if (rc) err_msg(uip_message(u));
    else { put_safe(stdout, uip_message(u)); putchar('\n'); }
    uip_free(u);
    return rc ? 1 : 0;
}

int cli_status(const fk_config *cfg) {
    if (sshd_running()) {
        char ips[8][48];
        int nip = 0, n = sshd_connections(ips, 8, &nip), tor_on = tor_running();
        printf("SSH: on, port %d, %d connected", cfg->ssh_port, n);
        for (int i = 0; i < nip; i++) {
            char who[48];
            tor_client_label(ips[i], tor_on, who, sizeof who);
            printf("%s%s", i ? ", " : " (", who);
        }
        printf("%s\n", nip ? ")" : "");
        netinfo ni;
        char ip[20] = "<device ip>";
        if (netinfo_read(cfg->iface, &ni) == 0 && ni.ip) ip_str(ni.ip, ip, sizeof ip);
        printf("  connect with: ssh -p %d root@%s\n", cfg->ssh_port, ip);
    } else {
        char note[300];
        printf("SSH: off\n");
        if (sshd_idle_stop_note(note, sizeof note) == 0) { printf("  "); put_safe(stdout, note); putchar('\n'); }
    }
    printf("  after leaving Field Kit: %s\n", cfg->ssh_keep_running ? "stays on" : "stops");
    if (cfg->ssh_stop_after_idle > 0)
        printf("  turns itself off after %d min with nobody connected\n", cfg->ssh_stop_after_idle);
    else
        printf("  never turns itself off ([ssh] stop_after_idle = 0)\n");
    tor_state st;
    tor_state_read(cfg, &st);
    if (!st.running) printf(st.wanted ? "Remote (Tor): restarting (Tor stopped; retrying)\n" : "Remote (Tor): off\n");
    else if (!st.ready) {
        printf("Remote (Tor): connecting %d%% (", st.pct);
        put_safe(stdout, st.step[0] ? st.step : "starting");
        printf(")\n");
        if (st.pct < 100 && st.elapsed_s >= 180)
            printf("  still trying after %ld min: Tor may be blocked on this network\n", st.elapsed_s / 60);
    } else {
        printf("Remote (Tor): on\n  address: %s\n", st.onion);
        printf("  connect with: ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %%h %%p' -p %d root@%s\n",
               cfg->ssh_port, st.onion);
    }
    if ((st.running || st.wanted) && !st.ready && (st.clock_skew || timesrc_kind() == TS_UNSYNCED))
        printf("  clock may be wrong: Tor needs the right time. Use Set clock or Sync clock (NTP) in Presets\n");
    if (st.note[0]) { printf("  "); put_safe(stdout, st.note); putchar('\n'); }
    return 0;
}
