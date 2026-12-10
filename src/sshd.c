#include "sshd.h"
#include "config.h"
#include "procs.h"
#include "tor.h"
#include "transcript.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* dropbear checks every directory from authorized_keys up to / (it must be owned by
 * root or the user and not group/other writable), so /tmp is out. The keys are staged
 * under the first of these root-owned tmpfs locations whose whole chain passes. */
static const char *stage_candidates[] = {"/run", "/var/run", "/dev"};
#define STAGE_NAME "fieldkit"

static int has_key_line(const char *text) {
    for (const char *p = text; p && *p;) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '\n' && *p != '#') return 1;
        p = strchr(p, '\n');
        if (p) p++;
    }
    return 0;
}

int sshd_private_dir(const char *path, char *err, size_t n) {
    if (mkdir(path, 0700) && errno != EEXIST) { snprintf(err, n, "Cannot create %s", path); return -1; }
    /* Refuse a pre-existing path we don't own or that isn't a real directory (e.g. a
     * symlink planted in /tmp), so nobody else can supply or swap the staged keys. */
    struct stat st;
    if (lstat(path, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || chmod(path, 0700)) {
        snprintf(err, n, "%s is not a private directory; remove it and try again", path);
        return -1;
    }
    return 0;
}

int sshd_stage_keys(const char *app_dir, const char *stage_dir, char *err, size_t n) {
    char src[700], dst[700];
    snprintf(src, sizeof src, "%s/ssh/authorized_keys", app_dir);
    char *keys = read_file(src, NULL);
    if (!keys || !has_key_line(keys)) {
        free(keys);
        snprintf(err, n, "Add your public key to FieldKit/ssh/authorized_keys first");
        return -1;
    }
    /* SD cards (FAT/exFAT) report every file as world-writable, which dropbear rejects,
     * so the keys are copied to tmpfs with strict modes. */
    if (sshd_private_dir(stage_dir, err, n)) { free(keys); return -1; }
    snprintf(dst, sizeof dst, "%s/authorized_keys", stage_dir);
    unlink(dst);
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    int fd = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) { snprintf(err, n, "Cannot write %s", dst); free(keys); return -1; }
    size_t len = strlen(keys);
    int ok = write(fd, keys, len) == (ssize_t)len;
    if (fchmod(fd, 0600)) ok = 0;
    close(fd);
    free(keys);
    if (!ok) { snprintf(err, n, "Cannot write %s", dst); return -1; }
    return 0;
}

int sshd_chain_safe(const char *path) {
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (;;) {
        struct stat st;
        if (stat(p[0] ? p : "/", &st)) return 0;
        if ((st.st_uid != 0 && st.st_uid != geteuid()) || (st.st_mode & (S_IWGRP | S_IWOTH))) return 0;
        char *sep = strrchr(p, '/');
        if (!sep || !p[0]) return 1;
        *sep = 0;
        if (!p[0]) {   /* reached "/": check it once more as the root */
            if (stat("/", &st)) return 0;
            return !((st.st_uid != 0 && st.st_uid != geteuid()) || (st.st_mode & (S_IWGRP | S_IWOTH)));
        }
    }
}

static char stage_override[256];

void sshd_stage_root_for_test(const char *dir) {
    snprintf(stage_override, sizeof stage_override, "%s", dir ? dir : "");
}

int sshd_pick_stage_root(char *out, size_t n) {
    if (stage_override[0]) { snprintf(out, n, "%s", stage_override); return 0; }
    for (size_t i = 0; i < sizeof stage_candidates / sizeof *stage_candidates; i++) {
        if (!sshd_chain_safe(stage_candidates[i])) continue;
        snprintf(out, n, "%s/%s", stage_candidates[i], STAGE_NAME);
        return 0;
    }
    return -1;
}

pid_t sshd_read_pid_file(const char *path) {
    char *s = read_private_file(path);
    pid_t pid = s ? (pid_t)atoi(s) : 0;
    free(s);
    return pid > 1 ? pid : 0;
}

int sshd_pid_is_dropbear(pid_t pid) {
#ifdef __linux__
    char path[64], cmd[512] = "";
    snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t r = read(fd, cmd, sizeof cmd - 1);
    close(fd);
    if (r <= 0) return 0;
    for (ssize_t i = 0; i < r; i++) if (!cmd[i]) cmd[i] = ' ';
    cmd[r] = 0;
    return strstr(cmd, "dropbear") != NULL && strstr(cmd, "dropbearkey") == NULL;
#else
    (void)pid;
    return 0;
#endif
}

/* The pid file lives only in a validated stage root; there is no /tmp fallback. */
static int pid_path(char *out, size_t n) {
    char root[256];
    if (sshd_pick_stage_root(root, sizeof root)) return -1;
    snprintf(out, n, "%s/dropbear.pid", root);
    return 0;
}

static pid_t read_pid(void) {
    char pf[300];
    if (pid_path(pf, sizeof pf)) return 0;
    pid_t p = sshd_read_pid_file(pf);
    return p && sshd_pid_is_dropbear(p) ? p : 0;
}

