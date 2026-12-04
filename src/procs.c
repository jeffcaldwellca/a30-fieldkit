#include "procs.h"
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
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
