#ifndef FK_SSHD_H
#define FK_SSHD_H
#include <stddef.h>
#include "config.h"

/* Creates path (0700) or accepts an existing real directory owned by us; refuses anything else. */
int sshd_private_dir(const char *path, char *err, size_t n);
/* 1 if every directory from path up to / is owned by root or us and not group/other
 * writable (the rule dropbear applies above authorized_keys). */
int sshd_chain_safe(const char *path);
/* Picks the private runtime folder (e.g. /run/fieldkit) whose parent chain is safe. */
int sshd_pick_stage_root(char *out, size_t n);
#include <sys/types.h>
/* Pid from a regular, non-symlink file owned by us/root and not group/other writable; else 0. */
pid_t sshd_read_pid_file(const char *path);
/* 1 only if pid is a running dropbear (Linux /proc check). */
int sshd_pid_is_dropbear(pid_t pid);
/* Path of a runtime state file in the private, boot-cleared folder (/run/fieldkit). */
int fk_state_path(const char *name, char *out, size_t n);
int sshd_stage_keys(const char *app_dir, const char *stage_dir, char *err, size_t n);
/* Dropbear's forced command (run by the login shell), with paths shell-quoted. */
int sshd_forced_command(const char *app_dir, char *out, size_t n);
int sshd_start(const fk_config *cfg, char *err, size_t n);
int sshd_running(void);
void sshd_stop(void);
#endif
