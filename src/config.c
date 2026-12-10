#include "config.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static void trim(char *s) {
    char *p = s;
    while (isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void copy(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src);
}

char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap);
    size_t r;
    while (buf && (r = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += r;
        if (cap - n - 1 == 0) { cap *= 2; buf = realloc(buf, cap); }
    }
    fclose(f);
    if (!buf) return NULL;
    buf[n] = 0;
    if (len) *len = n;
    return buf;
}

int ini_parse(const char *text, ini_entry **out, int *n, char *err, size_t errlen) {
    int cap = 32, cnt = 0, lineno = 0;
    ini_entry *e = malloc(sizeof *e * cap);
    char section[64] = "";
    const char *p = text;
    *out = NULL; *n = 0;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[8192];
        lineno++;
        if (len >= sizeof line) { snprintf(err, errlen, "line %d: line is too long", lineno); free(e); return -1; }
        memcpy(line, p, len); line[len] = 0;
        p = nl ? nl + 1 : p + strlen(p);
        trim(line);
        if (!line[0] || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            char *end = strchr(line, ']');
            if (!end) { snprintf(err, errlen, "line %d: missing ']'", lineno); free(e); return -1; }
            *end = 0;
            copy(section, sizeof section, line + 1);
            trim(section);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) { snprintf(err, errlen, "line %d: expected key = value", lineno); free(e); return -1; }
        *eq = 0;
        if (cnt == cap) { cap *= 2; e = realloc(e, sizeof *e * cap); }
        ini_entry *it = &e[cnt++];
        copy(it->section, sizeof it->section, section);
        copy(it->key, sizeof it->key, line); trim(it->key);
        char *val = eq + 1;
        while (isspace((unsigned char)*val)) val++;
        if (strlen(val) >= sizeof it->value) { snprintf(err, errlen, "line %d: value is too long", lineno); free(e); return -1; }
        copy(it->value, sizeof it->value, val); trim(it->value);
        it->line = lineno;
    }
    *out = e; *n = cnt;
    return 0;
}

int ini_bool(const char *v, int *out) {
    static const char *yes[] = {"yes", "on", "true", "1"}, *no[] = {"no", "off", "false", "0"};
    for (int i = 0; i < 4; i++) {
        if (!strcasecmp(v, yes[i])) { *out = 1; return 0; }
        if (!strcasecmp(v, no[i])) { *out = 0; return 0; }
    }
    return -1;
}

static const char *btn_names[FK_BTN_COUNT] = {
    "up", "down", "left", "right", "a", "b", "x", "y",
    "l1", "l2", "r1", "r2", "start", "select", "menu"};
static const int btn_default[FK_BTN_COUNT] = {
    103, 108, 105, 106, 57, 29, 42, 56, 15, 18, 14, 20, 28, 97, 1};

void config_defaults(fk_config *c, int is_device) {
    static const char *quick[] = {"ls -la", "cd /mnt/SDCARD", "| less", "ip -4 addr", "nmap -h | less"};
    memset(c, 0, sizeof *c);
    c->is_device = is_device;
    c->rotation = 270;
#ifdef __APPLE__
    const char *desk_iface = "en0", *desk_shell = "/bin/zsh";
#else
    const char *desk_iface = "eth0", *desk_shell = "/bin/sh";
#endif
    copy(c->iface, sizeof c->iface, is_device ? "wlan0" : desk_iface);
    c->sessions_log = 1;
    c->ssh_port = 1337;
    c->ssh_stop_after_idle = 120;
    copy(c->ntp_server, sizeof c->ntp_server, "pool.ntp.org");
    copy(c->shell, sizeof c->shell, is_device ? "/bin/sh" : desk_shell);
    c->nquick = 5;
    for (int i = 0; i < 5; i++) copy(c->quick[i], sizeof c->quick[i], quick[i]);
    for (int i = 0; i < FK_BTN_COUNT; i++) c->keycode[i] = btn_default[i];
    c->grab_input = 1;
}

static int to_int(const char *v, int *out) {
    char *end;
    long x = strtol(v, &end, 10);
    if (!*v || *end) return -1;
    *out = (int)x;
    return 0;
}

