/* Hostile terminal output must not corrupt memory or hang (run under `make asan`). */
#include "t.h"
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include <vterm.h>

static void on_alarm(int s) { (void)s; static const char m[] = "hang detected\n"; write(2, m, sizeof m - 1); _exit(3); }

static void feed(const char *s, size_t n) {
    signal(SIGALRM, on_alarm);
    alarm(5);
    VTerm *vt = vterm_new(24, 80);
    vterm_set_utf8(vt, 1);
    VTermScreen *scr = vterm_obtain_screen(vt);
    vterm_screen_reset(scr, 1);
    vterm_input_write(vt, s, n);
    vterm_free(vt);
    alarm(0);
}

TEST(vterm_csi_many_args) {
    char buf[200] = "\x1b[";
    for (int i = 0; i < 100; i++) strcat(buf, ";");
    strcat(buf, "m");
    feed(buf, strlen(buf));
    T_ASSERT(1);
}

TEST(vterm_c1_codepoint_then_hts) {
    const char s[] = "\xc2\x85\xc2\x85\x1bH\x1b[3g";
    feed(s, sizeof s - 1);
    T_ASSERT(1);
}

TEST(vterm_rep_without_glyph) {
    const char s[] = "\x1b[5b";
    feed(s, sizeof s - 1);
    T_ASSERT(1);
}

TEST(vterm_rep_after_zero_width) {
    const char s[] = "\xcc\x81\x1b[5b";   /* lone combining acute, then REP */
    feed(s, sizeof s - 1);
    T_ASSERT(1);
}

TEST(vterm_truncated_utf8_flood) {
    size_t n = 20000;
    char *s = malloc(n);
    for (size_t i = 0; i < n; i += 2) { s[i] = (char)0xC3; s[i + 1] = 'A'; }
    feed(s, n);
    free(s);
    T_ASSERT(1);
}

TEST(vterm_truncated_utf8_at_buffer_end) {
    for (int pad = 1000; pad < 1030; pad++) {
        char *s = malloc(pad + 2);
        memset(s, 'x', pad);
        s[pad] = (char)0xC3; s[pad + 1] = 'A';
        feed(s, pad + 2);
        free(s);
    }
    T_ASSERT(1);
}
