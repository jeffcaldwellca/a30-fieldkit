#include "sysinfo.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sysinfo_parse_pmset(const char *text, int *pct, int *charging) {
    const char *p = strstr(text, "InternalBattery");
    if (!p) return -1;
    p = strchr(p, '\t');
    if (!p) return -1;
    int v;
    if (sscanf(p + 1, "%d%%", &v) != 1) return -1;
    *pct = v;
    *charging = strstr(p, "; charging") != NULL || strstr(p, "; charged") != NULL ||
                strstr(p, "; finishing charge") != NULL;
    return 0;
}

int sysinfo_parse_proc_wireless(const char *text, const char *iface, int *quality, int *dbm) {
    const char *p = text;
    size_t il = strlen(iface);
    while (p && *p) {
        while (*p == ' ') p++;
        if (!strncmp(p, iface, il) && p[il] == ':') {
            unsigned status;
            float q, lvl;
            if (sscanf(p + il + 1, "%x %f %f", &status, &q, &lvl) == 3) {
                *quality = (int)q;
                *dbm = (int)lvl;
                return 0;
            }
            return -1;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}

int sysinfo_bars(int q) {
    if (q <= 0) return 0;
    if (q < 20) return 1;
    if (q < 40) return 2;
    if (q < 55) return 3;
    return 4;
}

static int read_int(const char *path, int *out) {
    char *s = read_file(path, NULL);
    if (!s) return -1;
    *out = atoi(s);
    free(s);
    return 0;
}

void sysinfo_read(const char *iface, sysinfo *out) {
    out->battery = -1; out->charging = 0; out->wifi_bars = -1; out->wifi_dbm = 0;
#ifdef __linux__
    int v;
    if (read_int("/sys/class/power_supply/battery/capacity", &v) == 0) out->battery = v;
    char *st = read_file("/sys/class/power_supply/battery/status", NULL);
    if (st) { out->charging = !strncmp(st, "Charging", 8) || !strncmp(st, "Full", 4); free(st); }
    char *w = read_file("/proc/net/wireless", NULL);
    int q, dbm;
    if (w && sysinfo_parse_proc_wireless(w, iface, &q, &dbm) == 0) { out->wifi_bars = sysinfo_bars(q); out->wifi_dbm = dbm; }
    free(w);
#else
    (void)iface; (void)read_int;
    FILE *f = popen("pmset -g batt 2>/dev/null", "r");
    if (f) {
        char buf[1024];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        buf[n] = 0;
        pclose(f);
        int pct, ch;
        if (sysinfo_parse_pmset(buf, &pct, &ch) == 0) { out->battery = pct; out->charging = ch; }
    }
#endif
}
