#include "t.h"
#include "../src/scope.h"
#include "../src/netinfo.h"
#include <stdlib.h>
#include <unistd.h>

TEST(target_ip_ok) {
    target t;
    T_EQ_INT(target_parse("192.168.1.10", &t), 0);
    T_EQ_INT(t.kind, TGT_IP);
    T_EQ_INT(t.ip, 0xC0A8010A);
    T_EQ_INT(t.prefix, 32);
}

TEST(target_cidr_ok) {
    target t;
    T_EQ_INT(target_parse("10.0.0.0/8", &t), 0);
    T_EQ_INT(t.kind, TGT_CIDR);
    T_EQ_INT(t.prefix, 8);
}

TEST(target_host_ok) {
    target t;
    T_EQ_INT(target_parse("scanme.nmap.org", &t), 0);
    T_EQ_INT(t.kind, TGT_HOST);
    T_EQ_INT(target_parse("printer-2", &t), 0);
}

TEST(target_rejects) {
    target t;
    const char *bad[] = {"256.1.1.1", "10.0.0.0/33", "-bad.com", "a;b", "1.2.3", "", "10.0.0.1/", "01.2.3.4",
                         "bad-.com", "a..b", "1.2.3.4 5", "$(reboot)", "10.0.0.0/-1", "123"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        if (target_parse(bad[i], &t) == 0) T_FAIL("accepted '%s'", bad[i]);
}

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w"); fputs(text, f); fclose(f);
}

TEST(targets_rejects_bad_line_with_lineno) {
    const char *p = "/tmp/fk_targets_bad.txt";
    write_file(p, "# c\n10.0.0.1\n\nexample.com;reboot\n");
    target_list l;
    T_EQ_INT(targets_load(p, &l), -1);
    T_CONTAINS(l.err, "fk_targets_bad.txt: line 4");
    T_CONTAINS(l.err, "'example.com;reboot' is not an IP, CIDR range or hostname");
    targets_free(&l);
    unlink(p);
}

TEST(targets_dedupes_and_comments) {
    const char *p = "/tmp/fk_targets_ok.txt";
    write_file(p, "  10.0.0.1  \n# comment\n10.0.0.1\nhost.lan # trailing\n192.168.0.0/24\n");
    target_list l;
    T_EQ_INT(targets_load(p, &l), 0);
    T_EQ_INT(l.n, 3);
    T_EQ_STR(l.items[1].text, "host.lan");
    targets_free(&l);
    unlink(p);
}

TEST(targets_missing_file) {
    target_list l;
    T_EQ_INT(targets_load("/nonexistent/x.txt", &l), -1);
    T_CONTAINS(l.err, "x.txt");
    targets_free(&l);
}

TEST(scope_24_ok) {
    char cidr[32], err[160];
    T_EQ_INT(scope_current_subnet(0xC0A80117, 24, cidr, sizeof cidr, err, sizeof err), 0);
    T_EQ_STR(cidr, "192.168.1.0/24");
    T_EQ_INT(scope_current_subnet(0x0A000105, 22, cidr, sizeof cidr, err, sizeof err), 0);
    T_EQ_STR(cidr, "10.0.0.0/22");
}

TEST(scope_too_large) {
    char cidr[32], err[160];
    T_ASSERT(scope_current_subnet(0x0A000001, 16, cidr, sizeof cidr, err, sizeof err) != 0);
    T_EQ_STR(err, "Subnet /16 is larger than /22. Put the range in a target list to scan it.");
}

TEST(scope_not_connected) {
    char cidr[32], err[160];
    T_ASSERT(scope_current_subnet(0, 0, cidr, sizeof cidr, err, sizeof err) != 0);
    T_EQ_STR(err, "Not connected to a network");
}

TEST(netinfo_missing_iface) {
    netinfo ni;
    T_ASSERT(netinfo_read("nosuchif9", &ni) != 0);
    T_EQ_INT(ni.ip, 0);
}

TEST(parse_proc_route) {
    const char *text =
        "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
        "wlan0\t0001A8C0\t00000000\t0001\t0\t0\t0\t00FFFFFF\t0\t0\t0\n"
        "wlan0\t00000000\t0101A8C0\t0003\t0\t0\t0\t00000000\t0\t0\t0\n";
    char gw[48];
    T_EQ_INT(netinfo_parse_proc_route(text, "wlan0", gw, sizeof gw), 0);
    T_EQ_STR(gw, "192.168.1.1");
    T_ASSERT(netinfo_parse_proc_route(text, "eth0", gw, sizeof gw) != 0);
}

TEST(parse_wpa_status) {
    char ssid[96];
    T_EQ_INT(netinfo_parse_wpa_status("bssid=aa:bb\nfreq=2437\nssid=LabNet\nid=0\n", ssid, sizeof ssid), 0);
    T_EQ_STR(ssid, "LabNet");
    T_ASSERT(netinfo_parse_wpa_status("wpa_state=DISCONNECTED\n", ssid, sizeof ssid) != 0);
    T_EQ_STR(ssid, "-");
}

TEST(parse_mac_route) {
    char gw[48];
    T_EQ_INT(netinfo_parse_mac_route("   route to: default\ndestination: default\n    gateway: 192.168.86.1\n  interface: en0\n", gw, sizeof gw), 0);
    T_EQ_STR(gw, "192.168.86.1");
}

TEST(netinfo_cidr) {
    netinfo ni = {"wlan0", 0xC0A80117, 24, "", ""};
    char s[48];
    netinfo_cidr_str(&ni, s, sizeof s);
    T_EQ_STR(s, "192.168.1.23/24");
    ni.ip = 0;
    netinfo_cidr_str(&ni, s, sizeof s);
    T_EQ_STR(s, "");
}
