#include "t.h"
#include "../src/tor.h"
#include "../src/sshd.h"
#include "../src/config.h"
#include "../src/transcript.h"
#include "../src/cli.h"
#include "../src/timesrc.h"
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

TEST(tor_paths_layout) {
    tor_paths p;
    tor_paths_for("/run/fieldkit", "/tmp/fieldkit-tor", &p);
    T_EQ_STR(p.dir, "/run/fieldkit/tor");
    T_EQ_STR(p.data, "/tmp/fieldkit-tor/data");
    T_EQ_STR(p.hs, "/run/fieldkit/tor/hs");
    T_EQ_STR(p.torrc, "/run/fieldkit/tor/torrc");
    T_EQ_STR(p.log, "/tmp/fieldkit-tor/tor.log");
    T_EQ_STR(p.pid, "/run/fieldkit/tor/tor.pid");
    T_EQ_STR(TOR_CACHE_ROOT, "/tmp/fieldkit-tor");
}

TEST(tor_torrc_contents) {
    char root[64] = "/tmp/fk_tor_XXXXXX";
    T_ASSERT(mkdtemp(root) != NULL);
    tor_paths p;
    tor_paths_for(root, root, &p);
    mkdir(p.dir, 0700);
    char err[200] = "";
    T_EQ_INT(tor_write_torrc(&p, 1337, err, sizeof err), 0);
    char *t = read_file(p.torrc, NULL);
    T_ASSERT(t != NULL);
    T_CONTAINS(t, "SocksPort 0\n");
    T_CONTAINS(t, "HiddenServicePort 1337 127.0.0.1:1337\n");
    T_CONTAINS(t, "HiddenServiceSingleHopMode 1\n");
    T_CONTAINS(t, "HiddenServiceNonAnonymousMode 1\n");
    T_ASSERT(strstr(t, "SocksPort 9050") == NULL);
    char want[400];
    snprintf(want, sizeof want, "HiddenServiceDir %s\n", p.hs);
    T_CONTAINS(t, want);
    free(t);
    struct stat st;
    T_EQ_INT(stat(p.torrc, &st), 0);
    T_EQ_INT(st.st_mode & 0777, 0600);
    char c[100]; snprintf(c, sizeof c, "rm -rf '%s'", root); system(c);
}

TEST(tor_parse_log_progress) {
    tor_progress g;
    tor_parse_log("Dec 09 [notice] Bootstrapped 45% (requesting_descriptors): Asking for relay descriptors\n"
                  "Dec 09 [notice] Bootstrapped 100% (done): Done\n", &g);
    T_EQ_INT(g.pct, 100);
    T_EQ_INT(g.done, 1);
    T_EQ_STR(g.step, "Done");
    tor_parse_log("Dec 09 [notice] Bootstrapped 45% (requesting_descriptors): Asking for relay descriptors\n", &g);
    T_EQ_INT(g.pct, 45);
    T_EQ_INT(g.done, 0);
    T_EQ_STR(g.step, "Asking for relay descriptors");
}

TEST(tor_parse_log_empty_and_partial) {
    tor_progress g;
    memset(&g, 0x55, sizeof g);
    tor_parse_log(NULL, &g);
    T_EQ_INT(g.pct, 0); T_EQ_INT(g.done, 0); T_EQ_INT(g.clock_skew, 0); T_EQ_STR(g.step, "");
    memset(&g, 0x55, sizeof g);
    tor_parse_log("", &g);
    T_EQ_INT(g.pct, 0); T_EQ_INT(g.done, 0);
    memset(&g, 0x55, sizeof g);
    tor_parse_log("Dec 09 ... [notice] Bootstrapped 5", &g);
    T_EQ_INT(g.pct, 0); T_EQ_INT(g.done, 0);
    memset(&g, 0x55, sizeof g);
    tor_parse_log("Dec 09 ... [notice] Bootstrapped 5% (conn", &g);
    T_EQ_INT(g.pct, 0); T_EQ_INT(g.done, 0);
}

