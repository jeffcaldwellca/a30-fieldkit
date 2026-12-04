#ifndef FK_SSHD_H
#define FK_SSHD_H
#include <stddef.h>
#include "config.h"

int sshd_stage_keys(const char *app_dir, const char *stage_dir, char *err, size_t n);
int sshd_start(const fk_config *cfg, char *err, size_t n);
int sshd_running(void);
void sshd_stop(void);
#endif
