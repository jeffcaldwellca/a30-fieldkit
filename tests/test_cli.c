/* fieldkit --list / --run / --status / --save-found, run as the real binary. */
#include "t.h"
#include "../src/config.h"
#include "../src/transcript.h"
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static char app[64], out[16384], errout[16384];

static void put(const char *rel, const char *text) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", app, rel);
    char d[512]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkdirs(d);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f);
}

static const char *PRESETS =
    "[preset hello]\nname = Hello\ntarget = none\ncmd = echo cli_$((2+2))\n"
    "[preset fails]\nname = Fails\ntarget = none\ncmd = echo nope; exit 3\n"
    "[preset slow]\nname = Slow\ntarget = none\ncmd = echo started; sleep 5\n"
    "[preset ports]\nname = Ports\ntarget = target-list\ncmd = cat {targets_file}\n"
    "[preset scan]\nname = Scan\ntarget = current-subnet\ncmd = echo {subnet}\n"
    /* C1 CSI (U+009B, UTF-8 C2 9B), DEL and a stray continuation byte; then real UTF-8 */
    "[preset hostile]\nname = Hostile\ntarget = none\ncmd = printf 'x\\302\\2332Jy\\177z\\233w caf\\303\\251 \\342\\202\\254\\n'\n";

static void setup(void) {
    strcpy(app, "/tmp/fk_cli_XXXXXX");
    mkdtemp(app);
    put("presets.conf", PRESETS);
    put("fieldkit.conf", "[terminal]\nshell = /bin/sh\n");
    put("targets/lab.txt", "10.0.0.1\n10.0.0.2\n");
}

static void teardown(void) { char c[300]; snprintf(c, sizeof c, "rm -rf '%s'", app); system(c); }

static void slurp(const char *name, char *buf, size_t n) {
    char p[300]; snprintf(p, sizeof p, "%s/%s", app, name);
    char *t = read_file(p, NULL);
    snprintf(buf, n, "%s", t ? t : "");
    free(t);
    unlink(p);
}

/* Runs build/fieldkit --app-dir APP ARGS with stdin from /dev/null; returns the exit code. */
static int fk(const char *args) {
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "build/fieldkit --app-dir '%s' %s >'%s/.out' 2>'%s/.err' </dev/null", app, args, app, app);
    int st = system(cmd);
    slurp(".out", out, sizeof out);
    slurp(".err", errout, sizeof errout);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int count_logs(void) {
    char p[300]; snprintf(p, sizeof p, "%s/logs", app);
    DIR *d = opendir(p); if (!d) return 0;
    int n = 0; struct dirent *e;
    while ((e = readdir(d))) if (strstr(e->d_name, ".log")) n++;
    closedir(d);
    return n;
}

TEST(cli_help_and_list) {
    setup();
    T_EQ_INT(fk("--help"), 0);
    T_CONTAINS(out, "fieldkit --run ID");
    T_EQ_INT(fk("--list"), 0);
    T_CONTAINS(out, "hello");
    T_CONTAINS(out, "target list");
    T_CONTAINS(out, "this network");
    teardown();
}

TEST(cli_run_with_yes_runs_and_logs) {
    setup();
    T_EQ_INT(fk("--run hello --yes"), 0);
    T_CONTAINS(out, "command: echo cli_$((2+2))");
    T_CONTAINS(out, "cli_4\n");
    T_CONTAINS(out, "--- exit 0. Log: ");
    T_EQ_INT(count_logs(), 1);
    T_EQ_INT(fk("--run fails --yes"), 3);
    T_CONTAINS(out, "--- exit 3.");
    teardown();
}

TEST(cli_run_without_terminal_needs_yes) {
    setup();
    T_EQ_INT(fk("--run hello"), 2);
    T_CONTAINS(errout, "add --yes");
    T_ASSERT(strstr(out, "cli_4") == NULL);
    T_EQ_INT(count_logs(), 0);
    teardown();
}

