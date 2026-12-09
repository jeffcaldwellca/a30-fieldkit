#include "t.h"
#include "../src/tor.h"
#include "../src/config.h"
#include "../src/transcript.h"
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

TEST(tor_paths_layout) {
    tor_paths p;
    tor_paths_for("/run/fieldkit", &p);
    T_EQ_STR(p.dir, "/run/fieldkit/tor");
    T_EQ_STR(p.data, "/run/fieldkit/tor/data");
    T_EQ_STR(p.hs, "/run/fieldkit/tor/hs");
    T_EQ_STR(p.torrc, "/run/fieldkit/tor/torrc");
    T_EQ_STR(p.log, "/run/fieldkit/tor/tor.log");
    T_EQ_STR(p.pid, "/run/fieldkit/tor/tor.pid");
}

TEST(tor_torrc_contents) {
    char root[64] = "/tmp/fk_tor_XXXXXX";
    T_ASSERT(mkdtemp(root) != NULL);
    tor_paths p;
    tor_paths_for(root, &p);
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
    tput(app, "tor/authorized_clients/laptop.auth", "auth");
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
    tput(app, "tor/authorized_clients/laptop.auth", "auth");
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
