#ifndef FK_CLI_H
#define FK_CLI_H
#include "config.h"

/* Shell commands (over SSH or in the terminal). Each returns the process exit code. */

/* fieldkit --list: the presets in presets.conf. */
int cli_list(const fk_config *cfg);
/* fieldkit --run ID [--target VALUE] [--yes]: one preset, through the same steps,
 * scope checks and log as the Presets screen. Asks before running unless yes. */
int cli_run(fk_config *cfg, const char *id, const char *target, int yes);
/* fieldkit --save-found: the last "Find hosts" results here, as a target list. */
int cli_save_found(fk_config *cfg);
/* fieldkit --status: SSH state, who is connected, and how to connect. */
int cli_status(const fk_config *cfg);
#endif
