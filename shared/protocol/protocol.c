#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/err.h"
#include "flowpilot/protocol.h"
#include "flowpilot/version.h"

void fp_frame_reader_init(fp_frame_reader *r)
{
    fp_buf_init(&r->buf);
}

void fp_frame_reader_free(fp_frame_reader *r)
{
    fp_buf_free(&r->buf);
}

int fp_frame_reader_feed(fp_frame_reader *r, const void *data, size_t n)
{
    return fp_buf_append(&r->buf, data, n);
}

int fp_frame_reader_next(fp_frame_reader *r, char **payload, size_t *len)
{
    if (r->buf.len < 4) {
        return 0;
    }
    uint32_t be;
    memcpy(&be, r->buf.data, 4);
    uint32_t n = ntohl(be);
    if (n == 0) {
        return FP_EPROTO;
    }
    if (n > FP_MAX_FRAME) {
        return FP_ETOOBIG;
    }
    if (r->buf.len < 4 + (size_t)n) {
        return 0;
    }
    char *p = malloc((size_t)n + 1);
    if (!p) {
        return FP_ENOMEM;
    }
    memcpy(p, r->buf.data + 4, n);
    p[n] = '\0';
    fp_buf_consume(&r->buf, 4 + (size_t)n);
    *payload = p;
    *len = n;
    return 1;
}

int fp_frame_encode(fp_buf *out, const char *payload, size_t len)
{
    if (len > FP_MAX_FRAME) {
        return FP_ETOOBIG;
    }
    if (len == 0) {
        return FP_EINVAL;
    }
    uint32_t be = htonl((uint32_t)len);
    int rc = fp_buf_append(out, &be, 4);
    if (rc != FP_OK) {
        return rc;
    }
    return fp_buf_append(out, payload, len);
}

/* ---------------- JSON helpers ---------------- */

JsonNode *fp_json_object_node(JsonObject *take)
{
    JsonNode *n = json_node_new(JSON_NODE_OBJECT);
    json_node_take_object(n, take ? take : json_object_new());
    return n;
}

const char *fp_json_str(JsonObject *o, const char *key, const char *dflt)
{
    if (!o || !json_object_has_member(o, key)) {
        return dflt;
    }
    JsonNode *n = json_object_get_member(o, key);
    if (json_node_get_value_type(n) != G_TYPE_STRING) {
        return dflt;
    }
    return json_node_get_string(n);
}

bool fp_json_has_int(JsonObject *o, const char *key)
{
    if (!o || !json_object_has_member(o, key)) {
        return false;
    }
    JsonNode *n = json_object_get_member(o, key);
    return JSON_NODE_HOLDS_VALUE(n) && json_node_get_value_type(n) == G_TYPE_INT64;
}

int64_t fp_json_int(JsonObject *o, const char *key, int64_t dflt)
{
    return fp_json_has_int(o, key) ? json_object_get_int_member(o, key) : dflt;
}

bool fp_json_bool(JsonObject *o, const char *key, bool dflt)
{
    if (!o || !json_object_has_member(o, key)) {
        return dflt;
    }
    JsonNode *n = json_object_get_member(o, key);
    if (json_node_get_value_type(n) != G_TYPE_BOOLEAN) {
        return dflt;
    }
    return json_node_get_boolean(n);
}

JsonNode *fp_json_parse(const char *text, size_t len)
{
    JsonParser *p = json_parser_new();
    GError *e = NULL;
    if (!json_parser_load_from_data(p, text, (gssize)len, &e)) {
        g_clear_error(&e);
        g_object_unref(p);
        return NULL;
    }
    JsonNode *root = json_node_copy(json_parser_get_root(p));
    g_object_unref(p);
    return root;
}

char *fp_json_to_string(JsonNode *node, size_t *len)
{
    JsonGenerator *g = json_generator_new();
    json_generator_set_root(g, node);
    gsize l = 0;
    gchar *s = json_generator_to_data(g, &l);
    g_object_unref(g);
    if (!s) {
        return NULL;
    }
    char *out = malloc(l + 1);
    if (out) {
        memcpy(out, s, l + 1);
        if (len) {
            *len = l;
        }
    }
    g_free(s);
    return out;
}

