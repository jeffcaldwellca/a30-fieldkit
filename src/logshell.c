#include "logshell.h"
#include "netinfo.h"
#include "procs.h"
#include "timesrc.h"
#include "tor.h"
#include "transcript.h"
#include "vtscreen.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

static volatile sig_atomic_t winch, gone;
static void on_winch(int s) { (void)s; winch = 1; }
static void on_gone(int s) { (void)s; gone = 1; }

static void catch_signal(int sig, void (*fn)(int)) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = fn;          /* no SA_RESTART: poll() wakes up */
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

/* The client's address for the log, or "via Tor" for loopback while Tor runs. */
static void client_ip(char *out, size_t n) {
    const char *c = getenv("SSH_CLIENT");
    char ip[64];
    snprintf(ip, sizeof ip, "%s", c && *c ? c : "-");
    char *sp = strchr(ip, ' ');
    if (sp) *sp = 0;
    tor_client_label(ip, tor_running(), out, n);
}

static void sessions_dir(const fk_config *cfg, char *out, size_t n) {
    snprintf(out, n, "%s/logs/sessions", cfg->app_dir);
    mkdirs(out);
}

static int write_all(int fd, const char *b, size_t n) {
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w < 0) { if (errno == EINTR || errno == EAGAIN) continue; return -1; }
        b += w; n -= (size_t)w;
    }
    return 0;
}

static long ms_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Only the exact server-side forms the transfer clients send, with nothing a shell
 * could treat as a second command: anything else is a normal, recorded command. */
int logshell_is_transfer(const char *cmd) {
    for (const char *p = cmd; *p; p++)
        if (strchr(";&|`$<>()\\\n\r", *p)) return 0;
    while (*cmd == ' ') cmd++;
    char first[256];
    size_t fl = strcspn(cmd, " ");
    if (fl >= sizeof first) return 0;
    memcpy(first, cmd, fl);
    first[fl] = 0;
    const char *base = strrchr(first, '/');
    base = base ? base + 1 : first;
    if (!strcmp(base, "sftp-server") || !strcmp(cmd, "internal-sftp")) return 1;
    if (!strcmp(first, "rsync")) {
        /* the server side of a plain rsync over ssh; no daemon mode or config file */
        return strncmp(cmd + fl, " --server ", 10) == 0 && !strstr(cmd, "--daemon") && !strstr(cmd, "--config") &&
               !strstr(cmd, " -M") && !strstr(cmd, "--remote-option") && !strstr(cmd, "--rsh") && !strstr(cmd, " -e");
    }
    if (!strcmp(first, "scp")) {
        /* server mode only: options from {-d -f -p -r -t -v} (alone or combined) or "--",
         * at least one of -t/-f, then paths. Anything else (-S prog, -o ...) is not. */
        int server = 0;
        for (const char *p = cmd + fl; *p;) {
            while (*p == ' ') p++;
            size_t wl = strcspn(p, " ");
            if (!wl) break;
            if (p[0] != '-') break;                       /* paths start */
            if (wl == 2 && p[1] == '-') { p += wl; break; }
            for (size_t i = 1; i < wl; i++) {
                if (!strchr("dfprtv", p[i])) return 0;
                if (p[i] == 't' || p[i] == 'f') server = 1;
            }
            p += wl;
        }
        return server;
    }
    return 0;
}

static void iso_now(char *out, size_t n) {
    time_t t = time(NULL);
    struct tm tm; localtime_r(&t, &tm);
    strftime(out, n, "%Y-%m-%dT%H:%M:%S%z", &tm);
}

/* scp/rsync/sftp: record the command only and hand the session to the tool. */
static int run_transfer(const fk_config *cfg, const char *cmd, const char *dir, const char *ip) {
    char path[800], iso[40];
    snprintf(path, sizeof path, "%s/ssh-commands.log", dir);
    int afd = cfg->sessions_log ? open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644) : -1;
    FILE *f = afd >= 0 ? fdopen(afd, "a") : NULL;
    if (f) {
        iso_now(iso, sizeof iso);
        fprintf(f, "%s ssh %s command: ", iso, ip);
        put_escaped(f, cmd);
        fprintf(f, " (file transfer, data not recorded)\n");
        fclose(f);
    }
    if (strstr(cmd, "sftp-server") || !strcmp(cmd, "internal-sftp")) {
        /* dropbear asks for its compiled-in sftp-server path; use the bundled one */
        char sftp[700];
        snprintf(sftp, sizeof sftp, "%s/bin/sftp-server", cfg->app_dir);
        execl(sftp, "sftp-server", (char *)NULL);
        perror("fieldkit: sftp-server");
        return 127;
    }
    execl(cfg->shell, "sh", "-c", cmd, (char *)NULL);
    perror("fieldkit: exec");
    return 127;
}

#define RECORD_MAX 2000000   /* bytes of one-off command output kept in its log */

static void record(FILE *log, const char *b, size_t n, size_t *recorded, size_t *skipped) {
    if (!log) return;
    size_t keep = *recorded < RECORD_MAX ? RECORD_MAX - *recorded : 0;
    if (keep > n) keep = n;
    if (keep) fwrite(b, 1, keep, log);
    *recorded += keep;
    *skipped += n - keep;
}