int sshd_running(void) {
    return read_pid() > 0;
}

static int run_wait(char *const argv[]) {
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); }
        execv(argv[0], argv);
        _exit(127);
    }
    int st;
    if (waitpid(p, &st, 0) != p) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int sshd_forced_command(const char *app_dir, char *out, size_t n) {
    char exe[1024];
    size_t len = 0;
    snprintf(exe, sizeof exe, "%s/fieldkit", app_dir);
    if (shell_quote_append(out, n, &len, exe)) return -1;
    const char *mid = " --log-shell --app-dir ";
    if (len + strlen(mid) + 1 > n) return -1;
    memcpy(out + len, mid, strlen(mid) + 1);
    len += strlen(mid);
    return shell_quote_append(out, n, &len, app_dir);
}

#define WATCH_NEEDLE "fieldkit --ssh-watch"
#define IDLE_STOP_FILE "ssh-idle-stopped"

/* Starts "fieldkit --ssh-watch" fully detached (own session, no inherited
 * descriptors) when there is something to watch (the idle stop, or Tor while remote
 * access is on), unless a watcher is already running.
 * Only async-signal-safe calls between fork and exec: the app may have threads. */
static void spawn_watch(const fk_config *cfg) {
    if (cfg->ssh_stop_after_idle <= 0 && !tor_marked(TOR_MARK_WANTED)) return;
    if (kill_cmdline_matching(WATCH_NEEDLE, 0) > 0) return;
    char exe[700], dir[512];
    snprintf(exe, sizeof exe, "%s/fieldkit", cfg->app_dir);
    snprintf(dir, sizeof dir, "%s", cfg->app_dir);
    char *argv[] = {exe, "--ssh-watch", "--app-dir", dir, NULL};
    pid_t p = fork();
    if (p < 0) return;
    if (p == 0) {
        setsid();
        if (fork() != 0) _exit(0);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execv(exe, argv);
        _exit(127);
    }
    waitpid(p, NULL, 0);
}

int sshd_start(const fk_config *cfg, char *err, size_t n) {
    if (!cfg->is_device) { snprintf(err, n, "SSH runs on the device only"); return -1; }
    char note[300];
    if (fk_state_path(IDLE_STOP_FILE, note, sizeof note) == 0) unlink(note);
    if (sshd_running()) { spawn_watch(cfg); return 0; }
    char root[256], keys[300], pidf[320];
    if (sshd_pick_stage_root(root, sizeof root)) {
        snprintf(err, n, "No safe place for SSH keys (/run, /var/run or /dev must be root-owned and not group/world-writable)");
        return -1;
    }
    snprintf(keys, sizeof keys, "%s/keys", root);
    snprintf(pidf, sizeof pidf, "%s/dropbear.pid", root);
    if (sshd_private_dir(root, err, n) || sshd_stage_keys(cfg->app_dir, keys, err, n)) return -1;
    char hostkey[700], dropbear[700], keygen[700], forced[1200], port[16];
    snprintf(hostkey, sizeof hostkey, "%s/ssh/hostkey_ed25519", cfg->app_dir);
    snprintf(dropbear, sizeof dropbear, "%s/bin/dropbear", cfg->app_dir);
    snprintf(keygen, sizeof keygen, "%s/bin/dropbearkey", cfg->app_dir);
    if (sshd_forced_command(cfg->app_dir, forced, sizeof forced)) { snprintf(err, n, "App folder path is too long"); return -1; }
    snprintf(port, sizeof port, "%d", cfg->ssh_port);
    if (access(hostkey, R_OK)) {
        char *kg[] = {keygen, "-t", "ed25519", "-f", hostkey, NULL};
        if (run_wait(kg)) { snprintf(err, n, "Could not create the SSH host key (%s)", keygen); return -1; }
    }
    unlink(pidf);
    /* dropbear forks into the background and writes its pid file. */
    char *db[] = {dropbear, "-p", port, "-s", "-g", "-D", keys, "-r", hostkey,
                  "-c", forced, "-P", pidf, NULL};
    if (run_wait(db)) { snprintf(err, n, "dropbear failed to start on port %s", port); return -1; }
    for (int i = 0; i < 20; i++) {
        if (sshd_running()) { spawn_watch(cfg); return 0; }
        usleep(100000);
    }
    snprintf(err, n, "dropbear did not start (port %s in use?)", port);
    return -1;
}

static int stop_calls;

int sshd_stop_calls_for_test(void) { return stop_calls; }

