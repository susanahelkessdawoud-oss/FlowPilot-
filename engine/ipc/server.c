#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include "flowpilot/err.h"
#include "flowpilot/ipc.h"

struct fp_ipc_client {
    fp_ipc *server;
    int fd;
    fp_frame_reader reader;
    fp_buf out;
    size_t out_off; /* bytes of out.data already written */
    bool closing;   /* flush then close */
    bool dead;
    struct {
        int id;
        unsigned topics;
        int64_t exec_id;
    } subs[FP_IPC_MAX_SUBS];
    size_t n_subs;
    int next_sub_id;
};

struct fp_ipc {
    int listen_fd;
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    fp_ipc_client *clients[FP_IPC_MAX_CLIENTS];
    size_t n_clients;
    fp_ipc_handler handler;
    void *ctx;
};

void fp_ipc_default_path(char *buf, size_t size)
{
    const char *env = getenv("FLOWPILOT_SOCKET");
    if (env && *env) {
        snprintf(buf, size, "%s", env);
        return;
    }
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    if (xdg && *xdg) {
        snprintf(buf, size, "%s/flowpilot/engine.sock", xdg);
    } else {
        snprintf(buf, size, "/tmp/flowpilot-%u/engine.sock", (unsigned)getuid());
    }
}

static int ensure_dir(const char *path, char *err, size_t errsz)
{
    char dir[sizeof(((struct sockaddr_un *)0)->sun_path)];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir) {
        return FP_OK; /* directly under / or relative: nothing to create */
    }
    *slash = '\0';
    if (mkdir(dir, 0700) < 0 && errno != EEXIST) {
        fp_set_err(err, errsz, "cannot create %s: %s", dir, strerror(errno));
        return FP_EIO;
    }
    struct stat st;
    if (stat(dir, &st) == 0 && st.st_uid == geteuid() && (st.st_mode & 077) != 0) {
        /* Only tighten directories we own and that we (probably) created for this purpose. */
        if (strstr(dir, "flowpilot")) {
            chmod(dir, 0700);
        }
    }
    return FP_OK;
}

fp_ipc *fp_ipc_listen(const char *path, fp_ipc_handler h, void *ctx, int *rc_out, char *err,
                      size_t errsz)
{
    int dummy;
    int *rc = rc_out ? rc_out : &dummy;
    *rc = FP_OK;
    struct sockaddr_un addr;
    if (strlen(path) >= sizeof addr.sun_path) {
        fp_set_err(err, errsz, "socket path too long");
        *rc = FP_EINVAL;
        return NULL;
    }
    if ((*rc = ensure_dir(path, err, errsz)) != FP_OK) {
        return NULL;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);

    /* Is another engine alive on this path? */
    int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (probe >= 0) {
        if (connect(probe, (struct sockaddr *)&addr, sizeof addr) == 0) {
            close(probe);
            fp_set_err(err, errsz, "another engine is already listening on %s", path);
            *rc = FP_EBUSY;
            return NULL;
        }
        close(probe);
    }
    unlink(path); /* stale socket (or nothing) */

    fp_ipc *s = calloc(1, sizeof *s);
    if (!s) {
        *rc = FP_ENOMEM;
        return NULL;
    }
    s->handler = h;
    s->ctx = ctx;
    snprintf(s->path, sizeof s->path, "%s", path);
    s->listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s->listen_fd < 0) {
        fp_set_err(err, errsz, "socket: %s", strerror(errno));
        *rc = FP_EIO;
        free(s);
        return NULL;
    }
    mode_t old = umask(0177);
    int b = bind(s->listen_fd, (struct sockaddr *)&addr, sizeof addr);
    umask(old);
    if (b < 0 || chmod(path, 0600) < 0 || listen(s->listen_fd, 16) < 0) {
        fp_set_err(err, errsz, "bind/listen %s: %s", path, strerror(errno));
        *rc = FP_EIO;
        close(s->listen_fd);
        free(s);
        return NULL;
    }
    return s;
}

static void client_free(fp_ipc_client *c)
{
    if (c->fd >= 0) {
        close(c->fd);
    }
    fp_frame_reader_free(&c->reader);
    fp_buf_free(&c->out);
    free(c);
}

void fp_ipc_close(fp_ipc *s)
{
    if (!s) {
        return;
    }
    for (size_t i = 0; i < s->n_clients; i++) {
        client_free(s->clients[i]);
    }
    close(s->listen_fd);
    unlink(s->path);
    free(s);
}

size_t fp_ipc_client_count(const fp_ipc *s)
{
    return s->n_clients;
}

fp_ipc *fp_ipc_client_server(fp_ipc_client *c)
{
    return c->server;
}

