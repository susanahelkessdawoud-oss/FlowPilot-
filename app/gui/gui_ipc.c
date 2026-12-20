/* Non-blocking Unix Domain Socket IPC client attached to GLib's main context.
 * Never blocks the GTK UI thread: reads/writes frames asynchronously and matches
 * responses by request_id while forwarding live EVENT broadcasts. */
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "flowpilot/err.h"
#include "flowpilot/ipc.h"
#include "flowpilot/util.h"
#include "gui.h"

typedef struct pending_req {
    int64_t id;
    fp_gui_resp_cb cb;
    void *ud;
    struct pending_req *next;
} pending_req;

struct fp_gui_conn {
    char path[256];
    int fd;
    guint watch_in;
    guint watch_out;
    int64_t next_id;
    fp_frame_reader reader;
    fp_buf out;
    size_t out_off;
    pending_req *pending;
    fp_gui_event_cb on_event;
    fp_gui_state_cb on_state;
    void *user_data;
};

static gboolean on_fd_ready(gint fd, GIOCondition cond, gpointer data);

static void fail_all_pending(fp_gui_conn *c, const char *reason)
{
    pending_req *p = c->pending;
    c->pending = NULL;
    while (p) {
        pending_req *n = p->next;
        if (p->cb) {
            JsonObject *e = json_object_new();
            json_object_set_string_member(e, "code", "DISCONNECTED");
            json_object_set_string_member(e, "message", reason);
            p->cb(p->ud, false, e);
            json_object_unref(e);
        }
        free(p);
        p = n;
    }
}

void fp_gui_conn_disconnect(fp_gui_conn *c)
{
    bool was = c->fd >= 0;
    if (c->watch_in) {
        g_source_remove(c->watch_in);
        c->watch_in = 0;
    }
    if (c->watch_out) {
        g_source_remove(c->watch_out);
        c->watch_out = 0;
    }
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
    fp_frame_reader_free(&c->reader);
    fp_frame_reader_init(&c->reader);
    c->out.len = c->out_off = 0;
    fail_all_pending(c, "disconnected from engine");
    if (was && c->on_state) {
        c->on_state(c->user_data, false, "Disconnected from FlowPilot Engine");
    }
}

static void arm_write_watch(fp_gui_conn *c)
{
    if (c->fd < 0 || c->watch_out != 0 || c->out.len <= c->out_off) {
        return;
    }
    c->watch_out = g_unix_fd_add(c->fd, G_IO_OUT | G_IO_ERR | G_IO_HUP, on_fd_ready, c);
}

