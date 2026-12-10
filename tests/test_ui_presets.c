#include "t.h"
#include "../src/ui_presets.h"
#include "../src/timesrc.h"
#include "../src/transcript.h"
#include "../src/gfx.h"
#include "../src/tor.h"
#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>

static char dir[256];
static fk_config cfg;
static preset P[8];
static int NP;

static void put(const char *rel, const char *text) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    char d[512]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkdirs(d);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f);
}

static ui_presets *setup(const char *presets_text) {
    snprintf(dir, sizeof dir, "/tmp/fk_ui_XXXXXX");
    mkdtemp(dir);
    put("presets.conf", presets_text);
    config_defaults(&cfg, 0);
    snprintf(cfg.app_dir, sizeof cfg.app_dir, "%s", dir);
    char err[200], path[512];
    snprintf(path, sizeof path, "%s/presets.conf", dir);
    NP = presets_load(path, P, 8, err, sizeof err);
    timesrc_init(0);
    return uip_new(&cfg, P, NP);
}

static void teardown(ui_presets *u) {
    uip_free(u);
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir); system(cmd);
}

static int count_logs(void) {
    char p[512]; snprintf(p, sizeof p, "%s/logs", dir);
    DIR *d = opendir(p); if (!d) return 0;
    int n = 0; struct dirent *e;
    while ((e = readdir(d))) if (strstr(e->d_name, ".log")) n++;
    closedir(d);
    return n;
}

static long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }

TEST(ui_none_preset_runs_and_logs) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo uitest\n");
    T_EQ_INT(uip_screen(u), UI_LIST);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    T_EQ_STR(uip_confirm_command(u), "echo uitest");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_RUNNING);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_screen(u), UI_DONE);
    char *log = read_file(uip_last_log(u), NULL);
    T_CONTAINS(log, "# FieldKit preset\n");
    T_CONTAINS(log, "preset: hello\n");
    T_CONTAINS(log, "command: echo uitest\n");
    T_CONTAINS(log, "uitest\n--- exit 0 (");
    free(log);
    teardown(u);
}

TEST(ui_bad_target_file_refuses) {
    ui_presets *u = setup("[preset ports]\nname = Ports\ntarget = target-list\ncmd = echo {targets_file}\n");
    put("targets/bad.txt", "10.0.0.1\nnot a host!\n");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_PICK_LIST);
    T_EQ_INT(uip_pick_count(u), 1);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "bad.txt: line 2");
    T_EQ_INT(count_logs(), 0);
    teardown(u);
}

TEST(ui_target_list_runs_with_file) {
    ui_presets *u = setup("[preset ports]\nname = Ports\ntarget = target-list\ncmd = cat {targets_file}\n");
    put("targets/lab.txt", "10.0.0.1\n");
    uip_button(u, FK_BTN_A);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    T_EQ_STR(uip_confirm_command(u), "cat \"${FK_TARGETS_FILE}\"");
    T_CONTAINS(uip_confirm_value(u, "FK_TARGETS_FILE"), "/targets/lab.txt");
    teardown(u);
}

TEST(ui_subnet_too_large_message) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\ncmd = echo {subnet}\n");
    netinfo ni = {"en0", 0x0A000005, 16, "10.0.0.1", "-"};
    uip_set_netinfo_for_test(u, &ni);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "larger than /22");
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_subnet_not_connected) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\ncmd = echo {subnet}\n");
    netinfo ni = {"en0", 0, 0, "-", "-"};
    uip_set_netinfo_for_test(u, &ni);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "Not connected");
    teardown(u);
}

