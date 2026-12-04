#include "presets.h"
#include "config.h"
#include "transcript.h"
#include <errno.h>
#include <sys/ioctl.h>
#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long ms_now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- definitions ---- */

int presets_load(const char *path, preset *out, int max, char *err, size_t n) {
    char *text = read_file(path, NULL);
    if (!text) { snprintf(err, n, "%s: cannot read file", path); return -1; }
    ini_entry *e; int ne;
    int rc = ini_parse(text, &e, &ne, err, n);
    free(text);
    if (rc) return -1;
    int count = 0;
    char cur[64] = "";
    for (int i = 0; i < ne; i++) {
        if (strncmp(e[i].section, "preset ", 7)) continue;
        if (strcmp(cur, e[i].section)) {
            if (count == max) break;
            snprintf(cur, sizeof cur, "%s", e[i].section);
            memset(&out[count], 0, sizeof out[count]);
            snprintf(out[count].id, sizeof out[count].id, "%s", e[i].section + 7);
            snprintf(out[count].name, sizeof out[count].name, "%s", out[count].id);
            count++;
        }
        preset *p = &out[count - 1];
        const char *k = e[i].key, *v = e[i].value;
        if (!strcmp(k, "name")) snprintf(p->name, sizeof p->name, "%s", v);
        else if (!strcmp(k, "desc")) snprintf(p->desc, sizeof p->desc, "%s", v);
        else if (!strcmp(k, "cmd")) {
            if (strlen(v) >= sizeof p->cmd) { snprintf(err, n, "line %d: cmd is too long (max %zu characters)", e[i].line, sizeof p->cmd - 1); rc = -1; }
            else snprintf(p->cmd, sizeof p->cmd, "%s", v);
        }
        else if (!strcmp(k, "save_hosts")) {
            if (ini_bool(v, &p->save_hosts)) { snprintf(err, n, "line %d: save_hosts must be yes or no", e[i].line); rc = -1; }
        } else if (!strcmp(k, "target")) {
            if (!strcmp(v, "none")) p->target = PT_NONE;
            else if (!strcmp(v, "current-subnet")) p->target = PT_SUBNET;
            else if (!strcmp(v, "target-list")) p->target = PT_LIST;
            else if (!strcmp(v, "single-target")) p->target = PT_SINGLE;
            else { snprintf(err, n, "line %d: unknown target '%s'", e[i].line, v); rc = -1; }
        }
        if (rc) break;
    }
    free(e);
    return rc ? -1 : count;
}

static int append(char *out, size_t n, size_t *len, const char *s, size_t sl) {
    if (*len + sl + 1 > n) return -1;
    memcpy(out + *len, s, sl);
    *len += sl;
    out[*len] = 0;
    return 0;
}

static int is_ident(const char *p, size_t n) {
    if (!n) return 0;
    for (size_t i = 0; i < n; i++) if (!((p[i] >= 'a' && p[i] <= 'z') || p[i] == '_')) return 0;
    return 1;
}

/* Placeholders become references to environment variables set for the command
 * ("${FK_TARGET}"), never the values themselves: the shell doesn't re-parse the
 * result of an expansion, so no value can become code in any quoting context
 * ($(...), backticks, $'...'). The quote tracker only picks the form: "${X}" when
 * unquoted (one word), ${X} inside double quotes, and a refusal inside single
 * quotes, where it would stay literal text. */
int preset_expand(const char *tmpl, const preset_vars *v, char *out, size_t n) {
    static const char *names[] = {"target", "subnet", "targets_file", "hosts_out", "iface"};
    static const char *envs[] = {"FK_TARGET", "FK_SUBNET", "FK_TARGETS_FILE", "FK_HOSTS_OUT", "FK_IFACE"};
    const char *vals[] = {v->target, v->subnet, v->targets_file, v->hosts_out, v->iface};
    size_t len = 0;
    int in_single = 0, in_double = 0;
    if (n) out[0] = 0;
    for (const char *p = tmpl; *p;) {
        char c = *p;
        if (c == '\\' && !in_single && p[1]) {
            if (append(out, n, &len, p, 2)) return -1;
            p += 2;
            continue;
        }
        if (c == '\'' && !in_double) in_single = !in_single;
        else if (c == '"' && !in_single) in_double = !in_double;
        const char *close = c == '{' ? strchr(p, '}') : NULL;
        int ident = close && (p == tmpl || p[-1] != '$') && is_ident(p + 1, (size_t)(close - p - 1));
        if (!ident) { if (append(out, n, &len, p, 1)) return -1; p++; continue; }
        size_t nl = (size_t)(close - p - 1);
        int idx = -1;
        for (int i = 0; i < 5; i++) if (strlen(names[i]) == nl && !strncmp(p + 1, names[i], nl)) idx = i;
        if (idx < 0 || !vals[idx] || in_single) return -1;
        char ref[48];
        snprintf(ref, sizeof ref, in_double ? "${%s}" : "\"${%s}\"", envs[idx]);
        if (append(out, n, &len, ref, strlen(ref))) return -1;
        p = close + 1;
    }
    return 0;
}

