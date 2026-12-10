#ifndef FK_TOR_H
#define FK_TOR_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "config.h"

/* Tor's DataDirectory reaches ~8 MB and /run on the A30 is a 512 KB tmpfs, so the
 * cache and log live in this private (0700) folder instead. */
#define TOR_CACHE_ROOT "/tmp/fieldkit-tor"

typedef struct { char dir[300], data[320], hs[320], torrc[320], log[320], pid[320]; } tor_paths;
/* dir, hs, torrc and pid under <stage_root>/tor; data and log under cache_root. */
void tor_paths_for(const char *stage_root, const char *cache_root, tor_paths *p);
/* Tests: use dir instead of TOR_CACHE_ROOT. NULL restores it. */
void tor_cache_root_for_test(const char *dir);
/* Writes the torrc (0600): onion service to 127.0.0.1:<port>, no SOCKS port. */
int tor_write_torrc(const tor_paths *p, int port, char *err, size_t n);

typedef struct { int pct; char step[96]; int done; int clock_skew; } tor_progress;
/* Last complete "Bootstrapped N% (tag): Summary" line wins. NULL/empty/partial text
 * gives zeros. clock_skew is set if any line mentions "clock skew", "our clock is" or
 * "check your time" (any case). */
void tor_parse_log(const char *text, tor_progress *out);
/* First line of text must be exactly 56 chars of [a-z2-7] + ".onion" (trailing
 * whitespace ignored). 0 and copy to out if valid, else -1. */
int tor_onion_valid(const char *text, char *out, size_t n);
/* 1 if the loopback interface must be configured before Tor starts: it is down, or its
 * IPv4 address (host byte order, 0 if none) isn't 127.0.0.1. spruceOS leaves lo off. */
int tor_loopback_needs_setup(int up, uint32_t addr);
/* "via Tor" for loopback clients while Tor is on, else ip. */
void tor_client_label(const char *ip, int tor_on, char *out, size_t n);
/* 1: attempt a restart now (updates *last_try_s); -1: gave up (5 fails); 0: wait.
 * The caller (tor_supervise_tick) bumps *fails on every restart attempt and resets it
 * to 0 once the log shows Tor reached 100%, so a Tor that keeps dying before it
 * connects is given up on too. */
int tor_restart_due(long now_s, long *last_try_s, int *fails);
/* 1 if text (len bytes) is one client key: "descriptor:x25519:" + 52 base32 characters
 * ([A-Z2-7], either case), then only optional spaces, tabs, CR or LF. Else 0. */
int tor_auth_valid(const char *text, size_t len);
/* Copies the onion keys and *.auth client files from <app_dir>/tor/ into hs_dir (0700,
 * files 0600), refusing symlinks. 0 even when the card has no keys. -1 if any .auth
 * file isn't a valid client key: Tor would skip it and, with none left, let anyone in. */
int tor_stage_onion(const char *app_dir, const char *hs_dir, char *err, size_t n);
/* If the card has no secret key and hs_dir has one, copies the three onion files to
 * <app_dir>/tor/onion/. 0 on success or nothing to do. */
int tor_save_onion(const char *hs_dir, const char *app_dir);

/* Runtime markers (empty private files in the stage root, via fk_state_path). */
#define TOR_MARK_WANTED "tor-wanted"           /* remote access is meant to be on */
#define TOR_MARK_STARTED_SSH "tor-started-ssh" /* remote access is what started SSH */
#define TOR_NOTE "tor-note"                    /* message for --status / the connect screen */
void tor_mark(const char *name, int on);
int tor_marked(const char *name);
/* NULL deletes the note. tor_note gives 0 and the first line if a note exists. */
void tor_set_note(const char *text);
int tor_note(char *out, size_t n);

/* cmd is a NUL-separated argv of len bytes: 1 if an argument ends in "libexec/tor"
 * (the bundled wrapper) or argv[0] is "tor" or ends in "/tor". */
int tor_cmdline_is_tor(const char *cmd, size_t len);
/* 1 only if pid is a running tor (Linux /proc check). */
int tor_pid_is_tor(pid_t pid);
int tor_running(void);
/* Brings up lo (127.0.0.1/8) if needed, stages the onion keys, writes the torrc, clears
 * the old log and starts bin/tor (which daemonises), then waits up to 2 s for its pid
 * file. 0 if Tor is running. */
int tor_start(const fk_config *cfg, char *err, size_t n);
/* SIGTERM to the pid in the pid file, once it is confirmed to be tor; SIGKILL if it is
 * still there after 2 s. The pid file is removed only once tor has exited. */
void tor_stop(void);

typedef struct {
    int running, ready, pct, clock_skew;
    int wanted;       /* TOR_MARK_WANTED: with !running, the watcher is about to restart it */
    char onion[64];   /* validated address, or "" */
    char step[96];
    long elapsed_s;   /* seconds since the last successful start (boot clock); 0 if unknown */
    char note[200];
} tor_state;
/* ready = running && bootstrapped && onion[0]. The first time it sees ready, it
 * copies new onion keys back to the SD card. */
void tor_state_read(const fk_config *cfg, tor_state *st);
/* tor_state_read(), refreshed at most every 2 s (for the status bar). */
const tor_state *tor_state_cached(const fk_config *cfg);
/* Keeps Tor up while TOR_MARK_WANTED is set: restarts it at most once a minute and,
 * after 5 failed tries in a row, leaves a note and clears the mark. While Tor runs,
 * copies new onion keys back to the SD card. now_s: fk_boot_seconds().
 * Only the --ssh-watch process calls this: it is the one restart supervisor (it runs
 * whenever remote access is on). The app only reads tor_state_cached(). The attempt
 * count lives in the runtime folder, under the start lock, and remote_start resets it. */
void tor_supervise_tick(const fk_config *cfg, long now_s);
/* Failed restart tries in a row, as stored in the runtime folder (tests, --status). */
int tor_restart_fails(void);

/* Turns remote access on: resets the restart count, marks it wanted, starts SSH if
 * needed (remembering that it did), syncs the clock if unset, then starts Tor. 0 on
 * success, else err is set. */
int remote_start(const fk_config *cfg, char *err, size_t n);
/* Stops Tor, and SSH too if remote_start is what started it. */
void remote_stop(void);
#endif
