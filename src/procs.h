#ifndef FK_PROCS_H
#define FK_PROCS_H
#include <sys/types.h>
/* Sends sig to every process in session sid (the shell started on a new pty is the
 * session leader, so this reaches background jobs in their own process groups too).
 * Returns how many processes were signalled. */
int kill_session(pid_t sid, int sig);
#endif
