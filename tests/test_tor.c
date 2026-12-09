#include "t.h"
#include "../src/tor.h"
#include "../src/config.h"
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
