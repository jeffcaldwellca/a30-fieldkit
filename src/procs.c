#include "procs.h"
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

int kill_session(pid_t sid, int sig) {
    int n = 0;
    if (sid <= 1) return 0;
#ifdef __linux__
    DIR *d = opendir("/proc");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!isdigit((unsigned char)e->d_name[0])) continue;
            pid_t p = (pid_t)atoi(e->d_name);
            if (p > 1 && getsid(p) == sid && kill(p, sig) == 0) n++;
        }
        closedir(d);
        return n;
    }
#endif
    /* macOS (and Linux without /proc): walk the pid space. */
    for (pid_t p = 2; p < 100000; p++)
        if (getsid(p) == sid && kill(p, sig) == 0) n++;
    return n;
}

int kill_cmdline_matching(const char *needle, int sig) {
    int n = 0;
#ifdef __linux__
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid_t p = (pid_t)atoi(e->d_name);
        if (p <= 1 || p == getpid()) continue;
        char path[64], cmd[1024];
        snprintf(path, sizeof path, "/proc/%d/cmdline", (int)p);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        ssize_t r = read(fd, cmd, sizeof cmd - 1);
        close(fd);
        if (r <= 0) continue;
        for (ssize_t i = 0; i < r; i++) if (!cmd[i]) cmd[i] = ' ';
        cmd[r] = 0;
        if (strstr(cmd, needle) && kill(p, sig) == 0) n++;
    }
    closedir(d);
#else
    (void)needle; (void)sig;
#endif
    return n;
}

int child_exited(pid_t pid) {
    siginfo_t si;
    memset(&si, 0, sizeof si);
    return waitid(P_PID, (id_t)pid, &si, WEXITED | WNOHANG | WNOWAIT) == 0 && si.si_pid == pid;
}

extern char **environ;

char **build_child_env(const char *term, char *const extra[]) {
    int n = 0, ne = 0;
    while (environ[n]) n++;
    while (extra && extra[ne]) ne++;
    char **env = calloc((size_t)(n + ne + 2), sizeof *env);
    if (!env) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (term && !strncmp(environ[i], "TERM=", 5)) continue;
        int overridden = 0;
        for (int j = 0; j < ne; j++) {
            const char *eq = strchr(extra[j], '=');
            if (eq && !strncmp(environ[i], extra[j], (size_t)(eq - extra[j] + 1))) overridden = 1;
        }
        if (!overridden) env[k++] = environ[i];
    }
    if (term) env[k++] = (char *)term;
    for (int j = 0; j < ne; j++) env[k++] = extra[j];
    env[k] = NULL;
    return env;
}