TEST(ui_back_returns) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_single_target_sources) {
    ui_presets *u = setup("[preset dns]\nname = DNS\ntarget = single-target\ncmd = echo {target}\n");
    put("targets/lab.txt", "10.0.0.7\nprinter.lan\n10.0.0.0/24\n10.0.0.9/32\n");
    put("state/hosts-192.168.1.0_24.txt", "192.168.1.50\n");
    netinfo ni = {"en0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_PICK_TARGET);
    T_EQ_INT(uip_pick_count(u), 5);
    T_EQ_STR(uip_pick_item(u, 0), "10.0.0.7");
    T_EQ_STR(uip_pick_item(u, 1), "printer.lan");
    T_EQ_STR(uip_pick_item(u, 2), "10.0.0.9/32");
    T_EQ_STR(uip_pick_item(u, 3), "gateway 192.168.1.1");
    T_EQ_STR(uip_pick_item(u, 4), "192.168.1.50");
    uip_button(u, FK_BTN_DOWN); uip_button(u, FK_BTN_DOWN); uip_button(u, FK_BTN_DOWN);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    T_EQ_STR(uip_confirm_command(u), "echo \"${FK_TARGET}\"");
    T_EQ_STR(uip_confirm_value(u, "FK_TARGET"), "192.168.1.1");
    teardown(u);
}

TEST(ui_running_cancel) {
    ui_presets *u = setup("[preset slow]\nname = Slow\ntarget = none\ncmd = sleep 30\n");
    uip_button(u, FK_BTN_A);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_RUNNING);
    uip_button(u, FK_BTN_B);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_screen(u), UI_DONE);
    char *log = read_file(uip_last_log(u), NULL);
    T_CONTAINS(log, "--- cancelled (");
    free(log);
    teardown(u);
}

TEST(timesrc_label_unsynced) {
    timesrc_init(1);
    char l[96];
    timesrc_label(l, sizeof l);
    T_EQ_STR(l, "unsynced \xe2\x80\x94 device clock not verified");
    timesrc_init(0);
    timesrc_label(l, sizeof l);
    T_EQ_STR(l, "system");
}

TEST(timesrc_context_iso) {
    timesrc_init(0);
    log_context c;
    netinfo ni = {"wlan0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    log_context_fill(&c, &ni, "wlan0");
    const char *s = c.time_iso;
    T_EQ_INT(strlen(s), 24);
    const char *pat = "dddd-dd-ddTdd:dd:dd+dddd";
    for (int i = 0; i < 24; i++) {
        if (pat[i] == 'd') T_ASSERT(isdigit((unsigned char)s[i]));
        else if (pat[i] == '+') T_ASSERT(s[i] == '+' || s[i] == '-');
        else T_ASSERT(s[i] == pat[i]);
    }
    T_EQ_STR(c.ip_cidr, "192.168.1.23/24");
    T_EQ_STR(c.ssid, "Lab");
    T_EQ_STR(c.time_source, "system");
}

static char *state_file(void) {
    char p[512]; snprintf(p, sizeof p, "%s/state/hosts-192.168.1.0_24.txt", dir);
    return read_file(p, NULL);
}

static void run_to_done(ui_presets *u) {
    uip_button(u, FK_BTN_A); uip_button(u, FK_BTN_A);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
}

TEST(ui_findhosts_failed_run_does_not_reuse_stale_results) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\nsave_hosts = yes\ncmd = exit 127\n");
    put("state/last-findhosts.gnmap", "Host: 10.50.0.7 ()\tStatus: Up\n");   /* from another network */
    netinfo ni = {"en0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    run_to_done(u);
    T_EQ_INT(uip_screen(u), UI_DONE);
    char *st = state_file();
    T_ASSERT(st == NULL || strstr(st, "10.50.0.7") == NULL);
    free(st);
    teardown(u);
}

TEST(ui_findhosts_keeps_only_in_subnet_ips) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\nsave_hosts = yes\n"
                          "cmd = printf 'Host: 192.168.1.5 ()\\tStatus: Up\\nHost: 10.9.9.9 ()\\tStatus: Up\\nHost: -oX ()\\tStatus: Up\\n' > {hosts_out}\n");
    netinfo ni = {"en0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    run_to_done(u);
    char *st = state_file();
    T_ASSERT(st != NULL);
    T_EQ_STR(st, "192.168.1.5\n");
    free(st);
    teardown(u);
}

