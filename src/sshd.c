#include "sshd.h"
#include "config.h"
#include "procs.h"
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

int sshd_pick_stage_root(char *out, size_t n) {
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

int sshd_start(const fk_config *cfg, char *err, size_t n) {
    if (!cfg->is_device) { snprintf(err, n, "SSH runs on the device only"); return -1; }
    if (sshd_running()) return 0;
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
        if (sshd_running()) return 0;
        usleep(100000);
    }
    snprintf(err, n, "dropbear did not start (port %s in use?)", port);
    return -1;
}

void sshd_stop(void) {
    char pf[300];
    if (pid_path(pf, sizeof pf)) return;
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

int fk_state_path(const char *name, char *out, size_t n) {
    char root[256], err[200];
    if (sshd_pick_stage_root(root, sizeof root) || sshd_private_dir(root, err, sizeof err)) return -1;
    snprintf(out, n, "%s/%s", root, name);
    return 0;
}
