#include "t.h"
#include "../src/config.h"
#include <stdlib.h>
#include <unistd.h>

static int write_tmp(char *path, const char *text) {
    strcpy(path, "/tmp/fk_cfg_XXXXXX");
    int fd = mkstemp(path);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w"); fputs(text, f); fclose(f);
    return 0;
}

TEST(ini_named_sections) {
    ini_entry *e; int n; char err[128];
    T_EQ_INT(ini_parse("[preset x]\nname = Foo\n", &e, &n, err, sizeof err), 0);
    T_EQ_INT(n, 1);
    T_EQ_STR(e[0].section, "preset x");
    T_EQ_STR(e[0].key, "name");
    T_EQ_STR(e[0].value, "Foo");
    T_EQ_INT(e[0].line, 2);
    free(e);
}

TEST(ini_trims_and_comments) {
    ini_entry *e; int n; char err[128];
    T_EQ_INT(ini_parse("# top\n;also\n[ a ]\n  k  =  v w  \n\n", &e, &n, err, sizeof err), 0);
    T_EQ_INT(n, 1);
    T_EQ_STR(e[0].section, "a");
    T_EQ_STR(e[0].value, "v w");
    free(e);
}

TEST(ini_line_without_equals_errors) {
    ini_entry *e = NULL; int n; char err[128] = "";
    T_ASSERT(ini_parse("[a]\njunk\n", &e, &n, err, sizeof err) != 0);
    T_CONTAINS(err, "line 2");
    free(e);
}

TEST(config_overrides) {
    char p[64]; fk_config c; char err[128];
    write_tmp(p, "[display]\nrotation = 90\n[logging]\nsessions = off\n[quick]\n1 = whoami\n[buttons]\na = 30\n");
    config_defaults(&c, 1);
    T_EQ_INT(config_load(&c, p, err, sizeof err), 0);
    unlink(p);
    T_EQ_INT(c.rotation, 90);
    T_EQ_INT(c.sessions_log, 0);
    T_EQ_STR(c.quick[0], "whoami");
    T_EQ_INT(c.keycode[FK_BTN_A], 30);
}

TEST(config_defaults_device) {
    fk_config c;
    config_defaults(&c, 1);
    T_EQ_INT(c.rotation, 270);
    T_EQ_STR(c.iface, "wlan0");
    T_EQ_INT(c.ssh_port, 2222);
    T_EQ_INT(c.sessions_log, 1);
    T_EQ_INT(c.keycode[FK_BTN_MENU], 1);
    T_EQ_INT(c.keycode[FK_BTN_SELECT], 97);
    T_EQ_INT(c.nquick, 5);
    T_EQ_STR(c.quick[0], "ls -la");
}

TEST(config_bad_rotation_errors) {
    char p[64]; fk_config c; char err[128] = "";
    write_tmp(p, "[display]\nrotation = 45\n");
    config_defaults(&c, 1);
    T_ASSERT(config_load(&c, p, err, sizeof err) != 0);
    unlink(p);
    T_CONTAINS(err, "line 2");
}

TEST(config_missing_file_ok) {
    fk_config c; char err[128];
    config_defaults(&c, 0);
    T_EQ_INT(config_load(&c, "/nonexistent/fieldkit.conf", err, sizeof err), 0);
    fk_config d; config_defaults(&d, 0);
    T_EQ_STR(c.iface, d.iface);
}

TEST(config_desktop_defaults_exist_here) {
    /* The desktop build's default shell must exist on the machine it runs on. */
    fk_config c; config_defaults(&c, 0);
    T_EQ_INT(access(c.shell, X_OK), 0);
}