TEST(timesrc_state_shared_with_ssh_shells) {
    char d[64]; strcpy(d, "/tmp/fk_ts_XXXXXX"); mkdtemp(d);
    char p[128]; snprintf(p, sizeof p, "%s/time-source", d);
    timesrc_init(1);
    timesrc_force_for_test(TS_NTP, "pool.ntp.org");
    T_EQ_INT(timesrc_save(p), 0);
    timesrc_init(1);                       /* a fresh process (log-shell) starts unsynced */
    timesrc_load(p);
    char l[96]; timesrc_label(l, sizeof l);
    T_EQ_STR(l, "ntp pool.ntp.org");
    chmod(p, 0666);                        /* writable by others: not trusted */
    timesrc_init(1);
    timesrc_load(p);
    timesrc_label(l, sizeof l);
    T_EQ_STR(l, "unsynced \xe2\x80\x94 device clock not verified");
    char c[128]; snprintf(c, sizeof c, "rm -rf '%s'", d); system(c);
    timesrc_init(0);
}

TEST(ui_confirm_shows_full_long_command) {
    char *conf = malloc(4000);
    strcpy(conf, "[preset long]\nname = Long\ntarget = none\ncmd = echo ");
    size_t l = strlen(conf);
    memset(conf + l, 'z', 1800); conf[l + 1800] = 0;
    strcat(conf, "\n");
    ui_presets *u = setup(conf);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    T_EQ_INT(strlen(uip_confirm_command(u)), 1805);
    fk_canvas *c = gfx_canvas_new(FK_W, FK_H);
    uip_draw(u, c, 16);                      /* long command renders without overflow */
    uip_button(u, FK_BTN_DOWN);              /* and scrolls */
    uip_draw(u, c, 16);
    gfx_canvas_free(c);
    free(conf);
    teardown(u);
}

TEST(ui_values_reach_command_and_log) {
    ui_presets *u = setup("[preset dns]\nname = DNS\ntarget = single-target\ncmd = echo GOT:{target}\n");
    put("targets/lab.txt", "printer.lan\n");
    netinfo ni = {"en0", 0, 0, "-", "-"};
    uip_set_netinfo_for_test(u, &ni);
    uip_button(u, FK_BTN_A);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    uip_button(u, FK_BTN_A);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    char *log = read_file(uip_last_log(u), NULL);
    T_CONTAINS(log, "FK_TARGET: printer.lan\n");
    T_CONTAINS(log, "GOT:printer.lan\n");
    free(log);
    teardown(u);
}

TEST(ui_saved_hosts_are_validated) {
    ui_presets *u = setup("[preset dns]\nname = DNS\ntarget = single-target\ncmd = echo {target}\n");
    put("state/hosts-192.168.1.0_24.txt", "192.168.1.50\n-oX\n$(reboot)\n");
    netinfo ni = {"en0", 0xC0A80117, 24, "-", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_pick_count(u), 1);
    T_EQ_STR(uip_pick_item(u, 0), "192.168.1.50");
    teardown(u);
}

static int item_index(ui_presets *u, const char *label) {
    for (int i = 0; i < 40; i++) {
        const char *l = uip_list_label(u, i);
        if (!l) return -1;
        if (strstr(l, label)) return i;
    }
    return -1;
}

static void select_item(ui_presets *u, const char *label) {
    int i = item_index(u, label);
    for (int k = 0; k < i; k++) uip_button(u, FK_BTN_DOWN);
    uip_button(u, FK_BTN_A);
}