int config_load(fk_config *c, const char *path, char *err, size_t errlen) {
    char *text = read_file(path, NULL);
    if (!text) return 0;
    ini_entry *e; int n;
    int rc = ini_parse(text, &e, &n, err, errlen);
    free(text);
    if (rc) return rc;
    for (int i = 0; i < n && rc == 0; i++) {
        const char *s = e[i].section, *k = e[i].key, *v = e[i].value;
        int bad = 0, iv;
        if (!strcmp(s, "display") && !strcmp(k, "rotation")) {
            bad = to_int(v, &iv) || (iv != 0 && iv != 90 && iv != 180 && iv != 270);
            if (!bad) c->rotation = iv;
        } else if (!strcmp(s, "network") && !strcmp(k, "interface")) {
            bad = strlen(v) >= sizeof c->iface || !*v;
            for (const char *q = v; *q && !bad; q++)
                if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || strchr("._-", *q))) bad = 1;
            if (!bad) copy(c->iface, sizeof c->iface, v);
        } else if (!strcmp(s, "logging") && !strcmp(k, "sessions")) {
            bad = ini_bool(v, &c->sessions_log);
        } else if (!strcmp(s, "ssh") && !strcmp(k, "port")) {
            bad = to_int(v, &iv) || iv < 1 || iv > 65535;
            if (!bad) c->ssh_port = iv;
        } else if (!strcmp(s, "ssh") && !strcmp(k, "keep_running")) {
            bad = ini_bool(v, &c->ssh_keep_running);
        } else if (!strcmp(s, "ssh") && !strcmp(k, "stop_after_idle")) {
            bad = to_int(v, &iv) || iv < 0 || iv > 10080;   /* up to a week */
            if (!bad) c->ssh_stop_after_idle = iv;
        } else if (!strcmp(s, "display") && !strcmp(k, "screen_off_after")) {
            bad = to_int(v, &iv) || iv < 0 || iv > 10080;
            if (!bad) c->screen_off_after = iv;
        } else if (!strcmp(s, "tor") && !strcmp(k, "start_with_app")) {
            bad = ini_bool(v, &c->tor_start_with_app);
        } else if (!strcmp(s, "time") && !strcmp(k, "ntp_server")) {
            bad = strlen(v) >= sizeof c->ntp_server;
            if (!bad) copy(c->ntp_server, sizeof c->ntp_server, v);
        } else if (!strcmp(s, "terminal") && !strcmp(k, "shell")) {
            bad = strlen(v) >= sizeof c->shell;
            if (!bad) copy(c->shell, sizeof c->shell, v);
        } else if (!strcmp(s, "quick")) {
            bad = to_int(k, &iv) || iv < 1 || iv > FK_MAX_QUICK || strlen(v) >= sizeof c->quick[0];
            if (!bad) {
                copy(c->quick[iv - 1], sizeof c->quick[0], v);
                if (iv > c->nquick) c->nquick = iv;
            }
        } else if (!strcmp(s, "buttons")) {
            for (int b = 0; b < FK_BTN_COUNT; b++)
                if (!strcmp(k, btn_names[b])) { bad = to_int(v, &iv); if (!bad) c->keycode[b] = iv; }
        } else if (!strcmp(s, "input") && !strcmp(k, "grab")) {
            bad = ini_bool(v, &c->grab_input);
        }
        if (bad) {
            snprintf(err, errlen, "%s line %d: bad value '%.60s' for %s", path, e[i].line, v, k);
            rc = -1;
        }
    }
    free(e);
    return rc;
}

