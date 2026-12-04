#include "timesrc.h"
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include "config.h"
#include "sshd.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static ts_kind kind = TS_SYSTEM;
static char ntp_server[128];
static pid_t ntp_pid;
static int ntp_result = -1;
static int is_dev;

void timesrc_init(int is_device) {
    is_dev = is_device;
    kind = is_device ? TS_UNSYNCED : TS_SYSTEM;
    ntp_pid = 0;
    ntp_result = -1;
}

ts_kind timesrc_kind(void) { return kind; }

void timesrc_label(char *out, size_t n) {
    switch (kind) {
    case TS_NTP: snprintf(out, n, "ntp %s", ntp_server); break;
    case TS_MANUAL: snprintf(out, n, "manual"); break;
    case TS_UNSYNCED: snprintf(out, n, "unsynced \xe2\x80\x94 device clock not verified"); break;
    default: snprintf(out, n, "system"); break;
    }
}

int timesrc_ntp_start(const char *busybox, const char *server, int timeout_s) {
    if (kind == TS_SYSTEM || ntp_pid > 0) return -1;
    snprintf(ntp_server, sizeof ntp_server, "%s", server);
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        /* Child: query once, then write the result to the hardware clock. */
        pid_t q = fork();
        if (q == 0) {
            execl(busybox, "busybox", "ntpd", "-n", "-q", "-p", server, (char *)NULL);
            _exit(127);
        }
        int st = 0;
        for (int i = 0; i < timeout_s * 10; i++) {
            if (waitpid(q, &st, WNOHANG) == q) {
                if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
                    pid_t h = fork();
                    if (h == 0) { execl(busybox, "busybox", "hwclock", "-w", (char *)NULL); _exit(127); }
                    if (h > 0) waitpid(h, NULL, 0);
                    _exit(0);
                }
                _exit(1);
            }
            usleep(100000);
        }
        kill(q, SIGKILL);
        waitpid(q, NULL, 0);
        _exit(1);
    }
    ntp_pid = pid;
    ntp_result = -1;
    return 0;
}

int timesrc_ntp_running(void) { return ntp_pid > 0; }

int timesrc_ntp_poll(void) {
    if (ntp_pid <= 0) return ntp_result;
    int st;
    if (waitpid(ntp_pid, &st, WNOHANG) != ntp_pid) return -1;
    ntp_pid = 0;
    ntp_result = (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : 1;
    if (ntp_result == 0) { kind = TS_NTP; if (is_dev) timesrc_save_shared(); }
    return ntp_result;
}

int timesrc_set_manual(const struct tm *tm, const char *busybox) {
    struct tm t = *tm;
    t.tm_isdst = -1;
    time_t secs = mktime(&t);
    if (secs == (time_t)-1) return -1;
    struct timeval tv = {secs, 0};
    if (settimeofday(&tv, NULL)) return -1;
    kind = TS_MANUAL;
    if (is_dev) timesrc_save_shared();
    pid_t h = fork();
    if (h == 0) { execl(busybox, "busybox", "hwclock", "-w", (char *)NULL); _exit(127); }
    if (h > 0) waitpid(h, NULL, 0);
    return 0;
}

void log_context_fill(log_context *ctx, const netinfo *ni, const char *iface) {
    memset(ctx, 0, sizeof *ctx);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(ctx->time_iso, sizeof ctx->time_iso, "%Y-%m-%dT%H:%M:%S%z", &tm);
    timesrc_label(ctx->time_source, sizeof ctx->time_source);
    snprintf(ctx->iface, sizeof ctx->iface, "%s", iface ? iface : "");
    if (ni) {
        netinfo_cidr_str(ni, ctx->ip_cidr, sizeof ctx->ip_cidr);
        snprintf(ctx->gateway, sizeof ctx->gateway, "%s", strcmp(ni->gateway, "-") ? ni->gateway : "");
        snprintf(ctx->ssid, sizeof ctx->ssid, "%s", strcmp(ni->ssid, "-") ? ni->ssid : "");
    }
}

/* The kernel's boot id ties the saved state to this boot (Linux); "-" elsewhere. */
static void boot_id(char *out, size_t n) {
    char *b = read_file("/proc/sys/kernel/random/boot_id", NULL);
    snprintf(out, n, "%s", b ? b : "-");
    out[strcspn(out, "\n")] = 0;
    free(b);
}

int timesrc_save(const char *path) {
    if (kind != TS_NTP && kind != TS_MANUAL) return -1;
    char id[64], text[256];
    boot_id(id, sizeof id);
    snprintf(text, sizeof text, "%s\n%s\n%s\n", id, kind == TS_NTP ? "ntp" : "manual", ntp_server);
    unlink(path);
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    ssize_t len = (ssize_t)strlen(text);
    int ok = write(fd, text, (size_t)len) == len && fchmod(fd, 0644) == 0;
    close(fd);
    return ok ? 0 : -1;
}

void timesrc_load(const char *path) {
    char *s = read_private_file(path);
    if (!s) return;
    char id[64], cur[64], k[16] = "", server[128] = "";
    if (sscanf(s, "%63[^\n]\n%15[^\n]\n%127[^\n]", id, k, server) >= 2) {
        boot_id(cur, sizeof cur);
        if (!strcmp(id, cur)) {
            if (!strcmp(k, "ntp")) { kind = TS_NTP; snprintf(ntp_server, sizeof ntp_server, "%s", server); }
            else if (!strcmp(k, "manual")) kind = TS_MANUAL;
        }
    }
    free(s);
}

void timesrc_force_for_test(ts_kind k, const char *server) {
    kind = k;
    snprintf(ntp_server, sizeof ntp_server, "%s", server ? server : "");
}

void timesrc_save_shared(void) {
    char p[300];
    if (fk_state_path("time-source", p, sizeof p) == 0) timesrc_save(p);
}

void timesrc_load_shared(void) {
    char p[300];
    if (fk_state_path("time-source", p, sizeof p) == 0) timesrc_load(p);
}
