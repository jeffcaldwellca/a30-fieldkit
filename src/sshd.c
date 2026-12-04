#include "sshd.h"
#include "config.h"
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

#define STAGE_DIR "/tmp/fieldkit-ssh"
#define PID_FILE STAGE_DIR "/dropbear.pid"

static int has_key_line(const char *text) {
    for (const char *p = text; p && *p;) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '\n' && *p != '#') return 1;
        p = strchr(p, '\n');
        if (p) p++;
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
    if (mkdir(stage_dir, 0700) && errno != EEXIST) { snprintf(err, n, "Cannot create %s", stage_dir); free(keys); return -1; }
    /* Refuse a pre-existing path we don't own or that isn't a real directory (e.g. a
     * symlink planted in /tmp), so nobody else can supply or swap the staged keys. */
    struct stat st;
    if (lstat(stage_dir, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || chmod(stage_dir, 0700)) {
        snprintf(err, n, "%s is not a private directory; remove it and try again", stage_dir);
        free(keys);
        return -1;
    }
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

static pid_t read_pid(void) {
    char *s = read_file(PID_FILE, NULL);
    pid_t p = s ? (pid_t)atoi(s) : 0;
    free(s);
    return p;
}

int sshd_running(void) {
    pid_t p = read_pid();
    return p > 0 && kill(p, 0) == 0;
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

int sshd_start(const fk_config *cfg, char *err, size_t n) {
    if (!cfg->is_device) { snprintf(err, n, "SSH runs on the device only"); return -1; }
    if (sshd_running()) return 0;
    if (sshd_stage_keys(cfg->app_dir, STAGE_DIR, err, n)) return -1;
    char hostkey[700], dropbear[700], keygen[700], forced[800], port[16];
    snprintf(hostkey, sizeof hostkey, "%s/ssh/hostkey_ed25519", cfg->app_dir);
    snprintf(dropbear, sizeof dropbear, "%s/bin/dropbear", cfg->app_dir);
    snprintf(keygen, sizeof keygen, "%s/bin/dropbearkey", cfg->app_dir);
    snprintf(forced, sizeof forced, "%s/fieldkit --log-shell --app-dir %s", cfg->app_dir, cfg->app_dir);
    snprintf(port, sizeof port, "%d", cfg->ssh_port);
    if (access(hostkey, R_OK)) {
        char *kg[] = {keygen, "-t", "ed25519", "-f", hostkey, NULL};
        if (run_wait(kg)) { snprintf(err, n, "Could not create the SSH host key (%s)", keygen); return -1; }
    }
    unlink(PID_FILE);
    /* dropbear forks into the background and writes its pid file. */
    char *db[] = {dropbear, "-p", port, "-s", "-g", "-D", STAGE_DIR, "-r", hostkey,
                  "-c", forced, "-P", PID_FILE, NULL};
    if (run_wait(db)) { snprintf(err, n, "dropbear failed to start on port %s", port); return -1; }
    for (int i = 0; i < 20; i++) {
        if (sshd_running()) return 0;
        usleep(100000);
    }
    snprintf(err, n, "dropbear did not start (port %s in use?)", port);
    return -1;
}

void sshd_stop(void) {
    pid_t p = read_pid();
    if (p > 0) kill(p, SIGTERM);
    unlink(PID_FILE);
}