TEST(ui_screen_off_item) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    T_ASSERT(item_index(u, "Screen off") > 0);
    T_EQ_INT(uip_take_screen_off(u), 0);
    select_item(u, "Screen off");
    T_EQ_INT(uip_take_screen_off(u), 1);
    T_EQ_INT(uip_take_screen_off(u), 0);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_logs_listed_newest_first) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    put("logs/20261201-090000-dns.log", "# FieldKit preset\nold\n");
    put("logs/20261203-120000-findhosts.log", "# FieldKit preset\nnewest\n");
    put("logs/sessions/20261202-100000-device.log", "# FieldKit session\nmiddle\n");
    put("logs/fieldkit-stderr.log", "noise\n");
    select_item(u, "View logs");
    T_EQ_INT(uip_screen(u), UI_LOGS);
    T_EQ_INT(uip_pick_count(u), 3);
    T_CONTAINS(uip_pick_item(u, 0), "findhosts");
    T_CONTAINS(uip_pick_item(u, 1), "device");
    T_CONTAINS(uip_pick_item(u, 2), "dns");
    teardown(u);
}

TEST(ui_log_viewer_shows_and_scrolls) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    char body[4000] = "# FieldKit preset\n";
    for (int i = 1; i <= 100; i++) { char l[32]; snprintf(l, sizeof l, "line %d\twith tab\n", i); strcat(body, l); }
    put("logs/20261203-120000-x.log", body);
    select_item(u, "View logs");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_LOG_VIEW);
    T_EQ_INT(uip_view_lines(u), 101);
    T_EQ_STR(uip_view_line(u, 0), "# FieldKit preset");
    T_EQ_STR(uip_view_line(u, 1), "line 1  with tab");
    T_EQ_INT(uip_view_top(u), 0);
    uip_button(u, FK_BTN_DOWN);
    T_EQ_INT(uip_view_top(u), 1);
    uip_button(u, FK_BTN_R1);
    T_ASSERT(uip_view_top(u) > 10);
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LOGS);
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_save_found_hosts_as_target_list) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\nsave_hosts = yes\n"
                          "cmd = printf 'Host: 192.168.1.5 ()\\tStatus: Up\\nHost: 192.168.1.9 ()\\tStatus: Up\\n' > {hosts_out}\n");
    netinfo ni = {"en0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    run_to_done(u);
    T_EQ_INT(uip_screen(u), UI_DONE);
    uip_button(u, FK_BTN_Y);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "found-192.168.1.0_24.txt");
    char p[512]; snprintf(p, sizeof p, "%s/targets/found-192.168.1.0_24.txt", dir);
    char *t = read_file(p, NULL);
    T_ASSERT(t != NULL);
    T_CONTAINS(t, "192.168.1.5\n192.168.1.9\n");
    free(t);
    teardown(u);
}

TEST(ui_last_result_badge) {
    ui_presets *u = setup("[preset ok]\nname = Ok\ntarget = none\ncmd = true\n[preset bad]\nname = Bad\ntarget = none\ncmd = exit 3\n");
    T_ASSERT(uip_last_result(u, 0) == NULL);
    run_to_done(u);
    uip_button(u, FK_BTN_B);
    T_EQ_STR(uip_last_result(u, 0), "exit 0");
    teardown(u);
}

TEST(ui_help_screen) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    select_item(u, "Help");
    T_EQ_INT(uip_screen(u), UI_HELP);
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_rerun_from_results) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo again\n");
    run_to_done(u);
    char first[512]; snprintf(first, sizeof first, "%s", uip_last_log(u));
    uip_button(u, FK_BTN_X);
    T_EQ_INT(uip_screen(u), UI_RUNNING);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_screen(u), UI_DONE);
    T_ASSERT(strcmp(first, uip_last_log(u)) != 0);    /* a new log */
    teardown(u);
}

TEST(ui_background_status_for_status_bar) {
    ui_presets *u = setup("[preset ok]\nname = Ok\ntarget = none\ncmd = sleep 0.3\n[preset bad]\nname = Bad\ntarget = none\ncmd = exit 2\n");
    T_EQ_INT(uip_status(u), UIP_IDLE);
    uip_button(u, FK_BTN_A); uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_status(u), UIP_RUNNING);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_status(u), UIP_DONE_OK);
    uip_seen(u);
    T_EQ_INT(uip_status(u), UIP_IDLE);
    uip_button(u, FK_BTN_B); uip_button(u, FK_BTN_DOWN);
    uip_button(u, FK_BTN_A); uip_button(u, FK_BTN_A);
    end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_status(u), UIP_DONE_FAIL);
    teardown(u);
}

