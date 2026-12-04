/* Stub until Task 10. */
#include "sshd.h"
#include <stdio.h>
int sshd_stage_keys(const char *a, const char *s, char *err, size_t n) { (void)a; (void)s; snprintf(err, n, "not implemented"); return -1; }
int sshd_start(const fk_config *cfg, char *err, size_t n) { (void)cfg; snprintf(err, n, "SSH runs on the device only"); return -1; }
int sshd_running(void) { return 0; }
void sshd_stop(void) {}
