/* Integration tests for the IPC server + blocking client, in one process: the
 * server's poll loop runs in a helper thread. */
#include <check.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "flowpilot/client.h"
#include "flowpilot/ipc.h"
#include "test_main.h"

static fp_ipc *srv;
static volatile bool stop;
static pthread_t thr;
static char path[128];

static void handler(void *ctx, fp_ipc_client *c, const fp_msg *m)
{
    (void)ctx;
    JsonObject *p = json_node_get_object(m->payload);
    if (strcmp(m->type, "PING") == 0) {
        JsonObject *d = json_object_new();
        json_object_set_boolean_member(d, "pong", TRUE);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
    } else if (strcmp(m->type, "BIG") == 0) {
        size_t n = (size_t)fp_json_int(p, "n", 0);
        char *s = malloc(n + 1);
        memset(s, 'a', n);
        s[n] = '\0';
        JsonObject *d = json_object_new();
        json_object_set_string_member(d, "blob", s);
        free(s);
        fp_ipc_reply_ok(c, m->request_id, fp_json_object_node(d));
    } else if (strcmp(m->type, "BROADCAST") == 0) {
        JsonObject *f = json_object_new();
        json_object_set_int_member(f, "n", 42);
        fp_ipc_broadcast_event(fp_ipc_client_server(c), "test_event", fp_json_object_node(f));
        fp_ipc_reply_ok(c, m->request_id, NULL);
    } else {
        fp_ipc_reply_error(c, m->request_id, "UNKNOWN_TYPE", "no such request");
    }
}

static void *loop(void *arg)
{
    (void)arg;
    struct pollfd fds[FP_IPC_MAX_CLIENTS + 1];
    while (!stop) {
        size_t n = fp_ipc_prepare(srv, fds);
        int r = poll(fds, n, 50);
        if (r > 0) {
            fp_ipc_dispatch(srv, fds, n);
        }
    }
    return NULL;
}

static void setup(void)
{
    snprintf(path, sizeof path, "/tmp/fp-test-%d/s.sock", (int)getpid());
    char err[128];
    int rc;
    srv = fp_ipc_listen(path, handler, NULL, &rc, err, sizeof err);
    ck_assert_msg(srv != NULL, "listen failed: %s", err);
    stop = false;
    pthread_create(&thr, NULL, loop, NULL);
}

static void teardown(void)
{
    stop = true;
    pthread_join(thr, NULL);
    fp_ipc_close(srv);
    char dir[128];
    snprintf(dir, sizeof dir, "/tmp/fp-test-%d", (int)getpid());
    rmdir(dir);
}

static fp_client *connect_client(void)
{
    char err[128];
    fp_client *c = fp_client_open(path, err, sizeof err);
    ck_assert_msg(c != NULL, "connect: %s", err);
    return c;
}

static bool resp_ok(JsonNode *r)
{
    return fp_json_bool(json_node_get_object(r), "ok", false);
}

static const char *resp_code(JsonNode *r)
{
    JsonObject *e = json_object_get_object_member(json_node_get_object(r), "error");
    return fp_json_str(e, "code", "");
}

START_TEST(test_ping)
{
    fp_client *c = connect_client();
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "PING", NULL, 2000, &r), 0);
    ck_assert(resp_ok(r));
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_socket_permissions)
{
    struct stat st;
    ck_assert_int_eq(stat(path, &st), 0);
    ck_assert_int_eq(st.st_mode & 0777, 0600);
    char dir[128];
    snprintf(dir, sizeof dir, "/tmp/fp-test-%d", (int)getpid());
    ck_assert_int_eq(stat(dir, &st), 0);
    ck_assert_int_eq(st.st_mode & 0777, 0700);
}
END_TEST