TEST(tor_parse_log_clock_skew) {
    tor_progress g;
    tor_parse_log("[warn] Received NETINFO cell with skewed time (OR:1.2.3.4:443): It seems that our clock is behind by 2 days. Clock skew\n", &g);
    T_EQ_INT(g.clock_skew, 1);
    tor_parse_log("[warn] Received NETINFO cell with skewed time ... clock skew\n", &g);
    T_EQ_INT(g.clock_skew, 1);
    tor_parse_log("[notice] all good\n", &g);
    T_EQ_INT(g.clock_skew, 0);
    /* Tor's consensus-time warnings don't say "clock skew". */
    tor_parse_log("[warn] Our clock is 3 hours, 0 minutes behind the time published in the consensus network status document\n", &g);
    T_EQ_INT(g.clock_skew, 1);
    tor_parse_log("[warn] Please check your time and date settings!\n", &g);
    T_EQ_INT(g.clock_skew, 1);
    tor_parse_log("[notice] Bootstrapped 5% (conn): Connecting\n[warn] CHECK YOUR TIME\n", &g);
    T_EQ_INT(g.clock_skew, 1);
    tor_parse_log("[notice] Bootstrapped 5% (conn): Connecting to a relay at our clock-free port\n", &g);
    T_EQ_INT(g.clock_skew, 0);
}

TEST(tor_onion_validation) {
    const char *base = "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx";
    char addr[80], in[120], out[100];
    snprintf(addr, sizeof addr, "%s.onion", base);
    T_EQ_INT(strlen(base), 56);
    snprintf(in, sizeof in, "%s\n", addr);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), 0);
    T_EQ_STR(out, addr);
    snprintf(in, sizeof in, "%s\r\n  ", addr);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), 0);
    T_EQ_STR(out, addr);
    snprintf(in, sizeof in, "%.55s.onion\n", base);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), -1);
    snprintf(in, sizeof in, "%sa.onion\n", base);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), -1);
    char bad[80];
    snprintf(bad, sizeof bad, "%s", base); bad[3] = 'D';
    snprintf(in, sizeof in, "%s.onion", bad);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), -1);
    const char *digits = "108";
    for (int i = 0; i < 3; i++) {
        snprintf(bad, sizeof bad, "%s", base); bad[10] = digits[i];
        snprintf(in, sizeof in, "%s.onion", bad);
        T_EQ_INT(tor_onion_valid(in, out, sizeof out), -1);
    }
    snprintf(in, sizeof in, "%s.onion.evil", base);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), -1);
    T_EQ_INT(tor_onion_valid("", out, sizeof out), -1);
    T_EQ_INT(tor_onion_valid(NULL, out, sizeof out), -1);
    snprintf(in, sizeof in, "%s.onion\nsecond line", base);
    T_EQ_INT(tor_onion_valid(in, out, sizeof out), 0);
    T_EQ_INT(tor_onion_valid(addr, out, 10), -1);
}

TEST(tor_loopback_decision) {
    /* spruceOS leaves lo down with no address; Tor's onion service needs 127.0.0.1. */
    T_EQ_INT(tor_loopback_needs_setup(0, 0), 1);
    T_EQ_INT(tor_loopback_needs_setup(1, 0), 1);
    T_EQ_INT(tor_loopback_needs_setup(0, 0x7f000001u), 1);
    T_EQ_INT(tor_loopback_needs_setup(1, 0x0a000001u), 1);
    T_EQ_INT(tor_loopback_needs_setup(1, 0x7f000001u), 0);
}

TEST(tor_client_label_cases) {
    char o[48];
    tor_client_label("127.0.0.1", 1, o, sizeof o); T_EQ_STR(o, "via Tor");
    tor_client_label("::1", 1, o, sizeof o); T_EQ_STR(o, "via Tor");
    tor_client_label("127.0.0.1", 0, o, sizeof o); T_EQ_STR(o, "127.0.0.1");
    tor_client_label("10.0.0.5", 1, o, sizeof o); T_EQ_STR(o, "10.0.0.5");
}

TEST(tor_restart_policy) {
    long last = -1000; int fails = 0;
    T_EQ_INT(tor_restart_due(0, &last, &fails), 1);
    T_EQ_INT(last, 0);
    T_EQ_INT(tor_restart_due(30, &last, &fails), 0);
    T_EQ_INT(tor_restart_due(60, &last, &fails), 1);
    fails = 5;
    T_EQ_INT(tor_restart_due(1000, &last, &fails), -1);
}

#define KEY52 "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567ABCDEFGHIJKLMNOPQRST"
#define AUTH_OK "descriptor:x25519:" KEY52 "\n"

