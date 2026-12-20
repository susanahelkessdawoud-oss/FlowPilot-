/* flowpilot-engine CLI entry point */
#include <stdio.h>
#include <string.h>

#include "flowpilot/engine.h"
#include "flowpilot/version.h"

static void usage(void)
{
    fprintf(stderr, "usage: flowpilot-engine [--socket PATH] [--db PATH] [--version]\n");
}

int main(int argc, char **argv)
{
    fp_engine_config cfg = {0};
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
            cfg.socket_path = argv[++i];
        } else if (strcmp(argv[i], "--db") == 0 && i + 1 < argc) {
            cfg.db_path = argv[++i];
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("flowpilot-engine %s\n", fp_version());
            return 0;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage();
            return 0;
        } else {
            usage();
            return 2;
        }
    }
    return fp_engine_run(&cfg);
}