static void put_big(const char *rel, int lines, const char *fmt) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    char d[512]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkdirs(d);
    FILE *f = fopen(p, "w");
    for (int i = 1; i <= lines; i++) fprintf(f, fmt, i);
    fclose(f);
}

TEST(ui_log_viewer_caps_line_count) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    put_big("logs/20261203-120000-many.log", 300000, "%d\n");
    select_item(u, "View logs");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_LOG_VIEW);
    T_ASSERT(uip_view_lines(u) <= 100000);
    T_EQ_STR(uip_view_line(u, uip_view_lines(u) - 1), "300000");   /* the end is kept */
    teardown(u);
}

TEST(ui_log_viewer_reads_only_the_tail) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    put_big("logs/20261203-120000-big.log", 400000, "line %08d padding-padding\n");   /* ~10.8 MB */
    select_item(u, "View logs");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_LOG_VIEW);
    T_ASSERT(strcmp(uip_view_line(u, 0), "line 00000001 padding-padding") != 0);
    T_EQ_STR(uip_view_line(u, uip_view_lines(u) - 1), "line 00400000 padding-padding");
    teardown(u);
}

TEST(ui_unsafe_target_file_names_are_skipped) {
    ui_presets *u = setup("[preset ports]\nname = Ports\ntarget = target-list\ncmd = sh -c \"wc -l {targets_file}\"\n");
    put("targets/$(echo PWNED >&2; echo x).txt", "10.0.0.1\n");
    put("targets/my list.txt", "10.0.0.2\n");
    put("targets/lab-1_ok.txt", "10.0.0.3\n");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_PICK_LIST);
    T_EQ_INT(uip_pick_count(u), 1);
    T_EQ_STR(uip_pick_item(u, 0), "lab-1_ok.txt");
    teardown(u);
}

TEST(ui_preset_stdin_is_not_the_terminal) {
    ui_presets *u = setup("[preset r]\nname = Reader\ntarget = none\ncmd = read x; echo got:$x\n");
    run_to_done(u);
    T_EQ_INT(uip_screen(u), UI_DONE);
    char *log = read_file(uip_last_log(u), NULL);
    T_CONTAINS(log, "got:\n");
    free(log);
    teardown(u);
}

TEST(ui_newest_logs_listed_when_many) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    for (int i = 0; i < 300; i++) {
        char n[96]; snprintf(n, sizeof n, "logs/20261201-%06d-x.log", i);
        put(n, "# FieldKit preset\n");
    }
    put("logs/sessions/20261205-000000-device.log", "# FieldKit session\n");
    select_item(u, "View logs");
    T_EQ_INT(uip_screen(u), UI_LOGS);
    T_CONTAINS(uip_pick_item(u, 0), "2026-12-05");       /* newest first, sessions included */
    T_CONTAINS(uip_pick_item(u, 1), "00:02:99");          /* 000299 = the newest preset log */
    teardown(u);
}

TEST(ui_rerun_refuses_when_network_changed) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\ncmd = echo {subnet}\n");
    netinfo a = {"en0", 0x0A000005, 24, "10.0.0.1", "Client"};
    uip_set_netinfo_for_test(u, &a);
    run_to_done(u);
    T_EQ_INT(uip_screen(u), UI_DONE);
    netinfo b = {"en0", 0xC0A80105, 24, "192.168.1.1", "Other"};
    uip_set_netinfo_for_test(u, &b);
    uip_button(u, FK_BTN_X);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "network changed");
    teardown(u);
}

