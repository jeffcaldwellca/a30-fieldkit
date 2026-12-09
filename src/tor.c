#include "tor.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif

void tor_paths_for(const char *root, tor_paths *p) {
    snprintf(p->dir, sizeof p->dir, "%s/tor", root);
    snprintf(p->data, sizeof p->data, "%s/data", p->dir);
    snprintf(p->hs, sizeof p->hs, "%s/hs", p->dir);
    snprintf(p->torrc, sizeof p->torrc, "%s/torrc", p->dir);
    snprintf(p->log, sizeof p->log, "%s/tor.log", p->dir);
    snprintf(p->pid, sizeof p->pid, "%s/tor.pid", p->dir);
}

int tor_write_torrc(const tor_paths *p, int port, char *err, size_t n) {
    char buf[2048];
    int len = snprintf(buf, sizeof buf,
        "SocksPort 0\n"
        "DataDirectory %s\n"
        "HiddenServiceDir %s\n"
        "HiddenServicePort %d 127.0.0.1:%d\n"
        "HiddenServiceSingleHopMode 1\n"
        "HiddenServiceNonAnonymousMode 1\n"
        "Log notice file %s\n"
        "PidFile %s\n"
        "RunAsDaemon 1\n",
        p->data, p->hs, port, port, p->log, p->pid);
    if (len < 0 || len >= (int)sizeof buf) { snprintf(err, n, "Tor config is too long"); return -1; }
    unlink(p->torrc);
    int fd = open(p->torrc, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    if (fd < 0) { snprintf(err, n, "Cannot write %s", p->torrc); return -1; }
    int ok = write(fd, buf, len) == len;
    if (fchmod(fd, 0600)) ok = 0;
    close(fd);
    if (!ok) { snprintf(err, n, "Cannot write %s", p->torrc); return -1; }
    return 0;
}

static int has_clock_skew(const char *s, size_t len) {
    static const char key[] = "clock skew";
    for (size_t i = 0; i + sizeof key - 1 <= len; i++)
        if (strncasecmp(s + i, key, sizeof key - 1) == 0) return 1;
    return 0;
}

/* Parses "Bootstrapped N% (tag): Summary" in one line; 1 on a complete match. */
static int parse_bootstrap(const char *line, size_t len, int *pct, char *step, size_t n) {
    char tmp[512];
    if (len >= sizeof tmp) len = sizeof tmp - 1;
    memcpy(tmp, line, len);
    tmp[len] = 0;
    const char *b = strstr(tmp, "Bootstrapped ");
    if (!b) return 0;
    b += strlen("Bootstrapped ");
    if (!isdigit((unsigned char)*b)) return 0;
    char *end;
    long v = strtol(b, &end, 10);
    if (*end != '%' || v < 0 || v > 100) return 0;
    const char *q = end + 1;
    if (*q != ' ' || q[1] != '(') return 0;
    q = strstr(q, "): ");
    if (!q) return 0;
    q += 3;
    size_t sl = strlen(q);
    while (sl && isspace((unsigned char)q[sl - 1])) sl--;
    if (!sl) return 0;
    *pct = (int)v;
    snprintf(step, n, "%.*s", (int)sl, q);
    return 1;
}

void tor_parse_log(const char *text, tor_progress *out) {
    memset(out, 0, sizeof *out);
    if (!text) return;
    for (const char *p = text; *p;) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (has_clock_skew(p, len)) out->clock_skew = 1;
        int pct;
        char step[96];
        if (parse_bootstrap(p, len, &pct, step, sizeof step)) {
            out->pct = pct;
            snprintf(out->step, sizeof out->step, "%s", step);
        }
        if (!nl) break;
        p = nl + 1;
    }
    out->done = out->pct == 100;
}

int tor_onion_valid(const char *text, char *out, size_t n) {
    if (!text) return -1;
    size_t len = strcspn(text, "\n");
    while (len && isspace((unsigned char)text[len - 1])) len--;
    if (len != 56 + 6 || memcmp(text + 56, ".onion", 6) != 0) return -1;
    for (int i = 0; i < 56; i++) {
        char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'))) return -1;
    }
    if (n < len + 1) return -1;
    memcpy(out, text, len);
    out[len] = 0;
    return 0;
}

void tor_client_label(const char *ip, int tor_on, char *out, size_t n) {
    if (tor_on && (!strcmp(ip, "127.0.0.1") || !strcmp(ip, "::1"))) snprintf(out, n, "via Tor");
    else snprintf(out, n, "%s", ip);
}

int tor_restart_due(long now_s, long *last_try_s, int *fails) {
    if (*fails >= 5) return -1;
    if (now_s - *last_try_s >= 60) { *last_try_s = now_s; return 1; }
    return 0;
}
