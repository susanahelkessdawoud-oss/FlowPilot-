#ifndef FP_CLIENT_H
#define FP_CLIENT_H

#include "flowpilot/protocol.h"

/* Blocking client used by flowpilotctl and tests. (The GUI uses the same framing
 * with a non-blocking main-loop watch.) */
typedef struct fp_client fp_client;

fp_client *fp_client_open(const char *path, char *err, size_t errsz);
void fp_client_close(fp_client *c);
int fp_client_fd(const fp_client *c);

/* Sends a request and waits for its RESPONSE (events received meanwhile are queued).
 * payload is consumed. On success *response is the RESPONSE payload object
 * ({"ok":..,"data"|"error":..}); caller json_node_unref()s it.
 * Returns FP_OK, FP_EIO (socket error), FP_EAGAIN (timeout), FP_EPROTO, FP_EEOF. */
int fp_client_call(fp_client *c, const char *type, JsonNode *payload, int timeout_ms,
                   JsonNode **response);
/* Sends raw bytes (for malformed-input tests). */
int fp_client_send_raw(fp_client *c, const void *data, size_t n);
/* Waits for the next frame of any kind and returns its parsed full envelope (caller unrefs). */
int fp_client_read_frame(fp_client *c, int timeout_ms, JsonNode **envelope);
/* Waits for / pops an EVENT envelope's payload. */
int fp_client_next_event(fp_client *c, int timeout_ms, JsonNode **event_payload);

#endif
