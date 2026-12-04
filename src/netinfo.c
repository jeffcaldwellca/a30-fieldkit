#include "netinfo.h"
#include "config.h"
#include "scope.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

static int safe_iface(const char *s) {
    if (!*s) return 0;
    for (; *s; s++) if (!isalnum((unsigned char)*s) && *s != '_' && *s != '.' && *s != '-') return 0;
    return 1;
}

int netinfo_parse_proc_route(const char *text, const char *iface, char *gw, size_t n) {
    const char *p = text;
    while (p && *p) {
        char name[32]; unsigned dest, g, flags;
        if (sscanf(p, "%31s %x %x %x", name, &dest, &g, &flags) == 4 && !strcmp(name, iface) && dest == 0 && g) {
            /* /proc/net/route stores addresses in host (little-endian) byte order */
            uint32_t ip = ((g & 0xFF) << 24) | ((g >> 8 & 0xFF) << 16) | ((g >> 16 & 0xFF) << 8) | (g >> 24);
            ip_str(ip, gw, n);
            return 0;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}

int netinfo_parse_wpa_status(const char *text, char *ssid, size_t n) {
    const char *p = text;
    while (p && *p) {
        if (!strncmp(p, "ssid=", 5)) {
            const char *e = strchr(p, '\n');
            size_t l = e ? (size_t)(e - p - 5) : strlen(p + 5);
            if (l >= n) l = n - 1;
            memcpy(ssid, p + 5, l); ssid[l] = 0;
            return 0;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    snprintf(ssid, n, "-");
    return -1;
}

int netinfo_parse_mac_route(const char *text, char *gw, size_t n) {
    const char *p = strstr(text, "gateway:");
    if (!p) return -1;
    p += 8;
    while (*p == ' ') p++;
    size_t l = strcspn(p, " \n");
    if (!l) return -1;
    if (l >= n) l = n - 1;
    memcpy(gw, p, l); gw[l] = 0;
    return 0;
}

static char *run_capture(const char *cmd) {
    FILE *f = popen(cmd, "r");
    if (!f) return NULL;
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    size_t r;
    while ((r = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += r;
        if (len + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
    }
    buf[len] = 0;
    pclose(f);
    return buf;
}

int netinfo_read(const char *iface, netinfo *ni) {
    memset(ni, 0, sizeof *ni);
    snprintf(ni->iface, sizeof ni->iface, "%s", iface);
    snprintf(ni->gateway, sizeof ni->gateway, "-");
    snprintf(ni->ssid, sizeof ni->ssid, "-");
    if (!safe_iface(iface)) return -1;
    struct ifaddrs *ifs, *it;
    if (getifaddrs(&ifs)) return -1;
    for (it = ifs; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET || strcmp(it->ifa_name, iface)) continue;
        ni->ip = ntohl(((struct sockaddr_in *)it->ifa_addr)->sin_addr.s_addr);
        uint32_t m = it->ifa_netmask ? ntohl(((struct sockaddr_in *)it->ifa_netmask)->sin_addr.s_addr) : 0;
        int p = 0;
        while (m & 0x80000000u) { p++; m <<= 1; }
        ni->prefix = p;
        break;
    }
    freeifaddrs(ifs);
    if (!ni->ip) return -1;
    char cmd[128];
#ifdef __linux__
    char *route = read_file("/proc/net/route", NULL);
    if (route) { netinfo_parse_proc_route(route, iface, ni->gateway, sizeof ni->gateway); free(route); }
    snprintf(cmd, sizeof cmd, "wpa_cli -i %s status 2>/dev/null", iface);
    char *st = run_capture(cmd);
    if (st) { netinfo_parse_wpa_status(st, ni->ssid, sizeof ni->ssid); free(st); }
#else
    snprintf(cmd, sizeof cmd, "route -n get default 2>/dev/null");
    char *rt = run_capture(cmd);
    if (rt) { netinfo_parse_mac_route(rt, ni->gateway, sizeof ni->gateway); free(rt); }
#endif
    return 0;
}

void netinfo_cidr_str(const netinfo *ni, char *out, size_t n) {
    if (!ni->ip) { if (n) out[0] = 0; return; }
    char a[20];
    ip_str(ni->ip, a, sizeof a);
    snprintf(out, n, "%s/%d", a, ni->prefix);
}
