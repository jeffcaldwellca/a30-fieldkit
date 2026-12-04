#include "t.h"
#include "../src/presets.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static char *slurp(FILE *f) {
    fflush(f); long n = ftell(f); rewind(f);
    char *b = calloc(1, n + 1); fread(b, 1, n, f); return b;
}
static void run_to_end(runner *r, int ms) {
    long end = now_ms() + ms;
    while (!runner_pump(r, NULL, NULL) && now_ms() < end) usleep(5000);
}

TEST(presets_load_sample) {
    preset p[16]; char err[200] = "";
    int n = presets_load("sdcard/FieldKit/presets.conf", p, 16, err, sizeof err);
    T_EQ_INT(n, 8);
    T_EQ_STR(p[2].id, "findhosts");
    T_EQ_INT(p[2].target, PT_SUBNET);
    T_EQ_INT(p[2].save_hosts, 1);
    T_EQ_INT(p[3].target, PT_LIST);
    T_EQ_INT(p[7].target, PT_SINGLE);
    T_EQ_STR(p[0].name, "Network info");
}

TEST(presets_bad_target_errors) {
    const char *path = "/tmp/fk_presets_bad.conf";
    FILE *f = fopen(path, "w"); fputs("[preset x]\nname = X\ntarget = everything\ncmd = true\n", f); fclose(f);
    preset p[4]; char err[200] = "";
    T_EQ_INT(presets_load(path, p, 4, err, sizeof err), -1);
    T_CONTAINS(err, "line 3");
    unlink(path);
}

TEST(expand_quotes_target) {
    preset_vars v = {.target = "a'b"};
    char out[256];
    T_EQ_INT(preset_expand("ping {target}", &v, out, sizeof out), 0);
    T_EQ_STR(out, "ping \"${FK_TARGET}\"");
}

TEST(expand_all_vars) {
    preset_vars v = {"h", "10.0.0.0/24", "/sd/t.txt", "/sd/o.gnmap", "wlan0"};
    char out[256];
    T_EQ_INT(preset_expand("{iface} {subnet} {targets_file} {hosts_out} {target}", &v, out, sizeof out), 0);
    T_EQ_STR(out, "\"${FK_IFACE}\" \"${FK_SUBNET}\" \"${FK_TARGETS_FILE}\" \"${FK_HOSTS_OUT}\" \"${FK_TARGET}\"");
}

TEST(expand_unknown_placeholder_errors) {
    preset_vars v = {0};
    char out[64];
    T_ASSERT(preset_expand("echo {nope}", &v, out, sizeof out) != 0);
}

TEST(expand_null_var_errors) {
    preset_vars v = {0};
    char out[64];
    T_ASSERT(preset_expand("ping {target}", &v, out, sizeof out) != 0);
}

