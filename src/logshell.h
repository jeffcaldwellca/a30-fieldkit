#ifndef FK_LOGSHELL_H
#define FK_LOGSHELL_H
#include "config.h"
/* Entry for `fieldkit --log-shell` (Dropbear's forced command). Returns the exit code. */
int logshell_main(const fk_config *cfg);
/* scp/rsync/sftp: binary data that is passed through, not recorded. */
int logshell_is_transfer(const char *cmd);
#endif
