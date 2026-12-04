#ifndef FK_TRANSCRIPT_H
#define FK_TRANSCRIPT_H
#include <stdio.h>
#include <stddef.h>
#include <time.h>

typedef struct {
    char time_iso[40];
    char time_source[96];
    char iface[32];
    char ip_cidr[48];
    char gateway[48];
    char ssid[96];
} log_context;

/* extra_kv holds nextra key/value pairs: extra_kv[2*i] = key, extra_kv[2*i+1] = value. */
void log_header(FILE *f, const char *kind, const log_context *ctx, const char *const *extra_kv, int nextra);
/* Writes s with control characters escaped (\\n, \\r, \\t, \\xNN). */
void put_escaped(FILE *f, const char *s);
void log_footer(FILE *f, const char *status, double seconds);
void log_name(char *out, size_t n, const char *dir, time_t t, const char *suffix);
/* Creates <dir>/YYYYMMDD-HHMMSS-<suffix>.log exclusively (adds -2, -3... if taken),
 * close-on-exec, and writes the chosen path to path_out. NULL on failure. */
FILE *log_create(char *path_out, size_t n, const char *dir, time_t t, const char *suffix);
/* mkdir -p */
int mkdirs(const char *path);
#endif