TEST(ui_spinner_redraws_while_silent) {
    ui_presets *u = setup("[preset s]\nname = Slow\ntarget = none\ncmd = sleep 1\n");
    uip_button(u, FK_BTN_A); uip_button(u, FK_BTN_A);
    int redraws = 0;
    long end = now_ms() + 700;
    while (now_ms() < end) { redraws += uip_tick(u); usleep(20000); }
    uip_cancel_all(u);
    T_ASSERT(redraws >= 2);
    teardown(u);
}

TEST(ui_closed_output_is_not_polled) {
    ui_presets *u = setup("[preset s]\nname = Quiet\ntarget = none\ncmd = exec >/dev/null 2>&1; sleep 1\n");
    uip_button(u, FK_BTN_A); uip_button(u, FK_BTN_A);
    int fds[2];
    long end = now_ms() + 500;
    while (now_ms() < end) { uip_tick(u); usleep(20000); }
    T_EQ_INT(uip_screen(u), UI_RUNNING);
    T_EQ_INT(uip_fds(u, fds, 2), 0);          /* EOF seen: nothing left to poll */
    uip_cancel_all(u);
    teardown(u);
}

TEST(ui_log_viewer_ignores_fifo) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    char p[512]; snprintf(p, sizeof p, "%s/logs", dir); mkdirs(p);
    snprintf(p, sizeof p, "%s/logs/20261203-120000-fifo.log", dir);
    mkfifo(p, 0644);
    select_item(u, "View logs");
    long t0 = now_ms();
    alarm(5);
    uip_button(u, FK_BTN_A);
    alarm(0);
    T_ASSERT(now_ms() - t0 < 1000);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    teardown(u);
}

TEST(ui_save_found_hosts_does_not_overwrite) {
    ui_presets *u = setup("[preset fh]\nname = Find\ntarget = current-subnet\nsave_hosts = yes\n"
                          "cmd = printf 'Host: 192.168.1.5 ()\\tStatus: Up\\n' > {hosts_out}\n");
    netinfo ni = {"en0", 0xC0A80117, 24, "192.168.1.1", "Lab"};
    uip_set_netinfo_for_test(u, &ni);
    put("targets/found-192.168.1.0_24.txt", "# my edits\n192.168.1.77\n");
    run_to_done(u);
    uip_button(u, FK_BTN_Y);
    T_CONTAINS(uip_message(u), "found-192.168.1.0_24-2.txt");
    char p[512]; snprintf(p, sizeof p, "%s/targets/found-192.168.1.0_24.txt", dir);
    char *t = read_file(p, NULL);
    T_EQ_STR(t, "# my edits\n192.168.1.77\n");
    free(t);
    teardown(u);
}

TEST(ui_ssh_after_exit_toggles_and_saves) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    put("fieldkit.conf", "[ssh]\n# comment kept\nport = 1337\nkeep_running = no\n");
    int i = item_index(u, "SSH after exit");
    T_ASSERT(i >= 0);
    T_CONTAINS(uip_list_label(u, i), "stops");
    T_ASSERT(item_index(u, "SSH:") < i);   /* right under the SSH on/off item */
    select_item(u, "SSH after exit");
    T_EQ_INT(uip_screen(u), UI_LIST);
    T_EQ_INT(cfg.ssh_keep_running, 1);
    T_CONTAINS(uip_list_label(u, i), "stays on");
    char p[512]; snprintf(p, sizeof p, "%s/fieldkit.conf", dir);
    char *t = read_file(p, NULL);
    T_EQ_STR(t, "[ssh]\n# comment kept\nport = 1337\nkeep_running = yes\n");
    free(t);
    uip_button(u, FK_BTN_A);   /* still selected: switch back */
    T_EQ_INT(cfg.ssh_keep_running, 0);
    t = read_file(p, NULL);
    T_CONTAINS(t, "keep_running = no\n");
    free(t);
    teardown(u);
}

TEST(ui_ssh_after_exit_save_failure_still_applies_now) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    char p[512]; snprintf(p, sizeof p, "%s/fieldkit.conf", dir);
    mkdir(p, 0755);   /* can't be written */
    select_item(u, "SSH after exit");
    T_EQ_INT(cfg.ssh_keep_running, 1);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "fieldkit.conf");
    teardown(u);
}

