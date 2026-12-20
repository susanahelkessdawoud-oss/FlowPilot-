#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "flowpilot/client.h"
#include "flowpilot/err.h"

struct fp_client {
    int fd;
    int64_t next_id;
    fp_frame_reader reader;
    GPtrArray *events; /* JsonNode* of EVENT payloads */
};

fp_client *fp_client_open(const char *path, char *err, size_t errsz)
{
    struct sockaddr_un addr;
    if (strlen(path) >= sizeof addr.sun_path) {
        fp_set_err(err, errsz, "socket path too long");
        return NULL;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        fp_set_err(err, errsz, "socket: %s", strerror(errno));
        return NULL;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fp_set_err(err, errsz, "connect %s: %s", path, strerror(errno));
        close(fd);
        return NULL;
    }
    fp_client *c = calloc(1, sizeof *c);
    if (!c) {
        close(fd);
        return NULL;
    }
    c->fd = fd;
    c->next_id = 1;
    fp_frame_reader_init(&c->reader);
    c->events = g_ptr_array_new_with_free_func((GDestroyNotify)json_node_unref);
    return c;
}

void fp_client_close(fp_client *c)
{
    if (!c) {
        return;
    }
    close(c->fd);
    fp_frame_reader_free(&c->reader);
    g_ptr_array_free(c->events, TRUE);
    free(c);
}

int fp_client_fd(const fp_client *c)
{
    return c->fd;
}

int fp_client_send_raw(fp_client *c, const void *data, size_t n)
{
    const char *p = data;
    while (n > 0) {
        ssize_t w = send(c->fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return FP_EIO;
        }
        p += w;
        n -= (size_t)w;
    }
    return FP_OK;
}

static int send_frame(fp_client *c, const char *json, size_t len)
{
    fp_buf b;
    fp_buf_init(&b);
    int rc = fp_frame_encode(&b, json, len);
    if (rc == FP_OK) {
        rc = fp_client_send_raw(c, b.data, b.len);
    }
    fp_buf_free(&b);
    return rc;
}

int fp_client_read_frame(fp_client *c, int timeout_ms, JsonNode **envelope)
{
    int64_t deadline = fp_mono_ms() + timeout_ms;
    for (;;) {
        char *payload = NULL;
        size_t len = 0;
        int rc = fp_frame_reader_next(&c->reader, &payload, &len);
        if (rc == 1) {
            JsonNode *n = fp_json_parse(payload, len);
            free(payload);
            if (!n) {
                return FP_EPROTO;
            }
            *envelope = n;
            return FP_OK;
        }
        if (rc < 0) {
            return rc == FP_ETOOBIG ? FP_ETOOBIG : FP_EPROTO;
        }
        int64_t left = deadline - fp_mono_ms();
        if (left < 0) {
            return FP_EAGAIN;
        }
        struct pollfd p = {.fd = c->fd, .events = POLLIN};
        int pr = poll(&p, 1, (int)left);
        if (pr < 0 && errno == EINTR) {
            continue;
        }
        if (pr < 0) {
            return FP_EIO;
        }
        if (pr == 0) {
            return FP_EAGAIN;
        }
        char tmp[65536];
        ssize_t n = read(c->fd, tmp, sizeof tmp);
        if (n > 0) {
            if (fp_frame_reader_feed(&c->reader, tmp, (size_t)n) != FP_OK) {
                return FP_ENOMEM;
            }
        } else if (n == 0) {
            return FP_EEOF;
        } else if (errno != EINTR && errno != EAGAIN) {
            return FP_EIO;
        }
    }
}

int fp_client_call(fp_client *c, const char *type, JsonNode *payload, int timeout_ms,
                   JsonNode **response)
{
    int64_t id = c->next_id++;
    size_t len;
    char *json = fp_msg_build_request(id, type, payload, &len);
    if (!json) {
        return FP_ENOMEM;
    }
    int rc = send_frame(c, json, len);
    free(json);
    if (rc != FP_OK) {
        return rc;
    }
    int64_t deadline = fp_mono_ms() + timeout_ms;
    for (;;) {
        int64_t left = deadline - fp_mono_ms();
        JsonNode *env = NULL;
        rc = fp_client_read_frame(c, left > 0 ? (int)left : 0, &env);
        if (rc != FP_OK) {
            return rc;
        }
        JsonObject *o = JSON_NODE_HOLDS_OBJECT(env) ? json_node_get_object(env) : NULL;
        const char *t = fp_json_str(o, "message_type", "");
        if (strcmp(t, "EVENT") == 0 && json_object_has_member(o, "payload")) {
            g_ptr_array_add(c->events, json_node_copy(json_object_get_member(o, "payload")));
            json_node_unref(env);
            continue;
        }
        /* Errors with request_id 0 (BAD_JSON, MESSAGE_TOO_LARGE...) are also delivered. */
        if (strcmp(t, "RESPONSE") == 0 &&
            (fp_json_int(o, "request_id", -1) == id || fp_json_int(o, "request_id", -1) == 0)) {
            *response = json_node_copy(json_object_get_member(o, "payload"));
            json_node_unref(env);
            return FP_OK;
        }
        json_node_unref(env);
    }
}

int fp_client_next_event(fp_client *c, int timeout_ms, JsonNode **event_payload)
{
    if (c->events->len > 0) {
        *event_payload = g_ptr_array_steal_index(c->events, 0);
        return FP_OK;
    }
    int64_t deadline = fp_mono_ms() + timeout_ms;
    for (;;) {
        int64_t left = deadline - fp_mono_ms();
        JsonNode *env = NULL;
        int rc = fp_client_read_frame(c, left > 0 ? (int)left : 0, &env);
        if (rc != FP_OK) {
            return rc;
        }
        JsonObject *o = json_node_get_object(env);
        if (strcmp(fp_json_str(o, "message_type", ""), "EVENT") == 0) {
            *event_payload = json_node_copy(json_object_get_member(o, "payload"));
            json_node_unref(env);
            return FP_OK;
        }
        json_node_unref(env);
    }
}
