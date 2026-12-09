#ifndef FK_TOR_H
#define FK_TOR_H
#include <stddef.h>

typedef struct { char dir[300], data[320], hs[320], torrc[320], log[320], pid[320]; } tor_paths;
/* Runtime files under <stage_root>/tor. */
void tor_paths_for(const char *stage_root, tor_paths *p);
/* Writes the torrc (0600): onion service to 127.0.0.1:<port>, no SOCKS port. */
int tor_write_torrc(const tor_paths *p, int port, char *err, size_t n);

typedef struct { int pct; char step[96]; int done; int clock_skew; } tor_progress;
/* Last complete "Bootstrapped N% (tag): Summary" line wins. NULL/empty/partial text
 * gives zeros. clock_skew is set if any line mentions "clock skew" (any case). */
void tor_parse_log(const char *text, tor_progress *out);
/* First line of text must be exactly 56 chars of [a-z2-7] + ".onion" (trailing
 * whitespace ignored). 0 and copy to out if valid, else -1. */
int tor_onion_valid(const char *text, char *out, size_t n);
/* "via Tor" for loopback clients while Tor is on, else ip. */
void tor_client_label(const char *ip, int tor_on, char *out, size_t n);
/* 1: attempt a restart now (updates *last_try_s); -1: gave up (5 fails); 0: wait.
 * The caller bumps *fails on a restart that doesn't yield a running Tor and resets
 * it to 0 once Tor reaches done. */
int tor_restart_due(long now_s, long *last_try_s, int *fails);
/* Copies the onion keys and *.auth client files from <app_dir>/tor/ into hs_dir (0700,
 * files 0600), refusing symlinks. 0 even when the card has no keys. */
int tor_stage_onion(const char *app_dir, const char *hs_dir, char *err, size_t n);
/* If the card has no secret key and hs_dir has one, copies the three onion files to
 * <app_dir>/tor/onion/. 0 on success or nothing to do. */
int tor_save_onion(const char *hs_dir, const char *app_dir);
#endif