/* ---- headless use (fieldkit --run) ---- */

static char hook_out[4096];
static void hook(void *user, const char *line) {
    (void)user;
    strncat(hook_out, line, sizeof hook_out - strlen(hook_out) - 2);
    strcat(hook_out, "\n");
}

TEST(ui_headless_run_sends_output_to_hook) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo headless_$((1+1))\n");
    hook_out[0] = 0;
    uip_set_output(u, hook, NULL);
    uip_choose(u, 0);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    uip_run(u);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_screen(u), UI_DONE);
    T_EQ_INT(uip_exit_code(u), 0);
    T_CONTAINS(hook_out, "headless_2\n");
    char *log = read_file(uip_last_log(u), NULL);
    T_CONTAINS(log, "preset: hello\n");
    free(log);
    teardown(u);
}

TEST(ui_headless_pick_only_offered_values) {
    ui_presets *u = setup("[preset ports]\nname = Ports\ntarget = target-list\ncmd = echo {targets_file}\n");
    put("targets/lab.txt", "10.0.0.1\n");
    uip_choose(u, 0);
    T_EQ_INT(uip_screen(u), UI_PICK_LIST);
    T_EQ_STR(uip_pick_value(u, 0), "lab.txt");
    T_EQ_INT(uip_pick_by_value(u, "../../etc/passwd"), -1);
    T_EQ_INT(uip_pick_by_value(u, "lab"), -1);
    T_EQ_INT(uip_screen(u), UI_PICK_LIST);
    T_EQ_INT(uip_pick_by_value(u, "lab.txt"), 0);
    T_EQ_INT(uip_screen(u), UI_CONFIRM);
    T_CONTAINS(uip_confirm_value(u, "FK_TARGETS_FILE"), "/targets/lab.txt");
    teardown(u);
}

TEST(ui_headless_cancel) {
    ui_presets *u = setup("[preset slow]\nname = Slow\ntarget = none\ncmd = sleep 5\n");
    uip_choose(u, 0);
    uip_run(u);
    T_EQ_INT(uip_screen(u), UI_RUNNING);
    uip_cancel(u);
    long end = now_ms() + 3000;
    while (uip_screen(u) == UI_RUNNING && now_ms() < end) { uip_tick(u); usleep(5000); }
    T_EQ_INT(uip_screen(u), UI_DONE);
    T_EQ_INT(uip_cancelled(u), 1);
    teardown(u);
}

TEST(ui_save_found_uses_current_network) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    netinfo ni = {0};
    snprintf(ni.iface, sizeof ni.iface, "wlan0");
    uip_set_netinfo_for_test(u, &ni);
    T_ASSERT(uip_save_found(u) != 0);   /* not connected: nothing to save */
    snprintf(ni.iface, sizeof ni.iface, "wlan0");
    ni.ip = (192u << 24) | (168u << 16) | (1u << 8) | 23; ni.prefix = 24;
    uip_set_netinfo_for_test(u, &ni);
    char hp[600];
    hosts_state_path(hp, sizeof hp, dir, "192.168.1.0/24");
    char rel[600]; snprintf(rel, sizeof rel, "%s", hp + strlen(dir) + 1);
    put(rel, "192.168.1.5\n192.168.1.9\n");
    T_EQ_INT(uip_save_found(u), 0);
    T_CONTAINS(uip_message(u), "Saved 2 hosts to targets/found-192.168.1.0_24.txt");
    char p[600]; snprintf(p, sizeof p, "%s/targets/found-192.168.1.0_24.txt", dir);
    char *t = read_file(p, NULL);
    T_CONTAINS(t, "192.168.1.9\n");
    free(t);
    teardown(u);
}

/* ---- Remote (Tor) ---- */

#define ONION_OK "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx.onion"

