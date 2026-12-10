#include "t.h"
#include "../src/sshd.h"
#include "../src/tor.h"
#include "../src/logshell.h"
#include "../src/transcript.h"
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

static long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }

static void mktmp(char *dir) { strcpy(dir, "/tmp/fk_ssh_XXXXXX"); mkdtemp(dir); }
static void put(const char *dir, const char *rel, const char *text, int mode) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    char d[512]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkdirs(d);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f);
    chmod(p, mode);
}
static void rmrf(const char *dir) { char c[300]; snprintf(c, sizeof c, "rm -rf '%s'", dir); system(c); }

TEST(ssh_stage_keys_sets_modes) {
    char app[64], stage[128];
    mktmp(app);
    put(app, "ssh/authorized_keys", "ssh-ed25519 AAAAC3Nza test@laptop\n", 0666);
    snprintf(stage, sizeof stage, "%s/stage", app);
    char err[200] = "";
    T_EQ_INT(sshd_stage_keys(app, stage, err, sizeof err), 0);
    struct stat st;
    T_EQ_INT(stat(stage, &st), 0);
    T_EQ_INT(st.st_mode & 0777, 0700);
    char kp[200]; snprintf(kp, sizeof kp, "%s/authorized_keys", stage);
    T_EQ_INT(stat(kp, &st), 0);
    T_EQ_INT(st.st_mode & 0777, 0600);
    char *k = read_file(kp, NULL);
    T_EQ_STR(k, "ssh-ed25519 AAAAC3Nza test@laptop\n");
    free(k);
    rmrf(app);
}

TEST(ssh_stage_keys_missing_errors) {
    char app[64], stage[128];
    mktmp(app);
    snprintf(stage, sizeof stage, "%s/stage", app);
    char err[200] = "";
    T_ASSERT(sshd_stage_keys(app, stage, err, sizeof err) != 0);
    T_EQ_STR(err, "Add your public key to FieldKit/ssh/authorized_keys first");
    put(app, "ssh/authorized_keys", "  \n# none\n", 0644);
    T_ASSERT(sshd_stage_keys(app, stage, err, sizeof err) != 0);
    rmrf(app);
}

TEST(ssh_start_refused_on_mac) {
    fk_config c; config_defaults(&c, 0);
    char err[200] = "";
    T_ASSERT(sshd_start(&c, err, sizeof err) != 0);
    T_EQ_STR(err, "SSH runs on the device only");
    T_EQ_INT(sshd_running(), 0);
}

static char *find_log(const char *app, const char *suffix) {
    char d[300]; snprintf(d, sizeof d, "%s/logs/sessions", app);
    DIR *dir = opendir(d); if (!dir) return NULL;
    struct dirent *e; char *found = NULL;
    while ((e = readdir(dir))) {
        size_t l = strlen(e->d_name), sl = strlen(suffix);
        if (l >= sl && !strcmp(e->d_name + l - sl, suffix)) {
            char p[600]; snprintf(p, sizeof p, "%s/%s", d, e->d_name);
            found = read_file(p, NULL);
        }
    }
    closedir(dir);
    return found;
}

