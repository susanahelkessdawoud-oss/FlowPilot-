#ifndef FP_PROTOCOL_H
#define FP_PROTOCOL_H

#include <json-glib/json-glib.h>
#include <stddef.h>
#include <stdint.h>

#include "flowpilot/err.h"
#include "flowpilot/util.h"

#define FP_MAX_FRAME (1024u * 1024u)

/* ---- framing: [u32 big-endian length][payload] ---- */
typedef struct {
    fp_buf buf;
} fp_frame_reader;

void fp_frame_reader_init(fp_frame_reader *r);
void fp_frame_reader_free(fp_frame_reader *r);
int fp_frame_reader_feed(fp_frame_reader *r, const void *data, size_t n);
/* 1 = a frame was extracted (*payload is a malloc'd, NUL-terminated copy; caller frees),
 * 0 = need more data, FP_ETOOBIG = announced length > FP_MAX_FRAME,
 * FP_EPROTO = zero-length frame. After an error the stream is unusable. */
int fp_frame_reader_next(fp_frame_reader *r, char **payload, size_t *len);
/* Appends header+payload to out. FP_ETOOBIG if len > FP_MAX_FRAME. */
int fp_frame_encode(fp_buf *out, const char *payload, size_t len);

/* ---- envelope ---- */
typedef struct {
    int64_t request_id;
    char *type;
    JsonNode *payload; /* owned; always an object (empty if absent) */
} fp_msg;

void fp_msg_clear(fp_msg *m);
/* FP_OK, FP_EPROTO (not a JSON object), or FP_EINVAL (missing/invalid envelope field; the
 * request_id is still filled when readable). For FP_EINVAL, err is "BAD_VERSION" when
 * protocol_version != FP_PROTOCOL_VERSION, otherwise "BAD_REQUEST". */
int fp_msg_parse(const char *json, size_t len, fp_msg *out, char *err, size_t errsz);

/* Builders return malloc'd JSON text. `payload`/`data` nodes are consumed (ownership taken). */
char *fp_json_to_string(JsonNode *node, size_t *len);
char *fp_msg_build_request(int64_t request_id, const char *type, JsonNode *payload, size_t *len);
char *fp_msg_build_ok(int64_t request_id, JsonNode *data, size_t *len);
char *fp_msg_build_error(int64_t request_id, const char *code, const char *message, size_t *len);
/* fields: JSON object that gets "event":name added. */
char *fp_msg_build_event(const char *event, JsonNode *fields, size_t *len);

/* ---- small JSON helpers (NULL-safe) ---- */
JsonNode *fp_json_object_node(JsonObject *take);
const char *fp_json_str(JsonObject *o, const char *key, const char *dflt);
int64_t fp_json_int(JsonObject *o, const char *key, int64_t dflt);
bool fp_json_has_int(JsonObject *o, const char *key);
bool fp_json_bool(JsonObject *o, const char *key, bool dflt);
JsonNode *fp_json_parse(const char *text, size_t len); /* NULL on error; caller unrefs */

#endif
