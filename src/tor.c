#include "tor.h"
#include "sshd.h"
#include "timesrc.h"
#include "transcript.h"
#include <dirent.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#endif

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif

void tor_paths_for(const char *root, const char *cache_root, tor_paths *p) {
    snprintf(p->dir, sizeof p->dir, "%s/tor", root);
    snprintf(p->data, sizeof p->data, "%s/data", cache_root);
    snprintf(p->hs, sizeof p->hs, "%s/hs", p->dir);
    snprintf(p->torrc, sizeof p->torrc, "%s/torrc", p->dir);
    snprintf(p->log, sizeof p->log, "%s/tor.log", cache_root);
    snprintf(p->pid, sizeof p->pid, "%s/tor.pid", p->dir);
}

static char cache_override[256];

void tor_cache_root_for_test(const char *dir) {
    snprintf(cache_override, sizeof cache_override, "%s", dir ? dir : "");
}

static const char *cache_root(void) { return cache_override[0] ? cache_override : TOR_CACHE_ROOT; }

/* Paths for this boot's runtime folder; -1 if there is no safe one. */
static int current_paths(tor_paths *p) {
    char root[256];
    if (sshd_pick_stage_root(root, sizeof root)) return -1;
    tor_paths_for(root, cache_root(), p);
    return 0;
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

/* Tor's clock warnings: "clock skew" (NETINFO), and "Our clock is ... behind/ahead"
 * and "check your time" (consensus time). Any case. */
static int has_clock_skew(const char *s, size_t len) {
    static const char *const keys[] = {"clock skew", "our clock is", "check your time"};
    for (size_t k = 0; k < sizeof keys / sizeof *keys; k++) {
        size_t kl = strlen(keys[k]);
        for (size_t i = 0; i + kl <= len; i++)
            if (strncasecmp(s + i, keys[k], kl) == 0) return 1;
    }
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

int tor_loopback_needs_setup(int up, uint32_t addr) {
    return !up || addr != 0x7f000001u;
}

/* Device: the onion service forwards to 127.0.0.1, so lo must be up with that address.
 * Same as "ip addr add 127.0.0.1/8 dev lo; ip link set lo up", without a shell. lo is
 * left up when Tor stops (harmless; a reboot clears it). 0 if lo is ready. */
static int loopback_up(void) {
#ifdef __linux__
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct ifreq fl, ad;
    memset(&fl, 0, sizeof fl);
    snprintf(fl.ifr_name, IFNAMSIZ, "lo");
    ad = fl;
    int rc = -1;
    if (ioctl(s, SIOCGIFFLAGS, &fl) == 0) {
        uint32_t addr = 0;
        if (ioctl(s, SIOCGIFADDR, &ad) == 0 && ad.ifr_addr.sa_family == AF_INET)
            addr = ntohl(((struct sockaddr_in *)&ad.ifr_addr)->sin_addr.s_addr);
        if (!tor_loopback_needs_setup((fl.ifr_flags & IFF_UP) != 0, addr)) {
            rc = 0;
        } else {
            struct ifreq r;
            memset(&r, 0, sizeof r);
            snprintf(r.ifr_name, IFNAMSIZ, "lo");
            struct sockaddr_in *sin = (struct sockaddr_in *)&r.ifr_addr;
            sin->sin_family = AF_INET;
            sin->sin_addr.s_addr = htonl(0x7f000001u);
            if (ioctl(s, SIOCSIFADDR, &r) == 0) {
                sin->sin_addr.s_addr = htonl(0xff000000u);
                if (ioctl(s, SIOCSIFNETMASK, &r) == 0) {
                    fl.ifr_flags |= IFF_UP | IFF_RUNNING;
                    if (ioctl(s, SIOCSIFFLAGS, &fl) == 0) rc = 0;
                }
            }
        }
    }
    close(s);
    return rc;
#else
    return 0;
#endif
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

int tor_auth_valid(const char *text, size_t len) {
    static const char pre[] = "descriptor:x25519:";
    size_t pl = sizeof pre - 1;
    if (!text || len < pl + 52 || memcmp(text, pre, pl) != 0) return 0;
    for (size_t i = pl; i < pl + 52; i++) {
        char c = text[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'))) return 0;
    }
    for (size_t i = pl + 52; i < len; i++) {
        char c = text[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return 0;
    }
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
        if (copy_regular(from, to, e->d_name, 1, err, n) < 0) { rc = -1; break; }
        /* Validate the staged copy (a private regular file, read exactly as Tor will). */
        size_t sz = 0;
        char *text = read_file(to, &sz);
        int ok = text && tor_auth_valid(text, sz);
        free(text);
        if (!ok) {
            unlink(to);
            snprintf(err, n, "tor/authorized_clients/%s isn't a valid client key "
                     "(expected descriptor:x25519:<52 base32 characters>)", e->d_name);
            rc = -1;
        }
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

/* ---- markers and note ---- */

void tor_mark(const char *name, int on) {
    char path[300];
    if (fk_state_path(name, path, sizeof path)) return;
    if (!on) { unlink(path); return; }
    int fd = open(path, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) close(fd);
}

int tor_marked(const char *name) {
    char path[300];
    struct stat st;
    if (fk_state_path(name, path, sizeof path)) return 0;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

void tor_set_note(const char *text) {
    char path[300];
    if (fk_state_path(TOR_NOTE, path, sizeof path)) return;
    unlink(path);
    if (!text) return;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    size_t len = strlen(text);
    if (write(fd, text, len) != (ssize_t)len || write(fd, "\n", 1) != 1) { close(fd); unlink(path); return; }
    close(fd);
}

int tor_note(char *out, size_t n) {
    char path[300];
    if (n) out[0] = 0;
    if (fk_state_path(TOR_NOTE, path, sizeof path)) return -1;
    char *s = read_private_file(path);
    if (!s) return -1;
    s[strcspn(s, "\n")] = 0;
    snprintf(out, n, "%s", s);
    free(s);
    return 0;
}

/* ---- the tor process ---- */

int tor_cmdline_is_tor(const char *cmd, size_t len) {
    static const char wrapped[] = "libexec/tor";
    size_t wl = sizeof wrapped - 1;
    for (size_t i = 0, arg = 0; i < len; arg++) {
        const char *a = cmd + i;
        size_t al = strnlen(a, len - i);
        if (al >= wl && memcmp(a + al - wl, wrapped, wl) == 0) return 1;
        if (arg == 0 && ((al == 3 && memcmp(a, "tor", 3) == 0) || (al >= 4 && memcmp(a + al - 4, "/tor", 4) == 0)))
            return 1;
        i += al + 1;
    }
    return 0;
}

int tor_pid_is_tor(pid_t pid) {
#ifdef __linux__
    char path[64], cmd[1024];
    snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t r = read(fd, cmd, sizeof cmd);
    close(fd);
    return r > 0 && tor_cmdline_is_tor(cmd, (size_t)r);
#else
    (void)pid;
    return 0;
#endif
}

/* Pid of our running tor (pid file read like dropbear's, then confirmed); 0 if none. */
static pid_t tor_pid(const tor_paths *p) {
    pid_t pid = sshd_read_pid_file(p->pid);
    return pid && tor_pid_is_tor(pid) ? pid : 0;
}

int tor_running(void) {
    tor_paths p;
    return current_paths(&p) == 0 && tor_pid(&p) > 0;
}

/* Runs argv in its own session with no inherited descriptors (tor daemonises and must
 * outlive the app without holding its files) and waits for it. Only async-signal-safe
 * calls between fork and exec: the app may have threads. */
static int run_detached_wait(char *const argv[]) {
    pid_t c = fork();
    if (c < 0) return -1;
    if (c == 0) {
        setsid();
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execv(argv[0], argv);
        _exit(127);
    }
    int st;
    if (waitpid(c, &st, 0) != c) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* The app and the --ssh-watch process may both start or stop Tor; they take turns on
 * this lock so neither clears the other's pid file or log mid-start, and a stop waits
 * for a start in progress. Returns the locked fd, or -1. */
static int lock_start(const tor_paths *p) {
    char lockp[340];
    snprintf(lockp, sizeof lockp, "%s/start.lock", p->dir);
    int lk = open(lockp, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lk < 0) return -1;
    if (flock(lk, LOCK_EX)) { close(lk); return -1; }
    return lk;
}

/* Small private files in <stage>/tor, written whole (unlink + O_EXCL). */
static void put_state(const tor_paths *p, const char *name, const char *text) {
    char path[340];
    snprintf(path, sizeof path, "%s/%s", p->dir, name);
    unlink(path);
    if (!text) return;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    size_t len = strlen(text);
    if (write(fd, text, len) != (ssize_t)len) { close(fd); unlink(path); return; }
    close(fd);
}

static char *get_state(const tor_paths *p, const char *name) {
    char path[340];
    snprintf(path, sizeof path, "%s/%s", p->dir, name);
    return read_private_file(path);
}

#define START_FILE "started"          /* fk_boot_seconds() at the last successful start */
#define RESTART_FILE "restart-state"  /* "<last try> <fails>", boot seconds */

/* Everything tor_start does once it holds the start lock. */
static int start_locked(const fk_config *cfg, const tor_paths *p, char *err, size_t n) {
    if (!cfg->is_device) { snprintf(err, n, "Tor runs on the device only"); return -1; }
    if (tor_pid(p)) return 0;   /* someone else started it while we waited */
    if (loopback_up()) { snprintf(err, n, "Couldn't bring up the loopback interface (lo), which Tor needs"); return -1; }
    if (sshd_private_dir(cache_root(), err, n) || sshd_private_dir(p->data, err, n)) return -1;
    if (tor_stage_onion(cfg->app_dir, p->hs, err, n)) return -1;
    if (tor_write_torrc(p, cfg->ssh_port, err, n)) return -1;
    /* An earlier run's "Bootstrapped 100%" must never read as ready. */
    if (unlink(p->log) && errno != ENOENT) { snprintf(err, n, "Cannot clear the old Tor log %s", p->log); return -1; }
    unlink(p->pid);
    put_state(p, START_FILE, NULL);
    char exe[700], torrc[320];
    snprintf(exe, sizeof exe, "%s/bin/tor", cfg->app_dir);
    snprintf(torrc, sizeof torrc, "%s", p->torrc);
    char *argv[] = {exe, "-f", torrc, NULL};
    /* RunAsDaemon: tor forks, writes its pid file and the first process exits. */
    int rc = run_detached_wait(argv);
    if (rc) { snprintf(err, n, "Tor failed to start (exit %d); see %s", rc, p->log); return -1; }
    for (int i = 0; i < 20; i++) {
        if (tor_pid(p)) {
            char v[32];
            snprintf(v, sizeof v, "%ld\n", fk_boot_seconds());
            put_state(p, START_FILE, v);
            return 0;
        }
        usleep(100000);
    }
    snprintf(err, n, "Tor did not start; see %s", p->log);
    return -1;
}

/* Picks the paths, makes sure the private folders exist and takes the start lock.
 * The locked fd, or -1 with err set. */
static int prepare_and_lock(tor_paths *p, char *err, size_t n) {
    char root[256];
    if (sshd_pick_stage_root(root, sizeof root)) {
        snprintf(err, n, "No safe place for Tor's files (/run, /var/run or /dev must be root-owned and not group/world-writable)");
        return -1;
    }
    tor_paths_for(root, cache_root(), p);
    if (sshd_private_dir(root, err, n) || sshd_private_dir(p->dir, err, n)) return -1;
    int lk = lock_start(p);
    if (lk < 0) snprintf(err, n, "Cannot lock %s/start.lock", p->dir);
    return lk;
}

int tor_start(const fk_config *cfg, char *err, size_t n) {
    if (!cfg->is_device) { snprintf(err, n, "Tor runs on the device only"); return -1; }
    tor_paths p;
    int lk = prepare_and_lock(&p, err, n);
    if (lk < 0) return -1;
    int rc = start_locked(cfg, &p, err, n);
    close(lk);
    return rc;
}

void tor_stop(void) {
    tor_paths p;
    if (current_paths(&p)) return;
    struct stat st;
    if (lstat(p.dir, &st)) return;      /* Tor hasn't been started this boot */
    int lk = lock_start(&p);           /* -1 still stops; it just can't wait */
    pid_t pid = tor_pid(&p);
    if (pid > 0) {
        kill(pid, SIGTERM);
        /* Give it a moment to let go of its data directory, so a quick restart works. */
        for (int i = 0; i < 20 && tor_pid_is_tor(pid); i++) usleep(100000);
        if (tor_pid_is_tor(pid)) {   /* still tor after 2 s (checked again right before the signal) */
            kill(pid, SIGKILL);
            for (int i = 0; i < 10 && tor_pid_is_tor(pid); i++) usleep(100000);
        }
        /* The pid file stays until tor is gone, so a later stop can still find it. */
        if (!tor_pid_is_tor(pid)) unlink(p.pid);
    }
    put_state(&p, START_FILE, NULL);
    if (lk >= 0) close(lk);
}

/* ---- state for the UI ---- */

/* The last 256 KB of Tor's log (the newest bootstrap line is what counts). */
static char *read_log_tail(const char *path) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    char *buf = NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        off_t want = st.st_size > 262144 ? 262144 : st.st_size;
        buf = calloc(1, (size_t)want + 1);
        if (buf && (lseek(fd, st.st_size - want, SEEK_SET) < 0 || read(fd, buf, (size_t)want) < 0)) {
            free(buf);
            buf = NULL;
        }
    }
    close(fd);
    return buf;
}

static void read_progress(const char *log, tor_progress *g) {
    char *text = read_log_tail(log);
    tor_parse_log(text, g);
    free(text);
}

void tor_state_read(const fk_config *cfg, tor_state *st) {
    static int was_ready;
    memset(st, 0, sizeof *st);
    tor_note(st->note, sizeof st->note);
    st->wanted = tor_marked(TOR_MARK_WANTED);
    tor_paths p;
    if (current_paths(&p)) return;
    st->running = tor_pid(&p) > 0;
    char *started = get_state(&p, START_FILE);
    if (started) {
        char *end;
        long t0 = strtol(started, &end, 10), now = fk_boot_seconds();
        if (end != started && t0 >= 0 && t0 <= now) st->elapsed_s = now - t0;
        free(started);
    }
    tor_progress g;
    read_progress(p.log, &g);
    st->pct = g.pct;
    st->clock_skew = g.clock_skew;
    snprintf(st->step, sizeof st->step, "%s", g.step);
    char hn[340];
    snprintf(hn, sizeof hn, "%s/hostname", p.hs);
    char *h = read_private_file(hn);
    if (h && tor_onion_valid(h, st->onion, sizeof st->onion)) st->onion[0] = 0;
    free(h);
    st->ready = st->running && g.done && st->onion[0];
    if (st->ready && !was_ready) tor_save_onion(p.hs, cfg->app_dir);
    was_ready = st->ready;
}

static long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

const tor_state *tor_state_cached(const fk_config *cfg) {
    static tor_state st;
    static long at = -10000;
    long now = mono_ms();
    if (now - at >= 2000) { tor_state_read(cfg, &st); at = now; }
    return &st;
}

/* ---- keeping it running ---- */

#define TOR_GAVE_UP "Tor stopped and couldn't be restarted after 5 tries. Choose Remote (Tor) to start it again."

/* Restart bookkeeping, shared by every process through the runtime folder. Only
 * read or written under the start lock. */
static void restart_load(const tor_paths *p, long *last_try, int *fails) {
    *last_try = -1000000;
    *fails = 0;
    char *v = get_state(p, RESTART_FILE);
    if (!v) return;
    long t;
    int f;
    if (sscanf(v, "%ld %d", &t, &f) == 2 && f >= 0) { *last_try = t; *fails = f; }
    free(v);
}

static void restart_save(const tor_paths *p, long last_try, int fails) {
    char v[64];
    snprintf(v, sizeof v, "%ld %d\n", last_try, fails);
    put_state(p, RESTART_FILE, v);
}

int tor_restart_fails(void) {
    tor_paths p;
    long t;
    int f;
    if (current_paths(&p)) return 0;
    restart_load(&p, &t, &f);
    return f;
}

/* remote_start: a fresh start gets a fresh count, whoever kept the old one. */
static void restart_reset(void) {
    tor_paths p;
    struct stat st;
    if (current_paths(&p) || lstat(p.dir, &st)) return;   /* nothing recorded yet */
    int lk = lock_start(&p);
    put_state(&p, RESTART_FILE, NULL);
    if (lk >= 0) close(lk);
}

void tor_supervise_tick(const fk_config *cfg, long now_s) {
    tor_paths p;
    if (current_paths(&p)) return;
    int running = tor_pid(&p) > 0;
    if (running) tor_save_onion(p.hs, cfg->app_dir);
    else if (!tor_marked(TOR_MARK_WANTED)) return;
    char err[300];
    int lk = prepare_and_lock(&p, err, sizeof err);
    if (lk < 0) return;
    long last_try;
    int fails;
    restart_load(&p, &last_try, &fails);
    if (tor_pid(&p)) {
        /* A try only counts as good once Tor reaches 100%. */
        if (fails) {
            tor_progress g;
            read_progress(p.log, &g);
            if (g.done) restart_save(&p, last_try, 0);
        }
    } else if (tor_marked(TOR_MARK_WANTED)) {   /* re-checked under the lock: a stop wins */
        int due = tor_restart_due(now_s, &last_try, &fails);
        if (due < 0) {
            tor_set_note(TOR_GAVE_UP);
            tor_mark(TOR_MARK_WANTED, 0);
            put_state(&p, RESTART_FILE, NULL);
        } else if (due > 0) {
            restart_save(&p, last_try, fails + 1);
            start_locked(cfg, &p, err, sizeof err);
        }
    }
    close(lk);
}

/* ---- remote access on/off ---- */

int remote_start(const fk_config *cfg, char *err, size_t n) {
    restart_reset();
    tor_set_note(NULL);
    tor_mark(TOR_MARK_WANTED, 1);
    int ours = !sshd_running();
    if (ours) tor_mark(TOR_MARK_STARTED_SSH, 1);
    /* With SSH already up this only starts the watcher, which must run now that
     * remote access is wanted, even with stop_after_idle = 0. */
    if (sshd_start(cfg, err, n)) {
        tor_mark(TOR_MARK_WANTED, 0);
        if (ours) tor_mark(TOR_MARK_STARTED_SSH, 0);
        return -1;
    }
    /* Tor needs the right time. If NTP fails, Tor still starts: the RTC may be right. */
    if (timesrc_kind() == TS_UNSYNCED && !timesrc_ntp_running()) {
        char busybox[600];
        snprintf(busybox, sizeof busybox, "%s/bin/busybox", cfg->app_dir);
        timesrc_ntp_start(busybox, cfg->ntp_server, 15);
    }
    if (tor_start(cfg, err, n)) {
        remote_stop();
        return -1;
    }
    return 0;
}

void remote_stop(void) {
    tor_mark(TOR_MARK_WANTED, 0);
    tor_stop();
    if (tor_marked(TOR_MARK_STARTED_SSH)) {
        tor_mark(TOR_MARK_STARTED_SSH, 0);
        sshd_stop();
    }
}
