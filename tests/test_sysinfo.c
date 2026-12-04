#include "t.h"
#include "../src/sysinfo.h"

TEST(pmset_parses_percent_and_charging) {
    int pct, ch;
    T_EQ_INT(sysinfo_parse_pmset("Now drawing from 'AC Power'\n -InternalBattery-0 (id=123)\t87%; charging; 0:42 remaining present: true\n", &pct, &ch), 0);
    T_EQ_INT(pct, 87);
    T_EQ_INT(ch, 1);
    T_EQ_INT(sysinfo_parse_pmset(" -InternalBattery-0 (id=1)\t5%; discharging; 0:10 remaining\n", &pct, &ch), 0);
    T_EQ_INT(pct, 5);
    T_EQ_INT(ch, 0);
    T_ASSERT(sysinfo_parse_pmset("Now drawing from 'AC Power'\n", &pct, &ch) != 0);
}

TEST(proc_wireless_parses_quality_and_level) {
    const char *t =
        "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
        " face | tus | link level noise |  nwid  crypt   frag  retry   misc | beacon | 22\n"
        "  wlan0: 0000   54.  -56.  -256        0      0      0      0      0        0\n";
    int q, dbm;
    T_EQ_INT(sysinfo_parse_proc_wireless(t, "wlan0", &q, &dbm), 0);
    T_EQ_INT(q, 54);
    T_EQ_INT(dbm, -56);
    T_ASSERT(sysinfo_parse_proc_wireless(t, "eth0", &q, &dbm) != 0);
}

TEST(bars_from_quality) {
    T_EQ_INT(sysinfo_bars(0), 0);
    T_EQ_INT(sysinfo_bars(10), 1);
    T_EQ_INT(sysinfo_bars(30), 2);
    T_EQ_INT(sysinfo_bars(45), 3);
    T_EQ_INT(sysinfo_bars(60), 4);
    T_EQ_INT(sysinfo_bars(99), 4);
}