static void tmk(char *dir) { strcpy(dir, "/tmp/fk_tor_XXXXXX"); mkdtemp(dir); }
static void tput(const char *dir, const char *rel, const char *text) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    char d[512]; snprintf(d, sizeof d, "%s", p); *strrchr(d, '/') = 0; mkdirs(d);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f);
    chmod(p, 0666);
}
static void trm(const char *dir) { char c[300]; snprintf(c, sizeof c, "rm -rf '%s'", dir); system(c); }
static int mode_of(const char *dir, const char *rel) {
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, rel);
    struct stat st; return stat(p, &st) ? -1 : (int)(st.st_mode & 0777);
}

TEST(tor_stage_copies_keys_and_auth) {
    char app[64], hs[128], err[200] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "tor/onion/hs_ed25519_secret_key", "SECRET");
    tput(app, "tor/onion/hs_ed25519_public_key", "PUBLIC");
    tput(app, "tor/onion/hostname", "x.onion\n");
    tput(app, "tor/authorized_clients/laptop.auth", AUTH_OK);
    tput(app, "tor/authorized_clients/notes.txt", "hi");
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), 0);
    T_EQ_INT(mode_of(app, "hs"), 0700);
    T_EQ_INT(mode_of(hs, "hs_ed25519_secret_key"), 0600);
    T_EQ_INT(mode_of(hs, "hs_ed25519_public_key"), 0600);
    T_EQ_INT(mode_of(hs, "hostname"), 0600);
    T_EQ_INT(mode_of(hs, "authorized_clients"), 0700);
    T_EQ_INT(mode_of(hs, "authorized_clients/laptop.auth"), 0600);
    T_EQ_INT(mode_of(hs, "authorized_clients/notes.txt"), -1);
    trm(app);
}

TEST(tor_auth_validation) {
    T_EQ_INT(strlen(KEY52), 52);
    T_EQ_INT(tor_auth_valid(AUTH_OK, strlen(AUTH_OK)), 1);
    T_EQ_INT(tor_auth_valid("descriptor:x25519:" KEY52, 18 + 52), 1);              /* no newline */
    const char *crlf = "descriptor:x25519:" KEY52 " \r\n\n";
    T_EQ_INT(tor_auth_valid(crlf, strlen(crlf)), 1);
    const char *lower = "descriptor:x25519:abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrst\n";
    T_EQ_INT(tor_auth_valid(lower, strlen(lower)), 1);                               /* Tor's base32 ignores case */
    const char *bom = "\xef\xbb\xbf" AUTH_OK;
    T_EQ_INT(tor_auth_valid(bom, strlen(bom)), 0);
    /* the laptop's .auth_private line pasted by mistake */
    const char *priv = "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx:descriptor:x25519:" KEY52 "\n";
    T_EQ_INT(tor_auth_valid(priv, strlen(priv)), 0);
    const char *trunc = "descriptor:x25519:ABCDEFGHIJKLMNOPQRSTUVWXYZ234567ABCDEFGHIJKLMNOPQRS\n";
    T_EQ_INT(tor_auth_valid(trunc, strlen(trunc)), 0);
    const char *longer = "descriptor:x25519:" KEY52 "A\n";
    T_EQ_INT(tor_auth_valid(longer, strlen(longer)), 0);
    const char *badch = "descriptor:x25519:ABCDEFGHIJKLMNOPQRSTUVWXYZ234567ABCDEFGHIJKLMNOPQRS1\n";
    T_EQ_INT(tor_auth_valid(badch, strlen(badch)), 0);
    const char *two = AUTH_OK AUTH_OK;
    T_EQ_INT(tor_auth_valid(two, strlen(two)), 0);
    const char *lead = " " AUTH_OK;
    T_EQ_INT(tor_auth_valid(lead, strlen(lead)), 0);
    T_EQ_INT(tor_auth_valid("descriptor:x25519:" KEY52 "\0x", 18 + 52 + 2), 0);  /* embedded NUL */
    T_EQ_INT(tor_auth_valid("", 0), 0);
    T_EQ_INT(tor_auth_valid(NULL, 0), 0);
}