/* `ssh host 'cmd'`: run it with stdout/stderr relayed to the client and recorded. */
static int run_recorded_command(const fk_config *cfg, const char *cmd, const char *dir, const char *ip) {
    FILE *log = NULL;
    if (cfg->sessions_log) {
        char path[800];
        log = log_create(path, sizeof path, dir, time(NULL), "ssh-cmd");
        if (log) {
            netinfo ni;
            netinfo_read(cfg->iface, &ni);
            log_context ctx;
            log_context_fill(&ctx, &ni, cfg->iface);
            const char *kv[] = {"session", "ssh-command", "client", ip, "command", cmd};
            log_header(log, "session", &ctx, kv, 3);
        }
    }
    int po[2], pe[2];
    if (pipe(po) || pipe(pe)) { perror("fieldkit: pipe"); return 1; }
    pid_t pid = fork();
    if (pid < 0) { perror("fieldkit: fork"); return 1; }
    if (pid == 0) {
        setpgid(0, 0);
        signal(SIGPIPE, SIG_DFL);
        dup2(po[1], 1); dup2(pe[1], 2);
        close(po[0]); close(po[1]); close(pe[0]); close(pe[1]);
        execl(cfg->shell, "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    setpgid(pid, pid);
    close(po[1]); close(pe[1]);
    catch_signal(SIGHUP, on_gone);
    catch_signal(SIGTERM, on_gone);
    catch_signal(SIGPIPE, on_gone);
    long start = ms_now();
    int open_o = 1, open_e = 1, disconnected = 0;
    size_t recorded = 0, skipped = 0;
    char buf[8192];
    while (open_o || open_e) {
        if (gone) { disconnected = 1; break; }
        /* fd 1 with no events: poll still reports POLLERR/POLLHUP if the client is gone */
        struct pollfd p[3] = {{open_o ? po[0] : -1, POLLIN, 0}, {open_e ? pe[0] : -1, POLLIN, 0}, {1, 0, 0}};
        if (poll(p, 3, 500) < 0 && errno != EINTR) break;
        if (p[2].revents & (POLLERR | POLLHUP)) { disconnected = 1; break; }
        for (int i = 0; i < 2; i++) {
            if (!(p[i].revents & (POLLIN | POLLHUP))) continue;
            ssize_t n = read(i ? pe[0] : po[0], buf, sizeof buf);
            if (n <= 0) { if (i) open_e = 0; else open_o = 0; continue; }
            record(log, buf, (size_t)n, &recorded, &skipped);
            if (write_all(i ? 2 : 1, buf, (size_t)n)) disconnected = 1;
        }
        if (disconnected) break;
    }
    int status = 0;
    if (disconnected) {
        /* Hang up the command; keep recording what it prints for up to 1 s. */
        kill(-pid, SIGHUP);
        fcntl(po[0], F_SETFL, O_NONBLOCK);
        fcntl(pe[0], F_SETFL, O_NONBLOCK);
        long end = ms_now() + 1000;
        while (ms_now() < end && !child_exited(pid)) {
            ssize_t n;
            while ((n = read(po[0], buf, sizeof buf)) > 0) record(log, buf, (size_t)n, &recorded, &skipped);
            while ((n = read(pe[0], buf, sizeof buf)) > 0) record(log, buf, (size_t)n, &recorded, &skipped);
            usleep(20000);
        }
    }
    /* Nothing started by the command outlives it (e.g. "nmap ... &"). The leader is
     * not reaped yet, so its process group id can't have been reused. */
    while (!disconnected && !child_exited(pid)) {
        /* output closed but still running: keep watching for the client leaving */
        struct pollfd c1 = {1, 0, 0};
        if (gone || (poll(&c1, 1, 100) > 0 && (c1.revents & (POLLERR | POLLHUP)))) disconnected = 1;
    }
    kill(-pid, SIGKILL);
    waitpid(pid, &status, 0);
    if (log && skipped) fprintf(log, "\n[output truncated: %zu more bytes not recorded]\n", skipped);
    close(po[0]); close(pe[0]);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    if (log) {
        char st[32];
        if (disconnected) snprintf(st, sizeof st, "disconnected");
        else snprintf(st, sizeof st, "exit %d", code);
        log_footer(log, st, (ms_now() - start) / 1000.0);
        fclose(log);
    }
    return code;
}

int logshell_main(const fk_config *cfg) {
    const char *cmd = getenv("SSH_ORIGINAL_COMMAND");
    char dir[700], ip[64];
    sessions_dir(cfg, dir, sizeof dir);
    client_ip(ip, sizeof ip);
    timesrc_init(cfg->is_device);
    if (cfg->is_device) timesrc_load_shared();   /* the app's NTP/manual sync */

    if (cmd && *cmd && !isatty(0)) {
        if (logshell_is_transfer(cmd)) return run_transfer(cfg, cmd, dir, ip);
        return run_recorded_command(cfg, cmd, dir, ip);
    }

    struct winsize ws = {24, 80, 0, 0};
    int have_tty = isatty(0);
    if (have_tty) ioctl(0, TIOCGWINSZ, &ws);
    if (!ws.ws_row) ws.ws_row = 24;
    if (!ws.ws_col) ws.ws_col = 80;

    FILE *log = NULL;
    if (cfg->sessions_log) {
        char path[800];
        log = log_create(path, sizeof path, dir, time(NULL), "ssh");
        if (log) {
            netinfo ni;
            netinfo_read(cfg->iface, &ni);
            log_context ctx;
            log_context_fill(&ctx, &ni, cfg->iface);
            const char *kv[] = {"session", "ssh", "client", ip};
            log_header(log, "session", &ctx, kv, 2);
        }
    }

    int master;
    pid_t pid = forkpty(&master, NULL, NULL, &ws);
    if (pid < 0) { perror("fieldkit: forkpty"); return 1; }
    if (pid == 0) {
        signal(SIGPIPE, SIG_DFL);
        const char *base = strrchr(cfg->shell, '/');
        base = base ? base + 1 : cfg->shell;
        if (cmd && *cmd) execl(cfg->shell, base, "-c", cmd, (char *)NULL);
        else execl(cfg->shell, base, (char *)NULL);
        _exit(127);
    }

    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    struct termios saved;
    if (have_tty) {
        tcgetattr(0, &saved);
        struct termios raw = saved;
        cfmakeraw(&raw);
        tcsetattr(0, TCSANOW, &raw);
        catch_signal(SIGWINCH, on_winch);
    }
    /* A client that vanishes (window closed, ~., network drop) hangs up the pty:
     * catch that so the transcript still gets its last screen and a footer. */
    catch_signal(SIGHUP, on_gone);
    catch_signal(SIGTERM, on_gone);
    catch_signal(SIGPIPE, on_gone);
    vtscreen *vs = log ? vts_new(ws.ws_row, ws.ws_col, log) : NULL;
    long start = ms_now();
    char buf[16384];
    int in_open = 1, status = 0, disconnected = 0, exited = 0;
    for (;;) {
        if (gone) { disconnected = 1; break; }
        if (winch) {
            winch = 0;
            if (ioctl(0, TIOCGWINSZ, &ws) == 0) {
                ioctl(master, TIOCSWINSZ, &ws);
                if (vs) vts_resize(vs, ws.ws_row, ws.ws_col);
            }
        }
        struct pollfd p[2] = {{master, POLLIN, 0}, {0, POLLIN, 0}};
        int r = poll(p, in_open ? 2 : 1, 500);
        if (r < 0 && errno == EINTR) continue;
        /* Same stray alternate-screen recovery as the on-device terminal (only for a
         * login shell: `sh -c cmd` has no job control, so its pgrp tells us nothing). */
        if (vs && !(cmd && *cmd) && vts_altscreen(vs) && tcgetpgrp(master) == pid) vts_reset_altscreen(vs);
        if (p[0].revents & (POLLIN | POLLHUP)) {
            ssize_t n = read(master, buf, sizeof buf);
            if (n > 0) {
                if (vs) vts_feed(vs, buf, (size_t)n);
                if (write_all(1, buf, (size_t)n)) { disconnected = 1; break; }
            } else if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) {
                break;
            }
        }
        if (in_open && (p[1].revents & (POLLIN | POLLHUP))) {
            ssize_t n = read(0, buf, sizeof buf);
            if (n > 0) write_all(master, buf, (size_t)n);
            else if (n < 0 && errno != EINTR && errno != EAGAIN && have_tty) { disconnected = 1; break; }
            else in_open = 0;   /* client closed stdin; keep relaying output */
        }
        if (child_exited(pid)) {
            /* drain whatever is left (non-blocking: a background job may hold the pty) */
            ssize_t n;
            while ((n = read(master, buf, sizeof buf)) > 0) {
                if (vs) vts_feed(vs, buf, (size_t)n);
                write_all(1, buf, (size_t)n);
            }
            exited = 1;
            break;
        }
    }
    if (disconnected && !exited) {
        /* Hang up the shell and its session; keep what it prints for up to 1 s. */
        kill_session(pid, SIGHUP);
        long end = ms_now() + 1000;
        while (ms_now() < end && !child_exited(pid)) {
            struct pollfd pm = {master, POLLIN, 0};
            if (poll(&pm, 1, 100) > 0) {
                ssize_t n = read(master, buf, sizeof buf);
                if (n > 0 && vs) vts_feed(vs, buf, (size_t)n);
            }
        }
    }
    /* Nothing from this session outlives it (background jobs, HUP-ignorers). The
     * leader is not reaped yet, so its pid/session id can't have been reused. */
    kill_session(pid, SIGKILL);
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    if (have_tty && !disconnected) tcsetattr(0, TCSANOW, &saved);
    close(master);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    if (vs) { vts_finish(vs); vts_free(vs); }
    if (log) {
        char st[32];
        if (disconnected) snprintf(st, sizeof st, "disconnected");
        else snprintf(st, sizeof st, "exit %d", code);
        log_footer(log, st, (ms_now() - start) / 1000.0);
        fclose(log);
    }
    return code;
}