static void queue_frame(fp_ipc_client *c, char *json, size_t len)
{
    if (!json) {
        return;
    }
    if (c->dead || c->closing) {
        free(json);
        return;
    }
    if (c->out.len - c->out_off + len + 4 > FP_IPC_MAX_OUTBUF) {
        c->dead = true; /* slow/hung client: drop it rather than grow without bound */
        free(json);
        return;
    }
    if (fp_frame_encode(&c->out, json, len) != FP_OK) {
        /* response too large for the protocol: replace with an error */
        size_t el;
        char *e = fp_msg_build_error(0, "INTERNAL", "response exceeds maximum frame size", &el);
        if (e) {
            fp_frame_encode(&c->out, e, el);
            free(e);
        }
    }
    free(json);
}

void fp_ipc_reply_ok(fp_ipc_client *c, int64_t id, JsonNode *data)
{
    size_t len;
    char *s = fp_msg_build_ok(id, data, &len);
    queue_frame(c, s, len);
}

void fp_ipc_reply_error(fp_ipc_client *c, int64_t id, const char *code, const char *message)
{
    size_t len;
    char *s = fp_msg_build_error(id, code, message, &len);
    queue_frame(c, s, len);
}

int fp_ipc_client_subscribe(fp_ipc_client *c, unsigned topics, int64_t execution_id)
{
    if (c->n_subs >= FP_IPC_MAX_SUBS) {
        return 0;
    }
    int id = ++c->next_sub_id;
    c->subs[c->n_subs].id = id;
    c->subs[c->n_subs].topics = topics;
    c->subs[c->n_subs].exec_id = execution_id;
    c->n_subs++;
    return id;
}

bool fp_ipc_client_unsubscribe(fp_ipc_client *c, int sub_id)
{
    for (size_t i = 0; i < c->n_subs; i++) {
        if (c->subs[i].id == sub_id) {
            c->subs[i] = c->subs[--c->n_subs];
            return true;
        }
    }
    return false;
}

/* 0 = event belongs to no topic (always delivered) */
static unsigned event_topic(const char *event)
{
    if (strcmp(event, "task_log") == 0) {
        return FP_TOPIC_LOGS;
    }
    if (strcmp(event, "task_metrics") == 0) {
        return FP_TOPIC_METRICS;
    }
    if (strcmp(event, "task_state") == 0 || strcmp(event, "execution_started") == 0 ||
        strcmp(event, "execution_finished") == 0) {
        return FP_TOPIC_STATE;
    }
    return 0;
}

static bool client_wants(const fp_ipc_client *c, unsigned topic, int64_t exec_id)
{
    if (c->n_subs == 0 || topic == 0) {
        return true;
    }
    for (size_t i = 0; i < c->n_subs; i++) {
        if ((c->subs[i].topics & topic) &&
            (c->subs[i].exec_id == 0 || exec_id == 0 || c->subs[i].exec_id == exec_id)) {
            return true;
        }
    }
    return false;
}

void fp_ipc_broadcast_event(fp_ipc *s, const char *event, JsonNode *fields)
{
    unsigned topic = event_topic(event);
    int64_t exec_id = 0;
    if (fields && JSON_NODE_HOLDS_OBJECT(fields)) {
        exec_id = fp_json_int(json_node_get_object(fields), "execution_id", 0);
    }
    size_t len;
    char *json = fp_msg_build_event(event, fields, &len);
    if (!json) {
        return;
    }
    for (size_t i = 0; i < s->n_clients; i++) {
        fp_ipc_client *c = s->clients[i];
        if (c->dead || c->closing || !client_wants(c, topic, exec_id)) {
            continue;
        }
        if (c->out.len - c->out_off + len + 4 > FP_IPC_MAX_OUTBUF) {
            c->dead = true;
            continue;
        }
        fp_frame_encode(&c->out, json, len);
    }
    free(json);
}

size_t fp_ipc_prepare(fp_ipc *s, struct pollfd *fds)
{
    size_t n = 0;
    fds[n++] = (struct pollfd){.fd = s->listen_fd, .events = POLLIN};
    for (size_t i = 0; i < s->n_clients; i++) {
        fp_ipc_client *c = s->clients[i];
        short ev = c->closing ? 0 : POLLIN;
        if (c->out.len > c->out_off) {
            ev |= POLLOUT;
        }
        fds[n++] = (struct pollfd){.fd = c->fd, .events = ev};
    }
    return n;
}

