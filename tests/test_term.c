#include "t.h"
#include "../src/term.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static long now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Pumps until some row contains needle; returns 1 if found within ms. */
static int wait_for(term *t, const char *needle, int ms, char *found, size_t n) {
    long end = now_ms() + ms;
    while (now_ms() < end) {
        term_pump(t);
        for (int r = 0; r < term_rows(t); r++) {
            char buf[512];
            term_screen_row(t, r, buf, sizeof buf);
            if (strstr(buf, needle)) { if (found) snprintf(found, n, "%s", buf); return 1; }
        }
        usleep(10000);
    }
    return 0;
}

static void send_str(term *t, const char *s) {
    kb_action a = {KA_STRING, 0, 0, FK_KEY_NONE, s};
    term_send(t, &a);
}

TEST(term_runs_command) {
    term *t = term_open("/bin/sh", 10, 40, NULL, NULL);
    T_ASSERT(t != NULL);
    send_str(t, "echo fk_$((40+2))_ok\r");
    T_ASSERT(wait_for(t, "fk_42_ok", 3000, NULL, 0));
    term_close(t);
}

TEST(term_resize_reports) {
    term *t = term_open("/bin/sh", 10, 40, NULL, NULL);
    term_resize(t, 12, 50);
    send_str(t, "stty size\r");
    T_ASSERT(wait_for(t, "12 50", 3000, NULL, 0));
    term_close(t);
}

TEST(term_keys_reach_shell) {
    term *t = term_open("/bin/sh", 10, 40, NULL, NULL);
    send_str(t, "echo ab");
    kb_action bs = {KA_KEY, 0, 0, FK_KEY_BACKSPACE, NULL};
    kb_action c = {KA_CHAR, 'c', 0, FK_KEY_NONE, NULL};
    kb_action d = {KA_CHAR, 'd', 0, FK_KEY_NONE, NULL};
    kb_action enter = {KA_KEY, 0, 0, FK_KEY_ENTER, NULL};
    term_send(t, &bs); term_send(t, &c); term_send(t, &d); term_send(t, &enter);
    T_ASSERT(wait_for(t, "acd", 3000, NULL, 0));
    term_close(t);
}

TEST(term_transcript_written) {
    FILE *f = tmpfile();
    term *t = term_open("/bin/sh", 10, 40, f, NULL);
    send_str(t, "echo logged_$((1+1))\r");
    T_ASSERT(wait_for(t, "logged_2", 3000, NULL, 0));
    send_str(t, "exit\r");
    long end = now_ms() + 3000;
    while (term_pump(t) >= 0 && now_ms() < end) usleep(10000);
    term_close(t);
    fflush(f);
    long n = ftell(f); rewind(f);
    char *s = calloc(1, n + 1); fread(s, 1, n, f);
    T_CONTAINS(s, "logged_2");
    free(s); fclose(f);
}

TEST(term_close_kills_child) {
    term *t = term_open("/bin/sh", 10, 60, NULL, NULL);
    send_str(t, "sh -c 'echo PI\"\"D:$$; exec sleep 100'\r");
    char row[512];
    T_ASSERT(wait_for(t, "PID:", 3000, row, sizeof row));
    pid_t pid = (pid_t)atoi(strstr(row, "PID:") + 4);
    T_ASSERT(pid > 0);
    T_EQ_INT(kill(pid, 0), 0);
    term_close(t);
    long end = now_ms() + 3000;
    while (kill(pid, 0) == 0 && now_ms() < end) usleep(20000);
    T_EQ_INT(kill(pid, 0), -1);
    T_EQ_INT(errno, ESRCH);
}

TEST(term_pump_is_bounded_under_flood) {
    term *t = term_open("/bin/sh", 24, 80, tmpfile(), NULL);
    send_str(t, "yes\r");
    usleep(300000);
    long worst = 0;
    for (int i = 0; i < 20; i++) {
        long t0 = now_ms();
        term_pump(t);
        long d = now_ms() - t0;
        if (d > worst) worst = d;
    }
    long t0 = now_ms();
    term_close(t);
    T_ASSERT(worst < 150);
    T_ASSERT(now_ms() - t0 < 2500);
}

TEST(term_close_kills_background_jobs) {
    term *t = term_open("/bin/sh", 10, 60, NULL, NULL);
    send_str(t, "sleep 300 & echo B\"\"G:$!\r");
    char row[512];
    T_ASSERT(wait_for(t, "BG:", 3000, row, sizeof row));
    pid_t pid = (pid_t)atoi(strstr(row, "BG:") + 3);
    T_ASSERT(pid > 0);
    T_EQ_INT(kill(pid, 0), 0);
    term_close(t);
    long end = now_ms() + 3000;
    while (kill(pid, 0) == 0 && now_ms() < end) usleep(20000);
    int alive = kill(pid, 0) == 0;
    if (alive) kill(pid, SIGKILL);
    T_EQ_INT(alive, 0);
}

TEST(term_child_gets_default_sigpipe) {
    void (*old)(int) = signal(SIGPIPE, SIG_IGN);   /* as the app does */
    term *t = term_open("/bin/bash", 10, 60, NULL, NULL);
    send_str(t, "yes | head -1 >/dev/null; echo S\"\":${PIPESTATUS[0]}\r");
    char row[512];
    int ok = wait_for(t, "S:", 3000, row, sizeof row);
    term_close(t);
    signal(SIGPIPE, old);
    T_ASSERT(ok);
    T_CONTAINS(row, "S:141");
}

TEST(term_stray_altscreen_does_not_stop_logging) {
    FILE *f = tmpfile();
    term *t = term_open("/bin/sh", 10, 60, f, NULL);
    send_str(t, "printf '\\033[?1049h'\r");
    long end = now_ms() + 800;
    while (now_ms() < end) { term_pump(t); usleep(10000); }
    send_str(t, "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do echo LN$i; done\r");
    T_ASSERT(wait_for(t, "LN20", 3000, NULL, 0));
    term_close(t);
    fflush(f);
    long n = ftell(f); rewind(f);
    char *s = calloc(1, n + 1); fread(s, 1, n, f);
    T_CONTAINS(s, "LN3\n");
    free(s); fclose(f);
}

TEST(term_send_does_not_spin_when_child_not_reading) {
    term *t = term_open("/bin/sh", 10, 60, NULL, NULL);
    send_str(t, "stty raw -echo; sleep 3; stty sane\r");
    long end = now_ms() + 600;
    while (now_ms() < end) { term_pump(t); usleep(10000); }
    char *big = malloc(200001);
    memset(big, 'q', 200000); big[200000] = 0;
    long t0 = now_ms();
    send_str(t, big);
    long took = now_ms() - t0;
    free(big);
    term_close(t);
    T_ASSERT(took < 300);
}
