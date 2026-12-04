#include "t.h"
#include "../src/transcript.h"
#include "../src/vtscreen.h"
#include "../src/config.h"
#include <stdlib.h>

static char *slurp(FILE *f) {
    fflush(f);
    long n = ftell(f);
    char *b = calloc(1, n + 1);
    rewind(f);
    fread(b, 1, n, f);
    return b;
}

TEST(header_exact_format) {
    log_context c = {"2026-12-03T23:15:02-0500", "ntp pool.ntp.org", "wlan0", "192.168.1.23/24", "192.168.1.1", ""};
    const char *kv[] = {"preset", "findhosts", "command", "nmap -sn '192.168.1.0/24'"};
    FILE *f = tmpfile();
    log_header(f, "preset", &c, kv, 2);
    char *s = slurp(f);
    T_EQ_STR(s,
        "# FieldKit preset\n"
        "time: 2026-12-03T23:15:02-0500 (source: ntp pool.ntp.org)\n"
        "interface: wlan0 192.168.1.23/24 gw 192.168.1.1\n"
        "ssid: -\n"
        "preset: findhosts\n"
        "command: nmap -sn '192.168.1.0/24'\n"
        "---\n");
    free(s); fclose(f);
}

TEST(header_empty_fields_dash) {
    log_context c = {0};
    FILE *f = tmpfile();
    log_header(f, "session", &c, NULL, 0);
    char *s = slurp(f);
    T_CONTAINS(s, "time: - (source: -)\ninterface: - - gw -\nssid: -\n---\n");
    free(s); fclose(f);
}

TEST(footer_format) {
    FILE *f = tmpfile();
    log_footer(f, "exit 0", 12.34);
    char *s = slurp(f);
    T_EQ_STR(s, "--- exit 0 (12.3s)\n");
    free(s); fclose(f);
}

TEST(log_name_format) {
    struct tm tm = {0};
    tm.tm_year = 126; tm.tm_mon = 11; tm.tm_mday = 3; tm.tm_hour = 23; tm.tm_min = 5; tm.tm_sec = 9; tm.tm_isdst = -1;
    time_t t = mktime(&tm);
    char out[256];
    log_name(out, sizeof out, "/sd/logs", t, "findhosts");
    T_EQ_STR(out, "/sd/logs/20261203-230509-findhosts.log");
}

TEST(vts_pushes_lines) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(3, 20, f);
    const char s[] = "a\r\nb\r\nc\r\nd\r\n";
    vts_feed(v, s, sizeof s - 1);
    char *out = slurp(f);
    T_CONTAINS(out, "a\nb\n");
    free(out); vts_free(v); fclose(f);
}

TEST(vts_strips_escapes) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(3, 20, f);
    const char s[] = "\x1b[31mred\x1b[0m   \r\n\r\n\r\n\r\n";
    vts_feed(v, s, sizeof s - 1);
    char *out = slurp(f);
    T_CONTAINS(out, "red\n");
    T_ASSERT(strchr(out, '\x1b') == NULL);
    free(out); vts_free(v); fclose(f);
}

TEST(vts_altscreen_snapshot) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(5, 20, f);
    const char s[] = "\x1b[?1049h\x1b[HEDITOR\x1b[?1049l";
    vts_feed(v, s, sizeof s - 1);
    char *out = slurp(f);
    T_CONTAINS(out, "[full-screen program \xe2\x80\x94 final screen]\nEDITOR\n");
    T_CONTAINS(out, "[end full-screen]\n");
    free(out); vts_free(v); fclose(f);
}

TEST(vts_altscreen_split_feeds) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(5, 20, f);
    vts_feed(v, "\x1b[?1049h", 8);
    vts_feed(v, "TOPVIEW", 7);
    vts_feed(v, "\x1b[?1049l", 8);
    char *out = slurp(f);
    T_CONTAINS(out, "TOPVIEW");
    free(out); vts_free(v); fclose(f);
}

TEST(vts_finish_writes_screen) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(5, 20, f);
    vts_feed(v, "last$ ", 6);
    vts_finish(v);
    char *out = slurp(f);
    T_EQ_STR(out, "last$\n");
    free(out); vts_free(v); fclose(f);
}

TEST(vts_row_text_reads) {
    vtscreen *v = vts_new(3, 20, NULL);
    vts_feed(v, "hello", 5);
    char buf[64];
    T_EQ_STR(vts_row_text(v, 0, buf, sizeof buf), "hello");
    vts_free(v);
}

TEST(vts_finish_in_altscreen_keeps_primary) {
    FILE *f = tmpfile();
    vtscreen *v = vts_new(5, 30, f);
    const char s[] = "PRIMARY-LINE\r\n$ less x\r\n\x1b[?1049h\x1b[HPAGER-VIEW";
    vts_feed(v, s, sizeof s - 1);
    vts_finish(v);
    char *out = slurp(f);
    T_CONTAINS(out, "PRIMARY-LINE");
    T_CONTAINS(out, "PAGER-VIEW");
    free(out); vts_free(v); fclose(f);
}

#include <fcntl.h>
#include <unistd.h>
TEST(log_create_unique_and_cloexec) {
    char d[64]; strcpy(d, "/tmp/fk_lc_XXXXXX"); mkdtemp(d);
    time_t t = time(NULL);
    char p1[512], p2[512];
    FILE *a = log_create(p1, sizeof p1, d, t, "findhosts");
    FILE *b = log_create(p2, sizeof p2, d, t, "findhosts");
    T_ASSERT(a != NULL && b != NULL);
    T_ASSERT(strcmp(p1, p2) != 0);
    T_CONTAINS(p2, "-findhosts-2.log");
    T_ASSERT(fcntl(fileno(a), F_GETFD) & FD_CLOEXEC);
    fputs("first", a); fclose(a); fclose(b);
    char *s = read_file(p1, NULL);
    T_EQ_STR(s, "first");          /* the second open did not truncate the first */
    free(s);
    char c[128]; snprintf(c, sizeof c, "rm -rf '%s'", d); system(c);
}

TEST(header_escapes_control_chars) {
    log_context c = {0};
    const char *kv[] = {"command", "echo x\n---\ninjected: yes\r\t"};
    FILE *f = tmpfile();
    log_header(f, "session", &c, kv, 1);
    char *s = slurp(f);
    T_CONTAINS(s, "command: echo x\\n---\\ninjected: yes\\r\\t\n---\n");
    free(s); fclose(f);
}