static void tor_fake(ui_presets *u, int running, int ready, int pct) {
    tor_state st;
    memset(&st, 0, sizeof st);
    st.running = running; st.ready = ready; st.pct = pct;
    if (ready) snprintf(st.onion, sizeof st.onion, "%s", ONION_OK);
    snprintf(st.step, sizeof st.step, "%s", ready ? "Done" : "Loading relay descriptors");
    uip_set_tor_state_for_test(u, &st);
}

TEST(ui_remote_labels) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    tor_fake(u, 0, 0, 0);
    int i = item_index(u, "Remote (Tor)");
    T_ASSERT(i > 0);
    T_EQ_STR(uip_list_label(u, i), "Remote (Tor): off");
    /* SSH, SSH after exit, Remote (Tor), Screen off */
    T_ASSERT(strstr(uip_list_label(u, i - 1), "SSH after exit") != NULL);
    T_EQ_STR(uip_list_label(u, i + 1), "Screen off");
    tor_fake(u, 1, 0, 45);
    T_EQ_STR(uip_list_label(u, i), "Remote (Tor): connecting 45%");
    tor_fake(u, 1, 1, 100);
    T_EQ_STR(uip_list_label(u, i), "Remote (Tor): on");
    teardown(u);
}

TEST(ui_remote_label_restarting) {
    /* Wanted but tor not running: the watcher is about to restart it, so it isn't "off". */
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    tor_state st;
    memset(&st, 0, sizeof st);
    st.wanted = 1;
    uip_set_tor_state_for_test(u, &st);
    int i = item_index(u, "Remote (Tor)");
    T_EQ_STR(uip_list_label(u, i), "Remote (Tor): restarting");
    st.running = 1; st.pct = 10;   /* running wins over wanted */
    uip_set_tor_state_for_test(u, &st);
    T_EQ_STR(uip_list_label(u, i), "Remote (Tor): connecting 10%");
    teardown(u);
}

TEST(ui_remote_item_opens_connect_screen) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    tor_fake(u, 1, 0, 45);
    select_item(u, "Remote (Tor)");
    T_EQ_INT(uip_screen(u), UI_REMOTE);
    uip_button(u, FK_BTN_B);
    T_EQ_INT(uip_screen(u), UI_LIST);
    uip_button(u, FK_BTN_A);   /* still on the item */
    T_EQ_INT(uip_screen(u), UI_REMOTE);
    uip_button(u, FK_BTN_X);
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_EQ_STR(uip_message(u), "Remote access stopped.");
    teardown(u);
}

TEST(ui_remote_start_error_shows_message) {
    /* The desktop build can't start SSH or Tor: the error is shown, not the connect screen. */
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    tor_fake(u, 0, 0, 0);
    select_item(u, "Remote (Tor)");
    T_EQ_INT(uip_screen(u), UI_MESSAGE);
    T_CONTAINS(uip_message(u), "device only");
    uip_button(u, FK_BTN_A);
    T_EQ_INT(uip_screen(u), UI_LIST);
    teardown(u);
}

TEST(ui_remote_connect_screen_draws_address) {
    ui_presets *u = setup("[preset hello]\nname = Hello\ntarget = none\ncmd = echo hi\n");
    tor_fake(u, 1, 1, 100);
    select_item(u, "Remote (Tor)");
    T_EQ_INT(uip_screen(u), UI_REMOTE);
    fk_canvas *c = gfx_canvas_new(640, 480);
    uip_draw(u, c, 16);
    int white = 0, black = 0;
    for (int y = 0; y < c->h; y++)
        for (int x = c->w / 2; x < c->w; x++) {
            uint32_t p = c->px[y * c->w + x] & 0xFFFFFF;
            if (p == 0xFFFFFF) white++;
            if (p == 0x000000) black++;
        }
    T_ASSERT(white > 0);   /* the QR code: white quiet zone, black modules */
    T_ASSERT(black > 0);
    gfx_canvas_free(c);
    teardown(u);
}