TEST(logshell_records_session) {
    char app[64];
    mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, NULL);
    if (pid == 0) {
        setenv("SSH_CLIENT", "10.9.8.7 5555 1337", 1);
        unsetenv("SSH_ORIGINAL_COMMAND");
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    usleep(300000);
    const char *in = "echo via_$((2+3))_ssh\rexit\r";
    write(fd, in, strlen(in));
    char buf[4096], all[16384] = "";
    long end = now_ms() + 4000;
    int st = 0;
    while (now_ms() < end) {
        ssize_t n = read(fd, buf, sizeof buf - 1);
        if (n > 0) { buf[n] = 0; strncat(all, buf, sizeof all - strlen(all) - 1); }
        if (waitpid(pid, &st, WNOHANG) == pid) break;
        if (n <= 0) usleep(20000);
    }
    close(fd);
    T_CONTAINS(all, "via_5_ssh");
    char *log = find_log(app, "-ssh.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "session: ssh\n");
    T_CONTAINS(log, "client: 10.9.8.7\n");
    T_CONTAINS(log, "via_5_ssh");
    T_CONTAINS(log, "--- exit 0 (");
    free(log);
    rmrf(app);
}

TEST(logshell_noninteractive_logs_command) {
    char app[64];
    mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    int out[2];
    pipe(out);
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", 0); dup2(nul, 0);
        dup2(out[1], 1); close(out[0]); close(out[1]);
        setenv("SSH_CLIENT", "10.1.1.1 5000 1337", 1);
        setenv("SSH_ORIGINAL_COMMAND", "echo hi_$((1+1))", 1);
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    char buf[256] = "";
    ssize_t n = read(out[0], buf, sizeof buf - 1);
    if (n > 0) buf[n] = 0;
    int st; waitpid(pid, &st, 0);
    close(out[0]);
    T_CONTAINS(buf, "hi_2");
    char *log = find_log(app, "-ssh-cmd.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "session: ssh-command\n");
    T_CONTAINS(log, "client: 10.1.1.1\n");
    T_CONTAINS(log, "command: echo hi_$((1+1))\n");
    T_CONTAINS(log, "---\nhi_2\n--- exit 0 (");
    free(log);
    rmrf(app);
}

TEST(logshell_transfer_commands_pass_through_unrecorded) {
    char app[64];
    mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    int out[2];
    pipe(out);
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", 0); dup2(nul, 0);
        dup2(out[1], 1); close(out[0]); close(out[1]);
        setenv("SSH_CLIENT", "10.1.1.1 5000 1337", 1);
        setenv("SSH_ORIGINAL_COMMAND", "scp -f /nonexistent-fieldkit-file", 1);
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    char buf[256] = "";
    ssize_t n = read(out[0], buf, sizeof buf - 1);
    if (n > 0) buf[n] = 0;
    int st; waitpid(pid, &st, 0);
    close(out[0]);
    char *log = find_log(app, "ssh-commands.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "command: scp -f /nonexistent-fieldkit-file (file transfer, data not recorded)\n");
    free(log);
    T_ASSERT(find_log(app, "-ssh-cmd.log") == NULL);
    rmrf(app);
}

TEST(logshell_classifies_transfers) {
    T_EQ_INT(logshell_is_transfer("scp -t /tmp/x"), 1);
    T_EQ_INT(logshell_is_transfer("scp -f -- '/tmp/a b'"), 1);
    T_EQ_INT(logshell_is_transfer("scp -r -t /tmp"), 1);
    T_EQ_INT(logshell_is_transfer("rsync --server -vlogDtpre.iLsfxC . /tmp"), 1);
    T_EQ_INT(logshell_is_transfer("/usr/libexec/sftp-server"), 1);
    T_EQ_INT(logshell_is_transfer("/usr/lib/ssh/sftp-server -e"), 1);
    T_EQ_INT(logshell_is_transfer("internal-sftp"), 1);
    /* not transfers: client usage, extra commands, or just mentioning the tools */
    T_EQ_INT(logshell_is_transfer("scp -h 2>/dev/null; echo SECRET"), 0);
    T_EQ_INT(logshell_is_transfer("scp -t x; cat /etc/shadow"), 0);
    T_EQ_INT(logshell_is_transfer("scp -t $(id)"), 0);
    T_EQ_INT(logshell_is_transfer("scp file host:"), 0);
    T_EQ_INT(logshell_is_transfer("rsync -av a b"), 0);
    T_EQ_INT(logshell_is_transfer("ls -l /mnt/x/bin/sftp-server"), 0);
    T_EQ_INT(logshell_is_transfer("echo scp -t x"), 0);
    T_EQ_INT(logshell_is_transfer("scp -t x\nid"), 0);
    /* options that make scp/rsync run other programs */
    T_EQ_INT(logshell_is_transfer("scp -S/mnt/SDCARD/evil_t.sh a host:b"), 0);
    T_EQ_INT(logshell_is_transfer("scp -oProxyCommand=/tmp/x -t y"), 0);
    T_EQ_INT(logshell_is_transfer("rsync --server --daemon --config=/mnt/SDCARD/r.conf ."), 0);
    T_EQ_INT(logshell_is_transfer("rsync --server -M--x . /tmp"), 0);
    T_EQ_INT(logshell_is_transfer("scp -p -d -t -- /tmp/x"), 1);
}

TEST(ssh_stage_refuses_symlinked_dir) {
    char app[64], stage[128], other[128];
    mktmp(app);
    put(app, "ssh/authorized_keys", "ssh-ed25519 AAAAC3Nza test@laptop\n", 0644);
    snprintf(other, sizeof other, "%s/elsewhere", app);
    mkdir(other, 0777);
    snprintf(stage, sizeof stage, "%s/stage", app);
    T_EQ_INT(symlink(other, stage), 0);
    char err[200] = "";
    T_ASSERT(sshd_stage_keys(app, stage, err, sizeof err) != 0);
    T_CONTAINS(err, "not a private directory");
    char kp[200]; snprintf(kp, sizeof kp, "%s/authorized_keys", other);
    T_ASSERT(access(kp, F_OK) != 0);
    rmrf(app);
}

TEST(ssh_stage_refuses_symlinked_keyfile) {
    char app[64], stage[128], target[128];
    mktmp(app);
    put(app, "ssh/authorized_keys", "ssh-ed25519 AAAAC3Nza test@laptop\n", 0644);
    snprintf(stage, sizeof stage, "%s/stage", app);
    mkdir(stage, 0700);
    snprintf(target, sizeof target, "%s/victim", app);
    char kp[200]; snprintf(kp, sizeof kp, "%s/authorized_keys", stage);
    T_EQ_INT(symlink(target, kp), 0);
    char err[200] = "";
    T_EQ_INT(sshd_stage_keys(app, stage, err, sizeof err), 0);   /* stale link replaced, not followed */
    T_ASSERT(access(target, F_OK) != 0);
    struct stat st;
    T_EQ_INT(lstat(kp, &st), 0);
    T_ASSERT(S_ISREG(st.st_mode));
    rmrf(app);
}

TEST(ssh_private_dir_creates_0700_and_refuses_links) {
    char app[64], d[128], link[128];
    mktmp(app);
    snprintf(d, sizeof d, "%s/priv", app);
    char err[200] = "";
    T_EQ_INT(sshd_private_dir(d, err, sizeof err), 0);
    struct stat st;
    T_EQ_INT(lstat(d, &st), 0);
    T_EQ_INT(st.st_mode & 0777, 0700);
    snprintf(link, sizeof link, "%s/link", app);
    symlink(d, link);
    T_ASSERT(sshd_private_dir(link, err, sizeof err) != 0);
    rmrf(app);
}

TEST(ssh_chain_safe_matches_dropbear_rule) {
    T_EQ_INT(sshd_chain_safe("/usr/bin"), 1);      /* root-owned, 0755 all the way up */
    T_EQ_INT(sshd_chain_safe("/tmp"), 0);          /* world-writable */
    T_EQ_INT(sshd_chain_safe("/tmp/anything/below"), 0);
    T_EQ_INT(sshd_chain_safe("/nonexistent-xyz"), 0);
}

TEST(ssh_pick_stage_root_avoids_tmp) {
    char root[256] = "";
    if (sshd_pick_stage_root(root, sizeof root) == 0) {
        T_ASSERT(strncmp(root, "/tmp", 4) != 0);
        char parent[256]; snprintf(parent, sizeof parent, "%s", root);
        *strrchr(parent, '/') = 0;
        T_EQ_INT(sshd_chain_safe(parent[0] ? parent : "/"), 1);
    }
}

TEST(ssh_pid_file_must_be_private_regular_file) {
    char app[64], p[128], l[128];
    mktmp(app);
    snprintf(p, sizeof p, "%s/db.pid", app);
    put(app, "db.pid", "4242\n", 0644);
    T_EQ_INT(sshd_read_pid_file(p), 4242);
    chmod(p, 0666);
    T_EQ_INT(sshd_read_pid_file(p), 0);          /* writable by others: ignored */
    chmod(p, 0644);
    snprintf(l, sizeof l, "%s/link.pid", app);
    symlink(p, l);
    T_EQ_INT(sshd_read_pid_file(l), 0);          /* symlink: ignored */
    T_EQ_INT(sshd_read_pid_file("/nonexistent/x.pid"), 0);
    rmrf(app);
}

TEST(ssh_only_signals_dropbear) {
    T_EQ_INT(sshd_pid_is_dropbear(getpid()), 0);
    T_EQ_INT(sshd_pid_is_dropbear(1), 0);
}

TEST(logshell_disconnect_keeps_transcript) {
    char app[64];
    mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, NULL);
    if (pid == 0) {
        setenv("SSH_CLIENT", "10.2.2.2 5555 1337", 1);
        unsetenv("SSH_ORIGINAL_COMMAND");
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    usleep(300000);
    const char *in = "echo MARKER-$((40+2))\r";
    write(fd, in, strlen(in));
    char buf[4096];
    long end = now_ms() + 1500;
    while (now_ms() < end) { if (read(fd, buf, sizeof buf) <= 0) usleep(20000); }
    close(fd);                       /* client vanishes without typing exit */
    int st = 0;
    end = now_ms() + 4000;
    while (waitpid(pid, &st, WNOHANG) != pid && now_ms() < end) usleep(20000);
    char *log = find_log(app, "-ssh.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "MARKER-42");
    T_CONTAINS(log, "--- disconnected (");
    free(log);
    rmrf(app);
}

TEST(logshell_disconnect_with_hup_ignored_still_finishes) {
    char app[64];
    mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, NULL);
    if (pid == 0) {
        setenv("SSH_CLIENT", "10.3.3.3 5555 1337", 1);
        setenv("SSH_ORIGINAL_COMMAND", "trap '' HUP; echo READY; sleep 100", 1);
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    char buf[4096];
    long end = now_ms() + 1500;
    while (now_ms() < end) { if (read(fd, buf, sizeof buf) <= 0) usleep(20000); }
    close(fd);
    int st = 0, exited = 0;
    end = now_ms() + 5000;
    while (now_ms() < end) { if (waitpid(pid, &st, WNOHANG) == pid) { exited = 1; break; } usleep(20000); }
    if (!exited) { kill(pid, SIGKILL); waitpid(pid, &st, 0); }
    T_EQ_INT(exited, 1);
    char *log = find_log(app, "-ssh.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "READY");
    T_CONTAINS(log, "--- disconnected (");
    free(log);
    rmrf(app);
    system("pkill -f 'sleep 100' 2>/dev/null");
}

TEST(ssh_forced_command_quotes_paths) {
    char out[512];
    T_EQ_INT(sshd_forced_command("/mnt/SD CARD/App/Field Kit", out, sizeof out), 0);
    T_EQ_STR(out, "'/mnt/SD CARD/App/Field Kit/fieldkit' --log-shell --app-dir '/mnt/SD CARD/App/Field Kit'");
    T_EQ_INT(sshd_forced_command("/a/it's", out, sizeof out), 0);
    T_EQ_STR(out, "'/a/it'\\''s/fieldkit' --log-shell --app-dir '/a/it'\\''s'");
}

/* Runs `fieldkit --log-shell` non-interactively; returns stdout (up to cap bytes counted). */
static char *run_oneoff(const char *app, const char *cmd, size_t *got) {
    int out[2];
    pipe(out);
    pid_t pid = fork();
    if (pid == 0) {
        int nul = open("/dev/null", 0); dup2(nul, 0);
        dup2(out[1], 1); close(out[0]); close(out[1]);
        setenv("SSH_CLIENT", "10.4.4.4 5000 1337", 1);
        setenv("SSH_ORIGINAL_COMMAND", cmd, 1);
        execl("build/fieldkit", "fieldkit", "--log-shell", "--app-dir", app, (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    size_t cap = 1 << 16, len = 0;
    char *buf = malloc(cap);
    ssize_t n;
    *got = 0;
    while ((n = read(out[0], buf + len, cap - len - 1)) > 0) {
        *got += (size_t)n;
        len += (size_t)n;
        if (len + 1 >= cap) len = 0;          /* keep only the tail */
    }
    buf[len] = 0;
    int st; waitpid(pid, &st, 0);
    close(out[0]);
    return buf;
}

TEST(logshell_scp_lookalike_is_recorded) {
    char app[64]; mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    size_t got;
    char *o = run_oneoff(app, "scp -h 2>/dev/null; echo SECRET-OUTPUT", &got);
    T_CONTAINS(o, "SECRET-OUTPUT");
    free(o);
    char *log = find_log(app, "-ssh-cmd.log");
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "SECRET-OUTPUT");
    free(log);
    rmrf(app);
}

TEST(logshell_oneoff_output_is_capped) {
    char app[64]; mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    size_t got;
    char *o = run_oneoff(app, "head -c 3000000 /dev/zero | tr '\\0' a", &got);
    free(o);
    T_EQ_INT(got, 3000000);                     /* the client gets everything */
    char d[300]; snprintf(d, sizeof d, "%s/logs/sessions", app);
    char *log = find_log(app, "-ssh-cmd.log");
    T_ASSERT(log != NULL);
    T_ASSERT(strlen(log) < 2200000);
    T_CONTAINS(log, "[output truncated: 1000000 more bytes not recorded]");
    free(log);
    rmrf(app);
}

TEST(logshell_oneoff_kills_background_jobs) {
    char app[64]; mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n", 0644);
    size_t got;
    char *o = run_oneoff(app, "sleep 300 >/dev/null 2>&1 & echo BG:$!", &got);
    char *bg = strstr(o, "BG:");
    T_ASSERT(bg != NULL);
    pid_t job = bg ? (pid_t)atoi(bg + 3) : 0;
    free(o);
    usleep(300000);
    int alive = job > 0 && kill(job, 0) == 0;
    if (alive) kill(job, SIGKILL);
    T_EQ_INT(alive, 0);
    rmrf(app);
}

TEST(logshell_command_log_respects_logging_switch) {
    char app[64]; mktmp(app);
    put(app, "fieldkit.conf", "[terminal]\nshell = /bin/sh\n[logging]\nsessions = no\n", 0644);
    size_t got;
    char *o = run_oneoff(app, "scp -f /nonexistent-fieldkit-file", &got);
    free(o);
    T_ASSERT(find_log(app, "ssh-commands.log") == NULL);
    rmrf(app);
}

TEST(ssh_idle_expiry) {
    long since = 1000;
    T_EQ_INT(sshd_idle_expired(1000 + 119 * 60, &since, 0, 120), 0);
    T_EQ_INT(sshd_idle_expired(1000 + 120 * 60, &since, 0, 120), 1);
    /* someone connected: the clock restarts from then */
    since = 1000;
    T_EQ_INT(sshd_idle_expired(5000, &since, 1, 120), 0);
    T_EQ_INT(since, 5000);
    T_EQ_INT(sshd_idle_expired(5000 + 119 * 60, &since, 0, 120), 0);
    T_EQ_INT(sshd_idle_expired(5000 + 120 * 60, &since, 0, 120), 1);
    /* 0 = never */
    since = 0;
    T_EQ_INT(sshd_idle_expired(1000000, &since, 0, 0), 0);
}

#ifdef __linux__
#include "../src/procs.h"
TEST(procs_find_by_cmdline_and_environ) {
    pid_t pid = fork();
    if (pid == 0) {
        setenv("SSH_CLIENT", "10.7.7.7 5000 1337", 1);
        setpgid(0, 0);
        /* sh stays the parent (a command follows sleep), so its cmdline keeps the marker */
        execl("/bin/sh", "sh", "-c", "sleep 30; : fk_marker_sleep", (char *)NULL);
        _exit(127);
    }
    usleep(200000);
    pid_t found[8];
    int n = procs_matching("fk_marker_sleep", found, 8);
    char v[64] = "";
    int env_rc = n == 1 ? procs_environ_value(found[0], "SSH_CLIENT", v, sizeof v) : -1;
    int missing = n == 1 ? procs_environ_value(found[0], "NOT_SET_ANYWHERE", v + 32, 32) : 0;
    int killed = kill_cmdline_matching("fk_marker_sleep", SIGTERM);
    kill(-pid, SIGTERM);   /* and the sleep */
    waitpid(pid, NULL, 0);
    T_EQ_INT(killed, 1);
    T_EQ_INT(n, 1);
    T_EQ_INT(found[0], pid);
    T_EQ_INT(env_rc, 0);
    T_EQ_STR(v, "10.7.7.7 5000 1337");
    T_EQ_INT(missing, -1);
}
#endif

TEST(sshd_stop_clears_tor_markers) {
    char stage[64];
    mktmp(stage);
    sshd_stage_root_for_test(stage);
    tor_cache_root_for_test(stage);
    tor_mark(TOR_MARK_WANTED, 1);
    tor_mark(TOR_MARK_STARTED_SSH, 1);
    int before = sshd_stop_calls_for_test();
    sshd_stop();
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    T_EQ_INT(sshd_stop_calls_for_test(), before + 1);
    sshd_stage_root_for_test(NULL);
    tor_cache_root_for_test(NULL);
    rmrf(stage);
}

TEST(ssh_stage_root_seam) {
    char stage[64], out[256];
    mktmp(stage);
    sshd_stage_root_for_test(stage);
    T_EQ_INT(sshd_pick_stage_root(out, sizeof out), 0);
    T_EQ_STR(out, stage);
    sshd_stage_root_for_test(NULL);
    if (sshd_pick_stage_root(out, sizeof out) == 0) T_ASSERT(strcmp(out, stage) != 0);
    rmrf(stage);
}

TEST(ssh_watch_end_clears_tor_markers) {
    char stage[64];
    mktmp(stage);
    sshd_stage_root_for_test(stage);
    tor_cache_root_for_test(stage);
    tor_mark(TOR_MARK_WANTED, 1);
    tor_mark(TOR_MARK_STARTED_SSH, 1);
    fk_config c; config_defaults(&c, 0);
    c.ssh_stop_after_idle = 0;             /* the watcher runs only for Tor */
    T_EQ_INT(sshd_watch_main(&c), 0);      /* dropbear isn't running: the loop ends at once */
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    sshd_stage_root_for_test(NULL);
    tor_cache_root_for_test(NULL);
    rmrf(stage);
}