START_TEST(test_unknown_type_gets_error_and_connection_survives)
{
    fp_client *c = connect_client();
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "NOPE", NULL, 2000, &r), 0);
    ck_assert(!resp_ok(r));
    ck_assert_str_eq(resp_code(r), "UNKNOWN_TYPE");
    json_node_unref(r);
    ck_assert_int_eq(fp_client_call(c, "PING", NULL, 2000, &r), 0);
    ck_assert(resp_ok(r));
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_malformed_json_is_rejected_but_connection_survives)
{
    fp_client *c = connect_client();
    fp_buf b;
    fp_buf_init(&b);
    fp_frame_encode(&b, "{not json", 9);
    fp_client_send_raw(c, b.data, b.len);
    fp_buf_free(&b);
    JsonNode *env;
    ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), 0);
    JsonObject *p = json_object_get_object_member(json_node_get_object(env), "payload");
    ck_assert(!fp_json_bool(p, "ok", true));
    ck_assert_str_eq(fp_json_str(json_object_get_object_member(p, "error"), "code", ""),
                     "BAD_JSON");
    json_node_unref(env);
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "PING", NULL, 2000, &r), 0);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_bad_version_and_bad_envelope)
{
    fp_client *c = connect_client();
    const char *msgs[] = {"{\"protocol_version\":99,\"request_id\":5,\"message_type\":\"PING\"}",
                          "{\"protocol_version\":1,\"message_type\":\"PING\"}"};
    const char *codes[] = {"BAD_VERSION", "BAD_REQUEST"};
    for (int i = 0; i < 2; i++) {
        fp_buf b;
        fp_buf_init(&b);
        fp_frame_encode(&b, msgs[i], strlen(msgs[i]));
        fp_client_send_raw(c, b.data, b.len);
        fp_buf_free(&b);
        JsonNode *env;
        ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), 0);
        JsonObject *p = json_object_get_object_member(json_node_get_object(env), "payload");
        ck_assert_str_eq(fp_json_str(json_object_get_object_member(p, "error"), "code", ""),
                         codes[i]);
        json_node_unref(env);
    }
    fp_client_close(c);
}
END_TEST

START_TEST(test_oversized_frame_gets_error_then_disconnect)
{
    fp_client *c = connect_client();
    unsigned char hdr[4] = {0x00, 0x20, 0x00, 0x00}; /* announces 2 MiB */
    fp_client_send_raw(c, hdr, 4);
    JsonNode *env;
    ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), 0);
    JsonObject *p = json_object_get_object_member(json_node_get_object(env), "payload");
    ck_assert_str_eq(fp_json_str(json_object_get_object_member(p, "error"), "code", ""),
                     "MESSAGE_TOO_LARGE");
    json_node_unref(env);
    ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), FP_EEOF);
    fp_client_close(c);
    /* engine still alive for others */
    c = connect_client();
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "PING", NULL, 2000, &r), 0);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_slow_partial_writes)
{
    fp_client *c = connect_client();
    size_t len;
    char *json = fp_msg_build_request(77, "PING", NULL, &len);
    fp_buf b;
    fp_buf_init(&b);
    fp_frame_encode(&b, json, len);
    free(json);
    for (size_t i = 0; i < b.len; i++) {
        fp_client_send_raw(c, b.data + i, 1);
        usleep(1000);
    }
    fp_buf_free(&b);
    JsonNode *env;
    ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), 0);
    ck_assert_int_eq((int)fp_json_int(json_node_get_object(env), "request_id", 0), 77);
    json_node_unref(env);
    fp_client_close(c);
}
END_TEST

START_TEST(test_disconnect_mid_frame_does_not_break_server)
{
    fp_client *c = connect_client();
    unsigned char hdr[4] = {0, 0, 0, 100};
    fp_client_send_raw(c, hdr, 4);
    fp_client_send_raw(c, "abc", 3);
    fp_client_close(c); /* vanish with 97 bytes outstanding */
    usleep(100000);
    c = connect_client();
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "PING", NULL, 2000, &r), 0);
    json_node_unref(r);
    fp_client_close(c);
    ck_assert_uint_le(fp_ipc_client_count(srv), 1);
}
END_TEST

START_TEST(test_large_response_with_partial_writes)
{
    fp_client *c = connect_client();
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "n", 700000);
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "BIG", fp_json_object_node(p), 5000, &r), 0);
    ck_assert(resp_ok(r));
    JsonObject *d = json_object_get_object_member(json_node_get_object(r), "data");
    ck_assert_uint_eq(strlen(fp_json_str(d, "blob", "")), 700000);
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_response_larger_than_frame_limit_becomes_error)
{
    fp_client *c = connect_client();
    JsonObject *p = json_object_new();
    json_object_set_int_member(p, "n", 2000000);
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(c, "BIG", fp_json_object_node(p), 5000, &r), 0);
    ck_assert(!resp_ok(r));
    ck_assert_str_eq(resp_code(r), "INTERNAL");
    json_node_unref(r);
    fp_client_close(c);
}
END_TEST