void sshd_stop(void) {
    stop_calls++;
    /* Tor follows SSH: every way of stopping SSH also closes the remote path. Clear
     * the intent first so the watcher doesn't restart Tor. */
    tor_mark(TOR_MARK_WANTED, 0);
    tor_stop();
    kill_cmdline_matching(WATCH_NEEDLE, SIGTERM);
    char pf[300];
    if (pid_path(pf, sizeof pf) == 0) {
        pid_t p = read_pid();
        if (p > 0) kill(p, SIGTERM);
        /* Established sessions too: hang up the logged shells first so each transcript
         * gets its footer, then stop the per-connection dropbear processes (forks of
         * the listener, recognisable by our pid-file argument). */
        if (kill_cmdline_matching("fieldkit --log-shell", SIGHUP) > 0) usleep(1500000);
        char needle[320];
        snprintf(needle, sizeof needle, "-P %s", pf);
        kill_cmdline_matching(needle, SIGTERM);
        char root[256];
        if (p > 0 && sshd_pick_stage_root(root, sizeof root) == 0 && sshd_chain_safe(root)) unlink(pf);
    }
    /* SSH started by hand after this counts as the user's, not remote access's. */
    tor_mark(TOR_MARK_STARTED_SSH, 0);
}

int fk_state_path(const char *name, char *out, size_t n) {
    char root[256], err[200];
    if (sshd_pick_stage_root(root, sizeof root) || sshd_private_dir(root, err, sizeof err)) return -1;
    snprintf(out, n, "%s/%s", root, name);
    return 0;
}

/* ---- who is connected, and stopping when nobody has been for a while ---- */

int sshd_connections(char ips[][48], int max_ips, int *n_ips) {
    if (n_ips) *n_ips = 0;
    char pf[300];
    pid_t listener = read_pid();
    if (!listener || pid_path(pf, sizeof pf)) return 0;
    /* Per-connection dropbear processes are forks of the listener (they carry our
     * pid-file argument). Every session also runs our forced command, so count
     * those too in case a dropbear build re-executes itself with other arguments. */
    char needle[320];
    snprintf(needle, sizeof needle, "-P %s", pf);
    pid_t pids[256];
    int found = procs_matching(needle, pids, 256), forks = 0;
    for (int i = 0; i < found; i++) if (pids[i] != listener) forks++;
    int shells = procs_matching("fieldkit --log-shell", pids, 256);
    for (int i = 0; i < shells && ips && n_ips && *n_ips < max_ips; i++) {
        char v[128];
        if (procs_environ_value(pids[i], "SSH_CLIENT", v, sizeof v)) continue;
        v[strcspn(v, " ")] = 0;
        if (!v[0]) continue;
        int dup = 0;
        for (int k = 0; k < *n_ips; k++) if (!strcmp(ips[k], v)) dup = 1;
        if (!dup) snprintf(ips[(*n_ips)++], 48, "%s", v);
    }
    return forks > shells ? forks : shells;
}

static long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int sshd_connections_cached(void) {
    static long at = -10000;
    static int n;
    long now = mono_ms();
    if (now - at >= 2000) { n = sshd_running() ? sshd_connections(NULL, 0, NULL) : 0; at = now; }
    return n;
}

int sshd_idle_expired(long now, long *idle_since, int connections, int minutes) {
    if (minutes <= 0) return 0;
    if (connections > 0) { *idle_since = now; return 0; }
    return now - *idle_since >= (long)minutes * 60;
}

/* Keeps counting while the device sleeps (a long sleep counts as idle). */
long fk_boot_seconds(void) {
    struct timespec ts;
#ifdef CLOCK_BOOTTIME
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) return ts.tv_sec;
#endif
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

int sshd_watch_main(const fk_config *cfg) {
    if (cfg->ssh_stop_after_idle <= 0 && !tor_marked(TOR_MARK_WANTED)) return 0;
    long since = fk_boot_seconds();
    while (sshd_running()) {
        tor_supervise_tick(cfg, fk_boot_seconds());
        if (cfg->ssh_stop_after_idle > 0 &&
            sshd_idle_expired(fk_boot_seconds(), &since, sshd_connections(NULL, 0, NULL), cfg->ssh_stop_after_idle)) {
            sshd_stop();
            char note[300];
            if (fk_state_path(IDLE_STOP_FILE, note, sizeof note) == 0) {
                FILE *f = fopen(note, "w");
                if (f) {
                    time_t t = time(NULL);
                    struct tm tm;
                    char when[32];
                    localtime_r(&t, &tm);
                    strftime(when, sizeof when, "%H:%M", &tm);
                    fprintf(f, "SSH turned itself off at %s after %d min with nobody connected.\n", when,
                            cfg->ssh_stop_after_idle);
                    fclose(f);
                }
            }
            return 0;
        }
        sleep(5);   /* short enough to see most one-off "ssh a30 cmd" sessions */
    }
    /* dropbear went away without sshd_stop (killed, crashed): Tor follows SSH, and
     * SSH started by hand later must count as the user's. */
    tor_mark(TOR_MARK_WANTED, 0);
    tor_stop();
    tor_mark(TOR_MARK_STARTED_SSH, 0);
    return 0;
}

int sshd_idle_stop_note(char *out, size_t n) {
    char note[300];
    if (fk_state_path(IDLE_STOP_FILE, note, sizeof note)) return -1;
    char *s = read_private_file(note);
    if (!s) return -1;
    s[strcspn(s, "\n")] = 0;
    snprintf(out, n, "%s", s);
    free(s);
    return 0;
}
