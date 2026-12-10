#include "t.h"
#include "../src/config.h"
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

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
    T_EQ_INT(c.ssh_port, 1337);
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

static char *set_and_read(const char *before, const char *s, const char *k, const char *v, int *rc) {
    char p[64], err[200] = "";
    write_tmp(p, before);
    *rc = config_set_value(p, s, k, v, err, sizeof err);
    char *after = read_file(p, NULL);
    unlink(p);
    return after;
}

TEST(config_set_replaces_value_keeping_the_rest) {
    int rc;
    char *t = set_and_read("# top\n[ssh]\n# Keep SSH running.\nport = 1337\nkeep_running = no\n\n[time]\nntp_server = x\n",
                           "ssh", "keep_running", "yes", &rc);
    T_EQ_INT(rc, 0);
    T_EQ_STR(t, "# top\n[ssh]\n# Keep SSH running.\nport = 1337\nkeep_running = yes\n\n[time]\nntp_server = x\n");
    free(t);
}

TEST(config_set_only_touches_the_named_section) {
    int rc;
    char *t = set_and_read("[other]\nkeep_running = no\n[ssh]\n  keep_running=no\r\n# keep_running = no\n",
                           "ssh", "keep_running", "yes", &rc);
    T_EQ_INT(rc, 0);
    T_EQ_STR(t, "[other]\nkeep_running = no\n[ssh]\nkeep_running = yes\r\n# keep_running = no\n");
    free(t);
}

TEST(config_set_adds_missing_key_to_its_section) {
    int rc;
    char *t = set_and_read("[ssh]\nport = 1337\n\n[time]\nntp_server = x\n", "ssh", "keep_running", "yes", &rc);
    T_EQ_INT(rc, 0);
    T_EQ_STR(t, "[ssh]\nport = 1337\nkeep_running = yes\n\n[time]\nntp_server = x\n");
    free(t);
}

TEST(config_set_adds_missing_section) {
    int rc;
    char *t = set_and_read("[time]\nntp_server = x", "ssh", "keep_running", "yes", &rc);
    T_EQ_INT(rc, 0);
    T_EQ_STR(t, "[time]\nntp_server = x\n\n[ssh]\nkeep_running = yes\n");
    free(t);
}

TEST(config_set_creates_missing_file_and_round_trips) {
    char d[64] = "/tmp/fk_cfgset_XXXXXX", p[128], err[200] = "";
    T_ASSERT(mkdtemp(d) != NULL);
    snprintf(p, sizeof p, "%s/fieldkit.conf", d);
    T_EQ_INT(config_set_value(p, "ssh", "keep_running", "yes", err, sizeof err), 0);
    fk_config c; config_defaults(&c, 1);
    T_EQ_INT(config_load(&c, p, err, sizeof err), 0);
    T_EQ_INT(c.ssh_keep_running, 1);
    unlink(p); rmdir(d);
}

TEST(config_set_reports_failure) {
    char d[64] = "/tmp/fk_cfgset_XXXXXX", p[128], err[200] = "";
    T_ASSERT(mkdtemp(d) != NULL);
    snprintf(p, sizeof p, "%s/fieldkit.conf", d);
    mkdir(p, 0755);   /* a directory where the file should be */
    T_ASSERT(config_set_value(p, "ssh", "keep_running", "yes", err, sizeof err) != 0);
    T_ASSERT(err[0] != 0);
    rmdir(p); rmdir(d);
}

TEST(config_stop_after_idle) {
    char p[64]; fk_config c; char err[128] = "";
    config_defaults(&c, 1);
    T_EQ_INT(c.ssh_stop_after_idle, 120);
    write_tmp(p, "[ssh]\nstop_after_idle = 0\n");
    T_EQ_INT(config_load(&c, p, err, sizeof err), 0);
    unlink(p);
    T_EQ_INT(c.ssh_stop_after_idle, 0);
    write_tmp(p, "[ssh]\nstop_after_idle = -5\n");
    T_ASSERT(config_load(&c, p, err, sizeof err) != 0);
    unlink(p);
}

TEST(config_screen_off_after) {
    char p[64]; fk_config c; char err[128] = "";
    config_defaults(&c, 1);
    T_EQ_INT(c.screen_off_after, 0);
    write_tmp(p, "[display]\nscreen_off_after = 5\n");
    T_EQ_INT(config_load(&c, p, err, sizeof err), 0);
    unlink(p);
    T_EQ_INT(c.screen_off_after, 5);
    write_tmp(p, "[display]\nscreen_off_after = -1\n");
    T_ASSERT(config_load(&c, p, err, sizeof err) != 0);
    unlink(p);
}

TEST(config_tor_start_with_app) {
    char p[64]; fk_config c; char err[128] = "";
    config_defaults(&c, 1);
    T_EQ_INT(c.tor_start_with_app, 0);
    write_tmp(p, "[tor]\nstart_with_app = yes\n");
    T_EQ_INT(config_load(&c, p, err, sizeof err), 0);
    unlink(p);
    T_EQ_INT(c.tor_start_with_app, 1);
    write_tmp(p, "[tor]\nstart_with_app = maybe\n");
    T_ASSERT(config_load(&c, p, err, sizeof err) != 0);
    unlink(p);
}