static void flush_writes(fp_gui_conn *c)
{
    while (c->fd >= 0 && c->out.len > c->out_off) {
        ssize_t w = send(c->fd, c->out.data + c->out_off, c->out.len - c->out_off, MSG_NOSIGNAL);
        if (w > 0) {
            c->out_off += (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            arm_write_watch(c);
            return;
        } else {
            fp_gui_conn_disconnect(c);
            return;
        }
    }
    c->out.len = c->out_off = 0;
    if (c->watch_out) {
        g_source_remove(c->watch_out);
        c->watch_out = 0;
    }
}

static void dispatch_envelope(fp_gui_conn *c, JsonNode *env)
{
    if (!JSON_NODE_HOLDS_OBJECT(env)) {
        return;
    }
    JsonObject *o = json_node_get_object(env);
    const char *mtype = fp_json_str(o, "message_type", "");
    if (strcmp(mtype, "EVENT") == 0 && json_object_has_member(o, "payload")) {
        JsonObject *pl = json_object_get_object_member(o, "payload");
        const char *ev = fp_json_str(pl, "event", "");
        if (c->on_event) {
            c->on_event(c->user_data, ev, pl);
        }
        return;
    }
    if (strcmp(mtype, "RESPONSE") == 0 && json_object_has_member(o, "payload")) {
        int64_t rid = fp_json_int(o, "request_id", -1);
        pending_req **pp = &c->pending;
        pending_req *hit = NULL;
        while (*pp) {
            if ((*pp)->id == rid || (rid == 0 && (*pp)->next == NULL)) {
                hit = *pp;
                *pp = hit->next;
                break;
            }
            pp = &(*pp)->next;
        }
        if (hit) {
            JsonObject *pl = json_object_get_object_member(o, "payload");
            bool ok = fp_json_bool(pl, "ok", false);
            JsonObject *sub = json_object_has_member(pl, ok ? "data" : "error")
                                  ? json_object_get_object_member(pl, ok ? "data" : "error")
                                  : pl;
            if (hit->cb) {
                hit->cb(hit->ud, ok, sub);
            }
            free(hit);
        }
    }
}

static gboolean on_fd_ready(gint fd, GIOCondition cond, gpointer data)
{
    (void)fd;
    fp_gui_conn *c = data;
    if (cond & G_IO_OUT) {
        flush_writes(c);
        if (c->fd < 0) {
            return G_SOURCE_REMOVE;
        }
    }
    if (cond & G_IO_IN) {
        char buf[65536];
        for (;;) {
            ssize_t n = read(c->fd, buf, sizeof buf);
            if (n > 0) {
                if (fp_frame_reader_feed(&c->reader, buf, (size_t)n) != FP_OK) {
                    fp_gui_conn_disconnect(c);
                    return G_SOURCE_REMOVE;
                }
                for (;;) {
                    char *pl = NULL;
                    size_t plen = 0;
                    int rc = fp_frame_reader_next(&c->reader, &pl, &plen);
                    if (rc == 1) {
                        JsonNode *env = fp_json_parse(pl, plen);
                        free(pl);
                        if (env) {
                            dispatch_envelope(c, env);
                            json_node_unref(env);
                        }
                        if (c->fd < 0) {
                            return G_SOURCE_REMOVE;
                        }
                        continue;
                    }
                    if (rc < 0) {
                        fp_gui_conn_disconnect(c);
                        return G_SOURCE_REMOVE;
                    }
                    break;
                }
            } else if (n == 0) {
                fp_gui_conn_disconnect(c);
                return G_SOURCE_REMOVE;
            } else if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            } else {
                fp_gui_conn_disconnect(c);
                return G_SOURCE_REMOVE;
            }
        }
    }
    if ((cond & (G_IO_HUP | G_IO_ERR)) && !(cond & G_IO_IN)) {
        fp_gui_conn_disconnect(c);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

fp_gui_conn *fp_gui_conn_new(const char *socket_path, fp_gui_event_cb on_event,
                             fp_gui_state_cb on_state, void *user_data)
{
    fp_gui_conn *c = calloc(1, sizeof *c);
    if (!c) {
        return NULL;
    }
    c->fd = -1;
    c->next_id = 1;
    c->on_event = on_event;
    c->on_state = on_state;
    c->user_data = user_data;
    fp_frame_reader_init(&c->reader);
    fp_buf_init(&c->out);
    if (socket_path && *socket_path) {
        snprintf(c->path, sizeof c->path, "%s", socket_path);
    } else {
        fp_ipc_default_path(c->path, sizeof c->path);
    }
    return c;
}

void fp_gui_conn_free(fp_gui_conn *c)
{
    if (!c) {
        return;
    }
    c->on_state = NULL;
    fp_gui_conn_disconnect(c);
    fp_frame_reader_free(&c->reader);
    fp_buf_free(&c->out);
    free(c);
}

bool fp_gui_conn_is_connected(const fp_gui_conn *c)
{
    return c && c->fd >= 0;
}

const char *fp_gui_conn_path(const fp_gui_conn *c)
{
    return c->path;
}

void fp_gui_conn_set_path(fp_gui_conn *c, const char *socket_path)
{
    if (socket_path && *socket_path) {
        snprintf(c->path, sizeof c->path, "%s", socket_path);
    }
}

bool fp_gui_conn_try_connect(fp_gui_conn *c, char *err, size_t errsz)
{
    if (c->fd >= 0) {
        return true;
    }
    struct sockaddr_un addr;
    size_t plen = strlen(c->path);
    if (plen >= sizeof addr.sun_path) {
        fp_set_err(err, errsz, "socket path too long");
        return false;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        fp_set_err(err, errsz, "socket: %s", strerror(errno));
        return false;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, c->path, plen + 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0 && errno != EINPROGRESS) {
        fp_set_err(err, errsz, "%s", strerror(errno));
        close(fd);
        return false;
    }
    c->fd = fd;
    c->watch_in = g_unix_fd_add(c->fd, G_IO_IN | G_IO_ERR | G_IO_HUP, on_fd_ready, c);
    if (c->on_state) {
        c->on_state(c->user_data, true, c->path);
    }
    return true;
}

void fp_gui_conn_call(fp_gui_conn *c, const char *type, JsonNode *payload, fp_gui_resp_cb cb,
                      void *user_data)
{
    if (!c || c->fd < 0) {
        if (payload) {
            json_node_unref(payload);
        }
        if (cb) {
            JsonObject *e = json_object_new();
            json_object_set_string_member(e, "code", "NOT_CONNECTED");
            json_object_set_string_member(e, "message", "Engine is not connected");
            cb(user_data, false, e);
            json_object_unref(e);
        }
        return;
    }
    int64_t id = c->next_id++;
    size_t len = 0;
    char *json = fp_msg_build_request(id, type, payload, &len);
    if (!json) {
        return;
    }
    if (fp_frame_encode(&c->out, json, len) == FP_OK && cb) {
        pending_req *pr = calloc(1, sizeof *pr);
        if (pr) {
            pr->id = id;
            pr->cb = cb;
            pr->ud = user_data;
            pending_req **pp = &c->pending;
            while (*pp) {
                pp = &(*pp)->next;
            }
            *pp = pr;
        }
    }
    free(json);
    flush_writes(c);
}
