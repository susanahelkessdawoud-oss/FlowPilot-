#ifndef FP_IPC_H
#define FP_IPC_H

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>

#include "flowpilot/protocol.h"

/* Single-threaded, poll()-driven Unix-socket server. The engine owns the poll()
 * call: it asks fp_ipc_prepare() for the descriptors to watch, calls poll(), then
 * hands the results to fp_ipc_dispatch(). */

typedef struct fp_ipc fp_ipc;
typedef struct fp_ipc_client fp_ipc_client;
typedef void (*fp_ipc_handler)(void *ctx, fp_ipc_client *c, const fp_msg *msg);

#define FP_IPC_MAX_CLIENTS 64
#define FP_IPC_MAX_OUTBUF (16u * 1024u * 1024u)

/* Default socket path: $FLOWPILOT_SOCKET, else $XDG_RUNTIME_DIR/flowpilot/engine.sock,
 * else /tmp/flowpilot-<uid>/engine.sock. Writes into buf. */
void fp_ipc_default_path(char *buf, size_t size);

/* Creates the (0700) directory, refuses to replace a live socket (FP_EBUSY), removes
 * a stale one, binds (0600) and listens. */
fp_ipc *fp_ipc_listen(const char *path, fp_ipc_handler h, void *ctx, int *rc, char *err,
                      size_t errsz);
void fp_ipc_close(fp_ipc *s); /* closes clients, listening socket, unlinks the path */

/* Fills fds[] (capacity FP_IPC_MAX_CLIENTS+1); returns the number of entries. */
size_t fp_ipc_prepare(fp_ipc *s, struct pollfd *fds);
/* Processes the results of poll() for the array produced by fp_ipc_prepare. */
void fp_ipc_dispatch(fp_ipc *s, const struct pollfd *fds, size_t n);
size_t fp_ipc_client_count(const fp_ipc *s);

/* Responses/events. These take ownership of nothing; payload strings are copied. */
void fp_ipc_reply_ok(fp_ipc_client *c, int64_t request_id, JsonNode *data /* consumed */);
void fp_ipc_reply_error(fp_ipc_client *c, int64_t request_id, const char *code,
                        const char *message);
void fp_ipc_broadcast_event(fp_ipc *s, const char *event, JsonNode *fields /* consumed */);
fp_ipc *fp_ipc_client_server(fp_ipc_client *c);

/* Event topics a client may subscribe to (SUBSCRIBE). A client with no subscription receives
 * every event (backward compatible). Lifecycle events (execution_started/finished,
 * task_state) belong to FP_TOPIC_STATE, task_log to FP_TOPIC_LOGS; there is no metrics event
 * stream yet, so FP_TOPIC_METRICS is accepted but currently delivers nothing. Events that
 * belong to no topic (workflows_changed) are always delivered. */
#define FP_TOPIC_STATE 1u
#define FP_TOPIC_LOGS 2u
#define FP_TOPIC_METRICS 4u
#define FP_IPC_MAX_SUBS 8
/* Returns the new subscription id (>0, unique per connection) or 0 if the table is full.
 * execution_id 0 = all executions. */
int fp_ipc_client_subscribe(fp_ipc_client *c, unsigned topics, int64_t execution_id);
/* Returns false if no such subscription. */
bool fp_ipc_client_unsubscribe(fp_ipc_client *c, int sub_id);

#endif
