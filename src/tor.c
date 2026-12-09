#include "tor.h"
#include "sshd.h"
#include "transcript.h"
#include <dirent.h>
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

/* Copies one regular file (never a symlink) to dst as 0600. strict=0 makes a failed
 * chmod non-fatal (SD card filesystems may refuse it). 1 copied, 0 src missing,
 * -1 failed (err says which file). */
static int copy_regular(const char *src, const char *dst, const char *label, int strict, char *err, size_t n) {
    int in = open(src, O_RDONLY | O_NOFOLLOW);
    if (in < 0) {
        if (errno == ENOENT) return 0;
        if (errno == ELOOP) snprintf(err, n, "%s is a symlink; symlinks are not allowed", label);
        else snprintf(err, n, "Cannot read %s (%s)", label, strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(in, &st) || !S_ISREG(st.st_mode)) {
        close(in);
        snprintf(err, n, "%s is not a regular file", label);
        return -1;
    }
    unlink(dst);
    int out = open(dst, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (out < 0) { close(in); snprintf(err, n, "Cannot write %s", label); return -1; }
    char buf[4096];
    int ok = 1;
    for (;;) {
        ssize_t r = read(in, buf, sizeof buf);
        if (r < 0) { ok = 0; break; }
        if (r == 0) break;
        if (write(out, buf, (size_t)r) != r) { ok = 0; break; }
    }
    if (fchmod(out, 0600) && strict) ok = 0;
    close(in);
    close(out);
    if (!ok) { unlink(dst); snprintf(err, n, "Cannot copy %s", label); return -1; }
    return 1;
}

static const char *const onion_files[] = {"hs_ed25519_secret_key", "hs_ed25519_public_key", "hostname"};

int tor_stage_onion(const char *app_dir, const char *hs_dir, char *err, size_t n) {
    char src[700], dst[700], ac[700];
    if (sshd_private_dir(hs_dir, err, n)) return -1;
    for (size_t i = 0; i < 3; i++) {
        snprintf(src, sizeof src, "%s/tor/onion/%s", app_dir, onion_files[i]);
        snprintf(dst, sizeof dst, "%s/%s", hs_dir, onion_files[i]);
        unlink(dst);   /* the staged copy must match the card exactly */
        if (copy_regular(src, dst, onion_files[i], 1, err, n) < 0) return -1;
    }
    snprintf(ac, sizeof ac, "%s/authorized_clients", hs_dir);
    if (sshd_private_dir(ac, err, n)) return -1;
    /* Drop anything staged earlier so a client removed from the card loses access. */
    DIR *old = opendir(ac);
    if (old) {
        struct dirent *oe;
        while ((oe = readdir(old))) {
            char f[1100];
            if (!strcmp(oe->d_name, ".") || !strcmp(oe->d_name, "..")) continue;
            snprintf(f, sizeof f, "%s/%s", ac, oe->d_name);
            if (unlink(f)) { closedir(old); snprintf(err, n, "Cannot clear old %s", oe->d_name); return -1; }
        }
        closedir(old);
    }
    snprintf(src, sizeof src, "%s/tor/authorized_clients", app_dir);
    DIR *d = opendir(src);
    if (!d) return 0;
    struct dirent *e;
    int rc = 0;
    while (rc == 0 && (e = readdir(d))) {
        size_t len = strlen(e->d_name);
        if (len < 6 || strcmp(e->d_name + len - 5, ".auth") != 0) continue;
        char from[1100], to[1100];
        snprintf(from, sizeof from, "%s/%s", src, e->d_name);
        snprintf(to, sizeof to, "%s/%s", ac, e->d_name);
        if (copy_regular(from, to, e->d_name, 1, err, n) < 0) rc = -1;
    }
    closedir(d);
    return rc;
}

int tor_save_onion(const char *hs_dir, const char *app_dir) {
    char card_key[700], hs_key[700], dir[700], err[200];
    snprintf(card_key, sizeof card_key, "%s/tor/onion/%s", app_dir, onion_files[0]);
    snprintf(hs_key, sizeof hs_key, "%s/%s", hs_dir, onion_files[0]);
    struct stat st;
    if (lstat(card_key, &st) == 0) return 0;
    if (lstat(hs_key, &st) || !S_ISREG(st.st_mode)) return 0;
    snprintf(dir, sizeof dir, "%s/tor/onion", app_dir);
    if (mkdirs(dir)) return -1;
    int rc = 0;
    for (size_t i = 0; i < 3; i++) {
        char from[700], to[700];
        snprintf(from, sizeof from, "%s/%s", hs_dir, onion_files[i]);
        snprintf(to, sizeof to, "%s/%s", dir, onion_files[i]);
        if (copy_regular(from, to, onion_files[i], 0, err, sizeof err) < 0) rc = -1;
    }
    return rc;
}