TEST(cli_run_target_must_be_offered) {
    setup();
    T_EQ_INT(fk("--run ports --yes"), 2);           /* needs one */
    T_CONTAINS(errout, "lab.txt");
    T_EQ_INT(fk("--run ports --target /etc/passwd --yes"), 2);
    T_CONTAINS(errout, "isn't a target list");
    T_EQ_INT(count_logs(), 0);
    T_EQ_INT(fk("--run ports --target lab --yes"), 0);
    T_CONTAINS(out, "10.0.0.2\n");
    T_EQ_INT(fk("--run hello --target 10.0.0.1 --yes"), 2);
    T_CONTAINS(errout, "takes no --target");
    teardown();
}

TEST(cli_bad_usage) {
    setup();
    T_EQ_INT(fk("--run nosuch --yes"), 2);
    T_CONTAINS(errout, "no preset \"nosuch\"");
    T_CONTAINS(errout, "hello");
    T_EQ_INT(fk("--target 10.0.0.1"), 2);
    teardown();
}

TEST(cli_ctrl_c_cancels_and_logs) {
    setup();
    int pfd[2];
    pipe(pfd);
    pid_t pid = fork();
    if (pid == 0) {
        dup2(pfd[1], 1); close(pfd[0]);
        execl("build/fieldkit", "fieldkit", "--app-dir", app, "--run", "slow", "--yes", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    char buf[2048] = ""; size_t got = 0;
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    while (!strstr(buf, "started") && got < sizeof buf - 1) {   /* the command is running */
        ssize_t r = read(pfd[0], buf + got, sizeof buf - 1 - got);
        if (r <= 0) break;
        got += (size_t)r; buf[got] = 0;
    }
    kill(pid, SIGINT);
    int st; waitpid(pid, &st, 0);
    struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
    close(pfd[0]);
    T_EQ_INT(WEXITSTATUS(st), 130);
    T_ASSERT(t1.tv_sec - t0.tv_sec < 4);
    char p[300]; snprintf(p, sizeof p, "%s/logs", app);
    DIR *d = opendir(p); struct dirent *e; char *log = NULL;
    while (d && (e = readdir(d))) if (strstr(e->d_name, "-slow.log")) {
        char lp[600]; snprintf(lp, sizeof lp, "%s/%s", p, e->d_name); log = read_file(lp, NULL);
    }
    if (d) closedir(d);
    T_CONTAINS(log, "--- cancelled (");
    free(log);
    teardown();
}

TEST(cli_status_desktop) {
    setup();
    put("fieldkit.conf", "[ssh]\nkeep_running = yes\nstop_after_idle = 45\n");
    T_EQ_INT(fk("--status"), 0);
    T_CONTAINS(out, "SSH: off\n");
    T_CONTAINS(out, "after leaving Field Kit: stays on\n");
    T_CONTAINS(out, "after 45 min with nobody connected\n");
    teardown();
}

TEST(cli_status_mentions_tor) {
    setup();
    T_EQ_INT(fk("--status"), 0);
    T_CONTAINS(out, "Remote (Tor): off\n");
    T_EQ_INT(fk("--help"), 0);
    T_CONTAINS(out, "--tor-start");
    T_CONTAINS(out, "--tor-stop");
    T_CONTAINS(out, "--fake-tor-ready");
    teardown();
}

TEST(cli_tor_commands_report_from_detached_child) {
    /* The work runs in a child in its own session; its result still reaches the caller. */
    setup();
    T_EQ_INT(fk("--tor-start"), 1);
    T_CONTAINS(errout, "fieldkit: SSH runs on the device only\n");
    T_EQ_STR(out, "");
    T_EQ_INT(fk("--tor-stop"), 0);
    T_EQ_STR(out, "Remote access stopped.\n");
    T_EQ_STR(errout, "");
    teardown();
}

TEST(cli_output_has_no_terminal_controls) {
    setup();
    T_EQ_INT(fk("--run hostile --yes"), 0);
    T_CONTAINS(out, "x2Jyz?w caf\xc3\xa9 \xe2\x82\xac\n");   /* controls gone, UTF-8 kept */
    T_ASSERT(strstr(out, "\xc2\x9b") == NULL);
    T_ASSERT(strchr(out, 0x7f) == NULL);
    teardown();
}