static void stage_bad_auth(const char *content) {
    char app[64], hs[128], err[300] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "tor/authorized_clients/good.auth", AUTH_OK);
    tput(app, "tor/authorized_clients/laptop.auth", content);
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), -1);
    T_EQ_STR(err, "tor/authorized_clients/laptop.auth isn't a valid client key (expected descriptor:x25519:<52 base32 characters>)");
    T_EQ_INT(mode_of(hs, "authorized_clients/laptop.auth"), -1);   /* never left staged */
    trm(app);
}

TEST(tor_stage_refuses_invalid_auth) {
    /* Tor skips a client file it can't parse, and with none left it lets everyone in. */
    stage_bad_auth("\xef\xbb\xbf" AUTH_OK);
    stage_bad_auth("abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx:descriptor:x25519:" KEY52 "\n");
    stage_bad_auth("descriptor:x25519:ABCDEFGHIJKLMNOPQRSTUVWXYZ234567ABCDEFG\n");
    stage_bad_auth("auth");
}

TEST(tor_stage_secret_key_only) {
    char app[64], hs[128], err[200] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "tor/onion/hs_ed25519_secret_key", "SECRET");
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), 0);
    T_EQ_INT(mode_of(hs, "hs_ed25519_secret_key"), 0600);
    T_EQ_INT(mode_of(hs, "hs_ed25519_public_key"), -1);
    T_EQ_INT(mode_of(hs, "hostname"), -1);
    char p[200]; snprintf(p, sizeof p, "%s/hs_ed25519_secret_key", hs);
    char *s = read_file(p, NULL);
    T_ASSERT(s != NULL);
    T_EQ_STR(s, "SECRET");
    free(s);
    trm(app);
}

TEST(tor_stage_no_keys_ok) {
    char app[64], hs[128], err[200] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), 0);
    T_EQ_INT(mode_of(app, "hs"), 0700);
    T_EQ_INT(mode_of(hs, "authorized_clients"), 0700);
    T_EQ_INT(mode_of(hs, "hs_ed25519_secret_key"), -1);
    T_EQ_INT(mode_of(hs, "hostname"), -1);
    trm(app);
}

TEST(tor_stage_refuses_symlinked_key) {
    char app[64], hs[128], err[200] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "real_key", "SECRET");
    char dir[200], tgt[200], lnk[200];
    snprintf(dir, sizeof dir, "%s/tor/onion", app); mkdirs(dir);
    snprintf(tgt, sizeof tgt, "%s/real_key", app);
    snprintf(lnk, sizeof lnk, "%s/hs_ed25519_secret_key", dir);
    T_EQ_INT(symlink(tgt, lnk), 0);
    T_ASSERT(tor_stage_onion(app, hs, err, sizeof err) != 0);
    T_CONTAINS(err, "hs_ed25519_secret_key");
    trm(app);
}

TEST(tor_save_onion_copies_back_once) {
    char app[64], hs[128];
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "hs/hs_ed25519_secret_key", "ONE");
    tput(app, "hs/hs_ed25519_public_key", "PUB");
    tput(app, "hs/hostname", "x.onion\n");
    T_EQ_INT(tor_save_onion(hs, app), 0);
    T_EQ_INT(mode_of(app, "tor/onion/hs_ed25519_secret_key") >= 0, 1);
    T_EQ_INT(mode_of(app, "tor/onion/hs_ed25519_public_key") >= 0, 1);
    T_EQ_INT(mode_of(app, "tor/onion/hostname") >= 0, 1);
    tput(app, "hs/hs_ed25519_secret_key", "TWO");
    T_EQ_INT(tor_save_onion(hs, app), 0);
    char p[200]; snprintf(p, sizeof p, "%s/tor/onion/hs_ed25519_secret_key", app);
    char *s = read_file(p, NULL);
    T_ASSERT(s != NULL);
    T_EQ_STR(s, "ONE");
    free(s);
    trm(app);
}

TEST(tor_stage_drops_removed_auth_and_keys) {
    char app[64], hs[128], err[200] = "";
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "tor/onion/hs_ed25519_secret_key", "SECRET");
    tput(app, "tor/onion/hostname", "x.onion\n");
    tput(app, "tor/authorized_clients/laptop.auth", AUTH_OK);
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), 0);
    T_EQ_INT(mode_of(hs, "authorized_clients/laptop.auth"), 0600);
    char c[300];
    snprintf(c, sizeof c, "rm -rf '%s/tor'", app); system(c);
    T_EQ_INT(tor_stage_onion(app, hs, err, sizeof err), 0);
    T_EQ_INT(mode_of(hs, "authorized_clients/laptop.auth"), -1);
    T_EQ_INT(mode_of(hs, "authorized_clients"), 0700);
    T_EQ_INT(mode_of(hs, "hs_ed25519_secret_key"), -1);
    T_EQ_INT(mode_of(hs, "hostname"), -1);
    trm(app);
}