/* ---------------- envelope ---------------- */

void fp_msg_clear(fp_msg *m)
{
    free(m->type);
    if (m->payload) {
        json_node_unref(m->payload);
    }
    memset(m, 0, sizeof *m);
}

int fp_msg_parse(const char *json, size_t len, fp_msg *out, char *err, size_t errsz)
{
    memset(out, 0, sizeof *out);
    JsonNode *root = fp_json_parse(json, len);
    if (!root || !JSON_NODE_HOLDS_OBJECT(root)) {
        if (root) {
            json_node_unref(root);
        }
        fp_set_err(err, errsz, "message is not a JSON object");
        return FP_EPROTO;
    }
    JsonObject *o = json_node_get_object(root);
    out->request_id = fp_json_int(o, "request_id", 0);
    int rc = FP_OK;
    if (!fp_json_has_int(o, "protocol_version") ||
        json_object_get_int_member(o, "protocol_version") != FP_PROTOCOL_VERSION) {
        fp_set_err(err, errsz, "BAD_VERSION");
        rc = FP_EINVAL;
        goto out;
    }
    const char *type = fp_json_str(o, "message_type", NULL);
    if (!type || !*type || strlen(type) > 64 || !fp_json_has_int(o, "request_id")) {
        fp_set_err(err, errsz, "BAD_REQUEST");
        rc = FP_EINVAL;
        goto out;
    }
    out->type = fp_strdup(type);
    if (!out->type) {
        rc = FP_ENOMEM;
        goto out;
    }
    if (json_object_has_member(o, "payload")) {
        JsonNode *p = json_object_get_member(o, "payload");
        if (!JSON_NODE_HOLDS_OBJECT(p)) {
            fp_set_err(err, errsz, "BAD_REQUEST");
            rc = FP_EINVAL;
            goto out;
        }
        out->payload = json_node_copy(p);
    } else {
        out->payload = fp_json_object_node(NULL);
    }
out:
    json_node_unref(root);
    if (rc != FP_OK) {
        free(out->type);
        out->type = NULL;
        if (out->payload) {
            json_node_unref(out->payload);
            out->payload = NULL;
        }
    }
    return rc;
}

static char *envelope(int64_t id, const char *type, JsonNode *payload, size_t *len)
{
    JsonObject *o = json_object_new();
    json_object_set_int_member(o, "protocol_version", FP_PROTOCOL_VERSION);
    json_object_set_int_member(o, "request_id", id);
    json_object_set_string_member(o, "message_type", type);
    json_object_set_member(o, "payload", payload ? payload : fp_json_object_node(NULL));
    JsonNode *root = fp_json_object_node(o);
    char *s = fp_json_to_string(root, len);
    json_node_unref(root);
    return s;
}

char *fp_msg_build_request(int64_t request_id, const char *type, JsonNode *payload, size_t *len)
{
    return envelope(request_id, type, payload, len);
}

char *fp_msg_build_ok(int64_t request_id, JsonNode *data, size_t *len)
{
    JsonObject *p = json_object_new();
    json_object_set_boolean_member(p, "ok", TRUE);
    json_object_set_member(p, "data", data ? data : fp_json_object_node(NULL));
    return envelope(request_id, "RESPONSE", fp_json_object_node(p), len);
}

char *fp_msg_build_error(int64_t request_id, const char *code, const char *message, size_t *len)
{
    JsonObject *e = json_object_new();
    json_object_set_string_member(e, "code", code);
    char *safe = fp_utf8_sanitize(message ? message : "", message ? strlen(message) : 0);
    json_object_set_string_member(e, "message", safe ? safe : "");
    free(safe);
    JsonObject *p = json_object_new();
    json_object_set_boolean_member(p, "ok", FALSE);
    json_object_set_member(p, "error", fp_json_object_node(e));
    return envelope(request_id, "RESPONSE", fp_json_object_node(p), len);
}

char *fp_msg_build_event(const char *event, JsonNode *fields, size_t *len)
{
    JsonNode *f = fields ? fields : fp_json_object_node(NULL);
    json_object_set_string_member(json_node_get_object(f), "event", event);
    return envelope(0, "EVENT", f, len);
}
