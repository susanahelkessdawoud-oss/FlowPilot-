/* flowpilotctl — scriptable CLI IPC client for FlowPilot Engine.
 *
 * Usage:
 *   flowpilotctl [--socket PATH] ping
 *   flowpilotctl [--socket PATH] status
 *   flowpilotctl [--socket PATH] dashboard
 *   flowpilotctl [--socket PATH] list
 *   flowpilotctl [--socket PATH] get <id>
 *   flowpilotctl [--socket PATH] create <workflow.json>
 *   flowpilotctl [--socket PATH] validate <workflow.json>
 *   flowpilotctl [--socket PATH] delete <id>
 *   flowpilotctl [--socket PATH] run <workflow_id> [--wait] [--concurrency N]
 *   flowpilotctl [--socket PATH] cancel <execution_id>
 *   flowpilotctl [--socket PATH] exec-status <execution_id>
 *   flowpilotctl [--socket PATH] logs <execution_id> [--stream stdout|stderr] [--search STR]
 *   flowpilotctl [--socket PATH] metrics [execution_id]
 *   flowpilotctl [--socket PATH] history
 *   flowpilotctl [--socket PATH] shutdown
 *   flowpilotctl [--socket PATH] raw <MESSAGE_TYPE> [JSON_PAYLOAD]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "flowpilot/client.h"
#include "flowpilot/err.h"
#include "flowpilot/ipc.h"
#include "flowpilot/protocol.h"
#include "flowpilot/version.h"

static char *read_file_text(const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = '\0';
    if (out_len) {
        *out_len = n;
    }
    return buf;
}

static int print_resp_and_exit(JsonNode *resp)
{
    JsonObject *ro = json_node_get_object(resp);
    bool ok = fp_json_bool(ro, "ok", false);
    char *txt = fp_json_to_string(resp, NULL);
    if (txt) {
        printf("%s\n", txt);
        free(txt);
    }
    json_node_unref(resp);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    char sock[256];
    fp_ipc_default_path(sock, sizeof sock);
    int i = 1;
    while (i < argc) {
        if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
            snprintf(sock, sizeof sock, "%s", argv[i + 1]);
            i += 2;
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("flowpilotctl %s\n", fp_version());
            return 0;
        } else {
            break;
        }
    }
    if (i >= argc) {
        fprintf(stderr, "usage: flowpilotctl [--socket PATH] <command> [args...]\n");
        return 2;
    }
    const char *cmd = argv[i++];
    char err[200];
    fp_client *c = fp_client_open(sock, err, sizeof err);
    if (!c) {
        fprintf(stderr, "flowpilotctl: %s\n", err);
        return 1;
    }

    JsonNode *resp = NULL;
    int rc = FP_OK;

    if (strcmp(cmd, "ping") == 0) {
        rc = fp_client_call(c, "PING", NULL, 5000, &resp);
    } else if (strcmp(cmd, "status") == 0) {
        rc = fp_client_call(c, "GET_ENGINE_STATUS", NULL, 5000, &resp);
    } else if (strcmp(cmd, "dashboard") == 0) {
        rc = fp_client_call(c, "GET_DASHBOARD", NULL, 5000, &resp);
    } else if (strcmp(cmd, "list") == 0) {
        rc = fp_client_call(c, "LIST_WORKFLOWS", NULL, 5000, &resp);
    } else if (strcmp(cmd, "history") == 0) {
        rc = fp_client_call(c, "GET_EXECUTION_HISTORY", NULL, 5000, &resp);
    } else if (strcmp(cmd, "shutdown") == 0) {
        rc = fp_client_call(c, "SHUTDOWN_ENGINE", NULL, 5000, &resp);
    } else if ((strcmp(cmd, "get") == 0 || strcmp(cmd, "delete") == 0) && i < argc) {
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "id", atoll(argv[i]));
        rc = fp_client_call(c, strcmp(cmd, "get") == 0 ? "GET_WORKFLOW" : "DELETE_WORKFLOW",
                            fp_json_object_node(p), 5000, &resp);
    } else if ((strcmp(cmd, "create") == 0 || strcmp(cmd, "validate") == 0) && i < argc) {
        size_t flen = 0;
        char *ftxt = read_file_text(argv[i], &flen);
        if (!ftxt) {
            fprintf(stderr, "flowpilotctl: cannot read %s\n", argv[i]);
            fp_client_close(c);
            return 1;
        }
        JsonNode *wn = fp_json_parse(ftxt, flen);
        free(ftxt);
        if (!wn) {
            fprintf(stderr, "flowpilotctl: invalid JSON in %s\n", argv[i]);
            fp_client_close(c);
            return 1;
        }
        JsonObject *p = json_object_new();
        json_object_set_member(p, "workflow", wn);
        rc = fp_client_call(c, strcmp(cmd, "create") == 0 ? "CREATE_WORKFLOW" : "VALIDATE_WORKFLOW",
                            fp_json_object_node(p), 5000, &resp);
    } else if (strcmp(cmd, "run") == 0 && i < argc) {
        int64_t wid = atoll(argv[i++]);
        bool wait_done = false;
        int conc = 0;
        while (i < argc) {
            if (strcmp(argv[i], "--wait") == 0) {
                wait_done = true;
                i++;
            } else if (strcmp(argv[i], "--concurrency") == 0 && i + 1 < argc) {
                conc = atoi(argv[i + 1]);
                i += 2;
            } else {
                break;
            }
        }
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "workflow_id", wid);
        if (conc > 0) {
            json_object_set_int_member(p, "max_concurrency", conc);
        }
        rc = fp_client_call(c, "RUN_WORKFLOW", fp_json_object_node(p), 10000, &resp);
        if (rc == FP_OK && wait_done && fp_json_bool(json_node_get_object(resp), "ok", false)) {
            int64_t eid =
                fp_json_int(json_object_get_object_member(json_node_get_object(resp), "data"),
                            "execution_id", 0);
            json_node_unref(resp);
            resp = NULL;
            for (;;) {
                JsonObject *sp = json_object_new();
                json_object_set_int_member(sp, "execution_id", eid);
                rc = fp_client_call(c, "GET_EXECUTION_STATUS", fp_json_object_node(sp), 10000,
                                    &resp);
                if (rc != FP_OK || !fp_json_bool(json_node_get_object(resp), "ok", false)) {
                    break;
                }
                JsonObject *eo = json_object_get_object_member(
                    json_object_get_object_member(json_node_get_object(resp), "data"), "execution");
                if (strcmp(fp_json_str(eo, "status", ""), "RUNNING") != 0) {
                    break;
                }
                json_node_unref(resp);
                resp = NULL;
                usleep(40000);
            }
        }
    } else if (strcmp(cmd, "cancel") == 0 && i < argc) {
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "execution_id", atoll(argv[i]));
        rc = fp_client_call(c, "CANCEL_WORKFLOW", fp_json_object_node(p), 5000, &resp);
    } else if (strcmp(cmd, "exec-status") == 0 && i < argc) {
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "execution_id", atoll(argv[i]));
        rc = fp_client_call(c, "GET_EXECUTION_STATUS", fp_json_object_node(p), 5000, &resp);
    } else if (strcmp(cmd, "logs") == 0 && i < argc) {
        JsonObject *p = json_object_new();
        json_object_set_int_member(p, "execution_id", atoll(argv[i++]));
        while (i + 1 < argc) {
            if (strcmp(argv[i], "--stream") == 0) {
                json_object_set_string_member(p, "stream", argv[i + 1]);
                i += 2;
            } else if (strcmp(argv[i], "--search") == 0) {
                json_object_set_string_member(p, "search", argv[i + 1]);
                i += 2;
            } else {
                break;
            }
        }
        rc = fp_client_call(c, "GET_TASK_LOGS", fp_json_object_node(p), 5000, &resp);
    } else if (strcmp(cmd, "metrics") == 0) {
        JsonObject *p = json_object_new();
        if (i < argc) {
            json_object_set_int_member(p, "execution_id", atoll(argv[i]));
        }
        rc = fp_client_call(c, "GET_PROCESS_METRICS", fp_json_object_node(p), 5000, &resp);
    } else if (strcmp(cmd, "raw") == 0 && i < argc) {
        const char *mtype = argv[i++];
        JsonNode *pl = NULL;
        if (i < argc) {
            pl = fp_json_parse(argv[i], strlen(argv[i]));
        }
        rc = fp_client_call(c, mtype, pl, 5000, &resp);
    } else {
        fprintf(stderr, "flowpilotctl: unknown or incomplete command '%s'\n", cmd);
        fp_client_close(c);
        return 2;
    }

    fp_client_close(c);
    if (rc != FP_OK || !resp) {
        fprintf(stderr, "flowpilotctl: request failed (%s)\n", fp_strerror(rc));
        return 1;
    }
    return print_resp_and_exit(resp);
}