START_TEST(test_multiple_clients_and_event_broadcast)
{
    GLogLevelFlags old = g_log_set_always_fatal(G_LOG_LEVEL_CRITICAL);
    fp_client *a = connect_client(), *b = connect_client();
    JsonNode *r;
    ck_assert_int_eq(fp_client_call(a, "PING", NULL, 2000, &r), 0);
    json_node_unref(r);
    ck_assert_int_eq(fp_client_call(b, "PING", NULL, 2000, &r), 0);
    json_node_unref(r);
    ck_assert_int_eq(fp_client_call(a, "BROADCAST", NULL, 2000, &r), 0);
    json_node_unref(r);
    JsonNode *ev;
    ck_assert_int_eq(fp_client_next_event(a, 2000, &ev), 0);
    ck_assert_str_eq(fp_json_str(json_node_get_object(ev), "event", ""), "test_event");
    json_node_unref(ev);
    ck_assert_int_eq(fp_client_next_event(b, 2000, &ev), 0);
    ck_assert_int_eq((int)fp_json_int(json_node_get_object(ev), "n", 0), 42);
    json_node_unref(ev);
    fp_client_close(a);
    fp_client_close(b);
    g_log_set_always_fatal(old);
}
END_TEST

START_TEST(test_many_pipelined_requests)
{
    fp_client *c = connect_client();
    fp_buf b;
    fp_buf_init(&b);
    for (int i = 1; i <= 200; i++) {
        size_t len;
        char *j = fp_msg_build_request(i, "PING", NULL, &len);
        fp_frame_encode(&b, j, len);
        free(j);
    }
    fp_client_send_raw(c, b.data, b.len);
    fp_buf_free(&b);
    for (int i = 1; i <= 200; i++) {
        JsonNode *env;
        ck_assert_int_eq(fp_client_read_frame(c, 2000, &env), 0);
        ck_assert_int_eq((int)fp_json_int(json_node_get_object(env), "request_id", 0), i);
        json_node_unref(env);
    }
    fp_client_close(c);
}
END_TEST

START_TEST(test_second_listener_refused_and_stale_socket_replaced)
{
    char err[128];
    int rc = 0;
    fp_ipc *second = fp_ipc_listen(path, handler, NULL, &rc, err, sizeof err);
    ck_assert_ptr_null(second);
    ck_assert_int_eq(rc, FP_EBUSY);

    /* stale: a socket file with nobody listening */
    char p2[100];
    snprintf(p2, sizeof p2, "/tmp/fp-test-%d/stale.sock", (int)getpid());
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un ad = {.sun_family = AF_UNIX};
    snprintf(ad.sun_path, sizeof ad.sun_path, "%s", p2);
    ck_assert_int_eq(bind(fd, (struct sockaddr *)&ad, sizeof ad), 0);
    close(fd); /* leaves a dead socket file behind (no listener) */
    fp_ipc *b = fp_ipc_listen(p2, handler, NULL, &rc, err, sizeof err);
    ck_assert_msg(b != NULL, "stale socket should be replaced: %s", err);
    fp_ipc_close(b);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("ipc");
    TCase *tc = tcase_create("server");
    tcase_set_timeout(tc, 60);
    tcase_add_checked_fixture(tc, setup, teardown);
    tcase_add_test(tc, test_ping);
    tcase_add_test(tc, test_socket_permissions);
    tcase_add_test(tc, test_unknown_type_gets_error_and_connection_survives);
    tcase_add_test(tc, test_malformed_json_is_rejected_but_connection_survives);
    tcase_add_test(tc, test_bad_version_and_bad_envelope);
    tcase_add_test(tc, test_oversized_frame_gets_error_then_disconnect);
    tcase_add_test(tc, test_slow_partial_writes);
    tcase_add_test(tc, test_disconnect_mid_frame_does_not_break_server);
    tcase_add_test(tc, test_large_response_with_partial_writes);
    tcase_add_test(tc, test_response_larger_than_frame_limit_becomes_error);
    tcase_add_test(tc, test_multiple_clients_and_event_broadcast);
    tcase_add_test(tc, test_many_pipelined_requests);
    tcase_add_test(tc, test_second_listener_refused_and_stale_socket_replaced);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
