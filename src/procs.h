#ifndef FK_PROCS_H
#define FK_PROCS_H
#include <sys/types.h>
/* Sends sig to every process in session sid (the shell started on a new pty is the
 * session leader, so this reaches background jobs in their own process groups too).
 * Returns how many processes were signalled. */
int kill_session(pid_t sid, int sig);
/* Linux: sends sig to every process (other than us) whose cmdline contains needle.
 * Returns how many were signalled; 0 where /proc is unavailable. */
int kill_cmdline_matching(const char *needle, int sig);
/* 1 if the child has exited, WITHOUT reaping it: its pid (and so its session id)
 * stays reserved as a zombie until waitpid(), so kill_session() can't hit a reused pid. */
int child_exited(pid_t pid);
/* A child environment built before fork (setenv after fork isn't safe once the
 * process has threads, e.g. SDL): ours with TERM replaced, plus extra "K=V" (which
 * override). Free the array (not the strings) after fork. */
char **build_child_env(const char *term, char *const extra[]);
#endif