static const char *env_names[] = {"FK_TARGET", "FK_SUBNET", "FK_TARGETS_FILE", "FK_HOSTS_OUT", "FK_IFACE"};

int preset_env(const preset_vars *v, char **env, int max) {
    const char *vals[] = {v->target, v->subnet, v->targets_file, v->hosts_out, v->iface};
    int n = 0;
    for (int i = 0; i < 5 && n < max - 1; i++) {
        if (!vals[i]) continue;
        size_t l = strlen(env_names[i]) + strlen(vals[i]) + 2;
        env[n] = malloc(l);
        if (!env[n]) break;
        snprintf(env[n], l, "%s=%s", env_names[i], vals[i]);
        n++;
    }
    env[n] = NULL;
    return n;
}

void preset_env_free(char **env) {
    for (int i = 0; env && env[i]; i++) { free(env[i]); env[i] = NULL; }
}

/* ---- runner ---- */

struct runner {
    pid_t pid;
    int fd;
    FILE *log;
    long start, cancel_at;
    int done, status, cancelled, eof;
    char line[4096];
    size_t len;
    enum { S_TEXT, S_ESC, S_CSI, S_OSC, S_OSC_ESC } st;
    int pending_cr;        /* saw \r; a following \n (even in the next read) makes it a newline */
    int osc_len;
};

/* Commands run on their own pty (40x120), so tools line-buffer and show progress
 * live like in a terminal; the pty also makes the command a session leader whose
 * process group can be signalled as a whole. */
extern char **environ;

/* The child's environment, built before fork (setenv after fork isn't safe in a
 * multithreaded process such as the SDL build): ours, TERM=dumb, then the extras. */
static char **child_env(char *const extra[]) {
    int n = 0, ne = 0;
    while (environ[n]) n++;
    while (extra && extra[ne]) ne++;
    char **env = calloc((size_t)(n + ne + 2), sizeof *env);
    if (!env) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (!strncmp(environ[i], "TERM=", 5)) continue;
        int overridden = 0;
        for (int j = 0; j < ne; j++) {
            const char *eq = strchr(extra[j], '=');
            if (eq && !strncmp(environ[i], extra[j], (size_t)(eq - extra[j] + 1))) overridden = 1;
        }
        if (!overridden) env[k++] = environ[i];
    }
    env[k++] = "TERM=dumb";     /* plain output: no colour or cursor tricks in logs */
    for (int j = 0; j < ne; j++) env[k++] = extra[j];
    env[k] = NULL;
    return env;
}

/* Commands run with stdout/stderr on their own pty (40x80, the screen's width), so
 * tools line-buffer and show progress live; stdin is /dev/null so anything that
 * waits for input ends at once instead of hanging the run. */
runner *runner_start(const char *cmd, const char *shell, FILE *log, char *const env[]) {
    int fd;
    struct winsize ws = {40, 80, 0, 0};
    char **cenv = child_env(env);
    if (!cenv) return NULL;
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);
    if (pid < 0) { free(cenv); return NULL; }
    if (pid == 0) {
        signal(SIGPIPE, SIG_DFL);   /* the app ignores it; children must not inherit that */
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) { dup2(nul, 0); close(nul); }
        char *argv[] = {"sh", "-c", (char *)cmd, NULL};
        execve(shell, argv, cenv);
        _exit(127);
    }
    free(cenv);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    runner *r = calloc(1, sizeof *r);
    r->pid = pid; r->fd = fd; r->log = log; r->start = ms_now();
    return r;
}

int runner_fd(runner *r) { return r->fd; }
pid_t runner_pgid(runner *r) { return r->pid; }

static void emit(runner *r, runner_line_fn cb, void *user) {
    r->line[r->len] = 0;
    if (r->log) { fputs(r->line, r->log); fputc('\n', r->log); fflush(r->log); }
    if (cb) cb(user, r->line);
    r->len = 0;
}

