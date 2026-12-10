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
/* Tests: sshd_pick_stage_root() returns dir (no chain check). NULL restores it. */
void sshd_stage_root_for_test(const char *dir);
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
/* Also stops Tor, the idle watcher and every open SSH session. */
void sshd_stop(void);
/* How many times sshd_stop() has run in this process (tests). */
int sshd_stop_calls_for_test(void);
/* Open SSH connections (Linux /proc). With ips, also the distinct client addresses,
 * at most max_ips, count in *n_ips. */
int sshd_connections(char ips[][48], int max_ips, int *n_ips);
/* sshd_connections(), re-checked at most every 2 s (for the status bar). */
int sshd_connections_cached(void);
/* 1 once nobody has been connected for `minutes` (0 = never); resets *idle_since
 * (seconds) whenever someone is. */
int sshd_idle_expired(long now, long *idle_since, int connections, int minutes);
/* Seconds since boot, counting while the device sleeps (CLOCK_BOOTTIME, else
 * CLOCK_MONOTONIC). Unaffected by clock changes such as an NTP sync. */
long fk_boot_seconds(void);
/* fieldkit --ssh-watch: started by sshd_start; stops SSH after [ssh] stop_after_idle
 * and keeps Tor running while remote access is on. When dropbear goes away, it also
 * stops Tor and clears the remote-access markers. */
int sshd_watch_main(const fk_config *cfg);
/* The message the watcher left when it last turned SSH off this boot; -1 if none. */
int sshd_idle_stop_note(char *out, size_t n);
#endif
