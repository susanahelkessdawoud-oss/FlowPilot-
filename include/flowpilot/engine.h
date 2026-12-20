#ifndef FP_ENGINE_H
#define FP_ENGINE_H

#include <stdbool.h>

typedef struct {
    const char *socket_path; /* NULL => default path */
    const char *db_path;     /* NULL => default path ($XDG_DATA_HOME/flowpilot/flowpilot.db or
                                ./flowpilot.db) */
} fp_engine_config;

/* Runs the single-threaded FlowPilot Engine daemon until SHUTDOWN_ENGINE or SIGTERM/SIGINT.
 * Returns 0 on clean shutdown, non-zero on startup failure. */
int fp_engine_run(const fp_engine_config *cfg);

#endif