static void handle_frame(fp_ipc *s, fp_ipc_client *c, char *payload, size_t len)
{
    fp_msg m;
    char err[128];
    int rc = fp_msg_parse(payload, len, &m, err, sizeof err);
    if (rc == FP_EPROTO) {
        fp_ipc_reply_error(c, 0, "BAD_JSON", "message is not valid JSON object");
    } else if (rc == FP_EINVAL) {
        const char *code = strcmp(err, "BAD_VERSION") == 0 ? "BAD_VERSION" : "BAD_REQUEST";
        fp_ipc_reply_error(c, m.request_id, code,
                           strcmp(code, "BAD_VERSION") == 0 ? "unsupported protocol_version"
                                                            : "missing or invalid envelope field");
    } else if (rc == FP_OK) {
        s->handler(s->ctx, c, &m);
        fp_msg_clear(&m);
    } else {
        fp_ipc_reply_error(c, 0, "INTERNAL", "out of memory");
    }
}

static void client_read(fp_ipc *s, fp_ipc_client *c)
{
    char tmp[65536];
    for (int rounds = 0; rounds < 16; rounds++) {
        ssize_t n = read(c->fd, tmp, sizeof tmp);
        if (n > 0) {
            if (fp_frame_reader_feed(&c->reader, tmp, (size_t)n) != FP_OK) {
                c->dead = true;
                return;
            }
            for (;;) {
                char *payload = NULL;
                size_t len = 0;
                int rc = fp_frame_reader_next(&c->reader, &payload, &len);
                if (rc == 1) {
                    handle_frame(s, c, payload, len);
                    free(payload);
                    if (c->dead) {
                        return;
                    }
                    continue;
                }
                if (rc == FP_ETOOBIG) {
                    fp_ipc_reply_error(c, 0, "MESSAGE_TOO_LARGE", "frame exceeds 1 MiB limit");
                    c->closing = true;
                    return;
                }
                if (rc == FP_EPROTO) {
                    fp_ipc_reply_error(c, 0, "BAD_REQUEST", "zero-length frame");
                    c->closing = true;
                    return;
                }
                if (rc < 0) {
                    c->dead = true;
                    return;
                }
                break;
            }
            if ((size_t)n < sizeof tmp) {
                return;
            }
        } else if (n == 0) {
            c->dead = true; /* peer closed */
            return;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return;
        } else {
            c->dead = true;
            return;
        }
    }
}

static void client_write(fp_ipc_client *c)
{
    while (c->out.len > c->out_off) {
        ssize_t n = send(c->fd, c->out.data + c->out_off, c->out.len - c->out_off, MSG_NOSIGNAL);
        if (n > 0) {
            c->out_off += (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        } else {
            c->dead = true;
            return;
        }
    }
    c->out.len = 0;
    c->out_off = 0;
}

static void accept_clients(fp_ipc *s)
{
    for (;;) {
        int fd = accept4(s->listen_fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) {
            return; /* EAGAIN, EINTR, ECONNABORTED, EMFILE: try again next round */
        }
        struct ucred cred;
        socklen_t cl = sizeof cred;
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &cl) != 0 || cred.uid != geteuid() ||
            s->n_clients >= FP_IPC_MAX_CLIENTS) {
            close(fd);
            continue;
        }
        fp_ipc_client *c = calloc(1, sizeof *c);
        if (!c) {
            close(fd);
            continue;
        }
        c->server = s;
        c->fd = fd;
        fp_frame_reader_init(&c->reader);
        fp_buf_init(&c->out);
        s->clients[s->n_clients++] = c;
    }
}

void fp_ipc_dispatch(fp_ipc *s, const struct pollfd *fds, size_t n)
{
    /* fds[0] = listener, fds[1+i] = clients[i] at the time of prepare(). New clients are only
     * appended and dead ones removed at the end, so indices stay valid during dispatch. */
    size_t existing = n > 0 ? n - 1 : 0;
    if (existing > s->n_clients) {
        existing = s->n_clients;
    }
    for (size_t i = 0; i < existing; i++) {
        fp_ipc_client *c = s->clients[i];
        short re = fds[1 + i].revents;
        if (c->fd != fds[1 + i].fd) {
            continue;
        }
        if (re & POLLIN) {
            client_read(s, c);
        } else if (re & (POLLHUP | POLLERR | POLLNVAL)) {
            c->dead = true;
        }
        if (!c->dead && ((re & POLLOUT) || c->out.len > c->out_off)) {
            client_write(c);
        }
        if (c->closing && c->out.len == c->out_off) {
            c->dead = true;
        }
    }
    if (n > 0 && (fds[0].revents & POLLIN)) {
        accept_clients(s);
    }
    size_t w = 0;
    for (size_t i = 0; i < s->n_clients; i++) {
        fp_ipc_client *c = s->clients[i];
        if (c->dead) {
            client_free(c);
        } else {
            s->clients[w++] = c;
        }
    }
    s->n_clients = w;
}
