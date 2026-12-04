#ifndef FK_TIMESRC_H
#define FK_TIMESRC_H
#include <stddef.h>
#include <time.h>
#include "netinfo.h"
#include "transcript.h"

typedef enum { TS_UNSYNCED, TS_NTP, TS_MANUAL, TS_SYSTEM } ts_kind;

void timesrc_init(int is_device);            /* Mac: TS_SYSTEM, device: TS_UNSYNCED */
ts_kind timesrc_kind(void);
void timesrc_label(char *out, size_t n);
/* Starts "<busybox> ntpd -n -q -p <server>" in the background (device only). */
int timesrc_ntp_start(const char *busybox, const char *server, int timeout_s);
/* -1 while running or idle, 0 when the last sync succeeded (now TS_NTP), 1 when it failed. */
int timesrc_ntp_poll(void);
int timesrc_ntp_running(void);
int timesrc_set_manual(const struct tm *tm, const char *busybox);
/* Shares the time source with SSH log-shells (separate processes). The file must be a
 * regular, non-symlink file owned by us/root and not writable by others, or it's ignored. */
int timesrc_save(const char *path);
void timesrc_load(const char *path);
/* Device: save/load at the shared location (/run/fieldkit/time-source). */
void timesrc_save_shared(void);
void timesrc_load_shared(void);
void timesrc_force_for_test(ts_kind k, const char *server);
/* Fills time, time source and, when ni is given, the network fields. */
void log_context_fill(log_context *ctx, const netinfo *ni, const char *iface);
#endif