TEST(tor_save_onion_creates_card_folder_and_files) {
    char app[64], hs[128];
    tmk(app); snprintf(hs, sizeof hs, "%s/hs", app);
    tput(app, "hs/hs_ed25519_secret_key", "ONE");
    T_EQ_INT(tor_save_onion(hs, app), 0);
    char p[200]; snprintf(p, sizeof p, "%s/tor/onion/hs_ed25519_secret_key", app);
    char *s = read_file(p, NULL);
    T_ASSERT(s != NULL);
    T_EQ_STR(s, "ONE");
    free(s);
    trm(app);
}

/* ---- process control and remote start/stop (desktop: no /proc, so Tor never runs) ---- */

static void seams_on(char *stage, char *cache) {
    tmk(stage);
    snprintf(cache, 128, "%s/cache", stage);
    mkdir(cache, 0700);
    sshd_stage_root_for_test(stage);
    tor_cache_root_for_test(cache);
}
static void seams_off(const char *stage) {
    sshd_stage_root_for_test(NULL);
    tor_cache_root_for_test(NULL);
    trm(stage);
}

TEST(tor_markers_round_trip) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    tor_mark(TOR_MARK_WANTED, 1);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 1);
    T_EQ_INT(mode_of(stage, TOR_MARK_WANTED), 0600);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    tor_mark(TOR_MARK_WANTED, 1);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 1);
    tor_mark(TOR_MARK_WANTED, 0);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(mode_of(stage, TOR_MARK_WANTED), -1);
    seams_off(stage);
}

TEST(tor_note_round_trip) {
    char stage[64], cache[128], out[200] = "";
    seams_on(stage, cache);
    T_EQ_INT(tor_note(out, sizeof out) == 0, 0);
    tor_set_note("Tor stopped and couldn't be restarted after 5 tries. Choose Remote (Tor) to start it again.");
    T_EQ_INT(tor_note(out, sizeof out), 0);
    T_EQ_STR(out, "Tor stopped and couldn't be restarted after 5 tries. Choose Remote (Tor) to start it again.");
    tor_set_note("second");
    T_EQ_INT(tor_note(out, sizeof out), 0);
    T_EQ_STR(out, "second");
    tor_set_note(NULL);
    T_EQ_INT(tor_note(out, sizeof out) == 0, 0);
    seams_off(stage);
}

TEST(remote_stop_leaves_users_ssh) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    tor_mark(TOR_MARK_WANTED, 1);
    int before = sshd_stop_calls_for_test();
    remote_stop();
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    T_EQ_INT(sshd_stop_calls_for_test(), before);
    seams_off(stage);
}

TEST(remote_stop_stops_ssh_it_started) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    tor_mark(TOR_MARK_WANTED, 1);
    tor_mark(TOR_MARK_STARTED_SSH, 1);
    int before = sshd_stop_calls_for_test();
    remote_stop();
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    T_EQ_INT(sshd_stop_calls_for_test(), before + 1);
    seams_off(stage);
}

TEST(remote_start_refused_on_desktop_clears_markers) {
    char stage[64], cache[128], err[200] = "";
    seams_on(stage, cache);
    tor_set_note("old note");
    fk_config c; config_defaults(&c, 0);
    T_ASSERT(remote_start(&c, err, sizeof err) != 0);
    T_EQ_STR(err, "SSH runs on the device only");
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_marked(TOR_MARK_STARTED_SSH), 0);
    char out[200];
    T_EQ_INT(tor_note(out, sizeof out) == 0, 0);
    seams_off(stage);
}

TEST(tor_start_refused_on_desktop) {
    char stage[64], cache[128], err[200] = "";
    seams_on(stage, cache);
    fk_config c; config_defaults(&c, 0);
    T_ASSERT(tor_start(&c, err, sizeof err) != 0);
    T_EQ_STR(err, "Tor runs on the device only");
    T_EQ_INT(tor_running(), 0);
    seams_off(stage);
}