static int write_all(int fd, const char *s, size_t n) {
    while (n) {
        ssize_t w = write(fd, s, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        s += w; n -= (size_t)w;
    }
    return 0;
}

int config_set_value(const char *path, const char *section, const char *key, const char *value,
                     char *err, size_t errlen) {
    size_t len = 0;
    char *text = read_file(path, &len);
    if (!text) {
        if (errno != ENOENT) { snprintf(err, errlen, "Could not read %s: %s", path, strerror(errno)); return -1; }
        text = calloc(1, 1);
        if (!text) { snprintf(err, errlen, "Out of memory"); return -1; }
        len = 0;
    }
    /* Find the key's line in [section] (rs..re, without the line ending), or where
     * the section's last non-blank line ends (ins). */
    char cur[64] = "";
    int in_sec = 0, have_sec = 0;
    size_t rs = 0, re = 0, ins = 0;
    int found = 0;
    for (size_t off = 0; off < len;) {
        const char *nl = memchr(text + off, '\n', len - off);
        size_t end = nl ? (size_t)(nl - text) : len, next = nl ? end + 1 : len;
        size_t cend = end > off && text[end - 1] == '\r' ? end - 1 : end;
        char line[512];
        size_t l = cend - off < sizeof line - 1 ? cend - off : sizeof line - 1;
        memcpy(line, text + off, l); line[l] = 0;
        trim(line);
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e) { *e = 0; copy(cur, sizeof cur, line + 1); trim(cur); }
            in_sec = !strcmp(cur, section);
            if (in_sec) { have_sec = 1; ins = next; }
        } else if (in_sec && line[0]) {
            ins = next;
            char *eq = line[0] != '#' && line[0] != ';' ? strchr(line, '=') : NULL;
            if (eq) {
                *eq = 0; trim(line);
                if (!strcmp(line, key)) { rs = off; re = cend; found = 1; break; }
            }
        }
        off = next;
    }
    size_t cap = len + strlen(section) + strlen(key) + strlen(value) + 16;
    char *out = malloc(cap);
    if (!out) { free(text); snprintf(err, errlen, "Out of memory"); return -1; }
    int n;
    int nl_before = len && text[len - 1] != '\n';
    if (found)
        n = snprintf(out, cap, "%.*s%s = %s%s", (int)rs, text, key, value, text + re);
    else if (have_sec)
        n = snprintf(out, cap, "%.*s%s%s = %s\n%s", (int)ins, text, ins == len && nl_before ? "\n" : "",
                     key, value, text + ins);
    else
        n = snprintf(out, cap, "%s%s%s[%s]\n%s = %s\n", text, nl_before ? "\n" : "", len ? "\n" : "",
                     section, key, value);
    free(text);

    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    unlink(tmp);
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    int rc = fd < 0 || write_all(fd, out, (size_t)n) || fsync(fd);
    int saved = errno;
    if (fd >= 0 && close(fd)) { rc = 1; saved = errno; }
    if (!rc && rename(tmp, path)) { rc = 1; saved = errno; }
    free(out);
    if (rc) {
        unlink(tmp);
        snprintf(err, errlen, "Could not save %s: %s", path, strerror(saved));
        return -1;
    }
    return 0;
}

int keymap_button_for_code(const fk_config *c, int code) {
    for (int b = 0; b < FK_BTN_COUNT; b++)
        if (c->keycode[b] == code) return b;
    return -1;
}

void fk_setup_env(const fk_config *c) {
    char v[2048];
    const char *old = getenv("PATH");
    snprintf(v, sizeof v, "%s/bin:%s", c->app_dir, old ? old : "/usr/bin:/bin");
    setenv("PATH", v, 1);
    setenv("FK_HOME", c->app_dir, 1);
    if (c->is_device) {
        snprintf(v, sizeof v, "%s/share/nmap", c->app_dir);
        setenv("NMAPDIR", v, 1);
        snprintf(v, sizeof v, "%s/share/ca-certificates.crt", c->app_dir);
        setenv("CURL_CA_BUNDLE", v, 1);
        snprintf(v, sizeof v, "%s/etc/profile", c->app_dir);
        setenv("ENV", v, 1);
        snprintf(v, sizeof v, "%s/share/terminfo", c->app_dir);
        setenv("TERMINFO", v, 1);
    }
}

char *read_private_file(const char *path) {
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    char *buf = NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (st.st_uid == 0 || st.st_uid == geteuid()) &&
        !(st.st_mode & (S_IWGRP | S_IWOTH)) && st.st_size < 65536) {
        buf = calloc(1, (size_t)st.st_size + 1);
        if (buf && read(fd, buf, (size_t)st.st_size) < 0) { free(buf); buf = NULL; }
    }
    close(fd);
    return buf;
}

int shell_quote_append(char *out, size_t n, size_t *len, const char *in) {
    size_t l = *len;
    if (l + 1 >= n) return -1;
    out[l++] = '\'';
    for (const char *p = in; *p; p++) {
        if (*p == '\'') {
            if (l + 4 >= n) return -1;
            memcpy(out + l, "'\\''", 4);
            l += 4;
        } else {
            if (l + 1 >= n) return -1;
            out[l++] = *p;
        }
    }
    if (l + 2 > n) return -1;
    out[l++] = '\'';
    out[l] = 0;
    *len = l;
    return 0;
}
