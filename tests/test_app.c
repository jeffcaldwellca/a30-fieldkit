/* Runs the real app headless (SDL dummy video driver). */
#include "t.h"
#include "../src/config.h"
#include "../src/transcript.h"
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }

static char *session_log(const char *app) {
    char d[300]; snprintf(d, sizeof d, "%s/logs/sessions", app);
    DIR *dir = opendir(d); if (!dir) return NULL;
    struct dirent *e; char *found = NULL;
    while ((e = readdir(dir))) if (strstr(e->d_name, "-device.log")) {
        char p[600]; snprintf(p, sizeof p, "%s/%s", d, e->d_name); found = read_file(p, NULL);
    }
    closedir(dir);
    return found;
}

static void sigterm_test(int sig) {
    char app[64]; strcpy(app, "/tmp/fk_app_XXXXXX"); mkdtemp(app);
    char conf[128]; snprintf(conf, sizeof conf, "%s/fieldkit.conf", app);
    FILE *f = fopen(conf, "w"); fputs("[terminal]\nshell = /bin/sh\n", f); fclose(f);
    pid_t pid = fork();
    if (pid == 0) {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        setenv("SDL_NO_SIGNAL_HANDLERS", "1", 1);   /* like the device backend: no SDL */
        execl("build/fieldkit", "fieldkit", "--app-dir", app, "--type", "sleep 300 & echo B''G:$!\r", (char *)NULL);
        _exit(127);
    }
    usleep(1500000);
    kill(pid, sig);
    int st = 0, exited = 0;
    long end = now_ms() + 5000;
    while (now_ms() < end) { if (waitpid(pid, &st, WNOHANG) == pid) { exited = 1; break; } usleep(20000); }
    if (!exited) { kill(pid, SIGKILL); waitpid(pid, &st, 0); }
    T_EQ_INT(exited, 1);
    char *log = session_log(app);
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "--- closed (");
    char *bg = strstr(log, "BG:");
    T_ASSERT(bg != NULL);
    pid_t job = (pid_t)atoi(bg + 3);
    usleep(300000);
    int alive = job > 0 && kill(job, 0) == 0;
    if (alive) kill(job, SIGKILL);
    T_EQ_INT(alive, 0);
    free(log);
    char c[200]; snprintf(c, sizeof c, "rm -rf '%s'", app); system(c);
}

TEST(app_sigterm_closes_logs_and_jobs) { sigterm_test(SIGTERM); }
TEST(app_sigint_closes_logs_and_jobs) { sigterm_test(SIGINT); }

TEST(app_session_log_not_inherited_by_shell) {
    char app[64]; strcpy(app, "/tmp/fk_app_XXXXXX"); mkdtemp(app);
    char conf[128]; snprintf(conf, sizeof conf, "%s/fieldkit.conf", app);
    FILE *f = fopen(conf, "w"); fputs("[terminal]\nshell = /bin/sh\n", f); fclose(f);
    pid_t pid = fork();
    if (pid == 0) {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        setenv("SDL_NO_SIGNAL_HANDLERS", "1", 1);
        execl("build/fieldkit", "fieldkit", "--app-dir", app, "--type",
              /* Count the shell's open handles on the session log: /proc on Linux, lsof
               * elsewhere. With neither, print a value the assertion rejects. */
              "if [ -d /proc/$$/fd ]; then n=$(ls -l /proc/$$/fd/ | grep -c 'device[.]log');"
              " elif command -v lsof >/dev/null; then n=$(lsof -p $$ -Fn | grep -c 'device[.]log');"
              " else n=no-tool; fi; echo LE''AK:$n\r", (char *)NULL);
        _exit(127);
    }
    usleep(2500000);
    kill(pid, SIGTERM);
    int st; waitpid(pid, &st, 0);
    char *log = session_log(app);
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "LEAK:0");
    free(log);
    char c[200]; snprintf(c, sizeof c, "rm -rf '%s'", app); system(c);
}

TEST(app_sets_umask_022) {
    char app[64]; strcpy(app, "/tmp/fk_app_XXXXXX"); mkdtemp(app);
    char conf[128]; snprintf(conf, sizeof conf, "%s/fieldkit.conf", app);
    FILE *f = fopen(conf, "w"); fputs("[terminal]\nshell = /bin/sh\n", f); fclose(f);
    pid_t pid = fork();
    if (pid == 0) {
        umask(0);
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        setenv("SDL_NO_SIGNAL_HANDLERS", "1", 1);
        execl("build/fieldkit", "fieldkit", "--app-dir", app, "--type", "echo MASK:$(umask)\r", (char *)NULL);
        _exit(127);
    }
    usleep(2000000);
    kill(pid, SIGTERM);
    int st; waitpid(pid, &st, 0);
    char *log = session_log(app);
    T_ASSERT(log != NULL);
    T_CONTAINS(log, "MASK:0022");
    free(log);
    char c[200]; snprintf(c, sizeof c, "rm -rf '%s'", app); system(c);
}
