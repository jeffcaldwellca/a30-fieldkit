#ifndef FK_SYSINFO_H
#define FK_SYSINFO_H
#include <stddef.h>

typedef struct {
    int battery;      /* percent, -1 unknown */
    int charging;     /* 1 charging or full on power */
    int wifi_bars;    /* 0-4, -1 unknown/no Wi-Fi */
    int wifi_dbm;     /* signal level, 0 unknown */
} sysinfo;

/* Reads battery (Linux power_supply, macOS pmset) and Wi-Fi signal (/proc/net/wireless). */
void sysinfo_read(const char *iface, sysinfo *out);
int sysinfo_parse_pmset(const char *text, int *pct, int *charging);
int sysinfo_parse_proc_wireless(const char *text, const char *iface, int *quality, int *dbm);
/* Link quality (out of 70) to 0-4 bars. */
int sysinfo_bars(int quality);
#endif
