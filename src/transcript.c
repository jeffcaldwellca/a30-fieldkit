#include "transcript.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>

static const char *dash(const char *s) { return s && *s ? s : "-"; }

void log_header(FILE *f, const char *kind, const log_context *c, const char *const *kv, int nextra) {
    fprintf(f, "# FieldKit %s\n", kind);
    fprintf(f, "time: %s (source: %s)\n", dash(c->time_iso), dash(c->time_source));
    fprintf(f, "interface: %s %s gw %s\n", dash(c->iface), dash(c->ip_cidr), dash(c->gateway));
    fprintf(f, "ssid: %s\n", dash(c->ssid));
    for (int i = 0; i < nextra; i++) fprintf(f, "%s: %s\n", kv[2 * i], dash(kv[2 * i + 1]));
    fprintf(f, "---\n");
    fflush(f);
}

void log_footer(FILE *f, const char *status, double seconds) {
    fprintf(f, "--- %s (%.1fs)\n", status, seconds);
    fflush(f);
}

void log_name(char *out, size_t n, const char *dir, time_t t, const char *suffix) {
    struct tm tm;
    localtime_r(&t, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    snprintf(out, n, "%s/%s-%s.log", dir, stamp, suffix);
}

int mkdirs(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(buf, 0755) && errno != EEXIST) return -1;
        *p = '/';
    }
    return (mkdir(buf, 0755) && errno != EEXIST) ? -1 : 0;
}

FILE *log_create(char *path_out, size_t n, const char *dir, time_t t, const char *suffix) {
    char base[600];
    log_name(base, sizeof base, dir, t, suffix);          /* .../YYYYMMDD-HHMMSS-suffix.log */
    size_t bl = strlen(base);
    for (int i = 1; i < 100; i++) {
        if (i == 1) snprintf(path_out, n, "%s", base);
        else snprintf(path_out, n, "%.*s-%d.log", (int)(bl - 4), base, i);
        int fd = open(path_out, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd >= 0) {
            FILE *f = fdopen(fd, "w");
            if (!f) close(fd);
            return f;
        }
        if (errno != EEXIST) return NULL;
    }
    return NULL;
}