static void feed(runner *r, const char *b, size_t n, runner_line_fn cb, void *user) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)b[i];
        switch (r->st) {
        case S_ESC:
            r->st = c == '[' ? S_CSI : c == ']' ? S_OSC : S_TEXT;
            r->osc_len = 0;
            continue;
        case S_CSI:
            if (c >= 0x40 && c <= 0x7E) r->st = S_TEXT;
            continue;
        case S_OSC:
        case S_OSC_ESC:
            /* OSC ends with BEL or ESC \. A newline or 256 bytes also end it, so an
             * unterminated title sequence can't swallow the rest of the output. */
            if (c == 7 || (r->st == S_OSC_ESC && c == '\\')) { r->st = S_TEXT; continue; }
            if (c == '\n' || ++r->osc_len > 256) { r->st = S_TEXT; if (c != '\n') continue; break; }
            r->st = c == 0x1B ? S_OSC_ESC : S_OSC;
            continue;
        case S_TEXT:
            break;
        }
        if (r->pending_cr) {
            /* \r\n (or \r\r\n, as a pty turns "\r" + "\n" into) is a newline; a \r
             * followed by text starts the line over (progress output). */
            if (c == '\r') continue;
            r->pending_cr = 0;
            if (c != '\n') r->len = 0;
        }
        if (c == 0x1B) { r->st = S_ESC; continue; }
        if (c == '\n') { emit(r, cb, user); continue; }
        if (c == '\r') { r->pending_cr = 1; continue; }
        if (c < 0x20 && c != '\t') continue;
        if (r->len < sizeof r->line - 1) r->line[r->len++] = (char)c;
    }
}

int runner_pump(runner *r, runner_line_fn cb, void *user) {
    if (r->done) return 1;
    char buf[8192];
    long start = ms_now();
    size_t total = 0;
    while (!r->eof && total < 65536 && ms_now() - start < 20) {
        ssize_t n = read(r->fd, buf, sizeof buf);
        if (n > 0) { feed(r, buf, (size_t)n, cb, user); total += (size_t)n; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
        /* EOF (0, or EIO on a pty): nothing holds the terminal open any more. */
        if (r->len) emit(r, cb, user);
        r->eof = 1;
    }
    /* Never block: reap if finished, and escalate a cancel on every path. */
    if (waitpid(r->pid, &r->status, WNOHANG) == r->pid) {
        if (!r->eof) {
            ssize_t n;
            while ((n = read(r->fd, buf, sizeof buf)) > 0) feed(r, buf, (size_t)n, cb, user);
            if (r->len) emit(r, cb, user);
        }
        r->done = 1;
        return 1;
    }
    if (r->cancelled && ms_now() - r->cancel_at >= 1000) kill(-r->pid, SIGKILL);
    return 0;
}

void runner_cancel(runner *r) {
    if (r->done || r->cancelled) return;
    r->cancelled = 1;
    r->cancel_at = ms_now();
    kill(-r->pid, SIGTERM);
}

int runner_finish(runner *r, double *secs) {
    if (!r->done) {
        if (!r->cancelled) runner_cancel(r);
        char buf[8192];
        for (;;) {
            if (waitpid(r->pid, &r->status, WNOHANG) == r->pid) break;
            if (ms_now() - r->cancel_at >= 1000) kill(-r->pid, SIGKILL);
            /* Keep reading: an exiting process waits for its pty output to drain. */
            ssize_t n;
            while ((n = read(r->fd, buf, sizeof buf)) > 0)
                if (!r->cancelled) feed(r, buf, (size_t)n, NULL, NULL);
            usleep(10000);
        }
        if (r->len) emit(r, NULL, NULL);
    }
    /* Anything left in the group (backgrounded children) goes too. */
    kill(-r->pid, SIGKILL);
    close(r->fd);
    *secs = (ms_now() - r->start) / 1000.0;
    int code = WIFEXITED(r->status) ? WEXITSTATUS(r->status) : 128 + WTERMSIG(r->status);
    if (r->log) {
        char st[32];
        if (r->cancelled) snprintf(st, sizeof st, "cancelled");
        else snprintf(st, sizeof st, "exit %d", code);
        log_footer(r->log, st, *secs);
    }
    free(r);
    return code;
}

/* ---- discovered hosts ---- */

int hosts_parse_grepable(const char *text, char ips[][48], int max) {
    int n = 0;
    const char *p = text;
    while (p && *p && n < max) {
        char ip[48];
        if (!strncmp(p, "Host: ", 6) && sscanf(p + 6, "%47s", ip) == 1) {
            const char *eol = strchr(p, '\n');
            const char *up = strstr(p, "Status: Up");
            if (up && (!eol || up < eol)) snprintf(ips[n++], 48, "%s", ip);
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return n;
}

void hosts_state_path(char *out, size_t n, const char *app_dir, const char *cidr) {
    char c[64];
    snprintf(c, sizeof c, "%s", cidr);
    for (char *s = c; *s; s++) if (*s == '/') *s = '_';
    snprintf(out, n, "%s/state/hosts-%s.txt", app_dir, c);
}