TEST(tor_state_with_fake_files) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    const char *addr = "abcdefghijklmnopqrstuvwxyz234567abcdefghijklmnopqrstuvwx.onion";
    char line[100]; snprintf(line, sizeof line, "%s\n", addr);
    tput(cache, "tor.log", "Dec 09 [notice] Bootstrapped 100% (done): Done\n");
    tput(stage, "tor/hs/hostname", line);
    char p[300]; snprintf(p, sizeof p, "%s/tor/hs/hostname", stage); chmod(p, 0600);
    snprintf(p, sizeof p, "%s/tor.log", cache); chmod(p, 0600);
    fk_config c; config_defaults(&c, 0);
    tor_state st;
    memset(&st, 0x55, sizeof st);
    tor_state_read(&c, &st);
    T_EQ_INT(st.running, 0);
    T_EQ_INT(st.ready, 0);
    T_EQ_INT(st.pct, 100);
    T_EQ_STR(st.step, "Done");
    T_EQ_STR(st.onion, addr);
    T_EQ_STR(st.note, "");
    seams_off(stage);
}

TEST(tor_state_ignores_bad_hostname_and_missing_log) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    tput(stage, "tor/hs/hostname", "NOTANONION.onion\n");
    char p[300]; snprintf(p, sizeof p, "%s/tor/hs/hostname", stage); chmod(p, 0600);
    tor_set_note("a note");
    fk_config c; config_defaults(&c, 0);
    tor_state st;
    tor_state_read(&c, &st);
    T_EQ_INT(st.pct, 0);
    T_EQ_STR(st.onion, "");
    T_EQ_STR(st.note, "a note");
    seams_off(stage);
}

TEST(tor_cmdline_recognises_tor) {
    static const char wrap[] = "/mnt/SDCARD/App/FieldKit/lib/ld-musl-armhf.so.1\0--library-path\0"
                               "/mnt/SDCARD/App/FieldKit/lib\0/mnt/SDCARD/App/FieldKit/libexec/tor\0-f\0/run/fieldkit/tor/torrc";
    T_EQ_INT(tor_cmdline_is_tor(wrap, sizeof wrap - 1), 1);
    static const char sys[] = "/usr/bin/tor\0-f\0/etc/tor/torrc";
    T_EQ_INT(tor_cmdline_is_tor(sys, sizeof sys - 1), 1);
    static const char db[] = "/mnt/SDCARD/App/FieldKit/bin/dropbear\0-p\0001337";
    T_EQ_INT(tor_cmdline_is_tor(db, sizeof db - 1), 0);
    static const char sh[] = "/bin/sh\0/run/fieldkit/tor";
    T_EQ_INT(tor_cmdline_is_tor(sh, sizeof sh - 1), 0);
    static const char socks[] = "/usr/libexec/torsocks\0x";
    T_EQ_INT(tor_cmdline_is_tor(socks, sizeof socks - 1), 0);
    T_EQ_INT(tor_cmdline_is_tor("", 0), 0);
}

TEST(tor_supervise_gives_up_after_5) {
    char stage[64], cache[128], out[200];
    seams_on(stage, cache);
    fk_config c; config_defaults(&c, 0);   /* desktop: every tor_start fails */
    long t = 5000000;
    tor_supervise_tick(&c, t);             /* not wanted: nothing happens */
    T_EQ_INT(tor_note(out, sizeof out) == 0, 0);
    tor_mark(TOR_MARK_WANTED, 1);
    long ticks[] = {0, 30, 60, 90, 120, 150, 180, 210, 240};
    for (size_t i = 0; i < sizeof ticks / sizeof *ticks; i++) tor_supervise_tick(&c, t + ticks[i]);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 1);   /* five tries, one a minute */
    T_EQ_INT(tor_note(out, sizeof out) == 0, 0);
    tor_supervise_tick(&c, t + 250);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_note(out, sizeof out), 0);
    T_EQ_STR(out, "Tor stopped and couldn't be restarted after 5 tries. Choose Remote (Tor) to start it again.");
    seams_off(stage);
}