TEST(expand_overflow_errors) {
    preset_vars v = {.target = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    char out[16];
    T_ASSERT(preset_expand("ping {target}", &v, out, sizeof out) != 0);
}

TEST(runner_logs_output) {
    FILE *log = tmpfile();
    runner *r = runner_start("echo one; echo two 1>&2; exit 3", "/bin/sh", log, NULL);
    T_ASSERT(r != NULL);
    run_to_end(r, 3000);
    double secs;
    T_EQ_INT(runner_finish(r, &secs), 3);
    char *s = slurp(log);
    T_CONTAINS(s, "one\n");
    T_CONTAINS(s, "two\n");
    T_CONTAINS(s, "--- exit 3 (");
    free(s); fclose(log);
}

static char last_line[256];
static void grab(void *u, const char *line) { (void)u; snprintf(last_line, sizeof last_line, "%s", line); }

TEST(runner_strips_ansi) {
    FILE *log = tmpfile();
    runner *r = runner_start("printf '\\033[1mbold\\033[0m\\n'; printf 'abc\\rxy\\n'", "/bin/sh", log, NULL);
    long end = now_ms() + 3000;
    last_line[0] = 0;
    while (!runner_pump(r, grab, NULL) && now_ms() < end) usleep(5000);
    double secs;
    runner_finish(r, &secs);
    char *s = slurp(log);
    T_CONTAINS(s, "bold\n");
    T_ASSERT(strchr(s, '\033') == NULL);
    T_CONTAINS(s, "xy\n");
    T_ASSERT(strstr(s, "abc") == NULL);
    T_EQ_STR(last_line, "xy");
    free(s); fclose(log);
}

TEST(runner_cancel_kills_group_and_writes_footer) {
    FILE *log = tmpfile();
    runner *r = runner_start("sleep 100 & sleep 100; wait", "/bin/sh", log, NULL);
    pid_t pg = runner_pgid(r);
    usleep(200000);
    runner_pump(r, NULL, NULL);
    long t0 = now_ms();
    runner_cancel(r);
    double secs;
    runner_finish(r, &secs);
    T_ASSERT(now_ms() - t0 < 2000);
    char *s = slurp(log);
    T_CONTAINS(s, "--- cancelled (");
    free(s); fclose(log);
    long end = now_ms() + 2000;
    while (kill(-pg, 0) == 0 && now_ms() < end) usleep(20000);
    T_EQ_INT(kill(-pg, 0), -1);
    T_EQ_INT(errno, ESRCH);
}

TEST(hosts_parse) {
    const char *g = "# Nmap 7.95 scan initiated\nHost: 192.168.1.1 (router.lan)\tStatus: Up\n"
                    "Host: 192.168.1.9 ()\tStatus: Down\nHost: 192.168.1.20 ()\tStatus: Up\n# Nmap done\n";
    char ips[8][48];
    T_EQ_INT(hosts_parse_grepable(g, ips, 8), 2);
    T_EQ_STR(ips[0], "192.168.1.1");
    T_EQ_STR(ips[1], "192.168.1.20");
}

TEST(hosts_state_path_format) {
    char p[256];
    hosts_state_path(p, sizeof p, "/sd/FieldKit", "192.168.1.0/24");
    T_EQ_STR(p, "/sd/FieldKit/state/hosts-192.168.1.0_24.txt");
}

TEST(runner_pump_is_bounded_under_flood) {
    runner *r = runner_start("yes", "/bin/sh", tmpfile(), NULL);
    usleep(200000);
    long worst = 0;
    for (int i = 0; i < 20; i++) {
        long t0 = now_ms();
        runner_pump(r, NULL, NULL);
        long d = now_ms() - t0;
        if (d > worst) worst = d;
    }
    runner_cancel(r);
    double secs;
    runner_finish(r, &secs);
    T_ASSERT(worst < 150);
}

TEST(runner_does_not_block_when_stdout_closed) {
    runner *r = runner_start("exec sleep 2 >/dev/null 2>&1", "/bin/sh", tmpfile(), NULL);
    long end = now_ms() + 4000, worst = 0;
    int done = 0;
    while (!done && now_ms() < end) {
        long t0 = now_ms();
        done = runner_pump(r, NULL, NULL);
        if (now_ms() - t0 > worst) worst = now_ms() - t0;
        usleep(20000);
    }
    double secs;
    T_EQ_INT(done, 1);
    T_EQ_INT(runner_finish(r, &secs), 0);
    T_ASSERT(worst < 300);
}

TEST(runner_child_gets_default_sigpipe) {
    void (*old)(int) = signal(SIGPIPE, SIG_IGN);
    FILE *log = tmpfile();
    runner *r = runner_start("yes | head -1 >/dev/null; echo S:${PIPESTATUS[0]}", "/bin/bash", log, NULL);
    run_to_end(r, 3000);
    double secs;
    runner_finish(r, &secs);
    signal(SIGPIPE, old);
    char *s = slurp(log);
    T_CONTAINS(s, "S:141");
    free(s); fclose(log);
}

TEST(runner_crlf_split_across_reads) {
    FILE *log = tmpfile();
    runner *r = runner_start("printf 'HEADER-A\\r'; sleep 0.3; printf '\\nHEADER-B\\r\\n'", "/bin/sh", log, NULL);
    long end = now_ms() + 3000;
    while (!runner_pump(r, NULL, NULL) && now_ms() < end) usleep(20000);
    double secs; runner_finish(r, &secs);
    char *s = slurp(log);
    T_CONTAINS(s, "HEADER-A\n");
    T_CONTAINS(s, "HEADER-B\n");
    free(s); fclose(log);
}

TEST(runner_unterminated_osc_does_not_swallow_output) {
    FILE *log = tmpfile();
    runner *r = runner_start("printf 'X-Title: \\033]0;evil\\n'; echo AFTER-OSC", "/bin/sh", log, NULL);
    run_to_end(r, 3000);
    double secs; runner_finish(r, &secs);
    char *s = slurp(log);
    T_CONTAINS(s, "AFTER-OSC\n");
    free(s); fclose(log);
}

TEST(expand_leaves_non_placeholder_braces) {
    preset_vars v = {.target = "h"};
    char out[256];
    T_EQ_INT(preset_expand("curl -sI {target} | awk '{print $1}' ${HOME} {} x{ y }", &v, out, sizeof out), 0);
    T_EQ_STR(out, "curl -sI \"${FK_TARGET}\" | awk '{print $1}' ${HOME} {} x{ y }");
}

TEST(expand_rejects_unknown_identifier_placeholder) {
    preset_vars v = {.target = "h"};
    char out[256];
    T_ASSERT(preset_expand("ping {tagret}", &v, out, sizeof out) != 0);
}

TEST(expand_placeholder_quote_contexts) {
    preset_vars v = {.target = "h"};
    char out[256];
    T_EQ_INT(preset_expand("echo \"x {target}\"", &v, out, sizeof out), 0);
    T_EQ_STR(out, "echo \"x ${FK_TARGET}\"");
    T_ASSERT(preset_expand("echo 'x {target}'", &v, out, sizeof out) != 0);   /* would be literal */
    T_EQ_INT(preset_expand("echo \"a\" {target} 'b'", &v, out, sizeof out), 0);
    T_EQ_STR(out, "echo \"a\" \"${FK_TARGET}\" 'b'");
}

TEST(preset_env_lists_set_values) {
    preset_vars v = {.target = "10.0.0.1", .iface = "wlan0"};
    char *env[8];
    T_EQ_INT(preset_env(&v, env, 8), 2);
    T_EQ_STR(env[0], "FK_TARGET=10.0.0.1");
    T_EQ_STR(env[1], "FK_IFACE=wlan0");
    T_ASSERT(env[2] == NULL);
    preset_env_free(env);
}

TEST(presets_long_cmd_kept_and_too_long_rejected) {
    const char *path = "/tmp/fk_presets_long.conf";
    char *big = malloc(6000);
    strcpy(big, "[preset a]\nname = A\ntarget = none\ncmd = echo ");
    size_t l = strlen(big);
    memset(big + l, 'x', 1800); big[l + 1800] = 0;
    strcat(big, "\n");
    FILE *f = fopen(path, "w"); fputs(big, f); fclose(f);
    preset p[2]; char err[200] = "";
    T_EQ_INT(presets_load(path, p, 2, err, sizeof err), 1);
    T_EQ_INT(strlen(p[0].cmd), 1805);
    big[l] = 0;
    memset(big + l, 'y', 5000); big[l + 5000] = 0;
    f = fopen(path, "w"); fputs(big, f); fclose(f);
    T_EQ_INT(presets_load(path, p, 2, err, sizeof err), -1);
    T_CONTAINS(err, "too long");
    free(big);
    unlink(path);
}

/* Runs a preset template through the real expansion + runner with a hostile value. */
static char *run_template(const char *tmpl, const char *hostile) {
    preset_vars v = {.target = hostile, .targets_file = hostile, .subnet = "10.0.0.0/24", .iface = "en0", .hosts_out = "/tmp/x"};
    char cmd[4096];
    if (preset_expand(tmpl, &v, cmd, sizeof cmd)) return NULL;
    char *env[8];
    preset_env(&v, env, 8);
    FILE *log = tmpfile();
    runner *r = runner_start(cmd, "/bin/sh", log, env);
    run_to_end(r, 3000);
    double secs; runner_finish(r, &secs);
    char *s = slurp(log);
    fclose(log);
    preset_env_free(env);
    return s;
}

TEST(expand_hostile_value_never_executes) {
    /* "PWNED" only appears in the output if a value was executed: literally the
     * value contains PW''NED (the quotes vanish only when a shell runs it). */
    const char *hostile = "/x/$(echo PW''NED-1).txt`echo PW''NED-2`'$(echo PW''NED-3)'";
    const char *tmpls[] = {
        "echo \"$(basename \"{targets_file}\")\"",
        "n=`echo {targets_file}`; echo \"$n\"",
        "echo $'\\'' {target}",
        "echo {target}",
        "echo \"x {target} y\"",
    };
    for (size_t i = 0; i < sizeof tmpls / sizeof *tmpls; i++) {
        char *out = run_template(tmpls[i], hostile);
        if (!out) continue;                           /* refusing the template is also safe */
        if (strstr(out, "PWNED")) T_FAIL("template %zu executed a value:\n%s", i, out);
        free(out);
    }
}

TEST(expand_value_with_spaces_stays_one_word) {
    char *out = run_template("for a in {target}; do echo \"ARG[$a]\"; done", "a b  c");
    T_ASSERT(out != NULL);
    T_CONTAINS(out, "ARG[a b  c]\n");
    free(out);
}

TEST(runner_commands_see_a_terminal) {
    FILE *log = tmpfile();
    runner *r = runner_start("[ -t 1 ] && echo STDOUT-IS-TTY; stty size </dev/tty", "/bin/sh", log, NULL);
    run_to_end(r, 3000);
    double secs; runner_finish(r, &secs);
    char *s = slurp(log);
    T_CONTAINS(s, "STDOUT-IS-TTY\n");
    T_CONTAINS(s, "40 80\n");
    free(s); fclose(log);
}
