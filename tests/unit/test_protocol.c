#include <check.h>
#include <stdlib.h>
#include <string.h>

#include "flowpilot/protocol.h"
#include "test_main.h"

static void feed_all(fp_frame_reader *r, const char *d, size_t n)
{
    ck_assert_int_eq(fp_frame_reader_feed(r, d, n), 0);
}

START_TEST(test_encode_decode_roundtrip)
{
    fp_buf b;
    fp_buf_init(&b);
    ck_assert_int_eq(fp_frame_encode(&b, "{\"a\":1}", 7), 0);
    ck_assert_uint_eq(b.len, 11);
    ck_assert_int_eq((unsigned char)b.data[3], 7);
    fp_frame_reader r;
    fp_frame_reader_init(&r);
    feed_all(&r, b.data, b.len);
    char *p;
    size_t n;
    ck_assert_int_eq(fp_frame_reader_next(&r, &p, &n), 1);
    ck_assert_str_eq(p, "{\"a\":1}");
    ck_assert_uint_eq(n, 7);
    free(p);
    ck_assert_int_eq(fp_frame_reader_next(&r, &p, &n), 0);
    fp_frame_reader_free(&r);
    fp_buf_free(&b);
}
END_TEST

START_TEST(test_partial_byte_by_byte)
{
    fp_buf b;
    fp_buf_init(&b);
    fp_frame_encode(&b, "hello", 5);
    fp_frame_reader r;
    fp_frame_reader_init(&r);
    char *p = NULL;
    size_t n;
    for (size_t i = 0; i < b.len; i++) {
        ck_assert_ptr_null(p);
        feed_all(&r, b.data + i, 1);
        int rc = fp_frame_reader_next(&r, &p, &n);
        ck_assert_int_eq(rc, i + 1 == b.len ? 1 : 0);
    }
    ck_assert_str_eq(p, "hello");
    free(p);
    fp_frame_reader_free(&r);
    fp_buf_free(&b);
}
END_TEST

START_TEST(test_multiple_frames_in_one_feed)
{
    fp_buf b;
    fp_buf_init(&b);
    fp_frame_encode(&b, "one", 3);
    fp_frame_encode(&b, "two", 3);
    fp_frame_encode(&b, "three", 5);
    fp_frame_reader r;
    fp_frame_reader_init(&r);
    feed_all(&r, b.data, b.len);
    const char *want[] = {"one", "two", "three"};
    for (int i = 0; i < 3; i++) {
        char *p;
        size_t n;
        ck_assert_int_eq(fp_frame_reader_next(&r, &p, &n), 1);
        ck_assert_str_eq(p, want[i]);
        free(p);
    }
    fp_frame_reader_free(&r);
    fp_buf_free(&b);
}
END_TEST

START_TEST(test_oversized_and_zero_length)
{
    fp_frame_reader r;
    fp_frame_reader_init(&r);
    unsigned char big[4] = {0x00, 0x20, 0x00, 0x00}; /* 2 MiB */
    feed_all(&r, (char *)big, 4);
    char *p;
    size_t n;
    ck_assert_int_eq(fp_frame_reader_next(&r, &p, &n), FP_ETOOBIG);
    fp_frame_reader_free(&r);

    fp_frame_reader_init(&r);
    unsigned char zero[4] = {0, 0, 0, 0};
    feed_all(&r, (char *)zero, 4);
    ck_assert_int_eq(fp_frame_reader_next(&r, &p, &n), FP_EPROTO);
    fp_frame_reader_free(&r);

    fp_buf b;
    fp_buf_init(&b);
    char *huge = calloc(1, FP_MAX_FRAME + 1);
    ck_assert_int_eq(fp_frame_encode(&b, huge, FP_MAX_FRAME + 1), FP_ETOOBIG);
    ck_assert_int_eq(fp_frame_encode(&b, huge, 0), FP_EINVAL);
    free(huge);
    fp_buf_free(&b);
}
END_TEST

START_TEST(test_envelope_parse)
{
    fp_msg m;
    char err[64];
    const char *ok =
        "{\"protocol_version\":1,\"request_id\":7,\"message_type\":\"PING\",\"payload\":{\"x\":1}}";
    ck_assert_int_eq(fp_msg_parse(ok, strlen(ok), &m, err, sizeof err), 0);
    ck_assert_int_eq((int)m.request_id, 7);
    ck_assert_str_eq(m.type, "PING");
    ck_assert_int_eq((int)fp_json_int(json_node_get_object(m.payload), "x", 0), 1);
    fp_msg_clear(&m);

    const char *nop = "{\"protocol_version\":1,\"request_id\":8,\"message_type\":\"PING\"}";
    ck_assert_int_eq(fp_msg_parse(nop, strlen(nop), &m, err, sizeof err), 0);
    ck_assert(JSON_NODE_HOLDS_OBJECT(m.payload));
    fp_msg_clear(&m);

    ck_assert_int_eq(fp_msg_parse("nope", 4, &m, err, sizeof err), FP_EPROTO);
    ck_assert_int_eq(fp_msg_parse("[1]", 3, &m, err, sizeof err), FP_EPROTO);
    const char *badv = "{\"protocol_version\":2,\"request_id\":3,\"message_type\":\"PING\"}";
    ck_assert_int_eq(fp_msg_parse(badv, strlen(badv), &m, err, sizeof err), FP_EINVAL);
    ck_assert_str_eq(err, "BAD_VERSION");
    ck_assert_int_eq((int)m.request_id, 3);
    const char *nt = "{\"protocol_version\":1,\"request_id\":3}";
    ck_assert_int_eq(fp_msg_parse(nt, strlen(nt), &m, err, sizeof err), FP_EINVAL);
    const char *badp =
        "{\"protocol_version\":1,\"request_id\":3,\"message_type\":\"X\",\"payload\":5}";
    ck_assert_int_eq(fp_msg_parse(badp, strlen(badp), &m, err, sizeof err), FP_EINVAL);
}
END_TEST

START_TEST(test_builders_roundtrip)
{
    size_t len;
    JsonObject *d = json_object_new();
    json_object_set_int_member(d, "k", 5);
    char *s = fp_msg_build_ok(9, fp_json_object_node(d), &len);
    JsonNode *n = fp_json_parse(s, len);
    JsonObject *o = json_node_get_object(n);
    ck_assert_str_eq(fp_json_str(o, "message_type", ""), "RESPONSE");
    JsonObject *p = json_object_get_object_member(o, "payload");
    ck_assert(fp_json_bool(p, "ok", false));
    ck_assert_int_eq((int)fp_json_int(json_object_get_object_member(p, "data"), "k", 0), 5);
    json_node_unref(n);
    free(s);

    s = fp_msg_build_error(4, "NOT_FOUND", "bad \xff byte", &len);
    n = fp_json_parse(s, len); /* invalid UTF-8 must have been sanitised */
    ck_assert_ptr_nonnull(n);
    json_node_unref(n);
    free(s);
}
END_TEST

int main(void)
{
    Suite *s = suite_create("protocol");
    TCase *tc = tcase_create("core");
    tcase_add_test(tc, test_encode_decode_roundtrip);
    tcase_add_test(tc, test_partial_byte_by_byte);
    tcase_add_test(tc, test_multiple_frames_in_one_feed);
    tcase_add_test(tc, test_oversized_and_zero_length);
    tcase_add_test(tc, test_envelope_parse);
    tcase_add_test(tc, test_builders_roundtrip);
    suite_add_tcase(s, tc);
    return fp_run_suite(s);
}
