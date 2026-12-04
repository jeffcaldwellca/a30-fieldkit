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

#include "../src/vtscreen.h"
TEST(vts_finish_with_combining_flood) {
    /* Every cell holds a base char plus 5 three-byte combining marks (U+20D0). */
    vtscreen *v = vts_new(4, 20, tmpfile());
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 19; c++) {
            vts_feed(v, "a", 1);
            for (int k = 0; k < 5; k++) vts_feed(v, "\xe2\x83\x90", 3);
        }
        if (r < 3) vts_feed(v, "\r\n", 2);
    }
    vts_finish(v);
    vts_free(v);
    T_ASSERT(1);
}

TEST(vterm_csi_overflowed_args_with_subparams) {
    /* 15 args fill the table; then ':' + digits on the capped last slot. On 32-bit
     * long this multiplied a negative value (signed overflow) before the fix. */
    char buf[256] = "\x1b[";
    for (int i = 0; i < 15; i++) strcat(buf, "0;");
    strcat(buf, "5:999999:999999999m");
    feed(buf, strlen(buf));
    T_ASSERT(1);
}
