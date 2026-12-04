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
/* Fills time, time source and, when ni is given, the network fields. */
void log_context_fill(log_context *ctx, const netinfo *ni, const char *iface);
#endif