TEST(tor_restart_counts_shared_and_reset_by_remote_start) {
    char stage[64], cache[128], err[200];
    seams_on(stage, cache);
    fk_config c; config_defaults(&c, 0);   /* desktop: every tor_start fails */
    long t = 7000000;
    tor_mark(TOR_MARK_WANTED, 1);
    tor_supervise_tick(&c, t);
    tor_supervise_tick(&c, t + 60);
    tor_supervise_tick(&c, t + 120);
    T_EQ_INT(tor_restart_fails(), 3);      /* read back from the stage root, not a static */
    T_ASSERT(remote_start(&c, err, sizeof err) != 0);   /* desktop: SSH refuses, counts still reset */
    T_EQ_INT(tor_restart_fails(), 0);
    tor_mark(TOR_MARK_WANTED, 1);
    tor_supervise_tick(&c, t + 130);       /* due at once: last try was reset too */
    T_EQ_INT(tor_restart_fails(), 1);
    long more[] = {190, 250, 310, 370};
    for (size_t i = 0; i < 4; i++) tor_supervise_tick(&c, t + more[i]);
    T_EQ_INT(tor_restart_fails(), 5);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 1);   /* a full five tries after the restart */
    tor_supervise_tick(&c, t + 380);
    T_EQ_INT(tor_marked(TOR_MARK_WANTED), 0);
    T_EQ_INT(tor_restart_fails(), 0);
    seams_off(stage);
}

TEST(tor_state_elapsed_from_boot_clock) {
    char stage[64], cache[128], v[64], p[300];
    seams_on(stage, cache);
    fk_config c; config_defaults(&c, 0);
    tor_state st;
    tor_state_read(&c, &st);
    T_EQ_INT(st.elapsed_s, 0);             /* never started */
    /* A fresh CI machine may have been up for less than 2 minutes. */
    long up = fk_boot_seconds(), ago = up < 120 ? up : 120;
    snprintf(v, sizeof v, "%ld\n", up - ago);
    tput(stage, "tor/started", v);
    snprintf(p, sizeof p, "%s/tor/started", stage); chmod(p, 0600);
    tor_state_read(&c, &st);
    T_ASSERT(st.elapsed_s >= ago && st.elapsed_s <= ago + 5);
    snprintf(v, sizeof v, "%ld\n", fk_boot_seconds() + 1000);
    tput(stage, "tor/started", v); chmod(p, 0600);
    tor_state_read(&c, &st);
    T_EQ_INT(st.elapsed_s, 0);             /* from a later boot / nonsense */
    tput(stage, "tor/started", "garbage"); chmod(p, 0600);
    tor_state_read(&c, &st);
    T_EQ_INT(st.elapsed_s, 0);
    seams_off(stage);
}

/* cli_status's stdout, captured in-process (the CLI binary can't use the test stage root). */
static char *status_text(const fk_config *c) {
    char path[] = "/tmp/fk_status_XXXXXX";
    int fd = mkstemp(path);
    fflush(stdout);
    int saved = dup(1);
    dup2(fd, 1);
    cli_status(c);
    fflush(stdout);
    dup2(saved, 1);
    close(saved);
    close(fd);
    char *s = read_file(path, NULL);
    unlink(path);
    return s;
}

TEST(cli_status_tor_restarting_and_clock) {
    char stage[64], cache[128];
    seams_on(stage, cache);
    fk_config c; config_defaults(&c, 0);
    char *s = status_text(&c);
    T_CONTAINS(s, "Remote (Tor): off\n");
    T_ASSERT(strstr(s, "clock") == NULL);
    free(s);
    tor_mark(TOR_MARK_WANTED, 1);   /* wanted, tor not running: the watcher restarts it */
    s = status_text(&c);
    T_CONTAINS(s, "Remote (Tor): restarting (Tor stopped; retrying)\n");
    T_ASSERT(strstr(s, "Remote (Tor): off") == NULL);
    T_ASSERT(strstr(s, "clock") == NULL);   /* desktop clock is the system's */
    free(s);
    tput(cache, "tor.log", "[warn] Our clock is 2 days behind the time published in the consensus\n");
    char p[300]; snprintf(p, sizeof p, "%s/tor.log", cache); chmod(p, 0600);
    s = status_text(&c);
    T_CONTAINS(s, "Tor needs the right time");
    free(s);
    unlink(p);
    timesrc_force_for_test(TS_UNSYNCED, NULL);
    s = status_text(&c);
    T_CONTAINS(s, "Tor needs the right time");
    free(s);
    timesrc_init(0);
    seams_off(stage);
}
